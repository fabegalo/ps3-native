#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_resources.h"
#include "guest_process.h"
#define PPU_CONTEXT_H
#include "sys_memory.h"
#include "ps3emu/error_codes.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>

extern "C" void lv2_init_syscalls();
static unsigned revoke_count;
static void revoke(ppu_context*) { ++revoke_count; }
static int scope_contract(guest_process_id provider) {
    constexpr uint64_t key=UINT64_C(0x8000000000001030);
    const auto foreign=guest_process_create();
    const guest_process_id processes[]={foreign,provider};
    uint32_t queues[2]{},configs[2]{},listeners[2]{};
    ppu_context c{};
    auto call=[&](uint32_t n,uint64_t a=0,uint64_t b=0,uint64_t d=0,uint64_t e=0) {
        c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
        lv2_syscall(&c);return uint32_t(c.gpr[3]);
    };
    for(unsigned i=0;i<2;++i) {
        if(!processes[i] || !guest_process_bind(processes[i]) ||
           (!i && !guest_process_map_private(0x10000,0x20000))) return 21;
        vm_write32(0x20510,1);vm_write32(0x20514,1);
        if(call(128,0x20500,0x20510,0,8) || call(516,vm_read32(0x20500),0x20504)) return 22;
        queues[i]=vm_read32(0x20500);configs[i]=vm_read32(0x20504);
        c.gpr[7]=0;c.gpr[8]=1;c.gpr[9]=0x20508;
        if(call(519,configs[i],key,1,0)) return 23;
        listeners[i]=vm_read32(0x20508);
        if(!i) {
            if(!guest_process_bind(provider)) return 24;
            ps3_native_sysutil_resources_install(0x20200,0x202F0);
        }
    }
    if(call(131,queues[1],0x20600,1,0x2050C) || vm_read32(0x2050C)!=1) return 25;
    const auto event=uint32_t(vm_read64(0x20610));
    if(call(518,configs[1],event,0x20700,92) || vm_read32(0x20700)!=listeners[1] ||
       vm_read64(0x20708)!=key || vm_read32(0x20720)!=52) return 26;
    for(unsigned i=0;i<13;++i) if(vm_read32(0x20728+i*4)!=(i<7 ? 0x20200+i*8 : 0)) return 27;
    if(!guest_process_bind(foreign) || call(131,queues[0],0x20600,1,0x2050C) || vm_read32(0x2050C)) return 28;
    if(!guest_process_bind(provider) || ps3_native_sysutil_resources_retire() ||
       call(131,queues[1],0x20600,1,0x2050C) || vm_read32(0x2050C)!=1) return 29;
    if(call(518,configs[1],uint32_t(vm_read64(0x20610)),0x20700,24) || vm_read32(0x20704)) return 30;
    for(unsigned i=0;i<2;++i) {
        if(!guest_process_bind(processes[i]) || call(520,configs[i],listeners[i]) ||
           call(517,configs[i]) || call(129,queues[i]) || !guest_process_bind(0) ||
           (i && !sys_memory_release_process(provider)) || !guest_process_destroy(processes[i])) return 31;
    }
    vm_shutdown();puts("Config resource pointers: original 52-byte BE payload, late local subscriber, no foreign pointer delivery and real removal event");return 0;
}
int native_resource_contracts(const char* mode) {
    if(vm_init()) return 1;
    lv2_init_syscalls();
    const auto process=guest_process_create();
    if(!process || !guest_process_bind(process) || !sys_memory_bind_process(0,UINT32_MAX) ||
       !guest_process_map_private(0x10000,0x20000)) return 2;
    for(unsigned i=0;i<7;++i) {
        vm_write32(0x10200+i*4,0x4E800020);
        vm_write32(0x20200+i*8,0x10200+i*4);vm_write32(0x20204+i*8,0x20000);
    }
    if(!guest_process_register_function(0x11000,revoke)) return 3;
    vm_write32(0x20300,0x11000);vm_write32(0x20304,0x20000);
    if(!strcmp(mode,"scope")) return scope_contract(process);
    ps3_native_sysutil_resources_install(0x20200,0x202F0);
    const auto acquire=guest_process_lookup_function(0x10200),query=guest_process_lookup_function(0x10210),barrier=guest_process_lookup_function(0x10208);
    if(!acquire || !query || !barrier) return 4;
    ppu_context ctx{};ctx.gpr[1]=0x2F000;
    auto free_bytes=[&] {
        ppu_context c{};c.gpr[3]=0x20400;
        if(sys_memory_get_user_memory_size(&c)) return 0u;
        return vm_read32(0x20404);
    };
    const auto before=free_bytes();
    if(!strcmp(mode,"no_reservation")) { ctx.gpr[3]=4;query(&ctx);return 5; }
    ctx.gpr[3]=2;ctx.gpr[4]=8;ctx.gpr[6]=0x20300;
    if(!strcmp(mode,"bad_opd")) ctx.gpr[6]=0x30001;
    if(!strcmp(mode,"bad_code")) vm_write32(0x20300,0x11004);
    if(!strcmp(mode,"unsupported")) ctx.gpr[4]=4;
    if(!strcmp(mode,"oom")) {
        uint32_t token=0;
        if(before<2*1024*1024 || sys_memory_charge_image(0,before-1024*1024,&token)) return 6;
    }
    if(!strcmp(mode,"cross_process")) {
        const auto other=guest_process_create();if(!other || !guest_process_bind(other)) return 7;
    }
    acquire(&ctx);
    if(ctx.gpr[3] || revoke_count || before-free_bytes()!=3*1024*1024) return 8;
    ctx.gpr[3]=4;query(&ctx);const auto container=uint32_t(ctx.gpr[3]);
    if(!container || container==UINT32_MAX) return 9;
    ctx.gpr[3]=2;barrier(&ctx);
    if(ctx.gpr[3] || before-free_bytes()!=3*1024*1024) return 17;
    if(!strcmp(mode,"overlap")) { ctx.gpr[3]=2;acquire(&ctx);return 10; }
    if(!strcmp(mode,"release_unknown")) { guest_process_lookup_function(0x10204)(&ctx);return 11; }
    uint32_t image=0;
    if(sys_memory_charge_image(container,0x10000,&image) ||
       ps3_native_sysutil_resources_retire()!=int32_t(CELL_EBUSY)) return 12;
    if(!strcmp(mode,"not_empty")) { ctx.gpr[3]=2;barrier(&ctx);return 18; }
    ctx.gpr[3]=4;query(&ctx);if(uint32_t(ctx.gpr[3])!=container) return 13;
    sys_memory_release_image(image);
    if(ps3_native_sysutil_resources_retire() || free_bytes()!=before || revoke_count) return 14;
    if(!strcmp(mode,"retired")) { ctx.gpr[3]=4;query(&ctx);return 15; }
    if(!guest_process_bind(0) || !sys_memory_release_process(process) || !guest_process_destroy(process)) return 16;
    vm_shutdown();puts("Sysutil resource grant uses the existing LV2 budget; no false revoke, live-memory retirement, quota restoration and process ownership verified");
    return 0;
}

