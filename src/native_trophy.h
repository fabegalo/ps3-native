#pragma once
#include <stdint.h>

// Firmware material is provided only by a local, hash-verified build input.
void ps3_native_trophy_reference(uint32_t, const uint8_t*, const uint8_t*);
// -1: unavailable provider/reference; 0: invalid signature; 1: authenticated.
extern "C" int ps3_native_trophy_signature(const uint8_t*, const uint8_t*);
struct ps3_native_trophy_entry { uint8_t grade,hidden; int16_t parent; };
void ps3_native_trophy_package_register(const char*, uint64_t, const uint8_t*,const ps3_native_trophy_entry* = nullptr,uint32_t = 0);
void ps3_native_trophy_text_register(const char*,int32_t,const char*,const char*);
struct ps3_native_trophy_game_info { uint32_t total[5],unlocked[5];char title[128],description[1024]; };
extern "C" void ps3_native_trophy_game_info_read(const char*,uint32_t,int32_t,ps3_native_trophy_game_info*);
extern "C" void ps3_native_trophy_unlock_state_read(const char*,uint32_t,uint32_t*,uint32_t*);
extern "C" uint64_t ps3_native_trophy_required_space(const char*, uint32_t);
extern "C" uint32_t ps3_native_trophy_storage_status(const char*,uint32_t);
using ps3_native_trophy_progress=void(*)(void*,uint32_t,uint32_t,uint32_t);
extern "C" void ps3_native_trophy_install(const char*,uint32_t,uint8_t*,uint64_t*,uint32_t*,ps3_native_trophy_progress,void*);

enum ps3_native_trophy_unlock_result : uint32_t {
    PS3_NATIVE_TROPHY_UNLOCKED=0, PS3_NATIVE_TROPHY_ALREADY_UNLOCKED=1,
    PS3_NATIVE_TROPHY_INVALID_ID=2, PS3_NATIVE_TROPHY_DIRECT_PLATINUM=3
};
// Private host outcomes, not guest error codes. Only the actual ordinary RTC tick
// is stored in this native format; no secure-clock authentication is claimed.
// Arrays change only after durable publication.
extern "C" uint32_t ps3_native_trophy_unlock(const char*,uint32_t,uint32_t,uint64_t,int32_t*,uint8_t*,uint64_t*,uint32_t*);
