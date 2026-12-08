#pragma once
#include "native_lle.h"
#include "native_elf_provider.h"

struct NativeUiServiceDefinition {
    const uint8_t* bootstrap;
    uint32_t bootstrap_size;
    const NativeLleFunction* functions;
    size_t function_count;
    uint32_t progress_address;
    uint8_t control[32];
    uint64_t authority;
    const NativeLleElfProvider* provider=nullptr;
};
extern "C" const NativeUiServiceDefinition* ps3_native_ui_service_definition();
extern "C" int ps3_native_ui_show_save(uint32_t position,uint32_t mode);
