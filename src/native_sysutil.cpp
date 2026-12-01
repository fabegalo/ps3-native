#include "native_sysutil.h"
#include "../external/ps3recomp/runtime/syscalls/sys_memory.h"
#include "../external/ps3recomp/runtime/syscalls/sys_mutex.h"
#include "../external/ps3recomp/runtime/syscalls/sys_cond.h"
#include "../external/ps3recomp/runtime/syscalls/sys_event.h"
#include "../external/ps3recomp/libs/video/cellVideoOut.h"
#include "../external/ps3recomp/libs/system/cellGame.h"
#include <atomic>
#include <array>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <new>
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
bool started;
bool np_manager_subscribed;
struct BasicContext { std::array<uint8_t,9> id; uint8_t number; uint32_t sdk,ooc; };
std::vector<BasicContext> basic_contexts;
bool basic_active;
bool basic_presence_notified;
std::jthread worker;
uint32_t read32(const uint8_t* p) { return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3]; }
void write32(uint8_t* p,uint32_t v) { for(unsigned i=0;i<4;++i) p[i]=uint8_t(v>>(24-i*8)); }
void write64(uint8_t* p,uint64_t v) { for(unsigned i=0;i<8;++i) p[i]=uint8_t(v>>(56-i*8)); }
struct Request {
    uint32_t id=0,payload=0,size=0; bool set=false,game=false,np=false,basic=false;
    BasicContext context{};
};
bool request(const std::vector<uint8_t>& bytes,Request& result) {
    if(bytes.size()<64 || read32(bytes.data()+4)!=0x110) return false;
    result.game=!std::memcmp(bytes.data(),"GAME",4);
    result.np=!std::memcmp(bytes.data(),"NPMG",4);
    result.basic=!std::memcmp(bytes.data(),"NPBA",4);
    if(!result.game && !result.np && !result.basic && std::memcmp(bytes.data(),"PARA",4)) return false;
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
    if(result.basic) {
        if(tree_size==28 && text(word(tree),"basicGetInitialPresence") && !word(tree+4) && !word(0x34)) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            result.id=1;return true;
        }
        if(tree_size!=120 || !text(word(tree),"basicRegisterContext") || word(tree+4)!=2 ||
           word(tree+20)!=60 || word(tree+24)!=60 || !text(word(tree+60),"titleId") ||
           word(tree+64)!=2 || word(tree+68)) return false;
        for(unsigned field:{8u,12u,16u,72u,76u,80u,84u}) if(word(tree+field)!=UINT32_MAX) return false;
        unsigned root_seen=0,child_seen=0;uint32_t offsets[2]{};
        for(unsigned i=0;i<2;++i) {
            const auto attr=tree+28+i*16;
            const unsigned bit=text(word(attr),"ooc_flag") ? 1 : text(word(attr),"sdk_ver") ? 2 : 0;
            if(!bit || (root_seen&bit) || word(attr+4)!=1 || word(attr+12)) return false;
            root_seen|=bit;
            (bit==1 ? result.context.ooc : result.context.sdk)=word(attr+8);
            const auto file_attr=tree+88+i*16;
            const unsigned index=text(word(file_attr),"data") ? 0 : text(word(file_attr),"num") ? 1 : 2;
            if(index==2 || (child_seen&(1u<<index)) || word(file_attr+4)!=6 ||
               word(file_attr+12)!=(index ? 1u : 9u)) return false;
            child_seen|=1u<<index;offsets[index]=word(file_attr+8);
            const auto file_size=word(0x34),length=word(file_attr+12);
            if(offsets[index]>file_size || length>file_size-offsets[index]) return false;
        }
        if(offsets[1]>=offsets[0] && offsets[1]-offsets[0]<9) return false;
        std::memcpy(result.context.id.data(),bytes.data()+word(0x30)+offsets[0],9);
        result.context.number=bytes[word(0x30)+offsets[1]];
        // Older SDKs enter additional presence-maintenance paths not audited here.
        return int32_t(result.context.sdk)>0x0023FFFF;
    }
    if(result.game || result.np) {
        if(tree_size!=28 || word(tree+4) || word(0x34)) return false;
        if(result.np) {
            if(text(word(tree),"managerUnregisterCallbackExt")) result.id=1;
            else if(text(word(tree),"managerGetStatus")) result.id=2;
            else if(!text(word(tree),"managerRegisterCallbackExt")) return false;
        } else {
            if(text(word(tree),"close")) result.id=1;
            else if(!text(word(tree),"bootCheck")) return false;
        }
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        return true;
    }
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
std::vector<uint8_t> np_result(const char* kind,uint32_t status,bool session=false) {
    const uint32_t strings=session ? 128 : 112,files=session ? 144 : 128;
    std::vector<uint8_t> reply(files);
    auto put=[&](uint32_t address,uint32_t value) { write32(reply.data()+address,value); };
    std::memcpy(reply.data(),kind,4);put(4,0x110);put(8,64);put(12,session ? 60 : 44);
    put(16,strings);put(24,strings);put(28,session ? 14 : 7);put(32,files);put(40,files);put(48,files);
    std::memcpy(reply.data()+strings,"result\0status",session ? 14 : 7);put(68,session ? 2 : 1);
    for(unsigned offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
    const auto result=92+(session ? 16 : 0);put(result+4,1);put(result+8,status);
    if(session) {
        // VSH 4.93 0xF5638..0xF56A4: status is inserted before result.
        // This server has no authenticated NP session or online-state producer.
        put(92,7);put(96,1);put(100,uint32_t(-1));
    }
    return reply;
}
std::vector<uint8_t> np_reply(uint32_t operation) {
    if(operation==2) return np_result("NPMG",0,true);
    // VSH 4.93 0x1B5BAC/0x1B5C04 replaces one callback slot without an
    // immediate notification. State-changing NP services remain blocked.
    const bool previous=np_manager_subscribed;np_manager_subscribed=operation!=1;
    std::fprintf(stderr,"[sysutil-server] NP manager subscription %u -> %u\n",unsigned(previous),unsigned(np_manager_subscribed));
    return np_result("NPMG",0);
}
std::vector<uint8_t> basic_reply(const BasicContext& context) {
    // VSH 4.93 0xE1BAC / 0x1C1D1C: clear the active event context first;
    // duplicates compare nine ID bytes, independently of the number byte.
    basic_active=false;
    uint32_t status=context.id[0] ? 0 : 0x8002A6A3u;
    for(const auto& previous:basic_contexts) if(previous.id==context.id) status=0x8002A6A2u;
    if(!status) {
        try { basic_contexts.push_back(context);basic_active=true; }
        catch(const std::bad_alloc&) { status=0x8002A664u; }
    }
    std::fprintf(stderr,"[sysutil-server] NP Basic context registered=%zu active=%u status=0x%08X\n",
        basic_contexts.size(),unsigned(basic_active),status);
    return np_result("NPBA",status);
}
std::vector<uint8_t> basic_presence_reply() {
    // VSH 4.93 0x25B344 -> 0xDF87C -> 0xDDF4C: completion of the
    // actually empty offline presence list, once, via the original event queue.
    if(!basic_contexts.empty() && !basic_presence_notified) {
        bool delivered=false;
        for(unsigned index=0;index<4;++index) {
            const auto key=UINT64_C(0x8006010000000100)|index;
            if(!sys_event_find_queue_by_key(key)) continue;
            const auto port=sys_event_port_create_direct(SYS_EVENT_PORT_IPC,0);
            if(!port) { std::fputs("[native-blocked] NP Basic event port allocation failed\n",stderr);ps3_native_stop(); }
            ppu_context ctx{};ctx.gpr[3]=port;ctx.gpr[4]=key;
            const auto connected=sys_event_port_connect_ipc(&ctx);
            int64_t sent=connected;
            if(!connected) {
                ctx.gpr[3]=port;ctx.gpr[4]=0x10C;ctx.gpr[5]=0;ctx.gpr[6]=7;
                sent=sys_event_port_send(&ctx);
                ctx.gpr[3]=port;
                if(sys_event_port_disconnect(&ctx)) { std::fputs("[native-blocked] NP Basic event disconnect failed\n",stderr);ps3_native_stop(); }
            }
            ctx.gpr[3]=port;
            if(sys_event_port_destroy(&ctx) || sent) {
                std::fputs("[native-blocked] NP Basic completion could not reach its original queue\n",stderr);ps3_native_stop();
            }
            delivered=true;
        }
        if(!delivered) { std::fputs("[native-blocked] NP Basic completion has no original event queue\n",stderr);ps3_native_stop(); }
        basic_presence_notified=true;
        std::fputs("[sysutil-server] NP Basic empty presence completed through original event queue\n",stderr);
    }
    return np_result("NPBA",0);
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
std::vector<uint8_t> game_reply(bool close) {
    uint32_t type=0,attributes=0;CellGameContentSize size{};char directory[CELL_GAME_DIRNAME_SIZE]{};
    char info[CELL_GAME_PATH_MAX]{},user[CELL_GAME_PATH_MAX]{};
    const int32_t status=close ? cellGameContentPermitHost(info,user) : cellGameBootCheckHost(&type,&attributes,&size,directory);
    // VSH 4.93 0x12C150 / 0x12CF04: open/close with five/three attribute slots.
    const char open_names[]="open\0elmResult\0elmType\0elmAttribute\0elmSizeInfo\0elmDirName\0";
    const char close_names[]="close\0elmResult\0elmContentInfoPath\0elmGameDataPath\0";
    const char* names=close ? close_names : open_names;
    const auto names_size=close ? sizeof(close_names)-1 : sizeof(open_names)-1;
    std::vector<uint8_t> strings(names,names+names_size);
    const uint32_t directory_offset=uint32_t(strings.size()),directory_size=uint32_t(std::strlen(directory));
    uint32_t info_offset=0,user_offset=0;
    if(!status) {
        if(close) {
            info_offset=uint32_t(strings.size());strings.insert(strings.end(),info,info+std::strlen(info)+1);
            user_offset=uint32_t(strings.size());strings.insert(strings.end(),user,user+std::strlen(user)+1);
        } else strings.insert(strings.end(),directory,directory+directory_size+1);
    }
    const uint32_t count=close ? 3 : 5,tree_size=28+count*16,file_size=status || close ? 0 : 16;
    const uint32_t strings_offset=(64+tree_size+15)&~15u,files=(strings_offset+uint32_t(strings.size())+15)&~15u;
    std::vector<uint8_t> reply(files+file_size);
    auto put=[&](uint32_t address,uint32_t value) { write32(reply.data()+address,value); };
    std::memcpy(reply.data(),"GAME",4);put(4,0x110);put(8,64);put(12,tree_size);
    put(16,strings_offset);put(24,strings_offset);put(28,uint32_t(strings.size()));
    put(32,files);put(40,files);put(48,files);put(52,file_size);
    std::memcpy(reply.data()+strings_offset,strings.data(),strings.size());
    put(68,count);for(unsigned offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
    uint32_t attrs[5][4]={{5,1,uint32_t(status),0},{15,1,type,0},{23,1,attributes,0},
                              {36,6,0,12},{48,3,directory_offset,directory_size}};
    if(close) {
        attrs[0][0]=6;
        attrs[1][0]=16;attrs[1][1]=3;attrs[1][2]=info_offset;attrs[1][3]=uint32_t(std::strlen(info));
        attrs[2][0]=35;attrs[2][1]=3;attrs[2][2]=user_offset;attrs[2][3]=uint32_t(std::strlen(user));
    }
    if(status) for(unsigned i=1;i<count;++i) { attrs[i][0]=UINT32_MAX;attrs[i][1]=attrs[i][2]=attrs[i][3]=0; }
    for(unsigned i=0;i<count;++i) for(unsigned j=0;j<4;++j) put(92+i*16+j*4,attrs[i][j]);
    if(file_size) {
        put(files,uint32_t(size.hddFreeSizeKB));put(files+4,uint32_t(size.sizeKB));put(files+8,uint32_t(size.sysSizeKB));
    }
    return reply;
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
                if(end==2 && request(packet,call) && (call.game || ((call.np || call.basic) && i==0) || (!call.set && ((call.id==0x4B04 && call.size==8) ||
                   (call.id==0x4B06 && call.size==24) || (call.id==0x4B05 && call.size==464))) ||
                   (call.set && call.id==0x4B07 && call.size==28))) {
                    const int ready=ppu_host_video_state();
                    if(!call.game && !call.np && !call.basic && ready<0) {
                        sys_mutex_service_unlock(token);pending_banks.fetch_or(1u<<i,std::memory_order_release);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;
                    }
                    const auto reply=call.game ? game_reply(call.id==1) : call.np ? np_reply(call.id) :
                        call.basic ? (call.id==1 ? basic_presence_reply() : basic_reply(call.context)) : video_reply(packet,call,ready);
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
                    if(call.game) std::fprintf(stderr,"[sysutil-server] GAME %s completed\n",call.id==1 ? "close" : "bootCheck");
                    else if(!call.np && !call.basic) std::fprintf(stderr,"[sysutil-server] video query completed id=0x%04X output=%u backend=%s\n",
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
