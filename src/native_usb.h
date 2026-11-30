#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int32_t ps3_native_usb_initialize(uint64_t output);
int32_t ps3_native_usb_finalize(uint32_t handle);
int32_t ps3_native_usb_list(uint32_t handle, uint64_t output, int32_t maximum);
int32_t ps3_native_usb_register_driver(uint32_t handle, uint64_t name, int32_t length, uint32_t type);
int32_t ps3_native_usb_receive(uint32_t handle, uint64_t a, uint64_t b, uint64_t c, uint64_t thread);
#ifdef __cplusplus
}
#endif
