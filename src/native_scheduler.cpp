#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "native_scheduler.h"
#include "../external/ps3recomp/runtime/syscalls/sys_ppu_thread.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include <array>
#include <bit>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <exception>
#include <mutex>
#include <span>
#include <thread>
extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" void ppu_thread_note_block(uint64_t);
// Only a thread with an execution permit can hold a lwarx reservation (ppu_loader.cpp).
extern "C" void ppu_resv_resume(void);
extern "C" void ppu_resv_suspend(void);
// Spread a full GameOS group over separate physical cores. Leave room
// for the PPU in addition to the core already set aside for FIFO work.
uint64_t cell_worker_core(uint64_t available, unsigned slot, unsigned workers) {
    if (workers != 6 || slot > workers || std::popcount(available) <= 6) return 0;
    for (unsigned i=0; i<slot; ++i) available &= available-1;
    return available & (uint64_t(0)-available);
}

#ifdef _WIN32
// The boot thread can start before the FIFO reserves its core. Defer its
// selection until a full SPU group has successfully used the process defaults.
static std::atomic<bool> group_placed{false};
static thread_local bool primary_pending = false;
static void place_cell_worker(unsigned slot) {
    const auto thread = GetCurrentThread();
    const auto process = GetCurrentProcess();
    ULONG selected = 0, n = 0, bytes = 0;
    ULONG ids[64];
    DWORD_PTR mask = 0, system = 0;
    SYSTEM_CPU_SET_INFORMATION info[64];
    if (!GetThreadSelectedCpuSets(thread, ids, 64, &selected) || selected ||
        !GetProcessDefaultCpuSets(process, ids, 64, &n) || !n ||
        !GetProcessAffinityMask(process, &mask, &system) ||
        !GetSystemCpuSetInformation(info, sizeof info, &bytes, process, 0) ||
        bytes % sizeof(*info)) return;

    // Respect existing process CPU sets, including the FIFO exclusion.
    // Keep the OS policy for mixed core classes, caches or processor groups.
    uint64_t cores = 0;
    unsigned speed = 0, cache = 0;
    const unsigned entries = bytes / sizeof(*info);
    for (unsigned i=0; i<entries; ++i) {
        if (info[i].Size != sizeof(*info) || info[i].Type != CpuSetInformation) return;
        const auto& cpu = info[i].CpuSet;
        if (cpu.Group || cpu.CoreIndex >= 64 || cpu.LogicalProcessorIndex >= sizeof(mask)*8) return;
        if (std::find(ids, ids+n, cpu.Id) == ids+n) continue;
        if (!(mask & (DWORD_PTR(1) << cpu.LogicalProcessorIndex)) ||
            (cpu.Allocated && !cpu.AllocatedToTargetProcess)) return;
        if (cores && (speed != cpu.EfficiencyClass || cache != cpu.LastLevelCacheIndex)) return;
        speed = cpu.EfficiencyClass;
        cache = cpu.LastLevelCacheIndex;
        cores |= uint64_t(1) << cpu.CoreIndex;
    }
    const uint64_t core = cell_worker_core(cores, slot, 6);
    if (!core) return;
    ULONG siblings[64], used = 0;
    for (unsigned i=0; i<entries; ++i) {
        const auto& cpu = info[i].CpuSet;
        if ((core & (uint64_t(1) << cpu.CoreIndex)) && std::find(ids, ids+n, cpu.Id) != ids+n)
            siblings[used++] = cpu.Id;
    }
    if (used && SetThreadSelectedCpuSets(thread, siblings, used) && slot)
        group_placed.store(true, std::memory_order_relaxed);
}
extern "C" void spu_scheduler_place_worker(uint32_t index, uint32_t count) {
    if (count == 6 && index < count) place_cell_worker(index+1);
}
#endif

