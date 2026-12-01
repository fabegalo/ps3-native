#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <new>
#include <system_error>
#include "ps3emu/error_codes.h"

extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" uint8_t* vm_base;
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
namespace {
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
    const uint8_t type = vm_base[uint32_t(buffer)];
    std::lock_guard<std::mutex> lock(wrapper_mutex);
    try { if (!ownership) ownership = std::make_unique<InputOwnership>(); }
    catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
    std::lock_guard<std::mutex> state_lock(ownership->mutex);
    // 4.93 C3488 copies the selector in and back out; 2883B8 tests
    // the seven registration slots of types 1..3, initially empty (2880AC).
    int32_t result = int32_t(CELL_EINVAL);
    if (type >= 1 && type <= 3) {
        result = 0;
        for (uint8_t entry : ownership->registrations[type - 1]) if (entry) result = 1;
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
