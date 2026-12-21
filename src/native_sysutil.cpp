#include "native_sysutil.h"
#include "native_storage.h"
#include "native_savedata.h"
#include "native_trophy.h"
#include "../external/ps3recomp/runtime/syscalls/sys_memory.h"
#include "../external/ps3recomp/runtime/syscalls/sys_mutex.h"
#include "../external/ps3recomp/runtime/syscalls/sys_cond.h"
#include "../external/ps3recomp/runtime/syscalls/sys_event.h"
#include "../external/ps3recomp/libs/video/cellVideoOut.h"
#include "../external/ps3recomp/libs/misc/cellAvconfExt.h"
#include "../external/ps3recomp/libs/system/cellGame.h"
#include "../external/ps3recomp/libs/system/cellSysutil.h"
#include "../external/ps3recomp/libs/network/sceNpTrophy.h"
#include <atomic>
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" [[noreturn]] void ps3_native_stop();
extern "C" __attribute__((weak)) int ps3_native_ui_show_save(uint32_t,uint32_t) {
    std::fputs("[native-blocked] original UI service is not prepared\n",stderr);ps3_native_stop();
}
extern "C" __attribute__((weak)) int ps3_native_ui_hide_save() {
    std::fputs("[native-blocked] original UI hide service is not prepared\n",stderr);ps3_native_stop();
}
extern "C" int ppu_host_video_state();
extern "C" int32_t ps3_native_audio_output_count(uint32_t);
extern "C" int32_t ps3_native_audio_device_info(uint32_t,uint32_t,void*);
extern "C" int32_t ps3_native_audio_configure(uint32_t,const void*,uint32_t,uint32_t);
extern "C" int32_t ps3_native_bgm_status(void*);
extern "C" int32_t sys_process_getpid();
extern "C" int32_t ps3_native_trophy_register_host(int32_t,int32_t,uint32_t,void(*)(void*,uint32_t,uint32_t,uint32_t),void*);
extern "C" int32_t ps3_native_trophy_destroy_handle_host(int32_t);
extern "C" int32_t ps3_native_trophy_destroy_context_host(int32_t);
extern "C" int32_t ps3_native_trophy_term_host();
extern "C" int32_t ps3_native_trophy_unlock_host(int32_t,int32_t,uint32_t,int32_t,int32_t*);
extern "C" int32_t ps3_native_trophy_game_identity_host(int32_t,int32_t,uint32_t,char*);

