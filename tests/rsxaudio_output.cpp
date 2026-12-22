/* Synthetic LV2 DMA transport. No host audio device or original assets. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/native_rsxaudio.cpp"
#include <algorithm>
#include <cassert>
#include <stdexcept>
#include <vector>

struct Blocked {};
uint8_t* vm_base=nullptr;
uint32_t ppu_vm_size=0;
namespace {
thread_local uint64_t fixture_process=1;
std::atomic<unsigned> retained{0}, opened{0}, closed{0}, submitted{0}, attempts{0};
std::atomic<int> accept{0};
uint32_t downmixer=0;
int front_lane=0;
std::atomic<uint64_t> clock_value{5000};
std::atomic<bool> realtime_clock{false};
std::chrono::steady_clock::time_point clock_origin;
std::condition_variable refill;
std::thread::id output_thread;
bool output_owned=false, output_open=false;
std::array<float,256> last_pcm{};
std::vector<sys_event_t> events;
uint64_t queue_epoch=77;
uint8_t own_image[0x1000]{};
NativeLleModule own_module{"own_audio","_cellAudio",0x20000,sizeof own_image,own_image,nullptr,0,nullptr,0};
NativeAudioServiceDefinition definition{nullptr,0,nullptr,&own_module,{},0,{0x100,0x104}};
uint32_t device=0;
constexpr uint32_t ring=VM_AUDIO_BASE+0x1C000;
void put(uint32_t address,uint64_t value,unsigned bytes=4) {
    for(unsigned i=0;i<bytes;++i) vm_base[address+i]=uint8_t(value>>(8*(bytes-i-1)));
}
bool backed(uint32_t address,uint32_t bytes) {
    if(!bytes || uint64_t(address)+bytes>UINT32_MAX) return false;
    for(uint64_t at=address,end=uint64_t(address)+bytes;at<end;) {
        MEMORY_BASIC_INFORMATION info{};
        if(!VirtualQuery(vm_base+at,&info,sizeof info) || info.State!=MEM_COMMIT ||
           (info.Protect&(PAGE_NOACCESS|PAGE_GUARD))) return false;
        at=uint64_t(static_cast<uint8_t*>(info.BaseAddress)-vm_base)+info.RegionSize;
    }
    return true;
}
void make_device(unsigned count=4) {
    assert(ps3_native_rsxaudio_initialize(0x21000)==0);
    device=vm_read32(0x21000);
    assert(ps3_native_rsxaudio_import(device,0x21008)==0);
    for(unsigned i=0;i<3;++i) put(VM_AUDIO_BASE+0x1C694+i*0x14,i+1);
    assert(ps3_native_rsxaudio_connect(device)==0);
    assert(ps3_native_rsxaudio_prepare(device)==0);
    put(ring,1);put(ring+0x10,count);put(ring+0x18,2);
    assert(ps3_native_rsxaudio_start(device)==0);
}
void retire_device() {
    assert(ps3_native_rsxaudio_stop_process(device)==0);
    assert(ps3_native_rsxaudio_disconnect(device)==0);
    assert(ps3_native_rsxaudio_unimport(device,0x21008)==0);
    assert(ps3_native_rsxaudio_finalize(device)==0);
    assert(!retained && !output_owned);
}
template<class F> void blocks(F&& action) {
    bool stopped=false;
    try { action(); } catch(const Blocked&) { stopped=true; }
    assert(stopped);
}
void fill(unsigned entry,uint64_t block) {
    put(ring+0x30+entry*0x20,1);
    put(ring+0x38+entry*0x20,block,8);
    for(unsigned frame=0;frame<128;++frame) {
        const uint32_t offset=(frame/32)*0x400+(frame%32)*4;
        put(VM_AUDIO_BASE+entry*0x1000+offset,uint32_t(INT32_MIN+int32_t(frame)*1234567));
        put(VM_AUDIO_BASE+entry*0x1000+offset+0x80,uint32_t(INT32_MAX-int32_t(frame)*7654321));
    }
}
template<class F> void wait_for(F&& predicate) {
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!predicate()) {
        assert(std::chrono::steady_clock::now()<end);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
}
extern "C" {
[[noreturn]] void ps3_native_stop(void) { throw Blocked{}; }
uint64_t guest_process_current(void) { return fixture_process; }
int guest_process_bind(uint64_t id) { if(id>1) return 0;fixture_process=id;return 1; }
uint8_t* guest_process_base(void) { return vm_base; }
int guest_process_retain(uint64_t id) { assert(id==1);++retained;return 1; }
int guest_process_release(uint64_t id) { assert(id==1 && retained);--retained;return 1; }
int guest_process_map_private(uint32_t address,uint64_t bytes) {
    return VirtualAlloc(vm_base+address,SIZE_T(bytes),MEM_COMMIT,PAGE_READWRITE)!=nullptr;
}
int guest_process_unmap(uint32_t address,uint64_t bytes) {
    return VirtualFree(vm_base+address,SIZE_T(bytes),MEM_DECOMMIT)!=0;
}
int guest_process_root_commit(uint8_t* base,uint32_t address,uint64_t bytes) {
    return VirtualAlloc(base+address,SIZE_T(bytes),MEM_COMMIT,PAGE_READWRITE)!=nullptr;
}
int guest_process_root_protect(uint8_t* base,uint32_t address,uint64_t bytes,int read,int write,int exec) {
    (void)read;(void)write;(void)exec;DWORD old;
    return VirtualProtect(base+address,SIZE_T(bytes),PAGE_NOACCESS,&old)!=0;
}
int ps3_native_guest_range_backed(uint32_t address,uint32_t bytes) { return backed(address,bytes); }
void ppu_write_coherent(uint32_t address,const void* data,uint32_t bytes) {
    assert(fixture_process==1 && backed(address,bytes));std::memcpy(vm_base+address,data,bytes);
}
uint32_t vm_read32(uint64_t address) {
    assert(address<=UINT32_MAX && backed(uint32_t(address),4));
    uint32_t value=0;for(unsigned i=0;i<4;++i) value=(value<<8)|vm_base[address+i];return value;
}
uint64_t vm_read64(uint64_t address) { return (uint64_t(vm_read32(address))<<32)|vm_read32(address+4); }
uint64_t ppu_timebase_now(void) {
    if(realtime_clock.load()) {
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-clock_origin).count();
        return 5000+uint64_t(ns)*798/10000;
    }
    return clock_value.fetch_add(1000);
}
uint64_t sys_event_queue_owned_generation(uint32_t queue) { return fixture_process==1 && queue && queue<=3?queue_epoch:0; }
int32_t sys_event_queue_push_generation(uint32_t queue,uint64_t generation,uint64_t source,uint64_t a,uint64_t b,uint64_t c) {
    assert(fixture_process==1);
    if(!queue || queue>3 || generation!=queue_epoch) return int32_t(CELL_ESRCH);
    events.push_back({source,a,b,c});return 0;
}
uint32_t ps3_native_audio_downmixer(void) { return downmixer; }
int ps3_native_av_audio_front_lane(void) { return front_lane; }
int ps3_native_lle_library(const char* name) { return !std::strcmp(name,"_cellAudio"); }
int ps3_audio_output_claim_original(void) { if(output_owned) return 0;output_owned=true;return 1; }
void ps3_audio_output_release_original(void) { assert(output_owned && !output_open);output_owned=false; }
int ps3_audio_output_original_open(void) {
    assert(output_owned && !output_open && fixture_process==1);
    output_open=true;output_thread=std::this_thread::get_id();++opened;return 0;
}
int ps3_audio_output_original_close(void) {
    assert(output_open && output_thread==std::this_thread::get_id() && fixture_process==1);
    output_open=false;++closed;return 0;
}
int ps3_audio_output_original_status(CellAudioOriginalOutputStatus* status) {
    assert(output_open && output_thread==std::this_thread::get_id() && fixture_process==1);
    *status={256,256,uint64_t(submitted.load())*128,0};return 0;
}
int ps3_audio_output_original_submit128(const float* pcm) {
    assert(output_open && output_thread==std::this_thread::get_id() && fixture_process==1);
    ++attempts;
    if(accept.load()!=1) return accept.load();
    std::copy_n(pcm,256,last_pcm.begin());++submitted;
    refill.notify_one();
    return 1;
}
}
int main() {
    vm_base=static_cast<uint8_t*>(VirtualAlloc(nullptr,VM_AUDIO_BASE+0x20000ull,MEM_RESERVE,PAGE_NOACCESS));
    assert(vm_base && VirtualAlloc(vm_base+0x20000,0x10000,MEM_COMMIT,PAGE_READWRITE));
    put(0x20100,0x22000); // Own synthetic firmware configuration pointer.
    format_definition=&definition;
    make_device();
    assert(events.size()==1 && !events.back().data1 && !events.back().data2 && !events.back().data3);
    assert(ps3_audio_output_original_open()==0);
    fill(0,10);fill(1,11);put(ring+0x38+3*0x20,30,8);put(ring+0x40+3*0x20,300,8);
    uint64_t due=0;
    const unsigned before=attempts;
    assert(transfer_one(1000,due)==0 && !due && vm_read32(ring+8)==0 && vm_read32(ring+0x30)==1);
    accept=-1;
    assert(transfer_one(1000,due)==-1 && !due && events.size()==1 && !vm_read64(ring+0x40+2*0x20));
    accept=1;clock_value=5000;
    assert(transfer_one(1000,due)==1 && due==213800 && vm_read32(ring+8)==1 && vm_read32(ring+0x14)==1);
    assert(!vm_read32(ring+0x30) && vm_read64(ring+0x40+2*0x20)==5000);
    assert(events.size()==2 && !events.back().data1 && events.back().data2==30 && events.back().data3==300);
    for(unsigned frame=0;frame<128;++frame) {
        assert(last_pcm[frame*2]==float(INT32_MIN+int32_t(frame)*1234567)*0x1p-31f);
        assert(last_pcm[frame*2+1]==float(INT32_MAX-int32_t(frame)*7654321)*0x1p-31f);
    }
    assert(transfer_one(due-1,due)==0 && attempts==before+3);
    clock_value=6000;
    assert(transfer_one(due,due)==1 && vm_read32(ring+8)==2 && !vm_read32(ring+0x14) && events.size()==2);
    assert(vm_read64(ring+0x40+3*0x20)==6000);
    fill(2,12);
    put(0x22098,0x20);blocks([&] { transfer_one(due,due); });put(0x22098,0);
    put(0x2209C,0x01000000);blocks([&] { transfer_one(due,due); });put(0x2209C,0);
    put(0x20104,0x01000000);put(0x22004,0x01000000);
    blocks([&] { transfer_one(due,due); });put(0x20104,0);put(0x22004,0);
    definition.dma={};blocks([&] { transfer_one(due,due); });definition.dma={0x100,0x104};
    put(ring+0x18,0);blocks([&] { transfer_one(due,due); });put(ring+0x18,2);
    ++queue_epoch;blocks([&] { transfer_one(due,due); });--queue_epoch;
    assert(vm_read32(ring+8)==2 && vm_read32(ring+0x70)==1);
    // Downmixer None: the stereo output takes ch0/ch1 and discards lanes 2-7.
    for(unsigned lane=2;lane<8;++lane) put(VM_AUDIO_BASE+2*0x1000+lane*0x80+0x404,0x5A5A0000u+lane);
    clock_value=7000;
    assert(transfer_one(due,due)==1 && vm_read32(ring+8)==3);
    for(unsigned frame=0;frame<128;++frame) {
        assert(last_pcm[frame*2]==float(INT32_MIN+int32_t(frame)*1234567)*0x1p-31f);
        assert(last_pcm[frame*2+1]==float(INT32_MAX-int32_t(frame)*7654321)*0x1p-31f);
    }
    // Type A (sys_audio 0x0C90D128): 0.707 front + 0.5 surround + 0.5 centre (lane 3); LFE (lane 2) and lanes 6-7
    // are dropped, and the S32 formatter saturates the fold.
    fill(3,13);
    const auto lanes=[&](unsigned frame,std::array<int32_t,8> value) {
        for(unsigned lane=0;lane<8;++lane)
            put(VM_AUDIO_BASE+3*0x1000+(frame/32)*0x400+(frame%32)*4+lane*0x80,uint32_t(value[lane]));
    };
    constexpr int32_t half=0x40000000, quarter=0x20000000, eighth=0x10000000;
    lanes(0,{half,-quarter,INT32_MAX,quarter,half,-half,INT32_MAX,INT32_MIN});
    lanes(1,{INT32_MAX,INT32_MIN,0,INT32_MAX,INT32_MAX,INT32_MIN,0,0});
    lanes(2,{0,0,INT32_MAX,0,0,0,INT32_MAX,INT32_MAX});
    lanes(3,{eighth,eighth,0,0,0,0,0,0});
    downmixer=1;clock_value=8000;
    assert(transfer_one(due,due)==1 && vm_read32(ring+8)==0);
    downmixer=0;
    const auto approx=[](float a,double b) { return std::fabs(double(a)-b)<1e-6; };
    assert(approx(last_pcm[0],0.5*0.707+0.25+0.125) && approx(last_pcm[1],-0.25*0.707-0.25+0.125));
    assert(last_pcm[2]==1.0f && approx(last_pcm[3],-0.707));
    assert(last_pcm[4]==0.0f && last_pcm[5]==0.0f);
    assert(last_pcm[6]==0.125f*0.707f && last_pcm[7]==0.125f*0.707f);
    // A rerouted front pair comes from its own serial input; a disabled input is silent.
    fill(0,14);
    for(unsigned frame=0;frame<128;++frame) for(unsigned lane=2;lane<4;++lane)
        put(VM_AUDIO_BASE+(frame/32)*0x400+(frame%32)*4+lane*0x80,uint32_t(int32_t(frame+1)*(lane==2?65536:-65536)));
    front_lane=2;downmixer=1;blocks([&] { transfer_one(due,due); });downmixer=0;
    clock_value=9000;
    assert(transfer_one(due,due)==1 && vm_read32(ring+8)==1);
    for(unsigned frame=0;frame<128;++frame)
        assert(last_pcm[frame*2]==float(frame+1)*0x1p-15f && last_pcm[frame*2+1]==-float(frame+1)*0x1p-15f);
    fill(1,15);front_lane=-1;clock_value=10000;
    assert(transfer_one(due,due)==1 && vm_read32(ring+8)==2);
    assert(std::all_of(last_pcm.begin(),last_pcm.end(),[](float value) { return value==0.0f; }));
    front_lane=0;
    // The limiter gain only falls below one past |x|=3, where the result still saturates.
    assert(type_a_fold(5.0f,0,0)==1.0f && type_a_fold(-5.0f,0,0)==-1.0f && type_a_fold(-0.5f,0,0)==-0.5f*0.707f);
    assert(ps3_audio_output_original_close()==0);retire_device();

    // Real host worker lifecycle, with only its output and clock synthetic.
    ps3_native_rsxaudio_install(&definition);accept=0;const unsigned prior_attempts=attempts;
    make_device();wait_for([&] { return opened==2; });
    { std::lock_guard lock(mutex);fill(0,50); }
    wait_for([&] { return attempts>prior_attempts; });
    assert(ps3_native_rsxaudio_stop_process(device)==0 && closed==2 && fixture_process==1);
    assert(!consumer.joinable() && vm_read32(ring+8)==0 && !vm_read32(ring+0x30));
    assert(ps3_native_rsxaudio_start(device)==0);wait_for([&] { return opened==3; });
    const unsigned prior_submitted=submitted;accept=1;
    { std::lock_guard lock(mutex);fill(0,51); }
    wait_for([&] { return submitted>prior_submitted; });
    assert(ps3_native_rsxaudio_stop_process(device)==0 && closed==3 && !consumer.joinable());
    assert(ps3_native_rsxaudio_disconnect(device)==0 && ps3_native_rsxaudio_unimport(device,0x21008)==0);
    const unsigned final_submitted=submitted;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    assert(submitted==final_submitted && !consumer.joinable());
    assert(ps3_native_rsxaudio_finalize(device)==0 && !retained && !output_owned);

    // Two ready DMA buffers must sustain 48 kHz even at the default Windows timer resolution.
    clock_origin=std::chrono::steady_clock::now();realtime_clock=true;
    make_device(2);
    // The worker releases the ring lock after publishing completion. Polling
    // this same lock in a busy loop can starve the worker on a shared CPU.
    bool producer_done=false;
    std::thread producer([&] {
        uint64_t tag=100;
        std::unique_lock lock(mutex);
        while(!producer_done) {
            for(unsigned i=0;i<2;++i)
                if(!(vm_read32(ring+0x30+i*0x20)&1)) fill(i,tag++);
            refill.wait(lock);
        }
    });
    const unsigned pace_begin=submitted;
    const auto pace_start=std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::seconds(1));
    const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-pace_start).count();
    const double rate=double(submitted.load()-pace_begin)*128/seconds;
    { std::lock_guard lock(mutex);producer_done=true; }
    refill.notify_one();producer.join();retire_device();realtime_clock=false;
    std::fprintf(stderr,"[fixture] real-time DMA rate %.1f frames/s\n",rate);
    assert(rate>=40000 && rate<=52000);
    ps3_native_rsxaudio_shutdown();
    assert(VirtualFree(vm_base,0,MEM_RELEASE));vm_base=nullptr;
    puts("Verified synthetic DMA PCM, pending/full/error, actual TBL ordering, event cadence, format gates, owner binding and joined restart/revocation");
}