int native_mapper_container_contracts() {
    if(vm_init()) return 1;
    lv2_init_syscalls();
    const auto producer=guest_process_create(),consumer=guest_process_create();
    ppu_context c{};
    auto call=[&](uint32_t n,uint64_t a=0,uint64_t b=0,uint64_t d=0,uint64_t e=0,uint64_t f=0) {
        c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;c.gpr[7]=f;
        lv2_syscall(&c);return uint32_t(c.gpr[3]);
    };
    for(auto process:{producer,consumer})
        if(!process || !guest_process_bind(process) || !sys_memory_bind_process(0,UINT32_MAX) ||
           !guest_process_map_private(0x10000,0x20000)) return 2;
    if(call(497,UINT64_MAX,0,0,0)!=uint32_t(CELL_EFAULT)) return 16;
    if(!guest_process_bind(producer) || call(352,0x20400)) return 3;
    const auto before=vm_read32(0x20404);
    if(call(324,0x20408,0x300000)) return 4;
    const auto container=vm_read32(0x20408);
    constexpr uint64_t key=UINT64_C(0x80004F574E434F4E);
    if(call(362,key,0,container,0x200,0x20410)!=uint32_t(CELL_EALIGN) ||
       call(362,key,0x10001,container,0x200,0x20410)!=uint32_t(CELL_EALIGN) ||
       call(362,key,0x10000,container,0x600,0x20410)!=uint32_t(CELL_EINVAL) ||
       call(362,key,0x10000,container,0xC200,0x20410)!=uint32_t(CELL_EINVAL) ||
       call(362,key,0x10000,0,0x200,0x20410)!=uint32_t(CELL_ESRCH) ||
       call(362,key,0x10000,container+0x100,0x200,0x20410)!=uint32_t(CELL_ESRCH) ||
       call(362,key,0x10000,container,0x200,UINT64_C(0x100020410))!=uint32_t(CELL_EFAULT) ||
       call(362,key,0x400000,container,0x200,0x20410)!=uint32_t(CELL_ENOMEM)) return 5;
    if(call(343,0x20420,container) || vm_read32(0x20424)!=0x300000 ||
       call(362,key,0xC0000,container,0x200,0x20410)) return 6;
    const auto object=vm_read32(0x20410);
    if(call(343,0x20420,container) || vm_read32(0x20424)!=0x240000 ||
       call(352,0x20400) || vm_read32(0x20404)!=before-0x300000 ||
       call(362,key,0xC0000,container,0x200,0x20410)!=uint32_t(CELL_EEXIST) ||
       call(325,container)!=uint32_t(CELL_EBUSY)) return 7;
    if(call(330,0x10000000,0,0,0x20418)) return 8;
    const auto reservation=vm_read32(0x20418);
    if(call(337,reservation,object,0x40000,0x2041C)) return 9;
    const auto source=vm_read32(0x2041C);vm_write32(source+4,0x12345678);
    if(call(329,object)!=uint32_t(CELL_EBUSY) || !guest_process_bind(consumer) ||
       call(332,key,0xC0000,0x200,0x20410)) return 10;
    const auto imported=vm_read32(0x20410);
    if(call(330,0x10000000,0,0,0x20418) ||
       call(337,vm_read32(0x20418),imported,0x40000,0x2041C)) return 11;
    const auto view=vm_read32(0x2041C);
    if(vm_read32(view+4)!=0x12345678) return 12;
    vm_write32(view+8,0xABCDEF01);
    if(!guest_process_bind(producer) || vm_read32(source+8)!=0xABCDEF01 ||
       call(335,source,0x20410) || vm_read32(0x20410)!=object || call(329,object) ||
       call(343,0x20420,container) || vm_read32(0x20424)!=0x240000 ||
       call(325,container)!=uint32_t(CELL_EBUSY)) return 13;
    if(!guest_process_bind(consumer) || call(335,view,0x20410) ||
       vm_read32(0x20410)!=imported || call(329,imported)) return 14;
    // Container IDs are global in retail 0x270770; accounting survives creator close.
    if(call(343,0x20420,container) || vm_read32(0x20424)!=0x300000 ||
       !guest_process_bind(producer) || call(331,reservation) || call(325,container) ||
       call(352,0x20400) || vm_read32(0x20404)!=before) return 15;
    vm_shutdown();puts("Container-backed named memory: real shared views, exact ledger debit, negative inputs, busy lifetime and last-close restoration");return 0;
}
