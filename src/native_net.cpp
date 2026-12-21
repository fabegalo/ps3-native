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
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" int sys_mutex_handle_live(uint32_t);
extern "C" int sys_cond_handle_live(uint32_t);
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