namespace {
struct Region { uint64_t key; uint32_t size, alignment, address=0; uint8_t* bytes=nullptr; };
Region regions[]={{UINT64_C(0x8006040000000401),0x10000,0x10000},
                  {UINT64_C(0x8006010000000010),0x10000,0x10000}};
struct Output {
    std::vector<uint8_t> bytes;bool stream=false;size_t offset=0;
    Output(std::vector<uint8_t> bytes,bool stream=false):bytes(std::move(bytes)),stream(stream) {}
};
struct Bank { uint8_t* bytes=nullptr; uint32_t mutex=0, conditions[4]{};std::deque<Output> outgoing; } banks[2];
uint32_t callback_ports[4]{};
bool command_banks[2]{};
std::mutex wake_mutex;
std::condition_variable wake_cv;
std::atomic<unsigned> pending_banks{0};
bool started;
bool np_manager_subscribed;
struct LookupSession { uint32_t user; };
std::unique_ptr<LookupSession> lookup_session;
struct SaveStore { uint32_t user;std::string guest,directory;std::vector<std::string> directories;std::unique_ptr<native_savedata::Transaction> transaction;std::unique_ptr<native_savedata::Write> write;bool reading=false,indicator=false;native_savedata::Generation generation; };
struct SaveLease { bool active=false;uint32_t type=0,option=0;std::unique_ptr<SaveStore> store;std::array<uint8_t,64> last_abort{}; } save_lease;
// Host quit waits while a native save lease is held, as it does for cellSaveData.
std::atomic<bool> save_in_flight{false};
struct BasicContext { std::array<uint8_t,9> id; uint8_t number; uint32_t sdk,ooc; };
std::vector<BasicContext> basic_contexts;
bool basic_active;
bool basic_presence_notified;
// std::thread, not std::jthread: the libc++ of AppleClang 17 (macOS 15 runners) lacks jthread.
std::thread worker;
std::atomic<bool> worker_stop{false};
void stop_worker() {
    if(!worker.joinable()) return;
    worker_stop.store(true,std::memory_order_release);wake_cv.notify_all();worker.join();
}
uint32_t read32(const uint8_t* p) { return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3]; }
void write32(uint8_t* p,uint32_t v) { for(unsigned i=0;i<4;++i) p[i]=uint8_t(v>>(24-i*8)); }
void write64(uint8_t* p,uint64_t v) { for(unsigned i=0;i<8;++i) p[i]=uint8_t(v>>(56-i*8)); }
struct Request {
    uint32_t id=0,payload=0,size=0,handle=0; bool set=false,game=false,np=false,basic=false,sysparam=false,user=false,trophy=false,save=false,command=false,music=false,cache=false,netctl=false,lookup=false;
    BasicContext context{};
    std::string directory,value;
    std::array<uint8_t,64> cancellation{};
    std::array<uint8_t,1552> save_metadata{};
    std::array<uint8_t,48> file_set{};
    bool save_indicator=false;
    uint32_t indicator_position=0,indicator_mode=0;
    uint32_t progress=0;
};
bool request(const std::vector<uint8_t>& bytes,Request& result) {
    if(bytes.size()<64 || read32(bytes.data()+4)!=0x110) return false;
    result.game=!std::memcmp(bytes.data(),"GAME",4);
    result.np=!std::memcmp(bytes.data(),"NPMG",4);
    result.basic=!std::memcmp(bytes.data(),"NPBA",4);
    result.user=!std::memcmp(bytes.data(),"USRI",4);
    result.trophy=!std::memcmp(bytes.data(),"NPTR",4);
    result.save=!std::memcmp(bytes.data(),"SAVE",4);
    result.command=!std::memcmp(bytes.data(),"CMND",4);
    result.music=!std::memcmp(bytes.data(),"MUSC",4);
    result.cache=!std::memcmp(bytes.data(),"GDAT",4);
    result.netctl=!std::memcmp(bytes.data(),"NTCL",4);
    result.lookup=!std::memcmp(bytes.data(),"NPLU",4);
    if(!result.game && !result.np && !result.basic && !result.user && !result.trophy && !result.save && !result.command && !result.music && !result.cache && !result.netctl && !result.lookup && std::memcmp(bytes.data(),"PARA",4)) return false;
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
    if(result.lookup) {
        if(tree_size!=28 || word(tree+4) || word(0x34)) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        if(text(word(tree),"c7yLookupInit")) result.id=0;
        else if(text(word(tree),"c7yLookupTerm")) result.id=1;
        else return false;
        return true;
    }
    if(result.netctl) {
        if(tree_size!=44 || !text(word(tree),"getstate") || word(tree+4)!=1 || word(0x34) ||
           word(tree+28)!=UINT32_MAX || word(tree+32) || word(tree+36) || word(tree+40)) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        return true;
    }
    if(result.cache) {
        if(tree_size==28 && text(word(tree),"cacheClear")) {
            if(word(tree+4) || word(0x34)) return false;
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            result.id=1;return true;
        }
        if(tree_size!=44 || !text(word(tree),"cacheInit") || word(tree+4)!=1 ||
           !text(word(tree+28),"elmSysCacheParam") || word(tree+32)!=6 || word(tree+36) ||
           word(tree+40)!=0x444 || word(0x34)!=0x450) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        const auto* param=bytes.data()+word(0x30);
        const auto* end=static_cast<const uint8_t*>(std::memchr(param,0,32));
        if(!end || end==param || read32(param+0x440)) return false;
        result.directory.assign(reinterpret_cast<const char*>(param),size_t(end-param));return true;
    }
    if(result.music) {
        if(tree_size!=28 || word(tree+4) || word(0x34)) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        result.id=text(word(tree),"BgmPlaybackEnable") ? 1 : text(word(tree),"BgmPlaybackDisable") ? 2 :
            text(word(tree),"BgmPlaybackGetStatus") ? 3 : 0;
        return result.id!=0;
    }
    if(result.command) {
        if((tree_size!=28 && tree_size!=76) || !text(word(tree),"connect") || word(0x34)) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        if(tree_size==28 && !word(tree+4)) { result.id=2;return true; }
        if(tree_size!=76 || word(tree+4)!=3) return false;
        unsigned seen=0;
        for(unsigned field=28;field<tree_size;field+=16) {
            const auto attr=tree+field;
            const unsigned bit=text(word(attr),"port")?1:text(word(attr),"pid")?2:text(word(attr),"mcid")?4:0;
            if(!bit || (seen&bit) || word(attr+4)!=1 || word(attr+12)) return false;
            seen|=bit;
            if(bit==1) result.payload=word(attr+8);
            else if(bit==2) result.handle=word(attr+8);
            else result.size=word(attr+8);
        }
        result.id=1;return seen==7;
    }
    if(result.save) {
        if(tree_size==124 && text(word(tree),"getDirList") && word(tree+4)==6 && !word(0x34)) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            unsigned seen=0;
            for(unsigned field=28;field<tree_size;field+=16) {
                const auto attr=tree+field;
                const unsigned bit=text(word(attr),"elmUserId")?1:text(word(attr),"elmSearchType")?2:
                    text(word(attr),"elmSortType")?4:text(word(attr),"elmSortOrder")?8:
                    text(word(attr),"elmDirNamePlefix")?16:text(word(attr),"elmDirListNumMax")?32:0;
                if(!bit || (seen&bit)) return false;seen|=bit;
                const auto value=word(attr+8),length=word(attr+12);
                if(bit==16) {
                    if(word(attr+4)!=3 || !length || length>=32 || value>=strings_size || length>=strings_size-value ||
                       bytes[strings+value+length] || std::memchr(bytes.data()+strings+value,0,length)) return false;
                    result.directory.assign(reinterpret_cast<const char*>(bytes.data()+strings+value),length);
                    if(result.directory.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=result.directory.npos) return false;
                } else {
                    if(word(attr+4)!=1 || length || ((bit==1 || bit==2)?value!=0:(bit==32?value>65536:value>1))) return false;
                    if(bit==32) result.handle=value;
                }
            }
            result.id=7;return seen==63;
        }
        const bool reading=tree_size==92 && text(word(tree),"readData");
        if(tree_size==92 && (reading || text(word(tree),"writeData")) && word(tree+4)==4) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            unsigned seen=0;
            for(unsigned field=28;field<tree_size;field+=16) {
                const auto attr=tree+field;
                const unsigned bit=text(word(attr),"elmDataFileSet")?1:text(word(attr),"elmFileType")?2:
                    text(word(attr),"elmFileName")?4:text(word(attr),"elmProgress")?8:0;
                if(!bit || (seen&bit)) return false;seen|=bit;
                const auto offset=word(attr+8),length=word(attr+12);
                if(bit==1) {
                    if(word(attr+4)!=6 || length!=48 || offset>word(0x34) || length>word(0x34)-offset) return false;
                    std::memcpy(result.file_set.data(),bytes.data()+word(0x30)+offset,48);
                } else if(bit==4) {
                    if(word(attr+4)!=3 || !length || length>12 || offset>=strings_size || length>=strings_size-offset ||
                       bytes[strings+offset+length] || std::memchr(bytes.data()+strings+offset,0,length)) return false;
                    result.directory.assign(reinterpret_cast<const char*>(bytes.data()+strings+offset),length);
                } else {
                    // VSH readData 132D90 stores progress locally; the original game route does not consume it.
                    if(word(attr+4)!=1 || length || (bit==2 && offset>5)) return false;
                    if(bit==2) result.payload=offset;
                    if(bit==8) result.progress=offset;
                }
            }
            const auto* file=result.file_set.data();
            if(seen!=15 || read32(file+4) || read32(file+8)!=result.payload ||
               (reading?read32(file)!=0:(read32(file)!=1 && read32(file)!=3)) || read32(file+36)>read32(file+40) ||
               (read32(file+36) && !read32(file+44)) || uint64_t(read32(file+32))+read32(file+36)>UINT32_MAX) return false;
            result.id=reading?6:5;return true;
        }
        if(tree_size==156 && text(word(tree),"openSaveData") && word(tree+4)==8) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            unsigned seen=0;
            uint32_t indicator_pointer=0;
            std::array<std::pair<uint32_t,uint32_t>,3> spans{};unsigned span_count=0;
            for(unsigned field=28;field<tree_size;field+=16) {
                const auto attr=tree+field;
                if(word(attr)==UINT32_MAX) {
                    if(word(attr+4) || word(attr+8) || word(attr+12)) return false;
                    continue;
                }
                const unsigned bit=text(word(attr),"elmUtilType")?1:text(word(attr),"elmUserId")?2:
                    text(word(attr),"elmDirName")?4:text(word(attr),"elmDataStat")?8:
                    text(word(attr),"elmSysFileParam")?16:text(word(attr),"elmProgress")?32:
                    text(word(attr),"elmIndicator")?64:0;
                if(!bit || (seen&bit)) return false;seen|=bit;
                const auto offset=word(attr+8),length=word(attr+12);
                if(bit==4) {
                    if(word(attr+4)!=3 || !length || length>=32 || offset>=strings_size || length>=strings_size-offset ||
                       bytes[strings+offset+length] || std::memchr(bytes.data()+strings+offset,0,length)) return false;
                    result.directory.assign(reinterpret_cast<const char*>(bytes.data()+strings+offset),length);
                    if(result.directory=="." || result.directory==".." || result.directory.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=result.directory.npos) return false;
                } else if(bit==8 || bit==16 || bit==64) {
                    if(word(attr+4)!=6 || length!=(bit==8?12u:bit==16?1552u:24u) || offset>word(0x34) || length>word(0x34)-offset) return false;
                    for(unsigned j=0;j<span_count;++j)
                        if(offset<spans[j].second && spans[j].first<offset+length) return false;
                    spans[span_count++]={offset,offset+length};
                    const auto* data=bytes.data()+word(0x30)+offset;
                    if(bit==8) { result.set=read32(data)!=0;result.handle=read32(data+4);indicator_pointer=read32(data+8); }
                    else if(bit==16) std::memcpy(result.save_metadata.data(),data,1552);
                    else {
                        result.save_indicator=true;result.indicator_position=read32(data);result.indicator_mode=read32(data+4);
                        const auto position=result.indicator_position;
                        if((position&~0x3Fu) || (position&15)>4 || (position>>4)>2 || result.indicator_mode>3) return false;
                        for(unsigned j=8;j<24;j+=4) if(read32(data+j)) return false;
                    }
                } else {
                    if(word(attr+4)!=1 || length || (bit==1?(offset>1 && offset!=3):offset!=0)) return false;
                    if(bit==1) result.payload=offset;
                }
            }
            if(result.payload==1 || result.payload==3) {
                // Original game utility 18FCC reads the low halfword; bit 16 only disables trophy ownership checks.
                // Native loads still require the current user's verified save and authenticate every secure file.
                if(seen!=47 || result.set || (result.handle&~0x10000u)>1 || indicator_pointer) return false;
                result.id=4;return true;
            }
            if((seen!=63 && seen!=127) || bool(indicator_pointer)!=result.save_indicator ||
               !result.set || result.handle>3) return false;
            for(const auto& field: {std::pair{0u,128u},std::pair{128u,128u},std::pair{256u,1024u},std::pair{1288u,8u}})
                if(!std::memchr(result.save_metadata.data()+field.first,0,field.second)) return false;
            // listParam is a separate bounded string, not reserved padding.
            for(unsigned i=1280;i<1288;++i) if(result.save_metadata[i]) return false;
            for(unsigned i=1296;i<1552;++i) if(result.save_metadata[i]) return false;
            result.id=4;return true;
        }
        if(tree_size==60 && text(word(tree),"abort") && word(tree+4)==2 && text(word(tree+28),"elmAbortParam") &&
           word(tree+32)==6 && word(tree+40)==64 && word(tree+44)==UINT32_MAX && !word(tree+48) && !word(tree+52) && !word(tree+56)) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            const auto offset=word(tree+36);
            if(offset>word(0x34) || word(0x34)-offset<64) return false;
            std::memcpy(result.cancellation.data(),bytes.data()+word(0x30)+offset,64);
            const auto* parameter=result.cancellation.data();
            const bool completed=!read32(parameter+8) && !read32(parameter+12) && !read32(parameter+16);
            const auto callback_result=read32(parameter+12),callback_argument=read32(parameter+16);
            const bool callback_error=read32(parameter+8)==0x8002B401u &&
                ((callback_result==UINT32_MAX && callback_argument<=INT32_MAX) ||
                 (callback_result==uint32_t(-4) && !callback_argument)); // Original ERR_NODATA, no error message/size argument.
            // Original libsysutil EB48..EB54 adds 0x10 for OK_LAST_NOCONFIRM.
            const auto option=read32(parameter);
            if(((option&~0x10u)!=0x102 && (option&~0x10u)!=0x202) || ((option&0x10u) && !completed) ||
               read32(parameter+4)>3 || (!completed && (!callback_error || read32(parameter+4)>1))) return false;
            // Original AutoSave2 10E7C -> C878 r16 -> C5B8 r10: errDialog, not padding.
            // Success bypasses the original error dialog at VSH 138228; errors with it still require the original visual.
            if(read32(parameter+20) || read32(parameter+28) || read32(parameter+24)>1 ||
               (!completed && read32(parameter+24)))return false;
            const auto* name=reinterpret_cast<const char*>(parameter+32);
            const auto* end=static_cast<const char*>(std::memchr(name,0,32));
            if(!end || (end==name && read32(parameter+4)<2)) return false;
            result.directory.assign(name,end);result.id=3;result.payload=read32(parameter+4);result.size=read32(parameter);return true;
        }
        if(tree_size==108 && text(word(tree),"getSaveDataStat") && word(tree+4)==5 && !word(0x34)) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            unsigned seen=0;
            for(unsigned field=28;field<tree_size;field+=16) {
                const auto attr=tree+field;
                const unsigned bit=text(word(attr),"elmUtilOption")?1:text(word(attr),"elmUtilType")?2:
                    text(word(attr),"elmUserId")?4:text(word(attr),"elmDirName")?8:text(word(attr),"elmFileListNumMax")?16:0;
                if(!bit || (seen&bit)) return false;seen|=bit;
                if(bit==8) {
                    const auto offset=word(attr+8),length=word(attr+12);
                    if(word(attr+4)!=3 || !length || length>=32 || offset>=strings_size || length>=strings_size-offset ||
                       bytes[strings+offset+length] || std::memchr(bytes.data()+strings+offset,0,length)) return false;
                    result.directory.assign(reinterpret_cast<const char*>(bytes.data()+strings+offset),length);
                    if(result.directory=="." || result.directory==".." || result.directory.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=std::string::npos) return false;
                } else {
                    if(word(attr+4)!=1 || word(attr+12)) return false;
                    const auto value=word(attr+8);
                    if((bit==1 && value!=0x102 && value!=0x202) || (bit==2 && value>1 && value!=3) || (bit==4 && value) || (bit==16 && value>INT32_MAX)) return false;
                    if(bit==1) result.size=value;
                    if(bit==2) result.payload=value;
                    if(bit==16) result.handle=value;
                }
            }
            result.id=2;return seen==31;
        }
        if(tree_size!=60 && tree_size!=76) return false;
        const bool load=text(word(tree),"loadModules");
        if(tree_size!=(load?76u:60u) || (!load && !text(word(tree),"getOwnerShip")) || word(tree+4)!=(load?3u:2u) ||
           (!load && word(0x34))) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        unsigned seen=0;
        for(unsigned field=28;field<tree_size;field+=16) {
            const auto bit=text(word(tree+field),"elmUtilType")?1u:text(word(tree+field),"elmUtilOption")?2u:
                load && text(word(tree+field),"elmContainer")?4u:0u;
            if(!bit || (seen&bit)) return false;
            seen|=bit;
            if(bit==4) {
                const auto offset=word(tree+field+8);
                if(word(tree+field+4)!=6 || word(tree+field+12)!=4 || offset>word(0x34) || word(0x34)-offset<4) return false;
                result.handle=word(word(0x30)+offset);
            } else {
                if(word(tree+field+4)!=1 || word(tree+field+12)) return false;
                (bit==1?result.payload:result.size)=word(tree+field+8);
            }
        }
        // VSH 4.93 135124/1311E0 maps ownership types 0..3 to class 4 with no flags.
        // The two list-auto types share backend initialization; list/stat/file operations validate separately.
        // 1351BC uses only the low option byte for ownership. 133B5C tests
        // bit 0x10000 for backend mode; both audited 0x102/0x202 keep it clear.
        // Preserve the full option in the lease; later operations validate separately.
        result.id=load?1:0;
        return seen==(load?7u:3u) && result.payload<=3 && (result.size==0x102 || result.size==0x202) && (!load || result.handle==UINT32_MAX);
    }
    if(result.trophy) {
        if(tree_size==152 && text(word(tree),"2") && word(tree+4)==6 && !word(0x34)) {
            for(unsigned field:{8u,12u,16u}) if(word(tree+field)!=UINT32_MAX) return false;
            if(word(tree+20)!=124 || word(tree+24)!=124 || !text(word(tree+28),"context") ||
               word(tree+32)!=1 || word(tree+40) || !text(word(tree+44),"mem_context") ||
               word(tree+48)!=1 || word(tree+56) || word(tree+128) || word(tree+132)) return false;
            for(unsigned field:{60u,76u,92u,108u,136u,140u,144u,148u}) if(word(tree+field)!=UINT32_MAX) return false;
            for(unsigned field:{64u,68u,72u,80u,84u,88u,96u,100u,104u,112u,116u,120u}) if(word(tree+field)) return false;
            result.size=text(word(tree+124),"gameDetails")?1:text(word(tree+124),"gameData")?2:0;
            result.payload=word(tree+36);result.handle=word(tree+52);result.id='2';return result.size!=0;
        }
        if(tree_size==28 && text(word(tree),"term") && !word(tree+4) && !word(0x34)) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            result.id='T';return true;
        }
        if(tree_size==44 && (text(word(tree),"9") || text(word(tree),"1")) && word(tree+4)==1 && !word(0x34)) {
            const bool context=text(word(tree),"1");
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            if(!text(word(tree+28),context?"context":"mem_context") || word(tree+32)!=1 || word(tree+40)) return false;
            result.id=context?'1':'9';result.handle=word(tree+36);return true;
        }
        if(tree_size==76 && text(word(tree),"7") && word(tree+4)==3 && !word(0x34)) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            unsigned seen=0;
            for(unsigned field=28;field<tree_size;field+=16) {
                const auto bit=text(word(tree+field),"context")?1u:text(word(tree+field),"mem_context")?2u:
                    text(word(tree+field),"flag_id")?4u:0u;
                if(!bit || (seen&bit) || word(tree+field+4)!=1 || word(tree+field+12)) return false;
                seen|=bit;
                (bit==1?result.payload:bit==2?result.handle:result.size)=word(tree+field+8);
            }
            result.id='7';return seen==7;
        }
        const bool install=tree_size==76 && text(word(tree),"i");
        const bool status=tree_size==76 && (install || text(word(tree),"h"));
        const bool unlock_state=tree_size==60 && text(word(tree),"m");
        if((status || unlock_state || (tree_size==60 && text(word(tree),"o"))) && word(tree+4)==(status?3u:2u) && (status || !word(0x34))) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            unsigned seen=0;
            for(unsigned field=28;field<tree_size;field+=16) {
                const auto bit=text(word(tree+field),"context")?1u:text(word(tree+field),"mem_context")?2u:
                    status && text(word(tree+field),"options")?4u:0u;
                if(!bit || (seen&bit)) return false;seen|=bit;
                if(bit==4) {
                    const auto offset=word(tree+field+8);
                    if(word(tree+field+4)!=6 || word(tree+field+12)!=8 || offset>word(0x34) || word(0x34)-offset<8) return false;
                    // VSH 4.93 handlers 0x1902A4/0x190634 deserialize options but never consume the field.
                    // Accept the audited client bit; other bits remain gated.
                    if(word(word(0x30)+offset) || word(word(0x30)+offset+4)>1u) return false;
                } else {
                    if(word(tree+field+4)!=1 || word(tree+field+12)) return false;
                    (bit==1?result.payload:result.handle)=word(tree+field+8);
                }
            }
            result.id=install?'i':status?'h':unlock_state?'m':'o';return seen==(status?7u:3u);
        }
        if(tree_size==60 && text(word(tree),"8") && word(tree+4)==2 && !word(0x34)) {
            for(unsigned field:{8u,12u,16u,20u,24u,28u,44u}) if(word(tree+field)!=UINT32_MAX) return false;
            for(unsigned field:{32u,36u,40u,48u,52u,56u}) if(word(tree+field)) return false;
            result.id=8;return true;
        }
        if(tree_size!=136 || !text(word(tree),"f") || word(tree+4)!=3 || word(tree+20)!=76 || word(tree+24)!=76 ||
           !text(word(tree+76),"npCommId") || word(tree+80)!=2 || !text(word(tree+28),"np_comm_sign") ||
           word(tree+32)!=6 || word(tree+40)!=160 || !text(word(tree+44),"options") || word(tree+48)!=6 || word(tree+56)!=8 ||
           !text(word(tree+104),"np_comm_id_data") || word(tree+108)!=6 || word(tree+116)!=9 ||
           !text(word(tree+120),"np_comm_id_num") || word(tree+124)!=6 || word(tree+132)!=1 ||
           word(tree+60)!=UINT32_MAX || word(tree+64) || word(tree+68) || word(tree+72) || word(tree+84)) return false;
        for(unsigned field:{8u,12u,16u,88u,92u,96u,100u}) if(word(tree+field)!=UINT32_MAX) return false;
        for(unsigned attr:{28u,44u,104u,120u}) {
            const auto offset=word(tree+attr+8),size=word(tree+attr+12);
            if(offset>word(0x34) || size>word(0x34)-offset) return false;
            for(unsigned other:{28u,44u,104u,120u}) if(other<attr) {
                const auto earlier=word(tree+other+8),length=word(tree+other+12);
                if(offset<earlier+length && earlier<offset+size) return false;
            }
        }
        const auto files=word(0x30),options=files+word(tree+52);
        if(word(options) || word(options+4)) return false;
        const auto identity=files+word(tree+112);std::memcpy(result.context.id.data(),bytes.data()+identity,9);
        result.context.number=bytes[files+word(tree+128)];result.payload=files+word(tree+36);return true;
    }
    if(result.basic) {
        if(tree_size==28 && (text(word(tree),"basicGetInitialPresence") || text(word(tree),"basicGetEvent")) && !word(tree+4) && !word(0x34)) {
            for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
            result.id=text(word(tree),"basicGetEvent") ? 2 : 1;return true;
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
    if(result.game && tree_size==60 && text(word(tree),"create")) {
        // VSH 4.93 0x12CCD0..0x12CE80: exact 212-byte init block and mode.
        if(word(tree+4)!=2) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        unsigned seen=0;
        for(unsigned field=28;field<tree_size;field+=16) {
            const auto attr=tree+field;
            const unsigned bit=text(word(attr),"elmSetData")?1:text(word(attr),"elmMode")?2:0;
            if(!bit || (seen&bit)) return false;
            seen|=bit;
            if(bit==1) {
                const auto offset=word(attr+8),length=word(attr+12),files_size=word(0x34);
                if(word(attr+4)!=6 || length!=sizeof(CellGameSetInitParams) || offset>files_size || length>files_size-offset) return false;
                result.payload=word(0x30)+offset;result.size=length;
            } else if(word(attr+4)!=1 || word(attr+8) || word(attr+12)) return false;
        }
        if(seen!=3) return false;
        for(unsigned field:{138u,139u}) if(bytes[result.payload+field]) return false;
        for(unsigned field=146;field<sizeof(CellGameSetInitParams);++field) if(bytes[result.payload+field]) return false;
        result.id=4;return true;
    }
    if(result.game && tree_size==60 && text(word(tree),"getStr")) {
        if(word(tree+4)!=2 || word(0x34)) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        unsigned seen=0;
        for(unsigned field=28;field<tree_size;field+=16) {
            const auto attr=tree+field;
            const unsigned bit=text(word(attr),"elmDataId")?1:text(word(attr),"elmMode")?2:0;
            if(!bit || (seen&bit) || word(attr+4)!=1 || word(attr+12)) return false;
            seen|=bit;
            if(bit==1) result.payload=word(attr+8);else result.size=word(attr+8);
        }
        result.id=3;return seen==3 && (result.payload==CELL_GAME_PARAMID_TITLE_ID || result.payload==CELL_GAME_PARAMID_VERSION ||
            result.payload==CELL_GAME_PARAMID_PS3_SYSTEM_VER || result.payload==CELL_GAME_PARAMID_APP_VER) && !result.size;
    }
    if(result.game && tree_size==76 && text(word(tree),"setStr")) {
        // VSH 4.93 0x12DB78..0x12DC74: ID, UTF-8 string, mode, then scalar result.
        if(word(tree+4)!=3 || word(0x34)) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        unsigned seen=0;
        for(unsigned field=28;field<tree_size;field+=16) {
            const auto attr=tree+field;
            const unsigned bit=text(word(attr),"elmDataId")?1:text(word(attr),"elmDataStr")?2:text(word(attr),"elmMode")?4:0;
            if(!bit || (seen&bit)) return false;
            seen|=bit;
            if(bit==2) {
                const auto offset=word(attr+8),length=word(attr+12);
                if(word(attr+4)!=3 || length>=128 || offset>=strings_size || length>=strings_size-offset ||
                   bytes[strings+offset+length] || std::memchr(bytes.data()+strings+offset,0,length)) return false;
                result.value.assign(reinterpret_cast<const char*>(bytes.data()+strings+offset),length);
            } else {
                if(word(attr+4)!=1 || word(attr+12)) return false;
                if(bit==1) result.payload=word(attr+8);else if(word(attr+8)) return false;
            }
        }
        result.id=5;return seen==7 && result.payload<=CELL_GAME_PARAMID_TITLE_TURKISH;
    }
    if(result.game && tree_size==76) {
        if(!text(word(tree),"open") || word(tree+4)!=3 || word(0x34)) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        unsigned seen=0;
        for(unsigned i=0;i<3;++i) {
            const auto attr=tree+28+i*16;
            if(word(attr)==UINT32_MAX) {
                if(word(attr+4) || word(attr+8) || word(attr+12)) return false;
            } else if(text(word(attr),"elmType")) {
                if((seen&1) || word(attr+4)!=1 || word(attr+8)!=3 || word(attr+12)) return false;
                seen|=1;
            } else if(text(word(attr),"elmDirName")) {
                const auto offset=word(attr+8),length=word(attr+12);
                if((seen&2) || word(attr+4)!=3 || !length || length>=CELL_GAME_DIRNAME_SIZE ||
                   offset>=strings_size || length>=strings_size-offset || bytes[strings+offset+length] ||
                   std::memchr(bytes.data()+strings+offset,0,length)) return false;
                result.directory.assign(reinterpret_cast<const char*>(bytes.data()+strings+offset),length);seen|=2;
            } else return false;
        }
        result.id=2;return seen==3;
    }
    if(result.np && tree_size==44) {
        if(!text(word(tree),"managerLoadCachedInfo") || word(tree+4)!=1 || word(0x34) ||
           !text(word(tree+28),"userId") || word(tree+32)!=1 || word(tree+40)) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        result.id=3;result.payload=word(tree+36);return true;
    }
    if(result.game || result.np) {
        if(tree_size!=28 || word(tree+4) || word(0x34)) return false;
        if(result.np) {
            if(text(word(tree),"managerUnregisterCallbackExt")) result.id=1;
            else if(text(word(tree),"managerGetStatus")) result.id=2;
            else if(text(word(tree),"managerGetSubjectStatus")) result.id=4;
            else if(!text(word(tree),"managerRegisterCallbackExt")) return false;
        } else {
            if(text(word(tree),"close")) result.id=1;
            else if(text(word(tree),"patchCheck")) result.id=6;
            else if(!text(word(tree),"bootCheck")) return false;
        }
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        return true;
    }
    if(result.user || (tree_size==44 && text(word(tree),"get_sysparam"))) {
        if(tree_size!=44 || word(tree+4)!=1 || word(0x34) || (result.user && !text(word(tree),"getList"))) return false;
        for(unsigned field:{8u,12u,16u,20u,24u}) if(word(tree+field)!=UINT32_MAX) return false;
        if(!text(word(tree+28),result.user ? "elmGetInfoType" : "id") || word(tree+32)!=1 || word(tree+40)) return false;
        result.id=word(tree+36);result.sysparam=!result.user;return true;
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
std::vector<uint8_t> np_result(const char* kind,uint32_t status,bool session=false,bool unused=false) {
    const bool extended=session || unused;
    const uint32_t strings=extended ? 128 : 112,files=extended ? 144 : 128;
    std::vector<uint8_t> reply(files);
    auto put=[&](uint32_t address,uint32_t value) { write32(reply.data()+address,value); };
    std::memcpy(reply.data(),kind,4);put(4,0x110);put(8,64);put(12,extended ? 60 : 44);
    put(16,strings);put(24,strings);put(28,session ? 14 : 7);put(32,files);put(40,files);put(48,files);
    std::memcpy(reply.data()+strings,"result\0status",session ? 14 : 7);put(68,extended ? 2 : 1);
    for(unsigned offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
    const auto result=92+(session ? 16 : 0);put(result+4,1);put(result+8,status);
    if(session) {
        // VSH 4.93 0xF5638..0xF56A4: status is inserted before result.
        // This server has no authenticated NP session or online-state producer.
        put(92,7);put(96,1);put(100,uint32_t(-1));
    }
    if(unused) put(108,UINT32_MAX);
    return reply;
}
std::vector<uint8_t> netctl_reply() {
    // VSH 4.93 32885C..32889C gates getstate on the server's initialized flag.
    // The native offline server has no initialized network-control provider;
    // 146A00/146BF0 emits only result on failure, never a connection state.
    std::fputs("[sysutil-server] NetCtl provider is not initialized; no connection state published\n",stderr);
    return np_result("NTCL",0x80130121u);
}
std::vector<uint8_t> np_reply(uint32_t operation) {
    if(operation==2) return np_result("NPMG",0,true);
    if(operation==4) {
        // VSH 4.93 F58BC -> 1B6860/1B5FE8: an absent subject yields AA06;
        // F58D4/F6F84 translates it to AA0C, with no subject/time attributes.
        // This offline server has no subject-creation or authenticated-session producer.
        static std::atomic_flag reported=ATOMIC_FLAG_INIT;
        if(!reported.test_and_set(std::memory_order_relaxed))
            std::fputs("[sysutil-server] NP subject is absent; original subject-status error\n",stderr);
        return np_result("NPMG",0x8002AA0Cu,false,true);
    }
    // VSH 4.93 0x1B5BAC/0x1B5C04 replaces one callback slot without an
    // immediate notification. State-changing NP services remain blocked.
    const bool previous=np_manager_subscribed;np_manager_subscribed=operation!=1;
    std::fprintf(stderr,"[sysutil-server] NP manager subscription %u -> %u\n",unsigned(previous),unsigned(np_manager_subscribed));
    return np_result("NPMG",0);
}
std::vector<uint8_t> music_reply(uint32_t operation) {
    if(operation==3) {
        std::array<uint8_t,32> state{};
        const auto status=ps3_native_bgm_status(state.data());
        if(status) return np_result("MUSC",uint32_t(status));
        // VSH 17BB40..17BB8C writes result and the 32-byte binary status attribute.
        auto reply=np_result("MUSC",0,false,true);reply.resize(176);
        write32(reply.data()+28,14);write32(reply.data()+52,32);
        std::memcpy(reply.data()+128,"result\0status",14);
        write32(reply.data()+108,7);write32(reply.data()+112,6);write32(reply.data()+116,0);write32(reply.data()+120,32);
        std::memcpy(reply.data()+144,state.data(),state.size());
        std::fprintf(stderr,"[sysutil-server] background music status stopped, enabled=%u, no selected track\n",
            unsigned(!state[1]));
        return reply;
    }
    // VSH 4.93 0x17BDE0/0x17BE78: policy change, then MUSC result without a payload.
    // No selected background track exists; active player transitions remain gated.
    const auto status=cellSysutilSetBgmPlaybackPolicyHost(operation==1);
    std::fprintf(stderr,"[sysutil-server] background music policy enabled=%u, no selected background track\n",
        cellSysutilGetBgmPlaybackPolicyHost());
    return np_result("MUSC",uint32_t(status));
}
std::vector<uint8_t> command_reply(unsigned bank,const Request& call) {
    // VSH 4.93 0x16FAD4/0x1715B8 attaches the selected notification
    // queue; 0x170318 acknowledges the second bank's connection.
    if(command_banks[bank] || (bank==0 && (call.id!=1 || call.payload>=4 ||
       call.handle!=uint32_t(sys_process_getpid()) || call.size!=UINT32_MAX || callback_ports[call.payload])) ||
       (bank==1 && (call.id!=2 || !command_banks[0]))) {
        std::fputs("[native-blocked] Sysutil connection identity, container or lifecycle requires audit\n",stderr);ps3_native_stop();
    }
    if(bank==0) {
        const auto port=sys_event_port_create_direct(SYS_EVENT_PORT_IPC,0);
        ppu_context ctx{};ctx.gpr[3]=port;ctx.gpr[4]=UINT64_C(0x8006010000000100)|call.payload;
        if(!port || sys_event_port_connect_ipc(&ctx)) {
            std::fputs("[native-blocked] Sysutil connection has no available original notification queue\n",stderr);ps3_native_stop();
        }
        callback_ports[call.payload]=port;
    }
    command_banks[bank]=true;
    std::fprintf(stderr,"[sysutil-server] command bank=%u connected to original callback queue\n",bank);
    return np_result("CMND",0);
}
void notify_callbacks(uint64_t type,uint64_t data1,uint64_t data2) {
    bool delivered=false;
    for(const auto port:callback_ports) if(port) {
        ppu_context ctx{};ctx.gpr[3]=port;ctx.gpr[4]=type;ctx.gpr[5]=data1;ctx.gpr[6]=data2;
        if(sys_event_port_send(&ctx)) {
            std::fputs("[native-blocked] Sysutil completion could not reach its original callback queue\n",stderr);ps3_native_stop();
        }
        delivered=true;
    }
    if(!delivered) { std::fputs("[native-blocked] Sysutil completion requires an original client connection\n",stderr);ps3_native_stop(); }
}
uint32_t current_user();
std::vector<uint8_t> save_stat(const Request& call,std::deque<Output>& next) {
    if(!save_lease.active || !save_lease.store || save_lease.store->user!=current_user() ||
       save_lease.type!=call.payload || save_lease.option!=call.size) {
        std::fputs("[native-blocked] SAVE stat requires an initialized matching user session\n",stderr);ps3_native_stop();
    }
    char host[32768];const auto guest=save_lease.store->guest+'/'+call.directory;
    if(!ps3_native_storage_translate(guest.c_str(),host,sizeof host,nullptr)) ps3_native_stop();
    std::error_code error;const auto state=std::filesystem::symlink_status(std::filesystem::u8path(host),error);
    if((error && error!=std::errc::no_such_file_or_directory) || std::filesystem::exists(state)) {
        std::fputs("[native-blocked] existing or unreadable save requires verified metadata handling\n",stderr);ps3_native_stop();
    }
    const auto native=native_savedata::inspect(current_user(),call.directory);
    uint32_t unit;uint64_t blocks;
    if(ps3_native_storage_free_size("/dev_hdd0",&unit,&blocks) || blocks>UINT64_MAX/unit) ps3_native_stop();
    // Original game plugin 4.93 0x17C7C/0x18544: absent directory, zero timestamps,
    // empty metadata/list and 35 KiB software overhead. VSH 0x13794C sets sizeKB
    // to that overhead before subtracting it, yielding zero for a new save.
    std::array<uint8_t,1704> stat{};write32(stat.data(),uint32_t((blocks*unit)>>10));write32(stat.data()+4,!native.exists);
    std::memcpy(stat.data()+32,call.directory.c_str(),call.directory.size()+1);
    write32(stat.data()+0x658,35);
    if(native.exists) {
        for(unsigned i=0;i<3;++i) write64(stat.data()+8+8*i,native.times[i]);
        std::copy(native.metadata.begin(),native.metadata.end(),stat.begin()+64);
        uint32_t size_kb=(call.size&2)?35:0;
        for(const auto& file:native.files) size_kb+=uint32_t((file.record.size+1023)/1024);
        write32(stat.data()+0x654,size_kb);write32(stat.data()+0x65C,uint32_t(native.files.size()));
        const auto count=(std::min)(native.files.size(),size_t(call.handle));
        write32(stat.data()+0x660,uint32_t(count));
        // VSH 131D78: list bytes precede the separate 1704-byte stat object.
        if(call.handle) {
            std::vector<uint8_t> list(count?56*count:4);
            for(size_t i=0;i<count;++i) {
                const auto& file=native.files[i];auto* row=list.data()+56*i;
                write32(row,file.record.type);write64(row+8,file.record.size);
                for(unsigned j=0;j<3;++j) write64(row+16+8*j,file.times[j]);
                std::memcpy(row+40,file.record.name.c_str(),file.record.name.size()+1);
            }
            next.push_back(std::move(list));
        }
    }
    auto reply=np_result("SAVE",0,false,true);reply.resize(176);
    write32(reply.data()+28,42);std::memcpy(reply.data()+128,"resGetSaveDataStat\0elmResult\0elmIsNewData",42);
    for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,176);
    write32(reply.data()+92,19);write32(reply.data()+108,29);write32(reply.data()+112,1);write32(reply.data()+116,!native.exists);
    auto blob=np_result("SAVE",0);blob.resize(144+1712);
    write32(blob.data()+28,31);std::memcpy(blob.data()+112,"resGetSaveDataStat\0elmDataStat",31);
    for(unsigned field:{32u,40u,48u}) write32(blob.data()+field,144);
    write32(blob.data()+52,1712);write32(blob.data()+92,19);write32(blob.data()+96,6);write32(blob.data()+104,1704);
    std::memcpy(blob.data()+144,stat.data(),stat.size());next.push_back(std::move(blob));
    save_lease.store->directory=call.directory;
    save_lease.store->generation=native.generation;
    std::fprintf(stderr,"[sysutil-server] SAVE %s directory verified, stat callback queued freeKB=%u\n",native.exists?"native":"absent",read32(stat.data()));return reply;
}
std::vector<uint8_t> save_write_result(uint32_t count) {
    auto reply=np_result("SAVE",0,false,true);reply.resize(176);
    write32(reply.data()+28,35);std::memcpy(reply.data()+128,"resWriteData\0elmResult\0elmDataSize",35);
    for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,176);
    write32(reply.data()+92,13);write32(reply.data()+108,23);write32(reply.data()+112,1);write32(reply.data()+116,count);
    return reply;
}
std::vector<uint8_t> save_reply(const Request& call,std::deque<Output>& next) try {
    if(call.id==7) {
        if(!save_lease.active || (save_lease.type!=2 && save_lease.type!=3) || !save_lease.store ||
           save_lease.store->user!=current_user() || save_lease.store->transaction || save_lease.store->reading) {
            std::fputs("[native-blocked] SAVE listing requires a matching list-auto session\n",stderr);ps3_native_stop();
        }
        const auto names=native_savedata::names(current_user(),call.directory);
        // shortcut: ordering is immaterial for zero/one match; audit original collation before admitting multiple matches.
        if(names.size()>1) { std::fputs("[native-blocked] SAVE multiple matches require verified original sorting\n",stderr);ps3_native_stop(); }
        const auto listed=std::min<size_t>(names.size(),call.handle);
        // VSH 4.93 1361F8/136474 and original client B601FC0..B602148: three attributes, then 48-byte rows.
        std::vector<uint8_t> reply(208);std::memcpy(reply.data(),"SAVE",4);
        for(const auto [offset,value]:{std::pair{4u,0x110u},{8u,64u},{12u,76u},{16u,144u},{24u,144u},
            {28u,50u},{32u,208u},{40u,208u},{48u,208u},{68u,3u},{92u,14u},{96u,1u},
            {108u,24u},{112u,1u},{116u,uint32_t(names.size())},{124u,34u},{128u,1u},{132u,uint32_t(listed)}})
            write32(reply.data()+offset,value);
        for(unsigned offset:{72u,76u,80u,84u,88u}) write32(reply.data()+offset,UINT32_MAX);
        std::memcpy(reply.data()+144,"resGetDirList\0elmResult\0elmDirNum\0elmListedDirNum",50);
        if(listed) {
            std::vector<uint8_t> rows(48*listed);
            for(size_t i=0;i<listed;++i) {
                const auto snapshot=native_savedata::inspect(current_user(),names[i]);
                if(!snapshot.exists) { std::fputs("[native-blocked] SAVE catalog changed during enumeration\n",stderr);ps3_native_stop(); }
                std::memcpy(rows.data()+48*i,names[i].c_str(),names[i].size()+1);
                std::memcpy(rows.data()+48*i+32,snapshot.metadata.data()+1288,8);
            }
            next.push_back({std::move(rows),true});
        }
        std::fprintf(stderr,"[sysutil-server] SAVE directory list prefix=%s total=%zu listed=%zu\n",call.directory.c_str(),names.size(),listed);
        return reply;
    }
    if(call.id==2) return save_stat(call,next);
    if(call.id==6) {
        if(!save_lease.active || !save_lease.store || !save_lease.store->reading ||
           save_lease.store->user!=current_user() || save_lease.store->transaction || save_lease.store->write) {
            std::fputs("[native-blocked] SAVE read requires a matching open read session\n",stderr);ps3_native_stop();
        }
        const auto* file=call.file_set.data();
        auto data=native_savedata::read(current_user(),save_lease.store->directory,call.directory,call.payload,
            read32(file+32),read32(file+36),std::span<const uint8_t,16>(file+12,16));
        if(data.status) {
            std::fprintf(stderr,"[native-blocked] SAVE read error response requires audit status=0x%08X\n",data.status);ps3_native_stop();
        }
        auto reply=np_result("SAVE",0,false,true);reply.resize(176);
        write32(reply.data()+28,34);std::memcpy(reply.data()+128,"resReadData\0elmResult\0elmDataSize",34);
        for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,176);
        write32(reply.data()+92,12);write32(reply.data()+108,22);write32(reply.data()+112,1);write32(reply.data()+116,uint32_t(data.bytes.size()));
        std::fprintf(stderr,"[sysutil-server] SAVE read authenticated type=%u bytes=%zu\n",call.payload,data.bytes.size());
        if(!data.bytes.empty()) next.emplace_back(std::move(data.bytes),true);
        return reply;
    }
    if(call.id==5) {
        if(!save_lease.active || !save_lease.store || save_lease.store->user!=current_user() ||
           !save_lease.store->transaction || save_lease.store->write) {
            std::fputs("[native-blocked] SAVE write has no matching open transaction\n",stderr);ps3_native_stop();
        }
        const auto* file=call.file_set.data();
        // VSH 133464 parses progress; game utility 16134 -> 2A960 writes only fd at +0,
        // leaving progress at +4 unused in the admitted auto/list-auto file path.
        std::fprintf(stderr,"[sysutil-server] SAVE write requested type=%u operation=%u offset=%u bytes=%u progress=%u\n",
            call.payload,read32(file),read32(file+32),read32(file+36),call.progress);
        save_lease.store->write=native_savedata::open_write(*save_lease.store->transaction,call.directory,call.payload,
            read32(file),read32(file+32),read32(file+36),std::span<const uint8_t,16>(file+12,16));
        auto reply=np_result("SAVE",0);reply.resize(144);
        write32(reply.data()+28,26);std::memcpy(reply.data()+112,"resReceiveReady\0elmResult",26);
        for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,144);
        write32(reply.data()+92,16);
        if(!save_lease.store->write->expected) {
            next.push_back(save_write_result(save_lease.store->write->finish()));save_lease.store->write.reset();
        }
        return reply;
    }
    if(call.id==4) {
        if(!save_lease.active || save_lease.type!=call.payload || (save_lease.option!=0x102 && save_lease.option!=0x202) || !save_lease.store ||
           save_lease.store->user!=current_user() || save_lease.store->directory!=call.directory || save_lease.store->transaction || save_lease.store->reading) {
            std::fputs("[native-blocked] SAVE open requires a matching user operation\n",stderr);ps3_native_stop();
        }
        if(call.payload==1 || call.payload==3) {
            if(!native_savedata::inspect(current_user(),call.directory).exists) {
                std::fputs("[native-blocked] SAVE load target changed after stat\n",stderr);ps3_native_stop();
            }
            save_lease.store->reading=true;
        } else save_lease.store->transaction=native_savedata::begin(current_user(),call.directory,call.save_metadata.data(),
                                                                  call.handle,&save_lease.store->generation);
        save_lease.store->indicator=call.save_indicator;
        auto reply=np_result("SAVE",0);reply.resize(144);
        write32(reply.data()+28,26);std::memcpy(reply.data()+112,"resOpenSaveData\0elmResult",26);
        for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,144);
        write32(reply.data()+92,16);return reply;
    }
    if(call.id==3) {
        if(!save_lease.active || !save_lease.store || save_lease.store->directory!=call.directory ||
           save_lease.type!=call.payload || save_lease.option!=(call.size&~0x10u)) {
            std::fputs("[native-blocked] SAVE abort has no matching active operation\n",stderr);ps3_native_stop();
        }
        if(save_lease.store->transaction) {
            if(save_lease.store->write || read32(call.cancellation.data()+8)) {
                std::fputs("[native-blocked] SAVE error completion requires verified transaction recovery; pending data preserved\n",stderr);ps3_native_stop();
            }
            native_savedata::commit(*save_lease.store->transaction);
        }
        // VSH 4.93 138228: successful completion bypasses the dialog for all audited types;
        // discard the backend session, release class 4, preserve the client error.
        save_lease.last_abort=call.cancellation;save_lease.store.reset();save_lease.active=false;
        save_in_flight.store(false,std::memory_order_release);
        save_lease.type=save_lease.option=0;
        auto reply=np_result("SAVE",0);reply.resize(144);
        write32(reply.data()+28,19);std::memcpy(reply.data()+112,"resAbort\0elmResult",19);
        for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,144);
        write32(reply.data()+92,9);
        std::fprintf(stderr,"[sysutil-server] SAVE backend and utility lease released; client status=0x%08X retained\n",
            read32(call.cancellation.data()+8));return reply;
    }
    // VSH 4.93 0x13BFC8/0x135124: a live lease rejects a second acquisition.
    uint32_t status=0;
    if(!call.id) {
        status=save_lease.active?0x8002923Bu:0;
        if(!status) { save_lease={true,call.payload,call.size,{}};save_in_flight.store(true,std::memory_order_release); }
    } else {
        if(!save_lease.active || save_lease.store || save_lease.type!=call.payload || save_lease.option!=call.size) {
            std::fputs("[native-blocked] SAVE backend initialization requires a matching fresh lease\n",stderr);ps3_native_stop();
        }
        const auto user=current_user();
        if(!user) { std::fputs("[native-blocked] SAVE backend needs a selected user\n",stderr);ps3_native_stop(); }
        auto store=std::make_unique<SaveStore>();store->user=user;
        char guest[96],host[32768];std::snprintf(guest,sizeof guest,"/dev_hdd0/home/%08u",user);
        if(!ps3_native_storage_translate(guest,host,sizeof host,nullptr) || !std::filesystem::is_directory(std::filesystem::u8path(host))) {
            std::fputs("[native-blocked] SAVE selected user storage is unavailable\n",stderr);ps3_native_stop();
        }
        store->guest=std::string(guest)+"/savedata";
        if(!ps3_native_storage_translate(store->guest.c_str(),host,sizeof host,nullptr)) ps3_native_stop();
        const auto path=std::filesystem::u8path(host);std::error_code error;
        const auto attributes=std::filesystem::status(path,error);
        if(error && error!=std::errc::no_such_file_or_directory) {
            std::fputs("[native-blocked] SAVE directory catalog is unreadable\n",stderr);ps3_native_stop();
        }
        if(std::filesystem::exists(attributes)) {
            if(!std::filesystem::is_directory(attributes)) ps3_native_stop();
            for(const auto& entry:std::filesystem::directory_iterator(path)) {
                if(entry.is_directory()) {
                    if(store->directories.size()>=65536) { std::fputs("[native-blocked] SAVE catalog exceeds supported bounds\n",stderr);ps3_native_stop(); }
                    const auto name=entry.path().filename().u8string();store->directories.emplace_back(name.begin(),name.end());
                }
            }
        }
        std::fprintf(stderr,"[sysutil-server] SAVE native backend initialized user=%08u existing directories=%zu\n",user,store->directories.size());
        save_lease.store=std::move(store);
    }
    auto reply=np_result("SAVE",status);reply.resize(144);
    const auto length=call.id?25u:26u,attribute=call.id?15u:16u;
    write32(reply.data()+28,length);std::memcpy(reply.data()+112,call.id?"resLoadModules\0elmResult":"resGetOwnerShip\0elmResult",length);
    for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,144);
    write32(reply.data()+92,attribute);
    std::fprintf(stderr,"[sysutil-server] SAVE utility lease active=%u type=%u option=%X result=%08X\n",
        unsigned(save_lease.active),save_lease.type,save_lease.option,status);return reply;
} catch(...) { std::fputs("[native-blocked] SAVE backend initialization failed\n",stderr);ps3_native_stop(); }
uint32_t current_user();
std::vector<uint8_t> trophy_platinum_reply(int32_t platinum) {
    // Original client 0x4E28 reads a child element, not a flat attribute.
    std::vector<uint8_t> reply(192);
    auto put=[&](uint32_t offset,uint32_t value) { write32(reply.data()+offset,value); };
    std::memcpy(reply.data(),"NPTR",4);put(4,0x110);put(8,64);put(12,88);
    put(16,160);put(24,160);put(28,26);put(32,192);put(40,192);put(48,192);
    std::memcpy(reply.data()+160,"result\0platinumId\0flag_id",26);
    put(68,1);for(unsigned offset:{72u,76u,80u,120u,124u,128u,132u}) put(offset,UINT32_MAX);
    put(84,44);put(88,44);put(96,1);put(108,7);put(112,1);
    put(136,18);put(140,1);put(144,uint32_t(platinum));return reply;
}
std::vector<uint8_t> trophy_reply(const std::vector<uint8_t>& packet,const Request& call) {
    if(call.id=='m') {
        char identity[13];const auto user=current_user();
        const auto status=ps3_native_trophy_game_identity_host(int32_t(call.payload),int32_t(call.handle),user,identity);
        if(status) return np_result("NPTR",uint32_t(status));
        uint32_t flags[4],count;ps3_native_trophy_unlock_state_read(identity,user,flags,&count);
        // VSH 192118..192280/1911C0: count plus a 16-byte flag_array attachment.
        std::vector<uint8_t> reply(192);
        auto put=[&](uint32_t offset,uint32_t value) { write32(reply.data()+offset,value); };
        std::memcpy(reply.data(),"NPTR",4);put(4,0x110);put(8,64);put(12,76);put(16,144);put(24,144);put(28,24);
        for(unsigned field:{32u,40u,48u}) put(field,176);
        put(52,16);put(68,3);for(unsigned field:{72u,76u,80u,84u,88u}) put(field,UINT32_MAX);
        put(92,7);put(96,1);put(100,count);put(108,13);put(112,6);put(120,16);put(128,1);
        std::memcpy(reply.data()+144,"result\0count\0flag_array",24);
        for(unsigned i=0;i<4;++i) put(176+4*i,flags[i]);
        std::fprintf(stderr,"[sysutil-server] trophy unlock-state identity=%s count=%u bits=%08X:%08X:%08X:%08X\n",identity,count,flags[0],flags[1],flags[2],flags[3]);
        return reply;
    }
    if(call.id=='2') {
        char identity[13];const auto user=current_user();
        const auto status=ps3_native_trophy_game_identity_host(int32_t(call.payload),int32_t(call.handle),user,identity);
        if(status) return np_result("NPTR",uint32_t(status));
        ps3_native_trophy_game_info info{};
        ps3_native_trophy_game_info_read(identity,user,cellSysutilGetSystemLanguageHost(0x111),&info);
        // VSH 4.93 193350/191BA8/19150C: one child, strings and five grade counts.
        const bool details=call.size==1;
        const uint32_t attributes=details?7:5,tree_size=44+28+16*attributes;
        const uint32_t strings=(64+tree_size+15)&~15u;
        std::vector<uint8_t> reply(strings);std::vector<uint8_t> names;
        auto text=[&](const char* value) { const auto offset=uint32_t(names.size());names.insert(names.end(),value,value+std::strlen(value)+1);return offset; };
        auto put=[&](uint32_t offset,uint32_t value) { write32(reply.data()+offset,value); };
        std::memcpy(reply.data(),"NPTR",4);put(4,0x110);put(8,64);put(12,tree_size);put(16,strings);put(24,strings);
        put(64,text("result"));put(68,1);
        for(unsigned field:{72u,76u,80u}) put(field,UINT32_MAX);
        put(84,44);put(88,44);put(92,0);put(96,1);
        put(108,text(details?"gameDetails":"gameData"));put(112,attributes);
        for(unsigned field:{120u,124u,128u,132u}) put(field,UINT32_MAX);
        uint32_t attr=136;
        if(details) for(const auto& field:{std::pair{"game_title",info.title},std::pair{"game_description",info.description}}) {
            put(attr,text(field.first));put(attr+4,3);put(attr+8,text(field.second));put(attr+12,uint32_t(std::strlen(field.second)));attr+=16;
        }
        const char* grades[]={"count","platinum","gold","silver","bronze"};
        for(unsigned i=0;i<5;++i,attr+=16) { put(attr,text(grades[i]));put(attr+4,1);put(attr+8,details?info.total[i]:info.unlocked[i]); }
        put(28,uint32_t(names.size()));const auto end=(strings+uint32_t(names.size())+15)&~15u;
        for(unsigned field:{32u,40u,48u}) put(field,end);
        reply.resize(end);std::memcpy(reply.data()+strings,names.data(),names.size());
        std::fprintf(stderr,"[sysutil-server] trophy %s identity=%s total=%u unlocked=%u\n",details?"gameDetails":"gameData",identity,info.total[0],info.unlocked[0]);
        return reply;
    }
    if(call.id=='9') return np_result("NPTR",uint32_t(ps3_native_trophy_destroy_handle_host(int32_t(call.handle))));
    if(call.id=='1') return np_result("NPTR",uint32_t(ps3_native_trophy_destroy_context_host(int32_t(call.handle))));
    if(call.id=='T') return np_result("NPTR",uint32_t(ps3_native_trophy_term_host()));
    if(call.id=='7') {
        int32_t platinum=-1;
        const auto status=ps3_native_trophy_unlock_host(int32_t(call.payload),int32_t(call.handle),current_user(),int32_t(call.size),&platinum);
        if(status) return np_result("NPTR",uint32_t(status));
        std::fprintf(stderr,"[sysutil-server] trophy unlock committed context=%u trophy=%u platinum=%d\n",call.payload,call.size,platinum);
        return trophy_platinum_reply(platinum);
    }
    if(call.id=='i') {
        // VSH 4.93 0x18F1EC and original client 0x5E4: event 299 carries
        // context/status and current/total. Use a real LV2 IPC port/queue.
        struct Delivery { uint32_t context; } delivery{call.payload};
        auto notify=[](void* argument,uint32_t status,uint32_t completed,uint32_t total) {
            const auto& target=*static_cast<Delivery*>(argument);
            notify_callbacks(299,(uint64_t(target.context)<<32)|status,(uint64_t(completed)<<32)|total);
        };
        const auto status=ps3_native_trophy_register_host(int32_t(call.payload),int32_t(call.handle),current_user(),notify,&delivery);
        if(!status) notify(&delivery,8,0,0);
        if(status) return np_result("NPTR",uint32_t(status));
        // VSH 0x19053C/0x191668: platinumId is a child element with a
        // flag_id attribute. A flat attribute makes the original client fail.
        return trophy_platinum_reply(-1);
    }
    if(call.id=='h') {
        u32 state=0;const auto status=ps3_native_trophy_status_host(int32_t(call.payload),int32_t(call.handle),current_user(),&state);
        if(status) return np_result("NPTR",uint32_t(status));
        auto reply=np_result("NPTR",0,true);write32(reply.data()+100,state);
        std::fprintf(stderr,"[sysutil-server] trophy verified installation status=%u\n",state);return reply;
    }
    if(call.id=='o') {
        u64 space=0;const auto status=sceNpTrophyRequiredSpaceHost(int32_t(call.payload),int32_t(call.handle),current_user(),&space);
        if(status) return np_result("NPTR",uint32_t(status));
        auto reply=np_result("NPTR",0,false,true);reply.resize(160);
        write32(reply.data()+28,17);std::memcpy(reply.data()+128,"result\0req_space",17);
        for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,160);
        reply.resize(176);write32(reply.data()+52,16);
        write32(reply.data()+92,7);write32(reply.data()+96,6);write32(reply.data()+100,0);write32(reply.data()+104,8);
        write32(reply.data()+108,0);write32(reply.data()+112,1);write64(reply.data()+160,space);return reply;
    }
    SceNpCommunicationId identity{};std::memcpy(identity.data,call.context.id.data(),9);identity.num=call.context.number;
    SceNpTrophyContext context=0;
    const auto status=call.id==8 ? sceNpTrophyCreateHandleHost(&context) :
        sceNpTrophyCreateContextHost(&context,&identity,packet.data()+call.payload);
    if(status) return np_result("NPTR",uint32_t(status));
    auto reply=np_result("NPTR",0,false,true);
    const unsigned length=call.id==8?19:15,files=call.id==8?160:144;
    reply.resize(files);for(unsigned field:{32u,40u,48u}) write32(reply.data()+field,files);
    write32(reply.data()+28,length);std::memcpy(reply.data()+128,call.id==8?"result\0mem_context":"result\0context",length);
    write32(reply.data()+92,7);write32(reply.data()+96,1);write32(reply.data()+100,uint32_t(context));
    write32(reply.data()+108,0);write32(reply.data()+112,1);write32(reply.data()+116,0);
    std::fprintf(stderr,"[sysutil-server] trophy %s=%d\n",call.id==8?"handle":"authenticated context",context);return reply;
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
        notify_callbacks(0x10C,0,7);
        basic_presence_notified=true;
        std::fputs("[sysutil-server] NP Basic empty presence completed through original event queue\n",stderr);
    }
    return np_result("NPBA",0);
}
std::vector<uint8_t> basic_event_reply() {
    if(!basic_active) { std::fputs("[native-blocked] NP Basic event query requires an active context\n",stderr);ps3_native_stop(); }
    // VSH 4.93 0xE0F0C..0xE0F84: an empty event-body queue returns
    // NO_EVENT. Our only supported presence producer notifies inline (0xDDF4C);
    // requests that would create online/message bodies remain blocked.
    return np_result("NPBA",0x8002A66Au);
}
uint32_t current_user() {
    const char* user=std::getenv("PS3_CURRENT_USER_ID");
    if(!user) return 0;
    if(std::strlen(user)!=8 || std::strspn(user,"0123456789")!=8 || !std::strcmp(user,"00000000")) {
        std::fputs("[native-blocked] invalid selected local user ID\n",stderr);ps3_native_stop();
    }
    return uint32_t(std::strtoul(user,nullptr,10));
}
std::vector<uint8_t> lookup_reply(uint32_t operation) {
    // VSH 4.93 F2648/F3628: one result attribute. 1FB604/1FB578
    // initialize/retire a local service even without an authenticated account.
    // The existing IPC worker serializes its lifecycle; context and online
    // requests stay gated before dispatch, so there is no pending lookup work.
    uint32_t status=0;
    if(operation==1) {
        if(!lookup_session) status=0x8002A102u;
        else lookup_session.reset();
    } else if(lookup_session) status=0x8002A101u;
    else lookup_session=std::make_unique<LookupSession>(LookupSession{current_user()});
    std::fprintf(stderr,"[sysutil-server] NP Lookup %s status=0x%08X active=%u user=%u\n",
        operation?"term":"init",status,unsigned(bool(lookup_session)),lookup_session?lookup_session->user:0);
    return np_result("NPLU",status);
}
std::vector<uint8_t> username_reply() {
    // VSH 4.93 0x487450/0x487970: an unselected/missing local user is
    // 0x80031601. 0x488538 writes localusername as string bytes without a NUL.
    uint32_t status=0x80031601u;char name[64]{};
    if(const auto user=current_user()) {
        char path[80];std::snprintf(path,sizeof path,"/dev_hdd0/home/%08u/localusername",user);
        char translated[1100];
        if(!ps3_native_storage_translate(path,translated,sizeof translated,nullptr)) {
            std::fputs("[native-blocked] selected local user has no storage mount\n",stderr);ps3_native_stop();
        }
        const auto backing=std::filesystem::u8path(translated);std::error_code error;
        const auto attributes=std::filesystem::status(backing,error);
        if(!error && std::filesystem::is_regular_file(attributes)) {
            std::ifstream file(backing,std::ios::binary);file.read(name,sizeof name);
            const auto size=size_t(file.gcount());
            if(file.bad() || (!file.eof() && file.fail()) || !size || size>=sizeof name || std::memchr(name,0,size)) {
                std::fputs("[native-blocked] local user name backing is invalid or unreadable\n",stderr);ps3_native_stop();
            }
            status=0;
        } else if((error && error!=std::errc::no_such_file_or_directory) ||
                  (!error && attributes.type()!=std::filesystem::file_type::not_found)) {
            std::fputs("[native-blocked] selected local user backing requires filesystem error mapping\n",stderr);ps3_native_stop();
        }
    }
    // 0x122EC4..0x123038 includes param/current_username even on lookup failure.
    const uint32_t length=uint32_t(std::strlen(name)),strings_size=31+length,files=(160+strings_size+15)&~15u;
    std::vector<uint8_t> reply(files);
    auto put=[&](uint32_t offset,uint32_t value) { write32(reply.data()+offset,value); };
    std::memcpy(reply.data(),"PARA",4);put(4,0x110);put(8,64);put(12,88);
    put(16,160);put(24,160);put(28,strings_size);put(32,files);put(40,files);put(48,files);
    std::memcpy(reply.data()+160,"result\0param\0current_username",30);
    std::memcpy(reply.data()+190,name,length+1);
    put(68,1);for(unsigned offset:{72u,76u,80u,120u,124u,128u,132u}) put(offset,UINT32_MAX);
    put(84,44);put(88,44);put(96,1);put(100,status);
    put(108,7);put(112,1);put(136,13);put(140,3);put(144,30);put(148,length);
    std::fprintf(stderr,"[sysutil-server] current local user name status=0x%08X bytes=%u\n",status,length);
    return reply;
}
std::vector<uint8_t> system_parameter_reply(uint32_t id) {
    // VSH 4.93 0x122BC4 / 0x123F3C maps settings 120 values 0/1
    // identically (0x122C34 does the same for magnetometer setting 122);
    // 0x122FE4 serializes the scalar as param/value.
    const bool language=id==0x111 || (id>=0x2101 && id<=0x2103);
    const auto value=uint32_t(language ? cellSysutilGetSystemLanguageHost(int32_t(id)) : cellSysutilGetInputPreferenceHost(int32_t(id)));
    std::vector<uint8_t> reply(192);
    auto put=[&](uint32_t offset,uint32_t v) { write32(reply.data()+offset,v); };
    std::memcpy(reply.data(),"PARA",4);put(4,0x110);put(8,64);put(12,88);
    put(16,160);put(24,160);put(28,19);put(32,192);put(40,192);put(48,192);
    std::memcpy(reply.data()+160,"result\0param\0value",19);
    put(68,1);for(unsigned offset:{72u,76u,80u,120u,124u,128u,132u}) put(offset,UINT32_MAX);
    put(84,44);put(88,44);put(96,1);put(108,7);put(112,1);
    put(136,13);put(140,1);put(144,value);
    std::fprintf(stderr,"[sysutil-server] system parameter id=0x%03X value=%u\n",id,value);
    return reply;
}
std::vector<uint8_t> user_list_reply() {
    const auto selected=current_user();uint32_t count=0;bool found=false;
    char translated[1100];
    if(!ps3_native_storage_translate("/dev_hdd0/home",translated,sizeof translated,nullptr)) {
        std::fputs("[native-blocked] user list has no storage mount\n",stderr);ps3_native_stop();
    }
    std::error_code error;const auto home=std::filesystem::u8path(translated);
    if(std::filesystem::exists(home,error) && !error) {
        std::filesystem::directory_iterator entries(home,error),end;
        while(!error && entries!=end) {
            const auto name=entries->path().filename().u8string();
            if(name.size()==8 && name.find_first_not_of(u8"0123456789")==name.npos && name!=u8"00000000") {
                const auto status=entries->symlink_status(error);
                if(error || std::filesystem::is_symlink(status)) {
                    std::fputs("[native-blocked] user directory contains an unsupported link or status\n",stderr);ps3_native_stop();
                }
                if(std::filesystem::is_directory(status)) {
                    char path[80];std::snprintf(path,sizeof path,"/dev_hdd0/home/%s/localusername",reinterpret_cast<const char*>(name.c_str()));
                    if(!ps3_native_storage_translate(path,translated,sizeof translated,nullptr)) ps3_native_stop();
                    const auto profile=std::filesystem::symlink_status(std::filesystem::u8path(translated),error);
                    if(error==std::errc::no_such_file_or_directory) error.clear();
                    else if(error || std::filesystem::is_symlink(profile)) {
                        std::fputs("[native-blocked] local user profile status requires audit\n",stderr);ps3_native_stop();
                    }
                    if(std::filesystem::is_regular_file(profile)) {
                        const auto size=std::filesystem::file_size(std::filesystem::u8path(translated),error);
                        if(error || !size || size>=64) {
                            std::fputs("[native-blocked] enumerated local user name requires a bounded profile\n",stderr);ps3_native_stop();
                        }
                        ++count;found|=uint32_t(std::strtoul(reinterpret_cast<const char*>(name.c_str()),nullptr,10))==selected;
                        if(count>128 && found) break;
                    }
                }
            }
            entries.increment(error);
        }
    }
    if(error && error!=std::errc::no_such_file_or_directory) {
        std::fputs("[native-blocked] local user enumeration failed\n",stderr);ps3_native_stop();
    }
    // VSH 4.93 0x13E98C..0x13EAD0: count/current ID, no raw ID array
    // when elmGetInfoType bit 1 is set. Invalid current user precedes the limit.
    const uint32_t status=!found ? 0x8002C36Bu : count>128 ? 0x8002C36Cu : 0;
    constexpr char names[]="resultGetList\0elmResult\0elmListSize\0elmCurrentUsrId";
    std::vector<uint8_t> reply(208);auto put=[&](uint32_t offset,uint32_t value) { write32(reply.data()+offset,value); };
    std::memcpy(reply.data(),"USRI",4);put(4,0x110);put(8,64);put(12,76);
    put(16,144);put(24,144);put(28,sizeof names);put(32,208);put(40,208);put(48,208);
    std::memcpy(reply.data()+144,names,sizeof names);put(68,3);
    for(unsigned offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
    put(92,14);put(96,1);put(100,status);
    if(status) { put(108,UINT32_MAX);put(124,UINT32_MAX); }
    else { put(108,24);put(112,1);put(116,count);put(124,36);put(128,1);put(132,selected); }
    std::fprintf(stderr,"[sysutil-server] original user list count=%u selected=%u status=0x%08X\n",count,selected,status);
    return reply;
}
std::vector<uint8_t> cached_info_reply(uint32_t user) {
    // VSH 4.93 0x1B52D4 / 0x1B53B8: local user lookup, then stat of
    // its np_cache.dat. This request does not suppress a missing-file error.
    if(!user) user=current_user();
    uint32_t status=0x80031601u;
    if(user && user<=99999999) {
        char guest[80],translated[1100];
        std::snprintf(guest,sizeof guest,"/dev_hdd0/home/%08u/localusername",user);
        if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) ps3_native_stop();
        std::error_code error;const auto profile=std::filesystem::status(std::filesystem::u8path(translated),error);
        if(!error && std::filesystem::is_regular_file(profile)) {
            std::snprintf(guest,sizeof guest,"/dev_hdd0/home/%08u/np_cache.dat",user);
            if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) ps3_native_stop();
            const auto path=std::filesystem::u8path(translated);
            const auto attributes=std::filesystem::status(path,error);
            if(error==std::errc::no_such_file_or_directory || (!error && attributes.type()==std::filesystem::file_type::not_found)) status=uint32_t(CELL_ENOENT);
            else if(!error && std::filesystem::is_regular_file(attributes)) {
                const auto size=std::filesystem::file_size(path,error);
                if(!error && size!=248 && size!=215) status=0x8002AA04u;
                else {
                    std::fputs("[native-blocked] existing NP cache needs original verified decoding\n",stderr);ps3_native_stop();
                }
            } else {
                std::fputs("[native-blocked] NP cache stat error needs verified mapping\n",stderr);ps3_native_stop();
            }
        } else if((error && error!=std::errc::no_such_file_or_directory) ||
                  (!error && profile.type()!=std::filesystem::file_type::not_found)) {
            std::fputs("[native-blocked] NP user lookup backing needs verified mapping\n",stderr);ps3_native_stop();
        }
    }
    std::fprintf(stderr,"[sysutil-server] NP cached info user=%u status=0x%08X\n",user,status);
    // 0xF6D14 allocates two slots; failed lookup leaves the second unused.
    return np_result("NPMG",status,false,true);
}
std::vector<uint8_t> video_reply(const std::vector<uint8_t>& input,const Request& request,int ready) {
    std::vector<uint8_t> payload(input.begin()+request.payload,input.begin()+request.payload+request.size);
    const auto output=read32(payload.data());int32_t status=0;
    if(request.id==0x4C05) {
        // Original libsysutil 13394 / VSH 12562C returns count in payload +4.
        write32(payload.data()+4,uint32_t(ps3_native_audio_output_count(output)));
    } else if(request.id==0x4C06) {
        // Original libsysutil 0x1325C / VSH 0x125BB0, serializer 0x127C44.
        status=ps3_native_audio_device_info(output,read32(payload.data()+4),payload.data()+8);
    } else if(request.id==0x4C09) {
        // Original libsysutil 0x12FC4: output, 16-byte config, option and wait.
        status=ps3_native_audio_configure(output,payload.data()+4,read32(payload.data()+20),read32(payload.data()+24));
    } else if(request.id==0x4C07) {
        // Original libsysutil 0x13108 / VSH 0x125AF4: two inputs and a 20-byte state.
        status=cellAudioOutGetStateHost(output,read32(payload.data()+4),payload.data()+8);
    } else if(request.id==0x4B04) {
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
    } else if(request.id==0x4B0B) {
        // Original avconf 216C/222C: output followed by IEEE gamma. D3D12 currently presents identity only.
        if(!ready || output || read32(payload.data()+4)!=0x3F800000u || cellAvconfExt_display_gamma()!=1.0f) {
            std::fputs("[native-blocked] identity gamma requires primary output and existing identity state\n",stderr);ps3_native_stop();
        }
        status=cellVideoOutSetGamma(output,1.0f);
    } else {
        static_assert(sizeof(CellVideoOutDeviceInfo)==456);
        CellVideoOutDeviceInfo info{};
        status=ready ? cellVideoOutGetDeviceInfoHost(output,read32(payload.data()+4),&info) : CELL_VIDEO_OUT_ERROR_DEVICE_NOT_FOUND;
        if(!status) std::memcpy(payload.data()+8,&info,sizeof info);
    }
    return para_reply(request.id,payload,status);
}
std::vector<uint8_t> named_result(const char* kind,const char* operation,int32_t status) {
    const uint32_t result_offset=uint32_t(std::strlen(operation))+1,strings_size=result_offset+10;
    std::vector<uint8_t> reply((112+strings_size+15)&~15u);
    const auto put=[&](uint32_t at,uint32_t value){write32(reply.data()+at,value);};
    std::memcpy(reply.data(),kind,4);put(4,0x110);put(8,64);put(12,44);
    put(16,112);put(24,112);put(28,strings_size);
    for(unsigned field:{32u,40u,48u}) put(field,uint32_t(reply.size()));
    put(68,1);for(unsigned field:{72u,76u,80u,84u,88u}) put(field,UINT32_MAX);
    put(92,result_offset);put(96,1);put(100,uint32_t(status));
    std::memcpy(reply.data()+112,operation,result_offset);std::memcpy(reply.data()+112+result_offset,"elmResult",10);
    return reply;
}
std::vector<uint8_t> cache_reply(const std::string& id,bool clear) {
    if(clear) return named_result("GDAT","getGameDataStat",ps3_native_cache_clear());
    char path[1055]{};const auto status=ps3_native_cache_mount(id.c_str(),path,sizeof path);
    // VSH 4.93 129E94..129F14 uses the getGameDataStat result envelope.
    const char names[]="getGameDataStat\0elmResult\0elmSysCachePath\0";
    const uint32_t value_offset=sizeof(names)-1,length=uint32_t(std::strlen(path));
    const uint32_t strings_size=value_offset+length+1,files=(128+strings_size+15)&~15u;
    std::vector<uint8_t> reply(files);
    const auto put=[&](uint32_t at,uint32_t value){write32(reply.data()+at,value);};
    std::memcpy(reply.data(),"GDAT",4);put(4,0x110);put(8,64);put(12,60);
    put(16,128);put(24,128);put(28,strings_size);put(32,files);put(40,files);put(48,files);
    put(68,2);for(unsigned at:{72u,76u,80u,84u,88u}) put(at,UINT32_MAX);
    put(92,16);put(96,1);put(100,uint32_t(status));
    put(108,26);put(112,3);put(116,value_offset);put(120,length);
    std::memcpy(reply.data()+128,names,value_offset);std::memcpy(reply.data()+128+value_offset,path,length+1);
    return reply;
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
std::vector<uint8_t> game_create_reply(const std::vector<uint8_t>& packet,const Request& call) {
    static_assert(sizeof(CellGameSetInitParams)==212);
    CellGameSetInitParams init;std::memcpy(&init,packet.data()+call.payload,sizeof init);
    char info[CELL_GAME_PATH_MAX]{},user[CELL_GAME_PATH_MAX]{};
    const auto status=cellGameCreateGameDataHost(&init,info,user);
    const char names[]="create\0elmResult\0elmContentInfoPath\0elmGameDataPath\0";
    std::vector<uint8_t> strings(names,names+sizeof(names)-1);
    const uint32_t info_offset=uint32_t(strings.size());
    if(!status) strings.insert(strings.end(),info,info+std::strlen(info)+1);
    const uint32_t user_offset=uint32_t(strings.size());
    if(!status) strings.insert(strings.end(),user,user+std::strlen(user)+1);
    const uint32_t files=(144+uint32_t(strings.size())+15)&~15u;
    std::vector<uint8_t> reply(files);
    auto put=[&](uint32_t address,uint32_t value) { write32(reply.data()+address,value); };
    std::memcpy(reply.data(),"GAME",4);put(4,0x110);put(8,64);put(12,76);
    put(16,144);put(24,144);put(28,uint32_t(strings.size()));put(32,files);put(40,files);put(48,files);
    put(68,3);for(unsigned field:{72u,76u,80u,84u,88u}) put(field,UINT32_MAX);
    put(92,7);put(96,1);put(100,uint32_t(status));
    if(!status) {
        put(108,17);put(112,3);put(116,info_offset);put(120,uint32_t(std::strlen(info)));
        put(124,36);put(128,3);put(132,user_offset);put(136,uint32_t(std::strlen(user)));
    } else { put(108,UINT32_MAX);put(124,UINT32_MAX); }
    std::memcpy(reply.data()+144,strings.data(),strings.size());
    std::fprintf(stderr,"[sysutil-server] GAME create staged status=0x%08X\n",uint32_t(status));
    return reply;
}
std::vector<uint8_t> game_string_reply(uint32_t id) {
    const char* value=cellGame_get_parameter_string(int32_t(id));
    if(!value || !*value || std::strlen(value)>=128) {
        std::fputs("[native-blocked] GAME string requires valid PARAM.SFO state\n",stderr);ps3_native_stop();
    }
    // VSH 4.93 0x12D104..0x12D248: getStr, result and a string on success.
    const char names[]="getStr\0elmResult\0elmDataStr\0";
    const uint32_t length=uint32_t(std::strlen(value)),value_offset=sizeof(names)-1;
    const uint32_t strings_size=value_offset+length+1,files=(128+strings_size+15)&~15u;
    std::vector<uint8_t> reply(files);
    auto put=[&](uint32_t offset,uint32_t v) { write32(reply.data()+offset,v); };
    std::memcpy(reply.data(),"GAME",4);put(4,0x110);put(8,64);put(12,60);
    put(16,128);put(24,128);put(28,strings_size);put(32,files);put(40,files);put(48,files);
    put(68,2);for(unsigned offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
    put(92,7);put(96,1);put(108,17);put(112,3);put(116,value_offset);put(120,length);
    std::memcpy(reply.data()+128,names,value_offset);std::memcpy(reply.data()+128+value_offset,value,length+1);
    std::fprintf(stderr,"[sysutil-server] GAME getStr id=%u completed from PARAM.SFO state\n",id);
    return reply;
}
std::vector<uint8_t> game_data_reply(const char* directory,bool patch=false) {
    CellGameContentSize size{};
    const int32_t status=patch ? cellGamePatchCheckHost(&size) : cellGameDataCheckHost(CELL_GAME_GAMETYPE_GAMEDATA,directory,&size);
    // VSH 4.93 0x12BFB0..0x12C068: two slots; every nonnegative status,
    // including RET_NONE, includes the measured twelve-byte size structure.
    const bool measured=status>=0;const uint32_t strings_size=measured ? 27 : 15,files=measured ? 160 : 144;
    std::vector<uint8_t> reply(files+(measured ? 16 : 0));
    auto put=[&](uint32_t offset,uint32_t value) { write32(reply.data()+offset,value); };
    std::memcpy(reply.data(),"GAME",4);put(4,0x110);put(8,64);put(12,60);
    put(16,128);put(24,128);put(28,strings_size);put(32,files);put(40,files);put(48,files);put(52,measured ? 16 : 0);
    std::memcpy(reply.data()+128,"open\0elmResult\0elmSizeInfo",strings_size);put(68,2);
    for(unsigned offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
    put(92,5);put(96,1);put(100,uint32_t(status));
    if(measured) {
        put(108,15);put(112,6);put(120,12);
        put(files,uint32_t(size.hddFreeSizeKB));put(files+4,uint32_t(size.sizeKB));put(files+8,uint32_t(size.sysSizeKB));
    } else put(108,UINT32_MAX);
    std::fprintf(stderr,"[sysutil-server] GAME %s status=0x%08X\n",patch?"patchCheck":"data open",uint32_t(status));
    return reply;
}
void notify(uint64_t key) {
    if((key&~UINT64_C(1))!=UINT64_C(0x8006010000000030)) return;
    pending_banks.fetch_or(1u<<unsigned(key&1),std::memory_order_release);wake_cv.notify_one();
}
void publish(Bank& bank,const std::vector<uint8_t>& reply,uint32_t offset,uint32_t cursor,uint32_t capacity,void* token,bool terminal=true) {
    if(reply.size()>capacity) { std::fputs("[native-blocked] Sysutil response exceeds ring capacity\n",stderr);ps3_native_stop(); }
    for(uint32_t j=0;j<reply.size();++j) bank.bytes[offset+(cursor+j)%capacity]=reply[j];
    write32(bank.bytes+12,cursor);write32(bank.bytes+8,(cursor+uint32_t(reply.size()))%capacity);
    write32(bank.bytes+16,uint32_t(reply.size()));write32(bank.bytes+20,terminal?2:0);write32(bank.bytes+24,2);
    sys_mutex_service_unlock(token);
    ppu_context ctx{};
    for(unsigned condition:{1u,0u}) {
        ctx.gpr[3]=bank.conditions[condition];
        if(sys_cond_signal_all(&ctx)) { std::fputs("[native-blocked] Sysutil reply lost its condition\n",stderr);ps3_native_stop(); }
    }
}
void receive() {
    while(!worker_stop.load(std::memory_order_acquire)) {
        { std::unique_lock lock(wake_mutex);wake_cv.wait_for(lock,std::chrono::milliseconds(4),[&] {
            return worker_stop.load(std::memory_order_acquire) || pending_banks.load(std::memory_order_acquire);
        }); }
        auto pending=pending_banks.exchange(0,std::memory_order_acquire);
        for(unsigned i=0;i<2;++i) if(!banks[i].outgoing.empty()) pending|=1u<<i;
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
            if(!bank.outgoing.empty() && (!owner || (owner==2 && !size && !end && bank.outgoing.front().stream))) {
                auto& part=bank.outgoing.front();
                if(part.offset && !owner) {
                    std::fputs("[native-blocked] Sysutil raw response lost its stream owner\n",stderr);ps3_native_stop();
                }
                const auto count=part.stream?(std::min)(part.bytes.size()-part.offset,size_t(0x6000)):part.bytes.size();
                std::vector<uint8_t> reply(part.bytes.begin()+part.offset,part.bytes.begin()+part.offset+count);
                part.offset+=count;const bool terminal=part.offset==part.bytes.size();
                if(terminal) bank.outgoing.pop_front();
                publish(bank,reply,offset,write,capacity,token,terminal);continue;
            }
            if(i==1 && owner==1 && save_lease.store && save_lease.store->write && (size || end==2)) {
                auto& transfer=save_lease.store->write;
                const auto count=(std::min)(size,0x6000u);std::vector<uint8_t> bytes(count);
                for(uint32_t j=0;j<count;++j) bytes[j]=bank.bytes[offset+(read+j)%capacity];
                transfer->append(bytes);
                const auto remaining=size-count;
                write32(bank.bytes+12,(read+count)%capacity);write32(bank.bytes+16,remaining);
                if(end==2 && !remaining) {
                    const auto actual=transfer->finish();transfer.reset();
                    std::fprintf(stderr,"[sysutil-server] SAVE data stream stored bytes=%u\n",actual);
                    publish(bank,save_write_result(actual),offset,write,capacity,token);continue;
                }
                sys_mutex_service_unlock(token);
                ppu_context signal{};
                for(unsigned condition:{1u,0u}) {
                    signal.gpr[3]=bank.conditions[condition];if(sys_cond_signal_all(&signal)) ps3_native_stop();
                }
                if(remaining) pending_banks.fetch_or(1u<<i,std::memory_order_release);
                continue;
            }
            if(owner==1 && (end==2 || size==capacity)) {
                if(!bank.outgoing.empty()) {
                    std::fputs("[native-blocked] Sysutil request interrupted pending callback delivery\n",stderr);ps3_native_stop();
                }
                std::vector<uint8_t> packet(size);
                for(uint32_t j=0;j<size;++j) packet[j]=bank.bytes[offset+(read+j)%capacity];
                Request call;
                if(end==2 && request(packet,call) && (call.command || (call.game && (call.id<4 || i==1)) || ((call.trophy || call.save || call.cache) && i==1) || ((call.np || call.basic || call.music || call.netctl || call.lookup) && i==0) || (call.user && i==1 && call.id==2) || (call.sysparam && (call.id==0x111 || call.id==0x112 || call.id==0x131 || call.id==0x152 || call.id==0x157 || (call.id>=0x2101 && call.id<=0x2103))) || (!call.set && (((call.id==0x4B04 || call.id==0x4C05) && call.size==8) ||
                   (call.id==0x4B06 && call.size==24) || (call.id==0x4B05 && call.size==464) || (call.id==0x4C06 && call.size==144) || (call.id==0x4C07 && call.size==28))) ||
                   (call.set && (((call.id==0x4B07 || call.id==0x4C09) && call.size==28) || (call.id==0x4B0B && call.size==8))))) {
                    if(call.save && call.id==4 && call.save_indicator &&
                       !ps3_native_ui_show_save(call.indicator_position,call.indicator_mode)) {
                        sys_mutex_service_unlock(token);pending_banks.fetch_or(1u<<i,std::memory_order_release);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;
                    }
                    if(call.save && call.id==3 && save_lease.active && save_lease.store &&
                       save_lease.store->indicator && save_lease.store->directory==call.directory &&
                       save_lease.type==call.payload && save_lease.option==(call.size&~0x10u) &&
                       !save_lease.store->write && !read32(call.cancellation.data()+8) && !ps3_native_ui_hide_save()) {
                        sys_mutex_service_unlock(token);pending_banks.fetch_or(1u<<i,std::memory_order_release);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;
                    }
                    const int ready=ppu_host_video_state();
                    if(!call.command && !call.game && !call.np && !call.basic && !call.music && !call.sysparam && !call.user && !call.trophy && !call.save && !call.cache && !call.netctl && !call.lookup && call.id!=0x4C09 && call.id!=0x4C07 && call.id!=0x4C06 && call.id!=0x4C05 && ready<0) {
                        sys_mutex_service_unlock(token);pending_banks.fetch_or(1u<<i,std::memory_order_release);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;
                    }
                    std::deque<Output> following;
                    const auto reply=call.lookup ? lookup_reply(call.id) : call.netctl ? netctl_reply() : call.command ? command_reply(i,call) : call.music ? music_reply(call.id) : call.cache ? cache_reply(call.directory,call.id==1) : call.save ? save_reply(call,following) : call.trophy ? trophy_reply(packet,call) : call.game ? (call.id==6 ? game_data_reply(nullptr,true) : call.id==5 ? named_result("GAME","setStr",cellGameSetParamStringHost(int32_t(call.payload),call.value.c_str())) : call.id==4 ? game_create_reply(packet,call) : call.id==2 ? game_data_reply(call.directory.c_str()) : call.id==3 ? game_string_reply(call.payload) : game_reply(call.id==1)) : call.np ? (call.id==3 ? cached_info_reply(call.payload) : np_reply(call.id)) :
                        call.basic ? (call.id==1 ? basic_presence_reply() : call.id==2 ? basic_event_reply() : basic_reply(call.context)) :
                        call.sysparam ? (call.id==0x131 ? username_reply() : system_parameter_reply(call.id)) : call.user ? user_list_reply() : video_reply(packet,call,ready);
                    for(auto& part:following) bank.outgoing.push_back(std::move(part));
                    publish(bank,reply,offset,write,capacity,token);
                    if(call.game && call.id<2) std::fprintf(stderr,"[sysutil-server] GAME %s completed\n",call.id==1 ? "close" : "bootCheck");
                    else if(call.id==0x4C05) std::fputs("[sysutil-server] native audio device count completed\n",stderr);
                    else if(call.id==0x4C06) std::fputs("[sysutil-server] native virtual analog audio device query completed\n",stderr);
                    else if(call.id==0x4C09) std::fputs("[sysutil-server] native stereo audio configuration completed\n",stderr);
                    else if(call.id==0x4C07) std::fputs("[sysutil-server] native audio state query completed\n",stderr);
                    else if(!call.command && !call.game && !call.np && !call.basic && !call.music && !call.sysparam && !call.user && !call.trophy && !call.save && !call.cache && !call.netctl && !call.lookup) std::fprintf(stderr,"[sysutil-server] video query completed id=0x%04X output=%u backend=%s\n",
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
    // VSH 4.93 0x171424 creates these roots; libsysutil 0x19AC4 opens
    // them before enabling its original callback queue consumer.
    const uint32_t output=address+0x80,attr=address+0xC0;
    auto* scratch=bytes+0xC0;
    std::memset(scratch,0,64);
    write32(scratch,2);write32(scratch+4,0x20);write32(scratch+8,0x100);write32(scratch+12,0x2000);
    write64(scratch+16,UINT64_C(0x8006010000000110));write32(scratch+24,1);
    ppu_context ctx{};ctx.gpr[3]=output;ctx.gpr[4]=attr;
    if(sys_mutex_create(&ctx)) return false;
    const auto callback_mutex=read32(bytes+0x80);
    std::memset(scratch,0,64);write32(scratch,0x100);write32(scratch+4,1);
    write64(scratch+8,UINT64_C(0x8006010000000111));
    ctx.gpr[3]=output;ctx.gpr[4]=callback_mutex;ctx.gpr[5]=attr;
    if(sys_cond_create(&ctx)) return false;
    std::memset(bytes+0x80,0,0x80);
    worker=std::thread(receive);
    // Runtime activation follows static initialization: join before its dependencies are destroyed.
    if(std::atexit(stop_worker)) { stop_worker();return false; }
    ps3_host_set_quit_busy([]{ return int(save_in_flight.load(std::memory_order_acquire)); });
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
