#include "native_sysutil.h"
#include "../external/ps3recomp/runtime/syscalls/sys_memory.h"
#include "../external/ps3recomp/runtime/syscalls/sys_mutex.h"
#include "../external/ps3recomp/runtime/syscalls/sys_cond.h"
#include "../external/ps3recomp/libs/video/cellVideoOut.h"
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
extern "C" int ppu_host_video_state();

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
struct Request { uint32_t id=0,payload=0,size=0; bool set=false; };
bool request(const std::vector<uint8_t>& bytes,Request& result) {
    if(bytes.size()<64 || std::memcmp(bytes.data(),"PARA",4) || read32(bytes.data()+4)!=0x110) return false;
    auto word=[&](size_t offset) { return read32(bytes.data()+offset); };
    uint32_t previous=64;
    for(unsigned field=8;field<=0x30;field+=8) {
        const auto start=word(field),size=word(field+4);
        if((start&15) || start<previous || start>bytes.size() || size>bytes.size()-start) return false;
        previous=start+size;
    }
    if(word(0x14) || word(0x24) || word(0x2C) || word(0x38) || word(0x3C)) return false;
    const auto tree=word(8),tree_size=word(12),strings=word(0x18),strings_size=word(0x1C);
    auto text=[&](uint32_t offset,const char* value) {
        const size_t size=std::strlen(value)+1;
        return offset<=strings_size && size<=strings_size-offset && !std::memcmp(bytes.data()+strings+offset,value,size);
    };
    if(tree_size<44 || word(tree+4)!=1) return false;
    result.set=text(word(tree),"set");
    if(!result.set && !text(word(tree),"get")) return false;
    for(unsigned field:{8u,12u,16u}) if(word(tree+field)!=UINT32_MAX) return false;
    const auto child=word(tree+20);
    if(child!=44 || word(tree+24)!=child || child>tree_size || tree_size-child<28 ||
       !text(word(tree+28),"id") || word(tree+32)!=1 || word(tree+40)) return false;
    result.id=word(tree+36);
    const auto node=tree+child,attrs=word(node+4);
    if(!text(word(node),"param") || word(node+8) || attrs>(tree_size-child-28)/16 ||
       28+attrs*16!=tree_size-child) return false;
    for(unsigned field:{12u,16u,20u,24u}) if(word(node+field)!=UINT32_MAX) return false;
    bool found=false;
    for(unsigned i=0;i<attrs;++i) {
        const auto attr=node+28+i*16;
        if(word(attr)==UINT32_MAX) {
            if(word(attr+4) || word(attr+8) || word(attr+12)) return false;
            continue;
        }
        if(found || !text(word(attr),"payload") || word(attr+4)!=6) return false;
        const auto offset=word(attr+8),size=word(attr+12),files_size=word(0x34);
        if(offset>files_size || size>files_size-offset) return false;
        result.payload=word(0x30)+offset;result.size=size;found=true;
    }
    return found;
}
std::vector<uint8_t> para_reply(uint32_t id,const std::vector<uint8_t>& payload,int32_t status) {
    // VSH 4.93 0x1223E4/0x122784/0x123060: result root; successful
    // dispatch adds param/id/payload, failed dispatch retains only the result.
    const uint32_t tree=64,child=44,tree_size=status ? 44 : 120;
    const uint32_t strings=(tree+tree_size+15)&~15u,strings_size=status ? 7 : 24;
    const uint32_t files=(strings+strings_size+15)&~15u,file_size=status ? 0 : (uint32_t(payload.size())+15)&~15u;
    std::vector<uint8_t> reply(files+file_size);
    auto put=[&](uint32_t offset,uint32_t value) { write32(reply.data()+offset,value); };
    std::memcpy(reply.data(),"PARA",4);put(4,0x110);put(8,tree);put(12,tree_size);
    put(0x10,strings);put(0x18,strings);put(0x1C,strings_size);
    put(0x20,files);put(0x28,files);put(0x30,files);put(0x34,file_size);
    std::memcpy(reply.data()+strings,"result\0param\0id\0payload\0",strings_size);
    put(tree+4,1);
    for(unsigned field:{8u,12u,16u,20u,24u}) put(tree+field,UINT32_MAX);
    put(tree+28,0);put(tree+32,1);put(tree+36,uint32_t(status));
    if(!status) {
        put(tree+20,child);put(tree+24,child);
        const auto node=tree+child;put(node,7);put(node+4,3);
        for(unsigned field:{12u,16u,20u,24u}) put(node+field,UINT32_MAX);
        put(node+28,13);put(node+32,1);put(node+36,id);
        put(node+44,16);put(node+48,6);put(node+56,uint32_t(payload.size()));put(node+60,UINT32_MAX);
        std::memcpy(reply.data()+files,payload.data(),payload.size());
    }
    return reply;
}
std::vector<uint8_t> video_reply(const std::vector<uint8_t>& input,const Request& request,int ready) {
    std::vector<uint8_t> payload(input.begin()+request.payload,input.begin()+request.payload+request.size);
    const auto output=read32(payload.data());int32_t status=0;
    if(request.id==0x4B04) {
        // One primary scanout exists after successful backend initialization.
        const int32_t count=output>1 ? CELL_VIDEO_OUT_ERROR_UNSUPPORTED_VIDEO_OUT :
            output==0 && ready ? cellVideoOutGetNumberOfDevice(output) : 0;
        write32(payload.data()+4,uint32_t(count));
    } else if(request.id==0x4B06) {
        static_assert(sizeof(CellVideoOutState)==16);
        CellVideoOutState state{};
        status=ready ? cellVideoOutGetStateHost(output,read32(payload.data()+4),
            &state) : CELL_VIDEO_OUT_ERROR_DEVICE_NOT_FOUND;
        if(!status) std::memcpy(payload.data()+8,&state,sizeof state);
    } else if(request.id==0x4B07) {
        static_assert(sizeof(CellVideoOutConfiguration)==16);
        CellVideoOutConfiguration config{};
        std::memcpy(&config,payload.data()+4,sizeof config);
        status=ready ? cellVideoOutConfigureHost(output,&config,read32(payload.data()+20),read32(payload.data()+24)) :
            CELL_VIDEO_OUT_ERROR_DEVICE_NOT_FOUND;
    } else {
        static_assert(sizeof(CellVideoOutDeviceInfo)==456);
        CellVideoOutDeviceInfo info{};
        status=ready ? cellVideoOutGetDeviceInfoHost(output,read32(payload.data()+4),&info) : CELL_VIDEO_OUT_ERROR_DEVICE_NOT_FOUND;
        if(!status) std::memcpy(payload.data()+8,&info,sizeof info);
    }
    return para_reply(request.id,payload,status);
}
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
               (write+capacity-read)%capacity!=size%capacity || owner>2 || end>2 || (!owner && (size || end))) {
                sys_mutex_service_unlock(token);
                std::fputs("[native-blocked] invalid Sysutil ring state\n",stderr);ps3_native_stop();
            }
            if(owner==1 && (end==2 || size==capacity)) {
                std::vector<uint8_t> packet(size);
                for(uint32_t j=0;j<size;++j) packet[j]=bank.bytes[offset+(read+j)%capacity];
                Request call;
                if(end==2 && request(packet,call) && ((!call.set && ((call.id==0x4B04 && call.size==8) ||
                   (call.id==0x4B06 && call.size==24) || (call.id==0x4B05 && call.size==464))) ||
                   (call.set && call.id==0x4B07 && call.size==28))) {
                    const int ready=ppu_host_video_state();
                    if(ready<0) {
                        sys_mutex_service_unlock(token);pending_banks.fetch_or(1u<<i,std::memory_order_release);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;
                    }
                    const auto reply=video_reply(packet,call,ready);
                    for(uint32_t j=0;j<reply.size();++j) bank.bytes[offset+(write+j)%capacity]=reply[j];
                    write32(bank.bytes+12,write);write32(bank.bytes+8,(write+uint32_t(reply.size()))%capacity);
                    write32(bank.bytes+16,uint32_t(reply.size()));write32(bank.bytes+20,2);write32(bank.bytes+24,2);
                    sys_mutex_service_unlock(token);
                    ppu_context ctx{};
                    for(unsigned condition:{1u,0u}) {
                        ctx.gpr[3]=bank.conditions[condition];
                        if(sys_cond_signal_all(&ctx)) {
                            std::fputs("[native-blocked] Sysutil reply lost its condition\n",stderr);ps3_native_stop();
                        }
                    }
                    std::fprintf(stderr,"[sysutil-server] video query completed id=0x%04X output=%u backend=%s\n",
                        call.id,read32(packet.data()+call.payload),ready ? "ready" : "failed");
                    continue;
                }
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
