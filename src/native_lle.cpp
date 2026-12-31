#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_lle.h"
#include "native_elf_provider.h"
#include "guest_process.h"
#include "vm.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <exception>
#include <mutex>
#include <chrono>
#include <string>
#include <vector>
#include <unordered_set>
#include <algorithm>
#include "spu_coherency.h"
#include "ps3emu/error_codes.h"
#include "ps3emu/guest_call.h"
extern "C" int32_t sys_memory_charge_image(uint32_t,uint32_t,uint32_t*);
extern "C" void sys_memory_release_image(uint32_t);

extern "C" int ppu_register_image_region(uint32_t, uint32_t);
extern "C" int ppu_unregister_image_region(uint32_t,uint32_t);
extern "C" int ppu_prx_unlink_libraries(uint32_t,uint32_t);
extern "C" void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern "C" void ps3_indirect_call(ppu_context*);
extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" PPU_THREAD_LOCAL ppu_context* g_active_ctx;
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_aot_check_return(ppu_context*, uint64_t, uint64_t, uint64_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" int ps3_native_input_automation_ldd_mode();
extern "C" uint64_t ps3_native_input_automation_ldd_sample();
extern "C" int32_t ps3_native_input_ldd_assign(uint32_t);
extern "C" void cellGcm_set_original_round_observer(int (*)(uint32_t*,uint32_t*),void (*)(uint32_t,const uint8_t*),int (*)(void));
extern "C" void cellGcm_set_report_deferrable(int (*)(uint32_t));
extern "C" void cellGcm_wake_report_waiter(void);
extern "C" void spu_set_report_observer(void (*)(const spu_context*,uint32_t,const uint8_t*,const uint8_t*));

// Every lifecycle change of a resident starts a new generation. Static bindings
// verified in the current one cannot have lost their provider.
std::atomic<uint64_t> native_lle_generation{1};
#define lifecycle_generation native_lle_generation
template<class T> struct Lifecycle {
    std::atomic<T> value{};
    T load(std::memory_order order=std::memory_order_seq_cst) const { return value.load(order); }
    void store(T next,std::memory_order order=std::memory_order_seq_cst) {
        value.store(next,order);lifecycle_generation.fetch_add(1,std::memory_order_acq_rel);
    }
    bool compare_exchange_strong(T& expected,T next) {
        const bool changed=value.compare_exchange_strong(expected,next);
        if(changed) lifecycle_generation.fetch_add(1,std::memory_order_acq_rel);
        return changed;
    }
};
struct Resident {
    const NativeLleModule* module = nullptr;
    Lifecycle<int> started;
    std::atomic<bool> deferred{false};
    Lifecycle<bool> mapped;
    uint64_t bindings_verified = 0; // generation, under the process state mutex
    // The same LV2 object serves host startup and original guest PRX syscalls.
    std::string filename;
    std::string guest_path;
    uint32_t memory_bytes = 0, memory_charge = 0;
    uint32_t stop_opd = 0, active = 0;
    uint16_t attributes = 0;
    bool lifecycle_supported = false;
    uint32_t exports_begin = 0, exports_end = 0, imports_begin = 0, imports_end = 0;
    std::atomic<bool> linked{false};
    uint32_t id = 0;
    uint64_t start_thread = 0;
    ppu_context* start_context = nullptr;
};
static bool process_crt(const NativeLleModule* m) {
    return !std::strcmp(m->library, "sysPrxForUser");
}
struct ProcessBoot {
    std::atomic<int> phase{0};
    Resident* crt = nullptr;
    ppu_context* context = nullptr;
    uint64_t thread = 0, initial_sp = 0;
    uint32_t opd = 0, code = 0, toc = 0, stack_bottom = 0;
};
struct LleProcessState {
    // 4.93 ships 436 PRX files under dev_flash; a VSH session may prepare any of them.
    std::array<Resident, 512> modules;
    std::atomic<size_t> count{0};
    struct ExportHint { uint32_t slot, symbol; };
    std::array<std::atomic<ExportHint>, 256> export_hints{};
    ProcessBoot boot;
    std::atomic<const NativeLleElfProvider*> elf_provider{nullptr};
    std::mutex mutex;
    std::mutex input_mutex;
    int32_t input_handle=-1,input_port=-1;
    uint64_t input_sample=0;
    bool input_inserted=false;
    std::mutex spurs_mutex;
    std::atomic<uint32_t> report_waiter{0};
    struct Report { uint32_t address; uint8_t bytes[16]; };
    std::array<Report,64> reports{};
    // An address not marked here has never held a published report in
    // this process. Collisions only send extra reads to the exact lookup.
    std::array<std::atomic<uint64_t>,1024> report_seen{};
    static uint32_t report_key(uint32_t ea) {
        return ((ea >> 4) ^ (ea >> 16)) & 0xffffu;
    }
    bool possible_report(uint32_t ea) const {
        const auto key=report_key(ea);
        return report_seen[key>>6].load(std::memory_order_acquire) & (uint64_t{1}<<(key&63));
    }
    void mark_report(uint32_t ea) {
        const auto key=report_key(ea);
        report_seen[key>>6].fetch_or(uint64_t{1}<<(key&63),std::memory_order_release);
    }
    uint64_t published=0;
    // Report addresses already published, and those whose SPU reads signalled
    // waiting tasks: a later report there may need the report hold.
    std::unordered_set<uint32_t> report_addresses,signalling_reports;
    struct Taskset {
        uint32_t address,spurs;
        uint64_t created;
        bool destroying=false;
        uint64_t report=0;
        uint64_t retired=0;
        std::chrono::steady_clock::time_point deadline{};
        std::array<uint32_t,4> recipients{};
    };
    std::vector<Taskset> spurs_tasksets;
};
static LleProcessState& lle_state() {
    return *static_cast<LleProcessState*>(guest_process_runtime_state(GUEST_PROCESS_LLE_STATE,
        []() -> void* { return new LleProcessState; },
        [](void* p) { delete static_cast<LleProcessState*>(p); }));
}
#define loaded (lle_state().modules)
#define loaded_count (lle_state().count)
#define process_boot (lle_state().boot)
static bool static_data_ready(const NativeLleModule*, bool, bool);
__thread NativeLleHeld native_lle_held[16];
void* NativeLleExecution::enter(uint32_t base) {
    auto& held=NativeLleExecution::held(base); const auto process=guest_process_current();
    auto& state=lle_state(); std::lock_guard lock(state.mutex);
    const size_t count = state.count.load(std::memory_order_acquire);
    for (size_t i=0;i<count;++i) if (state.modules[i].module->base==base) {
        auto& module=state.modules[i];
        if (!module.mapped.load() || !module.module->execution_tracked) break;
        const int stage=module.started.load();
        if (!module.filename.empty() && (stage==0 || stage==3 || stage==5 ||
            (stage==4 && (!g_active_ctx || g_active_ctx!=module.start_context ||
                          g_active_ctx->thread_id!=module.start_thread)))) break;
        const auto generation=lifecycle_generation.load(std::memory_order_acquire);
        if (module.bindings_verified!=generation && !static_data_ready(module.module, true, true)) {
            std::fputs("[native-blocked] static PRX data binding identity, operand or provider lifecycle changed\n",stderr);
            std::fflush(stderr);ps3_native_stop();
        }
        module.bindings_verified=generation;
        // A stop routine is checked at every entry: only its own thread may run.
        const auto current=stage==4 ? 0 : generation;
        if (!held.depth) held={&module,base,1,process,current};
        else if (held.resident==&module) { held.generation=current; ++held.depth; return &module; }
        ++module.active; return &module;
    }
    std::fprintf(stderr,"[native-blocked] AOT call to inactive original PRX base=0x%08X\n",base);
    std::fflush(stderr); ps3_native_stop();
}
void NativeLleExecution::leave(uint32_t base,void* resident,uint64_t process) {
    if (process!=guest_process_current()) {
        std::fprintf(stderr,"[native-blocked] original PRX frame crossed guest process ownership\n"); std::fflush(stderr); ps3_native_stop();
    }
    auto* module=static_cast<Resident*>(resident);
    if (module) {
        auto& held=NativeLleExecution::held(base);
        if (held.depth && held.resident==module && --held.depth) return;
    }
    auto& state=lle_state(); std::lock_guard lock(state.mutex);
    if (!module || !module->active) { std::fprintf(stderr,"[native-blocked] original PRX execution lifetime mismatch\n"); std::fflush(stderr); ps3_native_stop(); }
    --module->active;
}
static std::atomic<uint32_t> next_module_id{0};
static constexpr uint32_t module_id(uint32_t ordinal) {
    return 0x23000000u | (ordinal / 64) | ((ordinal % 64) << 8);
}
static_assert(module_id(63) == 0x23003F00u && module_id(64) == 0x23000001u && module_id(8191) == 0x23003F7Fu);
extern "C" int ppu_prx_registered_export(const char*, uint32_t, uint32_t, int);
extern "C" int ppu_prx_resolve_import(const char*, uint16_t, uint32_t, uint32_t*);
extern "C" void ps3_hle_call(uint32_t,ppu_context*);
extern "C" int32_t ppu_prx_register_library(uint64_t);
static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
// Observe original objects; the original policy module remains their only scheduler.
// spurs_taskset.h also includes the C-only PPU memory implementation.
enum { CSTS_RUNNING=0, CSTS_READY=0x10, CSTS_PENDING_READY=0x20,
    CSTS_ENABLED=0x30, CSTS_SIGNALLED=0x40, CSTS_WAITING=0x50,
    CSTS_SPURS=0x60, CSTS_STRUCT_END=0x1900 };
static uint32_t pending_tasks(const uint8_t* lane) {
    return be32(lane+CSTS_ENABLED) & (be32(lane+CSTS_RUNNING) | be32(lane+CSTS_READY) |
        be32(lane+CSTS_PENDING_READY) | be32(lane+CSTS_SIGNALLED) | ~be32(lane+CSTS_WAITING));
}
// A recipient can return to waiting and take unrelated work before
// the FIFO checks the report. Observe that edge at a successful PUTLLC.
// The callback follows unlock, so confirm the transition under the
// same lock order as report_pending before clearing any association.
static void observe_return_to_waiting(LleProcessState& state,uint32_t ea,const uint8_t* data,const uint8_t* prior) {
    if(be32(data+CSTS_SPURS) || !be32(data+CSTS_SPURS+4)) return;
    std::array<uint32_t,4> done{};
    if(!ea) return;
    bool any=false;
    for(unsigned i=0;i<4;i++) {
        done[i]=pending_tasks(prior+4*i) & ~pending_tasks(data+4*i);
        any|=done[i]!=0;
    }
    if(!any) return;
    {
        std::lock_guard lock(state.spurs_mutex);
        for(auto& set:state.spurs_tasksets) {
            if(set.address!=ea || !set.report || set.destroying ||
               be32(data+CSTS_SPURS+4)!=set.spurs || !ps3_native_guest_range_backed(ea,128)) continue;
            const auto stripe=spu_lockline_pair(ea,ea,1);
            const auto line=guest_process_base()+ea;
            if(!be32(line+CSTS_SPURS) && be32(line+CSTS_SPURS+4)==set.spurs)
                for(unsigned i=0;i<4;i++)
                    set.recipients[i]&=~done[i] | pending_tasks(line+i*4);
            spu_lockline_release(stripe,1);
            break;
        }
    }
    if(state.report_waiter.load(std::memory_order_acquire)==ea) cellGcm_wake_report_waiter();
}
// A SPURS kernel can dispatch a different workload on the same SPU
// without changing the host thread, context or kernel image. Use the
// SpursKernelContext owner and wklCurrentId only for an identified
// taskset of that same owner. Raw SPUs need no local-store inspection.
struct ReportWorkload {
    uint32_t owner, id;
};
static ReportWorkload report_workload(const spu_context* ctx) {
    if(ctx->ls!=ctx->ls_store || be32(ctx->ls+0x1C0)) return {};
    const uint32_t owner=be32(ctx->ls+0x1C4), id=be32(ctx->ls+0x1DC);
    if(!owner || (owner&127) || id>=32) return {};
    return {owner,id};
}
static void observe_report_dma(const spu_context* ctx,uint32_t ea,const uint8_t* data,const uint8_t* prior) {
    struct Read {
        const spu_context* ctx;
        uint64_t process,report;
        uint32_t epoch,image;
        ReportWorkload workload;
    };
    static thread_local Read read{};
    if(prior) observe_return_to_waiting(lle_state(),ea,data,prior);
    if(prior && (read.ctx!=ctx || read.epoch!=ctx->dcache_id || read.image!=uint32_t(ctx->image_id) || read.process!=guest_process_current() ||
        !std::memcmp(prior+CSTS_SIGNALLED,data+CSTS_SIGNALLED,16))) return;
    auto& state=lle_state();
    if(!prior && !state.possible_report(ea)) return;
    std::lock_guard lock(state.spurs_mutex);
    if(state.spurs_tasksets.empty()) return;
    static const bool trace=std::getenv("GCM_RECDBG")!=nullptr;
    static thread_local unsigned logs=0;
    if(prior) {
        // A successful PUTLLC is evidence only for newly signalled waiting tasks.
        for(auto& set:state.spurs_tasksets) {
            if(set.address!=ea || set.destroying || read.report<=set.created || read.report<=set.retired || read.report<set.report ||
               state.published-read.report>=state.reports.size() || be32(data+CSTS_SPURS) ||
               be32(data+CSTS_SPURS+4)!=set.spurs) continue;
            // The new workload's signal is real, but it does not prove
            // that it read the previous workload's report.
            if(read.workload.owner==set.spurs) {
                const auto current=report_workload(ctx);
                if(current.owner==set.spurs && current.id!=read.workload.id) continue;
            }
            for(unsigned i=0;i<4;++i) {
                const auto before=prior+i*4;
                const auto raised=be32(data+CSTS_SIGNALLED+i*4) & ~be32(before+CSTS_SIGNALLED) &
                    be32(before+CSTS_WAITING) & be32(before+CSTS_ENABLED);
                if(!raised) continue;
                if(read.report!=set.report) {
                    set.report=read.report;
                    set.recipients={};
                }
                state.signalling_reports.insert(state.reports[(read.report-1)%state.reports.size()].address);
                set.recipients[i]|=raised;
                if(trace && logs++<48) std::fprintf(stderr,"[report-signal] spu=%u seq=%llu set=%08X lane=%u bits=%08X\n",
                    ctx->spu_id,(unsigned long long)read.report,ea,i,raised);
            }
        }
        return;
    }
    // Match the newest publication at this address, including its timestamp and
    // completion word. Repeated polls, stale bytes and ordinary GETs do no work.
    uint64_t seq=state.published;
    for(;seq && state.published-seq<state.reports.size();--seq) {
        const auto& slot=state.reports[(seq-1)%state.reports.size()];
        if(slot.address!=ea) continue;
        if(std::memcmp(data,slot.bytes,16)) return;
        break;
    }
    if(!seq || state.published-seq>=state.reports.size()) return;
    read={ctx,guest_process_current(),seq,ctx->dcache_id,uint32_t(ctx->image_id),report_workload(ctx)};
    if(trace && logs++<48) std::fprintf(stderr,"[report-read] spu=%u seq=%llu ea=%08X image=%u pc=%05X lsa=%05X\n",
        ctx->spu_id,(unsigned long long)seq,ea,read.image,ctx->pc,ctx->mfc_lsa);
}
static int report_pending() {
    auto& state=lle_state();std::lock_guard lock(state.spurs_mutex);
    static const bool trace=std::getenv("GCM_RECDBG")!=nullptr;
    static thread_local unsigned logs=0;
    using Clock=std::chrono::steady_clock;
    for(auto& set:state.spurs_tasksets) {
        if(!set.report || set.destroying || !ps3_native_guest_range_backed(set.address,128)) continue;
        const auto stripe=spu_lockline_pair(set.address,set.address,1);
        const auto line=guest_process_base()+set.address;
        bool busy=false;
        if(!be32(line+CSTS_SPURS) && be32(line+CSTS_SPURS+4)==set.spurs) {
            // Recipients need not return to waiting simultaneously. Only a
            // newly observed signal can associate later work with this report.
            for(unsigned i=0;i<4;++i) {
                set.recipients[i]&=pending_tasks(line+i*4);
                busy|=set.recipients[i]!=0;
            }
        }
        // Arm under the same reservation lock as the snapshot, so the
        // next taskset commit cannot land between the check and the arm.
        if(busy) state.report_waiter.store(set.address,std::memory_order_release);
        spu_lockline_release(stripe,1);
        // Yield one drain pass at a time. Bound the scheduling opportunity
        // in case a recipient needs this FIFO to progress. Never acknowledge
        // completion or change guest state on its behalf.
        if(busy && set.deadline==Clock::time_point{}) {
            set.deadline=Clock::now()+std::chrono::milliseconds(250);
            if(trace && logs++<48) std::fprintf(stderr,"[report-yield] seq=%llu set=%08X\n",
                (unsigned long long)set.report,set.address);
        }
        if(busy && Clock::now()<set.deadline) return 1;
        if(trace && logs++<48) std::fprintf(stderr,"[report-resume] seq=%llu set=%08X pending=%d\n",
            (unsigned long long)set.report,set.address,int(busy));
        set.retired=set.report;set.report=0;set.deadline={};
    }
    state.report_waiter.store(0,std::memory_order_release);
    return 0;
}
static int report_deferrable(uint32_t target) {
    auto& state=lle_state();std::lock_guard lock(state.spurs_mutex);
    return state.report_addresses.count(target) && !state.signalling_reports.count(target);
}
static void publish_report(uint32_t target,const uint8_t* bytes) {
    auto& state=lle_state();std::lock_guard lock(state.spurs_mutex);
    // A reader of the completed DMA must also see its publication record.
    // Mark before the coherent write. A GET that observes the new
    // bytes must wait for this critical section to publish the slot.
    state.mark_report(target);
    ppu_write_coherent(target,bytes,16);
    state.report_addresses.insert(target);
    auto& slot=state.reports[state.published++ % state.reports.size()];
    slot.address=target;
    std::memcpy(slot.bytes,bytes,sizeof slot.bytes);
}
extern "C" int ps3_native_spurs_round_busy(uint32_t* taskset,uint32_t* task) {
    static const uint32_t selected=[] {
        const char* text=std::getenv("GCM_ROUND_TASKSET");
        if(!text || !*text) return uint32_t(0);
        char* end=nullptr;const auto value=std::strtoull(text,&end,16);
        if(*end || !value || value>UINT32_MAX || (value&127)) {
            std::fputs("[native-blocked] invalid original SPURS taskset selection\n",stderr);ps3_native_stop();
        }
        return uint32_t(value);
    }();
    auto& state=lle_state();std::lock_guard lock(state.spurs_mutex);
    int busy=0;bool found=false;
    for(const auto& object:state.spurs_tasksets) {
        const auto address=object.address,spurs=object.spurs;
        if(selected && address!=selected) continue;
        found=true;
        if(object.destroying) {
            if(!busy) { if(taskset)*taskset=address;if(task)*task=UINT32_MAX; }
            ++busy;continue;
        }
        if(!ps3_native_guest_range_backed(address,128)) {
            std::fputs("[native-blocked] original SPURS taskset lost its backing\n",stderr);ps3_native_stop();
        }
        uint8_t snapshot[128];const auto stripe=spu_lockline_pair(address,address,1);
        std::memcpy(snapshot,guest_process_base()+address,sizeof snapshot);spu_lockline_release(stripe,1);
        if(be32(snapshot+CSTS_SPURS) || be32(snapshot+CSTS_SPURS+4)!=spurs) {
            std::fputs("[native-blocked] original SPURS taskset identity changed\n",stderr);ps3_native_stop();
        }
        for(unsigned lane=0;lane<4;++lane) {
            const auto pending=pending_tasks(snapshot+lane*4);
            for(unsigned bit=0;bit<32;++bit) if(pending & (0x80000000u>>bit)) {
                if(!busy) { if(taskset)*taskset=address;if(task)*task=lane*32+bit; }
                ++busy;
            }
        }
    }
    if(selected && !found) {
        std::fputs("[native-blocked] selected original SPURS taskset is not registered in this process\n",stderr);ps3_native_stop();
    }
    return busy;
}
extern "C" void ps3_native_spurs_observe_taskset(uint32_t address,uint32_t spurs,int created) {
    auto& state=lle_state();std::lock_guard lock(state.spurs_mutex);
    auto& objects=state.spurs_tasksets;
    const auto it=std::find_if(objects.begin(),objects.end(),[&](const auto& x){return x.address==address;});
    if((!created || created==2) && state.report_waiter.load(std::memory_order_relaxed)==address)
        state.report_waiter.store(0,std::memory_order_release);
    if(!created) { if(it!=objects.end()) objects.erase(it);return; }
    if(created==2 || created==3) {
        if(it!=objects.end()) it->destroying=created==2;
        return;
    }
    if((address&127) || !spurs || (spurs&127) || !ps3_native_guest_range_backed(address,CSTS_STRUCT_END)) {
        std::fputs("[native-blocked] invalid successful original SPURS taskset\n",stderr);ps3_native_stop();
    }
    if(it!=objects.end()) {
        if(it->spurs!=spurs || it->destroying) { std::fputs("[native-blocked] original SPURS taskset owner changed\n",stderr);ps3_native_stop(); }
    } else objects.push_back({address,spurs,state.published});
    cellGcm_set_original_round_observer(ps3_native_spurs_round_busy,publish_report,report_pending);
    cellGcm_set_report_deferrable(report_deferrable);
    spu_set_report_observer(observe_report_dma);
}
static const NativeLleExport* find_export(const NativeLleModule* m, uint32_t nid) {
    if (!m) return nullptr;
    size_t lo = 0, hi = m->export_count;
    while (lo < hi) {
        const auto mid = lo + (hi - lo) / 2;
        if (m->exports[mid].nid < nid) lo = mid + 1;
        else hi = mid;
    }
    return lo < m->export_count && m->exports[lo].nid == nid ? m->exports + lo : nullptr;
}
struct ResolvedExport {
    Resident* owner;
    const NativeLleExport* entry;
};
static ResolvedExport resolve_export(LleProcessState& state, uint32_t nid) {
    // Registration rejects duplicate NIDs. Cache only coordinates in this process,
    // never guest descriptors or linkage state. The count publishes the modules.
    const auto count = state.count.load(std::memory_order_acquire);
    auto& bucket = state.export_hints[nid % state.export_hints.size()];
    const auto hint = bucket.load(std::memory_order_relaxed);
    if (hint.slot < count) {
        auto& owner = state.modules[hint.slot];
        const auto* m = owner.module;
        if (m && hint.symbol < m->export_count && m->exports[hint.symbol].nid == nid)
            return {&owner, m->exports + hint.symbol};
    }
    for (size_t i = 0; i < count; ++i) {
        auto& owner = state.modules[i];
        if (const auto* entry = find_export(owner.module, nid)) {
            const auto symbol = size_t(entry - owner.module->exports);
            if (symbol <= UINT32_MAX)
                bucket.store({uint32_t(i), uint32_t(symbol)}, std::memory_order_relaxed);
            return {&owner, entry};
        }
    }
    return {};
}
[[noreturn]] static void input_aot_blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] original LDD automation: %s\n",reason);std::fflush(stderr);ps3_native_stop();
}
static uint64_t input_original_call(const NativeLleModule* module,uint32_t nid,uint64_t a0=0,uint64_t a1=0) {
    const auto* entry=find_export(module,nid);
    if(!entry || !ps3_native_guest_range_backed(entry->opd,8)) input_aot_blocked("required original export is unavailable");
    const auto code=vm_read32(entry->opd),toc=vm_read32(entry->opd+4);
    const auto* original=module->image+entry->opd-module->base;
    if(code!=be32(original) || toc!=be32(original+4)) input_aot_blocked("original descriptor changed");
    struct Restore {
        ppu_context* active=g_active_ctx;void (*trampoline)(void*)=g_trampoline_fn;int exceptions=std::uncaught_exceptions();
        ~Restore() { g_active_ctx=active;g_trampoline_fn=std::uncaught_exceptions()>exceptions?nullptr:trampoline; }
    } restore;
    g_trampoline_fn=nullptr;uint64_t result=0;
    if(!ppu_guest_call_ct_checked(code,toc,a0,a1,0,0,0,0,0,0,&result)) input_aot_blocked("original call was not dispatched");
    return result;
}
static void input_original_hook(const NativeLleModule* module,uint32_t nid,ppu_context* ctx,bool after) {
    constexpr uint32_t init=0x1CF98800,end=0x4D9B75D5;
    const bool poll=nid==0x8B72CDA1 || nid==0x6BC09C61 || nid==0xA703A51D || nid==0x3AAAD464;
    if((after?((nid!=init && nid!=end) || uint32_t(ctx->gpr[3])):!poll) ||
       guest_process_current()!=0 || !module || std::strcmp(module->library,"sys_io") ||
       !ps3_native_input_automation_ldd_mode()) return;
    if(!g_active_ctx || g_active_ctx->thread_id!=ctx->thread_id || g_active_ctx->gpr[13]!=ctx->gpr[13])
        input_aot_blocked("automation requires the owning PPU thread and TLS");
    auto& state=lle_state();std::unique_lock lock(state.input_mutex,std::try_to_lock);
    if(!lock.owns_lock()) return;
    if(after && nid==init) {
        if(state.input_handle>=0) return;
        const auto result=int32_t(input_original_call(module,0x20A97BA2));
        if(result<0) input_aot_blocked("original controller registration failed");
        state.input_handle=result;
        // The audited debug wrapper only passes this BE32 mode to syscall 573.
        const auto sp=ctx->gpr[1];
        if(sp>UINT32_MAX || sp<0x120 || !ps3_native_guest_range_backed(uint32_t(sp-0x120),4)) input_aot_blocked("mode argument requires a backed caller frame");
        const auto address=uint32_t(sp-0x120);uint8_t saved[4];
        for(unsigned i=0;i<4;++i) saved[i]=vm_read8(address+i);
        const uint8_t mode[]={0,0,0,1};ppu_write_coherent(address,mode,4);
        ppu_context call=*ctx;call.gpr[11]=573;call.gpr[3]=uint32_t(result);
        call.gpr[4]=0x100;call.gpr[5]=address;call.gpr[6]=4;
        lv2_syscall(&call);ppu_write_coherent(address,saved,4);
        if(uint32_t(call.gpr[3])) input_aot_blocked("LDD insertion mode was rejected");
        if(ps3_native_input_ldd_assign(uint32_t(result))<0) input_aot_blocked("native logical port assignment failed");
        std::fprintf(stderr,"[input-automation] original LDD registered handle=%d mode=1\n",result);return;
    }
    if(state.input_handle<0) return;
    if(nid==end) {
        // End has stopped the original HID worker before the device is retired.
        ppu_context call=*ctx;call.gpr[11]=571;call.gpr[3]=uint32_t(state.input_handle);lv2_syscall(&call);
        if(uint32_t(call.gpr[3])) input_aot_blocked("LDD unregister failed");
        state.input_handle=state.input_port=-1;state.input_inserted=false;return;
    }
    const auto port=int32_t(input_original_call(module,0x8B8231E5,uint32_t(state.input_handle)));
    if(port==int32_t(CELL_EBUSY)) return;
    if(port<0 || port>6) input_aot_blocked("original logical port query failed");
    if(state.input_port!=port) {
        state.input_port=port;std::fprintf(stderr,"[input-automation] original LDD assigned port=%d\n",port);
    }
    const auto sample=ps3_native_input_automation_ldd_sample();
    const auto buttons=uint16_t(sample);
    if(state.input_inserted && state.input_sample==sample) return;
    // The callback uses its existing private stack; preserve the caller's protected zone used for its argument.
    const auto sp=ctx->gpr[1];
    if(sp>UINT32_MAX || sp<0x120 || !ps3_native_guest_range_backed(uint32_t(sp-0x120),132)) input_aot_blocked("input argument requires a backed caller frame");
    struct Argument {
        uint32_t address;std::array<uint8_t,132> saved{};
        explicit Argument(uint32_t address):address(address) { for(unsigned i=0;i<saved.size();++i) saved[i]=vm_read8(address+i); }
        ~Argument() { ppu_write_coherent(address,saved.data(),uint32_t(saved.size())); }
    } argument(uint32_t(sp-0x120));
    std::array<uint8_t,132> data{};data[3]=8;
    const uint16_t words[]={0,0x74,uint16_t(buttons&255),uint16_t(buttons>>8),
        uint16_t((sample>>32)&255),uint16_t((sample>>40)&255),uint16_t((sample>>16)&255),uint16_t((sample>>24)&255)};
    for(unsigned i=0;i<8;++i) { data[4+2*i]=uint8_t(words[i]>>8);data[5+2*i]=uint8_t(words[i]); }
    ppu_write_coherent(argument.address,data.data(),uint32_t(data.size()));
    if(int32_t(input_original_call(module,0xBAFD6409,uint32_t(state.input_handle),argument.address))) input_aot_blocked("original data insertion failed");
    state.input_sample=sample;state.input_inserted=true;
    std::fprintf(stderr,"[input-automation] original LDD inserted buttons=0x%04X\n",buttons);
}
static bool has_library(const NativeLleModule* m, const char* name) {
    if (!std::strcmp(m->library, name)) return true;
    for (size_t i = 0; i < m->additional_library_count; ++i)
        if (!std::strcmp(m->additional_libraries[i], name)) return true;
    return false;
}
static void input_original_result(const NativeLleModule* module,uint32_t nid,ppu_context* ctx,uint64_t output) {
    if(nid!=0x8B72CDA1 || !module || std::strcmp(module->library,"sys_io") ||
       !ps3_native_input_automation_ldd_mode() || uint32_t(ctx->gpr[3]) ||
       output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),132)) return;
    const auto length=vm_read32(uint32_t(output));
    if(length>=4) {
        const auto buttons=uint16_t(vm_read16(uint32_t(output)+8))|uint16_t(vm_read16(uint32_t(output)+10))<<8;
        static std::atomic<unsigned> logs{0};
        const uint16_t rx=length>=8?vm_read16(uint32_t(output)+12):128;
        const uint16_t ry=length>=8?vm_read16(uint32_t(output)+14):128;
        const uint16_t lx=length>=8?vm_read16(uint32_t(output)+16):128;
        const uint16_t ly=length>=8?vm_read16(uint32_t(output)+18):128;
        if((buttons || rx!=128 || ry!=128 || lx!=128 || ly!=128) && logs.fetch_add(1,std::memory_order_relaxed)<32)
            std::fprintf(stderr,"[input-automation] original cellPadGetData returned buttons=0x%04X axes=%u,%u,%u,%u words=%u\n",buttons,lx,ly,rx,ry,length);
    }
}
static const NativeLleDataExport* find_data(const NativeLleModule* m, const char* library, uint32_t nid) {
    for (size_t i = 0; i < m->data_export_count; ++i)
        if (m->data_exports[i].nid == nid && !std::strcmp(m->data_exports[i].library, library)) return m->data_exports + i;
    return nullptr;
}
static bool source_hash(const char* hash) {
    if (!hash || std::strlen(hash)!=64) return false;
    for(unsigned i=0;i<64;++i) if(!((hash[i]>='0' && hash[i]<='9') || (hash[i]>='a' && hash[i]<='f'))) return false;
    return true;
}
static bool elf_data_range(const NativeLleElfProvider* provider,uint64_t address) {
    for(size_t i=0;i<provider->range_count;++i) {
        const auto& range=provider->ranges[i];
        if(address>=range.address && address<uint64_t(range.address)+range.size)return true;
    }
    return false;
}
// The booted original ELF as a static data provider. Its identity is the
// SHA-256 of the file the loader read; a reference to it holds only for an
// address in its loaded segments that the guest registered as that export.
namespace {
struct MainElf { std::string hash; std::vector<NativeLleRange> ranges; bool ready=false; } main_elf;
}
extern "C" int ps3_native_lle_main_elf(const uint8_t* data, size_t size, const char* hash) {
    auto be16=[&](size_t at){return uint32_t(data[at])<<8|data[at+1];};
    auto be64=[&](size_t at){return uint64_t(be32(data+at))<<32|be32(data+at+4);};
    if(main_elf.ready || !source_hash(hash) || size<64 || std::memcmp(data,"\x7F" "ELF\x02\x02",6) ||
       be16(16)!=2 || be16(18)!=21 || be16(54)!=56) return 0;
    const uint64_t phoff=be64(32); const uint32_t phnum=be16(56);
    if(!phnum || phnum>128 || phoff>size || phnum*56>size-phoff) return 0;
    MainElf next; next.hash=hash;
    for(uint32_t i=0;i<phnum;++i) {
        const size_t h=size_t(phoff)+i*56;
        const uint64_t address=be64(h+16), memory=be64(h+40);
        if(be32(data+h)!=1 || !memory) continue;
        if(address+memory>UINT64_C(0x100000000) || next.ranges.size()==128) return 0;
        next.ranges.push_back({uint32_t(address),uint32_t(memory)});
    }
    if(next.ranges.empty()) return 0;
    next.ready=true; main_elf=std::move(next);
    return 1;
}
static bool main_elf_export(const NativeLleStaticDataImport& ref) {
    if(!main_elf.ready || guest_process_current() || std::strcmp(main_elf.hash.c_str(),ref.provider_sha256)) return false;
    const uint64_t value=uint64_t(ref.address)+ref.addend;
    bool inside=false;
    for(const auto& range:main_elf.ranges)
        inside|=ref.address>=range.address && value<uint64_t(range.address)+range.size;
    return inside && ps3_native_guest_range_backed(uint32_t(value),1) &&
        ppu_prx_registered_export(ref.library,ref.nid,ref.address,1);
}
extern "C" int ps3_native_lle_admit_initialized_elf(const NativeLleElfProvider* provider) {
    auto& state=lle_state();std::lock_guard lock(state.mutex);
    if(state.elf_provider || !provider || !source_hash(provider->original_sha256) ||
       !provider->data_exports || !provider->data_export_count || provider->data_export_count>4096 ||
       !provider->ranges || !provider->range_count || provider->range_count>128)return 0;
    for(size_t i=0;i<provider->range_count;++i) {
        const auto& range=provider->ranges[i];
        if(!range.address || !range.size || uint64_t(range.address)+range.size>UINT64_C(0x100000000) ||
           !ps3_native_guest_range_backed(range.address,range.size))return 0;
        for(size_t j=0;j<i;++j)if(range.address<uint64_t(provider->ranges[j].address)+provider->ranges[j].size &&
           provider->ranges[j].address<uint64_t(range.address)+range.size)return 0;
    }
    for(size_t i=0;i<provider->data_export_count;++i) {
        const auto& symbol=provider->data_exports[i];
        if(!symbol.library || !*symbol.library || std::strlen(symbol.library)>255 || !elf_data_range(provider,symbol.address) ||
           !ps3_native_guest_range_backed(symbol.address,1) ||
           !ppu_prx_registered_export(symbol.library,symbol.nid,symbol.address,1))return 0;
        for(size_t j=0;j<i;++j)if(symbol.nid==provider->data_exports[j].nid &&
           !std::strcmp(symbol.library,provider->data_exports[j].library))return 0;
    }
    state.elf_provider.store(provider,std::memory_order_release);return 1;
}
// An optional reference stays pending while no image of its library is
// mapped and the booted ELF is not its provider. Its operand is bound at
// preparation, so the provider's page is kept inaccessible until it maps:
// an access before linking faults, as the unlinked zero operand does on
// hardware, instead of reading unmapped data.
static bool static_ref_pending(const NativeLleStaticDataImport& ref) {
    if(!ref.optional) return false;
    for(size_t j=0;j<loaded_count.load(std::memory_order_acquire);++j)
        if(loaded[j].mapped.load(std::memory_order_acquire) && has_library(loaded[j].module,ref.library)) return false;
    if(const auto* provider=lle_state().elf_provider.load(std::memory_order_acquire);
       provider && !std::strcmp(provider->original_sha256,ref.provider_sha256)) return false;
    return !(main_elf.ready && !std::strcmp(main_elf.hash.c_str(),ref.provider_sha256));
}
// Unmapped strict root memory is a reserved placeholder: it already faults.
static bool host_page_inaccessible(uint32_t address) {
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION page{};
    return VirtualQuery(vm_base+address,&page,sizeof page) &&
        (page.State!=MEM_COMMIT || page.Protect==PAGE_NOACCESS);
#else
    (void)address; return false;
#endif
}
static bool guard_pending(const NativeLleModule* module, bool apply) {
    const uint32_t page=uint32_t(vm_host_page_size());
    for(size_t i=0;i<module->static_data_import_count;++i) {
        const auto& ref=module->static_data_imports[i];
        // A pending data word reads null until its provider links it.
        if(ref.kind==1 || !static_ref_pending(ref)) continue;
        const uint32_t at=uint32_t((uint64_t(ref.address)+ref.addend)&~uint64_t(page-1));
        if(guest_process_current() || at<module->base+module->size && module->base<at+page) return false;
        if(!apply) { if(ps3_native_guest_range_backed(at,page)) return false; continue; }
        if(vm_protect(at,page,0,0,0) && !host_page_inaccessible(at)) return false;
    }
    return true;
}
static bool static_data_ready(const NativeLleModule* module, bool check_code, bool require_started) {
    for(size_t i=0;i<module->static_data_import_count;++i) {
        // A consumer may itself load, start, stop and unload the provider of an optional reference.
        const auto& ref=module->static_data_imports[i];bool found=false;
        for(size_t j=0;j<loaded_count.load(std::memory_order_acquire);++j) {
            const auto& provider=loaded[j];
            if(!provider.mapped.load(std::memory_order_acquire) ||
               (require_started && provider.started.load(std::memory_order_acquire)!=2 &&
                !ref.optional)) continue;
            const auto* symbol=find_data(provider.module,ref.library,ref.nid);
            if(!symbol) continue;
            const auto* hash=provider.module->original_sha256;
            const uint64_t value=uint64_t(ref.address)+ref.addend;
            if(!hash || std::strcmp(hash,ref.provider_sha256) || symbol->address!=ref.address ||
               value>=uint64_t(provider.module->base)+provider.module->size ||
               !ps3_native_guest_range_backed(uint32_t(value),1)) return false;
            found=true;break;
        }
        if(!found)if(const auto* provider=lle_state().elf_provider.load(std::memory_order_acquire);
            provider && !std::strcmp(provider->original_sha256,ref.provider_sha256)) {
            for(size_t j=0;j<provider->data_export_count;++j) {
                const auto& symbol=provider->data_exports[j];
                if(symbol.nid==ref.nid && symbol.address==ref.address && !std::strcmp(symbol.library,ref.library) &&
                   elf_data_range(provider,uint64_t(ref.address)+ref.addend) &&
                   ps3_native_guest_range_backed(ref.address+ref.addend,1) &&
                   ppu_prx_registered_export(ref.library,ref.nid,ref.address,1)) {found=true;break;}
            }
        }
        if(!found && main_elf_export(ref)) found=true;
        if(!found && static_ref_pending(ref)) continue;
        // A data word belongs to the guest once mapped; only code must stay as prepared.
        if(!found || (check_code && ref.kind!=1 && vm_read32(ref.slot-2)!=be32(module->image+ref.slot-module->base-2))) return false;
    }
    return true;
}
static void bind_data(uint32_t slot, uint32_t value) {
    const uint8_t bytes[] = {uint8_t(value >> 24), uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)};
    ppu_write_coherent(slot, bytes, sizeof bytes);
}
static int activate_module(Resident&);
[[noreturn]] static void prx_blocked(const char* reason);
static bool exports_library(const NativeLleModule* m) { return m->export_count || m->data_export_count; }
static int register_module(const NativeLleModule* m, bool activate) {
    const size_t count = loaded_count.load(std::memory_order_acquire);
    for (size_t i = 0; i < count; ++i) if (loaded[i].module == m) return !activate || activate_module(loaded[i]);
    if (count == loaded.size()) return 0;
    if (!m || !m->name || !m->library || !m->image || !m->functions || (m->export_count && !m->exports) ||
        !m->base || m->size < 8 || (uint64_t)m->base + m->size > 0x100000000ull ||
        !m->function_count || m->function_count > 65536 ||
        (!m->export_count && !m->data_export_count && !(m->start_opd && m->execution_tracked)) || m->export_count > 4096) return 0;
    if (process_crt(m) && (std::strcmp(m->name, "liblv2") || !m->start_opd)) return 0;
    if (m->additional_library_count > 32 || (m->additional_library_count && !m->additional_libraries)) return 0;
    for (size_t i = 0; i < m->additional_library_count; ++i) {
        const char* name = m->additional_libraries[i];
        if (!name || !*name || std::strlen(name) > 255 || !std::strcmp(name, m->library)) return 0;
        for (size_t j = 0; j < i; ++j) if (!std::strcmp(name, m->additional_libraries[j])) return 0;
    }
    const uint64_t end = (uint64_t)m->base + m->size;
    // Prepared C++ calls retain their image identity across unload/reload.
    for (size_t i=0;i<count;++i) {
        const auto* other=loaded[i].module;
        if (m->base<uint64_t(other->base)+other->size && other->base<end) return 0;
    }
    if (m->data_export_count > 4096 || m->data_import_count > 4096 ||
        (m->data_export_count && !m->data_exports) || (m->data_import_count && !m->data_imports)) return 0;
    for (size_t i = 0; i < m->data_export_count; ++i) {
        const auto& e = m->data_exports[i];
        if (!e.library || !has_library(m, e.library) || e.address < m->base || e.address >= end) return 0;
        for (size_t j = 0; j < i; ++j)
            if (e.nid == m->data_exports[j].nid && !std::strcmp(e.library, m->data_exports[j].library)) return 0;
        for (size_t j = 0; j < count; ++j) if (find_data(loaded[j].module, e.library, e.nid)) return 0;
    }
    for (size_t i = 0; i < m->data_import_count; ++i) {
        const auto& e = m->data_imports[i];
        if (!e.library || !*e.library || std::strlen(e.library) > 255 || (e.slot & 3) ||
            e.slot < m->base || uint64_t(e.slot) + 4 > end) return 0;
        for (size_t j = 0; j < i; ++j) if (e.slot == m->data_imports[j].slot) return 0;
    }
    if(m->static_data_import_count>4096 || (m->static_data_import_count &&
       (!m->static_data_imports || !m->execution_tracked || !source_hash(m->original_sha256))) ||
       (m->original_sha256 && !source_hash(m->original_sha256))) return 0;
    for(size_t i=0;i<m->static_data_import_count;++i) {
        const auto& ref=m->static_data_imports[i];const uint64_t value=uint64_t(ref.address)+ref.addend;
        if(!ref.library || !*ref.library || std::strlen(ref.library)>255 || !source_hash(ref.provider_sha256) ||
           ref.addend>INT32_MAX || value>UINT32_MAX || (ref.kind!=1 && ref.kind!=4 && ref.kind!=6)) return 0;
        const uint32_t width=ref.kind==1 ? 4 : 2;
        for(size_t j=0;j<i;++j) if(ref.slot==m->static_data_imports[j].slot) return 0;
        for(size_t j=0;j<m->data_import_count;++j)
            if(ref.slot<uint64_t(m->data_imports[j].slot)+4 && m->data_imports[j].slot<uint64_t(ref.slot)+width) return 0;
        if(ref.kind==1) {
            if((ref.slot&3) || ref.slot<m->base || uint64_t(ref.slot)+4>end || ref.immediate!=value ||
               be32(m->image+ref.slot-m->base)!=value) return 0;
            continue;
        }
        if((ref.slot&3)!=2 || ref.slot<uint64_t(m->base)+2 || uint64_t(ref.slot)+2>end) return 0;
        const auto* instruction=m->image+ref.slot-m->base-2;const auto opcode=be32(instruction)>>26;
        const auto immediate=uint32_t(ref.kind==6 ? ((value+0x8000)>>16)&0xffff : value&0xffff);
        if((ref.kind==6 && opcode!=15) || (ref.kind==4 && opcode!=14 && !(opcode>=32 && opcode<=55)) ||
           ref.immediate!=immediate || ((uint32_t(instruction[2])<<8)|instruction[3])!=immediate) return 0;
    }
    for (size_t i = 0; i < m->function_count; ++i) {
        const auto& f = m->functions[i];
        if (!f.entry || (f.address & 3) || f.address < m->base || f.address >= end ||
            (i && m->functions[i - 1].address >= f.address)) return 0;
    }
    for (size_t i = 0; i < m->export_count; ++i) {
        const auto& e = m->exports[i];
        if (e.opd < m->base || (uint64_t)e.opd + 8 > end || (e.opd & 3) ||
            (i && m->exports[i - 1].nid >= e.nid)) return 0;
        const auto code = be32(m->image + e.opd - m->base);
        bool prepared = false;
        for (size_t j = 0; j < m->function_count; ++j) prepared |= m->functions[j].address == code;
        if (!prepared) return 0;
        for (size_t j = 0; j < count; ++j) if (find_export(loaded[j].module, e.nid)) return 0;
    }
    for (size_t i = 0; i < count; ++i) {
        const auto* previous = loaded[i].module;
        if (m->base < uint64_t(previous->base) + previous->size && previous->base < end) return 0;
        // LV2 4.93 0x84374 compares exported libraries, never module names: the
        // original XMB categories are resident together under a single name.
        if (!exports_library(m) && !exports_library(previous)) continue;
        if (has_library(previous, m->library) || !std::strncmp(m->name, previous->name, 28)) return 0;
        for (size_t j = 0; j < m->additional_library_count; ++j)
            if (has_library(previous, m->additional_libraries[j])) return 0;
    }
    if (m->start_opd) {
        if (m->start_opd < m->base || (uint64_t)m->start_opd + 8 > end || (m->start_opd & 3)) return 0;
        const auto code = be32(m->image + m->start_opd - m->base);
        bool prepared = false;
        for (size_t i = 0; i < m->function_count; ++i) prepared |= m->functions[i].address == code;
        if (!prepared) return 0;
    }
    loaded[count].module = m;
    loaded[count].started.store(activate && !m->start_opd ? 2 : 0, std::memory_order_relaxed);
    loaded_count.store(count + 1, std::memory_order_release);
    if (activate && !activate_module(loaded[count])) {
        loaded_count.store(count, std::memory_order_release); loaded[count].module = nullptr; return 0;
    }
    return 1;
}
extern "C" int ps3_native_lle_load(const NativeLleModule* m) { return register_module(m, true); }
static int activate_module(Resident& resident) {
    if (resident.mapped.load(std::memory_order_acquire)) return 1;
    const auto* m = resident.module;
    if(!static_data_ready(m,false,false) || !guard_pending(m,false)) return 0;
    // A provider that links pending references must be the prepared one.
    for(size_t j=0;j<loaded_count.load(std::memory_order_acquire);++j) {
        const auto* consumer=loaded[j].module;
        if(consumer==m || !loaded[j].mapped.load(std::memory_order_acquire)) continue;
        for(size_t i=0;i<consumer->static_data_import_count;++i) {
            const auto& ref=consumer->static_data_imports[i];
            if(!has_library(m,ref.library)) continue;
            const auto* symbol=find_data(m,ref.library,ref.nid);
            if(!symbol || symbol->address!=ref.address || !m->original_sha256 ||
               std::strcmp(m->original_sha256,ref.provider_sha256)) return 0;
        }
    }
    if (!ppu_register_image_region(m->base, m->size)) return 0;
    std::memcpy((guest_process_current() ? guest_process_base() : vm_base) + m->base, m->image, m->size);
    for (size_t i = 0; i < m->function_count; ++i)
        ppu_register_function(m->functions[i].address, m->functions[i].entry);
    resident.mapped.store(true, std::memory_order_release);
    if(!guard_pending(m,true)) prx_blocked("pending static data provider page cannot be guarded");
    const size_t count = loaded_count.load(std::memory_order_acquire);
    for (size_t i = 0; i < m->static_data_import_count; ++i)
        if (const auto& ref = m->static_data_imports[i]; ref.kind==1 && static_ref_pending(ref)) bind_data(ref.slot, 0);
    for (size_t i = 0; i < m->data_import_count; ++i) {
        const auto& ref = m->data_imports[i];
        uint32_t target = 0;
        for (size_t j = 0; j < count; ++j)
            if (loaded[j].mapped.load(std::memory_order_acquire)) if (const auto* e = find_data(loaded[j].module, ref.library, ref.nid)) target = e->address;
        // Preparation accepts only optional data imports (attributes 9), ADDR32,
        // zero addend and writable data slots. An absent weak export links null.
        bind_data(ref.slot, target);
    }
    for (size_t j = 0; j < count; ++j) {
        const auto* previous = loaded[j].module;
        if (previous == m || !loaded[j].mapped.load(std::memory_order_acquire)) continue;
        for (size_t i = 0; i < previous->data_import_count; ++i) {
            const auto& ref = previous->data_imports[i];
            if (const auto* e = find_data(m, ref.library, ref.nid)) bind_data(ref.slot, e->address);
        }
        for (size_t i = 0; i < previous->static_data_import_count; ++i) {
            const auto& ref = previous->static_data_imports[i];
            if (ref.kind==1 && ref.optional && has_library(m, ref.library)) bind_data(ref.slot, ref.immediate);
        }
    }
    std::fprintf(stderr, "[native-lle] loaded %s library=%s base=0x%08X bytes=%u exports=%zu data_exports=%zu data_refs=%zu\n",
        m->name, m->library, m->base, m->size, m->export_count, m->data_export_count, m->data_import_count);
    return 1;
}
extern "C" int ps3_native_lle_owns(uint32_t nid) {
    return resolve_export(lle_state(), nid).entry != nullptr;
}
extern "C" int ps3_native_lle_library(const char* library) {
    for (size_t i = 0; library && i < loaded_count.load(std::memory_order_acquire); ++i)
        if (has_library(loaded[i].module, library)) return 1;
    return 0;
}
// A PRX has one executable and one writable segment; its descriptors open the latter.
extern "C" int ps3_native_prx_writable_page(uint32_t address) {
    for (size_t i=0;i<loaded_count.load(std::memory_order_acquire);++i) {
        const auto* m=loaded[i].module;
        if (!loaded[i].mapped.load(std::memory_order_acquire) || address<m->base || address-m->base>=m->size) continue;
        uint32_t first=m->start_opd ? m->start_opd : UINT32_MAX;
        for (size_t j=0;j<m->export_count;++j) if (m->exports[j].opd<first) first=m->exports[j].opd;
        return address>=first;
    }
    return 0;
}
extern "C" int ps3_native_lle_ready(const char* library) {
    for(size_t i=0;library && i<loaded_count.load(std::memory_order_acquire);++i)
        if(has_library(loaded[i].module,library))
            return loaded[i].mapped.load(std::memory_order_acquire) && loaded[i].started.load(std::memory_order_acquire)==2;
    return 0;
}
extern "C" int ps3_native_lle_named(const char* name) {
    for (size_t i = 0; name && i < loaded_count.load(std::memory_order_acquire); ++i)
        if (!std::strncmp(loaded[i].module->name, name, 28)) return 1;
    return 0;
}
extern "C" int ps3_native_lle_start(const char* library, ppu_context* ctx) {
    for (size_t i = 0; library && ctx && i < loaded_count.load(std::memory_order_acquire); ++i) {
        auto& entry = loaded[i]; const auto* m = entry.module;
        if (!has_library(m, library)) continue;
        if (entry.started.load(std::memory_order_acquire) == 2) return 1;
        if (process_crt(m) || !entry.filename.empty()) return 0;
        int idle = 0;
        if (!entry.started.compare_exchange_strong(idle, 1)) return 0;
        const auto* original = m->image + m->start_opd - m->base;
        if (vm_read32(m->start_opd) != be32(original) || vm_read32(m->start_opd + 4) != be32(original + 4)) {
            std::fprintf(stderr, "[native-blocked] original PRX start descriptor changed\n");
            std::fflush(stderr); ps3_native_stop();
        }
        const ppu_context saved = *ctx;
        ctx->gpr[3] = ctx->gpr[4] = 0;
        ps3_native_call_opd(ctx, m->start_opd);
        if (ctx->gpr[1] != saved.gpr[1] || ctx->gpr[13] != saved.gpr[13] || ctx->thread_id != saved.thread_id ||
            std::memcmp(ctx->gpr + 14, saved.gpr + 14, 18 * sizeof(uint64_t)) ||
            std::memcmp(ctx->fpr + 14, saved.fpr + 14, 18 * sizeof(double)) ||
            std::memcmp(ctx->vr + 20, saved.vr + 20, 12 * sizeof(ctx->vr[0])) || ((ctx->cr ^ saved.cr) & 0x00FFF000u)) {
            std::fprintf(stderr, "[native-blocked] original PRX start violated PPU ABI\n");
            std::fflush(stderr); ps3_native_stop();
        }
        const auto result = ctx->gpr[3], reserve_addr = ctx->reserve_addr, reserve_value = ctx->reserve_value;
        const auto reserve_valid = ctx->reserve_valid;
        const auto fpscr = ctx->fpscr, vscr = ctx->vscr;
        *ctx = saved;
        ctx->fpscr = fpscr; ctx->vscr = vscr;
        ctx->reserve_addr = reserve_addr; ctx->reserve_value = reserve_value; ctx->reserve_valid = reserve_valid;
        if (result != 0) {
            std::fprintf(stderr, "[native-blocked] PRX start requires lifecycle handling result=0x%llX\n", (unsigned long long)result);
            std::fflush(stderr); ps3_native_stop();
        }
        entry.started.store(2, std::memory_order_release);
        std::fprintf(stderr, "[native-lle] started library=%s opd=0x%08X\n", m->library, m->start_opd);
        return 1;
    }
    return 0;
}
extern "C" int ps3_native_lle_defer_start(const char* library) {
    for (size_t i = 0; library && i < loaded_count.load(std::memory_order_acquire); ++i)
        if (has_library(loaded[i].module, library)) {
            if (loaded[i].started.load(std::memory_order_acquire) != 0) return 0;
            loaded[i].deferred.store(true, std::memory_order_release); return 1;
        }
    return 0;
}
extern "C" int ps3_native_lle_dispatch(uint32_t nid, ppu_context* ctx) {
    auto& state = lle_state();
    const auto resolved = resolve_export(state, nid);
    if (!resolved.entry) return 0;
    auto& resident = *resolved.owner;
    const auto* m = resident.module;
    if (process_crt(m) && state.boot.phase.load(std::memory_order_acquire) == 1 &&
        resident.started.load(std::memory_order_acquire) == 1) {
        bool registered = true;
        for (size_t j = 0; j < m->export_count; ++j) {
            const auto& e = m->exports[j];
            registered &= ppu_prx_registered_export(m->library, e.nid, e.opd, 0) != 0;
        }
        for (size_t j = 0; j < m->data_export_count; ++j) {
            const auto& e = m->data_exports[j];
            registered &= ppu_prx_registered_export(e.library, e.nid, e.address, 1) != 0;
        }
        if (registered) resident.started.store(2, std::memory_order_release);
    }
    const int stage = resident.started.load(std::memory_order_acquire);
    if (stage != 2 && !(stage == 1 && resident.linked.load(std::memory_order_acquire))) {
        std::fprintf(stderr, "[native-blocked] PRX export called before original library linkage library=%s nid=0x%08X state=%d\n",m->library,nid,stage);
        std::fflush(stderr); ps3_native_stop();
    }
    const auto* e = resolved.entry;
    const auto code = vm_read32(e->opd), toc = vm_read32(e->opd + 4);
    const auto* original = m->image + e->opd - m->base;
    if (code != be32(original) || toc != be32(original + 4)) {
        std::fprintf(stderr, "[native-blocked] original PRX export descriptor changed nid=0x%08X\n", nid);
        std::fflush(stderr); ps3_native_stop();
    }
    // Original import stubs save the caller's TOC before jumping through the OPD.
    // The caller still executes ld r2,0x28(r1), even when the stub was lifted by NID.
    const uint64_t sp = ctx->gpr[1], saved_toc = ctx->gpr[2];
    if (sp > UINT32_MAX - 0x30u || (sp & 15) || !ps3_native_guest_range_backed((uint32_t)sp + 0x28, 8)) {
        std::fprintf(stderr, "[native-blocked] original PRX import needs a valid caller frame\n");
        std::fflush(stderr); ps3_native_stop();
    }
    uint8_t toc_bytes[8];
    for (unsigned i=0; i<8; ++i) toc_bytes[i] = uint8_t(saved_toc >> (56-i*8));
    ppu_write_coherent((uint32_t)sp + 0x28, toc_bytes, 8);
    const auto input_output=ctx->gpr[4];
    const auto original_arg0=ctx->gpr[3];
    static const char* trace_library=std::getenv("PS3_NATIVE_PRX_TRACE");
    static std::atomic<unsigned> trace_count{0};
    const bool trace=trace_library && !std::strcmp(trace_library,m->library) && trace_count.fetch_add(1)<64;
    if(trace) std::fprintf(stderr,"[native-prx-trace] enter %s nid=%08X tid=%llu lr=%08X args=%llX,%llX,%llX,%llX,%llX\n",
        m->library,nid,(unsigned long long)ctx->thread_id,(uint32_t)ctx->lr,(unsigned long long)ctx->gpr[3],
        (unsigned long long)ctx->gpr[4],(unsigned long long)ctx->gpr[5],(unsigned long long)ctx->gpr[6],(unsigned long long)ctx->gpr[7]);
    input_original_hook(m,nid,ctx,false);
    const bool destroying_taskset=!std::strcmp(m->library,"cellSpurs") && nid==0x1EA5E4CFu && original_arg0<=UINT32_MAX;
    if(destroying_taskset) ps3_native_spurs_observe_taskset(uint32_t(original_arg0),0,2);
    try { ps3_native_call_opd(ctx, e->opd); }
    catch(...) { if(destroying_taskset) ps3_native_spurs_observe_taskset(uint32_t(original_arg0),0,3);throw; }
    if(destroying_taskset) ps3_native_spurs_observe_taskset(uint32_t(original_arg0),0,uint32_t(ctx->gpr[3])?3:0);
    if(!std::strcmp(m->library,"cellSpurs") && !uint32_t(ctx->gpr[3])) {
        if(nid==0x52CC6C82u || nid==0xC10931CBu || nid==0x4A6465E3u) {
            if(input_output>UINT32_MAX || original_arg0>UINT32_MAX) ps3_native_stop();
            ps3_native_spurs_observe_taskset(uint32_t(input_output),uint32_t(original_arg0),1);
        }
    }
    if(trace) std::fprintf(stderr,"[native-prx-trace] return %s nid=%08X result=%llX\n",m->library,nid,(unsigned long long)ctx->gpr[3]);
    input_original_hook(m,nid,ctx,true);
    input_original_result(m,nid,ctx,input_output);
    return 1;
}
extern "C" void ps3_native_lle_start_all(ppu_context* ctx) {
    for (size_t i = 0; i < loaded_count.load(std::memory_order_acquire); ++i)
        if (!process_crt(loaded[i].module) && loaded[i].filename.empty() && !loaded[i].deferred.load(std::memory_order_acquire) &&
            !ps3_native_lle_start(loaded[i].module->library, ctx)) {
            std::fprintf(stderr, "[native-blocked] prepared PRX startup failed\n");
            std::fflush(stderr); ps3_native_stop();
        }
}
extern "C" int ps3_native_lle_process_boot(ppu_context* ctx, uint32_t opd, uint32_t code, uint32_t toc, uint32_t stack_bottom) {
    Resident* crt = nullptr;
    for (size_t i = 0; i < loaded_count.load(std::memory_order_acquire); ++i)
        if (process_crt(loaded[i].module)) crt = &loaded[i];
    if (!crt) return 0;
    if (!ctx || process_boot.phase.load() || !ctx->thread_id || (opd & 3) ||
        !ps3_native_guest_range_backed(opd, 8) || vm_read32(opd) != code || vm_read32(opd + 4) != toc ||
        ctx->gpr[1] > UINT32_MAX || (ctx->gpr[1] & 15) || ctx->gpr[1] < stack_bottom ||
        !ps3_native_guest_range_backed((uint32_t)ctx->gpr[1], 0x80)) {
        std::fprintf(stderr, "[native-blocked] invalid process CRT entry contract\n"); std::fflush(stderr); ps3_native_stop();
    }
    if (!activate_module(*crt)) {
        std::fprintf(stderr, "[native-blocked] original CRT image cannot be mapped\n"); std::fflush(stderr); ps3_native_stop();
    }
    const auto* m = crt->module;
    const auto* original = m->image + m->start_opd - m->base;
    if (vm_read32(m->start_opd) != be32(original) || vm_read32(m->start_opd + 4) != be32(original + 4)) {
        std::fprintf(stderr, "[native-blocked] original process CRT descriptor changed\n"); std::fflush(stderr); ps3_native_stop();
    }
    int idle = 0;
    if (!crt->started.compare_exchange_strong(idle, 1)) {
        std::fprintf(stderr, "[native-blocked] process CRT already started\n"); std::fflush(stderr); ps3_native_stop();
    }
    process_boot.crt = crt; process_boot.context = ctx; process_boot.thread = ctx->thread_id;
    process_boot.initial_sp = ctx->gpr[1]; process_boot.stack_bottom = stack_bottom;
    process_boot.opd = opd; process_boot.code = code; process_boot.toc = toc;
    process_boot.phase.store(1, std::memory_order_release);
    ctx->gpr[11] = opd;
    ctx->gpr[2] = vm_read32(m->start_opd + 4);
    ctx->ctr = vm_read32(m->start_opd);
    std::fprintf(stderr, "[native-lle] process CRT library=%s entry=0x%08X game=0x%08X\n", m->library, (uint32_t)ctx->ctr, code);
    ps3_indirect_call(ctx);
    while (g_trampoline_fn) { auto next = g_trampoline_fn; g_trampoline_fn = nullptr; next(ctx); }
    std::fprintf(stderr, "[native-blocked] process CRT returned without process exit\n"); std::fflush(stderr); ps3_native_stop();
}
extern "C" void ps3_native_lle_crt_target(ppu_context* ctx, uint32_t target) {
    const int phase = process_boot.phase.load(std::memory_order_acquire);
    if (!phase || target != process_boot.code) return;
    if (phase != 1 || ctx != process_boot.context || ctx->thread_id != process_boot.thread ||
        ctx->gpr[2] != process_boot.toc || ctx->gpr[1] > process_boot.initial_sp ||
        ctx->gpr[1] < process_boot.stack_bottom || (ctx->gpr[1] & 15) ||
        !ps3_native_guest_range_backed((uint32_t)ctx->gpr[1], 0x80) ||
        !ctx->gpr[13] || ctx->gpr[13] > UINT32_MAX ||
        (!ps3_native_guest_range_backed((uint32_t)ctx->gpr[13], 1) &&
         (ctx->gpr[13] < 0x7000 || !ps3_native_guest_range_backed((uint32_t)ctx->gpr[13] - 0x7000, 0x30))) ||
        vm_read32(process_boot.opd) != target || vm_read32(process_boot.opd + 4) != process_boot.toc) {
        std::fprintf(stderr, "[native-blocked] invalid or repeated process CRT handoff\n"); std::fflush(stderr); ps3_native_stop();
    }
    process_boot.crt->started.store(2, std::memory_order_release);
    process_boot.phase.store(2, std::memory_order_release);
    ps3_native_lle_start_all(ctx);
    std::fprintf(stderr, "[native-lle] process CRT handed off to EBOOT code=0x%08X thread=%llu tls=0x%08X\n",
        target, (unsigned long long)ctx->thread_id, (uint32_t)ctx->gpr[13]);
}
extern "C" void ps3_native_call_opd(ppu_context* ctx, uint32_t opd) {
    if (!ctx || (opd & 3) || !ps3_native_guest_range_backed(opd, 8)) {
        std::fprintf(stderr, "[native-blocked] invalid synchronous guest OPD=0x%08X\n", opd);
        std::fflush(stderr); ps3_native_stop();
    }
    struct Restore {
        ppu_context* ctx;
        uint64_t toc;
        ppu_context* active;
        void (*trampoline)(void*);
        int exceptions;
        ~Restore() {
            const bool unwinding = std::uncaught_exceptions() > exceptions;
            if (!unwinding) ctx->gpr[2] = toc;
            g_active_ctx = active;
            g_trampoline_fn = unwinding ? nullptr : trampoline;
        }
    } restore{ctx, ctx->gpr[2], g_active_ctx, g_trampoline_fn, std::uncaught_exceptions()};
    const auto return_pc = ctx->lr, return_stack = ctx->gpr[1], return_thread = ctx->thread_id;
    g_trampoline_fn = nullptr;
    ctx->gpr[2] = vm_read32(opd + 4);
    ctx->ctr = vm_read32(opd);
    ps3_indirect_call(ctx);
    ppu_aot_check_return(ctx, return_pc, return_stack, return_thread);
}

