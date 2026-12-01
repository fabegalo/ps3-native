#pragma once
#include <stdint.h>

// Firmware material is provided only by a local, hash-verified build input.
void ps3_native_trophy_reference(uint32_t, const uint8_t*, const uint8_t*);
// -1: unavailable provider/reference; 0: invalid signature; 1: authenticated.
extern "C" int ps3_native_trophy_signature(const uint8_t*, const uint8_t*);
void ps3_native_trophy_package_register(const char*, uint64_t, const uint8_t*);
extern "C" uint64_t ps3_native_trophy_required_space(const char*, uint32_t);
