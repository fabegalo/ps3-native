#include "native_ldd.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <mutex>
#include "ps3emu/error_codes.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"

extern "C" uint8_t* vm_base;
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" int ppu_process_syscall_allowed(uint32_t);
extern "C" void ps3_native_config_ldd_publish(uint32_t, uint32_t, int);
extern "C" [[noreturn]] void ps3_native_stop(void);

namespace {
struct LddDevice {
    guest_process_id owner=0;
    uint64_t epoch=0;
    uint32_t pid=0,kind=0,capabilities=0,mode=0,length=0;
    std::array<uint8_t,276> descriptor{};
    std::array<uint8_t,128> report{};
    int32_t port=-1;
    bool active=false,fresh=false;
};
std::mutex ldd_mutex;
std::array<LddDevice,6> ldd_devices;
uint64_t ldd_epoch=0;
[[noreturn]] void ldd_blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] LDD: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
uint8_t* memory() { return guest_process_current()?guest_process_base():vm_base; }
bool range(uint64_t address,uint64_t size) {
    return address<=UINT32_MAX && size<=UINT32_MAX && size<=UINT64_C(0x100000000)-address &&
        ps3_native_guest_range_backed(uint32_t(address),uint32_t(size));
}
uint32_t be32(const uint8_t* bytes) {
    return (uint32_t(bytes[0])<<24)|(uint32_t(bytes[1])<<16)|(uint32_t(bytes[2])<<8)|bytes[3];
}
bool owns(const LddDevice& device) {
    return device.pid==guest_process_pid() && device.owner==guest_process_current();
}
}

