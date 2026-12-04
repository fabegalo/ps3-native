#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_ui.h"
#include "guest_process.h"
#define PPU_CONTEXT_H
#include "sys_ppu_thread.h"
#include <cstdio>
#include <mutex>
#include <thread>
#include <atomic>
#include <cstdlib>

extern "C" [[noreturn]] void ps3_native_stop();
extern "C" uint32_t ppu_load_elf_memory(const void*,uint32_t);
extern "C" int ppu_process_set_boot_path(const char*);
extern "C" int ppu_process_set_control(const void*,uint32_t);
extern "C" void ppu_process_set_authority(uint64_t);
extern "C" int sys_memory_bind_process(uint64_t,uint32_t);
extern "C" uint32_t ppu_thread_allocate_main_stack(uint32_t);
extern "C" int ppu_run(uint32_t,uint32_t);
extern "C" void ppu_register_function(uint64_t,void(*)(ppu_context*));
extern "C" __attribute__((weak)) const NativeUiServiceDefinition* ps3_native_ui_service_definition() { return nullptr; }
namespace {
std::mutex ui_mutex;
guest_process_id ui_process=0;
std::thread initializer;
std::atomic<unsigned> phase{0};
void join_initializer() { if(initializer.joinable()) initializer.join(); }
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] original UI service: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
}
extern "C" int ps3_native_ui_show_save(uint32_t position,uint32_t mode) {
    std::lock_guard lock(ui_mutex);
    if(phase.load(std::memory_order_acquire)==1) return 0;
    if(phase.load(std::memory_order_acquire)==2) blocked("original view/resource presentation has not completed");
    const auto* definition=ps3_native_ui_service_definition();
    if(!definition || !definition->bootstrap || !definition->functions || !definition->function_count ||
       definition->function_count>65536 || !definition->progress_address) blocked("verified AOT preparation is unavailable");
    if(ui_process) blocked("presentation lifecycle is not ready");
    ui_process=guest_process_create();
    if(!ui_process) blocked("cannot allocate its guest address space");
    std::fprintf(stderr,"[native-service] original UI constructor requested position=%u mode=%u process=%llu\n",
        position,mode,(unsigned long long)ui_process);
    phase.store(1,std::memory_order_release);
    std::atexit(join_initializer);
    initializer=std::thread([=] {
        if(!guest_process_bind(ui_process) || !sys_memory_bind_process(0,UINT32_MAX)) blocked("cannot bind the session memory ledger");
        const auto entry=ppu_load_elf_memory(definition->bootstrap,definition->bootstrap_size);
        if(!entry || !ppu_process_set_boot_path("/native/services/original-ui") ||
           !ppu_process_set_control(definition->control,sizeof definition->control)) blocked("invalid native service image");
        ppu_process_set_authority(definition->authority);
        for(size_t i=0;i<definition->function_count;++i) {
            const auto& f=definition->functions[i];
            if(!f.entry || (f.address&3) || !guest_process_range_backed(f.address,4)) blocked("invalid prepared instruction address");
            ppu_register_function(f.address,f.entry);
        }
        const auto stack=ppu_thread_allocate_main_stack(0x100000);
        if(!stack || ppu_run(entry,stack)) blocked("original initialization did not return");
        const auto main=ppu_thread_register_main();
        if(!main || g_ppu_threads[main-1].state!=PPU_THREAD_STATE_FINISHED || g_ppu_threads[main-1].exit_status)
            blocked("original initialization failed");
        std::fprintf(stderr,"[native-service] original UI constructor returned stage=%u application=0x%08X\n",
            vm_read32(definition->progress_address),vm_read32(definition->progress_address+4));
        if(!ppu_thread_unregister_main(main) || !guest_process_bind(0)) blocked("initialization cleanup failed");
        phase.store(2,std::memory_order_release);
    });
    return 0;
}
