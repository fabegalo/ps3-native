#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <new>
#include <system_error>
#include <array>
#include <atomic>
#include <vector>
#include <chrono>
#include <filesystem>
#include <sstream>
#include "ps3emu/error_codes.h"
#include "../external/ps3recomp/libs/input/cellPad.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include "native_pad_host.h"
#include "native_ldd.h"
#include <algorithm>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" uint8_t* vm_base;
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" void ps3_native_config_input_publish(uint32_t, int);
extern "C" void ps3_native_config_pad_publish(uint32_t, const uint8_t*, const char*, int);
extern "C" int ppu_process_control_at_least(uint64_t);
extern "C" uint64_t sys_event_queue_owned_generation(uint32_t);
namespace {
[[noreturn]] void input_blocked(const char* reason) {
    std::fprintf(stderr, "[native-blocked] HID: %s\n", reason);
    std::fflush(stderr); ps3_native_stop();
}
struct PadDevice {
    CellPadHostState sample{};
    uint64_t generation = 0;
    uint64_t consumed = 0;
    uint16_t vendor = 0, product = 0;
    uint8_t route[8]{};
    bool registered = false;
    int32_t ldd_handle=-1;
    uint64_t ldd_epoch=0;
    uint32_t ldd_capabilities=0;
    std::array<uint8_t,128> system_report{};
    uint32_t system_report_size=0;
    bool system_fresh=false;
};
struct PadHandle {
    guest_process_id owner = 0;
    uint32_t id = 0;
    uint8_t port = 0;
    bool active = false;
    uint16_t last_buttons = 0;
    bool reported = false;
    uint64_t ldd_epoch=0;
};
std::mutex pad_mutex;
std::array<PadDevice, 4> pads;
std::array<PadHandle, 64> pad_handles;
std::atomic<bool> pad_enabled{false};
// 4.93 0x288118: the pad manager maps seven logical ports per type to physical ones, all
// empty (-1) until syscall 504. The original VSH fills it; a directly booted title gets the
// identity map that VSH leaves behind for type 1.
using PortMap=std::array<std::array<int8_t,7>,3>;
PortMap& port_map() {
    static PortMap map=[] {
        PortMap initial;for(auto& type:initial) type.fill(-1);
        const char* boot=std::getenv("PS3_BOOT_PATH");
        if(!boot || std::strcmp(boot,"/dev_flash/vsh/module/vsh.self"))
            for(uint32_t port=0;port<pads.size();++port) initial[0][port]=int8_t(port);
        return initial;
    }();
    return map;
}
// 0x289288 keeps one observer of the PS button. No native pad source has that button,
// so a registered observer receives no event.
struct HotkeyObserver { guest_process_id owner=0;uint64_t generation=0,key=0; };
HotkeyObserver hotkey_observer;
struct BluetoothBinding {
    guest_process_id owner=0;
    uint32_t queue=0, id=0;
    uint64_t generation=0;
};
std::mutex bluetooth_mutex;
std::array<BluetoothBinding,2> bluetooth_bindings;
uint32_t bluetooth_serial=0;
using InputClock=std::chrono::steady_clock;
struct AutomatedInput {
    bool configured=false;
    bool ldd=false;
    bool virtual_pad=false; // port 0 is a pad with no USB identity, driven only by the command file
    std::filesystem::path path;
    uint16_t buttons=0;
    bool active=false,axes_present=false;
    std::array<uint8_t,4> axes{128,128,128,128};
    uint64_t generation=0;
    InputClock::time_point deadline{},next_check{};
} automated_input;
void input_automation_configure() {
    auto& automation=automated_input;if(automation.configured) return;
    automation.configured=true;
    const auto* mode=std::getenv("PS3_NATIVE_INPUT_MODE");
    if(mode && std::strcmp(mode,"physical") && std::strcmp(mode,"ldd") && std::strcmp(mode,"virtual")) input_blocked("unknown automated input source");
    automation.ldd=mode && !std::strcmp(mode,"ldd");
    automation.virtual_pad=mode && !std::strcmp(mode,"virtual");
#ifdef _WIN32
    const auto* path=_wgetenv(L"PS3_NATIVE_INPUT_FILE");
#else
    const auto* path=std::getenv("PS3_NATIVE_INPUT_FILE");
#endif
    if(path && *path) {
        automation.path=std::filesystem::path(path);
        if(!automation.path.is_absolute() || automation.path.filename().empty()) input_blocked("automated input path must be absolute");
        automation.path=std::filesystem::canonical(automation.path.parent_path())/automation.path.filename();
    }
    if((automation.ldd || automation.virtual_pad) && automation.path.empty()) input_blocked("LDD and virtual automation require an explicit command file");
}
void input_transition() {
    if(automated_input.generation==UINT64_MAX) input_blocked("automated input generation overflow");
    ++automated_input.generation;
}
bool input_command(uint16_t& buttons,uint32_t& duration,std::array<uint8_t,4>& axes,bool& axes_present) {
#ifdef _WIN32
    HANDLE file=CreateFileW(automated_input.path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,
        OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE) {
        const auto error=GetLastError();
        if(error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND || error==ERROR_SHARING_VIOLATION) return false;
        input_blocked("cannot open the automated input command");
    }
    BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER length{};
    std::array<wchar_t,32768> final_name{};
    const auto name_size=GetFinalPathNameByHandleW(file,final_name.data(),DWORD(final_name.size()),FILE_NAME_NORMALIZED);
    if(!GetFileInformationByHandle(file,&info) || info.nNumberOfLinks!=1 ||
       (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
       !GetFileSizeEx(file,&length) || length.QuadPart<0 || length.QuadPart>64 || !name_size || name_size>=final_name.size()) {
        CloseHandle(file);input_blocked("invalid automated input file or length");
    }
    std::wstring final(final_name.data(),name_size);
    if(final.starts_with(L"\\\\?\\UNC\\")) final=L"\\\\"+final.substr(8);
    else if(final.starts_with(L"\\\\?\\")) final.erase(0,4);
    if(CompareStringOrdinal(final.c_str(),-1,automated_input.path.c_str(),-1,TRUE)!=CSTR_EQUAL) {
        CloseHandle(file);input_blocked("automated input handle escaped its configured path");
    }
    if(!length.QuadPart) { CloseHandle(file);return false; }
    std::array<char,64> bytes{};DWORD count=0;
    if(!ReadFile(file,bytes.data(),DWORD(length.QuadPart),&count,nullptr) || count!=length.QuadPart) {
        CloseHandle(file);input_blocked("automated input read failed");
    }
    if(bytes[count-1]!='\n') { CloseHandle(file);return false; }
    uint32_t mask=0,hold=0;
    std::istringstream command(std::string(bytes.data(),count));
    command>>std::hex>>mask>>std::dec>>hold;
    bool valid=!command.fail();command>>std::ws;axes_present=!command.eof();
    axes={128,128,128,128};
    if(valid && axes_present) {
        for(auto& axis:axes) {
            uint32_t value=256;command>>value;
            if(command.fail() || value>255) { valid=false;break; }
            axis=uint8_t(value);
        }
        command>>std::ws;
    }
    if(!valid || !command.eof() || (!mask && axes==std::array<uint8_t,4>{128,128,128,128}) || mask>UINT16_MAX || !hold || hold>1000) {
        CloseHandle(file);input_blocked("automated input requires a button mask, 1..1000 milliseconds and optional four 0..255 axes");
    }
    LARGE_INTEGER start{};
    // This file carries a transient controller sample. Truncate it under
    // the exclusive handle before the next producer can open it. Waiting
    // for durable storage here also stalls video polling on pad_mutex.
    const bool consumed=SetFilePointerEx(file,start,nullptr,FILE_BEGIN) && SetEndOfFile(file);
    const bool closed=CloseHandle(file)!=0;
    if(!consumed || !closed) input_blocked("automated input command was not consumed");
    buttons=uint16_t(mask);duration=hold;return true;
#else
    (void)buttons;(void)duration;(void)axes;(void)axes_present;input_blocked("automated host input is not implemented on this platform");
#endif
}
void input_automate(CellPadHostState& sample,uint64_t& generation,InputClock::time_point now) try {
    auto& automation=automated_input;
    input_automation_configure();
    if(automation.path.empty()) return;
    if(automation.active && (!sample.connected || now>=automation.deadline)) {
        automation.buttons=0;automation.active=false;automation.axes_present=false;input_transition();
        // A queued release/axis change belongs to this sample, without a neutral gap.
        automation.next_check=sample.connected ? now : now+std::chrono::milliseconds(16);
        std::fputs("[input-automation] released buttons\n",stderr);
    }
    if(!automation.active && now>=automation.next_check) {
        automation.next_check=now+std::chrono::milliseconds(16);
        uint16_t buttons=0;uint32_t duration=0;std::array<uint8_t,4> axes;bool axes_present=false;
        if(input_command(buttons,duration,axes,axes_present)) {
            if(!sample.connected) std::fputs("[input-automation] discarded command: no connected controller\n",stderr);
            else {
                automation.buttons=buttons;automation.axes=axes;automation.axes_present=axes_present;automation.active=true;
                automation.deadline=now+std::chrono::milliseconds(duration);input_transition();
                std::fprintf(stderr,"[input-automation] pressed buttons=0x%04X axes=%u,%u,%u,%u duration_ms=%u\n",buttons,axes[0],axes[1],axes[2],axes[3],duration);
            }
        }
    }
    if(generation>UINT64_MAX-automation.generation) input_blocked("combined host input generation overflow");
    generation+=automation.generation;
    sample.buttons|=automation.buttons;
    if(automation.active && automation.axes_present) {
        sample.analog_lx=automation.axes[0];sample.analog_ly=automation.axes[1];
        sample.analog_rx=automation.axes[2];sample.analog_ry=automation.axes[3];
    }
} catch(...) { input_blocked("automated input configuration failed"); }
uint8_t* input_memory() { return guest_process_current() ? guest_process_base() : vm_base; }
void put16(uint8_t* bytes, uint16_t value) { bytes[0]=uint8_t(value>>8);bytes[1]=uint8_t(value); }
void put32(uint8_t* bytes, uint32_t value) {
    bytes[0]=uint8_t(value>>24);bytes[1]=uint8_t(value>>16);bytes[2]=uint8_t(value>>8);bytes[3]=uint8_t(value);
}
bool input_range(uint64_t address, uint64_t size) {
    return address<=UINT32_MAX && size<=UINT32_MAX && size<=UINT64_C(0x100000000)-address &&
        ps3_native_guest_range_backed(uint32_t(address), uint32_t(size));
}
int32_t find_pad_handle(uint32_t id, PadHandle*& handle) {
    // 4.93 0x288DD4/0x2894E8 validate the encoded type and 64-slot index.
    if ((id & 0xff)>63 || ((id>>8)&0xff)<1 || ((id>>8)&0xff)>3) return int32_t(CELL_EINVAL);
    auto& candidate=pad_handles[id&0xff];
    if (!candidate.active || candidate.id!=id || candidate.owner!=guest_process_current()) return int32_t(CELL_ENOSYS);
    handle=&candidate;return CELL_OK;
}
struct Wrapper {
    std::mutex data_mutex;
    std::condition_variable condition;
    uint32_t owner;
    bool normal;
    Wrapper(uint32_t pid,bool normal) : owner(pid),normal(normal) {}
};
std::mutex wrapper_mutex;
std::unique_ptr<Wrapper> wrapper;
struct InputOwnership {
    std::mutex mutex;
    uint32_t owner = 0;
    bool focused = false;
    uint8_t registrations[3][7]{};
    uint8_t records[3][7][16]{};
};
std::unique_ptr<InputOwnership> ownership;

}

// 0x289668: only 054C:0268 and 054C:042F get the kernel's own USB pad object (0x28D2B4).
// Any other controller reaches the port table through a user driver, so a host pad fed by
// the native input route is the public LDD class (0x2920CC, kind 5) to the pad manager.
static bool input_kernel_pad(const PadDevice& device) {
    return device.ldd_handle<0 && device.vendor==0x054C && (device.product==0x0268 || device.product==0x042F);
}
// The kernel pad manager publishes an assigned port twice: internal service
// 0x11 with the device descriptor (0x28B7AC) and the libpad user service.
static void input_publish(uint32_t port,const PadDevice& device,bool registered) {
    uint8_t descriptor[26]{};descriptor[0]=1;
    const char* unverified=nullptr;
    if(!input_kernel_pad(device)) {
        // 0x291FF8: class-5 LDD ports carry only their kind.
        descriptor[1]=5;
    } else {
        // 0x28E2D4: kind, USB route, vendor and product, then the 8-byte HID
        // block at device+0x88 (0x28D800) that no host measurement provides.
        descriptor[1]=1;std::memcpy(descriptor+2,device.route,8);
        descriptor[10]=uint8_t(device.vendor>>8);descriptor[11]=uint8_t(device.vendor);
        descriptor[12]=uint8_t(device.product>>8);descriptor[13]=uint8_t(device.product);
        unverified="USB pad descriptor bytes 14-21 need measured HID interface data";
    }
    if(registered) {
        ps3_native_config_pad_publish(port,descriptor,unverified,1);ps3_native_config_input_publish(port,1);
    } else {
        ps3_native_config_input_publish(port,0);ps3_native_config_pad_publish(port,descriptor,unverified,0);
    }
}
static void input_ldd_retire() {
    for(uint32_t port=0;port<pads.size();++port) {
        auto& device=pads[port];
        if(device.registered && device.ldd_handle>=0 && ps3_native_ldd_epoch(uint32_t(device.ldd_handle))!=device.ldd_epoch) {
            device.registered=false;input_publish(port,device,false);
        }
    }
}
extern "C" int ps3_native_input_automation_ldd_mode() {
    std::lock_guard lock(pad_mutex);input_automation_configure();return automated_input.ldd;
}
// Low 16 bits are buttons, followed by LX, LY, RX and RY bytes.
extern "C" uint64_t ps3_native_input_automation_ldd_sample() {
    std::lock_guard lock(pad_mutex);input_automation_configure();
    if(!automated_input.ldd) input_blocked("LDD input requested outside its explicit mode");
    CellPadHostState sample{};sample.connected=1;
    sample.analog_lx=sample.analog_ly=sample.analog_rx=sample.analog_ry=128;
    uint64_t generation=0;input_automate(sample,generation,InputClock::now());
    return uint64_t(sample.buttons)|(uint64_t(sample.analog_lx)<<16)|(uint64_t(sample.analog_ly)<<24)|
        (uint64_t(sample.analog_rx)<<32)|(uint64_t(sample.analog_ry)<<40);
}
extern "C" int32_t ps3_native_input_ldd_assign(uint32_t handle) {
    std::lock_guard lock(pad_mutex);input_automation_configure();
    if(!automated_input.ldd) input_blocked("native LDD assignment requires its explicit input mode");
    input_ldd_retire();uint8_t descriptor[276];uint32_t kind=0,capabilities=0;
    const auto epoch=ps3_native_ldd_epoch(handle);
    if(!epoch || !ps3_native_ldd_descriptor(handle,descriptor,&kind,&capabilities) || kind!=5 || capabilities)
        input_blocked("native assignment needs the verified original public LDD profile");
    for(uint32_t port=0;port<pads.size();++port) {
        auto& device=pads[port];
        if(device.registered && device.ldd_handle==int32_t(handle) && device.ldd_epoch==epoch) return int32_t(port);
    }
    for(uint32_t port=0;port<pads.size();++port) if(!pads[port].registered) {
        if(ps3_native_ldd_map(handle,port,1)) input_blocked("native LDD port assignment failed");
        auto& device=pads[port];device=PadDevice{};device.registered=true;
        device.ldd_handle=int32_t(handle);device.ldd_epoch=epoch;device.ldd_capabilities=capabilities;
        // This is the native manager's logical-port notification, separate from original raw LDD registration.
        input_publish(port,device,true);
        std::fprintf(stderr,"[input-automation] native manager assigned LDD handle=%u port=%u\n",handle,port);
        return int32_t(port);
    }
    return int32_t(CELL_EBUSY);
}
extern "C" void ps3_native_input_poll(void) {
    if (!pad_enabled.load(std::memory_order_acquire)) return;
    std::lock_guard lock(pad_mutex);
    input_automation_configure();
    if(automated_input.ldd) { input_ldd_retire();return; }
    for (uint32_t port=0;port<pads.size();++port) {
        CellPadHostState sample{}; uint64_t generation=0;
        const bool virtual_pad=!port && automated_input.virtual_pad;
        if (virtual_pad) {
            sample.connected=1;
            sample.analog_lx=sample.analog_ly=sample.analog_rx=sample.analog_ry=128;
        } else if (!cellPadHostSnapshot(port,&sample,&generation)) input_blocked("host sample is unavailable");
        auto& device=pads[port];
        if (sample.connected && !device.registered && !virtual_pad) {
            uint16_t vendor=0,product=0;uint8_t route[8];
            if (cellPadHostIdentity(port,&vendor,&product)!=1 ||
                ps3_native_pad_usb_route(vendor,product,route)!=1)
                input_blocked("connected controller has no unique measured USB identity and route");
            device.vendor=vendor;device.product=product;std::memcpy(device.route,route,sizeof route);
        }
        const bool changed=device.registered!=(sample.connected!=0);
        if(!port) {
            input_automation_configure();
            if(!automated_input.ldd) input_automate(sample,generation,InputClock::now());
        }
        device.sample=sample;device.generation=generation;device.registered=sample.connected!=0;
        if (changed) {
            input_publish(port,device,device.registered);
            static std::atomic<unsigned> logged{0};
            if (logged.fetch_add(1,std::memory_order_relaxed)<32)
                std::fprintf(stderr,"[hid] port=%u registered=%u\n",port,unsigned(device.registered));
        }
    }
}
extern "C" void ps3_native_input_start(void) {
    pad_enabled.store(true,std::memory_order_release);
    ps3_native_input_poll();
}
extern "C" int32_t ps3_native_hid_open(uint32_t type, int32_t port, uint64_t output) {
    // 4.93 0xC336C/0x28875C accept byte-sized type/port selectors.
    type=uint8_t(type);port=int8_t(port);
    if (type<1 || type>3 || port<0 || port>6) return int32_t(CELL_EINVAL);
    if (type!=1) {
        std::lock_guard lock(pad_mutex);
        if(port_map()[type-1][port]>=0) input_blocked("only type 1 devices have a native source");
        return int32_t(CELL_EINVAL);
    }
    ps3_native_input_start();
    std::lock_guard lock(pad_mutex);
    const int32_t logical=port;port=port_map()[0][logical];
    if (port<0 || uint32_t(port)>=pads.size() || !pads[port].registered) return int32_t(CELL_EINVAL);
    auto available=pad_handles.end();
    for (auto it=pad_handles.begin();it!=pad_handles.end();++it) if (!it->active) { available=it;break; }
    if (available==pad_handles.end()) input_blocked("64-slot HID handle namespace is exhausted");
    if (!input_range(output,4)) return int32_t(CELL_EFAULT);
    const auto& device=pads[port];
    if(device.ldd_handle>=0) {
        const bool opened=std::any_of(pad_handles.begin(),pad_handles.end(),[&](const PadHandle& handle) {
            return handle.active && handle.port==port && handle.ldd_epoch==device.ldd_epoch;
        });
        if(!opened) {
            const auto cleared=ps3_native_ldd_clear_checked(uint32_t(device.ldd_handle),device.ldd_epoch);
            if(cleared) return cleared;
        }
    }
    const auto process=guest_process_current();
    if (!guest_process_retain(process)) return int32_t(CELL_EAGAIN);
    // 0x2878F8: logical port, physical port, type and allocated slot.
    const uint32_t id=(uint32_t(logical)<<24)|(uint32_t(port)<<16)|(type<<8)|uint32_t(available-pad_handles.begin());
    *available=PadHandle{process,id,uint8_t(port),true};
    available->ldd_epoch=pads[port].ldd_epoch;
    uint8_t bytes[4];put32(bytes,id);ppu_write_coherent(uint32_t(output),bytes,sizeof bytes);
    static std::atomic<unsigned> opened_logs{0};
    if (opened_logs.fetch_add(1,std::memory_order_relaxed)<32)
        std::fprintf(stderr,"[hid] open port=%u handle=0x%08X process=%llu\n",unsigned(port),id,(unsigned long long)process);
    return CELL_OK;
}
// Syscalls 504 (0xC3DE0 -> 0x287CC8) and 505 (0xC3CD0 -> 0x287BF8).
extern "C" int32_t ps3_native_hid_port(uint32_t type,int32_t physical,int32_t logical,int assign) {
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return int32_t(CELL_ENOSYS);
    type=uint8_t(type);physical=int8_t(physical);logical=uint8_t(logical);
    if(logical>6 || type>3) return int32_t(CELL_EINVAL);
    if(!type) input_blocked("4.93 indexes before the port map for type 0");
    std::lock_guard lock(pad_mutex);auto& slot=port_map()[type-1][logical];
    if(!assign) {
        if(slot!=physical) return int32_t(CELL_EINVAL);
        slot=-1;return CELL_OK;
    }
    if(slot>=0) return int32_t(CELL_EINVAL);
    if(slot!=-1) return int32_t(CELL_EAGAIN);
    slot=int8_t(physical);
    std::fprintf(stderr,"[hid] type=%u logical=%d assigned to physical=%d\n",type,logical,physical);
    return CELL_OK;
}
// Syscalls 506 (0xC3BD0 -> 0x289288) and 507 (0xC3AD0 -> 0x28916C).
extern "C" int32_t ps3_native_hid_hotkey(uint32_t queue,uint32_t key,int add) {
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return int32_t(CELL_ENOSYS);
    std::lock_guard lock(pad_mutex);
    if(add && hotkey_observer.generation) return int32_t(CELL_EAGAIN);
    const auto generation=sys_event_queue_owned_generation(queue);
    if(!generation) return int32_t(CELL_EINVAL);
    if(add) hotkey_observer=HotkeyObserver{guest_process_current(),generation,key};
    else if(hotkey_observer.generation) {
        if(hotkey_observer.key==key) hotkey_observer=HotkeyObserver{};
    } else input_blocked("4.93 dereferences an absent PS button observer");
    return CELL_OK;
}
extern "C" int32_t ps3_native_hid_close(uint32_t id) {
    std::lock_guard lock(pad_mutex);PadHandle* handle=nullptr;
    const auto result=find_pad_handle(id,handle);if (result) return result;
    const auto process=handle->owner;*handle=PadHandle{};
    guest_process_release(process);return CELL_OK;
}
// 4.93 0x288C28: the reader's focus for the handle's type and logical port.
// Unclaimed input is focused. A set registration byte (0x4E + type*7 + port)
// gives focus to every process but the owner; otherwise the owner reads the
// focus byte and other processes its inverse. Taken before the pad lock.
static bool input_read_focus(uint32_t id,uint32_t pid,bool& caller_owner) {
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    caller_owner=false;
    if (!ownership) return true;
    std::lock_guard<std::mutex> state_lock(ownership->mutex);
    const uint32_t owner=ownership->owner,type=(id>>8)&0xff,port=id>>24;
    caller_owner=owner && owner==pid;
    if (!owner) return true;
    if (type>=1 && type<=3 && port<7 && ownership->registrations[type-1][port]) return owner!=pid;
    return owner==pid ? ownership->focused : !ownership->focused;
}

extern "C" int32_t ps3_native_hid_read(uint32_t id,uint32_t packet,uint64_t output,uint32_t size) {
    ps3_native_input_poll();
    bool caller_owner=false;
    const bool focus=uint8_t(packet)==0x81 && input_read_focus(id,guest_process_pid(),caller_owner);
    std::lock_guard lock(pad_mutex);PadHandle* handle=nullptr;
    const auto result=find_pad_handle(id,handle);if (result) return result;
    auto& device=pads[handle->port];
    const bool system=uint8_t(packet)==0x81;
    if (uint8_t(packet)!=2 && !(system && (device.ldd_handle<0 ||
            ppu_process_control_at_least(UINT64_C(0x4000000000000000))))) {
        std::fprintf(stderr,"[hid] unsupported report handle=0x%08X packet=0x%02X size=%u\n",id,uint8_t(packet),size);
        input_blocked("report packet requires original driver audit");
    }
    if (size>INT32_MAX) return int32_t(CELL_EINVAL);
    if(handle->ldd_epoch!=device.ldd_epoch) input_blocked("HID handle belongs to a retired LDD device");
    if (!device.registered) input_blocked("report from a disconnected open device requires driver error audit");
    if(device.ldd_handle>=0) {
        // 292164: ordinary class-5 reads require insertion mode; privileged reads use their original access check.
        if(!system && !ps3_native_ldd_mode(uint32_t(device.ldd_handle)) && !ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return 0;
        uint8_t bytes[128];
        const auto received=ps3_native_ldd_read_checked(uint32_t(device.ldd_handle),device.ldd_epoch,bytes,sizeof bytes,0);
        if(received<0)return received;
        // 4.93 288F1C -> 28A6C8 -> 291EE4/291CAC: privileged system reads
        // consume flag 0x8A; ordinary reads leave the full cached sample available.
        if(received>0) {
            std::memcpy(device.system_report.data(),bytes,uint32_t(received));
            device.system_report_size=uint32_t(received);device.system_fresh=true;
        } else if(!system || !device.system_fresh)return 0;
        const auto available=received>0?uint32_t(received):device.system_report_size;
        if(!received)std::memcpy(bytes,device.system_report.data(),available);
        if(system)device.system_fresh=false;
        const auto copied=std::min(size,available);
        if(!input_range(output,uint32_t(copied))) return int32_t(CELL_EFAULT);
        ppu_write_coherent(uint32_t(output),bytes,uint32_t(copied));
        if(copied>=8) {
            const uint16_t buttons=uint16_t(bytes[5])|uint16_t(bytes[7])<<8;
            if(!handle->reported || handle->last_buttons!=buttons)
                std::fprintf(stderr,"[hid] LDD report port=%u handle=0x%08X buttons=0x%04X bytes=%u\n",handle->port,id,buttons,copied);
            handle->last_buttons=buttons;handle->reported=true;
        }
        return copied;
    }
    if (system) {
        // 4.93 0x288E40: a reader that is neither the owner nor focused gets 0.
        if (!caller_owner && !focus) return 0;
        // 0x28A808..0x28A86C: a root reader that is not the owner reads unfocused.
        if (!caller_owner && ppu_process_control_at_least(UINT64_C(0x4000000000000000)))
            input_blocked("unfocused system pad read (0x29014C raw report path) requires audit");
        // The focused DS3 read (0x290068) is the ordinary read (0x290250) for
        // 128 bytes, then 0x28D9F8 sets 0x100 in word 2 while the PS button is
        // held. The host pad source has no PS button, so the report is the
        // ordinary one and consumes the same physical sample.
    }
    if (device.consumed==device.generation) return 0;
    const auto& state=device.sample;
    const uint16_t words[]={0,0x74,uint16_t(state.buttons&0xff),uint16_t(state.buttons>>8),
        state.analog_rx,state.analog_ry,state.analog_lx,state.analog_ly};
    uint8_t bytes[sizeof words];for (unsigned i=0;i<8;++i) put16(bytes+i*2,words[i]);
    const uint32_t copied=size<sizeof bytes ? size:uint32_t(sizeof bytes);
    // The physical read consumes its sample before the syscall copies it out.
    device.consumed=device.generation;
    if (copied && !input_range(output,copied)) return int32_t(CELL_EFAULT);
    if (copied) ppu_write_coherent(uint32_t(output),bytes,copied);
    if (!handle->reported || handle->last_buttons!=state.buttons) {
        static std::atomic<unsigned> logged{0};
        if (logged.fetch_add(1,std::memory_order_relaxed)<32)
            std::fprintf(stderr,"[hid] report port=%u handle=0x%08X generation=%llu buttons=0x%04X bytes=%u source=%s\n",
                handle->port,id,(unsigned long long)device.generation,state.buttons,copied,
                !handle->port && !automated_input.ldd && !automated_input.path.empty()?"host+automation":"host");
        handle->last_buttons=state.buttons;handle->reported=true;
    }
    return int32_t(copied);
}
extern "C" int32_t ps3_native_hid_control(uint32_t id,uint32_t command,uint64_t buffer,uint64_t size) {
    ps3_native_input_poll();
    std::lock_guard lock(pad_mutex);PadHandle* handle=nullptr;
    const auto result=find_pad_handle(id,handle);if (result) return result;
    auto& device=pads[handle->port];
    if(handle->ldd_epoch!=device.ldd_epoch) input_blocked("HID control belongs to a retired LDD device");
    if (!device.registered) input_blocked("control of a disconnected open device requires driver error audit");
    command=uint8_t(command);
    if (command==1) {
        // D8578 -> D85F8 clears the physical device's ordinary fresh flag;
        // the common syscall wrapper still copies nonempty argument buffers.
        if (size && !input_range(buffer,size)) return int32_t(CELL_EFAULT);
        std::vector<uint8_t> arguments;
        try {
            if (size) arguments.assign(input_memory()+uint32_t(buffer),input_memory()+uint32_t(buffer)+size);
        } catch (const std::bad_alloc&) { return int32_t(CELL_EABORT); }
        if(device.ldd_handle>=0) {
            const auto cleared=ps3_native_ldd_clear_checked(uint32_t(device.ldd_handle),device.ldd_epoch);if(cleared) return cleared;
        } else device.consumed=device.generation;
        if (size) ppu_write_coherent(uint32_t(buffer),arguments.data(),uint32_t(size));
        return CELL_OK;
    }
    if (command==2) {
        if(device.ldd_handle>=0) {
            if(!buffer || size<21) return int32_t(0x80010037u);
            if(!input_range(buffer,size)) return int32_t(CELL_EFAULT);
            std::vector<uint8_t> bytes;
            try { bytes.assign(input_memory()+uint32_t(buffer),input_memory()+uint32_t(buffer)+size); }
            catch(const std::bad_alloc&) { return int32_t(CELL_EABORT); }
            std::memset(bytes.data(),0,21);bytes[4]=5;std::memset(bytes.data()+13,0xFF,4);
            put32(bytes.data()+17,0x401u|device.ldd_capabilities);
            ppu_write_coherent(uint32_t(buffer),bytes.data(),uint32_t(size));return CELL_OK;
        }
        // 4.93 0xDD75C/0xDDA04: preserve reserved bytes and OR capabilities.
        if (!buffer || size!=21) return int32_t(CELL_EINVAL);
        if (!input_range(buffer,size)) return int32_t(CELL_EFAULT);
        uint8_t bytes[21];std::memcpy(bytes,input_memory()+uint32_t(buffer),sizeof bytes);
        put16(bytes,device.vendor);put16(bytes+2,device.product);bytes[4]=1;
        std::memcpy(bytes+5,device.route,8);
        uint32_t flags=(uint32_t(bytes[17])<<24)|(uint32_t(bytes[18])<<16)|(uint32_t(bytes[19])<<8)|bytes[20];
        const uint32_t caps=device.sample.capabilities;
        if (caps&CELL_PAD_CAPABILITY_PS3_CONFORMITY) flags|=1u<<10;
        if (caps&CELL_PAD_CAPABILITY_HP_ANALOG_STICK) flags|=1u<<11;
        if (caps&CELL_PAD_CAPABILITY_ACTUATOR) flags|=1u<<12;
        put32(bytes+17,flags);ppu_write_coherent(uint32_t(buffer),bytes,sizeof bytes);return CELL_OK;
    }
    if (command==0x68) {
        // 0x28C700..0x28C74C: no primary device is selected (initial 0xFF).
        if (!buffer || size!=64) return int32_t(CELL_EINVAL);
        if (!input_range(buffer,size)) return int32_t(CELL_EFAULT);
        uint8_t arguments[64];std::memcpy(arguments,input_memory()+uint32_t(buffer),sizeof arguments);
        arguments[1]=0;ppu_write_coherent(uint32_t(buffer),arguments,sizeof arguments);return CELL_OK;
    }
    if (command==0xB) {
        if(device.ldd_handle>=0) {
            // 28C85C delegates class5 to 29176C, whose commandB result is ENOTSUP.
            if(size && !input_range(buffer,size)) return int32_t(CELL_EFAULT);
            return int32_t(0x80010037u);
        }
        if (!buffer || size!=8) return int32_t(CELL_EINVAL);
        if (!input_range(buffer,size)) return int32_t(CELL_EFAULT);
        uint8_t bytes[8];std::memcpy(bytes,input_memory()+uint32_t(buffer),sizeof bytes);
        for (unsigned i=2;i<8;++i) if (bytes[i]) input_blocked("nonzero actuator reserved fields require driver audit");
        if (cellPadHostRumble(handle->port,bytes[0],bytes[1])!=1)
            input_blocked("actuator operation did not reach its host device");
        ppu_write_coherent(uint32_t(buffer),bytes,sizeof bytes);
        return CELL_OK;
    }
    // The system pad service configures LEDs, idle limits and the global value of 0x64 on every
    // port. 0x29176C, the LDD class: 0, 3 and 5 succeed unchanged, the others are ENOTSUP.
    if((command==0 || command==3 || command==4 || command==5 || (command>=0x64 && command<=0x66)) &&
       !input_kernel_pad(device) && ppu_process_control_at_least(UINT64_C(0x4000000000000000))) {
        if(size && !input_range(buffer,size)) return int32_t(CELL_EFAULT);
        return command==0 || command==3 || command==5 ? CELL_OK : int32_t(0x80010037u);
    }
    std::fprintf(stderr,"[hid] unsupported control handle=0x%08X command=0x%02X size=%llu\n",id,command,(unsigned long long)size);
    input_blocked("control command requires original driver audit");
}

extern "C" int32_t ps3_native_bluetooth_settings(uint64_t command,uint64_t message) {
    // 4.93 EEB80 checks the root attribute before EF0EC dispatches the low 32 bits.
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000)))return int32_t(CELL_ENOSYS);
    const auto cmd=uint32_t(command);
    if(cmd>28)return int32_t(CELL_ENOSYS);
    const char* devices=std::getenv("PS3_BLUETOOTH_DEVICES");
    if(!devices || std::strcmp(devices,"none"))input_blocked("Bluetooth device routing must be explicitly none");
    if(cmd>1)input_blocked("Bluetooth settings command requires audit");
    const auto process=guest_process_current();
    uint8_t parameters[16]{};
    if(!cmd) {
        // EF64C copies the 16-byte request before looking up a process binding.
        if(!message)return int32_t(0x80010037u);
        if(!input_range(message,sizeof parameters))return int32_t(CELL_EFAULT);
        std::memcpy(parameters,input_memory()+uint32_t(message),sizeof parameters);
    }
    std::lock_guard lock(bluetooth_mutex);
    auto current=std::find_if(bluetooth_bindings.begin(),bluetooth_bindings.end(),
        [&](const auto& binding){return binding.id && binding.owner==process;});
    if(cmd==1) {
        if(current==bluetooth_bindings.end())return int32_t(CELL_ESRCH);
        *current=BluetoothBinding{};guest_process_release(process);return CELL_OK;
    }
    // F5568/F5580: one registration per process and two total slots.
    if(current!=bluetooth_bindings.end())return int32_t(CELL_EBUSY);
    auto slot=std::find_if(bluetooth_bindings.begin(),bluetooth_bindings.end(),[](const auto& b){return !b.id;});
    if(slot==bluetooth_bindings.end() || bluetooth_serial==UINT32_MAX)return int32_t(CELL_ENOSPC);
    uint32_t queue=0;uint64_t output=0;
    for(unsigned i=0;i<4;++i)queue=(queue<<8)|parameters[i];
    for(unsigned i=8;i<16;++i)output=(output<<8)|parameters[i];
    const auto generation=sys_event_queue_owned_generation(queue);
    if(!generation)return int32_t(CELL_ESRCH);
    if(!guest_process_retain(process))return int32_t(CELL_EAGAIN);
    *slot=BluetoothBinding{process,queue,++bluetooth_serial,generation};
    // The explicit none route has no endpoints producing Bluetooth events.
    // EF6A0..EF6B8 copies the allocated ID in the upper 32 bits, after registration.
    if(!output || !input_range(output,8))return int32_t(CELL_EFAULT);
    uint8_t data[8]{};put32(data,slot->id);ppu_write_coherent(uint32_t(output),data,sizeof data);
    if(slot->id<=32)std::fprintf(stderr,"[bluetooth] registered process=%llu queue=%u generation=%llu id=%u; no routed endpoints\n",
        (unsigned long long)process,queue,(unsigned long long)generation,slot->id);
    return CELL_OK;
}
extern "C" int32_t ps3_native_bluetooth_audio_query(uint32_t channel,
    uint64_t a,uint64_t b,uint64_t c,uint64_t d) {
    // Retail 4.93 0x25D19C..0x25D260 checks null outputs before the channel;
    // 0x252C44 limits this wrapper to 0/1. Output copying follows a successful query.
    if(!a || !b || !c || !d) return int32_t(CELL_EINVAL);
    if(channel>1) return int32_t(0x80111003u);
    const char* devices=std::getenv("PS3_BLUETOOTH_DEVICES");
    if(!devices || std::strcmp(devices,"none")) {
        std::fprintf(stderr,"[native-blocked] Bluetooth device routing must be explicitly configured\n");
        std::fflush(stderr);ps3_native_stop();
    }
    // 0x23D5DC..0x23D5E4 returns 0x80113006 if the selected endpoint
    // does not exist. With no Bluetooth device route registered, report that
    // actual absence; the wrapper copies none of its four outputs on failure.
    return int32_t(0x80113006u);
}

