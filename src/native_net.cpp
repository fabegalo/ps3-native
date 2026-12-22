// Offline LV2 sys_net (syscalls 700-726), approved in AGENTS.md. The console
// has no network interface; only audited control commands are answered and
// everything else stops explicitly. Results follow the 4.93 BSD convention:
// the thread's errno is set and its negation is returned.
#include "native_net.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>

extern "C" int ppu_process_syscall_allowed(uint32_t);
extern "C" int ppu_process_control_at_least(uint64_t);
extern "C" uint64_t ppu_process_own_authority(void);
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" int sys_mutex_handle_live(uint32_t);
extern "C" int sys_cond_handle_live(uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" uint8_t* vm_base;
extern "C" [[noreturn]] void ps3_native_stop(void);

namespace {
// Per-thread network context (4.93 0x11A330): errno and the notification pair.
struct Context { int32_t error = 0; uint32_t mutex = 0, cond = 0; };
std::mutex lock;
std::unordered_map<uint64_t, Context> contexts;

[[noreturn]] void blocked(const char* reason, uint32_t command) {
    std::fprintf(stderr, "[native-blocked] sys_net: %s command=0x%X\n", reason, command);
    std::fflush(stderr); ps3_native_stop();
}
int32_t fail(uint64_t thread, int32_t error) {
    std::lock_guard guard(lock); contexts[thread].error = error; return -error;
}
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
}

extern "C" int32_t ps3_native_net_infoctl(uint64_t command, uint64_t arguments, uint64_t thread) {
    // 4.93 0x121734: the process syscall list first (0x127800, ENOSYS 78),
    // then a 32-byte copy-in (EFAULT 14), then the command table for 4..0x64.
    if (!ppu_process_syscall_allowed(722)) return fail(thread, 78);
    if (arguments > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(arguments), 32)) return fail(thread, 14);
    uint8_t block[32];
    std::memcpy(block, (guest_process_current() ? guest_process_base() : vm_base) + uint32_t(arguments), sizeof block);
    const uint32_t code = uint32_t(command);
    if (code - 4 > 0x60) return fail(thread, 22);
    switch (code) {
    case 0x35: {
        // 0x121BB4 -> 0x11B044 -> 0x127160: bind a mutex (type 0x85) and a
        // condition (type 0x86) to the calling thread's context, replacing any
        // earlier pair (0x1270B4). An unknown id panics the kernel there.
        const uint32_t mutex = be32(block), cond = be32(block + 4);
        if (!sys_mutex_handle_live(mutex) || !sys_cond_handle_live(cond))
            blocked("notification pair names a missing object; 4.93 panics", code);
        std::lock_guard guard(lock);
        auto& context = contexts[thread];
        context.mutex = mutex; context.cond = cond;
        std::fprintf(stderr, "[sys_net] thread notification mutex=0x%X cond=0x%X\n", mutex, cond);
        return 0;
    }
    case 0x4: case 0x5: case 0x6: case 0x7: case 0x8: case 0x9: case 0xA: case 0xB:
    case 0x34: case 0x37: case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x64:
        blocked("control command requires audit", code);
    default:
        // Every other slot of the 4.93 table reaches the EINVAL path at 0x121960.
        return fail(thread, 22);
    }
}

extern "C" int32_t ps3_native_net_eurus(uint64_t command, uint64_t buffer, uint64_t size, uint64_t thread) {
    // 4.93 0x1211CC: root or authority 0x1070000409000001 (0x1273D0, EACCES 13).
    if (!ppu_process_control_at_least(UINT64_C(0x4000000000000000)) &&
        ppu_process_own_authority() != UINT64_C(0x1070000409000001)) return fail(thread, 13);
    if (!buffer) return 0;  // no buffer: nothing is posted
    const uint32_t code = uint32_t(command);
    if (!size || size > 0x10000) blocked("Eurus command buffer size needs the kernel allocation bound", code);
    if (buffer > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(buffer), uint32_t(size))) return fail(thread, 14);
    // 0x1037 posts a link state to the stack (0x11CBE4) even when the command fails.
    if (code == 0x1037) blocked("Eurus link state notification requires audit", code);
    // 0xA21B0: with no Eurus wireless device registered the command is refused
    // with 0x8001000C; the unchanged buffer is copied back (0x120BE4).
    std::fprintf(stderr, "[sys_net] Eurus command=0x%X size=%llu: no wireless device\n", code, (unsigned long long)size);
    return int32_t(0x8001000C);
}

extern "C" int32_t ps3_native_net_sysctl(uint64_t name, uint64_t count, uint64_t old, uint64_t old_size,
    uint64_t new_value, uint64_t new_size, uint64_t thread) {
    (void)new_size;
    // 4.93 0x12674C, the BSD sysctl: 64-bit old size, then 2..12 name words.
    const auto readable = [](uint64_t address, uint32_t size) {
        return address <= UINT32_MAX && ps3_native_guest_range_backed(uint32_t(address), size);
    };
    const uint8_t* base = guest_process_current() ? guest_process_base() : vm_base;
    const uint32_t words = uint32_t(count);
    if (old_size && !readable(old_size, 8)) return fail(thread, 14);
    if (words - 2 > 10) return fail(thread, 22);
    if (!readable(name, words * 4)) return fail(thread, 14);
    uint32_t mib[12]{};
    for (uint32_t i = 0; i < words; ++i) mib[i] = be32(base + uint32_t(name) + i * 4);
    if (mib[0] != 4) return fail(thread, 45);           // CTL_NET only
    if (words == 2) return fail(thread, 21);
    if (!mib[1]) blocked("sysctl name without a protocol family requires audit", mib[2]);
    if (words == 3) return fail(thread, 21);
    if (mib[1] != 17) return fail(thread, 42);          // PF_ROUTE only
    if (new_value) return fail(thread, 1);              // 0x142160
    if (words != 6) return fail(thread, 22);
    // Operation 4 (0x142370) walks the interface list; 1 and 2 (0x142298) walk the
    // routing tables. Without an interface both are empty, and any other is EINVAL.
    if (mib[4] != 1 && mib[4] != 2 && mib[4] != 4) return fail(thread, 22);
    if (!old_size) blocked("sysctl interface list without a size; 4.93 dereferences it", mib[4]);
    const uint8_t empty[8]{};
    ppu_write_coherent(uint32_t(old_size), empty, sizeof empty);
    std::fprintf(stderr, "[sys_net] sysctl operation %u: no interfaces or routes\n", mib[4]);
    return 0;
}

extern "C" int32_t ps3_native_net_abort(uint64_t selector, uint64_t first, uint64_t second, uint64_t thread) {
    (void)first; (void)second;
    // 4.93 0x121D60 dispatches selectors 0..4 (low word) and sets EINVAL otherwise.
    const uint32_t code = uint32_t(selector);
    if (code > 4) return fail(thread, 22);
    if (code == 4) {
        // 0x123C94 closes every socket the calling process owns among the 1024
        // descriptors and returns how many it closed. The offline stack creates
        // no sockets (syscall 713 is not provided), so the count is zero.
        std::fprintf(stderr, "[sys_net] close all process sockets: none open\n");
        return 0;
    }
    blocked("abort selector requires audit", code);
}