extern "C" int32_t ps3_native_ldd_register(uint64_t descriptor,uint64_t output,uint32_t kind,uint32_t capabilities) {
    // 4.93 C77C8 copies the descriptor before 295DA0 checks process access.
    if(!range(descriptor,276)) return int32_t(CELL_EFAULT);
    std::array<uint8_t,276> bytes;
    std::memcpy(bytes.data(),memory()+uint32_t(descriptor),bytes.size());
    std::lock_guard lock(ldd_mutex);
    if(!ppu_process_syscall_allowed(570)) return int32_t(CELL_ENOSYS);
    if(kind<3 || kind>5) return int32_t(CELL_EINVAL);
    // The public original LDD API uses kind5/caps0. Kind4 also reuses a
    // system driver's slot; it cannot be treated as an independent device.
    if(kind==4) ldd_blocked("kind4 system-driver replacement requires verified ownership");
    uint32_t count=0;
    for(const auto& device:ldd_devices) count+=device.active && device.kind==kind;
    if(count>=(kind==5?4u:1u)) return int32_t(CELL_EAGAIN);
    uint32_t handle=0;
    while(handle<ldd_devices.size() && ldd_devices[handle].active) ++handle;
    if(handle==ldd_devices.size()) return int32_t(CELL_EAGAIN);
    const auto owner=guest_process_current();
    const auto pid=guest_process_pid();
    if(!pid) ldd_blocked("registration has no original process identity");
    if(!guest_process_retain(owner)) return int32_t(CELL_EAGAIN);
    auto& device=ldd_devices[handle];
    if(ldd_epoch==UINT64_MAX) ldd_blocked("device generation exhausted");
    device=LddDevice{};device.owner=owner;device.pid=pid;device.kind=kind;
    device.epoch=++ldd_epoch;
    device.capabilities=capabilities;device.descriptor=bytes;device.active=true;
    ps3_native_config_ldd_publish(handle,kind,1);
    // Original copyout follows registration: EFAULT must not undo the device.
    if(!range(output,4)) return int32_t(CELL_EFAULT);
    const uint8_t result[]={0,0,0,uint8_t(handle)};
    ppu_write_coherent(uint32_t(output),result,sizeof result);
    return CELL_OK;
}
extern "C" int32_t ps3_native_ldd_legacy_register(uint64_t descriptor,uint64_t output) {
    return ps3_native_ldd_register(descriptor,output,3,0);
}
extern "C" int32_t ps3_native_ldd_unregister(uint32_t handle) {
    if(handle>=ldd_devices.size()) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);
    auto& device=ldd_devices[handle];
    // 296388 checks the process before checking whether the slot is occupied.
    if(!owns(device)) return int32_t(CELL_ENOSYS);
    if(!device.active) return int32_t(CELL_ENOENT);
    ps3_native_config_ldd_publish(handle,device.kind,0);
    const auto owner=device.owner;device=LddDevice{};
    guest_process_release(owner);return CELL_OK;
}
extern "C" int32_t ps3_native_ldd_insert(uint32_t handle,uint64_t data) {
    // C76C0 snapshots all 132 bytes, including bytes beyond the reported length.
    if(!range(data,132)) return int32_t(CELL_EFAULT);
    std::array<uint8_t,132> bytes;
    std::memcpy(bytes.data(),memory()+uint32_t(data),bytes.size());
    if(handle>=ldd_devices.size()) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);
    auto& device=ldd_devices[handle];
    if(!owns(device)) return int32_t(CELL_ENOSYS);
    if(!device.active) return int32_t(CELL_ENOENT);
    uint32_t length=(be32(bytes.data())<<1)&~1u;
    if(device.kind==5) {
        if(!device.capabilities) {
            bytes[6]=0;bytes[7]=0x74;length=16;
        } else {
            // 295BAC compares the sign-extended word count as unsigned64.
            const auto words=uint64_t(int64_t(int32_t(be32(bytes.data()))));
            const auto count=uint32_t(std::min<uint64_t>(words,24));
            bytes[6]=0;bytes[7]=uint8_t(0x70+(count>>1));length=count*2;
        }
    }
    device.length=std::min<uint32_t>(length,128);
    std::memcpy(device.report.data(),bytes.data()+4,device.length);
    device.fresh=true;return CELL_OK;
}
extern "C" int32_t ps3_native_ldd_control(uint32_t handle,uint32_t command,uint64_t data,uint64_t size) {
    if(size!=4) ldd_blocked("control buffer size requires verified copy semantics");
    if(!range(data,size)) return int32_t(CELL_EFAULT);
    std::array<uint8_t,4> bytes;
    std::memcpy(bytes.data(),memory()+uint32_t(data),bytes.size());
    if(handle>=ldd_devices.size()) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);
    if(command!=0x100) ldd_blocked("unknown control command");
    // 295840 stores the mode without a process check, including absent slots.
    if(ldd_devices[handle].active) ldd_devices[handle].mode=be32(bytes.data());
    ppu_write_coherent(uint32_t(data),bytes.data(),uint32_t(bytes.size()));
    return CELL_OK;
}
extern "C" int32_t ps3_native_ldd_port(uint32_t handle) {
    if(handle>=ldd_devices.size()) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);
    const auto& device=ldd_devices[handle];
    return device.port<0?int32_t(CELL_EBUSY):device.port;
}
extern "C" int ps3_native_ldd_descriptor(uint32_t handle,uint8_t output[276],uint32_t* kind,uint32_t* capabilities) {
    if(handle>=ldd_devices.size() || !output || !kind || !capabilities) return 0;
    std::lock_guard lock(ldd_mutex);
    const auto& device=ldd_devices[handle];if(!device.active) return 0;
    std::memcpy(output,device.descriptor.data(),device.descriptor.size());
    *kind=device.kind;*capabilities=device.capabilities;return 1;
}
extern "C" int32_t ps3_native_ldd_read(uint32_t handle,void* output,uint32_t bytes,int peek) {
    if(handle>=ldd_devices.size() || !output) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);
    auto& device=ldd_devices[handle];
    if(!device.active) return int32_t(CELL_ENOENT);
    if(!device.fresh) return 0;
    const auto count=std::min(bytes,device.length);
    std::memcpy(output,device.report.data(),count);
    if(!uint8_t(peek)) device.fresh=false;
    return int32_t(count);
}
extern "C" int32_t ps3_native_ldd_clear(uint32_t handle) {
    if(handle>=ldd_devices.size()) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);
    if(!ldd_devices[handle].active) return int32_t(CELL_ENOENT);
    ldd_devices[handle].fresh=false;return CELL_OK;
}
extern "C" int32_t ps3_native_ldd_map(uint32_t handle,uint32_t port,int attached) {
    if(handle>=ldd_devices.size() || port>=7) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);
    auto& device=ldd_devices[handle];
    if(!device.active) return int32_t(CELL_ENOENT);
    if(attached) {
        for(const auto& other:ldd_devices)
            if(&other!=&device && other.active && other.port==int32_t(port)) return int32_t(CELL_EBUSY);
        if(device.port>=0 && device.port!=int32_t(port)) return int32_t(CELL_EBUSY);
        device.port=int32_t(port);
    } else {
        if(device.port!=int32_t(port)) return int32_t(CELL_EINVAL);
        device.port=-1;
    }
    return CELL_OK;
}
extern "C" uint32_t ps3_native_ldd_mode(uint32_t handle) {
    std::lock_guard lock(ldd_mutex);
    return handle<ldd_devices.size() && ldd_devices[handle].active?ldd_devices[handle].mode:0;
}
extern "C" uint64_t ps3_native_ldd_epoch(uint32_t handle) {
    std::lock_guard lock(ldd_mutex);return handle<ldd_devices.size() && ldd_devices[handle].active?ldd_devices[handle].epoch:0;
}
extern "C" int32_t ps3_native_ldd_read_checked(uint32_t handle,uint64_t epoch,void* output,uint32_t bytes,int peek) {
    if(handle>=ldd_devices.size() || !output) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);auto& device=ldd_devices[handle];
    if(!device.active || device.epoch!=epoch) return int32_t(CELL_ENOENT);
    if(!device.fresh) return 0;
    const auto count=std::min(bytes,device.length);std::memcpy(output,device.report.data(),count);
    if(!uint8_t(peek)) device.fresh=false;return int32_t(count);
}
extern "C" int32_t ps3_native_ldd_clear_checked(uint32_t handle,uint64_t epoch) {
    if(handle>=ldd_devices.size()) return int32_t(CELL_EINVAL);
    std::lock_guard lock(ldd_mutex);auto& device=ldd_devices[handle];
    if(!device.active || device.epoch!=epoch) return int32_t(CELL_ENOENT);
    device.fresh=false;return CELL_OK;
}
