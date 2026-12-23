#pragma once
#include <atomic>
#include <cstdint>
#include <cstddef>
#include "../external/ps3recomp/runtime/memory/guest_process.h"

struct ppu_context;
struct NativeLleFunction { uint32_t address; void (*entry)(ppu_context*); };
struct NativeLleExport { uint32_t nid, opd; };
struct NativeLleDataExport { const char* library; uint32_t nid, address; };
// Optional ADDR32 references to data only; preparation rejects code fixups, addends and TLS.
struct NativeLleDataImport { const char* library; uint32_t nid, slot; };
struct NativeLleStaticDataImport {
    const char* library;
    uint32_t nid, address;
    const char* provider_sha256;
    uint32_t slot, kind, addend, immediate;
    // Nonzero for an optional import (attributes 9): LV2 loads the consumer
    // while the provider is absent and links it when the provider loads.
    uint32_t optional;
};
struct NativeLleModule {
    const char* name;
    const char* library;
    uint32_t base, size;
    const uint8_t* image;
    const NativeLleFunction* functions;
    size_t function_count;
    const NativeLleExport* exports;
    size_t export_count;
    // liblv2/sysPrxForUser uses the process CRT ABI, not ordinary PRX module_start.
    uint32_t start_opd = 0;
    const char* const* additional_libraries = nullptr;
    size_t additional_library_count = 0;
    const NativeLleDataExport* data_exports = nullptr;
    size_t data_export_count = 0;
    const NativeLleDataImport* data_imports = nullptr;
    size_t data_import_count = 0;
    bool execution_tracked = false;
    const NativeLleStaticDataImport* static_data_imports = nullptr;
    size_t static_data_import_count = 0;
    const char* original_sha256 = nullptr;
};
// Lifted functions of one image call each other constantly. The outermost frame
// of a thread holds the image active, which excludes stop and unload, so nested
// frames only count here while no lifecycle has changed since it was checked.
// Frames nest, so an image another one displaced keeps its own full count.
struct NativeLleHeld { void* resident; uint32_t base,depth; uint64_t process,generation; };
extern __thread NativeLleHeld native_lle_held[16];
extern std::atomic<uint64_t> native_lle_generation;
class NativeLleExecution {
    void* resident;
    uint64_t process;
    const uint32_t base;
    // Static, by value: a frame whose address never escapes stays in registers.
    static void* enter(uint32_t);
    static void leave(uint32_t,void*,uint64_t);
    static NativeLleHeld& held(uint32_t base) { return native_lle_held[(base>>16 ^ base>>20)%16]; }
public:
    __attribute__((always_inline)) explicit NativeLleExecution(uint32_t image) : process(ppu_host.process),base(image) {
        auto& h=held(image);
        if (__builtin_expect(h.depth && h.base==image && h.process==process &&
            h.generation==native_lle_generation.load(std::memory_order_acquire),1)) { ++h.depth; resident=h.resident; }
        else resident=enter(image);
    }
    __attribute__((always_inline)) ~NativeLleExecution() {
        auto& h=held(base);
        if (__builtin_expect(h.depth>1 && h.resident==resident && process==ppu_host.process,1)) --h.depth;
        else leave(base,resident,process);
    }
    NativeLleExecution(const NativeLleExecution&) = delete;
    NativeLleExecution& operator=(const NativeLleExecution&) = delete;
};
extern "C" int ps3_native_lle_load(const NativeLleModule*);
extern "C" int ps3_native_lle_dispatch(uint32_t, ppu_context*);
extern "C" int ps3_native_lle_owns(uint32_t);
extern "C" int ps3_native_lle_library(const char*);
extern "C" int ps3_native_lle_ready(const char*);
extern "C" int ps3_native_lle_named(const char*);
extern "C" const char* ps3_native_sysmodule_library(uint16_t);
extern "C" int ps3_native_lle_start(const char*, ppu_context*);
extern "C" int ps3_native_lle_defer_start(const char*);
extern "C" void ps3_native_lle_start_all(ppu_context*);
extern "C" int ps3_native_lle_process_boot(ppu_context*, uint32_t, uint32_t, uint32_t, uint32_t);
extern "C" void ps3_native_lle_crt_target(ppu_context*, uint32_t);
extern "C" const NativeLleModule* ps3_native_firmware_extra(size_t);
extern "C" void ps3_native_call_opd(ppu_context*, uint32_t);
extern "C" const NativeLleModule* ps3_native_firmware_definition(void);

struct NativePrxIdentity {
    const NativeLleModule* module;
    const char* filename;
    bool lifecycle_supported;
    uint32_t exports_begin = 0, exports_end = 0;
    const char* guest_path = nullptr;
    uint32_t memory_bytes = 0;
    uint32_t stop_opd = 0;
    uint16_t attributes = 0;
    uint32_t imports_begin = 0, imports_end = 0; // Zero: the import table was not verified.
};
extern "C" const NativePrxIdentity* ps3_native_firmware_identity(const NativeLleModule*);
extern "C" int ps3_native_prx_prepare(const NativePrxIdentity*);
extern "C" int64_t ps3_native_prx_load(ppu_context*);
extern "C" int64_t ps3_native_prx_get_module_id_by_name(ppu_context*);
extern "C" int64_t ps3_native_prx_load_on_container(ppu_context*);
extern "C" void ps3_native_prx_import(const char*, uint16_t, uint32_t, ppu_context*);
extern "C" int64_t ps3_native_prx_start(ppu_context*);
extern "C" int64_t ps3_native_prx_stop(ppu_context*);
extern "C" int64_t ps3_native_prx_unload(ppu_context*);

extern "C" int64_t ps3_native_prx_load_list(ppu_context*);