namespace {
enum State { vacant, dormant, ready, running, blocked, diagnostic_paused, exited };
struct Thread {
    State state=vacant;
    int32_t* base=nullptr;
    int32_t effective=0;
    uint64_t sequence=0, waits_for=0, wait_key=0, process=0;
    std::thread::id owner;
};
std::array<Thread,PPU_THREAD_MAX> threads;
std::array<std::atomic<bool>,PPU_THREAD_MAX> preempt;
// Slots ever registered: every scheduling decision scans them.
size_t slots=0;
std::span<Thread> known() { return {threads.data(),slots}; }
std::atomic<bool> enabled{false};
std::mutex mutex;
// A waiter sleeps on its own slot, so a decision wakes only who may run now.
std::array<std::condition_variable,PPU_THREAD_MAX> turn;
uint64_t sequence=0;
struct Binding { uint64_t current, process; bool permit; };
thread_local Binding binding{};
void permit(bool granted) {
    binding.permit=granted;
    ppu_host.permit_key=0; // the next checkpoint renews it
    if (granted) ppu_resv_resume(); else ppu_resv_suspend();
}
[[noreturn]] void stop(const char* reason) {
    std::fprintf(stderr,"[native-blocked] PPU scheduler: %s\n",reason);
    std::fflush(stderr); ps3_native_stop();
}
Thread& get(uint64_t id) {
    if (!id || id>threads.size()) stop("unregistered thread identity");
    auto& t=threads[id-1];
    if (!t.base || t.state==vacant || t.state==exited) stop("inactive thread identity");
    return t;
}
bool precedes(const Thread& a,const Thread& b) {
    return a.effective<b.effective || (a.effective==b.effective && a.sequence<b.sequence);
}
// Only two PPE contexts can execute. Each ready or running thread acquired a
// unique sequence when it entered the queue. Keep the best two in that order.
struct Selection {
    const Thread *first = nullptr, *second = nullptr;
    unsigned running_count = 0;
    bool contains(const Thread& t) const { return &t == first || &t == second; }
    void consider(const Thread& t) {
        if (t.state != running && t.state != ready) return;
        running_count += t.state == running;
        if (!first || precedes(t, *first)) {
            second = first;
            first = &t;
        } else if (!second || precedes(t, *second)) {
            second = &t;
        }
    }
};
Selection selected; // guarded by mutex, like the ready queue
void update() {
    for (auto& t:known()) if (t.base && t.state!=exited) t.effective=*t.base;
    for (unsigned pass=0;pass<slots;++pass) {
        bool altered=false;
        for (const auto& t:known()) if (t.waits_for) {
            auto& owner=get(t.waits_for);
            if (t.effective<owner.effective) { owner.effective=t.effective; altered=true; }
        }
        if (!altered) break;
    }
    // Cell PPE has two hardware contexts (IBM Cell Programming Handbook §10).
    // Timer quantum rotation requires a separately verified LV2 time-slice value.
    selected = {};
    for (const auto& t : known()) selected.consider(t);
    for (unsigned i=0; i<slots; ++i) {
        const auto& t = threads[i];
        preempt[i].store(t.state != running || !selected.contains(t), std::memory_order_release);
    }
    if (selected.running_count < 2)
        for (const auto* t : {selected.first, selected.second})
            if (t && t->state == ready) turn[t - threads.data()].notify_one();
}
void owner(Thread& t,uint64_t id) {
    const auto host=std::this_thread::get_id();
    if (t.owner==std::thread::id{}) stop("unattached host worker");
    if (t.owner!=host || (binding.current && binding.current!=id)) stop("guest identity crossed host workers");
    if (t.process!=guest_process_current()) stop("guest thread crossed process ownership");
    binding.current=id;
}
}
extern "C" int ppu_scheduler_enabled(void) { return enabled.load(std::memory_order_acquire); }
extern "C" void ppu_scheduler_begin(void) {
    std::lock_guard lock(mutex);
    if (enabled.load()) stop("session already owns a scheduler");
    threads={}; selected={}; slots=0; sequence=0; binding={}; ppu_host.permit_key=0;
#ifdef _WIN32
    primary_pending = true;
#endif
    enabled.store(true,std::memory_order_release);
}
extern "C" void ppu_scheduler_register(uint64_t id,int32_t* base) {
    if (!ppu_scheduler_enabled()) return;
    std::lock_guard lock(mutex);
    if (!id || id>threads.size() || !base) stop("invalid thread registration");
    auto& t=threads[id-1];
    if (t.state!=vacant && t.state!=exited) stop("live thread slot reused");
    if (id>slots) slots=id;
    t={}; t.state=dormant; t.base=base; t.process=guest_process_current(); update();
}
extern "C" void ppu_scheduler_start(uint64_t id) {
    if (!ppu_scheduler_enabled()) return;
    std::lock_guard lock(mutex); auto& t=get(id);
    if (t.process!=guest_process_current()) stop("thread start crossed process ownership");
    if (t.state!=dormant) stop("thread start state mismatch");
    t.state=ready; t.sequence=++sequence; update();
}
extern "C" void ppu_scheduler_attach(uint64_t id) {
    if (!ppu_scheduler_enabled()) return;
    std::lock_guard lock(mutex);auto& t=get(id);
    const auto host=std::this_thread::get_id();
    if ((t.owner!=std::thread::id{} && t.owner!=host) || (binding.current && binding.current!=id))
        stop("guest identity crossed host workers");
    if (t.process!=guest_process_current()) stop("guest thread crossed process ownership");
    t.owner=host;binding.current=id;binding.process=t.process;
}
extern "C" void ppu_scheduler_cancel_start(uint64_t id,int abandon) {
    if (!ppu_scheduler_enabled()) return;
    std::lock_guard lock(mutex); auto& t=get(id);
    if (t.process!=guest_process_current()) stop("thread cancellation crossed process ownership");
    if (t.state!=ready || t.owner!=std::thread::id{}) stop("started worker cannot be cancelled");
    t.state=abandon ? exited : dormant; update();
}
// Keep mutex and exception-unwind setup out of the common checkpoint path.
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
static void checkpoint_slow(uint64_t id) {
#ifdef _WIN32
    if (primary_pending && group_placed.load(std::memory_order_relaxed)) {
        primary_pending = false;
        place_cell_worker(0);
    }
#endif
    std::unique_lock lock(mutex); auto& t=get(id); owner(t,id);
    if (t.state==running && selected.contains(t)) return;
    if (t.state==dormant) stop("unstarted worker executed AOT code");
    if (t.state==blocked) t.sequence=++sequence;
    t.state=ready; permit(false); update();
    turn[id-1].wait(lock,[&] {
        return selected.running_count < 2 && selected.contains(t);
    });
    // Promotion does not change queue order or priority inheritance. The
    // other selected thread has already been notified under this lock.
    t.state=running; permit(true);
    ++selected.running_count;
    preempt[id-1].store(false, std::memory_order_release);
}
extern "C" void ppu_scheduler_checkpoint(uint64_t id) {
    if (!ppu_scheduler_enabled()) return;
    if (binding.current && binding.process!=guest_process_current()) stop("guest thread crossed process ownership");
    if (!id || id>threads.size()) stop("unregistered thread identity");
    if (binding.current==id && binding.permit && !preempt[id-1].load(std::memory_order_acquire)) {
        // Lifted code repeats only the preemption test (ppu_aot_host.h) until
        // the permit goes, the process is rebound or another thread asks.
        static_assert(sizeof(preempt[0])==1 && std::atomic<bool>::is_always_lock_free);
        ppu_host.preempt=reinterpret_cast<const unsigned char*>(&preempt[id-1]);
        ppu_host.permit_key=~id; return;
    }
    checkpoint_slow(id);
}
extern "C" void ppu_scheduler_block_current(void) {
    if (!ppu_scheduler_enabled() || !binding.current) return;
    std::lock_guard lock(mutex); auto& t=get(binding.current); owner(t,binding.current);
    if (t.state==blocked) return;
    if (!((t.state==running && binding.permit) || (t.state==ready && !binding.permit))) stop("blocking without an execution permit");
    t.state=blocked; permit(false); update();
}
extern "C" void ppu_scheduler_wake(uint64_t id) {
    if (!ppu_scheduler_enabled()) return;
    std::lock_guard lock(mutex);auto& t=get(id);
    if (t.state==blocked) { t.state=ready;t.sequence=++sequence;update(); }
}
extern "C" void ppu_scheduler_diagnostic_pause(uint64_t id,const char* operation,uint64_t value,
                                               uint64_t cia,uint64_t lr,const uint64_t* args) {
    if(!ppu_scheduler_enabled() || guest_process_current()) stop("diagnostic pause requires the active root scheduler");
    std::unique_lock lock(mutex);auto& t=get(id);owner(t,id);
    if(t.state!=running && t.state!=ready && t.state!=blocked) stop("invalid diagnostic pause state");
    ppu_thread_note_block(id);
    t.state=diagnostic_paused;permit(false);update();
    std::fprintf(stderr,"[native-paused] tid=%llu operation=%s value=%llX cia=%08X lr=%08X args=%llX,%llX,%llX,%llX,%llX,%llX\n",
        (unsigned long long)id,operation,(unsigned long long)value,(unsigned)cia,(unsigned)lr,
        (unsigned long long)args[0],(unsigned long long)args[1],(unsigned long long)args[2],
        (unsigned long long)args[3],(unsigned long long)args[4],(unsigned long long)args[5]);
    std::fflush(stderr);
    // Debugger-style suspension: no result, guest return or wakeup transition.
    for(;;) turn[id-1].wait(lock);
}
extern "C" unsigned ppu_scheduler_diagnostic_count(void) {
    std::lock_guard lock(mutex);unsigned count=0;
    for(const auto& thread:threads) count+=thread.state==diagnostic_paused;
    return count;
}
extern "C" void ppu_scheduler_yield_current(void) {
    if (!ppu_scheduler_enabled() || !binding.current) return;
    {
        std::lock_guard lock(mutex); auto& t=get(binding.current); owner(t,binding.current);
        t.sequence=++sequence; t.state=ready; permit(false); update();
    }
    ppu_scheduler_checkpoint(binding.current);
}
extern "C" void ppu_scheduler_finish(uint64_t id) {
    if (!ppu_scheduler_enabled()) return;
    std::lock_guard lock(mutex); auto& t=get(id); owner(t,id);
    for (const auto& other:known()) if (other.waits_for==id) stop("thread exited while owning an inherited dependency");
    t.state=exited; t.waits_for=0; binding.current=0; permit(false); update();
}
extern "C" int ppu_scheduler_thread_finished(uint64_t id) {
    if(!ppu_scheduler_enabled()) return 1;
    std::lock_guard lock(mutex);
    return id && id<=threads.size() && threads[id-1].state==exited;
}
extern "C" void ppu_scheduler_set_priority(uint64_t id,int32_t* base,int32_t value) {
    std::lock_guard lock(mutex);
    if (ppu_scheduler_enabled() && get(id).base!=base) stop("priority record is not authoritative");
    *base=value;
    if (ppu_scheduler_enabled()) update();
}
extern "C" int32_t ppu_scheduler_effective_priority(uint64_t id,int32_t fallback) {
    if (!ppu_scheduler_enabled()) return fallback;
    std::lock_guard lock(mutex);
    if (id && id<=threads.size() && threads[id-1].base && threads[id-1].state==exited) return *threads[id-1].base;
    return get(id).effective;
}
extern "C" void ppu_scheduler_wait_for(uint64_t waiter,uint64_t id,uint64_t key) {
    if (!ppu_scheduler_enabled()) return;
    std::lock_guard lock(mutex); auto& t=get(waiter);
    uint64_t cursor=id;
    for (unsigned i=0;cursor && i<=threads.size();++i) {
        if (cursor==waiter || i==threads.size()) stop("cyclic priority inheritance requires deadlock handling");
        cursor=get(cursor).waits_for;
    }
    t.waits_for=id; t.wait_key=id ? key : 0; update();
}
extern "C" void ppu_scheduler_release(uint64_t key,uint64_t id) {
    if (!ppu_scheduler_enabled()) return;
    std::lock_guard lock(mutex);
    for (auto& t:threads) if (t.wait_key==key && t.waits_for==id) { t.waits_for=0; t.wait_key=0; }
    update();
}
PpuSchedulerService::PpuSchedulerService(uint64_t id):thread(id),exceptions(std::uncaught_exceptions()) {
    ppu_scheduler_checkpoint(thread);
}
PpuSchedulerService::~PpuSchedulerService() {
    if (std::uncaught_exceptions()==exceptions) ppu_scheduler_checkpoint(thread);
}
PpuSchedulerThread::PpuSchedulerThread(uint64_t id):thread(id) { ppu_scheduler_attach(id); ppu_scheduler_checkpoint(id); }
PpuSchedulerThread::~PpuSchedulerThread() { ppu_scheduler_finish(thread); }
