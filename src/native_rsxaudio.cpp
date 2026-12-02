#include "native_rsxaudio.h"
#include "../external/ps3recomp/runtime/memory/vm.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include "../external/ps3recomp/runtime/platform/win32_compat.h"
#include "../external/ps3recomp/runtime/syscalls/sys_event.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
extern "C" int ps3_native_guest_range_backed(uint32_t,uint32_t);
extern "C" void ppu_write_coherent(uint32_t,const void*,uint32_t);
extern "C" uint32_t vm_read32(uint64_t);
extern "C" int ps3_audio_output_claim_original(void);
extern "C" void ps3_audio_output_release_original(void);
extern "C" [[noreturn]] void ps3_native_stop(void);
namespace {
// This is an opaque VM allocation in the existing audio arena, not a PS3
// hardware address. HLE and original producers cannot own the arena together.
constexpr uint32_t view=VM_AUDIO_BASE, size=0x20000, control=0x1C000;
std::mutex mutex;
std::once_flag guard;
std::atomic<bool> imported{false};
std::atomic<uint64_t> owner{UINT64_MAX};
std::atomic<uintptr_t> mapping{0};
uint32_t handle=0, serial=0x60000000;
struct Queue { uint32_t id; uint64_t generation; };
std::array<Queue,3> queues{};
bool connected=false;
bool notifications_prepared=false;
uint32_t dma_armed=0;
std::unique_ptr<std::array<uint8_t,size>> storage;
[[noreturn]] void stop(const char* reason) {
    std::fprintf(stderr,"[native-blocked] RSX Audio: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
LONG WINAPI mapping_fault(EXCEPTION_POINTERS* ep) {
    const auto* record=ep->ExceptionRecord;
    if(record->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION || record->NumberParameters<2)
        return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t host=record->ExceptionInformation[1],base=mapping.load();
    if(base && host>=base && host<base+size)
        stop("access to an unimported device mapping");
    return EXCEPTION_CONTINUE_SEARCH;
}
bool output_valid(uint64_t address,uint32_t count) {
    return address && address<=UINT32_MAX && count<=UINT64_C(0x100000000)-address &&
        ps3_native_guest_range_backed((uint32_t)address,count);
}
void publish(uint32_t address,uint64_t value,unsigned count) {
    uint8_t bytes[8];for(unsigned i=0;i<count;++i) bytes[i]=uint8_t(value>>(8*(count-1-i)));
    ppu_write_coherent(address,bytes,count);
}
bool owns(uint32_t id) { return handle && id==handle && owner.load()==guest_process_current(); }
uint8_t* device_memory() { return guest_process_current() ? guest_process_base() : vm_base; }
void reset_ring(unsigned port) {
    const uint32_t ring=view+control+port*0x230;
    publish(ring+4,100,4);publish(ring+8,0,4);publish(ring+0xC,0,4);
    publish(ring+0x14,0,4);publish(ring+0x28,0,8);
    for(unsigned entry=0;entry<16;++entry) {
        const uint32_t item=ring+0x30+entry*0x20;
        publish(item,0,4);publish(item+8,0,8);publish(item+0x10,0,8);
    }
}
void revoke() {
    if (!imported.load()) return;
    // While unmapped, this storage is the sole backing. No audio consumer is
    // running yet; active DMA start remains gated in this implementation.
    std::memcpy(storage->data(),device_memory()+view,size);
    imported.store(false,std::memory_order_release);
    if (guest_process_current()) {
        if (!guest_process_unmap(view,size)) stop("cannot revoke process device mapping");
    } else if (vm_protect(view,size,0,0,0)!=CELL_OK) stop("cannot revoke shared-memory mapping");
}
}
extern "C" int ps3_native_rsxaudio_range_backed(uint32_t address,uint32_t count) {
    return imported.load(std::memory_order_acquire) && owner.load()==guest_process_current() &&
        count && address>=view && uint64_t(address)+count<=uint64_t(view)+size;
}
extern "C" int32_t ps3_native_rsxaudio_initialize(uint64_t output) {
    std::lock_guard lock(mutex);
    // Retail 4.93 0x119F34 rejects a second initialized hardware context.
    if (handle) return int32_t(CELL_EINVAL);
    if (!output_valid(output,4)) return int32_t(CELL_EFAULT);
    auto next=std::unique_ptr<std::array<uint8_t,size>>(new(std::nothrow) std::array<uint8_t,size>{});
    if (!next) return int32_t(CELL_ENOMEM);
    if (serial==UINT32_MAX) stop("handle namespace exhausted");
    if (!ps3_audio_output_claim_original()) stop("another producer owns the host audio output");
    std::call_once(guard,[] {
        if(!AddVectoredExceptionHandler(1,mapping_fault)) stop("mapping fault guard unavailable");
    });
    // Page protection covers inline PPU accesses, SPU DMA and direct host
    // pointers without turning a backing query into a guest memory access.
    if(!guest_process_current() && (vm_commit(view,size)!=CELL_OK || vm_protect(view,size,0,0,0)!=CELL_OK))
        stop("cannot protect the unimported device mapping");
    if(!guest_process_retain(guest_process_current())) stop("device owner is unavailable");
    mapping.store((uintptr_t)device_memory()+view);
    // Retail 4.93 0xED514..0xED568: the control block is cleared, then
    // +0x6CC = 0x8000 and +0x6D0 = 0xDEADBEEF. These are initialization
    // fields, not fabricated sample counters or completion timestamps.
    const uint8_t flags[]={0,0,0x80,0},priority[]={0xDE,0xAD,0xBE,0xEF};
    std::memcpy(next->data()+control+0x6CC,flags,4);
    std::memcpy(next->data()+control+0x6D0,priority,4);
    storage=std::move(next);owner.store(guest_process_current());handle=++serial;
    publish((uint32_t)output,handle,4);
    return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_import(uint32_t id,uint64_t output) {
    std::lock_guard lock(mutex);
    if (!owns(id)) return int32_t(CELL_ESRCH);
    if (!output_valid(output,8)) return int32_t(CELL_EFAULT);
    if (imported.load()) stop("repeated import needs verified alias/reference semantics");
    if (guest_process_current()) {
        if (!guest_process_map_private(view,size)) return int32_t(CELL_ENOMEM);
    } else if (vm_commit(view,size)!=CELL_OK || vm_protect(view,size,1,1,0)!=CELL_OK)
        return int32_t(CELL_ENOMEM);
    std::memcpy(device_memory()+view,storage->data(),size);
    imported.store(true,std::memory_order_release);
    // 0xED700 maps the actual backing with read/write flags and copies a u64.
    publish((uint32_t)output,view,8);return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_unimport(uint32_t id,uint64_t address) {
    std::lock_guard lock(mutex);
    if (!owns(id)) return int32_t(CELL_ESRCH);
    // 0xEC480 reads the caller's u64; 0xED5B4 revokes the object's stored
    // mapping rather than comparing this argument's value.
    if (!output_valid(address,8)) return int32_t(CELL_EFAULT);
    if (connected) stop("unimport while connected requires device-consumer synchronization");
    if (!imported.load()) stop("repeated unimport requires the original mapping-state error");
    revoke();return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_finalize(uint32_t id) {
    std::lock_guard lock(mutex);
    if (!owns(id)) return int32_t(CELL_ESRCH);
    if (connected) stop("finalize requires closing the active device connection");
    revoke();handle=0;
    if(!guest_process_release(owner.load())) stop("device owner lifetime mismatch");
    owner.store(UINT64_MAX);mapping.store(0);storage.reset();
    ps3_audio_output_release_original();return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_connect(uint32_t id) {
    std::lock_guard lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    if(connected) stop("repeated connection requires verified port-replacement semantics");
    if(!imported.load()) stop("connection without imported control memory requires integration");
    // Retail 4.93 0xECD9C..0xECE10 resolves three real LV2 queue IDs.
    std::array<Queue,3> next{};
    for(unsigned i=0;i<3;++i) {
        next[i].id=vm_read32(view+control+0x694+i*0x14);
        next[i].generation=sys_event_queue_owned_generation(next[i].id);
        if(!next[i].generation) return int32_t(CELL_ESRCH);
    }
    // 0xED218..0xED2AC and 0x1051D0 initialize DMA addresses, not read
    // positions, valid bits, sample counts or timestamps. The existing VM
    // audio arena is the real DMA backing in this runtime (no physical MMIO).
    for(unsigned port=0;port<3;++port) {
        const uint32_t ring=view+control+port*0x230;
        publish(ring+4,100,4);
        publish(ring+0x20,view+0x18000,4);
        for(unsigned entry=0;entry<16;++entry) {
            const uint32_t offset=port==0?entry*0x1000:0x10000+(port-1)*0x4000+entry*0x400;
            publish(ring+0x4C+entry*0x20,view+offset,4);
        }
    }
    queues=next;connected=true;return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_disconnect(uint32_t id) {
    std::lock_guard lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    if(!connected) stop("closing an absent connection requires verified port-state semantics");
    // Retire notification routes; no host playback consumer is active yet.
    dma_armed=0;notifications_prepared=false;queues={};connected=false;return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_prepare(uint32_t id) {
    std::lock_guard lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    if(!connected || !imported.load()) stop("prepare requires a connected device");
    if(notifications_prepared) stop("repeated preparation requires verified interrupt-thread semantics");
    for(const auto& queue:queues)
        if(sys_event_queue_owned_generation(queue.id)!=queue.generation)
            stop("notification queue was destroyed or replaced");
    // 0xED138 -> 0x119604 prepares interrupt delivery. Retain its queue
    // identities without launching a dummy task. Arming DMA emits its original
    // prefill request; playback completions require a real consumption producer.
    notifications_prepared=true;
    return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_start(uint32_t id) {
    std::lock_guard lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    if(!notifications_prepared || !imported.load()) stop("start requires prepared interrupt delivery");
    uint32_t next_armed=0;
    for(unsigned port=0;port<3;++port) {
        if(sys_event_queue_owned_generation(queues[port].id)!=queues[port].generation)
            stop("notification queue was destroyed or replaced");
        if(vm_read32(view+control+port*0x230)) next_armed|=1u<<port;
    }
    // Retail 4.93 0xED048..0xED134 and 0x10517C reset active rings before
    // arming DMA. Buffer addresses and inactive rings are preserved.
    for(unsigned port=0;port<3;++port) if(next_armed&(1u<<port)) reset_ring(port);
    for(unsigned port=0;port<3;++port) {
        publish(view+control+0x7D0+port*0x100,0,8);
        publish(view+control+0x7D8+port*0x100,0,4);
    }
    dma_armed|=next_armed;
    // 0xED0B4/0xED0E4/0xED0FC explicitly send (port,0,0) at startup,
    // before any sample is consumed. This is a prefill request, not playback.
    // Original kernel port names are generated object identities; use the
    // real context identity and port instead of a hardcoded kernel pointer.
    for(unsigned port=0;port<3;++port) if(next_armed&(1u<<port)) {
        const auto& q=queues[port];
        const int32_t result=sys_event_queue_push_generation(q.id,q.generation,
            (uint64_t(handle)<<32)|(port+1),port,0,0);
        if(result && result!=int32_t(CELL_EBUSY)) stop("startup notification lost its original queue");
        // The original caller ignores a full queue (0xED0C4/0xED10C).
    }
    std::fprintf(stderr,"[rsxaudio] DMA armed mask=0x%X; initial prefill requested; no playback completion published\n",dma_armed);
    return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_stop_process(uint32_t id) {
    std::lock_guard lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    if(!imported.load()) stop("stop requires imported control memory");
    // 0xECF98 -> 0x11946C disables/drains DMA; no output consumer has
    // started without an AV clock yet. 0xECFD4..0xED024 reset active rings.
    dma_armed=0;
    for(unsigned port=0;port<3;++port)
        if(vm_read32(view+control+port*0x230)) reset_ring(port);
    return CELL_OK;
}
