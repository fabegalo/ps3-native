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
#include "ps3emu/error_codes.h"
#include "../external/ps3recomp/libs/input/cellPad.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include "native_pad_host.h"

extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" uint8_t* vm_base;
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" void ps3_native_config_input_publish(uint32_t, int);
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
};
struct PadHandle {
    guest_process_id owner = 0;
    uint32_t id = 0;
    uint8_t port = 0;
    bool active = false;
    uint16_t last_buttons = 0;
    bool reported = false;
};
std::mutex pad_mutex;
std::array<PadDevice, 4> pads;
std::array<PadHandle, 64> pad_handles;
std::atomic<bool> pad_enabled{false};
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
    uint8_t registrations[3][7]{};
};
std::unique_ptr<InputOwnership> ownership;

}

extern "C" void ps3_native_input_poll(void) {
    if (!pad_enabled.load(std::memory_order_acquire)) return;
    std::lock_guard lock(pad_mutex);
    for (uint32_t port=0;port<pads.size();++port) {
        CellPadHostState sample{}; uint64_t generation=0;
        if (!cellPadHostSnapshot(port,&sample,&generation)) input_blocked("host sample is unavailable");
        auto& device=pads[port];
        if (sample.connected && !device.registered) {
            uint16_t vendor=0,product=0;uint8_t route[8];
            if (cellPadHostIdentity(port,&vendor,&product)!=1 ||
                ps3_native_pad_usb_route(vendor,product,route)!=1)
                input_blocked("connected controller has no unique measured USB identity and route");
            device.vendor=vendor;device.product=product;std::memcpy(device.route,route,sizeof route);
        }
        const bool changed=device.registered!=(sample.connected!=0);
        device.sample=sample;device.generation=generation;device.registered=sample.connected!=0;
        if (changed) {
            ps3_native_config_input_publish(port,device.registered);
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
    if (type!=1) return int32_t(CELL_EINVAL);
    ps3_native_input_start();
    std::lock_guard lock(pad_mutex);
    if (type!=1 || uint32_t(port)>=pads.size() || !pads[port].registered) return int32_t(CELL_EINVAL);
    auto available=pad_handles.end();
    for (auto it=pad_handles.begin();it!=pad_handles.end();++it) if (!it->active) { available=it;break; }
    if (available==pad_handles.end()) input_blocked("64-slot HID handle namespace is exhausted");
    if (!input_range(output,4)) return int32_t(CELL_EFAULT);
    const auto process=guest_process_current();
    if (!guest_process_retain(process)) return int32_t(CELL_EAGAIN);
    // 0x2878F8: logical port, physical port, type and allocated slot.
    const uint32_t id=(uint32_t(port)<<24)|(uint32_t(port)<<16)|(type<<8)|uint32_t(available-pad_handles.begin());
    *available=PadHandle{process,id,uint8_t(port),true};
    uint8_t bytes[4];put32(bytes,id);ppu_write_coherent(uint32_t(output),bytes,sizeof bytes);
    static std::atomic<unsigned> opened_logs{0};
    if (opened_logs.fetch_add(1,std::memory_order_relaxed)<32)
        std::fprintf(stderr,"[hid] open port=%u handle=0x%08X process=%llu\n",unsigned(port),id,(unsigned long long)process);
    return CELL_OK;
}
extern "C" int32_t ps3_native_hid_close(uint32_t id) {
    std::lock_guard lock(pad_mutex);PadHandle* handle=nullptr;
    const auto result=find_pad_handle(id,handle);if (result) return result;
    const auto process=handle->owner;*handle=PadHandle{};
    guest_process_release(process);return CELL_OK;
}
extern "C" int32_t ps3_native_hid_read(uint32_t id,uint32_t packet,uint64_t output,uint32_t size) {
    ps3_native_input_poll();
    std::lock_guard lock(pad_mutex);PadHandle* handle=nullptr;
    const auto result=find_pad_handle(id,handle);if (result) return result;
    if (uint8_t(packet)!=2) {
        std::fprintf(stderr,"[hid] unsupported report handle=0x%08X packet=0x%02X size=%u\n",id,uint8_t(packet),size);
        input_blocked("report packet requires original driver audit");
    }
    if (size>INT32_MAX) return int32_t(CELL_EINVAL);
    auto& device=pads[handle->port];
    if (!device.registered) input_blocked("report from a disconnected open device requires driver error audit");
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
            std::fprintf(stderr,"[hid] report port=%u handle=0x%08X generation=%llu buttons=0x%04X bytes=%u\n",
                handle->port,id,(unsigned long long)device.generation,state.buttons,copied);
        handle->last_buttons=state.buttons;handle->reported=true;
    }
    return int32_t(copied);
}
extern "C" int32_t ps3_native_hid_control(uint32_t id,uint32_t command,uint64_t buffer,uint64_t size) {
    ps3_native_input_poll();
    std::lock_guard lock(pad_mutex);PadHandle* handle=nullptr;
    const auto result=find_pad_handle(id,handle);if (result) return result;
    auto& device=pads[handle->port];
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
        device.consumed=device.generation;
        if (size) ppu_write_coherent(uint32_t(buffer),arguments.data(),uint32_t(size));
        return CELL_OK;
    }
    if (command==2) {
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
        if (!buffer || size!=8) return int32_t(CELL_EINVAL);
        if (!input_range(buffer,size)) return int32_t(CELL_EFAULT);
        uint8_t bytes[8];std::memcpy(bytes,input_memory()+uint32_t(buffer),sizeof bytes);
        for (unsigned i=2;i<8;++i) if (bytes[i]) input_blocked("nonzero actuator reserved fields require driver audit");
        if (cellPadHostRumble(handle->port,bytes[0],bytes[1])!=1)
            input_blocked("actuator operation did not reach its host device");
        ppu_write_coherent(uint32_t(buffer),bytes,sizeof bytes);
        return CELL_OK;
    }
    std::fprintf(stderr,"[hid] unsupported control handle=0x%08X command=0x%02X size=%llu\n",id,command,(unsigned long long)size);
    input_blocked("control command requires original driver audit");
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

extern "C" int32_t ps3_native_input_query(uint32_t command, uint64_t buffer, uint64_t size) {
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

extern "C" int32_t ps3_native_input_ownership(void) {
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    // Retail 4.93 C3860 -> 2880AC initializes the owner to zero;
    // 287E94 returns 2 while unclaimed. Ownership mutators remain gated.
    try { if (!ownership) ownership = std::make_unique<InputOwnership>(); }
    catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
    std::lock_guard<std::mutex> state_lock(ownership->mutex);
    if (ownership->owner == 0) return 2;
    std::fprintf(stderr, "[native-blocked] claimed input ownership requires audit\n");
    std::fflush(stderr); ps3_native_stop();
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
