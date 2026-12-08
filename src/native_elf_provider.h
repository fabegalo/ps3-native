#pragma once
#include "native_lle.h"

struct NativeLleRange { uint32_t address, size; };
struct NativeLleElfProvider {
    const char* original_sha256;
    const NativeLleDataExport* data_exports;
    size_t data_export_count;
    const NativeLleRange* ranges;
    size_t range_count;
};
extern "C" int ps3_native_lle_admit_initialized_elf(const NativeLleElfProvider*);
