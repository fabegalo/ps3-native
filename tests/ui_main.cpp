#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "guest_process.h"
#define PPU_CONTEXT_H
#include "sys_ppu_thread.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef UI_SHARED_SERVICE
#include "native_lle.h"
#include "sys_semaphore.h"
#include <thread>
#include <atomic>
#include <chrono>
extern "C" int ppu_process_set_control(const void*,uint32_t);
void audio_boot_func_00820000(ppu_context*);
void audio_boot_func_00820400(ppu_context*);
void ui_process_entry(ppu_context*);
static std::atomic<uint32_t> shared_gate{0};
static uint64_t service_tls=0,service_tid=0;
static guest_process_id service_process=0;
#endif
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
#define check(okay) do { if(!(okay)) { std::fprintf(stderr,"Own service contract failed at line %u\n",unsigned(__LINE__)); std::fflush(stderr); std::abort(); } } while(0)
void ui_crt_func_005FBE60(ppu_context* c) {
#ifdef UI_SHARED_SERVICE
    check(c->gpr[7]==c->thread_id && c->gpr[8]==0x6C0080 && c->gpr[9]==8 && c->gpr[10]==396);
#endif
    check(vm_read32(0x8100C0)==0);++calls[0];
}
void ui_crt_func_00010200(ppu_context*) { check(vm_read32(0x8100C0)==0);++calls[1]; }
void ui_crt_func_00800000(ppu_context* c) { ui_boot_func_00800000(c); }
#ifdef UI_SHARED_SERVICE
static void shared_crt_entry(ppu_context* c) {
    c->gpr[7]=0x8214910;c->gpr[8]=0x6C0000;c->gpr[9]=0;c->gpr[10]=0;
    if(!strcmp(mode,"unadapted_entry"))ui_crt_func_00010230(c);
    else ui_process_entry(c);
}
void ui_crt_func_00820000(ppu_context* c) { audio_boot_func_00820000(c); }
void audio_boot_func_00820820(ppu_context* c) {
    check(guest_process_current()==service_process && ps3_native_lle_ready("ownLib") &&
          calls[0]==1 && calls[1]==1 && !calls[2] && !calls[5] && vm_read32(0x8100C0)==0 &&
          vm_read32(0x9000030)==1 && c->gpr[3] && c->gpr[13]);
    service_tls=c->gpr[13];service_tid=c->thread_id;
    shared_gate.store(uint32_t(c->gpr[3]),std::memory_order_release);
}
void audio_boot_func_00820824(ppu_context* c) {
    check(guest_process_current()==service_process && c->gpr[13]==service_tls && c->thread_id==service_tid);
    if(!strcmp(mode,"cancel")) {c->gpr[3]=0;return;}
    ps3_native_call_opd(c,0x810000);std::abort();
}
static void original_service_start(ppu_context* c) {
    NativeLleExecution execution(0x9000000);
    check(c->gpr[2]==0x9000800 && !c->gpr[3] && !c->gpr[4] && calls[0]==1 && calls[1]==1);
    vm_write32(0x9000030,vm_read32(0x9000030)+1);c->gpr[3]=0;
}
static void prepare_shared_service() {
    uint8_t control[32]={0x40};check(ppu_process_set_control(control,sizeof control));
    static uint8_t image[4096]{};
    auto put=[](u32 o,u32 v){for(unsigned i=0;i<4;++i)image[o+i]=u8(v>>(24-i*8));};
    put(0,0x9000040);put(4,0x9000800);
    image[0x300]=0x1C;image[0x303]=1;image[0x305]=1;image[0x307]=1;
    put(0x310,0x9000340);put(0x314,0x9000360);put(0x318,0x9000364);
    memcpy(image+0x340,"ownLib",7);put(0x360,0xD00DC001);put(0x364,0x9000000);
    static const NativeLleFunction functions[]={{0x9000040,original_service_start}};
    static const NativeLleExport exports[]={{0xD00DC001,0x9000000}};
    static NativeLleModule module{"ownPrx","ownLib",0x9000000,sizeof image,image,functions,1,exports,1,0x9000000};
    module.execution_tracked=true;
    static const NativePrxIdentity identity{&module,"own.sprx",true,0x9000300,0x900031C,
        "/dev_flash/sys/external/own.sprx",0x10000};
    check(ps3_native_prx_prepare(&identity));
    ppu_register_function(0x820000,audio_boot_func_00820000);
    ppu_register_function(0x820400,audio_boot_func_00820400);
}
#endif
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
#ifdef UI_SHARED_SERVICE
    service_process=process;
    if(!process)return 2;
    int worker_result=-1;
    std::thread worker([&] {
#endif
    if(!process || !guest_process_bind(process)) return 2;
    const auto entry=ppu_load_elf(argv[1]);if(!entry) return 3;
    ppu_register_function(0x800000,ui_boot_func_00800000);
#ifdef UI_SHARED_SERVICE
    ppu_register_function(0x10230,shared_crt_entry);
#else
    ppu_register_function(0x10230,ui_crt_func_00010230);
#endif
    ppu_register_function(0x10338,ui_crt_func_00010338);
#ifdef UI_SHARED_SERVICE
    prepare_shared_service();
#endif
    const auto stack=ppu_thread_allocate_main_stack(0x100000);
    if(!stack || ppu_run(entry,stack)) return 4;
    const auto main=ppu_thread_register_main();
    if(!main || g_ppu_threads[main-1].state!=PPU_THREAD_STATE_FINISHED) return 5;
    const bool okay=!std::strcmp(mode,"okay");
    const bool dependency_failed=!std::strcmp(mode,"dependency_failed") || !std::strcmp(mode,"bad_allocator");
#ifdef UI_SHARED_SERVICE
    if(!strcmp(mode,"cancel")) {
        check(!g_ppu_threads[main-1].exit_status && calls[0]==1 && calls[1]==1 && !calls[5] &&
              !vm_read32(0x8100C0) && ps3_native_lle_ready("ownLib"));
    } else
#endif
    if(bool(g_ppu_threads[main-1].exit_status)==okay || calls[0]!=1 || calls[1]!=1 || calls[5]!=1 ||
       calls[2]!=unsigned(!dependency_failed) || calls[3]!=unsigned(!dependency_failed) ||
       calls[4]!=unsigned(!dependency_failed && std::strcmp(mode,"no_memory")!=0) ||
       vm_read32(0x8100C0)!=(calls[4]?4u:3u)) return 6;
    if(!ppu_thread_unregister_main(main) || !guest_process_bind(0)) return 7;
#ifdef UI_SHARED_SERVICE
    worker_result=0;
    return 0;
    });
    const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    while(!shared_gate.load(std::memory_order_acquire) && std::chrono::steady_clock::now()<until)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    ppu_context post{};post.gpr[3]=shared_gate.load();post.gpr[4]=1;
    check(post.gpr[3] && uint32_t(sys_semaphore_post(&post))==0x80010005u &&
          vm_read32(0x73191C)==0xBADF00D && !calls[5]);
    check(guest_process_bind(process) && !sys_semaphore_post(&post) && guest_process_bind(0));
    worker.join();
    check(worker_result==0);
#endif
    if(vm_read32(0x73191C)!=0xBADF00D || !guest_process_destroy(process)) return 7;
    puts("UI bootstrap: isolated original addresses, argument ABI, pending state and failure exits verified with own fixtures");return 0;
}