extern "C" int ps3_native_prx_prepare(const NativePrxIdentity* identity) {
    if (!identity || !identity->module || !identity->filename) return 0;
    const std::string filename(identity->filename);
    if (filename.size() < 6 || filename.size() > 100 || !filename.ends_with(".sprx")) return 0;
    for (const unsigned char c : filename)
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != '_' && c != '.') return 0;
    const auto* m = identity->module;
    const std::string path = identity->guest_path ? identity->guest_path : "/dev_flash/sys/external/" + filename;
    if (path != "/dev_flash/sys/external/" + filename && path != "/dev_flash/sys/internal/" + filename &&
        path != "/dev_flash/vsh/module/" + filename) return 0;
    if (identity->memory_bytes && (identity->memory_bytes & 0xFFFF)) return 0;
    if (!identity->exports_begin || identity->exports_begin < m->base || identity->exports_end < identity->exports_begin ||
        uint64_t(identity->exports_end) > uint64_t(m->base) + m->size) return 0;
    if (identity->imports_begin && (identity->imports_begin < m->base || identity->imports_end < identity->imports_begin ||
        (identity->imports_end - identity->imports_begin) % 0x2C || uint64_t(identity->imports_end) > uint64_t(m->base) + m->size)) return 0;
    auto& state = lle_state(); std::lock_guard lock(state.mutex);
    Resident* found = nullptr;
    for (size_t i = 0; i < loaded_count.load(); ++i) {
        if (loaded[i].filename == filename) return 0;
        if (loaded[i].module == identity->module) found = &loaded[i];
    }
    if (!found) {
        if (!register_module(identity->module, false)) return 0;
        found = &loaded[loaded_count.load() - 1];
    }
    if (!found->filename.empty() || found->started.load() == 1) return 0;
    if (identity->stop_opd) {
        const uint32_t opd=identity->stop_opd;
        if ((opd&3) || opd<m->base || uint64_t(opd)+8>uint64_t(m->base)+m->size) return 0;
        bool prepared=false;
        for (size_t i=0;i<m->function_count;++i) prepared|=m->functions[i].address==be32(m->image+opd-m->base);
        if (!prepared) return 0;
    }
    found->filename = filename; found->lifecycle_supported = identity->lifecycle_supported;
    found->guest_path = path; found->memory_bytes = identity->memory_bytes;
    found->stop_opd=identity->stop_opd;
    found->attributes=identity->attributes;
    found->exports_begin = identity->exports_begin; found->exports_end = identity->exports_end;
    found->imports_begin = identity->imports_begin; found->imports_end = identity->imports_end;
    found->started.store(0, std::memory_order_release);
    return 1;
}
[[noreturn]] static void prx_blocked(const char* reason) {
    std::fprintf(stderr, "[native-blocked] LV2 PRX lifecycle: %s\n", reason);
    std::fflush(stderr); ps3_native_stop();
}
extern "C" void ps3_native_prx_import(const char* library,uint16_t version,uint32_t nid,ppu_context* ctx) {
    uint32_t opd=0;
    const int linked=ppu_prx_resolve_import(library,version,nid,&opd);
    if (linked<0) prx_blocked("registered original library cannot satisfy import/version");
    if (!linked) { ps3_hle_call(nid,ctx); return; }
    const uint64_t sp=ctx->gpr[1], toc=ctx->gpr[2];
    if (sp>UINT32_MAX-0x30u || (sp&15) || !ps3_native_guest_range_backed((uint32_t)sp+0x28,8))
        prx_blocked("original import requires a valid caller frame");
    vm_write64((uint32_t)sp+0x28,toc);
    const NativeLleModule* module=nullptr;
    if(!std::strcmp(library,"sys_io")) for(size_t i=0;i<loaded_count.load();++i)
        if(opd>=loaded[i].module->base && uint64_t(opd)+8<=uint64_t(loaded[i].module->base)+loaded[i].module->size) { module=loaded[i].module;break; }
    const auto input_output=ctx->gpr[4];
    input_original_hook(module,nid,ctx,false);
    ps3_native_call_opd(ctx,opd);
    input_original_hook(module,nid,ctx,true);
    input_original_result(module,nid,ctx,input_output);
}
static bool read_prx_path(uint64_t address, std::string& path) {
    for (uint64_t i = 0; i < 1024; ++i) {
        if (address + i > UINT32_MAX || !ps3_native_guest_range_backed((uint32_t)(address + i), 1)) return false;
        const char c = (char)vm_read8((uint32_t)(address + i));
        if (!c) return true;
        path += c;
    }
    prx_blocked("load path length requires audit"); return false;
}
extern "C" int ppu_prx_resident_registered(const char*);
extern "C" int64_t ps3_native_prx_get_module_id_by_name(ppu_context* ctx) {
    // Retail 4.93 0x80938/0x82840: name only; trailing arguments are ignored.
    if (!ctx->gpr[3]) return (int32_t)CELL_EINVAL;
    std::string name;
    if (!read_prx_path(ctx->gpr[3],name)) return (int32_t)CELL_EPERM;
    auto& state=lle_state();std::lock_guard lock(state.mutex);
    uint32_t found=0;
    for (size_t i=0;i<loaded_count.load();++i) {
        const auto& module=loaded[i];
        if (!module.mapped.load() || name!=module.module->name) continue;
        if (!module.id) prx_blocked("named host-started module has no LV2 identity");
        if (found) prx_blocked("module name shared by loaded modules requires load-order lookup");
        found=module.id;
    }
    if (found) return found;
    if (ppu_prx_resident_registered(name.c_str()))
        prx_blocked("named resident ELF has no LV2 identity");
    return (int32_t)0x8001112Eu; // 0x82864: named module is absent.
}
static Resident& prepared_prx(const std::string& path) {
    if (!path.starts_with("/dev_flash/sys/external/") && !path.starts_with("/dev_flash/sys/internal/") &&
        !path.starts_with("/dev_flash/vsh/module/")) prx_blocked("unprepared load location");
    for (size_t i = 0; i < loaded_count.load(); ++i) {
        auto& module = loaded[i];
        if (module.filename.empty() || path != module.guest_path) continue;
        if (!module.lifecycle_supported) prx_blocked("module system exports require audit");
        if (module.id || module.started.load() || process_crt(module.module)) prx_blocked("repeated load/reference semantics require audit");
        return module;
    }
    std::fprintf(stderr, "[prx] unprepared request path=%s\n", path.c_str());
    prx_blocked("requested original image is not prepared");
}
static uint32_t load_prx(Resident& module) {
    if (!activate_module(module)) prx_blocked("original image mapping conflicts with live guest memory");
    const uint32_t slot = next_module_id.fetch_add(1);
    if (slot >= 8192) prx_blocked("module ID capacity exhausted");
    // 4.93 0x7F4F8/0x12600: PRX type 0x23, 7-bit bucket, 6-bit slot.
    // Handles are never reused in this supported lifecycle; generation remains zero.
    const uint32_t id = module_id(slot);
    module.id = id;
    std::fprintf(stderr, "[prx] LV2 loaded prepared original %s id=%u\n", module.filename.c_str(), id);
    return id;
}
extern "C" int64_t ps3_native_prx_load(ppu_context* ctx) {
    if (ctx->gpr[4] || ctx->gpr[5]) prx_blocked("load flags/options require audit");
    std::string path;
    if (!read_prx_path(ctx->gpr[3], path)) return (int32_t)CELL_EFAULT;
    auto& state = lle_state(); std::lock_guard lock(state.mutex);
    return load_prx(prepared_prx(path));
}
extern "C" int64_t ps3_native_prx_load_on_container(ppu_context* ctx) {
    // Retail 4.93 0x80588/0x88C04: path, container, flags. Privileged flag 1
    // and nonzero options remain blocked until their callers are audited.
    if (ctx->gpr[5] || ctx->gpr[6]) prx_blocked("container load flags/options require audit");
    std::string path;
    if (!read_prx_path(ctx->gpr[3],path)) return (int32_t)CELL_EFAULT;
    auto& state=lle_state(); std::lock_guard lock(state.mutex);
    auto& module=prepared_prx(path);
    if (!module.memory_bytes) prx_blocked("original image backing geometry requires audit");
    uint32_t reservation=0;
    const int32_t error=sys_memory_charge_image((uint32_t)ctx->gpr[4],module.memory_bytes,&reservation);
    if (error) return error;
    if (!activate_module(module)) {
        sys_memory_release_image(reservation);
        prx_blocked("original image mapping conflicts with live guest memory");
    }
    module.memory_charge=reservation;
    return load_prx(module);
}
extern "C" int64_t ps3_native_prx_load_list(ppu_context* ctx) {
    const int32_t count = (int32_t)ctx->gpr[3];
    if (count <= 0 || count > 64) prx_blocked("batch count requires audit");
    if (ctx->gpr[5] || ctx->gpr[6]) prx_blocked("batch flags/options require audit");
    const uint64_t paths = ctx->gpr[4];
    if (paths > UINT32_MAX || !ps3_native_guest_range_backed((uint32_t)paths, (uint32_t)count*8)) return (int32_t)CELL_EFAULT;
    std::vector<std::string> names((size_t)count);
    for (int32_t i=0; i<count; ++i)
        if (!read_prx_path(vm_read64(paths + (uint32_t)i*8), names[i])) return (int32_t)CELL_EFAULT;
    auto& state = lle_state(); std::lock_guard lock(state.mutex);
    std::vector<Resident*> modules;
    for (const auto& name : names) {
        auto* module = &prepared_prx(name);
        for (auto* existing : modules) if (existing == module) prx_blocked("batch duplicate references require audit");
        modules.push_back(module);
    }
    // 4.93 0x88B08 publishes IDs only after the whole load succeeds. Mapping
    // failure stops explicitly until rollback/unload of live AOT images is audited.
    for (auto* module : modules)
        if (!activate_module(*module)) prx_blocked("batch mapping failed; rollback requires audit");
    std::vector<uint32_t> ids;
    for (auto* module : modules) ids.push_back(load_prx(*module));
    // 0x81714..0x81738 performs copy-out after loading, preserving loaded objects
    // on copy failure, and returns the copy error when the load itself succeeded.
    const uint64_t output = ctx->gpr[7];
    if (output > UINT32_MAX || !ps3_native_guest_range_backed((uint32_t)output, (uint32_t)count*4)) return (int32_t)CELL_EFAULT;
    for (int32_t i=0; i<count; ++i) bind_data((uint32_t)output + (uint32_t)i*4, ids[i]);
    return CELL_OK;
}
static void unmap_module(Resident& module) {
    if(!module.module->execution_tracked || module.active)
        prx_blocked("unload requires tracked, inactive original code");
    const auto* image=module.module;
    if(!static_data_ready(image,true,true)) prx_blocked("static data provider changed before unload");
    if(!ppu_unregister_image_region(image->base,image->size)) prx_blocked("original image unmapping failed");
    module.mapped.store(false,std::memory_order_release);
    if(module.memory_charge) { sys_memory_release_image(module.memory_charge);module.memory_charge=0; }
    std::fprintf(stderr,"[prx] LV2 unloaded original %s id=%u\n",module.filename.c_str(),module.id);
    module.id=0;module.started.store(0,std::memory_order_release);
}
static bool strongly_imported(const Resident& provider);
extern "C" int64_t ps3_native_prx_start(ppu_context* ctx) {
    // Retail 4.93 0x81358..0x81480: options are checked before ID lookup.
    if (!ctx->gpr[5] || (int32_t)ctx->gpr[3] <= 0) return (int32_t)CELL_EINVAL;
    const uint64_t option = ctx->gpr[5];
    if (option > UINT32_MAX || !ps3_native_guest_range_backed((uint32_t)option, 0x28)) return (int32_t)CELL_EFAULT;
    const uint32_t opt = (uint32_t)option;
    if (vm_read64(opt) != 0x28) prx_blocked("start option layout requires audit");
    if (ctx->gpr[4]) prx_blocked("start flags require audit");
    const uint64_t phase = vm_read64(opt + 8);
    if (phase != 1 && phase != 2) return (int32_t)0x80011001u;
    auto& state = lle_state(); std::lock_guard lock(state.mutex);
    Resident* module = nullptr;
    for (size_t i = 0; i < loaded_count.load(); ++i)
        if (loaded[i].id == (uint32_t)ctx->gpr[3]) module = &loaded[i];
    if (!module) return (int32_t)CELL_ESRCH;
    if (phase == 1) {
        if (module->started.load()) return (int32_t)0x80011001u;
        if (!ctx->thread_id) prx_blocked("start requires a guest thread");
        if (module->module->start_opd) {
            const auto* original = module->module->image + module->module->start_opd - module->module->base;
            if (vm_read32(module->module->start_opd) != be32(original) || vm_read32(module->module->start_opd + 4) != be32(original + 4))
                prx_blocked("original start descriptor changed");
        }
        // Retail 4.93 0x87B04..0x87B60 links public exports before calling module_start.
        for (uint32_t header=module->exports_begin; header<module->exports_end; header+=0x1C) {
            if (uint64_t(header)+0x1C > module->exports_end || vm_read8(header)!=0x1C)
                prx_blocked("original export header layout requires audit");
            const auto* bytes=module->module->image + header-module->module->base;
            if (std::memcmp((guest_process_current()?guest_process_base():vm_base)+header,bytes,0x1C))
                prx_blocked("original export header changed before linkage");
            if (vm_read32(header+0x10)) {
                const uint32_t count=uint32_t(vm_read16(header+6))+vm_read16(header+8)+vm_read16(header+10);
                for (const uint32_t field : {0x14u,0x18u}) {
                    const uint32_t table=vm_read32(header+field);
                    if (count && (table<module->module->base || uint64_t(table)+uint64_t(count)*4>uint64_t(module->module->base)+module->module->size ||
                        std::memcmp((guest_process_current()?guest_process_base():vm_base)+table,
                            module->module->image+table-module->module->base,size_t(count)*4)))
                        prx_blocked("original export table changed before linkage");
                }
                if (ppu_prx_register_library(header)) prx_blocked("original library link failed; rollback requires audit");
            }
        }
        module->start_thread = ctx->thread_id; module->start_context = ctx;
        module->linked.store(true, std::memory_order_release);
        module->started.store(1, std::memory_order_release);
        // 0x82288..0x82298 initializes absent !syslib entries to -1.
        const uint64_t entry = module->module->start_opd ? module->module->start_opd : UINT64_MAX;
        const uint8_t bytes[] = {uint8_t(entry >> 56),uint8_t(entry >> 48),uint8_t(entry >> 40),uint8_t(entry >> 32),
                                uint8_t(entry >> 24),uint8_t(entry >> 16),uint8_t(entry >> 8),uint8_t(entry)};
        ppu_write_coherent(opt + 0x10, bytes, 8);
        const uint8_t absent[8] = {255,255,255,255,255,255,255,255};
        ppu_write_coherent(opt + 0x20, absent, 8);
        return CELL_OK;
    }
    if (module->started.load() != 1) return (int32_t)0x80011001u;
    if (ctx != module->start_context || ctx->thread_id != module->start_thread) prx_blocked("completion from a different starter");
    const uint64_t result = vm_read64(opt + 0x18);
    if(result==1) {
        // Retail 4.93 0x87A68..0x87A80 -> 0x879E0: nonresident start
        // removes linkage (0x87790) and backing (0x87594) as stop and unload do,
        // and returns the original initializer result. Exported variables go
        // with the image, so no resident module may import them.
        if(!module->module->execution_tracked || module->active || strongly_imported(*module) ||
           module->module->data_import_count || module->module->static_data_import_count)
            prx_blocked("nonresident start requires inactive code and audited data teardown");
        if(!ppu_prx_unlink_libraries(module->exports_begin,module->exports_end))
            prx_blocked("nonresident start export unlink failed");
        module->linked.store(false,std::memory_order_release);
        unmap_module(*module);
        return 1;
    }
    if (result) {
        module->started.store(3, std::memory_order_release);
        prx_blocked("original module start failed; rollback requires audit");
    }
    module->started.store(2, std::memory_order_release);
    std::fprintf(stderr, "[prx] LV2 original start completed library=%s id=%u\n", module->module->library, module->id);
    return CELL_OK;
}
static Resident* resident_id(uint32_t id) {
    if (!id) return nullptr;
    for (size_t i=0;i<loaded_count.load();++i) if (loaded[i].id==id) return &loaded[i];
    return nullptr;
}
// Retail 4.93 0x83FA8: a linked importer without the weak attribute (0x8) keeps the
// library in use. Main ELF imports are weak by registration (ppu_prx_register_module).
static bool strongly_imported(const Resident& provider) {
    if(!exports_library(provider.module)) return false;
    for(size_t i=0;i<loaded_count.load();++i) {
        const auto& consumer=loaded[i];
        if(&consumer==&provider || !consumer.mapped.load()) continue;
        if(!consumer.imports_begin) prx_blocked("stop with a resident PRX of unverified imports requires audit");
        const auto* image=consumer.module->image;const auto base=consumer.module->base,size=consumer.module->size;
        auto uses=[&](const auto* refs,size_t count) {
            for(size_t j=0;j<count;++j) if(find_data(provider.module,refs[j].library,refs[j].nid)) return true;
            return false;
        };
        if(uses(consumer.module->data_imports,consumer.module->data_import_count))
            prx_blocked("stop with a resident variable importer requires audit");
        // Optional operands (attribute 0x8) hold nothing: the consumer keeps the linked
        // address, which faults once unmapped and is verified again on a later load.
        for(size_t j=0;j<consumer.module->static_data_import_count;++j) {
            const auto& ref=consumer.module->static_data_imports[j];
            if((!ref.optional || ref.kind==1) && find_data(provider.module,ref.library,ref.nid))
                prx_blocked("stop with a resident variable importer requires audit");
        }
        for(uint32_t header=consumer.imports_begin;header<consumer.imports_end;header+=0x2C) {
            const auto* bytes=image+header-base;const uint64_t name=uint64_t(be32(bytes+0x10))-base;
            if(bytes[0]!=0x2C || name>=size || !std::memchr(image+name,0,size-name)) prx_blocked("resident import header requires audit");
            if(!(bytes[5]&8) && has_library(provider.module,reinterpret_cast<const char*>(image+name))) return true;
        }
    }
    return false;
}
extern "C" int64_t ps3_native_prx_stop(ppu_context* ctx) {
    // Retail 4.93 0x811E0/0x88CA8: two-phase stop, original entry and result.
    const uint64_t option=ctx->gpr[5];
    if (!option) return (int32_t)CELL_EINVAL;
    if (option>UINT32_MAX || !ps3_native_guest_range_backed((uint32_t)option,0x28)) return (int32_t)CELL_EFAULT;
    if (vm_read64(option)!=0x28 || ctx->gpr[4]) prx_blocked("stop flags/option layout require audit");
    const uint64_t phase=vm_read64(option+8);
    if (phase!=1 && phase!=2) prx_blocked("stop query/cancel phase requires audit");
    auto& state=lle_state(); std::lock_guard lock(state.mutex);
    auto* module=resident_id((uint32_t)ctx->gpr[3]);
    if (!module) return (int32_t)CELL_ESRCH;
    if (module->attributes&1) return (int32_t)0x80011136u;
    if (module->attributes&~1u) prx_blocked("stop module attributes require audit");
    if (phase==1) {
        const int stage=module->started.load();
        if (stage==5) return (int32_t)0x80011135u;
        if (stage==4) return (int32_t)0x8001113Fu;
        if (stage!=2) return (int32_t)0x80011134u;
        if (!ctx->thread_id) prx_blocked("stop requires a guest thread");
        const auto* image=module->module;
        if (!image->execution_tracked || module->active)
            prx_blocked("stop requires tracked, inactive original code");
        if (image->data_import_count) prx_blocked("variable import teardown requires audit");
        // Static operands belong to the consumer image; its providers stay resident.
        for(uint32_t header=module->exports_begin;header<module->exports_end;header+=0x1C) {
            if(uint64_t(header)+0x1C>module->exports_end || vm_read8(header)!=0x1C ||
               std::memcmp((guest_process_current()?guest_process_base():vm_base)+header,
                           image->image+header-image->base,0x1C))
                prx_blocked("original export header changed before stop");
        }
        if(!static_data_ready(image,true,true)) prx_blocked("static data provider changed before stop");
        if (module->stop_opd) {
            const auto* original=module->module->image+module->stop_opd-module->module->base;
            if (vm_read32(module->stop_opd)!=be32(original) || vm_read32(module->stop_opd+4)!=be32(original+4))
                prx_blocked("original stop descriptor changed");
        }
        module->start_thread=ctx->thread_id; module->start_context=ctx;
        module->started.store(4,std::memory_order_release);
        uint8_t bytes[8]; const uint64_t opd=module->stop_opd ? module->stop_opd : UINT64_MAX;
        for (unsigned i=0;i<8;++i) bytes[i]=uint8_t(opd>>(56-i*8));
        ppu_write_coherent((uint32_t)option+0x10,bytes,8);
        memset(bytes,255,sizeof bytes); ppu_write_coherent((uint32_t)option+0x20,bytes,8);
        return CELL_OK;
    }
    if (module->started.load()!=4) prx_blocked("stop completion has no active original stop");
    if (ctx!=module->start_context || ctx->thread_id!=module->start_thread) prx_blocked("completion from a different stopper");
    if(module->active) prx_blocked("stop completion requires inactive original code");
    if(!static_data_ready(module->module,true,true)) prx_blocked("static data provider changed before stop completion");
    const int32_t result=(int32_t)vm_read64(option+0x18);
    if (result) {
        module->started.store(2,std::memory_order_release);
        return result==1 ? (int32_t)0x80011136u : CELL_OK;
    }
    if(strongly_imported(*module)) {
        module->started.store(2,std::memory_order_release);
        return (int32_t)0x8001113Eu;
    }
    if (!ppu_prx_unlink_libraries(module->exports_begin,module->exports_end))
        prx_blocked("original export unlink failed");
    module->linked.store(false,std::memory_order_release);
    module->started.store(5,std::memory_order_release);
    std::fprintf(stderr,"[prx] LV2 original stop completed library=%s id=%u\n",module->module->library,module->id);
    return CELL_OK;
}
extern "C" int64_t ps3_native_prx_unload(ppu_context* ctx) {
    // 4.93 0x87594 accepts stopped (7), loaded (2), or starting (3).
    // Only the fully stopped, execution-tracked path is implemented here.
    auto& state=lle_state(); std::lock_guard lock(state.mutex);
    auto* module=resident_id((uint32_t)ctx->gpr[3]);
    if (!module) return (int32_t)CELL_ESRCH;
    const int stage=module->started.load();
    if (stage==0 || stage==1) prx_blocked("unload of a loaded/starting image requires audit");
    if (stage!=5) return (int32_t)0x80011138u;
    unmap_module(*module);
    return CELL_OK;
}
