#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "guest_process.h"
#define PPU_CONTEXT_H
#include "sys_ppu_thread.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
extern "C" {
uint8_t* vm_base=nullptr;
void lv2_init_syscalls();
uint32_t ppu_load_elf(const char*);
int ppu_run(uint32_t,uint32_t);
uint32_t ppu_thread_allocate_main_stack(uint32_t);
void ppu_register_function(uint64_t,void(*)(ppu_context*));
}
void ui_boot_func_00800000(ppu_context*);
void ui_crt_func_00010230(ppu_context*);
void ui_crt_func_00010338(ppu_context*);
static unsigned calls[6]{};
static const char* mode;
static void check(bool okay) { if(!okay) std::abort(); }
void ui_crt_func_005FBE60(ppu_context*) { check(vm_read32(0x8100C0)==0);++calls[0]; }
void ui_crt_func_00010200(ppu_context*) { check(vm_read32(0x8100C0)==0);++calls[1]; }
void ui_crt_func_00800000(ppu_context* c) { ui_boot_func_00800000(c); }
void ui_boot_func_005151E4(ppu_context* c) {
    const u32 expected[]={0x6D5FC8,0x6D5FD0,0x6D5FF0,0x66AE18,0x6DDCA0,0x6DDC70,0x6DDC98,0};
    check(c->gpr[3]==0x810200 && calls[0]==1 && calls[1]==1 && !calls[2] &&
        vm_read32(0x8100C0)==3);++calls[5];
    for(unsigned i=0;i<8;++i) check(vm_read32(0x810200+i*4)==expected[i]);
    for(unsigned i=0;i<3;++i) vm_write32(0x73F458+i*4,
        !std::strcmp(mode,"bad_allocator") && i==1?0:expected[i]);
    c->gpr[3]=!std::strcmp(mode,"dependency_failed")?1:0;
}
void ui_boot_func_00354C84(ppu_context* c) {
    check(calls[5]==1 && c->gpr[3]==0x810100 && vm_read32(0x8100C0)==3);++calls[2];vm_write32(0x810100,0x12345678);
}
void ui_boot_func_005FBE3C(ppu_context* c) { check(c->gpr[3]==64);++calls[3];c->gpr[3]=!std::strcmp(mode,"no_memory")?0:0x6C0800; }
void ui_boot_func_00357254(ppu_context* c) {
    check(c->gpr[3]==0x6C0800 && c->gpr[4]==0x810100 && vm_read32(0x810100)==0xA0000 &&
        vm_read32(0x810104)==0x100000 && vm_read32(0x810108)==0xA0000 &&
        vm_read32(0x81010C)==2 && vm_read32(0x810138)==0x50000);++calls[4];
    if(std::strcmp(mode,"bad_application")) vm_write32(0x73191C,uint32_t(c->gpr[3]));
}
int main(int argc,char** argv) {
    if(argc!=3 || vm_init() || vm_commit(0x730000,0x10000)) return 1;
    mode=argv[2];vm_write32(0x73191C,0xBADF00D);lv2_init_syscalls();
    const auto process=guest_process_create();
    if(!process || !guest_process_bind(process)) return 2;
    const auto entry=ppu_load_elf(argv[1]);if(!entry) return 3;
    ppu_register_function(0x800000,ui_boot_func_00800000);
    ppu_register_function(0x10230,ui_crt_func_00010230);
    ppu_register_function(0x10338,ui_crt_func_00010338);
    const auto stack=ppu_thread_allocate_main_stack(0x100000);
    if(!stack || ppu_run(entry,stack)) return 4;
    const auto main=ppu_thread_register_main();
    if(!main || g_ppu_threads[main-1].state!=PPU_THREAD_STATE_FINISHED) return 5;
    const bool okay=!std::strcmp(mode,"okay");
    const bool dependency_failed=!std::strcmp(mode,"dependency_failed") || !std::strcmp(mode,"bad_allocator");
    if(bool(g_ppu_threads[main-1].exit_status)==okay || calls[0]!=1 || calls[1]!=1 || calls[5]!=1 ||
       calls[2]!=unsigned(!dependency_failed) || calls[3]!=unsigned(!dependency_failed) ||
       calls[4]!=unsigned(!dependency_failed && std::strcmp(mode,"no_memory")!=0) ||
       vm_read32(0x8100C0)!=(calls[4]?4u:3u)) return 6;
    if(!ppu_thread_unregister_main(main) || !guest_process_bind(0) || vm_read32(0x73191C)!=0xBADF00D || !guest_process_destroy(process)) return 7;
    puts("UI bootstrap: isolated original addresses, argument ABI, pending state and failure exits verified with own fixtures");return 0;
}
