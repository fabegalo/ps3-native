#include "native_rsxaudio.h"
#include "native_avmanager.h"
#include "native_service.h"
#include "../external/ps3recomp/libs/audio/cellAudio.h"
#include "../external/ps3recomp/runtime/memory/vm.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include "../external/ps3recomp/runtime/platform/win32_compat.h"
#include "../external/ps3recomp/include/ps3emu/ps3_ftrace.h"
#include "../external/ps3recomp/runtime/syscalls/sys_event.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
extern "C" int ps3_native_guest_range_backed(uint32_t,uint32_t);
extern "C" uint32_t ps3_native_audio_downmixer(void);
extern "C" void ppu_write_coherent(uint32_t,const void*,uint32_t);
extern "C" uint32_t vm_read32(uint64_t);
extern "C" uint64_t vm_read64(uint64_t);
extern "C" uint64_t ppu_timebase_now(void);
extern "C" int ps3_audio_output_claim_original(void);
extern "C" void ps3_audio_output_release_original(void);
extern "C" [[noreturn]] void ps3_native_stop(void);
namespace {
// This is an opaque VM allocation in the existing audio arena, not a PS3
// hardware address. HLE and original producers cannot own the arena together.
constexpr uint32_t view=VM_AUDIO_BASE, size=0x20000, control=0x1C000;
std::mutex mutex;
std::mutex lifecycle;
std::condition_variable wake;
std::thread consumer;
bool output_installed=false, consumer_cancel=false;
const NativeAudioServiceDefinition* format_definition=nullptr;
uint64_t consumer_generation=0;
std::once_flag guard;
std::once_flag output_guard;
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
uint8_t read8(uint32_t address) { return device_memory()[address]; }

void validate_format() {
    const auto* definition=format_definition;
    if(!definition || !definition->module || !definition->dma.config_pointer_offset ||
       !definition->dma.spu_switch_offset)
        stop("original image has no verified DMA format contract");
    const auto& module=*definition->module;
    const auto& dma=definition->dma;
    if(dma.config_pointer_offset>module.size || module.size-dma.config_pointer_offset<4 ||
       dma.spu_switch_offset>=module.size || uint64_t(module.base)+module.size>UINT64_C(0x100000000) ||
       !ps3_native_guest_range_backed(module.base+dma.config_pointer_offset,4) ||
       !ps3_native_guest_range_backed(module.base+dma.spu_switch_offset,1) ||
       !ps3_native_lle_library("_cellAudio"))
        stop("DMA format metadata is not backed by its original module");
    const uint32_t config=vm_read32(module.base+dma.config_pointer_offset);
    if(!output_valid(config,0x9D)) stop("original DMA configuration is not backed");
    // The audited PPU formatter produces four 32-frame groups of S32BE lanes.
    // Other rates, conversions and the SPU formatter need their own evidence.
    if(vm_read32(config+0x98)!=0 || read8(config+0x9C)!=0 ||
       (read8(module.base+dma.spu_switch_offset) && read8(config+4)))
        stop("DMA format or original SPU output path is not implemented");
}

// Type A fold of one stereo side, as sys_audio 4.93 0x0C90D128 computes it (mode 6, before
// 0x9CD8 keeps the front pair): constants 0x0C962BB0..0x0C962C30, one fused rounding per
// vmaddfp, |x| limiter gain clamp(1.6-0.2|x|, 0.7, 1). LFE and lanes 6-7 do not contribute.
// The S32 formatter then saturates to [-1,1].
// shortcut: the fold runs on the formatted S32 lanes, so a lane the guest mixed above full
// scale is folded after saturation; route the original mode 6 if a title depends on that.
float type_a_fold(float front,float surround,float centre) {
    const float x=std::fmaf(centre,0.5f,std::fmaf(surround,0.5f,front*0.707f));
    const float gain=std::fmax(std::fmin(std::fmaf(std::fabs(x),-0.2f,1.6f),1.0f),0.7f);
    return std::fmax(std::fmin(x*gain,1.0f),-1.0f);
}

// Device mutex held, with the worker bound to the original producer's process.
// 1 transferred; 0 pending/backpressure; -1 host endpoint failed.
int transfer_one(uint64_t now,uint64_t& due,float* accepted_peak=nullptr) {
    if(!imported.load() || !connected || !notifications_prepared || !dma_armed) return 0;
    if(dma_armed!=1) stop("only the audited primary PCM DMA port is implemented");
    const uint32_t ring=view+control;
    if(vm_read32(ring)!=1) stop("active DMA port changed without stopping the device");
    const auto q=queues[0];
    if(sys_event_queue_owned_generation(q.id)!=q.generation) stop("DMA notification queue was replaced");
    const uint32_t read=vm_read32(ring+8), count=vm_read32(ring+0x10);
    const uint32_t notify=vm_read32(ring+0x14), step=vm_read32(ring+0x18);
    if(!count || count>16 || read>=count || !step || step>count || notify>=step ||
       vm_read32(ring+0xC)>=count) stop("invalid DMA ring bounds");
    const uint32_t item=ring+0x30+read*0x20;
    if(!(vm_read32(item)&1) || (due && now<due)) return 0;
    validate_format();
    const uint32_t source=vm_read32(item+0x1C);
    if(source!=view+read*0x1000 || !ps3_native_rsxaudio_range_backed(source,0x1000))
        stop("DMA source is outside its assigned original buffer");
    std::array<float,256> pcm;
    float peak=0;
    const bool fold=ps3_native_audio_downmixer()!=0;
    // The AV Manager's audio mode names the serial input behind the output; -1 carries silence.
    const int front=ps3_native_av_audio_front_lane();
    if(fold && front) stop("Type A fold of a rerouted serial input requires audit");
    for(unsigned frame=0;frame<128;++frame) {
        const uint32_t offset=(frame/32)*0x400+(frame%32)*4;
        const auto lane=[&](unsigned index) {
            return float(int32_t(vm_read32(source+offset+index*0x80)))*0x1p-31f;
        };
        // Original stereo routing (libaudio 0x8F10 -> 0x9CD8, set by VSH export E49783DE) feeds the
        // stereo output from ch0/ch1 only, so downmixer None discards the other lanes as the console does.
        pcm[frame*2]=front<0?0.0f:lane(unsigned(front));
        pcm[frame*2+1]=front<0?0.0f:lane(unsigned(front)+1);
        if(fold) {
            // The S32 formatters (0x0C90BAF0, 0x0C90D514, 0x0C90D308) swap ch2 and ch3:
            // lane 2 carries the LFE and lane 3 the centre.
            const float centre=lane(3);
            pcm[frame*2]=type_a_fold(pcm[frame*2],lane(4),centre);
            pcm[frame*2+1]=type_a_fold(pcm[frame*2+1],lane(5),centre);
        }
        peak=std::fmax(peak,std::fmax(std::fabs(pcm[frame*2]),std::fabs(pcm[frame*2+1])));
    }
    const int accepted=ps3_audio_output_original_submit128(pcm.data());
    if(accepted<=0) return accepted;
    if(accepted_peak) *accepted_peak=peak;
    uint64_t completed;
    do { completed=ppu_timebase_now(); } while(!uint32_t(completed));
    const uint32_t delta=count>2?1:0;
    // Retail IRQ dispatcher runs 0x10533C before 0x105258 when both fire.
    // These are DMA completion timestamps, not endpoint playback positions.
    const uint32_t stamp=(read+count-delta-1)%count;
    publish(ring+0x40+stamp*0x20,completed,8);
    publish(item,0,4);
    const uint32_t next_notify=(notify+1)%step;
    publish(ring+0x14,next_notify,4);
    publish(ring+8,(read+1)%count,4);
    if(next_notify==delta) {
        const uint32_t payload=(read+count-delta)%count;
        const uint64_t block=vm_read64(ring+0x38+payload*0x20);
        const uint64_t timestamp=vm_read64(ring+0x40+payload*0x20);
        const int32_t result=sys_event_queue_push_generation(q.id,q.generation,
            (uint64_t(handle)<<32)|1,0,block,timestamp);
        if(result && result!=int32_t(CELL_EBUSY)) stop("DMA notification lost its original queue");
        // Original IRQ ignores a full queue (0x119BE0 returns unchecked).
    }
    // A deadline paces actual transfers; only the actual TBL above is published.
    constexpr uint64_t period=79800000ull*128/48000;
    due=(due?due:now)+period;
    return 1;
}

void consume(uint64_t process,uint64_t generation) {
    if(!guest_process_bind(process)) stop("cannot bind the DMA owner process");
    if(ps3_audio_output_original_open()<0) stop("cannot open the existing host output");
#ifdef _WIN32
    std::unique_ptr<void,decltype(&CloseHandle)> poll_timer(
        CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
            TIMER_MODIFY_STATE|SYNCHRONIZE),&CloseHandle);
    if(!poll_timer) stop("cannot create the high-resolution DMA poll timer");
#endif
    uint64_t due=0;
    uint64_t frames=0;
    bool nonzero_reported=false,consumption_reported=false;
    {
        std::unique_lock lock(mutex);
        while(!consumer_cancel && generation==consumer_generation) {
            CellAudioOriginalOutputStatus status;
            if(ps3_audio_output_original_status(&status)<0) stop("host output consumption is unavailable");
            if(status.consumed_frames && !consumption_reported) {
                std::fprintf(stderr,"[rsxaudio] host endpoint dequeued frames=%llu submitted=%llu\n",
                    (unsigned long long)status.consumed_frames,(unsigned long long)status.submitted_frames);
                consumption_reported=true;
            }
            float peak=0;
            const int result=transfer_one(ppu_timebase_now(),due,&peak);
            if(result<0) stop("host output rejected a complete DMA block");
            if(result) {
                // Sample the endpoint's actual position before submission. A DMA
                // deadline alone doesn't imply that the device played anything.
                if ((frames & 0x7FFu)==0 && PS3_FT_ON()) {
                    const uint64_t stamp=ps3_ft_now();
                    ps3_ft_span(PS3_FT_AUDIO_OUT,uint32_t(status.submitted_frames-status.consumed_frames),
                                uint32_t(status.consumed_frames>>32),uint32_t(status.consumed_frames),stamp,stamp);
                }
                frames+=128;
                if(peak>0 && !nonzero_reported) {
                    std::fprintf(stderr,"[rsxaudio] accepted original nonzero stereo PCM frames=%llu peak=%g\n",
                        (unsigned long long)frames,double(peak));
                    nonzero_reported=true;
                }
                continue;
            }
#ifdef _WIN32
            // A sub-ms condition-variable wait rounds to the Windows timer tick.
            // Keep polling precise; transfer_one still checks the actual guest deadline.
            LARGE_INTEGER interval;interval.QuadPart=-5000;
            if(!SetWaitableTimer(poll_timer.get(),&interval,0,nullptr,nullptr,FALSE))
                stop("cannot arm the DMA poll timer");
            lock.unlock();
            const DWORD waited=WaitForSingleObject(poll_timer.get(),INFINITE);
            lock.lock();
            if(waited!=WAIT_OBJECT_0) stop("DMA poll timer wait failed");
#else
            wake.wait_for(lock,std::chrono::microseconds(500),[&] {
                return consumer_cancel || generation!=consumer_generation;
            });
#endif
        }
    }
    if(ps3_audio_output_original_close()<0) stop("cannot stop the existing host output");
    if(!guest_process_bind(0)) stop("cannot release the DMA owner process binding");
}
void stop_consumer(std::unique_lock<std::mutex>& lock) {
    if(!consumer.joinable()) return;
    consumer_cancel=true;
    if(consumer_generation==UINT64_MAX) stop("DMA consumer generation exhausted");
    ++consumer_generation;wake.notify_all();
    lock.unlock();consumer.join();lock.lock();
}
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
    if(consumer.joinable()) stop("mapping revocation requires the DMA worker to stop");
    // While unmapped, this storage is the sole backing.
    std::memcpy(storage->data(),device_memory()+view,size);
    imported.store(false,std::memory_order_release);
    if (guest_process_current()) {
        if (!guest_process_unmap(view,size)) stop("cannot revoke process device mapping");
    } else if (vm_protect(view,size,0,0,0)!=CELL_OK) stop("cannot revoke shared-memory mapping");
}
}
extern "C" void ps3_native_rsxaudio_install(const NativeAudioServiceDefinition* definition) {
    std::lock_guard lock(mutex);
    if(definition && definition!=format_definition) {
        if(handle || consumer.joinable()) stop("DMA metadata changed with an active context");
        format_definition=definition;
    }
    std::call_once(output_guard,[] {
        if(std::atexit(ps3_native_rsxaudio_shutdown)) stop("cannot register output shutdown");
    });
    output_installed=true;
}
extern "C" void ps3_native_rsxaudio_shutdown(void) {
    std::lock_guard operation(lifecycle);
    std::unique_lock lock(mutex);
    dma_armed=0;
    stop_consumer(lock);
    output_installed=false;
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
    std::lock_guard operation(lifecycle);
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
    std::lock_guard operation(lifecycle);
    std::unique_lock lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    if(!connected) stop("closing an absent connection requires verified port-state semantics");
    dma_armed=0;
    stop_consumer(lock);
    notifications_prepared=false;queues={};connected=false;return CELL_OK;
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
    // identities. Arming DMA emits its original prefill request; only the real
    // output transport may complete subsequent DMA transfers.
    notifications_prepared=true;
    return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_start(uint32_t id) {
    std::lock_guard operation(lifecycle);
    std::unique_lock lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    if(!notifications_prepared || !imported.load()) stop("start requires prepared interrupt delivery");
    uint32_t next_armed=0;
    for(unsigned port=0;port<3;++port) {
        if(sys_event_queue_owned_generation(queues[port].id)!=queues[port].generation)
            stop("notification queue was destroyed or replaced");
        if(vm_read32(view+control+port*0x230)) next_armed|=1u<<port;
    }
    stop_consumer(lock);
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
    if(output_installed && dma_armed) {
        if(dma_armed!=1) stop("only the audited primary PCM DMA port is implemented");
        if(consumer_generation==UINT64_MAX) stop("DMA consumer generation exhausted");
        consumer_cancel=false;
        const auto generation=++consumer_generation;
        try { consumer=std::thread(consume,owner.load(),generation); }
        catch(...) { stop("cannot launch the host output worker"); }
    }
    std::fprintf(stderr,"[rsxaudio] DMA armed mask=0x%X; initial prefill requested; host output %s\n",dma_armed,
        consumer.joinable()?"active":"not installed");
    return CELL_OK;
}
extern "C" int32_t ps3_native_rsxaudio_stop_process(uint32_t id) {
    std::lock_guard operation(lifecycle);
    std::unique_lock lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    if(!imported.load()) stop("stop requires imported control memory");
    // 0xECF98 -> 0x11946C disables DMA. Join its host owner before resetting
    // the original rings (0xECFD4..0xED024) or allowing mapping revocation.
    dma_armed=0;
    stop_consumer(lock);
    for(unsigned port=0;port<3;++port)
        if(vm_read32(view+control+port*0x230)) reset_ring(port);
    return CELL_OK;
}