static int32_t input_store_registration(uint32_t command, uint32_t flag, const uint8_t* record, uint32_t size);

extern "C" int32_t ps3_native_input_query(uint32_t command, uint64_t buffer, uint64_t size) {
    // Retail 4.93 0xC3488 command 13 is syscall 513 carried in the buffer:
    // word 0 is the type/slot command, byte 4 the flag and bytes 6..9 the
    // four-byte record (0x288464 with size 4). The buffer is copied back
    // unchanged. Shorter buffers would read past the kernel copy.
    if (command == 13 && size >= 10 && size <= 64) {
        if (buffer > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(buffer), uint32_t(size)))
            return int32_t(CELL_EFAULT);
        const uint8_t* data = input_memory() + uint32_t(buffer);
        const uint32_t word = uint32_t(data[0]) << 24 | uint32_t(data[1]) << 16 | uint32_t(data[2]) << 8 | data[3];
        return input_store_registration(word, data[4], data + 6, 4);
    }
    if (command != 14 || size != 1) {
        std::fprintf(stderr, "[native-blocked] input manager query requires audit command=%u size=%llu\n",
                     command, (unsigned long long)size);
        std::fflush(stderr); ps3_native_stop();
    }
    if (buffer > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(buffer), 1))
        return int32_t(CELL_EFAULT);
    const uint8_t type = input_memory()[uint32_t(buffer)];
    if (type==1) ps3_native_input_start();
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    try { if (!ownership) ownership = std::make_unique<InputOwnership>(); }
    catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
    std::lock_guard<std::mutex> state_lock(ownership->mutex);
    // 4.93 C3488 copies the selector in and back out; 2883B8 tests
    // the seven registration slots of types 1..3, initially empty (2880AC).
    int32_t result = int32_t(CELL_EINVAL);
    if (type >= 1 && type <= 3) {
        result = 0;
        if (type==1) {
            std::lock_guard pad_lock(pad_mutex);
            for (const auto& device:pads) if (device.registered) result=1;
        } else for (uint8_t entry : ownership->registrations[type - 1]) if (entry) result = 1;
    }
    ppu_write_coherent(uint32_t(buffer), &type, 1);
    return result;
}

