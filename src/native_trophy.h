#pragma once
#include <stdint.h>

// Firmware material is provided only by a local, hash-verified build input.
void ps3_native_trophy_reference(uint32_t, const uint8_t*, const uint8_t*);
// -1: unavailable provider/reference; 0: invalid signature; 1: authenticated.
extern "C" int ps3_native_trophy_signature(const uint8_t*, const uint8_t*);
struct ps3_native_trophy_entry { uint8_t grade,hidden; int16_t parent; };
void ps3_native_trophy_package_register(const char*, uint64_t, const uint8_t*,const ps3_native_trophy_entry* = nullptr,uint32_t = 0);
extern "C" uint64_t ps3_native_trophy_required_space(const char*, uint32_t);
extern "C" uint32_t ps3_native_trophy_storage_status(const char*,uint32_t);
using ps3_native_trophy_progress=void(*)(void*,uint32_t,uint32_t,uint32_t);
extern "C" void ps3_native_trophy_install(const char*,uint32_t,uint8_t*,uint64_t*,uint32_t*,ps3_native_trophy_progress,void*);
