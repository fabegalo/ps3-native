#include "native_system_manager.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

extern "C" int ppu_process_control_at_least(uint64_t);
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" [[noreturn]] void ps3_native_stop(void);

namespace {
std::mutex mutex;
uint64_t epoch = 0;
bool available = false;
bool event_queue_ready = false;
bool factory_inactive = false;
bool appliance_class = false;
std::array<uint8_t, 16> boot{};
uint64_t big_endian(const uint8_t* data, unsigned size) {
    uint64_t value = 0;
    for (unsigned i = 0; i < size; ++i) value = (value << 8) | data[i];
    return value;
}
}

extern "C" uint64_t ps3_native_sm_begin(void) {
    std::lock_guard lock(mutex);
    if (epoch == UINT64_MAX) return 0;
    ++epoch; available = false; event_queue_ready = false; boot.fill(0);
    factory_inactive = false;
    appliance_class = false;
    if (const char* profile = std::getenv("PS3_APPLIANCE_PROFILE")) {
        if (std::strcmp(profile, "cex-br-13-6")) {
            std::fputs("[native-blocked] appliance profile requires explicit cex-br-13-6 virtual class\n", stderr);
            std::fflush(stderr); ps3_native_stop();
        }
        appliance_class = true;
        std::fputs("[native-virtual] appliance class cex-br-13-6 PSCode=0001008F00130006; configured offline device, not physical identity\n", stderr);
    }
    if (const char* mode = std::getenv("PS3_PRODUCT_MODE")) {
        if (std::strcmp(mode, "factory-inactive") || std::getenv("PS3_PRODUCT_MODE_DIAGNOSTIC")) {
            std::fputs("[native-blocked] product mode requires a single explicit factory-inactive virtual policy\n", stderr);
            std::fflush(stderr); ps3_native_stop();
        }
        factory_inactive = true;
        std::fputs("[native-virtual] product mode factory-inactive byte=0xFF; declared session policy, not hardware capture\n", stderr);
    }
    if (const char* diagnostic = std::getenv("PS3_SM_BOOT_DIAGNOSTIC")) {
        const char* path = std::getenv("PS3_BOOT_PATH");
        if (std::strcmp(diagnostic, "reference") || !path || std::strcmp(path, "/dev_flash/vsh/module/vsh.self")) {
            std::fprintf(stderr, "[native-blocked] System Manager diagnostic requires the explicit reference profile and VSH boot path\n");
            std::fflush(stderr); ps3_native_stop();
        }
        // Explicit diagnostic exception: these reference values have no verified
        // hardware provenance. Preserve the original four-u64 output ABI.
        boot = {2,0,0,0,0,0,2,0,0,0,0,0,0,0,0,7};
        available = true;
        std::fprintf(stderr, "[native-experimental] System Manager boot a=0 b=0 c=0x200 d=7; unverified reference values, diagnostic only\n");
        std::fflush(stderr);
    }
    return epoch;
}
extern "C" int ps3_native_sm_product_mode(uint8_t* value) {
    std::lock_guard lock(mutex);
    if (!epoch || !factory_inactive || !value) return 0;
    *value = 0xFF;
    return 1;
}
extern "C" int ps3_native_sm_pscode(uint8_t value[8]) {
    std::lock_guard lock(mutex);
    if (!epoch || !appliance_class || !value) return 0;
    // Four big-endian public class fields; verified against the original AIM formatter.
    constexpr uint8_t data[] = {0,1,0,0x8F,0,0x13,0,6};
    std::memcpy(value, data, sizeof data);
    return 1;
}
extern "C" int32_t ps3_native_sm_enable_events(void) {
    // 4.93 LV2 0xA5CC sets sysmgr +0x8C8 only for this attribute threshold;
    // it returns the predicate (1/0), not a CELL error or fabricated event.
    const int allowed = ppu_process_control_at_least(UINT64_C(0x4000000000000000));
    if (allowed) {
        std::lock_guard lock(mutex);
        event_queue_ready = true;
    }
    return allowed;
}
extern "C" int ps3_native_sm_events_enabled(uint64_t session) {
    std::lock_guard lock(mutex);
    return session && session == epoch && event_queue_ready;
}
extern "C" int ps3_native_sm_receive_boot(uint64_t session, const uint8_t* message, size_t size) {
    // VUART framing and service 11 are audited at 4.93 LV2 0x264B68..0x264DB4.
    if (!message || size != 32 || message[0] != 1 || message[1] != 16 ||
        big_endian(message + 2, 2) || big_endian(message + 4, 4) != 16 ||
        big_endian(message + 8, 2) != 11 || big_endian(message + 10, 2)) return 0;
    // Embedded 4.93 sysmgr_ss: 0x80019DB4 constructs version 2 with byte +3 zero.
    // Other payload layouts require evidence; they must not replace live state.
    if (message[16] != 2 || message[19]) return 0;
    std::lock_guard lock(mutex);
    if (!session || session != epoch) return 0;
    for (unsigned i = 0; i < 16; ++i) boot[i] = message[16 + i];
    available = true;
    return 1;
}
extern "C" int32_t ps3_native_sm_get_params(uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    // Original permission check precedes availability and output validation.
    if (!ppu_process_control_at_least(UINT64_C(0x2000000000000000))) return int32_t(0x80010003u);
    std::array<uint8_t, 16> data;
    {
        std::lock_guard lock(mutex);
        if (!available) {
            std::fprintf(stderr, "[native-blocked] System Manager service 11 boot message is unavailable; verified startup payload required\n");
            std::fflush(stderr); ps3_native_stop();
        }
        data = boot;
    }
    // 0x261A94 receives bytes; 0xA798 publishes FOUR u64s, in a,b,d,c order.
    const uint64_t address[] = {a, b, d, c};
    const uint64_t value[] = {data[1], data[2], big_endian(data.data() + 8, 8), big_endian(data.data() + 4, 4)};
    for (unsigned i = 0; i < 4; ++i) {
        if (!address[i] || address[i] > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(address[i]), 8))
            return int32_t(0x8001000Du);
        uint8_t bytes[8];
        for (unsigned j = 0; j < 8; ++j) bytes[j] = uint8_t(value[i] >> (56 - j * 8));
        ppu_write_coherent(uint32_t(address[i]), bytes, 8);
    }
    return 0;
}
