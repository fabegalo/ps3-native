#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
int32_t ps3_native_ldd_register(uint64_t descriptor, uint64_t output, uint32_t kind, uint32_t capabilities);
int32_t ps3_native_ldd_legacy_register(uint64_t descriptor, uint64_t output);
int32_t ps3_native_ldd_unregister(uint32_t handle);
int32_t ps3_native_ldd_insert(uint32_t handle, uint64_t data);
int32_t ps3_native_ldd_control(uint32_t handle, uint32_t command, uint64_t data, uint64_t size);
int32_t ps3_native_ldd_port(uint32_t handle);

/* Kernel input adapter only: these access the same device, not another source. */
int ps3_native_ldd_descriptor(uint32_t handle, uint8_t output[276], uint32_t* kind, uint32_t* capabilities);
int32_t ps3_native_ldd_read(uint32_t handle, void* output, uint32_t bytes, int peek);
int32_t ps3_native_ldd_clear(uint32_t handle);
int32_t ps3_native_ldd_map(uint32_t handle, uint32_t port, int attached);
uint32_t ps3_native_ldd_mode(uint32_t handle);
uint64_t ps3_native_ldd_epoch(uint32_t handle);
int32_t ps3_native_ldd_read_checked(uint32_t handle,uint64_t epoch,void* output,uint32_t bytes,int peek);
int32_t ps3_native_ldd_clear_checked(uint32_t handle,uint64_t epoch);
#ifdef __cplusplus
}
#endif
