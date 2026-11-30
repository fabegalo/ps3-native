#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int32_t ps3_native_rsxaudio_initialize(uint64_t output);
int32_t ps3_native_rsxaudio_finalize(uint32_t handle);
int32_t ps3_native_rsxaudio_import(uint32_t handle,uint64_t output);
int32_t ps3_native_rsxaudio_unimport(uint32_t handle,uint64_t address);
int32_t ps3_native_rsxaudio_connect(uint32_t handle);
int32_t ps3_native_rsxaudio_disconnect(uint32_t handle);
int32_t ps3_native_rsxaudio_prepare(uint32_t handle);
int32_t ps3_native_rsxaudio_start(uint32_t handle);
int32_t ps3_native_rsxaudio_stop_process(uint32_t handle);
int ps3_native_rsxaudio_range_backed(uint32_t address,uint32_t size);
#ifdef __cplusplus
}
#endif
