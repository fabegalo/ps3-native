#include "native_sysutil.h"
#include "../external/ps3recomp/runtime/syscalls/sys_memory.h"
#include "../external/ps3recomp/runtime/syscalls/sys_mutex.h"
#include "../external/ps3recomp/runtime/syscalls/sys_cond.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" [[noreturn]] void ps3_native_stop();

namespace {
struct Region { uint64_t key; uint32_t size, alignment, address=0; uint8_t* bytes=nullptr; };
Region regions[]={{UINT64_C(0x8006040000000401),0x10000,0x10000},
                  {UINT64_C(0x8006010000000010),0x10000,0x10000}};
struct Bank { uint8_t* bytes=nullptr; uint32_t mutex=0, conditions[4]{}; } banks[2];
std::mutex wake_mutex;
std::condition_variable wake_cv;
std::atomic<unsigned> pending_banks{0};
std::jthread worker;
bool started;
uint32_t read32(const uint8_t* p) { return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3]; }
void write32(uint8_t* p,uint32_t v) { for(unsigned i=0;i<4;++i) p[i]=uint8_t(v>>(24-i*8)); }
void write64(uint8_t* p,uint64_t v) { for(unsigned i=0;i<8;++i) p[i]=uint8_t(v>>(56-i*8)); }
void notify(uint64_t key) {
    if((key&~UINT64_C(1))!=UINT64_C(0x8006010000000030)) return;
    pending_banks.fetch_or(1u<<unsigned(key&1),std::memory_order_release);wake_cv.notify_one();
}
void receive(std::stop_token stop) {
    while(!stop.stop_requested()) {
        { std::unique_lock lock(wake_mutex);wake_cv.wait_for(lock,std::chrono::milliseconds(4),[&] {
            return stop.stop_requested() || pending_banks.load(std::memory_order_acquire);
        }); }
        const auto pending=pending_banks.exchange(0,std::memory_order_acquire);
        for(unsigned i=0;i<2;++i) if(pending&(1u<<i)) {
            auto& bank=banks[i];
            void* token=sys_mutex_service_try_lock(bank.mutex);
            if(!token) { pending_banks.fetch_or(1u<<i,std::memory_order_release);continue; }
            const auto offset=read32(bank.bytes),capacity=read32(bank.bytes+4);
            const auto write=read32(bank.bytes+8),read=read32(bank.bytes+12),size=read32(bank.bytes+16);
            const auto end=read32(bank.bytes+20),owner=read32(bank.bytes+24);
            if(offset!=0x400 || capacity!=0x7C00 || write>=capacity || read>=capacity || size>capacity ||
               (size!=capacity && (write+capacity-read)%capacity!=size) || owner>2 || end>2) {
                sys_mutex_service_unlock(token);
                std::fputs("[native-blocked] invalid Sysutil ring state\n",stderr);ps3_native_stop();
            }
            if(owner==1 && (end==2 || size==capacity)) {
                std::vector<uint8_t> packet(size);
                for(uint32_t j=0;j<size;++j) packet[j]=bank.bytes[offset+(read+j)%capacity];
                sys_mutex_service_unlock(token);
                if(const char* path=std::getenv("PS3_SYSUTIL_CAPTURE_PATH")) {
                    std::ofstream out(std::filesystem::u8path(path),std::ios::binary|std::ios::trunc);
                    out.write(reinterpret_cast<const char*>(packet.data()),packet.size());out.close();
                    if(!out) std::fputs("[sysutil-server] request capture failed\n",stderr);
                }
                std::fprintf(stderr,"[native-blocked] Sysutil request requires implementation bank=%u bytes=%u end=%u prefix=",i,size,end);
                for(unsigned j=0;j<packet.size() && j<24;++j) std::fprintf(stderr,"%02X",packet[j]);
                std::fputc('\n',stderr);std::fflush(stderr);ps3_native_stop();
            }
            sys_mutex_service_unlock(token);
        }
    }
}
bool initialize_transport(uint32_t address,uint8_t* bytes) {
    // libsysutil 4.93 0x18CC8: two 32-KiB banks, 1-KiB control prefix.
    for(unsigned i=0;i<2;++i) {
        auto& bank=banks[i];bank.bytes=bytes+i*0x8000;
        write32(bank.bytes,0x400);write32(bank.bytes+4,0x7C00);
        const uint32_t output=address+i*0x8000+0x80,attr=output+0x40;
        auto* scratch=bank.bytes+0xC0;
        std::memset(scratch,0,64);
        write32(scratch,2);write32(scratch+4,0x20);write32(scratch+8,0x100);write32(scratch+12,0x2000);
        write64(scratch+16,UINT64_C(0x8006010000000020)|i);write32(scratch+24,1);
        ppu_context ctx{};ctx.gpr[3]=output;ctx.gpr[4]=attr;
        if(sys_mutex_create(&ctx)) return false;
        bank.mutex=read32(bank.bytes+0x80);
        for(unsigned j=0;j<4;++j) {
            std::memset(scratch,0,64);write32(scratch,0x100);write32(scratch+4,1);
            write64(scratch+8,(UINT64_C(0x8006010000000030)+j*0x10)|i);
            ctx.gpr[3]=output;ctx.gpr[4]=bank.mutex;ctx.gpr[5]=attr;
            if(sys_cond_create(&ctx)) return false;
            bank.conditions[j]=read32(bank.bytes+0x80);
        }
        std::memset(bank.bytes+0x80,0,0x80);
    }
    worker=std::jthread(receive);
    std::fputs("[sysutil-server] original IPC banks and kernel synchronization ready\n",stderr);
    return true;
}
int map_region(uint64_t process,uint64_t key,uint32_t address,uint8_t* bytes,uint32_t size) {
    if(process) return 0; // The existing LV2 mapper still rejects cross-process views.
    for(auto& region:regions) if(region.key==key && region.size==size && !region.bytes) {
        // 0x272F8 -> 0x3719C only retains the newly zeroed control allocation.
        // No media/session has been created; no stream completion is synthesized.
        region.address=address;region.bytes=bytes;
        if(key==UINT64_C(0x8006010000000010)) return initialize_transport(address,bytes);
        std::fprintf(stderr,"[sysutil-server] mapped inactive AVC control bytes=%u at=0x%08X\n",size,address);
        return 1;
    }
    return 0;
}
const sys_mmapper_service* query(uint64_t key) {
    static const sys_mmapper_service services[]={
        {UINT64_C(0x8006040000000401),0x10000,0x10000,map_region},
        {UINT64_C(0x8006010000000010),0x10000,0x10000,map_region}};
    for(const auto& service:services) if(service.key==key) return &service;
    return nullptr;
}
}
void ps3_native_sysutil_start() {
    if(started) return;
    started=true;sys_memory_set_service_query(query);sys_cond_set_service_wake(notify);
    std::fputs("[sysutil-server] offline owner: original client ABI, inactive AVC storage\n",stderr);
}