extern "C" int32_t ps3_native_input_register(uint32_t command, uint32_t flag, uint64_t buffer, uint64_t size) {
    // Retail 4.93 0xC3620 copies size bytes in (EFAULT) and back out; 0x288464
    // refuses more than 16 bytes (0x8001000C) and types outside 1..3 or slots
    // above 6 (EINVAL). It stores the flag byte and the record of the slot, or
    // of each slot in the mask when the slot byte is negative. A nonzero flag
    // on slot 0 or a mask also notifies the type's device handler.
    if (size && (buffer > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(buffer), uint32_t(size > 16 ? 16 : size))))
        return int32_t(CELL_EFAULT);
    if (size > 16) return int32_t(0x8001000Cu);
    uint8_t record[16]{};
    for (uint32_t i = 0; i < size; ++i) record[i] = input_memory()[uint32_t(buffer) + i];
    return input_store_registration(command, flag, record, uint32_t(size));
}

static int32_t input_store_registration(uint32_t command, uint32_t flag, const uint8_t* record, uint32_t size) {
    const uint32_t type = (command >> 8) & 0xFF;
    const int8_t slot = int8_t(command & 0xFF);
    if (type - 1 > 2 || (slot >= 0 && slot > 6)) return int32_t(CELL_EINVAL);
    const uint8_t value = uint8_t(flag);
    if (value && slot <= 0) {
        std::fprintf(stderr, "[native-blocked] input device handler notification requires audit type=%u slot=%d\n", type, slot);
        std::fflush(stderr); ps3_native_stop();
    }
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    try { if (!ownership) ownership = std::make_unique<InputOwnership>(); }
    catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
    std::lock_guard<std::mutex> state_lock(ownership->mutex);
    for (int i = 0; i < 7; ++i) {
        if (slot >= 0 ? i != slot : !((uint8_t(slot) >> i) & 1)) continue;
        ownership->registrations[type - 1][i] = value;
        std::memcpy(ownership->records[type - 1][i], record, size);
    }
    return 0;
}

