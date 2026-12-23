#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Offline LV2 sys_net control (syscall 722); returns 0 or a negative errno. */
int32_t ps3_native_net_infoctl(uint64_t command, uint64_t arguments, uint64_t thread);
/* Eurus wireless command post (syscall 726); the offline console has no device. */
int32_t ps3_native_net_eurus(uint64_t command, uint64_t buffer, uint64_t size, uint64_t thread);
/* BSD sysctl (syscall 725); the offline console lists no interface. */
int32_t ps3_native_net_sysctl(uint64_t name, uint64_t count, uint64_t old, uint64_t old_size,
    uint64_t new_value, uint64_t new_size, uint64_t thread);
/* Socket abort/close control (syscall 721). */
int32_t ps3_native_net_abort(uint64_t selector, uint64_t first, uint64_t second, uint64_t thread);
/* Network device control (syscall 723); the offline console registers no device. */
int32_t ps3_native_net_control(uint64_t name, uint64_t command, uint64_t buffer, uint64_t size, uint64_t thread);
/* Socket calls (syscalls 700-716 and 724) with their first five arguments. */
int32_t ps3_native_net_socket(uint32_t number, const uint64_t arguments[6], uint64_t thread);
#ifdef __cplusplus
}
#endif
