#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Offline LV2 sys_net control (syscall 722); returns 0 or a negative errno. */
int32_t ps3_native_net_infoctl(uint64_t command, uint64_t arguments, uint64_t thread);
/* Eurus wireless command post (syscall 726); the offline console has no device. */
int32_t ps3_native_net_eurus(uint64_t command, uint64_t buffer, uint64_t size, uint64_t thread);
#ifdef __cplusplus
}
#endif
