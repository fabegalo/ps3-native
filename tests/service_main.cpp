#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_lle.h"
#include "guest_process.h"
#define PPU_CONTEXT_H
#include "sys_ppu_thread.h"
#include "sys_memory.h"
#include "sys_timer.h"
#include "cellGcmSys.h"
#include "ps3emu/guest_call.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

extern "C" {
uint8_t* vm_base=nullptr;
void lv2_init_syscalls(void);
uint32_t ppu_load_elf(const char*);
uint32_t ppu_load_elf_memory(const void*,uint32_t);
int ppu_run(uint32_t,uint32_t);
int ppu_process_set_boot_path(const char*);
int ppu_process_set_control(const void*,uint32_t);
void ppu_process_set_authority(uint64_t);
void ppu_register_function(uint64_t,void(*)(ppu_context*));
void lv2_syscall(ppu_context*);
uint32_t ppu_thread_allocate_main_stack(uint32_t);
}
void audio_boot_func_00010000(ppu_context*);
void audio_boot_func_00010100(ppu_context*);
static bool failure=false,nonresident=false;
static unsigned graphics_pumps=0;
extern "C" ps3_guest_caller_fn g_ps3_guest_caller;
extern "C" void ppu_gcm_pump(void);
static void graphics_callback(uint32_t opd,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t) {
    if(guest_process_current() || opd!=0x37000) std::abort();
    ++graphics_pumps;
}
static void start(ppu_context* ctx) {
    NativeLleExecution execution(0x09000000);
    if(ctx->gpr[2]!=0x09000800 || ctx->gpr[3] || ctx->gpr[4]) std::abort();
    ctx->gpr[11]=141;ctx->gpr[3]=0;lv2_syscall(ctx);
    if(ctx->gpr[3] || graphics_pumps) std::abort();
    ctx->gpr[11]=147;lv2_syscall(ctx);if(ctx->gpr[3]!=PS3_TIMEBASE_FREQ) std::abort();
    vm_write32(0x09000038,0xA5A5A5A5);
    ctx->gpr[11]=30;ctx->gpr[3]=0x09000038;lv2_syscall(ctx);
    if(uint32_t(ctx->gpr[3])!=uint32_t(CELL_ENOENT) || vm_read32(0x09000038)!=0xA5A5A5A5) std::abort();
    ctx->gpr[11]=871;ctx->gpr[3]=1;ctx->gpr[4]=guest_process_pid();ctx->gpr[5]=0x09000038;
    lv2_syscall(ctx);if(ctx->gpr[3] || vm_read64(0x09000038)!=0x1122334455667788ull) std::abort();
    vm_write64(0x09000100,0x30);vm_write64(0x09000108,1);
    const char name[]="ownServiceResident";
    for(unsigned i=0;i<sizeof name;++i) vm_write8(0x09000180+i,name[i]);
    ctx->gpr[11]=484;ctx->gpr[3]=0x09000180;ctx->gpr[4]=0x09000100;lv2_syscall(ctx);
    if(ctx->gpr[3]) std::abort();
    ctx->gpr[11]=486;ctx->gpr[3]=0x09000300;lv2_syscall(ctx);
    if(ctx->gpr[3]) std::abort();
    ctx->gpr[11]=348;ctx->gpr[3]=0x10000;ctx->gpr[4]=0x200;ctx->gpr[5]=0x09000034;
    lv2_syscall(ctx);if(ctx->gpr[3]) std::abort();
    const auto allocation=vm_read32(0x09000034);
    vm_write32(allocation,0x12345678);
    ctx->gpr[11]=349;ctx->gpr[3]=allocation;lv2_syscall(ctx);
    if(ctx->gpr[3] || guest_process_range_backed(allocation,4)) std::abort();
    vm_write32(0x09000030,vm_read32(0x09000030)+1);
    ctx->gpr[3]=failure ? uint64_t(int64_t(-7)) : nonresident ? 1 : 0;
}
int main(int argc,char** argv) {
    if(argc<2 || vm_init() || vm_commit(0x30000,0x10000)) return 1;
    failure=argc==3 && !std::strcmp(argv[2],"failure");
    nonresident=argc==3 && (!std::strcmp(argv[2],"nonresident") || !std::strcmp(argv[2],"unloaded_call"));
    lv2_init_syscalls();
    vm_write32(0x37000,0x12340);vm_write32(0x37004,0);
    g_ps3_guest_caller=graphics_callback;
    cellGcmSetVBlankHandler((CellGcmVBlankHandler)(uintptr_t)0x37000);
    cellGcmTickVBlank();
    const auto process=guest_process_create();
    if(!process || !guest_process_bind(process) || !sys_memory_bind_process(0,UINT32_MAX)) return 2;
    std::ifstream file(argv[1],std::ios::binary);
    const std::vector<char> image_file{std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
    const auto entry=ppu_load_elf_memory(image_file.data(),uint32_t(image_file.size()));
    if(!entry || !ppu_process_set_boot_path("/native/tests/service")) return 3;
    const uint8_t control[32]={0x40};
    if(!ppu_process_set_control(control,sizeof control)) return 3;
    ppu_process_set_authority(0x1122334455667788ull);
    uint8_t image[4096]{};
    auto put=[&](u32 offset,u32 value) { for(unsigned i=0;i<4;++i) image[offset+i]=u8(value>>(24-i*8)); };
    put(0,0x09000040);put(4,0x09000800);
    image[0x300]=0x1C;image[0x303]=1;image[0x305]=1;image[0x307]=1;
    put(0x310,0x09000340);put(0x314,0x09000360);put(0x318,0x09000364);
    std::memcpy(image+0x340,"ownLib",7);put(0x360,0xD00DC001);put(0x364,0x09000000);
    const NativeLleFunction functions[]={{0x09000040,start}};
    const NativeLleExport exports[]={{0xD00DC001,0x09000000}};
    NativeLleModule module{"ownPrx","ownLib",0x09000000,sizeof image,image,functions,1,exports,1,0x09000000};
    module.execution_tracked=true;
    const NativePrxIdentity identity{&module,"own.sprx",true,0x09000300,0x0900031C,
        "/dev_flash/sys/external/own.sprx",0x10000};
    if(!ps3_native_prx_prepare(&identity) || ps3_native_lle_ready("ownLib")) return 4;
    ppu_register_function(0x10000,audio_boot_func_00010000);
    ppu_register_function(0x10100,audio_boot_func_00010100);
    const auto top=ppu_thread_allocate_main_stack(0x100000);
    if(!top || ppu_run(entry,top)) return 5;
    const auto main=ppu_thread_register_main();
    if(nonresident) {
        if(ps3_native_lle_ready("ownLib") || guest_process_range_backed(0x09000000,4096)) return 7;
        if(!std::strcmp(argv[2],"unloaded_call")) { ppu_context ctx{};start(&ctx);return 8; }
    } else if(!ps3_native_lle_ready("ownLib") || vm_read32(0x09000030)!=1) return 6;
    if(g_ppu_threads[main-1].state!=PPU_THREAD_STATE_FINISHED || g_ppu_threads[main-1].exit_status!=uint64_t(nonresident) ||
       !ppu_thread_unregister_main(main) || !guest_process_bind(0) || !guest_process_destroy(process)) return 6;
    ppu_gcm_pump();if(graphics_pumps!=1) return 9;
    cellGcmSetVBlankHandler(nullptr);
    puts("Own AOT service bootstrap: real LV2 load/start phases, initializer ABI, result, residency and main-thread exit");return 0;
}
