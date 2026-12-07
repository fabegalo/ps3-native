#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "guest_process.h"
#include "vm.h"
#include "ps3emu/error_codes.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>

extern "C" void lv2_init_syscalls();
extern "C" int ppu_process_set_control(const void*,uint32_t);
extern "C" uint32_t sys_event_queue_create_direct(uint64_t,int32_t);
extern "C" uint64_t sys_event_queue_generation(uint32_t);
extern "C" uint32_t g_ppu_main_stack_addr,g_ppu_main_stack_size;

int native_bluetooth_settings_contract(const char* mode) {
    if(vm_init() || vm_commit(0x30000,0x10000))return 1;
    g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
    lv2_init_syscalls();uint8_t control[32]{};control[0]=0x40;
    if(!ppu_process_set_control(control,sizeof control))return 2;
    ppu_context c{};
    auto call=[&](uint32_t n,uint64_t a=0,uint64_t b=0,uint64_t d=0,uint64_t e=0) {
        c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
        lv2_syscall(&c);return uint32_t(c.gpr[3]);
    };
    if(!strcmp(mode,"unconfigured")) {call(635,0,0x31000);return 3;}
    if(!strcmp(mode,"unknown")) {call(635,2,0x31000);return 4;}
    if(strcmp(mode,"normal"))return 5;
    control[0]=0x3F;memset(control+1,0xFF,7);
    if(!ppu_process_set_control(control,sizeof control) || call(635,0,UINT64_MAX)!=uint32_t(CELL_ENOSYS))return 6;
    memset(control,0,sizeof control);control[0]=0x40;
    if(!ppu_process_set_control(control,sizeof control) || call(635,29)!=uint32_t(CELL_ENOSYS))return 7;
    if(call(635,0)!=0x80010037u || call(635,0,UINT64_MAX)!=uint32_t(CELL_EFAULT) ||
       call(635,0,0x3FFFC)!=uint32_t(CELL_EFAULT) || call(635,1)!=uint32_t(CELL_ESRCH))return 8;
    auto request=[&](uint32_t queue,uint64_t output=0x31040) {
        vm_write32(0x31000,queue);vm_write32(0x31004,0xDEADBEEF);vm_write64(0x31008,output);
    };
    request(0);if(call(635,0,0x31000)!=uint32_t(CELL_ESRCH))return 9;
    const auto queue=sys_event_queue_create_direct(0,4);if(!queue)return 10;
    memset(guest_process_base()+0x31038,0xA5,24);request(queue);
    if(call(635,UINT64_C(0x100000000),0x31000))return 11;
    const auto first=vm_read64(0x31040);if(!first || uint32_t(first))return 12;
    for(unsigned i=0;i<24;++i)if((i<8 || i>=16) && vm_read8(0x31038+i)!=0xA5)return 13;
    memset(guest_process_base()+0x31200,0xA5,32);
    if(call(131,queue,0x31200,1,0x31300) || vm_read32(0x31300))return 14;
    for(unsigned i=0;i<32;++i)if(vm_read8(0x31200+i)!=0xA5)return 15;
    request(0);if(call(635,0,0x31000)!=uint32_t(CELL_EBUSY) || vm_read64(0x31040)!=first)return 16;
    if(call(635,1,UINT64_MAX) || call(635,1)!=uint32_t(CELL_ESRCH))return 17;
    request(queue,UINT64_MAX);
    if(call(635,0,0x31000)!=uint32_t(CELL_EFAULT))return 18;
    request(queue);
    if(call(635,0,0x31000)!=uint32_t(CELL_EBUSY) || call(635,1) || call(635,0,0x31000))return 19;
    const auto root_cookie=vm_read64(0x31040);if(root_cookie==first)return 20;
    const auto child=guest_process_create();
    if(!child || !guest_process_bind(child) || !guest_process_map_private(0x30000,0x10000) ||
       !ppu_process_set_control(control,sizeof control) || call(635,1)!=uint32_t(CELL_ESRCH))return 21;
    request(queue);
    if(call(635,0,0x31000)!=uint32_t(CELL_ESRCH))return 30;
    const auto child_queue=sys_event_queue_create_direct(0,4);request(child_queue);
    if(!child_queue || call(635,0,0x31000) || vm_read64(0x31040)==root_cookie)return 22;
    const auto third=guest_process_create();
    if(!third || !guest_process_bind(third) || !guest_process_map_private(0x30000,0x10000) ||
       !ppu_process_set_control(control,sizeof control))return 23;
    request(0);
    if(call(635,0,0x31000)!=uint32_t(CELL_ENOSPC) || !guest_process_bind(0) ||
       !guest_process_destroy(third) || vm_read64(0x31040)!=root_cookie || guest_process_destroy(child))return 24;
    if(!guest_process_bind(child) || call(635,1) || call(129,child_queue) ||
       !guest_process_bind(0) || !guest_process_destroy(child) || call(635,1))return 25;
    request(queue);if(call(635,0,0x31000))return 26;
    const auto generation=sys_event_queue_generation(queue);
    if(call(129,queue))return 27;
    const auto replacement=sys_event_queue_create_direct(0,4);
    if(replacement!=queue || sys_event_queue_generation(replacement)==generation || call(635,1))return 28;
    if(call(131,replacement,0x31200,1,0x31300) || vm_read32(0x31300) || call(129,replacement))return 29;
    vm_shutdown();puts("Bluetooth settings: live queue bindings, two slots, ownership, copyout failure lifecycle, no synthetic events and generation-safe cleanup");return 0;
}
