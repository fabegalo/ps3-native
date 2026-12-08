#pragma once
#include "native_lle.h"

// Relative data locations are emitted only for a hash-verified audited image.
struct NativeAudioDmaContract {
    uint32_t config_pointer_offset = 0;
    uint32_t spu_switch_offset = 0;
};
struct NativeAudioServiceDefinition {
    const uint8_t* bootstrap;
    uint32_t bootstrap_size;
    void (*register_aot)();
    const NativeLleModule* module;
    uint8_t control[32];
    uint64_t authority;
    NativeAudioDmaContract dma;
    uint32_t resource_table=0,resource_scratch=0;
    uint32_t ui_gate=0;
};
extern "C" const NativeAudioServiceDefinition* ps3_native_audio_service_definition(void);
extern "C" void ps3_native_start_system_services(ppu_context*);
extern "C" void ps3_native_service_ui_ready(ppu_context*);
extern "C" void ps3_native_service_ui_dispatch(ppu_context*);
extern "C" int ps3_native_service_request_ui();
extern "C" void ps3_native_service_ui_begin(ppu_context*);
extern "C" int ps3_native_service_stopping();
