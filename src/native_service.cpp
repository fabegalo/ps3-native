#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_service.h"
#include "native_ui.h"
#include "native_rsxaudio.h"
#include "native_resources.h"
#include "native_scheduler.h"
#include "guest_process.h"
#define PPU_CONTEXT_H
#include "sys_ppu_thread.h"
#include "sys_event.h"
#include "sys_semaphore.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cstdlib>

extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" uint32_t ppu_load_elf_memory(const void*,uint32_t);
extern "C" void ppu_register_function(uint64_t,void(*)(ppu_context*));
extern "C" uint32_t ppu_thread_allocate_main_stack(uint32_t);
extern "C" uint32_t ppu_primary_stack_size(void);
extern "C" int ppu_run(uint32_t,uint32_t);
extern "C" int ppu_process_set_control(const void*,uint32_t);
extern "C" int ppu_process_set_boot_path(const char*);
extern "C" void ppu_process_set_authority(uint64_t);
extern "C" int sys_memory_bind_process(uint64_t,uint32_t);
extern "C" int ps3_native_lle_ready(const char*);
extern "C" __attribute__((weak)) const NativeAudioServiceDefinition* ps3_native_audio_service_definition(void) { return nullptr; }
extern "C" __attribute__((weak)) const NativeUiServiceDefinition* ps3_native_ui_service_definition() { return nullptr; }
namespace {
std::atomic<unsigned> phase{0};
std::atomic<unsigned> ui_phase{0};
std::atomic<bool> cancelling{false};
guest_process_id audio_process=0;
uint32_t ui_gate=0;
std::mutex ready_mutex;
std::condition_variable ready;
std::thread initializer;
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
void signal_ui() {
    std::thread post([] {
        if(!guest_process_bind(audio_process))stop("cannot bind UI request owner");
        ppu_context c{};c.gpr[3]=ui_gate;c.gpr[4]=1;
        if(sys_semaphore_post(&c) || !guest_process_bind(0))stop("cannot deliver UI request");
    });
    post.join();
}
void shutdown_service() {
    if(!initializer.joinable())return;
    cancelling.store(true,std::memory_order_release);
    unsigned idle=0;
    if(ui_phase.compare_exchange_strong(idle,1)) {
        signal_ui();
    }
    initializer.join();
}
}
extern "C" int ps3_native_service_stopping() {return cancelling.load(std::memory_order_acquire);}
extern "C" void ps3_native_service_ui_begin(ppu_context* c) {
    const auto* ui=ps3_native_ui_service_definition();
    if(!c || !ui || guest_process_current()!=audio_process || ui_phase.load()!=1 ||
       !guest_process_range_backed(ui->progress_address,8) || vm_read32(ui->progress_address)!=4 ||
       !vm_read32(ui->progress_address+4))stop("original PAF initialization did not complete");
    if(!ps3_native_lle_admit_initialized_elf(ui->provider))stop("original ELF data provider was not initialized or registered");
    prepare(dependency("gindicator_plugin_module"));
    ui_phase.store(2,std::memory_order_release);
    std::fprintf(stderr,"[native-service] original PAF ready for view loading process=%llu\n",
        (unsigned long long)audio_process);
}
extern "C" void ps3_native_service_ui_ready(ppu_context* c) {
    const auto* audio=ps3_native_audio_service_definition();
    if(!c || !audio || !audio->ui_gate || guest_process_current()!=audio_process ||
       phase.load()!=1 || !ps3_native_lle_ready("_cellAudio") ||
       !guest_process_range_backed(audio->ui_gate,4) || !uint32_t(c->gpr[3]) ||
       c->gpr[3]!=vm_read32(audio->ui_gate))stop("invalid shared service readiness");
    std::lock_guard lock(ready_mutex);
    ui_gate=uint32_t(c->gpr[3]);phase.store(2,std::memory_order_release);ready.notify_all();
    std::fprintf(stderr,"[native-service] original audio ready; original PAF continuation waits in process=%llu\n",
        (unsigned long long)audio_process);
}
extern "C" void ps3_native_service_ui_dispatch(ppu_context* c) {
    if(!c || guest_process_current()!=audio_process || phase.load()!=2 || ui_phase.load()!=1)
        stop("invalid original UI continuation");
    if(cancelling.load(std::memory_order_acquire)) {c->gpr[3]=0;return;}
    const auto* ui=ps3_native_ui_service_definition();
    if(!ui || !guest_process_range_backed(0x810000,8) || vm_read32(0x810000)!=0x800000)
        stop("original PAF continuation is not prepared");
    std::fprintf(stderr,"[native-service] resuming original PAF with original audio in process=%llu\n",
        (unsigned long long)audio_process);
    ps3_native_call_opd(c,0x810000);
    stop("original PAF initializer returned without thread exit");
}
extern "C" int ps3_native_service_request_ui() {
    if(!ps3_native_ui_service_definition() || phase.load(std::memory_order_acquire)!=2)return 0;
    unsigned idle=0;
    if(ui_phase.compare_exchange_strong(idle,1))signal_ui();
    return ui_phase.load(std::memory_order_acquire)==2 ? 2 : 1;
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
    const auto* ui=ps3_native_ui_service_definition();
    if(bool(definition->ui_gate)!=bool(ui))stop("shared UI/audio preparation differs");
    if(ui && (!ui->bootstrap || !ui->functions || !ui->function_count || ui->function_count>65536 ||
              !ui->progress_address))stop("invalid original UI preparation");
    audio_process=guest_process_create();
    if(!audio_process) stop("cannot allocate its guest address space");
    std::fprintf(stderr,"[native-service] starting original %s with native bootstrap process=%llu\n",
        definition->module->name,(unsigned long long)audio_process);
    initializer=std::thread([=] {
        if(!guest_process_bind(audio_process) || !sys_memory_bind_process(0,UINT32_MAX))
            stop("cannot inherit the session memory ledger");
        const auto entry=ppu_load_elf_memory(ui ? ui->bootstrap : definition->bootstrap,
                                            ui ? ui->bootstrap_size : definition->bootstrap_size);
        if(!entry || !ppu_process_set_boot_path(ui ? "/native/services/system" : "/native/services/audio") ||
           !ppu_process_set_control(ui ? ui->control : definition->control,sizeof definition->control)) stop("invalid native bootstrap");
        ppu_process_set_authority(ui ? ui->authority : definition->authority);
        if(ui)for(size_t i=0;i<ui->function_count;++i) {
            const auto& f=ui->functions[i];
            if(!f.entry || (f.address&3) || !guest_process_range_backed(f.address,4))stop("invalid original UI instruction address");
            ppu_register_function(f.address,f.entry);
        }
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
        if(ui && !cancelling.load())stop("original UI frame continuation exited unexpectedly");
        if(!ppu_thread_unregister_main(main) || !guest_process_bind(0)) stop("main continuation cleanup failed");
    });
    ppu_scheduler_block_current();
    if(ui) {
        std::unique_lock lock(ready_mutex);
        ready.wait(lock,[]{return phase.load(std::memory_order_acquire)==2;});
        std::atexit(shutdown_service);
    } else initializer.join();
    if(!sys_event_find_queue_by_key(UINT64_C(0x80004D494F323200))) stop("original MIOS2 producer is unavailable");
    phase.store(2,std::memory_order_release);
    ppu_scheduler_checkpoint(parent->thread_id);
    std::fprintf(stderr,"[native-service] original audio initialized in process=%llu\n",(unsigned long long)audio_process);
}
