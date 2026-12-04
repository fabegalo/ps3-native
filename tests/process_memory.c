#include "ppu_memory.h"

uint32_t process_inline_read32(uint32_t address) { return vm_read32(address); }
void process_inline_write32(uint32_t address, uint32_t value) { vm_write32(address,value); }
void* process_inline_pointer(uint32_t address) { return GUEST_PTR(address,void*); }
