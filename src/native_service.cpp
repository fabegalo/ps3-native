#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_service.h"
#include "native_rsxaudio.h"
#include "native_resources.h"
#include "native_scheduler.h"
#include "guest_process.h"
#define PPU_CONTEXT_H
#include "sys_ppu_thread.h"
#include "sys_event.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>

extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" uint32_t ppu_load_elf_memory(const void*,uint32_t);
extern "C" uint32_t ppu_thread_allocate_main_stack(uint32_t);
extern "C" uint32_t ppu_primary_stack_size(void);
extern "C" int ppu_run(uint32_t,uint32_t);
extern "C" int ppu_process_set_control(const void*,uint32_t);
extern "C" int ppu_process_set_boot_path(const char*);
extern "C" void ppu_process_set_authority(uint64_t);
extern "C" int sys_memory_bind_process(uint64_t,uint32_t);
extern "C" int ps3_native_lle_ready(const char*);
extern "C" __attribute__((weak)) const NativeAudioServiceDefinition* ps3_native_audio_service_definition(void) { return nullptr; }
namespace {
std::atomic<unsigned> phase{0};
guest_process_id audio_process=0;
[[noreturn]] void stop(const char* reason) {
    std::fprintf(stderr,"[native-blocked] original audio service: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
const NativeLleModule* dependency(const char* library) {
    if(const auto* module=ps3_native_firmware_definition();module && !std::strcmp(module->library,library)) return module;
    for(size_t i=0;const auto* module=ps3_native_firmware_extra(i);++i)
        if(!std::strcmp(module->library,library)) return module;
    stop("required original dependency is not prepared");
}
void prepare(const NativeLleModule* module) {
    const auto* identity=ps3_native_firmware_identity(module);
    if(!identity || !ps3_native_prx_prepare(identity)) stop("original image identity or registration is invalid");
}
}
extern "C" void ps3_native_start_system_services(ppu_context* parent) {
    const auto* definition=ps3_native_audio_service_definition();
    if(!definition || guest_process_current()) return;
    if(!parent || !parent->thread_id || !definition->module || !definition->bootstrap ||
       !definition->bootstrap_size || !definition->register_aot) stop("invalid supervisor definition");
    ps3_native_rsxaudio_install(definition);
    if(ps3_native_lle_library("_cellAudio")) {
        if(phase.load()) stop("VSH handoff requires stopping the existing original provider");
        return;
    }
    unsigned empty=0;
    if(!phase.compare_exchange_strong(empty,1)) {
        if(empty==2) return;
        stop("concurrent service initialization");
    }
    const auto* crt=dependency("sysPrxForUser");
    const auto* modules=dependency("cellSysmodule");
    const auto* io=dependency("sys_io");
    audio_process=guest_process_create();
    if(!audio_process) stop("cannot allocate its guest address space");
    std::fprintf(stderr,"[native-service] starting original %s with native bootstrap process=%llu\n",
        definition->module->name,(unsigned long long)audio_process);
    std::thread initialize([=] {
        if(!guest_process_bind(audio_process) || !sys_memory_bind_process(0,UINT32_MAX))
            stop("cannot inherit the session memory ledger");
        const auto entry=ppu_load_elf_memory(definition->bootstrap,definition->bootstrap_size);
        if(!entry || !ppu_process_set_boot_path("/native/services/audio") ||
           !ppu_process_set_control(definition->control,sizeof definition->control)) stop("invalid native bootstrap");
        ppu_process_set_authority(definition->authority);
        prepare(crt);prepare(modules);prepare(io);prepare(definition->module);
        // The original audio provider loads this internal image into its resource container.
        for(size_t i=0;const auto* module=ps3_native_firmware_extra(i);++i)
            if(!std::strcmp(module->library,"sysvoice_modules")) prepare(module);
        definition->register_aot();
        if(!definition->resource_table || !definition->resource_scratch) stop("native resource callbacks are not prepared");
        ps3_native_sysutil_resources_install(definition->resource_table,definition->resource_scratch);
        const auto stack=ppu_thread_allocate_main_stack(ppu_primary_stack_size());
        if(!stack || ppu_run(entry,stack)) stop("bootstrap failed");
        const auto main=ppu_thread_register_main();
        if(!main || g_ppu_threads[main-1].state!=PPU_THREAD_STATE_FINISHED ||
           g_ppu_threads[main-1].exit_status || !ps3_native_lle_ready("_cellAudio"))
            stop("original initialization did not complete");
        if(!ppu_thread_unregister_main(main) || !guest_process_bind(0)) stop("main continuation cleanup failed");
    });
    ppu_scheduler_block_current();
    initialize.join();
    if(!sys_event_find_queue_by_key(UINT64_C(0x80004D494F323200))) stop("original MIOS2 producer is unavailable");
    phase.store(2,std::memory_order_release);
    ppu_scheduler_checkpoint(parent->thread_id);
    std::fprintf(stderr,"[native-service] original audio initialized in process=%llu\n",(unsigned long long)audio_process);
}