extern "C" int32_t ps3_native_input_ownership(uint32_t pid) {
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    // Retail 4.93 C3860 -> 2880AC initializes the owner to zero;
    // 287E94 returns 2 while unclaimed. Once claimed it compares the owner
    // with the calling process: without focus the owner gets 0 and others 1,
    // with focus the owner gets 1 and others 0.
    try { if (!ownership) ownership = std::make_unique<InputOwnership>(); }
    catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
    std::lock_guard<std::mutex> state_lock(ownership->mutex);
    if (ownership->owner == 0) return 2;
    const bool owner = ownership->owner == pid;
    return ownership->focused ? owner : !owner;
}

extern "C" int32_t ps3_native_input_focus(uint32_t pid, int acquire) {
    // Retail 4.93 0xC39E0 (508, acquire) and 0xC38F0 (509, release): ENOSYS
    // without root control attributes; then 0x287B40/0x287A88 return EPERM
    // unless the argument names the owner, else set or clear the focus byte
    // and call each registered device-class listener (0x10 table) with it.
    // The native input route has no LV2 device-class drivers to notify; host
    // input keeps reaching the reading process as before.
    if (!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return int32_t(CELL_ENOSYS);
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    try { if (!ownership) ownership = std::make_unique<InputOwnership>(); }
    catch (const std::bad_alloc&) { input_blocked("input ownership allocation failed; 4.93 panics"); }
    std::lock_guard<std::mutex> state_lock(ownership->mutex);
    if (ownership->owner != pid) return int32_t(CELL_EPERM);
    ownership->focused = acquire != 0;
    std::fprintf(stderr, "[input] process %u %s input focus\n", pid, acquire ? "acquired" : "released");
    return 0;
}

extern "C" int32_t ps3_native_input_set_owner(uint32_t pid) {
    // Retail 4.93 0xC3780: a caller without root control attributes changes
    // nothing and gets 0. Root stores the low word of the argument as the owner
    // (0x287994) without validating it, creating the unclaimed object on first
    // use. 4.93 then leaves the kernel object address in r3; the VSH discards
    // it (0x5D7094), so the native call returns 0.
    if (!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return 0;
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    try { if (!ownership) ownership = std::make_unique<InputOwnership>(); }
    catch (const std::bad_alloc&) { input_blocked("input ownership allocation failed; 4.93 panics"); }
    std::lock_guard<std::mutex> state_lock(ownership->mutex);
    ownership->owner = pid;
    std::fprintf(stderr, "[input] ownership claimed by process %u\n", pid);
    return 0;
}

extern "C" int32_t ps3_native_input_wrapper(uint32_t command, uint32_t pid,uint64_t output) {
    if (command != 0 && command != 2 && command != 3 && command != 10) {
        std::fprintf(stderr, "[native-blocked] gamepad wrapper command requires audit command=%u\n", command);
        std::fflush(stderr); ps3_native_stop();
    }
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    if(command==2 || command==3) {
        // 4.93 0xE0380..0xE0424 checks owner/null before copy_to_user.
        if(!wrapper) return int32_t(CELL_EINVAL);
        if(wrapper->owner!=pid) return int32_t(CELL_EPERM);
        if(!output) return int32_t(CELL_EINVAL);
        if(output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),command==2 ? 1 : 32)) return int32_t(CELL_EFAULT);
        if(command==2) {
            // 0xE046C -> 0x2879CC(selector 1), inverted into one byte.
            // The same ownership object starts unclaimed in 0x2880AC.
            try { if(!ownership) ownership=std::make_unique<InputOwnership>(); }
            catch(const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
            std::lock_guard<std::mutex> state_lock(ownership->mutex);
            if(ownership->owner) {
                std::fputs("[native-blocked] claimed Move input ownership needs flag-state audit\n",stderr);ps3_native_stop();
            }
            const uint8_t available=1;ppu_write_coherent(uint32_t(output),&available,1);return CELL_OK;
        }
        const auto* usb=std::getenv("PS3_USB_DEVICES");const auto* bluetooth=std::getenv("PS3_BLUETOOTH_DEVICES");
        if(!usb || std::strcmp(usb,"none") || !bluetooth || std::strcmp(bluetooth,"none")) {
            std::fputs("[native-blocked] Move enumeration needs explicit USB/Bluetooth routing\n",stderr);ps3_native_stop();
        }
        // 0xDBE24 counts connected 054C:03D5 devices only. There is no Move
        // producer on these routes; the wrapper initializes all eight words.
        const uint8_t data[32]{};ppu_write_coherent(uint32_t(output),data,sizeof data);
        return CELL_OK;
    }
    if (wrapper) {
        // 4.93 0xE0334..0xE036C promotes diagnostic initialization to
        // normal initialization without reallocating resources or changing owner.
        if(command || wrapper->normal) return int32_t(CELL_EINVAL);
        wrapper->normal=true;return CELL_OK;
    }
    // 4.93 0xE0574 -> 0xDFD64 creates two locks/a condition and records
    // the caller; it neither registers a device nor publishes an input report.
    // Command 0 reaches the same initializer through 0xE0860.
    try { wrapper = std::make_unique<Wrapper>(pid,command==0); }
    catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
    catch (const std::system_error&) {
        std::fprintf(stderr, "[native-blocked] host input synchronization unavailable\n");
        std::fflush(stderr); ps3_native_stop();
    }
    return CELL_OK;
}
