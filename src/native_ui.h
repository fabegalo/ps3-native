#pragma once
#include "native_lle.h"
#include "native_elf_provider.h"

enum NativeUiOperation { UI_REQUEST_CTOR, UI_REQUEST_DTOR, UI_LOAD_CTOR, UI_STRING_ASSIGN,
    UI_LOAD_DTOR, UI_VIEW_LOAD, UI_VIEW_FIND, UI_VIEW_INTERFACE, UI_FRAME, UI_VIEW_UNLOAD, UI_OPERATION_COUNT };
struct NativeUiPresentation {
    uint32_t workspace,operations[UI_OPERATION_COUNT],strings[4],loaded_callback,unloaded_callback,completion_callback;
};

struct NativeUiServiceDefinition {
    const uint8_t* bootstrap;
    uint32_t bootstrap_size;
    const NativeLleFunction* functions;
    size_t function_count;
    uint32_t progress_address;
    uint8_t control[32];
    uint64_t authority;
    const NativeLleElfProvider* provider=nullptr;
    const NativeUiPresentation* presentation=nullptr;
};
extern "C" const NativeUiServiceDefinition* ps3_native_ui_service_definition();
extern "C" int ps3_native_ui_show_save(uint32_t position,uint32_t mode);
extern "C" int ps3_native_ui_hide_save();
extern "C" void ps3_native_ui_run(ppu_context*);
extern "C" void ps3_native_ui_view_loaded(ppu_context*);
extern "C" void ps3_native_ui_view_unloaded(ppu_context*);
