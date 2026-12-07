#pragma once
#include <cstdint>

// Process-local native callbacks, published through the existing Config service.
void ps3_native_sysutil_resources_install(uint32_t table, uint32_t scratch);
int32_t ps3_native_sysutil_resources_retire();
