#include "native_usb.h"
#include "native_scheduler.h"
#include "ps3emu/error_codes.h"
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

extern "C" int ppu_process_usb_initialize_allowed(void);
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" [[noreturn]] void ps3_native_stop(void);

namespace {
std::mutex mutex;
struct Client {
    std::condition_variable changed;
    bool receiving = false, closing = false;
    uint64_t receiver=0;
};
std::map<uint32_t, std::shared_ptr<Client>> clients;
uint32_t serial = 0;
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] USB: %s\n",reason);
    std::fflush(stderr); ps3_native_stop();
}
bool backed(uint64_t address, uint32_t size) {
    return address && address<=UINT32_MAX && size<=UINT64_C(0x100000000)-address &&
        ps3_native_guest_range_backed(uint32_t(address),size);
}
bool publish(uint64_t address, uint64_t value) {
    if (!backed(address,8)) return false;
    uint8_t bytes[8];
    for (unsigned i=0;i<8;++i) bytes[i]=uint8_t(value>>(56-i*8));
    ppu_write_coherent(uint32_t(address),bytes,8); return true;
}
}
extern "C" int32_t ps3_native_usb_initialize(uint64_t output) {
    // 4.93 0x25D324/0x255334 creates a distinct client and private event queue.
    if (!ppu_process_usb_initialize_allowed()) return int32_t(CELL_EPERM);
    const auto* mode=std::getenv("PS3_USB_DEVICES");
    if (!mode || std::strcmp(mode,"none")) blocked("device routing must be explicitly configured");
    if (!backed(output,4)) return int32_t(CELL_EFAULT);
    std::lock_guard lock(mutex);
    if (clients.size()==64 || serial==0xFFFFFF) blocked("client capacity exhausted");
    try {
        auto client=std::make_shared<Client>();
        const uint32_t handle=0x2B000000u | ++serial;
        clients.emplace(handle,std::move(client));
        const uint8_t bytes[]={uint8_t(handle>>24),uint8_t(handle>>16),uint8_t(handle>>8),uint8_t(handle)};
        ppu_write_coherent(uint32_t(output),bytes,4);
        return CELL_OK;
    } catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
}
extern "C" int32_t ps3_native_usb_list(uint32_t handle, uint64_t output, int32_t maximum) {
    // 0x25DB4C validates the pointer/count before looking up the client.
    if (!output || maximum<0 || maximum>254) return int32_t(CELL_EINVAL);
    std::lock_guard lock(mutex);
    const auto found=clients.find(handle);
    if (found==clients.end()) return int32_t(CELL_ESRCH);
    if (found->second->closing) blocked("enumeration overlaps client shutdown");
    // The configured bus exposes no host USB devices. No descriptor is made up,
    // and a zero-length copy (0x25DC88) does not touch the caller's array.
    return 0;
}
extern "C" int32_t ps3_native_usb_receive(uint32_t handle, uint64_t a, uint64_t b, uint64_t c,uint64_t thread) {
    std::unique_lock lock(mutex);
    const auto found=clients.find(handle);
    if (found==clients.end()) return int32_t(CELL_ESRCH);
    const auto client=found->second;
    if (client->receiving || client->closing) blocked("multiple receiver ordering requires audit");
    client->receiving=true;client->receiver=thread;client->changed.notify_all();
    // The empty bus has no attach/detach/transfer events. Original finalize
    // 0x25E108 sends {4,0,0} to an outstanding receiver before retiring its ID.
    ppu_scheduler_block_current();
    client->changed.wait(lock,[&] { return client->closing; });
    const bool copied=publish(a,4) && publish(b,0) && publish(c,0);
    client->receiving=false;client->receiver=0;client->changed.notify_all();
    return copied ? CELL_OK : int32_t(CELL_EFAULT);
}
extern "C" int32_t ps3_native_usb_finalize(uint32_t handle) {
    std::unique_lock lock(mutex);
    const auto found=clients.find(handle);
    if (found==clients.end()) return int32_t(CELL_ESRCH);
    const auto client=found->second;
    if (client->closing) blocked("concurrent finalizers require audit");
    client->closing=true;
    if (client->receiver) ppu_scheduler_wake(client->receiver);
    client->changed.notify_all();
    if (client->receiving) ppu_scheduler_block_current();
    client->changed.wait(lock,[&] { return !client->receiving; });
    clients.erase(handle);
    return CELL_OK;
}
