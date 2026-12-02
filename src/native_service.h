#pragma once
#include "native_lle.h"

struct NativeAudioServiceDefinition {
    const uint8_t* bootstrap;
    uint32_t bootstrap_size;
    void (*register_aot)();
    const NativeLleModule* module;
    uint8_t control[32];
    uint64_t authority;
};
extern "C" const NativeAudioServiceDefinition* ps3_native_audio_service_definition(void);
extern "C" void ps3_native_start_system_services(ppu_context*);
