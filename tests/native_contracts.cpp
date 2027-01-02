#include "native_sysutil.h"
#include "native_save_crypto.h"
#include "native_savedata.h"
#include <fstream>
#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "memory_recomp.h"
#include "guest_process.h"
#include "ps3emu/nid.h"
#include "ps3emu/error_codes.h"
#include "native_storage.h"
#include "native_fat.h"
#include "native_system_manager.h"
#include "native_lle.h"
#include "native_scheduler.h"
#include "native_rsxaudio.h"
#ifdef _WIN32
#include "sceNpTrophy.h"
#include "native_trophy.h"
#include "cellRtc.h"
extern "C" int32_t ps3_native_trophy_register_host(int32_t,int32_t,uint32_t,void(*)(void*,uint32_t,uint32_t,uint32_t),void*);
#endif
extern "C" int ps3_native_av_scanout(uint32_t, uint32_t*, uint32_t*, uint32_t*, uint32_t*, uint32_t*);
extern "C" int ps3_native_av_audio_front_lane(void);
extern "C" int ps3_native_gpu_protect(uint32_t, uint32_t, uint32_t);
extern "C" uint32_t sys_rsx_head_unit(uint32_t);
extern "C" int sys_rsx_heads_routed(void);
extern "C" uint32_t cellGcm_syscall_programmed_sync(uint32_t);
extern "C" uint32_t cellGcm_syscall_sync_mode(uint32_t);
extern "C" void cellGcm_syscall_set_sync_mode(uint32_t, uint32_t);
extern "C" int lv2_syscall_null_493(uint32_t);
extern "C" int32_t ps3_native_input_wrapper(uint32_t,uint32_t,uint64_t);
extern "C" void ps3_native_syscall_gate(ppu_context*);
extern "C" int (*g_spu_gameos_stop_service)(struct spu_context*);
extern "C" int (*g_spu_user_event_hook)(struct spu_context*, uint32_t);
extern "C" int ppu_prx_unlink_libraries(uint32_t,uint32_t);
#include "vm.h"
#include "spu_interp.h"
#include "spu_workload.h"
#include "spu_coherency.h"
#include "spu_channel_word.h"
#include "spu_coh_bitmap.h"
#include "spu_helpers.h"
#include "spu_lifted_thread.h"
#include "spu_overlay_residency.h"
#define PPU_CONTEXT_H // ppu_recomp.h already supplies the generated context ABI.
#include "sys_mutex.h"
#include "sys_rwlock.h"
#include "sys_ppu_thread.h"
#include "sys_cond.h"
#include "sys_semaphore.h"
#include "sys_event.h"
#include "sys_timer.h"
extern "C" {
u32 cellGcm_syscall_alternate_timing(u32);
void cellGcm_syscall_set_alternate_timing(u32,u32);
u64 cellGcmVideoHsyncDeadline(u64,u32);
uint64_t sys_event_queue_generation(uint32_t);
int ppu_process_set_control(const void*, uint32_t);
void ppu_process_set_authority(uint64_t);
#include "thread/spu_recomp.h"
#include "sys_memory.h"
}
#include "cellSysutil.h"
#include "cellGame.h"
#include "cellGcmSys.h"
#include "cellSpurs.h"
#include "cellPad.h"
#include "../external/ps3recomp/libs/misc/cellAvconfExt.h"
#include "rsx_tiling.h"
#include "rsx_commands.h"
static_assert(CELL_SYSUTIL_ERROR_TYPE==0x8002B101u && CELL_SYSUTIL_ERROR_VALUE==0x8002B102u &&
              CELL_SYSUTIL_ERROR_SIZE==0x8002B103u && CELL_SYSUTIL_ERROR_NUM==0x8002B104u);
#include "ps3emu/guest_call.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
extern "C" int64_t ps3_native_fs_dispatch(uint32_t,ppu_context*);
#include <chrono>
#include <string>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <set>
static bool own_ui_pending=false;
static bool own_ui_default=false;
static std::atomic<unsigned> own_ui_calls{0};
static std::atomic<bool> own_ui_ready{false};
extern "C" [[noreturn]] void ps3_native_stop();
extern "C" void ps3_native_config_pad_publish(uint32_t, const uint8_t*, const char*, int);
extern "C" int ps3_native_ui_show_save(uint32_t position,uint32_t mode) {
    if(!own_ui_pending) {
        std::fputs("[native-blocked] original UI service is not prepared\n",stderr);ps3_native_stop();
    }
    if(position!=(own_ui_default?0u:1u) || mode!=(own_ui_default?0u:2u)) std::abort();
    own_ui_calls.fetch_add(1,std::memory_order_relaxed);
    return own_ui_ready.load(std::memory_order_acquire);
}
#ifdef _WIN32
#include <process.h>
#include <sys/timeb.h>
#else
#include <sys/time.h>
#include <unistd.h>
#endif
extern "C" {
uint8_t* vm_base = nullptr;
void ppu_unlifted_stub(uint64_t, ppu_context*);
uint32_t ppu_load_elf(const char*);
uint32_t ppu_load_elf_memory(const void*,uint32_t);
int ppu_register_image_region(uint32_t,uint32_t);
int ppu_unregister_image_region(uint32_t,uint32_t);
int ppu_prx_resident_registered(const char*);
void ps3_hle_call(uint32_t, ppu_context*);
void ps3_hle_register(uint32_t, const char*, void*);
int32_t sys_net_initialize_network_ex(void*);
int32_t cellAudioInit(void);
int32_t cellAudioQuit(void);
int32_t cellAudioPortClose(uint32_t);
void ps3_indirect_call(ppu_context*);
void lv2_syscall(ppu_context*);
void ppu_sysprx_register(void);
void lv2_init_syscalls(void);
int32_t sys_process_getpid(void);
float cellAvconfExt_display_gamma(void);
int ppu_process_set_paramsfo(const void*, uint32_t);
int ps3_native_lv2dbg_cex(ppu_context*);
void sys_memory_set_image_query(uint64_t (*)(uint64_t, uint64_t));
uint32_t ps3_process_spawn_callback(unsigned);
extern uint32_t g_ppu_main_stack_addr, g_ppu_main_stack_size;
extern const char* ppu_vfs_root;
void ppu_fs_register(void);
void sys_fs_translate_path(const char*,char*,int);
int cellfs_translate_path(const char*,char*,size_t);
void ps3_load_prx_modules(void);
extern ps3_guest_caller_fn g_ps3_guest_caller;
void cellGcmTickVBlank(void);
int cellGcmVideoNext(u64, u64*);
void cellGcmVideoTick(u64);
unsigned gcm_video_wait_ms(u64, unsigned);
u64 ppu_timebase_now(void);
u32 cellGcm_original_frames_presented(void);
void ppu_gcm_pump(void);
#ifdef _WIN32
void* cellGcm_fifo_kick_event(void);
#endif
int cellGcm_syscall_bind_context(uint32_t,uint32_t);
int cellGcmOffsetIsDisplay(u32);
extern PPU_THREAD_LOCAL ppu_context* g_active_ctx;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
uint32_t ppu_load_elf(const char*);
int ppu_process_set_spawn_attributes(uint32_t, uint64_t);
uint32_t ppu_primary_stack_size(void);
uint64_t ppu_guest_call(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
uint64_t ppu_guest_call_ct(uint32_t, uint32_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
void ppu_install_thread_trampoline(void);
uint64_t ppu_thread_register_main(void);
uint64_t ppu_thread_register_main_priority(int32_t);
int lv2_try_syscall(ppu_context*);
s32 sys_ppu_thread_once(u32, u32);
int ps3_native_guest_range_backed(uint32_t, uint32_t);
int ppu_callback_stack_range_backed(uint32_t, uint32_t);
int sys_event_queue_push_by_id(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t);
uint32_t spu_thread_get_group_id(uint32_t);
int ps3_spu_image_record(uint32_t,uint32_t);
void ps3_spu_image_forget(uint32_t);
uint32_t ps3_spu_image_source_ea(uint32_t);
void spu_begin_image(int);
void spu_register_function(uint32_t,void (*)(spu_context*));
void spu_register_stack_reset_entry(uint32_t,int);
int spu_run_with_halt(void (*)(spu_context*),spu_context*);
void own_iso_spu_recomp_register(void);
void own_iso_spu_func_00000200(spu_context*);
extern int (*g_spu_user_event_hook)(spu_context*, uint32_t);
void cellGcm_rsx_process_fifo(void);
void cellGcm_register_rsx_host(void);
void cellGcm_host_process_fifo(void);
void rsx_raise_user_cmd(u32);
u32 gcm_io_offset_to_ea(u32);
u32 cellGcmResolveLocated(int,u32);
int cellGcm_take_flip_pending(void);
unsigned cellGcm_flip_request_count(void);
u32 ps3_spu_printf_callback(u32);
void ppu_resv_register(ppu_context*);
int ppu_stwcx32(uint64_t, uint32_t, uint32_t);
void ppu_write_coherent(uint32_t, const void*, uint32_t);
void ppu_raw_store(uint64_t, uint64_t, uint32_t);
void ppu_resv_resume(void);
void ppu_resv_suspend(void);
}
static unsigned callbacks;
static int own_audio_output = 1;
extern "C" int ps3_native_audio_stereo_probe(void) { return own_audio_output; }
extern "C" int32_t ps3_native_audio_device_info(uint32_t,uint32_t,void*);
extern "C" int32_t ps3_native_audio_configure(uint32_t,const void*,uint32_t,uint32_t);
static unsigned gcm_callbacks;
static uint64_t callback_tls, callback_tid, callback_toc;
static std::atomic<bool> continued_after_exit{false};
static std::atomic<spu_context*> mailbox_fixture_context{nullptr};
static std::atomic<bool> mailbox_fixture_release{false};
static std::atomic<unsigned> admission_fixture_entered{0};
static void admission_fixture(spu_context* c) {
    ++admission_fixture_entered;
    thread_spu_func_00000100(c);
}
static void mailbox_fixture(spu_context* c) {
    mailbox_fixture_context.store(c);
    while(!mailbox_fixture_release.load()) std::this_thread::yield();
    thread_spu_func_00000100(c);
}
static unsigned group_exit_runs;
static void group_exit_fixture(spu_context* c) {
    if(group_exit_runs++) { thread_spu_func_00000100(c);return; }
    c->ch_out_mbox.value=0xFFFFFFF9u;c->ch_out_mbox.count=1;
    c->stop_code=0x101;c->status=SPU_STATUS_STOPPED_BY_STOP;spu_halt(c);
}
static std::atomic<unsigned> thread_atexit_calls{0};
static std::atomic<unsigned> thread_frame_destructors{0};
static void native_thread_atexit(ppu_context* ctx) {
    if (!ctx->thread_id || ctx->gpr[2] != 0xABCD0000) std::abort();
    ++thread_atexit_calls;
    ctx->gpr[3] = 0xBAD; // The exit status must survive callbacks.
}
static std::atomic<bool> once_entered{false}, once_release{false};
static unsigned once_calls;
static u32 synthetic_report_target;
static unsigned synthetic_report_calls;
static bool synthetic_report_early;
static unsigned synthetic_submits;
static u32 synthetic_unmap_io, synthetic_unmap_ea;
static bool synthetic_unmap_early;
static u32 synthetic_semaphore_target;
static bool synthetic_semaphore_early;
static u32 synthetic_scanout_reports, synthetic_scanout_driver;
static unsigned synthetic_scanout_calls;
static int synthetic_scanout_result;
static u32 synthetic_scanout_mode=2;
static bool synthetic_scanout_early;
static bool synthetic_queue_delay;
static u64 synthetic_queue_completed;
static u32 synthetic_reference_control;
static unsigned synthetic_zcull_calls;
static bool synthetic_zcull_early;
static u32 synthetic_zcull_old_offset;
static u8 synthetic_zcull_old_bound;
static int synthetic_zcull(void*, u32 index, const CellGcmZcullInfo*) {
    ++synthetic_zcull_calls;
    const auto* old = rsx_zcull_get(index);
    if (!synthetic_submits || !old || old->bound != synthetic_zcull_old_bound || old->offset != synthetic_zcull_old_offset)
        synthetic_zcull_early = true;
    return 1;
}
static unsigned synthetic_reference_checks;
static bool synthetic_reference_early;
static int synthetic_scanout(void*, u32 offset, u32 pitch, u32 width, u32 height, u32 sync_mode) {
    if(sync_mode!=synthetic_scanout_mode) return -1;
    ++synthetic_scanout_calls;
    if (offset != 0x10000 || pitch != 256 || width != 64 || height != 64 ||
        vm_read32(synthetic_scanout_reports + 0x10) != UINT32_MAX ||
        (vm_read32(synthetic_scanout_driver + 0x1100) & 0x80000000u) || cellGcm_original_frames_presented())
        synthetic_scanout_early = true;
    return synthetic_scanout_result;
}
static int synthetic_submit(void*) {
    ++synthetic_submits;
    if (synthetic_unmap_ea && gcm_io_offset_to_ea(synthetic_unmap_io) != synthetic_unmap_ea) synthetic_unmap_early = true;
    if (synthetic_reference_control) {
        const u32 previous[2] = {0xA5A5A5A5, 0x12345678};
        if (synthetic_reference_checks >= 2 ||
            vm_read32(synthetic_reference_control + 4) < 0x1008 + synthetic_reference_checks * 8 ||
            vm_read32(synthetic_reference_control + 4) > 0x1010 ||
            vm_read32(synthetic_reference_control + 8) != previous[synthetic_reference_checks])
            synthetic_reference_early = true;
        ++synthetic_reference_checks;
    }
    if (synthetic_semaphore_target && vm_read32(synthetic_semaphore_target) != 0xA5A5A5A5)
        synthetic_semaphore_early = true;
    if (cellGcm_take_flip_pending()) synthetic_report_early = true;
    if (synthetic_queue_delay) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        synthetic_queue_completed = ppu_timebase_now(); synthetic_queue_delay = false;
    }
    return 1; // Explicit CPU-only completion fixture.
}
static int synthetic_report(void*, u32 method, u32, u64* timestamp, u32* value) {
    ++synthetic_report_calls;
    if (method == 0x1800) {
        if (synthetic_report_target && vm_read64(synthetic_report_target) != 0xA5A5A5A5A5A5A5A5ull)
            synthetic_report_early = true;
        *timestamp = 0x12345678ABCDEF01ull; *value = 0x89ABCDEF;
    }
    return 1; // Explicit synthetic backend for ABI/publication tests only.
}
static std::atomic<u32> once_callback_stack{0};
static std::atomic<bool> once_callback_bad{false};
static void native_once_initializer(ppu_context* ctx) {
    const u32 mutex = (u32)ctx->gpr[1] - 0x60, attr = mutex + 0x20;
    once_callback_stack.store(mutex);
    const u32 slot_end = VM_CB_STACK_BASE + ((mutex - VM_CB_STACK_BASE) / VM_CB_STACK_SIZE + 1) * VM_CB_STACK_SIZE;
    if (!ppu_callback_stack_range_backed(mutex, 24) || ppu_callback_stack_range_backed(slot_end - 16, 32) ||
        ppu_callback_stack_range_backed(mutex, 0)) once_callback_bad.store(true);
    vm_write32(attr, 2); vm_write32(attr + 4, 0x20); vm_write64(attr + 8, 0);
    ctx->gpr[3] = mutex; ctx->gpr[4] = attr;
    ps3_hle_call(ps3_compute_nid("sys_lwmutex_create"), ctx);
    if (ctx->gpr[3]) once_callback_bad.store(true);
    else {
        ctx->gpr[3] = mutex;
        ps3_hle_call(ps3_compute_nid("sys_lwmutex_destroy"), ctx);
        if (ctx->gpr[3]) once_callback_bad.store(true);
    }
    ++once_calls;
    once_entered.store(true);
    while (!once_release.load()) std::this_thread::yield();
    vm_write32(0x39600, 0xC001C0DE);
}
static void synchronous_guest(uint32_t opd, uint64_t a0, uint64_t a1, uint64_t a2,
    uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
    ppu_guest_call(opd, a0,a1,a2,a3,a4,a5,a6,a7);
}
static bool native_exit_syscall=false;
static void native_guest_thread(ppu_context* ctx) {
    struct ExitScope { ~ExitScope() { ++thread_frame_destructors; } } scope;
    const uint32_t points[] = {0}; uint64_t stacks[] = {0};
    ppu_aot_frame frame(ctx,points,stacks,0);
    vm_write32((u32)ctx->gpr[3], 0xC0FFEE);
    vm_write64(ctx->gpr[1] - 32, 0xCAFEBABE);
    ctx->gpr[3] = 0x1122334455667788ull;
    if(native_exit_syscall) { ctx->gpr[11]=41;lv2_syscall(ctx); }
    else ps3_hle_call(ps3_compute_nid("sys_ppu_thread_exit"), ctx);
    continued_after_exit.store(true);
}
static void native_guest_callback(ppu_context* ctx) {
    callback_tls = ctx->gpr[13]; callback_tid = ctx->thread_id; callback_toc = ctx->gpr[2];
    vm_write64(ctx->gpr[1] - 16, ctx->gpr[3]);
    ctx->gpr[3] += ctx->gpr[4];
}
static int synthetic_video_ready;
extern "C" int ppu_host_video_state(void) { return synthetic_video_ready; }
static void callback(uint32_t opd, uint64_t a0, uint64_t a1, uint64_t a2,
    uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (opd == 0x12340 && a0 == 0xABCD && a1 == 0x4321 && a2 == 0x24000) callbacks++;
    if (opd == 0x37000 && a0) gcm_callbacks++;
}
static void call(ppu_context& ctx, const char* name, uint64_t a0) {
    if (!vm_base && vm_init()) std::abort();
    ctx.gpr[3] = a0;
    ps3_hle_call(ps3_compute_nid(name), &ctx);
}
static std::atomic<unsigned> staged_calls{0}, staged_release{0};
static std::atomic<bool> scheduler_low_started{false},scheduler_high_started{false},scheduler_release{false};
static std::atomic<uint64_t> scheduler_counter{0};
static std::atomic<int32_t> scheduler_restored{-1};
static bool scheduler_pi=false;
static std::atomic<bool> process_worker_ready[2]{},process_workers_release{false};
static void process_worker(ppu_context* c,unsigned index) {
    const u32 expected=0x1234A000+index;
    if(!guest_process_current() || vm_read32(0x31000)!=expected) std::abort();
    const auto output=c->gpr[3];
    for(unsigned i=0;i<256;++i) vm_write8(0x36000+i,u8(1+index*32+i));
    c->gpr[3]=0x36000;own_memory_func_00031070(c);
    const u32 scalar=0x01020304u+index*0x20202020u;
    if(c->gpr[4]!=scalar) {
        fprintf(stderr,"scalar AOT process=%llu actual=%08X expected=%08X\n",
            (unsigned long long)guest_process_current(),(u32)c->gpr[4],scalar);std::abort();
    }
    c->gpr[3]=0x36100;own_memory_func_00031080(c);
    if(vm_read32(0x36100)!=scalar) std::abort();
    auto* vector=reinterpret_cast<u8*>(&c->vr[2]);
    for(unsigned offset=0;offset<16;++offset) {
        c->gpr[3]=0x36000+offset;own_memory_func_00031000(c);
        for(unsigned i=0;i<16;++i) if(vector[i]!=(i+offset<16 ? u8(1+index*32+i+offset) : 0)) {
            fprintf(stderr,"lvlx process=%llu offset=%u byte=%u actual=%u expected=%u\n",
                (unsigned long long)guest_process_current(),offset,i,vector[i],i+offset<16 ? u8(1+index*32+i+offset) : 0);
            std::abort();
        }
        own_memory_func_00031010(c);
        for(unsigned i=0;i<16;++i) if(vector[i]!=(i>=16-offset ? u8(1+index*32+i-(16-offset)) : 0)) std::abort();
        for(unsigned i=0;i<32;++i) vm_write8(0x36100+i,0xA5);
        for(unsigned i=0;i<16;++i) vector[i]=u8(0x80+i);
        c->gpr[3]=0x36100+offset;own_memory_func_00031020(c);
        for(unsigned i=0;i<32;++i) if(vm_read8(0x36100+i)!=(i>=offset && i<16 ? u8(0x80+i-offset) : 0xA5)) std::abort();
        for(unsigned i=0;i<32;++i) vm_write8(0x36100+i,0xA5);
        own_memory_func_00031030(c);
        for(unsigned i=0;i<32;++i) if(vm_read8(0x36100+i)!=(i<offset ? u8(0x80+16-offset+i) : 0xA5)) std::abort();
    }
    c->gpr[3]=0x36007;own_memory_func_00031040(c);
    for(unsigned i=0;i<16;++i) if(vector[i]!=u8(1+index*32+i)) std::abort();
    c->gpr[3]=0x36107;own_memory_func_00031050(c);
    for(unsigned i=0;i<16;++i) if(vm_read8(0x36100+i)!=u8(1+index*32+i)) std::abort();
    for(unsigned i=0;i<130;++i) vm_write8(0x361FF+i,0xA5);
    c->gpr[3]=0x36207;own_memory_func_00031060(c);
    for(unsigned i=0;i<130;++i) if(vm_read8(0x361FF+i)!=(i==0 || i==129 ? 0xA5 : 0)) std::abort();
    c->reserve_addr=0x36200;c->reserve_value=0;c->reserve_valid=1;
    own_memory_func_00031060(c);
    if(c->reserve_addr==0x36200) std::abort();
    c->reserve_valid=0;
    c->gpr[3]=output;
    vm_write32(c->gpr[3],expected);
    vm_write64(c->gpr[1]-16,0x1122334455667700ull+index);
    process_worker_ready[index]=true;
    while(!process_workers_release.load()) std::this_thread::yield();
    c->gpr[3]=0x1122334455667700ull+index;
    c->gpr[11]=41;lv2_syscall(c);
    std::abort();
}
static void process_worker_first(ppu_context* c) { process_worker(c,0); }
static void process_worker_second(ppu_context* c) { process_worker(c,1); }
static uint32_t scheduler_mutex=0;
static uint32_t scheduled_call(ppu_context* c,uint32_t number,uint64_t a,uint64_t b=0) {
    c->gpr[11]=number;c->gpr[3]=a;c->gpr[4]=b;lv2_syscall(c);return (u32)c->gpr[3];
}
static u32 event_receiver_queue;
static bool event_receiver_timeout;
static std::atomic<u32> event_receiver_status[3],event_receiver_value[3];
static void event_receiver_worker(ppu_context* c) {
    const unsigned index=(unsigned)c->gpr[3];
    c->gpr[5]=event_receiver_timeout?1000000:0;
    const u32 status=scheduled_call(c,130,event_receiver_queue,0);
    if(!status && (c->gpr[4]!=0x123456789ABCDEF0ull || c->gpr[6]!=0x1122334455667788ull || c->gpr[7]!=0x8877665544332211ull)) std::abort();
    event_receiver_value[index]=(u32)c->gpr[5];event_receiver_status[index]=status;
    c->gpr[3]=index;
}
static void scheduler_low(ppu_context* c) {
    if (scheduler_pi && scheduled_call(c,102,scheduler_mutex)) std::abort();
    scheduler_low_started=true;
    while (!scheduler_release.load()) { ++scheduler_counter; ppu_scheduler_checkpoint(c->thread_id); }
    if (scheduler_pi) {
        if (scheduled_call(c,104,scheduler_mutex)) std::abort();
        int32_t p; if (!ppu_thread_priority(c->thread_id,&p)) std::abort(); scheduler_restored=p;
    }
    c->gpr[3]=0x10;
}
static void scheduler_high(ppu_context* c) {
    if (scheduler_pi) {
        if (scheduled_call(c,102,scheduler_mutex)) std::abort();
        scheduler_high_started=true;
        if (scheduled_call(c,104,scheduler_mutex)) std::abort();
    } else {
        scheduler_high_started=true;
        while (!scheduler_release.load()) ppu_scheduler_checkpoint(c->thread_id);
    }
    c->gpr[3]=0x20;
}
static void staged_worker(ppu_context* c) {
    vm_write64(0x32000,c->gpr[3]); vm_write64(0x32008,c->gpr[4]);
    vm_write64(0x32010,c->gpr[13]); vm_write64(0x32018,c->gpr[2]);
    staged_calls.store(1,std::memory_order_release);
    while (!staged_release.load()) std::this_thread::yield();
    c->gpr[3]=0xBEEF;
}
static void own_gameos_spu(spu_context* ctx) { ctx->gpr[3]._u32[0]=17; }
static void own_isolated_spu(spu_context* ctx) { ctx->gpr[3]._u32[0]=23; }
struct OwnIsolatedService { unsigned requests=0,redirect=0; };
static int own_isolated_service(spu_context* ctx,uint32_t stop_pc,void* state) {
    auto& service=*static_cast<OwnIsolatedService*>(state);
    if(!service.requests && ctx->stop_code==0x101 && stop_pc==0x200 && ctx->pc==0x204 && ctx->gpr[3]._u32[0]==5) {
        ++service.requests;ctx->gpr[3]._u32[0]=17;
        if(service.redirect) ctx->pc=service.redirect==1 ? 0x208 : 0x3EAA0;
        return SPU_ISOLATED_TRAP_RESUME;
    }
    if(service.requests==1 && !ctx->stop_code && stop_pc==0x208 && ctx->pc==0x20C && ctx->gpr[3]._u32[0]==(service.redirect?17u:9u)) {
        ++service.requests;return SPU_ISOLATED_TRAP_HALT;
    }
    return -1;
}
static unsigned direct_return_visits;
static void own_direct_continuation(spu_context* c) { ++direct_return_visits;c->pc=0x480; }
static void own_direct_return(spu_context* c) { SPU_DIRECT(c,0x480,own_direct_continuation); }
static void own_direct_forward(spu_context* c) { SPU_DIRECT(c,0x484,own_direct_continuation); }
static unsigned irq_test_depth, irq_test_resumes, irq_test_errors;
extern "C" void spu_drain_call(spu_context*,uint32_t);
static void own_irq_resume(spu_context* c) {
    ++irq_test_resumes;
    if(c->host_depth!=irq_test_depth || c->gpr[5]._u32[0]!=0x12345678 ||
       c->gpr[1]._u32[0]!=0x3F000 || c->ls[0x900]!=0x5A || c->irq_saved || c->irq_frame)
        ++irq_test_errors;
    c->pc=0x300;
    if(!irq_test_depth) spu_halt(c);
}
static void own_irq_handler(spu_context* c) {
    c->event_status=0;
    // The original handler owns register restoration, including in strict AOT.
    c->gpr[5]._u32[0]=0x12345678;
    c->host_depth++;
    c->int_enable=1;c->pc=c->srr0;
    g_spu_trampoline_fn=spu_indirect_branch;
    spu_drain_call(c,c->gpr[6]._u32[0]?c->srr0:0x208);
    ++irq_test_errors;spu_halt(c); // An iret must abandon this host call.
}
static void own_irq_outer(spu_context* c) {
    c->host_depth=irq_test_depth;
    const unsigned count=irq_test_depth?32:1;
    for(unsigned i=0;i<count;++i) {
        c->int_enable=1;c->event_status=0x400;c->pc=0x240;
        g_spu_trampoline_fn=own_irq_resume;
        if(irq_test_depth) spu_drain_call(c,0x300);
        else { SPU_DRAIN(c); }
        if(irq_test_resumes!=i+1 || c->host_depth!=irq_test_depth) ++irq_test_errors;
    }
    spu_halt(c);
}
static unsigned reset_entries, reset_stale, reset_expected_depth;
static void own_reset_target(spu_context* c) {
    if((!reset_expected_depth && (c->irq_frame || c->irq_saved)) || c->host_depth!=reset_expected_depth || c->gpr[7]._u32[0]!=0x12345678 || c->ls[0x900]!=0x5A) {
        std::fprintf(stderr,"reset mismatch: image=%d pc=%X depth=%u expected=%u reg=%X byte=%X\n",
            c->image_id,c->pc,c->host_depth,reset_expected_depth,c->gpr[7]._u32[0],c->ls[0x900]);
        std::abort();
    }
    ++reset_entries;spu_halt(c);
}
static void own_other_reset_target(spu_context* c) { own_reset_target(c); }
static void own_reset_inner(spu_context* c) {
    c->host_depth=3;
    if(!reset_expected_depth) { c->irq_frame=(void*)uintptr_t(1);c->irq_saved=1; }
    spu_indirect_branch(c);++reset_stale;
}
static void own_reset_outer(spu_context* c) {
    c->host_depth=1;own_reset_inner(c);++reset_stale;
}
#ifdef _WIN32
extern int own_trophy_test();
extern void own_trophy_signature(uint8_t*);
#endif
static u32 sysutil_retire_condition;
static void sysutil_retire_transport() {
    vm_shutdown();
    ppu_context signal{};signal.gpr[3]=sysutil_retire_condition;
    const auto status=sys_cond_signal_all(&signal);
    if(status) {fprintf(stderr,"Sysutil teardown condition=%u status=%llX\n",sysutil_retire_condition,(unsigned long long)status);std::abort();}
    // Host-only grace period: an unjoined service would read the retired VM.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
}
extern "C" int ps3_native_spurs_round_busy(uint32_t*,uint32_t*);
extern "C" void ps3_native_spurs_observe_taskset(uint32_t,uint32_t,int);
int native_resource_contracts(const char*);
int native_mapper_container_contracts();
int test_event_flag_wait(bool);
int native_isolated_dma_contract(const char*);
int native_bluetooth_settings_contract(const char*);
int main(int argc, char** argv) {
    own_ui_default=argc==3 && !strcmp(argv[1],"sysutil_service") && !strcmp(argv[2],"save_owner_stat_native_open_indicator_pending");
    own_ui_pending=own_ui_default || (argc==3 && !strcmp(argv[1],"sysutil_service") && !strcmp(argv[2],"save_owner_stat_open_indicator_pending"));
    if(argc==3 && !strcmp(argv[1],"isolated_dma")) return native_isolated_dma_contract(argv[2]);
    if(argc==3 && !strcmp(argv[1],"bluetooth_settings")) return native_bluetooth_settings_contract(argv[2]);
    if(argc==2 && !strcmp(argv[1],"event_flag_wait")) return test_event_flag_wait(false);
    if(argc==2 && !strcmp(argv[1],"event_flag_wait_processes")) return test_event_flag_wait(true);
    if(argc==2 && !strcmp(argv[1],"mapper_container")) return native_mapper_container_contracts();
    if(argc==3 && !strcmp(argv[1],"sysutil_resources")) return native_resource_contracts(argv[2]);
    if(argc==2 && !strncmp(argv[1],"spurs_original_round",20)) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        const u32 address=0x33000,spurs=0x32000;
        vm_write64(address+0x60,spurs);
        ps3_native_spurs_observe_taskset(address,spurs,1);
        ps3_native_spurs_observe_taskset(address,spurs,1);
        const bool scoped=!strcmp(argv[1],"spurs_original_round_scope");
        if(scoped) {
            vm_write64(0x34060,spurs);vm_write32(0x34030,0x80000000);
            ps3_native_spurs_observe_taskset(0x34000,spurs,1);
        }
        if(ps3_native_spurs_round_busy(nullptr,nullptr)) return 2;
        ps3_native_spurs_observe_taskset(address,0,2);
        if(ps3_native_spurs_round_busy(nullptr,nullptr)!=1) return 10;
        ps3_native_spurs_observe_taskset(address,0,3);
        if(ps3_native_spurs_round_busy(nullptr,nullptr)) return 11;
        for(unsigned task:{0u,31u,32u,127u}) {
            const unsigned lane=task/32;const u32 mask=0x80000000u>>(task%32);
            vm_write32(address+0x30+lane*4,mask);vm_write32(address+0x50+lane*4,mask);
            if(ps3_native_spurs_round_busy(nullptr,nullptr)) return 3;
            for(u32 offset:{0u,0x10u,0x20u,0x40u}) {
                vm_write32(address+offset+lane*4,mask);u32 observed=0,id=999;
                if(ps3_native_spurs_round_busy(&observed,&id)!=1 || observed!=address || id!=task) return 4;
                vm_write32(address+offset+lane*4,0);
            }
            vm_write32(address+0x50+lane*4,0);
            if(ps3_native_spurs_round_busy(nullptr,nullptr)!=1) return 5;
            vm_write32(address+0x30+lane*4,0);
        }
        if(scoped) {
            ps3_native_spurs_observe_taskset(0x34000,0,0);
            if(ps3_native_spurs_round_busy(nullptr,nullptr)) return 12;
            puts("Selected original taskset keeps all active/waiting checks; unrelated busy tasks do not hold its reports");return 0;
        }
        const auto child=guest_process_create();
        if(!child || !guest_process_bind(child) || !guest_process_map_private(0x30000,0x10000)) return 6;
        if(ps3_native_spurs_round_busy(nullptr,nullptr) || !guest_process_bind(0) || !guest_process_destroy(child)) return 7;
        if(strstr(argv[1],"identity")) {vm_write64(address+0x60,spurs+128);ps3_native_spurs_round_busy(nullptr,nullptr);return 8;}
        ps3_native_spurs_observe_taskset(address,0,0);
        vm_write64(address+0x60,0);
        if(ps3_native_spurs_round_busy(nullptr,nullptr)) return 9;
        puts("Original SPURS observation: running, ready, pending, signals, 128 task bits, waiting, identity, removal and process isolation");return 0;
    }
    if(argc==2 && !strcmp(argv[1],"virtual_memory_backing")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        ppu_context c{};
        auto call=[&](u64 number,std::initializer_list<u64> values) {
            unsigned next=3;for(u64 value:values) c.gpr[next++]=value;
            c.gpr[11]=number;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        const u32 attribute=0x31000,out=0x32000;
        vm_write32(attribute,2);vm_write32(attribute+4,0x20);vm_write32(attribute+8,0x200);vm_write32(attribute+12,0x2000);
        if(call(100,{0x60001000,attribute})!=(u32)CELL_EFAULT) return 2;
        if(call(300,{0x2000000,0x100000,0xFFFFFFFF,0x200,1,out})) return 3;
        const u32 base=vm_read32(out),end=base+0x2000000;
        // A mutex handle is written straight into the mapping.
        if(call(100,{base+0x1000,attribute}) || !vm_read32(base+0x1000)) return 4;
        if(call(101,{vm_read32(base+0x1000)})) return 5;
        if(!ps3_native_guest_range_backed(base,0x2000000) || !ps3_native_guest_range_backed(end-4,4)) return 6;
        if(ps3_native_guest_range_backed(end-4,8) || ps3_native_guest_range_backed(end,4) || ps3_native_guest_range_backed(base-4,8)) return 7;
        // Page attributes: 64 KiB pages open to every accessor but handlers.
        if(call(351,{base+0x1234,0x32100}) || vm_read64(0x32100)!=0x40000 || vm_read64(0x32108)!=0xB || vm_read32(0x32110)!=0x10000) return 10;
        if(call(301,{base})) return 8;
        if(ps3_native_guest_range_backed(base,4) || call(100,{base+0x1000,attribute})!=(u32)CELL_EFAULT) return 9;
        vm_shutdown();puts("LV2 virtual memory: mapped outputs, exact bounds and unmapping");return 0;
    }
    if(argc==2 && !strncmp(argv[1],"memory_page",11)) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        ppu_context query{};
        auto page=[&](u64 address,u64 output) { query.gpr[11]=351;query.gpr[3]=address;query.gpr[4]=output;lv2_syscall(&query);return (u32)query.gpr[3]; };
        const u32 out=0x32004;
        vm_write32(out-4,0x11223344);vm_write32(out+24,0x55667788);
        if(page(0x33001,out) || vm_read64(out)!=0x40000 || vm_read64(out+8)!=8 ||
           vm_read32(out+16)!=4096 || vm_read32(out+20) || vm_read32(out-4)!=0x11223344 || vm_read32(out+24)!=0x55667788) return 2;
        vm_write32(out,0xA5A5A5A5);
        if(page(0x40000,out)!=(u32)CELL_EINVAL || vm_read32(out)!=0xA5A5A5A5 ||
           page(0x33000,0)!=(u32)CELL_EFAULT || page(0x33000,0x3FFF0)!=(u32)CELL_EFAULT ||
           page(0x33000,0x100032004ull)!=(u32)CELL_EFAULT || vm_read32(out)!=0xA5A5A5A5) return 3;
        if(page(0x100033001ull,out) || vm_read32(out+16)!=4096) return 4;
        query.gpr[3]=0x10000;query.gpr[4]=0x200;query.gpr[5]=out;
        if(sys_memory_allocate(&query)) return 5;
        if(page(vm_read32(out)+0x1234,out) || vm_read64(out)!=0x40000 || vm_read64(out+8)!=15 || vm_read32(out+16)!=0x10000) return 7;
        if(!strcmp(argv[1],"memory_page_unknown")) {
            const auto child=guest_process_create();
            if(!child || !guest_process_bind(child) || !guest_process_map_private(0x50000,0x10000)) return 8;
            page(0x50000,out);return 6;
        }
        vm_shutdown();puts("PPU stack page query: backed range, 4 KiB page ABI, endian output and failure preservation");return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "spu_tls")) {
        const auto original_fn=g_spu_trampoline_fn;
        const auto original_ppu=g_active_ctx;
        ppu_context main_context{};
        g_active_ctx=&main_context;
        const auto original_count=g_spu_pch_n, original_pc=g_spu_pch[0];
        g_spu_trampoline_fn=nullptr; g_spu_pch_n=99; g_spu_pch[0]=0x1234;
        std::atomic<unsigned> tls_failures{0};
        for (unsigned batch=0;batch<2;++batch) {
            std::atomic<unsigned> ready{0}; std::atomic<bool> release{false};
            std::thread workers[4];
            for (unsigned index=0;index<4;++index) workers[index]=std::thread([&,index] {
                ppu_context worker_context{};
                if (g_active_ctx) ++tls_failures;
                g_active_ctx=&worker_context;
                if (g_spu_trampoline_fn || g_spu_pch_n || g_spu_pch[0]) ++tls_failures;
                g_spu_trampoline_fn=spu_indirect_branch;
                g_spu_pch_n=index+1; g_spu_pch[0]=0x100+index;
                ready.fetch_add(1,std::memory_order_release);
                while (!release.load(std::memory_order_acquire)) std::this_thread::yield();
                if (g_spu_trampoline_fn!=spu_indirect_branch || g_spu_pch_n!=index+1 ||
                    g_spu_pch[0]!=0x100+index) ++tls_failures;
                if (g_active_ctx!=&worker_context) ++tls_failures;
            });
            while (ready.load(std::memory_order_acquire)!=4) std::this_thread::yield();
            release.store(true,std::memory_order_release);
            for (auto& worker:workers) worker.join();
            if (g_spu_trampoline_fn || g_spu_pch_n!=99 || g_spu_pch[0]!=0x1234) ++tls_failures;
            if (g_active_ctx!=&main_context) ++tls_failures;
        }
        g_spu_trampoline_fn=original_fn; g_spu_pch_n=original_count; g_spu_pch[0]=original_pc;
        g_active_ctx=original_ppu;
        printf("PPU/SPU constant TLS: initialization, isolation and fresh thread lifetimes; %u failures\n",tls_failures.load());
        return tls_failures.load() ? 1 : 0;
    }
#ifdef _WIN32
    if(argc==2 && !strcmp(argv[1],"timer_events")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        auto call=[](u32 n,u64 a,u64 b=0,u64 c=0,u64 d=0,u64 e=0) {
            ppu_context p{};p.gpr[11]=n;p.gpr[3]=a;p.gpr[4]=b;p.gpr[5]=c;p.gpr[6]=d;p.gpr[7]=e;
            ps3_native_syscall_gate(&p);lv2_syscall(&p);return (u32)p.gpr[3];
        };
        if(call(70,0)!=(u32)CELL_EFAULT || call(70,0x100031000ull)!=(u32)CELL_EFAULT ||
           call(70,0x31000) || call(70,0x31004)) return 2;
        const u32 id=vm_read32(0x31000),other=vm_read32(0x31004);
        if(!id || id==other || call(71,other) || call(71,other)!=(u32)CELL_ESRCH ||
           call(73,id,0,1000)!=(u32)CELL_ENOTCONN || call(75,id,0)!=(u32)CELL_ESRCH) return 3;
        const u32 queue=sys_event_queue_create_direct(0,8);
        if(!queue || call(75,id,queue,0,0x123456789ull,0xABCDEF123ull) ||
           call(75,id,queue)!=(u32)CELL_EISCONN || call(71,id)!=(u32)CELL_EISCONN ||
           call(73,id,0,99)!=(u32)CELL_EINVAL || call(73,id,1,0)!=(u32)CELL_ETIMEDOUT) return 4;
        auto receive=[&](bool wait) {
            const auto limit=std::chrono::steady_clock::now()+std::chrono::milliseconds(250);
            do {
                ppu_context p{};p.gpr[3]=queue;p.gpr[4]=0x32000;p.gpr[5]=1;p.gpr[6]=0x32100;
                if(sys_event_queue_tryreceive(&p)) return false;
                if(vm_read32(0x32100)) return true;
                if(!wait) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while(std::chrono::steady_clock::now()<limit);
            return false;
        };
        const u64 base=ps3_system_time_us()+30000,period=10000;
        if(call(73,id,base,period) || call(73,id,0,period)!=(u32)CELL_EBUSY) return 5;
        for(unsigned i=1;i<=3;++i) {
            if(!receive(true) || vm_read64(0x32000)!=((u64(guest_process_pid())<<32)|id) ||
               vm_read64(0x32008)!=0x123456789ull || vm_read64(0x32010)!=0xABCDEF123ull ||
               vm_read64(0x32018)!=base+i*period || ps3_system_time_us()<base+i*period) return 6;
        }
        if(call(74,id)) return 7;
        while(receive(false)) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(20));if(receive(false)) return 8;
        const u64 oneshot=ps3_system_time_us()+20000;
        if(call(73,id,oneshot,0) || !receive(true) || vm_read64(0x32018)!=oneshot ||
           ps3_system_time_us()<oneshot || receive(false)) return 9;
        const auto child=guest_process_create();
        if(!child || !guest_process_bind(child) || call(74,id)!=(u32)CELL_ESRCH ||
           call(71,id)!=(u32)CELL_ESRCH || !guest_process_bind(0) || !guest_process_destroy(child)) return 10;
        const auto generation=sys_event_queue_generation(queue);
        if(call(129,queue,0) || sys_event_queue_create_direct(0,8)!=queue ||
           sys_event_queue_generation(queue)==generation || call(73,id,ps3_system_time_us()+20000,0)) return 11;
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        if(receive(false) || call(76,id)!=(u32)CELL_ENOTCONN || call(75,id,queue,0xDEADBEEF)) return 16;
        if(call(73,id,ps3_system_time_us()+20000,0) || !receive(true) || vm_read64(0x32000)!=0xDEADBEEF) return 17;
        if(call(76,id) || call(76,id)!=(u32)CELL_ENOTCONN || call(71,id)) return 18;
        // Concurrent allocation must publish distinct IDs into the calling process.
        std::atomic<unsigned> failures{};std::thread workers[4];
        for(unsigned i=0;i<4;++i) workers[i]=std::thread([&,i] {if(call(70,0x33000+i*4)) ++failures;});
        for(auto& t:workers) t.join();
        if(failures) return 12;
        for(unsigned i=0;i<4;++i) {
            const u32 value=vm_read32(0x33000+i*4);
            for(unsigned j=0;j<i;++j) if(value==vm_read32(0x33000+j*4)) return 13;
            if(call(71,value)) return 14;
        }
        if(call(129,queue,0)) return 15;
        vm_shutdown();puts("LV2 timers: real scheduled periodic/one-shot events, absolute base, endian payload, stop, lifecycle, errors, concurrent IDs and process ownership");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"timer_wait")) {
        ppu_context context{};
        for (uint64_t usec : {0,1,50,400,999,1000,2000}) {
            context.gpr[3]=usec;
            const auto start=std::chrono::steady_clock::now();
            if (sys_timer_usleep(&context) || std::chrono::steady_clock::now()-start<std::chrono::microseconds(usec)) return 1;
        }
        context.gpr[3]=UINT64_MAX;
        if ((int32_t)sys_timer_usleep(&context)!=(int32_t)CELL_EINVAL) return 2;
        // Syscall 142 counts whole seconds in the low word and keeps its argument.
        for (uint64_t seconds : {UINT64_C(0x500000000),UINT64_C(1)}) {
            context.gpr[3]=seconds;
            const auto begin=std::chrono::steady_clock::now();
            if (sys_timer_sleep(&context) || context.gpr[3]!=seconds) return 6;
            const auto spent=std::chrono::steady_clock::now()-begin;
            if (spent<std::chrono::seconds((uint32_t)seconds) || spent>std::chrono::milliseconds((uint32_t)seconds*1000+900)) return 7;
        }
        HANDLE probe=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE|SYNCHRONIZE);
        const bool high_resolution=probe!=nullptr;
        if (probe) CloseHandle(probe);
        auto cpu=[]() {
            FILETIME created{},exited{},kernel{},user{};
            if (!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user)) std::abort();
            return ((uint64_t(kernel.dwHighDateTime)<<32)|kernel.dwLowDateTime)+
                ((uint64_t(user.dwHighDateTime)<<32)|user.dwLowDateTime);
        };
        DWORD handles_before{},handles_after{};
        if (!GetProcessHandleCount(GetCurrentProcess(),&handles_before)) return 3;
        const auto cpu_before=cpu();
        const auto start=std::chrono::steady_clock::now();
        for (unsigned i=0;i<512;++i) {
            context.gpr[3]=400;
            if (sys_timer_usleep(&context)) return 4;
        }
        const auto wall=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
        const auto used=(cpu()-cpu_before)/10;
        if (!GetProcessHandleCount(GetCurrentProcess(),&handles_after) || handles_before!=handles_after) return 5;
        std::printf("512 short waits: wall=%lldus thread_cpu=%lluus high_resolution=%d; deadlines and handle lifetime verified\n",
            (long long)wall,(unsigned long long)used,high_resolution);
        return high_resolution && used>(uint64_t)wall/2 ? 9 : 0;
    }
    if (argc==2 && !strcmp(argv[1],"gcm_fifo_wake")) {
        const uint32_t control=VM_RSX_CONTEXT_BASE+0x40;
        if (vm_init() || vm_commit(control,0x1000) ||
            !cellGcm_syscall_bind_context(control,VM_RSX_CONTEXT_BASE+0x200000)) return 1;
        const HANDLE kick=(HANDLE)cellGcm_fifo_kick_event();
        if (!kick) return 2;
        ppu_gcm_pump();
        if (WaitForSingleObject(kick,0)!=WAIT_TIMEOUT) return 3;
        vm_write32(control,0x100);vm_write32(control+8,0x12345678);
        (void)WaitForSingleObject(kick,0);
        ppu_gcm_pump();
        if (WaitForSingleObject(kick,0)!=WAIT_OBJECT_0 || vm_read32(control)!=0x100 ||
            vm_read32(control+4) || vm_read32(control+8)!=0x12345678) return 4;
        const auto child=guest_process_create();
        if (!child || !guest_process_bind(child)) return 5;
        ppu_gcm_pump();
        if (WaitForSingleObject(kick,0)!=WAIT_TIMEOUT || !guest_process_bind(0) || !guest_process_destroy(child)) return 6;
        vm_write32(control+4,0x100);ppu_gcm_pump();
        if (WaitForSingleObject(kick,0)!=WAIT_TIMEOUT) return 7;
        vm_shutdown();puts("Original GCM DMA pending work wakes its existing FIFO owner; empty queues and private processes do not");return 0;
    }
#endif
    if (argc==3 && !strcmp(argv[1],"memory_validation")) {
        if (vm_init()) return 1;
        uint8_t elf[232]={0x7F,'E','L','F',2,2};
        auto be=[&](unsigned at,uint64_t value,unsigned count) {
            for(unsigned i=0;i<count;++i) elf[at+i]=uint8_t(value>>(8*(count-1-i)));
        };
        be(24,0x80000,8);be(32,64,8);be(54,56,2);be(56,3,2);
        const uint32_t starts[]={0x80010,0x60000,0x80000},sizes[]={0x20,0x10,0x18};
        for(unsigned i=0;i<3;++i) {
            const unsigned ph=64+56*i;
            be(ph,1,4);be(ph+8,sizeof elf,8);be(ph+16,starts[i],8);be(ph+40,sizes[i],8);
        }
        if (ppu_load_elf_memory(elf,sizeof elf)!=0x80000) return 7;
        for(uint32_t start:{0x5FFFFu,0x60000u,0x6000Fu,0x60010u,0x7FFFFu,0x80000u,0x80017u,0x8002Fu,0x80030u})
            for(uint32_t size:{1u,2u,0x10u,0x20u,0x20010u}) {
                const uint64_t end=uint64_t(start)+size;
                const bool expected=(start>=0x60000 && end<=0x60010) || (start>=0x80000 && end<=0x80030);
                if (bool(sys_memory_range_backed(start,size))!=expected) return 8;
            }
        if (ppu_load_elf(argv[2])!=0x20000 || sys_memory_range_backed(0x80000,1)) return 9;
        lv2_init_syscalls();ppu_thread_register_main();
        if (!ppu_register_image_region(0x70000,0x10) || !ppu_register_image_region(0x50000,0x20) ||
            !ppu_register_image_region(0x60000,0x10) || !sys_memory_range_backed(0x70000,0x10) ||
            sys_memory_range_backed(0x5001F,2) || !ppu_unregister_image_region(0x60000,0x10) ||
            sys_memory_range_backed(0x60000,1) || !ppu_unregister_image_region(0x70000,0x10) ||
            sys_memory_range_backed(0x70000,1) || !sys_memory_range_backed(0x50000,0x20) ||
            !ppu_unregister_image_region(0x50000,0x20) || sys_memory_range_backed(0x50000,1)) return 10;
        for (unsigned i=0;i<4;++i) {
            const uint32_t address=0xA0000+i*0x10000;
            if (!ppu_register_image_region(address,0x10)) return 15;
            bool valid=false;
            std::thread([&] { valid=sys_memory_range_backed(address,0x10) &&
                !sys_memory_range_backed(address-1,2) && !sys_memory_range_backed(address+0xF,2) &&
                !sys_memory_range_backed(address-0x10000,1); }).join();
            if (!valid || !ppu_unregister_image_region(address,0x10)) return 16;
            std::thread([&] { valid=!sys_memory_range_backed(address,1); }).join();
            if (!valid) return 17;
        }
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        if (!ps3_native_guest_range_backed(0x20010,4) ||
            !ps3_native_guest_range_backed(0x3FFF0,16) ||
            ps3_native_guest_range_backed(0x3FFF0,32) ||
            ps3_native_guest_range_backed(0xFFFFFFFF,2) ||
            ps3_native_guest_range_backed(VM_HLE_HEAP_BASE-4,8) ||
            ps3_native_guest_range_backed(VM_HLE_HEAP_BASE+VM_HLE_HEAP_SIZE,4)) return 2;
        ppu_context c{};c.thread_id=1;c.gpr[3]=0x10000;c.gpr[4]=0x200;c.gpr[5]=0x31000;
        if (sys_memory_allocate(&c)) return 3;
        const auto allocation=vm_read32(0x31000);
        if (!allocation || !ps3_native_guest_range_backed(allocation,0x10000) ||
            ps3_native_guest_range_backed(allocation+0xFFFF,2)) return 4;
        c.gpr[3]=0x10000;
        if (sys_memory_allocate(&c)) return 11;
        const auto next=vm_read32(0x31000);
        if (next!=allocation+0x10000 || !sys_memory_range_backed(allocation+0xFFFF,2) ||
            !sys_memory_range_backed(next,0x10000)) return 12;
        const auto child=guest_process_create();
        if (!child || !guest_process_bind(child) || sys_memory_range_backed(next,1) ||
            sys_memory_range_backed(0x20000,1) || !ppu_register_image_region(0x90000,0x10) ||
            !sys_memory_range_backed(0x90000,0x10) || !guest_process_bind(0) ||
            sys_memory_range_backed(0x90000,1) || !sys_memory_range_backed(next,1) ||
            !guest_process_destroy(child)) return 13;
        c.gpr[3]=allocation;
        if (sys_memory_free(&c) || ps3_native_guest_range_backed(allocation,4) ||
            sys_memory_range_backed(allocation+0xFFFF,2) || !sys_memory_range_backed(next,0x10000)) return 5;
        // Reusing the first slot must not hide the still-live allocation above it.
        c.gpr[3]=0x10000;
        if (sys_memory_allocate(&c)) return 15;
        const auto reused=vm_read32(0x31000);
        if (!sys_memory_range_backed(reused,0x10000) || !sys_memory_range_backed(next,0x10000)) return 16;
        c.gpr[3]=reused;
        if (sys_memory_free(&c) || sys_memory_range_backed(reused,1)) return 17;
        c.gpr[3]=next;
        if (sys_memory_free(&c) || sys_memory_range_backed(next,1)) return 14;
        g_ppu_main_stack_addr=VM_STACK_BASE;g_ppu_main_stack_size=0x10000;
        if (!ps3_native_guest_range_backed(VM_STACK_BASE+0xFFF0,16) ||
            ps3_native_guest_range_backed(VM_STACK_BASE+0xFFF0,32)) return 6;
        vm_shutdown();puts("Guest validation: original image, low/high stacks, allocation lifetime, gaps, heap boundaries and address overflow");return 0;
    }
#ifdef _WIN32
    if(argc==2 && !strcmp(argv[1],"trophy_authentication")) return own_trophy_test();
    if((argc==2 || argc==3) && !strcmp(argv[1],"trophy_unlock_direct")) {
        namespace fs=std::filesystem;
        extern void own_trophy_unlock_package();
        const bool external=argc==3;
        fs::path scratch,disc,hdd;
        if(!external) {
            const auto temporary=fs::weakly_canonical(fs::temp_directory_path());
            bool created=false;
            for(unsigned i=0;i<64 && !created;++i) {
                scratch=temporary/(L"ps3-native-trophy-unlock-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(i));
                created=fs::create_directory(scratch);
            }
            if(!created || scratch.parent_path()!=temporary || !scratch.is_absolute()) return 1;
            disc=scratch/"disc";hdd=scratch/"hdd";
            const auto resources=disc/"PS3_GAME"/"TROPDIR"/"NPWR00001_00";
            fs::create_directories(resources);fs::create_directory(hdd);
            std::ofstream file(resources/"TROPHY.TRP",std::ios::binary);
            const std::string bytes(8193,'Q');if(!file.write(bytes.data(),bytes.size())) return 2;file.close();
            if(_wputenv_s(L"PS3_VFS_ROOT",disc.c_str()) || _wputenv_s(L"PS3_HDD0_ROOT",hdd.c_str()) ||
               _putenv_s("PS3_VFS_DISC","present")) return 3;
        }
        if(vm_init()) return 4;
        own_trophy_unlock_package();uint8_t signature[160];own_trophy_signature(signature);
        SceNpCommunicationId identity{};memcpy(identity.data,"NPWR00001",9);
        SceNpTrophyContext context=0;SceNpTrophyHandle handle=0;
        if(sceNpTrophyCreateContextHost(&context,&identity,signature) || sceNpTrophyCreateHandleHost(&handle)) return 5;
        int32_t platinum=0x12345678;
        if(uint32_t(ps3_native_trophy_unlock_host(context,0,1,1,&platinum))!=0x80022906 ||
           uint32_t(ps3_native_trophy_unlock_host(context,4,1,1,&platinum))!=0x80022911 ||
           uint32_t(ps3_native_trophy_unlock_host(0,handle,1,1,&platinum))!=0x80022906 ||
           uint32_t(ps3_native_trophy_unlock_host(4,handle,1,1,&platinum))!=0x8002290A ||
           uint32_t(ps3_native_trophy_unlock_host(context,handle,1,1,&platinum))!=0x8002290E || platinum!=0x12345678) return 6;
        auto progress=[](void*,uint32_t,uint32_t,uint32_t){};
        if(ps3_native_trophy_register_host(context,handle,1,progress,nullptr)) return 7;
        char host[32768];if(!ps3_native_storage_translate("/dev_hdd0/.native-trophies/00000001/NPWR00001_00/state.bin",host,sizeof host,nullptr)) return 8;
        const auto state_path=fs::u8path(host);
        auto read=[&]() { std::ifstream file(state_path,std::ios::binary);return std::vector<uint8_t>(std::istreambuf_iterator<char>(file),{}); };
        auto tick=[](const std::vector<uint8_t>& bytes,unsigned id) { uint64_t value=0;for(unsigned i=0;i<8;++i) value=value<<8|bytes[64+8*id+i];return value; };
        if(external) {
            if(!strcmp(argv[2],"reload")) {
                std::array<uint8_t,128> unlocked{};std::array<uint64_t,128> times{};uint32_t count=0;
                ps3_native_trophy_install("NPWR00001_00",1,unlocked.data(),times.data(),&count,progress,nullptr);
                if(count!=3 || !unlocked[1] || !times[1]) return 9;
                puts("Native trophy V2 restored an actual durable nonzero unlock");return 0;
            }
            const uint32_t id=!strcmp(argv[2],"second")?2:1;
            if(!strcmp(argv[2],"user")) { ps3_native_trophy_unlock_host(context,handle,2,id,&platinum);return 10; }
            if(ps3_native_trophy_unlock_host(context,handle,1,id,&platinum)) return 11;
            puts("Native trophy direct unlock committed");return 0;
        }
        const auto initial=read();
        if(initial.size()!=88 || memcmp(initial.data(),"PS3NTRP1",8)) return 12;
        if(uint32_t(ps3_native_trophy_unlock_host(context,handle,1,-1,&platinum))!=0x80022920 ||
           uint32_t(ps3_native_trophy_unlock_host(context,handle,1,128,&platinum))!=0x80022920 ||
           uint32_t(ps3_native_trophy_unlock_host(context,handle,1,3,&platinum))!=0x8002292C ||
           uint32_t(ps3_native_trophy_unlock_host(context,handle,1,0,&platinum))!=0x80022914 ||
           read()!=initial || platinum!=0x12345678) return 13;
        CellRtcTick before{},after{};cellRtcGetCurrentTick(&before);
        if(ps3_native_trophy_unlock_host(context,handle,1,1,&platinum) || platinum!=-1) return 14;
        cellRtcGetCurrentTick(&after);const auto first=read();
        if(first.size()!=120 || memcmp(first.data(),"PS3NTRP2",8) || tick(first,0) || !tick(first,1) || tick(first,2) ||
           tick(first,1)<before.tick || tick(first,1)>after.tick) return 15;
        platinum=0x12345678;
        if(uint32_t(ps3_native_trophy_unlock_host(context,handle,1,1,&platinum))!=0x80022915 ||
           read()!=first || platinum!=0x12345678) return 16;
        if(ps3_native_trophy_destroy_context_host(context) || sceNpTrophyCreateContextHost(&context,&identity,signature) ||
           ps3_native_trophy_register_host(context,handle,1,progress,nullptr)) return 17;
        platinum=0x12345678;
        if(uint32_t(ps3_native_trophy_unlock_host(context,handle,1,1,&platinum))!=0x80022915 || read()!=first) return 18;
        if(ps3_native_trophy_unlock_host(context,handle,1,2,&platinum) || platinum!=0) return 19;
        const auto completed=read();
        if(completed.size()!=120 || !tick(completed,1) || !tick(completed,2) || tick(completed,0)!=tick(completed,2)+1000000) return 20;
        if(uint32_t(ps3_native_trophy_unlock_host(context,handle,1,0,&platinum))!=0x80022915 || read()!=completed) return 21;
        std::array<uint8_t,128> unlocked{};std::array<uint64_t,128> times{};uint32_t count=0;
        ps3_native_trophy_install("NPWR00001_00",2,unlocked.data(),times.data(),&count,progress,nullptr);
        if(count!=3 || unlocked[0] || unlocked[1] || unlocked[2] || read()!=completed) return 22;
        if(ps3_native_trophy_destroy_context_host(context) || ps3_native_trophy_destroy_handle_host(handle)) return 23;
        vm_shutdown();
        // Delete only the exact files/directories created under this fresh owned scratch.
        for(const auto* user:{"00000001","00000002"}) {
            const auto directory=hdd/".native-trophies"/user/"NPWR00001_00";
            if(!fs::remove(directory/"state.bin") || !fs::remove(directory/"resources.trp") ||
               !fs::remove(directory) || !fs::remove(directory.parent_path())) return 24;
        }
        if(!fs::remove(hdd/".native-trophies") || !fs::remove(hdd) ||
           !fs::remove(disc/"PS3_GAME/TROPDIR/NPWR00001_00/TROPHY.TRP") ||
           !fs::remove(disc/"PS3_GAME/TROPDIR/NPWR00001_00") || !fs::remove(disc/"PS3_GAME/TROPDIR") ||
           !fs::remove(disc/"PS3_GAME") || !fs::remove(disc) || !fs::remove(scratch)) return 25;
        puts("Native trophy unlock: ordinary RTC bounds, durable V2 reload, duplicate/error preservation, user isolation and parent-specific platinum +1s");return 0;
    }

#endif
    if(argc==2 && !strcmp(argv[1],"spu_direct_return")) {
        const auto saved_direct=g_spu_direct;
        for(int direct:{0,1}) {
            auto* c=new spu_context{};spu_context_init(c,0);c->steps=1;
            g_spu_direct=direct;direct_return_visits=0;
            for(unsigned i=0;i<32;++i) {
                c->host_depth++;c->drain_ret_pc=0x480;
                own_direct_return(c);spu_drain_call(c,0x480);
                c->host_depth--;c->drain_ret_pc=0;
                own_direct_continuation(c);
            }
            if(direct_return_visits!=32 || c->host_depth || g_spu_trampoline_fn) {
                std::fprintf(stderr,"direct=%d continuation visits=%u depth=%u\n",direct,direct_return_visits,c->host_depth);return 1;
            }
            // With no owning call, the same transfer must execute normally.
            own_direct_return(c);SPU_DRAIN(c);
            if(direct_return_visits!=33) return 2;
            c->host_depth=1;c->drain_ret_pc=0x480;
            own_direct_forward(c);spu_drain_call(c,0x480);
            if(direct_return_visits!=34) return 3;
            delete c;
        }
        g_spu_direct=saved_direct;
        puts("SPU direct return: exact owning continuation runs once with tail calls on/off; unowned transfer preserved");return 0;
    }
    if(argc==2 && !strcmp(argv[1],"spu_irq_return")) {
        spu_begin_image(722);spu_register_function(0x100,own_irq_handler);
        spu_register_function(0x240,own_irq_resume);spu_begin_image(0);
        for(unsigned mode:{0u,1u,2u}) {
            const unsigned depth=mode?1:0;
            auto* c=new spu_context{};spu_context_init(c,0);c->image_id=722;
            // bra 0x100, an ordinary original-style LS interrupt vector.
            spu_ls_write32(c,0,0x30002000);c->gpr[1]._u32[0]=0x3F000;c->ls[0x900]=0x5A;
            c->gpr[5]._u32[0]=0xCAFEBABE;c->irq_gpr[5]._u32[0]=0xDEADBEEF;
            c->gpr[6]._u32[0]=mode==2;
            c->int_enable=1;c->event_status=c->event_mask=0x400;
            irq_test_depth=depth;irq_test_resumes=irq_test_errors=0;
            const auto halted=spu_run_with_halt(own_irq_outer,c);
            if(!halted || irq_test_resumes!=(depth?32u:1u) || irq_test_errors) {
                std::fprintf(stderr,"SPU IRQ depth=%u resumes=%u errors=%u\n",depth,irq_test_resumes,irq_test_errors);
                return 1;
            }
            delete c;
        }
        puts("SPU IRQ: nested and driver returns abandon handler frames and preserve original guest registers");return 0;
    }
    if(argc==2 && !strcmp(argv[1],"spu_stack_reset")) {
        spu_register_stack_reset_entry(0x808,720);
        for(int image=720;image<=721;++image) {
            spu_begin_image(image);
            spu_register_function(0x808,image==720?own_reset_target:own_other_reset_target);
            spu_register_function(0x80C,own_reset_target);
        }
        spu_begin_image(0);
        for(unsigned test=0;test<3;++test) {
            auto* c=new spu_context{};spu_context_init(c,0);
            c->image_id=test==1?721:720;c->pc=test==2?0x80C:0x808;
            c->gpr[7]._u32[0]=0x12345678;c->ls[0x900]=0x5A;
            reset_expected_depth=test?3:0;reset_entries=reset_stale=0;
            if(!spu_run_with_halt(own_reset_outer,c) || reset_entries!=1 || reset_stale) return 1;
            delete c;
        }
        puts("SPU stack reset: exact resolved entry, unchanged guest state, abandoned host frames");return 0;
    }
    if(argc==2 && !strcmp(argv[1],"cond_ipc")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        ppu_context c{};c.thread_id=40;c.gpr[1]=0x3FF00;
        auto call=[&](u32 n,u64 a,u64 b=0,u64 d=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        vm_write32(0x31000,1);vm_write32(0x31004,0x20);vm_write32(0x31008,0x100);vm_write32(0x3100C,0x2000);
        vm_write64(0x31010,0xABC001);vm_write32(0x31018,1);
        if(call(100,0x31100,0x31000)) return 2;
        const u32 mutex=vm_read32(0x31100);
        vm_write32(0x31018,3);
        if(call(100,0x31104,0x31000)) return 3;
        const u32 imported_mutex=vm_read32(0x31104);
        if(imported_mutex==mutex) return 4;
        vm_write32(0x31200,0x100);vm_write32(0x31204,2);vm_write64(0x31208,0xABC002);
        vm_write32(0x31108,0x1234);
        if(call(105,0x31108,mutex,0x31200)!=(u32)CELL_ESRCH || vm_read32(0x31108)!=0x1234 || g_sys_mutexes[mutex-1].cond_count) return 5;
        vm_write32(0x31204,1);
        if(call(105,0x31108,mutex,0x31200)) return 6;
        const u32 root=vm_read32(0x31108);
        if(call(105,0x3110C,mutex,0x31200)!=(u32)CELL_EEXIST || g_sys_mutexes[mutex-1].cond_count!=1) return 7;
        vm_write32(0x31204,2);
        if(call(105,0x3110C,imported_mutex,0x31200)) return 8;
        const u32 imported=vm_read32(0x3110C);
        if(imported==root || g_sys_mutexes[mutex-1].cond_count!=1) return 9;
        void* service=sys_mutex_service_try_lock(imported_mutex);
        if(!service || call(103,mutex)!=(u32)CELL_EBUSY || call(104,imported_mutex)!=(u32)CELL_EPERM ||
           sys_mutex_service_try_lock(mutex)) return 17;
        std::atomic<bool> attempting{false},acquired{false},release{false};
        std::atomic<u32> service_status{0xFFFFFFFF};
        std::thread contender([&] {
            ppu_context w{};w.thread_id=42;w.gpr[1]=0x3FD00;w.gpr[3]=imported_mutex;w.gpr[4]=200000;
            attempting=true;service_status=(u32)sys_mutex_lock(&w);
            if(service_status==0) {
                acquired=true;
                while(!release) std::this_thread::yield();
                w.gpr[3]=imported_mutex;if(sys_mutex_unlock(&w)) std::abort();
            }
        });
        while(!attempting) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const bool entered_during_service=acquired.load();
        sys_mutex_service_unlock(service);
        for(unsigned i=0;i<1000 && (service_status==0xFFFFFFFF || (!service_status && !acquired));++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        // A service cannot bypass a guest owner, and releasing a service wakes
        // the existing guest wait queue rather than a separate host-only lock.
        void* stolen=acquired ? sys_mutex_service_try_lock(mutex) : nullptr;
        if(stolen) sys_mutex_service_unlock(stolen);
        release=true;contender.join();
        if(entered_during_service || !acquired || service_status!=0 || stolen) return 18;
        service=sys_mutex_service_try_lock(mutex);
        if(!service) return 19;
        sys_mutex_service_unlock(service);
        if(call(106,root) || call(108,root)!=(u32)CELL_ESRCH || call(108,imported)) return 10;
        std::atomic<bool> ready{false};std::atomic<u32> status{0xFFFFFFFF};
        std::thread waiter([&] {
            ppu_context w{};w.thread_id=41;w.gpr[1]=0x3FE00;w.gpr[3]=mutex;
            if(sys_mutex_lock(&w)) { ready=true;return; }
            ready=true;w.gpr[3]=imported;w.gpr[4]=1000000;
            status=(u32)sys_cond_wait(&w);w.gpr[3]=mutex;sys_mutex_unlock(&w);
        });
        while(!ready) std::this_thread::yield();
        for(unsigned i=0;i<1000 && status==0xFFFFFFFF;++i) {
            if(call(108,imported)) { waiter.join();return 11; }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        waiter.join();if(status!=0) return 12;
        if(call(106,imported) || call(106,imported)!=(u32)CELL_ESRCH || g_sys_mutexes[mutex-1].cond_count) return 13;
        vm_write32(0x31204,3);vm_write64(0x31208,0xABC003);
        if(call(105,0x31110,mutex,0x31200)) return 14;
        const u32 created=vm_read32(0x31110);
        if(call(105,0x31114,imported_mutex,0x31200)) return 15;
        const u32 opened=vm_read32(0x31114);
        if(call(106,created) || call(106,opened) || call(101,imported_mutex) || call(101,mutex)) return 16;
        puts("Named LV2 conditions: shared host/guest mutex handoff, retained parent, distinct references, shared wakeup, stale rejection");return 0;
    }
    if((argc==2 || argc==3) && !strcmp(argv[1],"sysutil_service")) {
        if(argc==3 && !strcmp(argv[2],"shutdown") && std::atexit(sysutil_retire_transport)) return 143;
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ps3_native_sysutil_start();
        ppu_context c{};c.thread_id=ppu_thread_register_main_priority(1000);c.gpr[1]=0x3FF00;
        auto invoke=[&](u32 n,u64 a,u64 b,u64 d,u64 e) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        constexpr u64 key=UINT64_C(0x8006040000000401);
        vm_write32(0x31000,0xABCD);
        if(invoke(332,key,0x20000,0x200,0x31000)!=(u32)CELL_EPERM || vm_read32(0x31000)!=0xABCD) return 2;
        if(invoke(332,key+1,0x10000,0x200,0x31000)!=(u32)CELL_ESRCH) return 3;
        if(invoke(332,key,0x10000,0x200,0x31000)) return 4;
        const u32 id=vm_read32(0x31000);
        if(invoke(332,key,0x10000,0x200,0x31004) || vm_read32(0x31004)!=id) return 5;
        if(invoke(330,0x10000000,0,0,0x31008)) return 6;
        const u32 base=vm_read32(0x31008);
        if(invoke(337,base,id,0x40000,0x3100C) || vm_read32(0x3100C)!=base) return 7;
        for(u32 i=0;i<0x10000;++i) if(vm_read8(base+i)) return 8;
        vm_write32(base+12,0x12345678);
        if(invoke(332,key,0x10000,0x200,0x31004) || vm_read32(base+12)!=0x12345678) return 9;
        vm_write32(0x31400,2);vm_write32(0x31404,0x20);
        vm_write32(0x31408,0x100);vm_write32(0x3140C,0x2000);
        vm_write64(0x31410,UINT64_C(0x8006010000000110));vm_write32(0x31418,2);
        vm_write32(0x31500,0xABCD);
        if(invoke(100,0x31500,0x31400,0,0)!=(u32)CELL_ESRCH || vm_read32(0x31500)!=0xABCD) return 140;
        if(invoke(332,UINT64_C(0x8006010000000010),0x10000,0x200,0x31004)) return 10;
        const u32 transport=vm_read32(0x31004);
        if(invoke(337,base,transport,0x40000,0x3100C)) return 11;
        u32 mapped=vm_read32(0x3100C);
        if(mapped==base) return 12;
        for(u32 bank=0;bank<2;++bank) {
            const u32 address=mapped+bank*0x8000;
            if(vm_read32(address)!=0x400 || vm_read32(address+4)!=0x7C00) return 13;
            for(u32 i=8;i<0x8000;++i) if(vm_read8(address+i)) return 14;
        }
        // Original callback initialization opens the server's named pair.
        // Closing imports must leave the session roots available to reopen.
        if(invoke(100,0x31500,0x31400,0,0)) return 141;
        const u32 callback_mutex=vm_read32(0x31500);
        vm_write32(0x31440,0x100);vm_write32(0x31444,2);
        vm_write64(0x31448,UINT64_C(0x8006010000000111));
        if(invoke(105,0x31504,callback_mutex,0x31440,0)) return 142;
        const u32 callback_cond=vm_read32(0x31504);
        if(invoke(102,callback_mutex,0,0,0) || invoke(108,callback_cond,0,0,0) ||
           invoke(104,callback_mutex,0,0,0) || invoke(106,callback_cond,0,0,0) ||
           invoke(101,callback_mutex,0,0,0)) return 143;
        if(invoke(100,0x31500,0x31400,0,0) || invoke(101,vm_read32(0x31500),0,0,0)) return 144;
        const char* connection_mode=argc==3 ? argv[2] : "";
        const u32 callback_queue=!strcmp(connection_mode,"command_no_queue") ? 0 :
            sys_event_queue_create_direct(UINT64_C(0x8006010000000100),!strcmp(connection_mode,"basic_full") ? 1 : 127);
        if(!callback_queue && strcmp(connection_mode,"command_no_queue")) return 145;
        auto connect_bank=[&](unsigned bank) {
            const u32 address=mapped+bank*0x8000;
            vm_write32(0x31400,2);vm_write32(0x31404,0x20);vm_write32(0x31408,0x100);vm_write32(0x3140C,0x2000);
            vm_write64(0x31410,UINT64_C(0x8006010000000020)|bank);vm_write32(0x31418,2);
            if(invoke(100,0x31500,0x31400,0,0)) return false;
            const auto mutex=vm_read32(0x31500);
            vm_write32(0x31440,0x100);vm_write32(0x31444,2);vm_write64(0x31448,UINT64_C(0x8006010000000030)|bank);
            if(invoke(105,0x31504,mutex,0x31440,0)) return false;
            const auto condition=vm_read32(0x31504);
            u8 packet[176]{};
            auto put=[&](u32 off,u32 value) { for(unsigned j=0;j<4;++j) packet[off+j]=u8(value>>(24-j*8)); };
            const u32 length=bank ? 112 : 176,strings=bank ? 96 : 144;
            memcpy(packet,"CMND",4);put(4,0x110);put(8,64);put(12,bank ? 28 : 76);
            put(16,strings);put(24,strings);put(28,bank ? 8 : 22);
            for(u32 off:{32u,40u,48u}) put(off,length);
            for(u32 off:{72u,76u,80u,84u,88u}) put(off,UINT32_MAX);
            memcpy(packet+strings,"connect\0port\0pid\0mcid",bank ? 8 : 22);
            if(!bank) {
                put(68,3);put(92,8);put(96,1);put(100,!strcmp(connection_mode,"command_bad_port") ? 4 : 0);
                put(108,13);put(112,1);put(116,uint32_t(sys_process_getpid())+!strcmp(connection_mode,"command_bad_pid"));
                put(124,17);put(128,1);put(132,!strcmp(connection_mode,"command_container") ? 1 : UINT32_MAX);
                if(!strcmp(connection_mode,"command_malformed")) put(128,6);
            }
            if(invoke(102,mutex,0,0,0)) return false;
            memcpy(vm_base+address+0x400,packet,length);
            vm_write32(address+8,length);vm_write32(address+12,0);vm_write32(address+16,length);
            vm_write32(address+20,2);vm_write32(address+24,1);
            if(invoke(108,condition,0,0,0) || invoke(104,mutex,0,0,0)) return false;
            bool received=false;
            for(unsigned retry=0;retry<2000;++retry) {
                if(invoke(102,mutex,0,0,0)) return false;
                if(vm_read32(address+24)==2) {
                    const auto offset=vm_read32(address+12);
                    received=vm_read32(address+16)==128 && vm_read32(address+0x400+offset)==0x434D4E44 &&
                        vm_read32(address+0x400+offset+100)==0;
                    for(u32 off=8;off<=24;off+=4) vm_write32(address+off,0);
                    if(invoke(104,mutex,0,0,0)) return false;
                    break;
                }
                if(invoke(104,mutex,0,0,0)) return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return !invoke(106,condition,0,0,0) && !invoke(101,mutex,0,0,0) && received;
        };
        if(!strcmp(connection_mode,"command_second_bank")) { connect_bank(1);return 146; }
        if(!connect_bank(0) || !connect_bank(1)) return 147;
        bool attached=false;
        for(const auto& port:g_sys_event_ports) if(port.active && port.connected_queue==int32_t(callback_queue)) attached=true;
        if(!attached) return 148;
        if(!strcmp(connection_mode,"command_repeat")) { connect_bank(0);return 149; }
        if(!strcmp(connection_mode,"command_connect")) return 0;
        if(!strncmp(connection_mode,"music_",6) || !strncmp(connection_mode,"netctl_",7) || !strncmp(connection_mode,"lookup_",7)) {
            const bool netctl=!strncmp(connection_mode,"netctl_",7);
            const bool lookup=!strncmp(connection_mode,"lookup_",7);
            const bool music_status=!strncmp(connection_mode,"music_status",12);
            synthetic_video_ready=-1;
            const unsigned bank=!strcmp(connection_mode,"music_wrong_bank") || !strcmp(connection_mode,"netctl_wrong_bank") || !strcmp(connection_mode,"lookup_wrong_bank") ? 1 : 0;
            const u32 address=mapped+bank*0x8000;
            vm_write32(0x31400,2);vm_write32(0x31404,0x20);vm_write32(0x31408,0x100);vm_write32(0x3140C,0x2000);
            vm_write64(0x31410,UINT64_C(0x8006010000000020)|bank);vm_write32(0x31418,2);
            if(invoke(100,0x31500,0x31400,0,0)) return 150;
            const auto mutex=vm_read32(0x31500);
            vm_write32(0x31440,0x100);vm_write32(0x31444,2);vm_write64(0x31448,UINT64_C(0x8006010000000030)|bank);
            if(invoke(105,0x31504,mutex,0x31440,0)) return 151;
            const auto condition=vm_read32(0x31504);
            for(unsigned pass=0;pass<(lookup?6u:3u);++pass) {
                const bool enabled=pass!=0;
                if(music_status && cellSysutilSetBgmPlaybackPolicyHost(unsigned(enabled))) return 158;
                if(music_status) {
                    if(!strcmp(connection_mode,"music_status_unbacked"))
                        cellSysutilGetBgmPlaybackStatus(reinterpret_cast<s32*>(uintptr_t(0x3FFFF)));
                    memset(vm_base+0x31600,0xA5,40);
                    if(cellSysutilGetBgmPlaybackStatus(nullptr)!=(s32)CELL_SYSUTIL_ERROR_TYPE ||
                       cellSysutilGetBgmPlaybackStatus(reinterpret_cast<s32*>(uintptr_t(0x31604)))) return 159;
                    for(unsigned byte=0;byte<40;++byte) {
                        const u8 expected=byte<4 || byte>=36 ? 0xA5 : byte==4?1:byte==5?u8(!enabled):byte<22?0xFF:0;
                        if(vm_read8(0x31600+byte)!=expected) return 160;
                    }
                }
                u8 packet[128]{};
                auto put=[&](u32 offset,u32 value) { for(unsigned j=0;j<4;++j) packet[offset+j]=u8(value>>(24-j*8)); };
                const char* verb=music_status ? "BgmPlaybackGetStatus" : !strcmp(connection_mode,"music_unknown") ? "BgmPlaybackEnableX" :
                    enabled ? "BgmPlaybackEnable" : "BgmPlaybackDisable";
                memcpy(packet,"MUSC",4);put(4,0x110);put(8,64);put(12,28);put(16,96);put(24,96);put(28,u32(strlen(verb)+1));
                for(u32 offset:{32u,40u,48u}) put(offset,128);
                for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                strcpy((char*)packet+96,verb);
                if(!strcmp(connection_mode,"music_status_attribute")) put(68,1);
                if(!strcmp(connection_mode,"music_status_attachment")) { put(48,112);put(52,16); }
                if(netctl) {
                    memset(packet,0,sizeof packet);memcpy(packet,"NTCL",4);
                    put(4,0x110);put(8,64);put(12,44);put(16,112);put(24,112);put(28,9);put(68,1);
                    for(u32 offset:{32u,40u,48u}) put(offset,128);
                    for(u32 offset:{72u,76u,80u,84u,88u,92u}) put(offset,UINT32_MAX);
                    strcpy((char*)packet+112,!strcmp(connection_mode,"netctl_unknown")?"setstate":"getstate");
                    if(!strcmp(connection_mode,"netctl_attribute")) put(92,0);
                    if(!strcmp(connection_mode,"netctl_attachment")) { put(48,112);put(52,16); }
                }
                const u32 lookup_status=pass==0 || pass==4 ? 0x8002A102u : pass==2 ? 0x8002A101u : 0;
                if(lookup) {
                    memset(packet,0,sizeof packet);memcpy(packet,"NPLU",4);
                    put(4,0x110);put(8,64);put(12,28);put(16,96);put(24,96);put(28,14);
                    for(u32 offset:{32u,40u,48u}) put(offset,128);
                    for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                    strcpy((char*)packet+96,pass==0 || pass==3 || pass==4?"c7yLookupTerm":"c7yLookupInit");
                    if(!strcmp(connection_mode,"lookup_unknown")) strcpy((char*)packet+96,"c7yLookupPing");
                    if(!strcmp(connection_mode,"lookup_attribute")) put(68,1);
                    if(!strcmp(connection_mode,"lookup_attachment")) { put(48,112);put(52,16); }
                }
                if(invoke(102,mutex,0,0,0)) return 152;
                memcpy(vm_base+address+0x400,packet,sizeof packet);
                vm_write32(address+8,128);vm_write32(address+12,0);vm_write32(address+16,128);
                vm_write32(address+20,2);vm_write32(address+24,1);
                if(invoke(108,condition,0,0,0) || invoke(104,mutex,0,0,0)) return 153;
                bool received=false;
                for(unsigned retry=0;retry<2000;++retry) {
                    if(invoke(102,mutex,0,0,0)) return 154;
                    if(vm_read32(address+24)==2) {
                        const auto offset=vm_read32(address+12);
                        const auto response=address+0x400+offset;
                        received=vm_read32(address+16)==(music_status?176u:128u) && vm_read32(response)==(lookup?0x4E504C55u:netctl?0x4E54434Cu:0x4D555343u) &&
                            vm_read32(response+100)==(lookup?lookup_status:netctl?0x80130121u:0u);
                        if(netctl || lookup) {
                            received=received && vm_read32(response+12)==44 && vm_read32(response+68)==1 &&
                                vm_read32(response+28)==7 && !memcmp(vm_base+response+112,"result",7) && !vm_read32(response+52);
                        } else received=received && cellSysutilGetBgmPlaybackPolicyHost()==unsigned(enabled);
                        if(music_status) {
                            received=received && vm_read32(response+12)==60 && vm_read32(response+68)==2 &&
                                vm_read32(response+28)==14 && vm_read32(response+52)==32 && vm_read32(response+108)==7 &&
                                vm_read32(response+112)==6 && !vm_read32(response+116) && vm_read32(response+120)==32 &&
                                !memcmp(vm_base+response+128,"result\0status",14);
                            for(unsigned byte=0;byte<32;++byte) {
                                const u8 expected=byte==0?1:byte==1?u8(!enabled):byte<18?0xFF:0;
                                received=received && vm_read8(response+144+byte)==expected;
                            }
                        }
                        for(u32 field=8;field<=24;field+=4) vm_write32(address+field,0);
                    }
                    if(invoke(104,mutex,0,0,0)) return 155;
                    if(received) break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                if(!received) return 156;
            }
            if(invoke(106,condition,0,0,0) || invoke(101,mutex,0,0,0)) return 157;
            puts(lookup?"NPLU offline service lifecycle: uninitialized term, init, duplicate, term, repeated term and reinitialize; no online result":
                netctl?"NTCL unavailable provider: original error, no state payload, repeated bounded replies without video dependency":
                "MUSC policy: disable/enable/idempotence, shared state, bounded original reply and no video dependency");return 0;
        }
        if(argc==3) {
            const bool unknown=!strcmp(argv[2],"request"),pending=!strcmp(argv[2],"pending");
            const bool failed=!strcmp(argv[2],"failed");
            const bool state=!strcmp(argv[2],"state"),state_error=!strcmp(argv[2],"state_error");
            const bool audio_state=!strncmp(argv[2],"audio_state",11);
            const bool audio_count=!strncmp(argv[2],"audio_count",11);
            const bool audio_info=!strncmp(argv[2],"audio_info",10);
            const bool audio_config=!strcmp(argv[2],"audio_config");
            const bool request_wrap=!strcmp(argv[2],"device_request_wrap"),reply_wrap=!strcmp(argv[2],"device_reply_wrap");
            const bool device=!strcmp(argv[2],"device") || request_wrap || reply_wrap;
            const bool bad_payload=!strcmp(argv[2],"bad_payload");
            const bool configure=!strncmp(argv[2],"configure",9),wrong_verb=!strcmp(argv[2],"wrong_verb");
            const bool gamma=!strncmp(argv[2],"gamma",5);
            const bool unsupported=configure && strcmp(argv[2],"configure");
            const bool cache_clear=!strncmp(argv[2],"cache_clear",11);
            const bool cache=!strncmp(argv[2],"cache",5),cache_wrong_bank=!strcmp(argv[2],"cache_wrong_bank") || !strcmp(argv[2],"cache_clear_wrong_bank");
            const bool cache_bad=cache && !cache_clear && strcmp(argv[2],"cache_mount") && strcmp(argv[2],"cache_relay");
            const bool game=!strncmp(argv[2],"game",4),game_error=!strcmp(argv[2],"game_error");
            const bool game_string=!strncmp(argv[2],"game_string",11);
            const bool game_metadata=!strcmp(argv[2],"game_string_metadata");
            const bool game_patch=!strcmp(argv[2],"game_patch");
            const bool game_string_bad=game_string && !game_metadata && strcmp(argv[2],"game_string");
            const bool game_create=!strncmp(argv[2],"game_create",11);
            const bool game_create_bad=game_create && strcmp(argv[2],"game_create");
            const bool game_data=!strncmp(argv[2],"game_data",9),game_data_busy=!strcmp(argv[2],"game_data_busy");
            const bool game_data_escape=!strcmp(argv[2],"game_data_escape"),game_data_bad=!strcmp(argv[2],"game_data_malformed");
            const bool game_busy=!strcmp(argv[2],"game_busy"),game_malformed=!strcmp(argv[2],"game_malformed");
            const bool game_close=!strncmp(argv[2],"game_close",10),game_unopened=!strcmp(argv[2],"game_close_unopened");
            const bool np=!strncmp(argv[2],"np_",3),np_cycle=!strcmp(argv[2],"np_cycle"),np_unknown=!strcmp(argv[2],"np_unknown");
            const bool np_status=!strcmp(argv[2],"np_status");
            const bool np_subject=!strncmp(argv[2],"np_subject",10);
            const bool np_subject_bad=!strcmp(argv[2],"np_subject_malformed");
            const bool np_cached=!strncmp(argv[2],"np_cached",9);
            const bool basic_full=!strcmp(argv[2],"basic_full");
            const bool username=!strncmp(argv[2],"username",8);
            const bool magnetometer=!strcmp(argv[2],"magnetometer");
            const bool confirm_button=!strcmp(argv[2],"confirm_button");
            const bool rumble=!strcmp(argv[2],"rumble") || magnetometer || confirm_button;
            const bool language=!strncmp(argv[2],"lang_",5);
            const u32 language_id=language ? u32(std::strtoul(argv[2]+5,nullptr,16)) : 0;
            const bool username_bad=username && strcmp(argv[2],"username") && strcmp(argv[2],"username_missing");
            const bool user_list=!strncmp(argv[2],"user_list",9),user_list_bad=!strcmp(argv[2],"user_list_unknown");
            const bool trophy=!strncmp(argv[2],"trophy",6);
            const bool save_owner=!strncmp(argv[2],"save_owner",10);
            const bool save_read=save_owner && std::strstr(argv[2],"_read");
            const bool save_type1=save_owner && std::strstr(argv[2],"_type1");
            const u32 save_owner_type=save_type1?1:std::strstr(argv[2],"_type2")?2:
                std::strstr(argv[2],"_type3")?3:std::strstr(argv[2],"_type4")?4:0;
            const u32 save_option=save_owner && std::strstr(argv[2],"_v2") ? 0x202:0x102;
            const bool save_abort=save_owner && !strncmp(argv[2],"save_owner_stat_abort",21);
            const bool save_done=save_owner && std::strstr(argv[2],"_done");
            const bool save_open=save_owner && std::strstr(argv[2],"_open");
            const bool save_write=save_open && std::strstr(argv[2],"_write");
            const bool save_zero=save_write && std::strstr(argv[2],"_zero");
            const bool save_full=(save_write || save_read) && std::strstr(argv[2],"_full");
            const bool save_commit=save_write && std::strstr(argv[2],"_commit");
            const bool save_secure=save_write && std::strstr(argv[2],"_secure");
            const bool save_badkey=save_secure && std::strstr(argv[2],"_badkey");
            const u32 save_bytes=save_zero?0:save_full?0x7C00+17:51;
            const bool save_stat=!strncmp(argv[2],"save_owner_stat",15);
            const bool save_native=save_stat && std::strstr(argv[2],"_native");
            const bool save_load=!strncmp(argv[2],"save_owner_load",15) || save_stat;
            const bool save_list=save_load && std::strstr(argv[2],"_list");
            const bool save_list_native=save_list && std::strstr(argv[2],"_native");
            if(save_list_native) {
                std::array<uint8_t,1552> metadata{};memcpy(metadata.data(),"Own list fixture",17);memcpy(metadata.data()+1288,"PROFILE",8);
                auto saved=native_savedata::begin(1,"LIST00001",metadata.data());native_savedata::commit(*saved);
                if(std::strstr(argv[2],"_multiple")) {
                    saved=native_savedata::begin(1,"LIST00002",metadata.data());native_savedata::commit(*saved);
                }
            }
            const bool trophy_missing=!strcmp(argv[2],"trophy_missing"),trophy_bad=!strcmp(argv[2],"trophy_bad_signature");
            const bool trophy_term=!strncmp(argv[2],"trophy_term",11);
            const bool trophy_destroy_context=!strcmp(argv[2],"trophy_destroy_context");
            const bool trophy_destroy=!strcmp(argv[2],"trophy_destroy") || trophy_destroy_context;
            const bool trophy_handle=!strcmp(argv[2],"trophy_handle") || trophy_destroy;
            const bool trophy_unlock=!strncmp(argv[2],"trophy_unlock",13);
            const bool trophy_info=!strncmp(argv[2],"trophy_info",11);
            const bool trophy_state=!strncmp(argv[2],"trophy_state",12);
            const bool trophy_install=!strncmp(argv[2],"trophy_install",14);
            const bool trophy_status=!strncmp(argv[2],"trophy_status",13) || trophy_install || trophy_unlock;
            const bool trophy_space=!strncmp(argv[2],"trophy_space",12) || trophy_status || trophy_info || trophy_state;
            const bool trophy_malformed=!strcmp(argv[2],"trophy_overlap") || !strcmp(argv[2],"trophy_options") || !strcmp(argv[2],"trophy_status_options_invalid") || !strcmp(argv[2],"trophy_install_options_invalid");
            const bool second_bank=user_list || trophy || save_owner || (cache && !cache_wrong_bank) ||
                (game_create && strcmp(argv[2],"game_create_wrong_bank")) || game_patch;
            if(second_bank) mapped+=0x8000;
            const bool basic=!strncmp(argv[2],"basic_",6),basic_cycle=!strcmp(argv[2],"basic_cycle") || basic_full;
            const bool basic_bad=!strcmp(argv[2],"basic_malformed") || !strcmp(argv[2],"basic_overlap") || !strcmp(argv[2],"basic_legacy");
            const u32 basic_queue=basic_cycle ? callback_queue : 0;
            if(basic_cycle && !basic_queue) return 53;
            if(basic_full && sys_event_queue_push_generation(basic_queue,sys_event_queue_generation(basic_queue),1,2,3,4)) return 55;
            if(!unknown && !pending && !failed && !state && !state_error && !audio_state && !audio_count && !audio_info && !audio_config && !device && !bad_payload && !configure && !gamma && !wrong_verb && !game && !np && !basic && !username && !rumble && !language && !user_list && !trophy && !save_owner && !cache && strcmp(argv[2],"video") && strcmp(argv[2],"shutdown")) return 15;
            if(cache) { const u8 control[32]{};ppu_process_set_control(control,sizeof control); }
            if(game || cache) {
                cellGame_set_title_id(game_error ? "" : "TEST00001");
                if(game_metadata || game_patch) {
                    const auto* source=std::getenv("OWN_GAME_METADATA_SOURCE");
                    if(!source) return 144;
                    cellGame_init_from_paramsfo(source);
                    if(const auto* reload=std::getenv("OWN_GAME_METADATA_RELOAD")) cellGame_init_from_paramsfo(reload);
                }
                if((game_busy || game_data_busy || (game_close && !game_unopened)) && cellGameBootCheckHost(nullptr,nullptr,nullptr,nullptr)) return 35;
                if(game_create && cellGameDataCheckHost(3,"TEST00001-DATA",nullptr)!=2) return 147;
            }
            if(cache_clear && strcmp(argv[2],"cache_clear_unmounted")) {
                namespace fs=std::filesystem;
                const auto* backing=std::getenv("PS3_HDD1_ROOT");if(!backing) return 154;
                char path[32]{};if(ps3_native_cache_mount("own-cache",path,sizeof path)) return 155;
                const auto root=fs::u8path(backing),selected=root/"caches/TEST00001_own-cache";
                fs::create_directory(selected/"nested");
                { std::ofstream out(selected/"first");out<<"cache-one"; }
                { std::ofstream out(selected/"nested/second");out<<"cache-two"; }
                if(!strcmp(argv[2],"cache_clear_link")) {
                    std::error_code error;fs::create_hard_link(root/"outside",selected/"linked",error);
                    if(error) { std::fprintf(stderr,"fixture hard link unavailable: %s\n",error.message().c_str());return 77; }
                }
                if(!strcmp(argv[2],"cache_clear_foreign")) {
                    const auto process=guest_process_create();if(!process || !guest_process_bind(process)) return 156;
                    return ps3_native_cache_clear();
                }
                if(!strcmp(argv[2],"cache_clear_open")) {
                    static std::ifstream held;held.open(selected/"first");if(!held) return 157;
                }
            }
            vm_write32(0x31200,2);vm_write32(0x31204,0x20);vm_write32(0x31208,0x100);
            vm_write32(0x3120C,0x2000);vm_write64(0x31210,UINT64_C(0x8006010000000020)|unsigned(second_bank));
            vm_write32(0x31218,2);c.gpr[3]=0x31100;c.gpr[4]=0x31200;
            if(sys_mutex_create(&c)) return 16;
            const u32 mutex=vm_read32(0x31100);
            vm_write32(0x31240,0x100);vm_write32(0x31244,2);
            vm_write64(0x31248,UINT64_C(0x8006010000000030)|unsigned(second_bank));
            c.gpr[3]=0x31104;c.gpr[4]=mutex;c.gpr[5]=0x31240;
            if(sys_cond_create(&c)) return 17;
            const u32 condition=vm_read32(0x31104);
            if(!strcmp(argv[2],"shutdown")) { sysutil_retire_condition=condition;puts("Retiring the Sysutil VM after service shutdown");return 0; }
            u32 read_condition=0;
            if(save_write) {
                vm_write64(0x31248,UINT64_C(0x8006010000000041));
                c.gpr[3]=0x31108;c.gpr[4]=mutex;c.gpr[5]=0x31240;
                if(sys_cond_create(&c)) return 112;
                read_condition=vm_read32(0x31108);
            }
            synthetic_video_ready=pending ? -1 : failed ? 0 : 1;
            c.thread_id=1;c.gpr[3]=mutex;c.gpr[4]=0;
            if(sys_mutex_lock(&c)) return 18;
            u8 packet[2048]{};auto put=[&](u32 offset,u32 value) {
                for(u32 i=0;i<4;++i) packet[offset+i]=(u8)(value>>(24-i*8));
            };
            memcpy(packet,"PARA",4);put(4,0x110);put(8,64);put(12,88);
            put(16,160);put(24,160);put(28,21);put(32,192);put(40,192);put(48,192);put(52,16);
            put(68,1);for(u32 offset:{72u,76u,80u}) put(offset,UINT32_MAX);
            put(84,44);put(88,44);put(92,4);put(96,1);put(100,0x4B04);
            put(108,7);put(112,1);for(u32 offset:{120u,124u,128u,132u}) put(offset,UINT32_MAX);
            put(136,13);put(140,6);put(148,8);memcpy(packet+160,"get\0id\0param\0payload\0",21);
            if(state || state_error) { put(52,32);put(100,0x4B06);put(148,24); }
            if(audio_state) {
                put(52,32);put(100,0x4C07);put(148,28);
                if(!strcmp(argv[2],"audio_state_absent")) own_audio_output=0;
                if(!strcmp(argv[2],"audio_state_index")) put(196,1);
            }
            if(audio_count) {
                put(100,0x4C05);synthetic_video_ready=-1;
                if(!strcmp(argv[2],"audio_count_absent")) own_audio_output=0;
                if(!strcmp(argv[2],"audio_count_failed")) own_audio_output=-1;
                if(!strcmp(argv[2],"audio_count_secondary")) put(192,1);
                if(!strcmp(argv[2],"audio_count_invalid")) put(192,2);
            }
            if(audio_info) {
                put(52,144);put(100,0x4C06);put(148,144);synthetic_video_ready=-1;
                memset(packet+200,0xA5,136);
                if(!strcmp(argv[2],"audio_info_absent")) own_audio_output=0;
                if(!strcmp(argv[2],"audio_info_index")) put(196,1);
                if(!strcmp(argv[2],"audio_info_invalid")) put(192,2);
            }
            if(audio_config) {
                memcpy(packet+160,"set",3);put(100,0x4C09);put(52,32);put(148,28);
                put(196,0x02000000);put(208,1);put(216,1);synthetic_video_ready=-1;
            }
            if(device) { put(52,464);put(100,0x4B05);put(148,464); }
            if(configure || wrong_verb) {
                put(52,32);put(100,0x4B07);put(148,28);
                if(!wrong_verb) memcpy(packet+160,"set",3);
                put(196,0x02000200);put(200,0xDEADBEEF);put(208,5120);
                if(!strcmp(argv[2],"configure_mode")) packet[196]=1;
                if(!strcmp(argv[2],"configure_option")) put(212,1);
                if(!strcmp(argv[2],"configure_wait")) put(216,1);
            }
            if(gamma) {
                memcpy(packet+160,"set",3);put(100,0x4B0B);
                put(192,!strcmp(argv[2],"gamma_bad_output")?1:0);
                put(196,!strcmp(argv[2],"gamma_nonidentity")?0x3F99999Au:0x3F800000u);
            }
            if(bad_payload) put(148,UINT32_MAX);
            if(state_error) put(196,1);
            if(game) {
                memset(packet,0,sizeof packet);memcpy(packet,"GAME",4);put(4,0x110);put(8,64);put(12,28);
                put(16,96);put(24,96);put(28,10);put(32,112);put(40,112);put(48,112);
                for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                memcpy(packet+96,"bootCheck",10);
                if(game_close) { memset(packet+96,0,16);memcpy(packet+96,"close",6);put(28,6); }
                if(game_malformed) put(84,0);
            }
            if(game_data) {
                memset(packet,0,sizeof packet);memcpy(packet,"GAME",4);put(4,0x110);put(8,64);put(12,76);
                put(16,144);put(24,144);put(28,34);put(32,192);put(40,192);put(48,192);
                put(68,3);for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                put(92,5);put(96,1);put(100,3);put(108,13);put(112,3);put(116,24);put(120,9);put(124,UINT32_MAX);
                memcpy(packet+144,"open\0elmType\0elmDirName\0TEST00001",34);
                if(game_data_escape) { memcpy(packet+168,"../escape",10); }
                if(game_data_bad) put(116,UINT32_MAX);
            }
            if(game_string) {
                memset(packet,0,sizeof packet);memcpy(packet,"GAME",4);put(4,0x110);put(8,64);put(12,60);
                put(16,128);put(24,128);put(28,25);put(32,160);put(40,160);put(48,160);
                put(68,2);for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                put(92,7);put(96,1);put(100,100);put(108,17);put(112,1);
                memcpy(packet+128,"getStr\0elmDataId\0elmMode",25);
                if(game_metadata) {
                    const auto* id=std::getenv("OWN_GAME_METADATA_ID");if(!id) return 145;
                    put(100,u32(std::strtoul(id,nullptr,10)));
                }
                if(!strcmp(argv[2],"game_string_unknown")) put(100,0xFFFFFFFFu);
                if(!strcmp(argv[2],"game_string_mode")) put(116,1);
                if(!strcmp(argv[2],"game_string_overlap")) put(108,7);
            }
            if(game_patch) {
                memset(packet,0,sizeof packet);memcpy(packet,"GAME",4);put(4,0x110);put(8,64);put(12,28);
                put(16,96);put(24,96);put(28,11);put(32,112);put(40,112);put(48,112);
                for(u32 at:{72u,76u,80u,84u,88u}) put(at,UINT32_MAX);
                memcpy(packet+96,"patchCheck",11);
                if(std::getenv("OWN_PATCH_BAD_NODE")) put(68,1);
            }
            if(game_create) {
                memset(packet,0,sizeof packet);memcpy(packet,"GAME",4);put(4,0x110);put(8,64);put(12,60);
                put(16,128);put(24,128);put(28,26);put(32,160);put(40,160);put(48,160);put(52,224);
                put(68,2);for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                put(92,7);put(96,6);put(104,212);put(108,18);put(112,1);
                memcpy(packet+128,"create\0elmSetData\0elmMode",26);
                memcpy(packet+160,"Own game data",14);memcpy(packet+288,"TEST00001",10);memcpy(packet+300,"07.91",6);
                if(!strcmp(argv[2],"game_create_identity")) memcpy(packet+288,"OTHER0001",10);
                if(!strcmp(argv[2],"game_create_size")) put(104,211);
                if(!strcmp(argv[2],"game_create_offset")) put(100,13);
                if(!strcmp(argv[2],"game_create_mode")) put(116,1);
                if(!strcmp(argv[2],"game_create_duplicate")) put(108,7);
                if(!strcmp(argv[2],"game_create_reserved")) packet[160+146]=1;
            }
            if(cache) {
                memset(packet,0,sizeof packet);memcpy(packet,"GDAT",4);put(4,0x110);put(8,64);put(12,44);
                put(16,112);put(24,112);put(28,27);put(32,144);put(40,144);put(48,144);put(52,0x450);
                put(68,1);for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                put(92,10);put(96,6);put(104,0x444);
                memcpy(packet+112,"cacheInit\0elmSysCacheParam",27);memcpy(packet+144,"own-cache",10);
                if(!strcmp(argv[2],"cache_overlap")) put(100,UINT32_MAX);
                if(!strcmp(argv[2],"cache_reserved")) put(144+0x440,1);
                if(!strcmp(argv[2],"cache_escape")) memcpy(packet+144,"../escape",10);
            }
            if(cache_clear) {
                memset(packet,0,sizeof packet);memcpy(packet,"GDAT",4);put(4,0x110);put(8,64);put(12,28);
                put(16,96);put(24,96);put(28,11);put(32,112);put(40,112);put(48,112);
                for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                memcpy(packet+96,"cacheClear",11);
                if(!strcmp(argv[2],"cache_clear_node")) put(68,1);
                if(!strcmp(argv[2],"cache_clear_payload")) put(52,16);
            }
            if(np) {
                memset(packet,0,sizeof packet);memcpy(packet,"NPMG",4);put(4,0x110);put(8,64);put(12,28);
                put(16,96);put(24,96);put(32,128);put(40,128);put(48,128);
                for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                const char* command=np_unknown ? "managerUnknown" : np_subject ? "managerGetSubjectStatus" : np_status ? "managerGetStatus" : np_cycle ? "managerRegisterCallbackExt" : "managerUnregisterCallbackExt";
                put(28,(u32)strlen(command)+1);memcpy(packet+96,command,strlen(command)+1);
                if(np_subject_bad) put(84,0);
            }
            if(np_cached) {
                memset(packet,0,sizeof packet);memcpy(packet,"NPMG",4);put(4,0x110);put(8,64);put(12,44);
                put(16,112);put(24,112);put(28,29);put(32,144);put(40,144);put(48,144);
                put(68,1);for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                put(92,22);put(96,1);put(100,!strcmp(argv[2],"np_cached_unknown_user") ? 3 : 1);
                memcpy(packet+112,"managerLoadCachedInfo\0userId",29);
            }
            if(basic) {
                memset(packet,0,sizeof packet);memcpy(packet,"NPBA",4);put(4,0x110);put(8,64);put(12,120);
                put(16,192);put(24,192);put(28,55);put(32,256);put(40,256);put(48,256);put(52,32);
                put(68,2);for(u32 offset:{72u,76u,80u,136u,140u,144u,148u}) put(offset,UINT32_MAX);
                put(84,60);put(88,60);put(92,38);put(96,1);put(100,1);
                put(108,47);put(112,1);put(116,0x00410001);
                put(124,21);put(128,2);put(152,29);put(156,6);put(164,9);
                put(168,34);put(172,6);put(176,16);put(180,1);
                memcpy(packet+192,"basicRegisterContext\0titleId\0data\0num\0ooc_flag\0sdk_ver\0",55);
                memcpy(packet+256,"TEST00001",9);
                if(!strcmp(argv[2],"basic_empty")) packet[256]=0;
                if(!strcmp(argv[2],"basic_malformed")) put(164,10);
                if(!strcmp(argv[2],"basic_overlap")) put(176,8);
                if(!strcmp(argv[2],"basic_legacy")) put(116,0x0023FFFF);
            }
            if(username || rumble || language) {
                memset(packet,0,sizeof packet);memcpy(packet,"PARA",4);put(4,0x110);put(8,64);put(12,44);
                put(16,112);put(24,112);put(28,17);put(32,144);put(40,144);put(48,144);
                put(68,1);for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                put(92,13);put(96,1);put(100,language ? language_id : rumble ? (confirm_button ? 0x112 : magnetometer ? 0x157 : 0x152) : !strcmp(argv[2],"username_unknown") ? 0x9999 : 0x131);
                memcpy(packet+112,"get_sysparam\0id",16);
            }
            if(user_list) {
                memset(packet,0,sizeof packet);memcpy(packet,"USRI",4);put(4,0x110);put(8,64);put(12,44);
                put(16,112);put(24,112);put(28,23);put(32,144);put(40,144);put(48,144);
                put(68,1);for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                put(92,8);put(96,1);put(100,user_list_bad ? 0 : 2);
                memcpy(packet+112,"getList\0elmGetInfoType",23);
            }
            if(trophy) {
#ifdef _WIN32
                memset(packet,0,sizeof packet);memcpy(packet,"NPTR",4);put(4,0x110);put(8,64);put(12,136);
                put(16,208);put(24,208);put(28,63);put(32,272);put(40,272);put(48,272);put(52,208);
                put(68,3);for(u32 offset:{72u,76u,80u,124u,152u,156u,160u,164u}) put(offset,UINT32_MAX);
                put(84,76);put(88,76);put(92,42);put(96,6);put(100,32);put(104,160);
                put(108,55);put(112,6);put(116,192);put(120,8);
                put(140,2);put(144,2);put(168,11);put(172,6);put(180,9);
                put(184,27);put(188,6);put(192,16);put(196,1);
                memcpy(packet+208,"f\0npCommId\0np_comm_id_data\0np_comm_id_num\0np_comm_sign\0options",63);
                memcpy(packet+272,"NPWR00001",9);
                if(!trophy_missing && !trophy_handle) own_trophy_signature(packet+304);
                if(trophy_bad) packet[344]^=1;
                if(!strcmp(argv[2],"trophy_overlap")) put(100,0);
                if(!strcmp(argv[2],"trophy_options")) put(468,1);
                if(trophy_handle) {
                    memset(packet,0,sizeof packet);memcpy(packet,"NPTR",4);put(4,0x110);put(8,64);put(12,60);
                    put(16,128);put(24,128);put(28,2);put(32,144);put(40,144);put(48,144);put(68,2);
                    for(u32 offset:{72u,76u,80u,84u,88u,92u,108u}) put(offset,UINT32_MAX);
                    memcpy(packet+128,"8",2);
                    if(trophy_destroy) {
                        SceNpTrophyHandle handle=0;
                        if(trophy_destroy_context) {
                            uint8_t signature[160];own_trophy_signature(signature);SceNpCommunicationId identity{};memcpy(identity.data,"NPWR00001",9);
                            if(sceNpTrophyCreateContextHost(&handle,&identity,signature) || handle!=1) return 95;
                        } else if(sceNpTrophyCreateHandleHost(&handle) || handle!=1) return 95;
                        put(12,44);put(16,112);put(24,112);put(28,14);put(32,128);put(40,128);put(48,128);put(68,1);
                        put(92,2);put(96,1);put(100,handle);put(104,0);memset(packet+112,0,32);memcpy(packet+112,"9\0mem_context",14);
                        if(trophy_destroy_context) {put(28,10);memset(packet+112,0,32);memcpy(packet+112,"1\0context",10);}
                    }
                }
                if(trophy_term) {
                    if(!strcmp(argv[2],"trophy_term_busy")) {
                        SceNpCommunicationId identity{};memcpy(identity.data,"NPWR00001",9);SceNpTrophyContext context=0;
                        if(sceNpTrophyCreateContextHost(&context,&identity,packet+304)) return 98;
                    }
                    memset(packet,0,sizeof packet);memcpy(packet,"NPTR",4);put(4,0x110);put(8,64);put(12,28);
                    put(16,96);put(24,96);put(28,5);put(32,112);put(40,112);put(48,112);
                    for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                    memcpy(packet+96,"term",5);
                }
                if(trophy_space) {
                    extern void own_trophy_package();
                    extern void own_trophy_unlock_package();
                    extern void own_trophy_info_package();
                    extern void own_trophy_state_package();
                    if(strcmp(argv[2],"trophy_space_unprepared")) {
                        if(trophy_state) own_trophy_state_package();else if(trophy_info) own_trophy_info_package();else if(trophy_unlock) own_trophy_unlock_package(); else own_trophy_package();
                    }
                    SceNpCommunicationId identity{};memcpy(identity.data,"NPWR00001",9);
                    SceNpTrophyContext context=0;SceNpTrophyHandle handle=0;
                    if(sceNpTrophyCreateContextHost(&context,&identity,packet+304) || sceNpTrophyCreateHandleHost(&handle)) return 73;
                    memset(packet,0,sizeof packet);memcpy(packet,"NPTR",4);put(4,0x110);put(8,64);put(12,60);
                    put(16,128);put(24,128);put(28,22);put(32,160);put(40,160);put(48,160);put(68,2);
                    for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                    put(92,2);put(96,1);put(100,context);put(108,10);put(112,1);put(116,handle);
                    memcpy(packet+128,"o\0context\0mem_context",22);
                    if(trophy_state) {
                        const auto user=uint32_t(strtoul(getenv("PS3_CURRENT_USER_ID"),nullptr,10));
                        if(ps3_native_trophy_register_host(context,handle,user,[](void*,u32,u32,u32){},nullptr)) return 166;
                        if(!strcmp(argv[2],"trophy_state_bits")) for(int id:{1,31,32,63,64,95,96,127}) {
                            int32_t platinum;if(ps3_native_trophy_unlock_host(context,handle,user,id,&platinum)) return 167;
                        }
                        packet[128]='m';
                        if(!strcmp(argv[2],"trophy_state_duplicate")) put(108,2);
                        if(!strcmp(argv[2],"trophy_state_attachment")) put(52,16);
                    }
                    if(trophy_info) {
                        const auto user=uint32_t(strtoul(getenv("PS3_CURRENT_USER_ID"),nullptr,10));
                        if(strcmp(argv[2],"trophy_info_unregistered")) {
                            if(ps3_native_trophy_register_host(context,handle,user,[](void*,u32,u32,u32){},nullptr)) return 160;
                            int32_t platinum;
                            if(ps3_native_trophy_unlock_host(context,handle,user,1,&platinum)) return 161;
                        }
                        memset(packet,0,sizeof packet);memcpy(packet,"NPTR",4);put(4,0x110);put(8,64);put(12,152);
                        put(16,224);put(24,224);put(28,34);put(32,272);put(40,272);put(48,272);put(68,6);
                        for(u32 off:{72u,76u,80u,124u,140u,156u,172u,200u,204u,208u,212u}) put(off,UINT32_MAX);
                        put(84,124);put(88,124);put(92,2);put(96,1);put(100,context);put(108,10);put(112,1);put(116,handle);put(188,22);
                        memcpy(packet+224,!strcmp(argv[2],"trophy_info_data")?"2\0context\0mem_context\0gameData":"2\0context\0mem_context\0gameDetails",!strcmp(argv[2],"trophy_info_data")?31:34);
                        if(!strcmp(argv[2],"trophy_info_node")) put(208,0);
                        if(!strcmp(argv[2],"trophy_info_attachment")) {put(48,256);put(52,16);}
                    }
                    if(trophy_status) {
                        put(12,76);put(16,144);put(24,144);put(28,30);put(32,176);put(40,176);put(48,176);put(52,16);put(68,3);
                        put(124,22);put(128,6);put(132,0);put(136,8);memset(packet+144,0,48);
                        memcpy(packet+144,"h\0context\0mem_context\0options",30);
                        if(!strncmp(argv[2],"trophy_status_options",21)) put(180,!strcmp(argv[2],"trophy_status_options_invalid")?2:1);
                        if(trophy_install) {
                            packet[144]='i';
                            if(!strncmp(argv[2],"trophy_install_options",22)) put(180,!strcmp(argv[2],"trophy_install_options_invalid")?2:1);
                            if(!sys_event_find_queue_by_key(UINT64_C(0x8006010000000100))) return 90;
                        }
                        if(trophy_unlock) {
                            const char* selected=getenv("PS3_CURRENT_USER_ID");if(!selected) return 99;
                            const auto user=uint32_t(strtoul(selected,nullptr,10));
                            if(ps3_native_trophy_register_host(context,handle,user,[](void*,u32,u32,u32){},nullptr)) return 99;
                            put(52,0);put(124,22);put(128,1);put(132,1);put(136,0);
                            memcpy(packet+144,"7\0context\0mem_context\0flag_id",30);
                            if(!strcmp(argv[2],"trophy_unlock_duplicate_field")) put(124,2);
                            if(!strcmp(argv[2],"trophy_unlock_field_type")) put(128,6);
                            if(!strcmp(argv[2],"trophy_unlock_attachment")) put(52,16);
                        }
                    }
                }
#else
                return 15;
#endif
            }
            if(save_owner) {
                memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,60);
                put(16,128);put(24,128);put(28,39);put(32,176);put(40,176);put(48,176);put(68,2);
                for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                put(92,13);put(96,1);put(108,25);put(112,1);put(116,save_option);
                put(100,save_owner_type);
                memcpy(packet+128,"getOwnerShip\0elmUtilType\0elmUtilOption",39);
                if(!strcmp(argv[2],"save_owner_option")) put(116,0x103);
                if(!strcmp(argv[2],"save_owner_duplicate")) put(108,13);
            }
            u32 packet_size=unknown ? 4 : cache_clear ? (!strcmp(argv[2],"cache_clear_payload")?128:112) : cache ? 1248 : save_owner ? 176 : trophy ? (trophy_info?272:trophy_term?112:trophy_destroy?128:trophy_unlock?176:trophy_status?192:trophy_space?160:trophy_handle?144:480) : game_create ? 384 : game_string ? 160 : game_data ? 192 : username || rumble || language || user_list || np_cached ? 144 : basic ? 288 : np ? 128 : game ? 112 : device ? 656 : audio_info ? 352 : state || state_error || audio_state || audio_config || configure || wrong_verb ? 224 : 208;
            const u32 position=request_wrap ? 0x7C00-64 : reply_wrap ? 0x7C00-packet_size-64 : 0;
            if(unknown) vm_write32(mapped+0x400,0xDEADBEEF);
            else for(u32 i=0;i<packet_size;++i) vm_write8(mapped+0x400+(position+i)%0x7C00,packet[i]);
            vm_write32(mapped+12,position);vm_write32(mapped+8,(position+packet_size)%0x7C00);vm_write32(mapped+16,packet_size);
            vm_write32(mapped+20,2);vm_write32(mapped+24,1);
            c.gpr[3]=condition;if(sys_cond_signal(&c)) return 19;
            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 20;
            if(cache_bad || unknown || bad_payload || unsupported || wrong_verb || game_malformed || game_create_bad || game_string_bad || game_data_bad || np_unknown || np_subject_bad || basic_bad || username_bad || user_list_bad || trophy_missing || trophy_malformed) { std::this_thread::sleep_for(std::chrono::seconds(1));return 21; }
            if(pending) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            unsigned np_step=0;
            u32 save_read_total=0;
            auto send_save_request=[&](u32 length) {
                const auto cursor=vm_read32(mapped+8);
                for(u32 i=0;i<length;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+length)%0x7C00);vm_write32(mapped+16,length);
                vm_write32(mapped+20,2);vm_write32(mapped+24,1);++np_step;
                c.gpr[3]=condition;if(sys_cond_signal(&c)) return false;
                c.gpr[3]=mutex;return sys_mutex_unlock(&c)==0;
            };
            for(unsigned attempt=0;attempt<100;++attempt) {
                c.gpr[3]=mutex;c.gpr[4]=0;if(sys_mutex_lock(&c)) return 22;
                const auto owner=vm_read32(mapped+24);
                if(own_ui_pending && own_ui_calls.load(std::memory_order_acquire) && !own_ui_ready.load()) {
                    const char* root=getenv("PS3_HDD0_ROOT");
                    if(!root || owner!=1 || vm_read32(mapped+16)!=1952 ||
                        std::filesystem::exists(std::filesystem::path(root)/".native-savedata/00000001/.pending-OWN00002")) return 182;
                    own_ui_ready.store(true,std::memory_order_release);
                }
                if(pending && !attempt) {
                    if(owner!=1 || vm_read32(mapped+16)!=packet_size) return 23;
                    synthetic_video_ready=1;
                }
                if(owner==2) {
                    const auto read=vm_read32(mapped+12),size=vm_read32(mapped+16);
                    if(save_read && np_step==7) {
                        const auto end=vm_read32(mapped+20);
                        if(size>0x6000 || size>save_bytes-save_read_total || (end!=0 && end!=2)) return 132;
                        if(!size && !end) { c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 133;std::this_thread::sleep_for(std::chrono::milliseconds(1));continue; }
                        for(u32 i=0;i<size;++i) {
                            const auto at=save_read_total+i;
                            const u8 expected=at==0?'S':at==1?'A':at==2?'V':at==3?'E':u8(at^0xA5);
                            if(vm_read8(mapped+0x400+(read+i)%0x7C00)!=expected) return 134;
                        }
                        save_read_total+=size;
                        vm_write32(mapped+12,(read+size)%0x7C00);vm_write32(mapped+16,0);
                        if(end==2) { if(save_read_total!=save_bytes) return 135;vm_write32(mapped+20,0);vm_write32(mapped+24,0); }
                        c.gpr[3]=condition;if(sys_cond_signal(&c)) return 136;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 137;
                        if(end==2) { puts("SAVE read: authenticated bytes, metadata before raw stream, wrap, nonterminal ownership and exact terminal count");return 0; }
                        continue;
                    }
                    u8 response[2048]{};if(size>sizeof response || (size<64 && !(save_native && np_step==3 && size==56) && !(save_list && np_step==3 && size==48))) return 24;
                    for(u32 i=0;i<size;++i) response[i]=vm_read8(mapped+0x400+(read+i)%0x7C00);
                    auto word=[&](u32 offset) { return u32(response[offset])<<24|u32(response[offset+1])<<16|u32(response[offset+2])<<8|response[offset+3]; };
                    if(save_list && np_step==3 && std::strstr(argv[2],"_done")) {
                        if(size!=144 || memcmp(response,"SAVE",4) || strcmp((char*)response+word(24),"resAbort") || word(100)) return 176;
                        puts("SAVE list completion: empty directory allowed, backend and class lease released without UI");return 0;
                    }
                    if(save_list && np_step==3) {
                        if(size!=48 || strcmp((char*)response,"LIST00001") || strcmp((char*)response+32,"PROFILE")) return 170;
                        for(unsigned i=40;i<48;++i) if(response[i]) return 171;
                        puts("SAVE list: real committed metadata, original 48-byte rows, bounded strings and zero reserved bytes");return 0;
                    }
                    if(save_native && np_step==3) {
                        if(size!=56 || word(0)!=(std::strstr(argv[2],"_secure")?0u:1u) || word(4) || word(8) || word(12)!=save_bytes+2 ||
                           !word(20) || !word(28) || !word(36) || strcmp((char*)response+40,"DATA.BIN")) return 122;
                        const auto cursor=vm_read32(mapped+8);vm_write32(mapped+12,cursor);vm_write32(mapped+16,0);
                        vm_write32(mapped+20,0);vm_write32(mapped+24,0);++np_step;
                        c.gpr[3]=condition;if(sys_cond_signal(&c)) return 123;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 124;continue;
                    }
                    const auto strings=word(24),file=word(48),tree=word(8);
                    if(save_owner) {
                        if(save_list && np_step==2) {
                            const bool listed=save_list_native && !std::strstr(argv[2],"_zero");
                            if(size!=208 || memcmp(response,"SAVE",4) || strings!=144 || word(12)!=76 || word(52) || word(tree+4)!=3 ||
                               strcmp((char*)response+strings,"resGetDirList") || strcmp((char*)response+strings+14,"elmResult") ||
                               strcmp((char*)response+strings+24,"elmDirNum") || strcmp((char*)response+strings+34,"elmListedDirNum") ||
                               word(tree+28)!=14 || word(tree+32)!=1 || word(tree+36) || word(tree+44)!=24 || word(tree+48)!=1 ||
                               word(tree+52)!=unsigned(save_list_native) || word(tree+60)!=34 || word(tree+64)!=1 || word(tree+68)!=unsigned(listed)) return 172;
                            vm_write32(mapped+12,(read+size)%0x7C00);vm_write32(mapped+16,0);vm_write32(mapped+20,0);vm_write32(mapped+24,0);++np_step;
                            c.gpr[3]=condition;if(sys_cond_signal(&c)) return 173;
                            if(std::strstr(argv[2],"_done")) {
                                memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,60);
                                put(16,128);put(24,128);put(28,20);put(32,160);put(40,160);put(48,160);put(52,64);put(68,2);
                                for(unsigned offset:{72u,76u,80u,84u,88u,108u}) put(offset,UINT32_MAX);
                                put(92,6);put(96,6);put(104,64);memcpy(packet+128,"abort\0elmAbortParam",20);
                                put(160,save_option);put(164,std::strstr(argv[2],"_mismatch")?1:save_owner_type);
                                --np_step;if(!send_save_request(224)) return 177;continue;
                            }
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 174;
                            if(listed) continue;
                            std::this_thread::sleep_for(std::chrono::milliseconds(30));
                            if(vm_read32(mapped+16) || vm_read32(mapped+24)) return 175;
                            puts("SAVE list: actual match counts, maximum respected and no empty raw stream");return 0;
                        }
                        if(save_native && np_step==4 && !save_open) {
                            if(size!=1856 || word(tree+32)!=6 || word(tree+40)!=1704 || word(file+4) ||
                               strcmp((char*)response+file+32,"OWN00002") || strcmp((char*)response+file+64,"Own Save") ||
                               word(file+0x650) || word(file+0x654)!=35+(save_bytes+2+1023)/1024 || word(file+0x658)!=35 ||
                               word(file+0x65C)!=1 || word(file+0x660)!=1 || word(file+0x664)) return 125;
                            for(u32 i=0x668;i<1704;++i) if(response[file+i]) return 126;
                            if(save_read) {
                                memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,156);
                                const char names[]="openSaveData\0elmUtilType\0elmUserId\0elmDirName\0OWN00002\0elmDataStat\0elmProgress";
                                put(16,224);put(24,224);put(28,sizeof names);put(32,304);put(40,304);put(48,304);put(52,12);put(68,8);
                                for(u32 off:{72u,76u,80u,84u,88u,172u,188u,204u}) put(off,UINT32_MAX);
                                put(92,13);put(96,1);put(100,save_owner_type);put(108,25);put(112,1);put(124,35);put(128,3);put(132,46);put(136,8);
                                put(140,55);put(144,6);put(152,12);put(156,67);put(160,1);memcpy(packet+224,names,sizeof names);
                                const u32 recreate=std::strstr(argv[2],"_recreate_bad")?2:std::strstr(argv[2],"_recreate")?1:0;
                                put(308,recreate|(std::strstr(argv[2],"_trophy_unknown")?0x20000u:std::strstr(argv[2],"_trophy")?0x10000u:0));
                                if(!send_save_request(320)) return 138;continue;
                            }
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 127;
                            puts("SAVE native reload: real metadata, separate raw file list, logical lengths and measured timestamps");return 0;
                        }
                        if(save_read && np_step==5) {
                            if(size!=144 || strcmp((char*)response+strings,"resOpenSaveData") || word(tree+36)) return 139;
                            memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,92);put(68,4);
                            const char names[]="readData\0elmDataFileSet\0elmFileType\0elmFileName\0DATA.BIN\0elmProgress";
                            put(16,160);put(24,160);put(28,sizeof names);put(32,240);put(40,240);put(48,240);put(52,48);
                            for(u32 off:{72u,76u,80u,84u,88u}) put(off,UINT32_MAX);
                            put(92,9);put(96,6);put(104,48);put(108,24);put(112,1);put(116,std::strstr(argv[2],"_secure")?0:1);
                            put(124,36);put(128,3);put(132,48);put(136,8);put(140,57);put(144,1);memcpy(packet+160,names,sizeof names);
                            if(std::strstr(argv[2],"_progress"))put(148,50);
                            put(248,std::strstr(argv[2],"_secure")?0:1);for(unsigned i=0;i<16;++i) packet[252+i]=std::strstr(argv[2],"_secure")?uint8_t(i+1):0;
                            put(272,2);put(276,save_bytes);put(280,save_bytes);put(284,0x40000);
                            if(!send_save_request(288)) return 140;continue;
                        }
                        if(save_read && np_step==6) {
                            if(size!=176 || strcmp((char*)response+strings,"resReadData") || word(tree+36) || word(tree+52)!=save_bytes) return 141;
                            const auto cursor=vm_read32(mapped+8);vm_write32(mapped+12,cursor);vm_write32(mapped+16,0);vm_write32(mapped+20,0);vm_write32(mapped+24,0);++np_step;
                            c.gpr[3]=condition;if(sys_cond_signal(&c)) return 142;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 143;continue;
                        }
                        if(save_write && np_step>=5) {
                            if(np_step==7) {
                                if(size!=144 || strcmp((char*)response+strings,"resAbort") || word(tree+36)) return 113;
                                c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 114;
                                puts("SAVE transaction: real stream, durable manifest and original completion before publication");return 0;
                            }
                            if(np_step==6) {
                                if(size!=176 || word(tree+4)!=2 || word(tree+28)!=13 || word(tree+32)!=1 || word(tree+36) ||
                                   word(tree+44)!=23 || word(tree+48)!=1 || word(tree+52)!=save_bytes ||
                                   strcmp((char*)response+strings,"resWriteData")) return 102;
                                if(save_secure) {
                                    char host[32768];
                                    if(!ps3_native_storage_translate("/dev_hdd0/.native-savedata/00000001/.pending-OWN00002/data/secure-DATA.BIN",host,sizeof host,nullptr)) return 117;
                                    std::ifstream input(std::filesystem::u8path(host),std::ios::binary);
                                    const std::vector<uint8_t> container{std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
                                    native_save_crypto::Key key;for(unsigned i=0;i<16;++i) key[i]=uint8_t(i+1);
                                    std::vector<uint8_t> decoded;
                                    if(!native_save_crypto::open(1,"OWN00002","DATA.BIN",key,container,decoded) || decoded.size()!=(save_zero?0u:save_bytes+2)) return 118;
                                    if(!save_zero) {
                                        if(decoded[0] || decoded[1]) return 119;
                                        for(u32 i=0;i<save_bytes;++i) if(decoded[i+2]!=u8(i==0?'S':i==1?'A':i==2?'V':i==3?'E':i^0xA5)) return 120;
                                    }
                                    key[0]^=1;if(native_save_crypto::open(1,"OWN00002","DATA.BIN",key,container,decoded) || !decoded.empty()) return 121;
                                    if(save_badkey) {
                                        if(!ps3_native_storage_translate("/dev_hdd0/native-cipher-control.bin",host,sizeof host,nullptr)) return 128;
                                        std::ofstream control(std::filesystem::u8path(host),std::ios::binary);
                                        if(!control.write((const char*)container.data(),container.size()) || !control.flush()) return 129;
                                        control.close();
                                        const u32 payload=u32(packet[48])<<24|u32(packet[49])<<16|u32(packet[50])<<8|packet[51];packet[payload+12]^=1;
                                        const auto cursor=vm_read32(mapped+8);
                                        for(u32 i=0;i<packet_size;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                                        vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+packet_size)%0x7C00);vm_write32(mapped+16,packet_size);
                                        vm_write32(mapped+20,2);vm_write32(mapped+24,1);++np_step;
                                        c.gpr[3]=condition;if(sys_cond_signal(&c)) return 130;
                                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 131;continue;
                                    }
                                }
                                if(save_commit) {
                                    memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,60);
                                    put(16,128);put(24,128);put(28,20);put(32,160);put(40,160);put(48,160);put(52,64);put(68,2);
                                    for(u32 p:{72u,76u,80u,84u,88u,108u}) put(p,UINT32_MAX);
                                    put(92,6);put(96,6);put(104,64);memcpy(packet+128,"abort\0elmAbortParam",20);
                                    put(160,save_option|(std::strstr(argv[2],"_badoption")?0x20:std::strstr(argv[2],"_confirm")?0:0x10));memcpy(packet+192,"OWN00002",9);
                                    if(std::strstr(argv[2],"_errdialog"))put(184,std::strstr(argv[2],"_errdialog_bad")?2:1);
                                    packet_size=224;const auto cursor=vm_read32(mapped+8);
                                    for(u32 i=0;i<packet_size;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                                    vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+packet_size)%0x7C00);vm_write32(mapped+16,packet_size);
                                    vm_write32(mapped+20,2);vm_write32(mapped+24,1);++np_step;
                                    c.gpr[3]=condition;if(sys_cond_signal(&c)) return 115;
                                    c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 116;continue;
                                }
                                c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 103;
                                puts("SAVE stream: receive-ready precedes binary fragments, wrap and actual stored byte count");return 0;
                            }
                            if(size!=144 || strcmp((char*)response+strings,"resReceiveReady") || word(tree+36)) return 104;
                            const auto cursor=vm_read32(mapped+8);vm_write32(mapped+12,cursor);vm_write32(mapped+16,0);
                            vm_write32(mapped+20,0);vm_write32(mapped+24,0);++np_step;
                            if(!save_zero) {
                                const u32 start=0x7C00-8;
                                const u32 first=save_full?0x7C00:17;
                                auto byte=[](u32 i) { return u8(i==0?'S':i==1?'A':i==2?'V':i==3?'E':i^0xA5); };
                                for(u32 i=0;i<first;++i) vm_write8(mapped+0x400+(start+i)%0x7C00,byte(i));
                                vm_write32(mapped+12,start);vm_write32(mapped+8,(start+first)%0x7C00);vm_write32(mapped+16,first);vm_write32(mapped+24,1);
                                c.gpr[3]=condition;if(sys_cond_signal(&c)) return 105;
                                c.gpr[3]=read_condition;c.gpr[4]=1000000;
                                if(sys_cond_wait(&c)) return 107;
                                const auto remaining=vm_read32(mapped+16);
                                if(remaining>=first || vm_read32(mapped+24)!=1 || vm_read32(mapped+20)) return 109;
                                const u32 count=save_full?17:std::strstr(argv[2],"_short")?10:std::strstr(argv[2],"_extra")?35:34;
                                const auto tail=vm_read32(mapped+8);
                                for(u32 i=0;i<count;++i) vm_write8(mapped+0x400+(tail+i)%0x7C00,byte(first+i));
                                vm_write32(mapped+8,(tail+count)%0x7C00);vm_write32(mapped+16,remaining+count);
                                vm_write32(mapped+20,2);vm_write32(mapped+24,1);
                            }
                            c.gpr[3]=condition;if(sys_cond_signal(&c)) return 110;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 111;continue;
                        }
                        const bool update_stat=save_native && save_open && np_step==4;
                        if(save_stat && np_step==(save_native && save_open ? 5 : 4)) {
                            if(save_open) {
                                if(own_ui_pending && (!own_ui_ready.load() || own_ui_calls.load()<2)) return 183;
                                if(size!=144 || memcmp(response,"SAVE",4) || word(tree+4)!=1 || word(tree+28)!=16 || word(tree+32)!=1 || word(tree+36) ||
                                   strcmp((char*)response+strings,"resOpenSaveData") || strcmp((char*)response+strings+16,"elmResult")) return 97;
                                if(save_write) {
                                    memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,92);
                                    std::string names="writeData";names.push_back(0);
                                    auto name=[&](const char* value) { auto offset=u32(names.size());names+=value;names.push_back(0);return offset; };
                                    const auto set=name("elmDataFileSet"),type=name("elmFileType"),filename=name("elmFileName"),value=name("DATA.BIN"),progress=name("elmProgress");
                                    const u32 payload=(160+u32(names.size())+15)&~15u;
                                    put(16,160);put(24,160);put(28,u32(names.size()));put(32,payload);put(40,payload);put(48,payload);put(52,48);put(68,4);
                                    for(u32 p:{72u,76u,80u,84u,88u}) put(p,UINT32_MAX);
                                    put(92,set);put(96,6);put(104,48);put(108,type);put(112,1);put(116,save_secure?0:1);
                                    put(124,filename);put(128,3);put(132,value);put(136,8);put(140,progress);put(144,1);
                                    if(std::strstr(argv[2],"_progress"))put(148,50);
                                    memcpy(packet+160,names.data(),names.size());put(payload,1);put(payload+8,save_secure?0:1);put(payload+32,save_zero?0:2);
                                    if(save_secure) for(unsigned i=0;i<16;++i) packet[payload+12+i]=uint8_t(i+1);
                                    put(payload+36,save_bytes);put(payload+40,save_bytes);put(payload+44,0x12340);
                                    packet_size=payload+48;const auto cursor=vm_read32(mapped+8);
                                    for(u32 i=0;i<packet_size;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                                    vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+packet_size)%0x7C00);vm_write32(mapped+16,packet_size);
                                    vm_write32(mapped+20,2);vm_write32(mapped+24,1);++np_step;
                                    c.gpr[3]=condition;if(sys_cond_signal(&c)) return 99;
                                    c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 100;continue;
                                }
                                c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 98;
                                puts("SAVE native open: durable private staging, real caller metadata and no final save publication");return 0;
                            }
                            if(size!=144 || memcmp(response,"SAVE",4) || word(tree+4)!=1 || word(tree+28)!=9 || word(tree+32)!=1 || word(tree+36) ||
                               strcmp((char*)response+strings,"resAbort") || strcmp((char*)response+strings+9,"elmResult")) return 93;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 94;
                            puts("SAVE completion: original response, retained client status and no save writes");return 0;
                        }
                        if(save_stat && np_step>=2) {
                            if(memcmp(response,"SAVE",4) || strcmp((char*)response+strings,"resGetSaveDataStat")) return 83;
                            if(np_step==2) {
                                if(size!=176 || word(tree+4)!=2 || word(52) || word(tree+28)!=19 || word(tree+32)!=1 || word(tree+36) ||
                                   word(tree+44)!=29 || word(tree+48)!=1 || word(tree+52)!=(save_native?0u:1u)) return 84;
                                c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 85;
                                std::this_thread::sleep_for(std::chrono::milliseconds(30));
                                c.gpr[3]=mutex;c.gpr[4]=0;if(sys_mutex_lock(&c)) return 86;
                                if(vm_read32(mapped+16)!=size || vm_read32(mapped+12)!=read || vm_read32(mapped+24)!=2) return 87;
                                const auto cursor=vm_read32(mapped+8);vm_write32(mapped+12,cursor);vm_write32(mapped+16,0);
                                vm_write32(mapped+20,0);vm_write32(mapped+24,0);++np_step;
                                c.gpr[3]=condition;if(sys_cond_signal(&c)) return 88;
                                c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 89;continue;
                            }
                            if(size!=1856 || word(tree+4)!=1 || word(52)!=1712 || word(tree+28)!=19 || word(tree+32)!=6 || word(tree+36) ||
                               word(tree+40)!=1704 || strcmp((char*)response+strings+19,"elmDataStat") ||
                               !word(file) || word(file+4)!=unsigned(!update_stat) || strcmp((char*)response+file+32,"OWN00002") ||
                               word(file+0x654)!=(update_stat?35+(save_bytes+2+1023)/1024:0) || word(file+0x658)!=35) return 90;
                            if(update_stat && (word(file+0x65C)!=1 || word(file+0x660)!=1 ||
                               strcmp((char*)response+file+64,"Own Save"))) return 184;
                            if(!update_stat) for(u32 i=8;i<1712;++i) if((i<32 || i>=41) && (i<0x654 || i>=0x65C) && response[file+i]) return 91;
                            if(save_open) {
                                memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,156);
                                put(16,224);put(24,224);put(28,95);put(32,320);put(40,320);put(48,320);put(52,1568);put(68,8);
                                for(u32 offset:{72u,76u,80u,84u,88u,188u,204u}) put(offset,UINT32_MAX);
                                put(92,13);put(96,1);put(108,25);put(112,1);put(124,35);put(128,3);put(132,46);put(136,8);
                                put(140,55);put(144,6);put(152,12);put(156,67);put(160,6);put(164,16);put(168,1552);
                                put(172,83);put(176,1);
                                memcpy(packet+224,"openSaveData\0elmUtilType\0elmUserId\0elmDirName\0OWN00002\0elmDataStat\0elmSysFileParam\0elmProgress",95);
                                put(320,0x12340);put(324,1);memcpy(packet+336,"Own Save",9);memcpy(packet+464,"Own Progress",13);
                                memcpy(packet+336+1288,"PROFILE",8);
                                if(std::strstr(argv[2],"_recreate3")) put(324,3);
                                if(std::strstr(argv[2],"_open_bad")) put(324,4);
                                packet_size=1888;
                                if(std::strstr(argv[2],"_indicator")) {
                                    memmove(packet+352,packet+320,1568);memset(packet+1920,0,32);
                                    put(28,108);put(32,352);put(40,352);put(48,352);put(52,1600);
                                    memcpy(packet+319,"elmIndicator",13);
                                    put(188,95);put(192,6);put(196,1568);put(200,24);
                                    put(360,0x23450);put(1920,1);put(1924,2);packet_size=1952;
                                    if(update_stat) {
                                        put(356,0);
                                        memmove(packet+400,packet+368,1552);
                                        memset(packet+368,0,32);
                                        put(164,48);put(196,16);
                                    }
                                    if(std::strstr(argv[2],"_indicator_default")) { put(1920,0);put(1924,0); }
                                    if(std::strstr(argv[2],"_missing_pointer")) put(360,0);
                                    if(std::strstr(argv[2],"_badsize")) put(200,20);
                                    if(std::strstr(argv[2],"_badmode")) put(1924,4);
                                    if(std::strstr(argv[2],"_custom")) put(1928,0x34560);
                                    if(std::strstr(argv[2],"_overlap")) put(196,16);
                                }
                                const auto cursor=vm_read32(mapped+8);
                                for(u32 i=0;i<packet_size;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                                vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+packet_size)%0x7C00);vm_write32(mapped+16,packet_size);
                                vm_write32(mapped+20,2);vm_write32(mapped+24,1);++np_step;
                                c.gpr[3]=condition;if(sys_cond_signal(&c)) return 95;
                                c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 96;continue;
                            }
                            if(save_abort || save_done) {
                                memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,60);
                                put(16,128);put(24,128);put(28,20);put(32,160);put(40,160);put(48,160);put(52,64);put(68,2);
                                for(u32 offset:{72u,76u,80u,84u,88u,108u}) put(offset,UINT32_MAX);
                                put(92,6);put(96,6);put(104,64);memcpy(packet+128,"abort\0elmAbortParam",20);
                                put(160,save_option);put(168,save_done?0:0x8002B401);put(172,save_done?0:UINT32_MAX);put(176,save_done?0:100);memcpy(packet+192,"OWN00002",9);
                                put(164,save_type1?1:0);
                                if(std::strstr(argv[2],"_nodata")) {
                                    put(172,std::strstr(argv[2],"_nodata_result_bad")?uint32_t(-5):uint32_t(-4));
                                    put(176,std::strstr(argv[2],"_nodata_bad")?1:0);
                                }
                                if(std::strstr(argv[2],"_abort_bad")) packet[199]='3';
                                if(std::strstr(argv[2],"_abort_type1_mismatch") || std::strstr(argv[2],"_done_type1_mismatch")) put(164,0);
                                packet_size=224;const auto cursor=vm_read32(mapped+8);
                                for(u32 i=0;i<packet_size;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                                vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+packet_size)%0x7C00);vm_write32(mapped+16,packet_size);
                                vm_write32(mapped+20,2);vm_write32(mapped+24,1);++np_step;
                                c.gpr[3]=condition;if(sys_cond_signal(&c)) return 95;
                                c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 96;continue;
                            }
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 92;
                            puts("SAVE absent stat: two ordered replies, pending result retained, original software overhead and empty metadata");return 0;
                        }
                        const bool loaded=save_load && np_step;
                        if(size!=144 || memcmp(response,"SAVE",4) || word(12)!=44 || strings!=112 || word(28)!=(loaded?25u:26u) || file!=144 || word(52) ||
                           strcmp((char*)response+strings,loaded?"resLoadModules":"resGetOwnerShip") || strcmp((char*)response+strings+(loaded?15:16),"elmResult") ||
                           word(tree+4)!=1 || word(tree+28)!=(loaded?15u:16u) || word(tree+32)!=1 || word(tree+36)!=(!loaded && np_step?0x8002923Bu:0) || word(tree+40)) return 79;
                        if(!np_step || ((save_stat || save_list) && np_step==1)) {
                            ++np_step;
                            if(save_load && np_step==1) {
                                memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,76);
                                put(16,144);put(24,144);put(28,51);put(32,208);put(40,208);put(48,208);put(52,16);put(68,3);
                                for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                                put(92,12);put(96,1);put(108,24);put(112,1);put(116,save_option);
                                if(!strcmp(argv[2],"save_owner_load_type1_v2_mismatch")) put(116,0x102);
                                put(100,save_owner_type);
                                put(124,38);put(128,6);put(136,4);put(208,UINT32_MAX);
                                memcpy(packet+144,"loadModules\0elmUtilType\0elmUtilOption\0elmContainer",51);packet_size=224;
                                if(!strcmp(argv[2],"save_owner_load_bad") || !strcmp(argv[2],"save_owner_load_type3_bad")) put(132,16);
                            }
                            if(save_stat && np_step==2) {
                                memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,108);
                                put(16,176);put(24,176);put(28,90);put(32,272);put(40,272);put(48,272);put(68,5);
                                for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                                put(92,16);put(96,1);put(100,save_option);put(108,30);put(112,1);
                                if(!strcmp(argv[2],"save_owner_stat_type1_v2_mismatch")) put(100,0x102);
                                put(116,save_owner_type);
                                if(!strcmp(argv[2],"save_owner_stat_type1_mismatch")) put(116,0);
                                put(124,42);put(128,1);put(140,52);put(144,3);put(148,63);put(152,8);
                                put(156,72);put(160,1);put(164,64);
                                memcpy(packet+176,"getSaveDataStat\0elmUtilOption\0elmUtilType\0elmUserId\0elmDirName\0OWN00002\0elmFileListNumMax",90);
                                if(!strcmp(argv[2],"save_owner_stat_existing")) memcpy(packet+239,"OWN00001",8);
                                packet_size=272;
                            }
                            if(save_list && np_step==2) {
                                memset(packet,0,sizeof packet);memcpy(packet,"SAVE",4);put(4,0x110);put(8,64);put(12,124);
                                put(16,192);put(24,192);put(28,99);put(32,304);put(40,304);put(48,304);put(68,6);
                                for(unsigned offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                                const unsigned names[]={11,21,35,47,60,82};
                                for(unsigned i=0;i<6;++i) { put(92+16*i,names[i]);put(96+16*i,i==4?3:1); }
                                put(132,1);put(164,77);put(168,4);put(180,std::strstr(argv[2],"_zero")?0:4);
                                memcpy(packet+192,"getDirList\0elmUserId\0elmSearchType\0elmSortType\0elmSortOrder\0elmDirNamePlefix\0LIST\0elmDirListNumMax",99);
                                if(std::strstr(argv[2],"_duplicate")) put(108,11);
                                if(std::strstr(argv[2],"_range")) put(164,104);
                                if(std::strstr(argv[2],"_user")) put(100,2);
                                packet_size=304;
                            }
                            if(save_type1 && !save_load) put(100,0); // Same class-4 lease rejects the other type too.
                            const auto cursor=save_stat && np_step==2?0x7C00-64:vm_read32(mapped+8);
                            for(u32 i=0;i<packet_size;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                            vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+packet_size)%0x7C00);vm_write32(mapped+16,packet_size);
                            vm_write32(mapped+20,2);vm_write32(mapped+24,1);
                            c.gpr[3]=condition;if(sys_cond_signal(&c)) return 80;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 81;continue;
                        }
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 82;
                        puts("SAVE utility ownership: original response, exclusive lease and repeated-acquire rejection");return 0;
                    }
                    if(trophy) {
#ifdef _WIN32
                        if(trophy_state) {
                            const bool populated=strcmp(argv[2],"trophy_state_empty")!=0;
                            if(size!=192 || word(12)!=76 || strings!=144 || word(52)!=16 || word(tree+4)!=3 ||
                               word(tree+28)!=7 || word(tree+32)!=1 || word(tree+36)!=128 || word(tree+44)!=13 ||
                               word(tree+48)!=6 || word(tree+52) || word(tree+56)!=16 || word(tree+60) ||
                               word(tree+64)!=1 || word(tree+68) || word(tree+72) ||
                               strcmp((char*)response+strings,"result") || strcmp((char*)response+strings+7,"count") ||
                               strcmp((char*)response+strings+13,"flag_array")) return 168;
                            for(unsigned i=0;i<4;++i) if(word(file+4*i)!=(populated?(i?0x80000001u:0x80000002u):0)) return 169;
                            puts("NPTR unlock state: exact BE32 bit boundaries, total count, durable reload and no estimated unlocks");return 0;
                        }
                        if(trophy_info) {
                            const bool data=!strcmp(argv[2],"trophy_info_data");
                            const auto node=tree+44;
                            if(memcmp(response,"NPTR",4) || word(tree+36) || word(tree+20)!=44 || word(tree+24)!=44 ||
                               strcmp((char*)response+strings+word(node),data?"gameData":"gameDetails") ||
                               word(node+4)!=(data?5u:7u) || word(52)) return 163;
                            auto attr=node+28;
                            if(!data) {
                                const bool portuguese=!strcmp(getenv("PS3_LANG"),"pt-br");
                                for(const auto* expected:{portuguese?"A\xC3\xA7\xC3\xA3o":"Own title",portuguese?"Descri\xC3\xA7\xC3\xA3o":"Own description"}) {
                                    if(word(attr+4)!=3 || word(attr+12)!=strlen(expected) ||
                                       strcmp((char*)response+strings+word(attr+8),expected)) return 164;
                                    attr+=16;
                                }
                            }
                            const char* names[]={"count","platinum","gold","silver","bronze"};
                            for(unsigned i=0;i<5;++i,attr+=16) if(strcmp((char*)response+strings+word(attr),names[i]) ||
                                word(attr+4)!=1 || word(attr+8)!=(data?(i==0 || i==2?1u:0u):(i==0?4u:1u)) || word(attr+12)) return 165;
                            puts("NPTR game info: authenticated grades, localized UTF-8, persisted gold unlock and original nested fields");return 0;
                        }
                        if(trophy_term) {if(size!=128 || word(tree+4)!=1 || word(tree+36)) return 99;return 0;}
                        if(trophy_destroy) {
                            if(size!=128 || word(tree+4)!=1 || word(tree+36)) return 96;
                            SceNpTrophyHandle handle=0;
                            if(trophy_destroy_context) {
                                uint8_t signature[160];own_trophy_signature(signature);SceNpCommunicationId identity{};memcpy(identity.data,"NPWR00001",9);
                                if(sceNpTrophyCreateContextHost(&handle,&identity,signature) || handle!=1) return 97;
                            } else if(sceNpTrophyCreateHandleHost(&handle) || handle!=1) return 97;
                            puts("NPTR handle release: actual manager slot is reusable");return 0;
                        }
                        if(trophy_unlock) {
                            if(!strcmp(argv[2],"trophy_unlock_again")) {
                                if(size!=128 || word(tree+4)!=1 || word(tree+36)!=0x80022915u ||
                                   strcmp((char*)response+strings,"result") || word(52)) return 102;
                                puts("NPTR duplicate: original error after durable progress reload");return 0;
                            }
                            if(size!=192 || word(12)!=88 || strings!=160 || word(tree+4)!=1 || word(tree+36) ||
                               word(tree+20)!=44 || word(tree+24)!=44 || word(tree+44)!=7 || word(tree+48)!=1 ||
                               word(tree+72)!=18 || word(tree+76)!=1 || word(tree+80)!=UINT32_MAX || word(52) ||
                               strcmp((char*)response+strings+7,"platinumId") || strcmp((char*)response+strings+18,"flag_id")) return 100;
                            uint8_t unlocked[128]{};u64 times[128]{};u32 count=0;
                            const char* selected=getenv("PS3_CURRENT_USER_ID");if(!selected) return 101;
                            const auto user=uint32_t(strtoul(selected,nullptr,10));
                            ps3_native_trophy_install("NPWR00001_00",user,unlocked,times,&count,[](void*,u32,u32,u32){},nullptr);
                            if(count!=3 || unlocked[0] || !unlocked[1] || unlocked[2] || times[0] || !times[1] || times[2]) return 101;
                            puts("NPTR unlock: original scalar request, durable native progress and nested platinum response");return 0;
                        }
                        if(trophy_install) {
                            if(size!=192 || word(12)!=88 || strings!=160 || word(tree+4)!=1 || word(tree+36) ||
                               word(tree+20)!=44 || word(tree+24)!=44 || word(tree+44)!=7 || word(tree+48)!=1 ||
                               word(tree+72)!=18 || word(tree+76)!=1 || word(tree+80)!=UINT32_MAX || word(52) ||
                               strcmp((char*)response+strings+7,"platinumId") || strcmp((char*)response+strings+18,"flag_id")) return 91;
                            const uint32_t queue=sys_event_find_queue_by_key(UINT64_C(0x8006010000000100));
                            auto& events=g_sys_event_queues[queue-1];
                            const bool reloaded=getenv("OWN_TROPHY_RELOAD")!=nullptr;
                            if(events.count!=(reloaded?1:5)) return 92;
                            const unsigned statuses[]={5,6,6,7,8},current[]={0,1,2,2,0};
                            for(unsigned i=0;i<unsigned(events.count);++i) {
                                const auto& event=events.buffer[(events.head+i)%events.capacity];
                                const unsigned j=reloaded?4:i;
                                if(event.data1!=299 || event.data2!=((UINT64_C(1)<<32)|statuses[j]) ||
                                   event.data3!=((uint64_t(current[j])<<32)|(j==4?0:2))) return 93;
                            }
                            u64 space=UINT64_MAX;u32 state=0;
                            const char* selected=getenv("PS3_CURRENT_USER_ID");if(!selected) return 94;
                            const auto user=uint32_t(strtoul(selected,nullptr,10));
                            if(sceNpTrophyRequiredSpaceHost(1,1,user,&space) || space || ps3_native_trophy_status_host(1,1,user,&state) || state!=3) return 94;
                            puts("NPTR registration: durable assets/database, real LV2 notification order and original reply");return 0;
                        }
                        if(trophy_status) {
                            if(size!=144 || memcmp(response,"NPTR",4) || word(52) || word(tree+4)!=2 ||
                               strcmp((char*)response+strings,"result") || strcmp((char*)response+strings+7,"status") ||
                               word(tree+28)!=7 || word(tree+32)!=1 || word(tree+36)!=1 || word(tree+44) || word(tree+48)!=1 || word(tree+52)) return 97;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 98;
                            puts("NPTR installation status: authenticated resource and actual absent user database");return 0;
                        }
                        if(trophy_space) {
                            uint32_t unit=0;uint64_t blocks=0;
                            if(ps3_native_storage_free_size("/dev_hdd0",&unit,&blocks) || !unit || !blocks) return 74;
                            const uint64_t expected=((8193+0x100000-1)/unit+1)*unit;
                            if(size!=176 || word(52)!=16 || word(tree+4)!=2 || strcmp((char*)response+strings+7,"req_space") ||
                               word(tree+28)!=7 || word(tree+32)!=6 || word(tree+36) || word(tree+40)!=8 || word(tree+44) ||
                               word(tree+48)!=1 || word(tree+52) || ((uint64_t(word(file))<<32)|word(file+4))!=expected) return 75;
                            for(u32 i=file+8;i<176;++i) if(response[i]) return 76;
                            uint32_t unchanged=0x12345678;uint64_t preserved=0x12345678;
                            if(ps3_native_storage_free_size("/dev_hdd0/missing",&unchanged,&preserved)!=(s32)CELL_ENOENT ||
                               unchanged!=0x12345678 || preserved!=0x12345678) return 77;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 78;
                            puts("NPTR required space: bound package, actual allocation unit, endian payload and missing-path canary");return 0;
                        }
                        if(memcmp(response,"NPTR",4) || word(52) || strcmp((char*)response+strings,"result")) return 70;
                        if(trophy_bad ? size!=128 || word(tree+4)!=1 || word(tree+36)!=0x80022918u :
                            size!=(trophy_handle?160u:144u) || word(tree+4)!=2 || word(tree+28)!=7 || word(tree+32)!=1 || word(tree+36)!=1 ||
                            word(tree+44) || word(tree+48)!=1 || word(tree+52) || strcmp((char*)response+strings+7,trophy_handle?"mem_context":"context")) return 71;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 72;
                        puts("NPTR context: authenticated original wire layout and rejected corrupt RSA signature");return 0;
#else
                        return 15; // Same POSIX boundary as the request path above.
#endif
                    }
                    if(cache) {
                        if(cache_clear) {
                            if(size!=144 || memcmp(response,"GDAT",4) || strings!=112 || word(12)!=44 || word(52) || word(tree+4)!=1 ||
                               strcmp((char*)response+strings,"getGameDataStat") || word(tree+28)!=16 || word(tree+32)!=1 ||
                               word(tree+36) || strcmp((char*)response+strings+16,"elmResult")) return 158;
                            char path[32]{};
                            if(ps3_native_cache_mount("own-cache",path,sizeof path)!=1 || strcmp(path,"/dev_hdd1") || ps3_native_cache_clear()) return 159;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 160;
                            puts("Original GDAT cacheClear: actual clear, mounted identity retained, repeat clear and one-result envelope");return 0;
                        }
                        const u32 expected=!strcmp(argv[2],"cache_relay")?1:0;
                        if(memcmp(response,"GDAT",4) || strings!=128 || word(12)!=60 || word(52) || word(tree+4)!=2 ||
                           strcmp((char*)response+strings,"getGameDataStat") || word(tree+28)!=16 || word(tree+32)!=1 ||
                           word(tree+36)!=expected || strcmp((char*)response+strings+16,"elmResult") ||
                           word(tree+44)!=26 || word(tree+48)!=3 || word(tree+52)!=42 || word(tree+56)!=9 ||
                           strcmp((char*)response+strings+26,"elmSysCachePath") || strcmp((char*)response+strings+42,"/dev_hdd1")) return 134;
                        char translated[32768];
                        if(!ps3_native_storage_translate("/dev_hdd1/keep.txt",translated,sizeof translated,nullptr)) return 135;
                        if(expected) {
                            std::ifstream file(std::filesystem::u8path(translated),std::ios::binary);
                            std::string value((std::istreambuf_iterator<char>(file)),{});
                            if(value!="preserve-existing-cache") return 136;
                        }
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 137;
                        puts("Original GDAT cacheInit: actual empty/reused cache, single HDD1 view and preserved contents");return 0;
                    }
                    if(game_patch) {
                        if(size!=144 || memcmp(response,"GAME",4) || strings!=128 || word(12)!=60 || word(52) ||
                           word(tree+4)!=2 || strcmp((char*)response+strings,"open") || word(tree+28)!=5 || word(tree+32)!=1 ||
                           word(tree+36)!=u32(CELL_GAME_ERROR_NOTPATCH) || word(tree+44)!=UINT32_MAX) return 167;
                        CellGameContentSize untouched;memset(&untouched,0xA5,sizeof untouched);
                        if(cellGamePatchCheckHost(&untouched)!=CELL_GAME_ERROR_NOTPATCH ||
                           cellGamePatchCheck(&untouched,1)!=CELL_GAME_ERROR_PARAM) return 168;
                        for(unsigned char value:std::bit_cast<std::array<unsigned char,sizeof untouched>>(untouched)) if(value!=0xA5) return 169;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 170;
                        puts("Original GAME patchCheck: verified plain disc returns NOTPATCH, two-slot response, size output untouched");return 0;
                    }
                    if(game_create && !np_step) {
                        if(memcmp(response,"GAME",4) || strings!=144 || word(12)!=76 || word(52) ||
                           word(tree+4)!=3 || strcmp((char*)response+strings,"create") ||
                           word(tree+28)!=7 || word(tree+32)!=1 || word(tree+36) ||
                           word(tree+44)!=17 || word(tree+48)!=3 || word(tree+52)!=52 ||
                           word(tree+60)!=36 || word(tree+64)!=3) return 148;
                        const std::string info=(char*)response+strings+word(tree+52);
                        const std::string user=(char*)response+strings+word(tree+68);
                        if(info.find("/dev_hdd0/.native-install/TEST00001-DATA-")!=0 || user!=info+"/USRDIR" ||
                           word(tree+56)!=info.size() || word(tree+72)!=user.size()) return 149;
                        char unchanged[128];memset(unchanged,0xA5,sizeof unchanged);CellGameSetInitParams init{};
                        if(cellGameCreateGameDataHost(&init,unchanged,unchanged)!=CELL_GAME_ERROR_EXIST) return 150;
                        for(unsigned char value:unchanged) if(value!=0xA5) return 151;
                        const auto* probe=std::getenv("OWN_INSTALL_PROBE");
                        const auto filename=info+(probe && !strcmp(probe,"sfo") ? "/PARAM.SFO" : probe && !strcmp(probe,"escape") ? "/../outside" : "/ICON0.PNG");
                        if(probe && !strcmp(probe,"owner")) {
                            const auto process=guest_process_create();if(!process || !guest_process_bind(process)) return 161;
                            FILE* file=nullptr;return ps3_native_install_open(filename.c_str(),0x241,0600,&file);
                        }
                        memcpy(vm_base+0x33500,filename.c_str(),filename.size()+1);
                        c.gpr[11]=801;c.gpr[3]=0x33500;c.gpr[4]=0x241;c.gpr[5]=0x33600;
                        c.gpr[6]=probe && !strcmp(probe,"mode") ? 0644 : 0600;c.gpr[7]=c.gpr[8]=0;lv2_syscall(&c);
                        if(c.gpr[3]) return 162;
                        const auto file=vm_read32(0x33600);memcpy(vm_base+0x33620,"icon",4);
                        c.gpr[11]=803;c.gpr[3]=file;c.gpr[4]=0x33620;c.gpr[5]=4;c.gpr[6]=0x33630;lv2_syscall(&c);
                        if(c.gpr[3] || vm_read64(0x33630)!=4) return 163;
                        c.gpr[11]=804;c.gpr[3]=file;lv2_syscall(&c);if(c.gpr[3]) return 164;
                        const char text[]="Titre français";
                        const u32 strings_size=36+sizeof text,files=(144+strings_size+15)&~15u;
                        memset(packet,0,sizeof packet);memcpy(packet,"GAME",4);put(4,0x110);put(8,64);put(12,76);
                        put(16,144);put(24,144);put(28,strings_size);put(32,files);put(40,files);put(48,files);
                        put(68,3);for(u32 at:{72u,76u,80u,84u,88u}) put(at,UINT32_MAX);
                        put(92,7);put(96,1);put(100,4);put(108,17);put(112,3);put(116,36);put(120,sizeof text-1);
                        put(124,28);put(128,1);memcpy(packet+144,"setStr\0elmDataId\0elmDataStr\0elmMode",36);
                        memcpy(packet+180,text,sizeof text);
                        if(probe && !strcmp(probe,"set_mode")) put(132,1);
                        if(probe && !strcmp(probe,"set_id")) put(100,106);
                        if(probe && !strcmp(probe,"set_length")) put(120,128);
                        if(probe && !strcmp(probe,"set_duplicate")) put(124,7);
                        if(!send_save_request(files)) return 165;
                        continue;
                    }
                    if(game_create) {
                        if(np_step!=1 || size!=144 || memcmp(response,"GAME",4) || strings!=112 || word(12)!=44 || word(52) ||
                           word(tree+4)!=1 || strcmp((char*)response+strings,"setStr") || word(tree+28)!=7 ||
                           word(tree+32)!=1 || word(tree+36) || strcmp((char*)response+strings+7,"elmResult")) return 166;
                        char final_info[128]{},final_user[128]{};
                        if(cellGameContentPermitHost(final_info,final_user) || strcmp(final_info,"/dev_hdd0/game/TEST00001-DATA") ||
                           strcmp(final_user,"/dev_hdd0/game/TEST00001-DATA/USRDIR")) return 152;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 153;
                        puts("Original GAME create: actual shared installation, repeated-create rejection, original response paths and final permit");return 0;
                    }
                    if(game_string) {
                        const auto* expected=game_metadata ? std::getenv("OWN_EXPECT_GAME_STRING") : "TEST00001";
                        if(!expected) return 146;
                        const u32 length=u32(std::strlen(expected));
                        if(size!=((128+28+length+1+15)&~15u) || memcmp(response,"GAME",4) || strings!=128 || word(12)!=60 || word(52) ||
                           word(tree+4)!=2 || strcmp((char*)response+strings,"getStr") ||
                           word(tree+28)!=7 || word(tree+32)!=1 || word(tree+36) || word(tree+40) ||
                           word(tree+44)!=17 || word(tree+48)!=3 || word(tree+52)!=28 || word(tree+56)!=length ||
                           strcmp((char*)response+strings+7,"elmResult") || strcmp((char*)response+strings+17,"elmDataStr") ||
                           strcmp((char*)response+strings+word(tree+52),expected)) return 131;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 132;
                        puts("Original GAME getStr: verified shared PARAM.SFO string, wire layout and bounds");return 0;
                    }
                    if(game_data) {
                        const u32 status=game_data_busy ? 0x8002CB23u : game_data_escape ? 0x8002CB07u : 2;
                        if(memcmp(response,"GAME",4) || strings!=128 || word(12)!=60 || word(tree+4)!=2 ||
                           strcmp((char*)response+strings,"open") || word(tree+28)!=5 || word(tree+32)!=1 || word(tree+36)!=status) return 64;
                        if(status==2) {
                            if(word(52)!=16 || word(tree+44)!=15 || word(tree+48)!=6 || word(tree+52) || word(tree+56)!=12 ||
                               !word(file) || word(file+4) || word(file+8)!=3) return 65;
                            CellGameContentSize unchanged{};
                            if((u32)cellGameDataCheckHost(3,"TEST00001",&unchanged)!=0x8002CB23u) return 66;
                            char info[128]{},usr[128]{};
                            if(cellGameContentPermitHost(info,usr) || info[0] || usr[0]) return 67;
                        } else if(word(52) || word(tree+44)!=UINT32_MAX || word(tree+48) || word(tree+52) || word(tree+56)) return 68;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 69;
                        puts("Original GAME data open: shared transaction, measured space, RET_NONE sizes and path rejection");return 0;
                    }
                    if(np_cached || np_subject) {
                        const u32 status=np_subject ? 0x8002AA0Cu : !strcmp(argv[2],"np_cached_invalid") ? 0x8002AA04u :
                            !strcmp(argv[2],"np_cached_unknown_user") ? 0x80031601u : 0x80010006u;
                        if(size!=144 || memcmp(response,"NPMG",4) || strings!=128 || word(12)!=60 || word(52) ||
                           strcmp((char*)response+strings,"result") || word(tree+4)!=2 || word(tree+28) ||
                           word(tree+32)!=1 || word(tree+36)!=status || word(tree+44)!=UINT32_MAX || word(tree+48) || word(tree+52) || word(tree+56)) return 62;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 63;
                        puts(np_subject ? "NP subject status: original absent-subject error, unused slot and no subject/time payload" :
                            "NP cached info: actual missing user/file and invalid size; no fabricated identity");return 0;
                    }
                    if(user_list) {
                        const u32 status=!strcmp(argv[2],"user_list") ? 0 : 0x8002C36Bu;
                        if(size!=208 || memcmp(response,"USRI",4) || strings!=144 || word(12)!=76 || word(52) ||
                           strcmp((char*)response+strings,"resultGetList") || word(tree+4)!=3 ||
                           word(tree+28)!=14 || word(tree+32)!=1 || word(tree+36)!=status) return 59;
                        if(status ? word(tree+44)!=UINT32_MAX || word(tree+60)!=UINT32_MAX :
                           word(tree+44)!=24 || word(tree+48)!=1 || word(tree+52)!=2 || word(tree+60)!=36 || word(tree+64)!=1 || word(tree+68)!=1) return 60;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 61;
                        puts("Original USRI user list: actual persisted accounts and selected ID, on bank 1");return 0;
                    }
                    if(rumble || language) {
                        const char* oracle=std::getenv("OWN_EXPECT_LANGUAGE");
                        if(language && !oracle) return 67;
                        const auto expected=language ? u32(std::strtoul(oracle,nullptr,10)) : confirm_button ?
                            !strcmp(getenv("PS3_ENTER_BUTTON"),"cross") ? 1u:0u : !strcmp(getenv(magnetometer ? "PS3_MAGNETOMETER" : "PS3_PAD_RUMBLE"),"on") ? 1u : 0u;
                        if(size!=192 || memcmp(response,"PARA",4) || strings!=160 || word(12)!=88 || word(tree+36) ||
                           word(tree+20)!=44 || word(tree+24)!=44 || word(tree+48)!=1 || word(tree+76)!=1 ||
                           word(tree+80)!=expected || word(tree+84) || word(52) ||
                           strcmp((char*)response+strings,"result") || strcmp((char*)response+strings+7,"param") ||
                           strcmp((char*)response+strings+13,"value")) return 64;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 65;
                        vm_write32(0x31800,0xA5A5A5A5);vm_write32(0x31808,0xA5A5A5A5);
                        const auto id=language ? language_id : confirm_button ? 0x112 : magnetometer ? 0x157 : 0x152;
                        if(cellSysutilGetSystemParamInt(id,0x31804) || vm_read32(0x31804)!=expected ||
                           vm_read32(0x31800)!=0xA5A5A5A5 || vm_read32(0x31808)!=0xA5A5A5A5 ||
                           uint32_t(cellSysutilGetSystemParamInt(id,0))!=0x8002B102u) return 66;
                        puts("Input preference: shared configured value, original scalar IPC and guest endian/pointer checks");return 0;
                    }
                    if(username) {
                        const bool missing=!strcmp(argv[2],"username_missing");
                        const char* expected=missing ? "" : "Jogador \xF0\x9F\x90\xA6";
                        if(memcmp(response,"PARA",4) || strings!=160 || word(12)!=88 || word(tree+36)!=(missing ? 0x80031601u : 0u) ||
                           word(tree+20)!=44 || word(tree+24)!=44 || word(tree+48)!=1 || word(tree+76)!=3 ||
                           word(tree+80)!=30 || word(tree+84)!=strlen(expected) || word(52) ||
                           strcmp((char*)response+strings,"result") || strcmp((char*)response+strings+13,"current_username") ||
                           strcmp((char*)response+strings+30,expected)) return 57;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 58;
                        puts("Current user name: persisted UTF-8 profile or original missing-user error");return 0;
                    }
                    if(basic) {
                        const u32 status=!strcmp(argv[2],"basic_empty") ? 0x8002A6A3u : np_step==1 ? 0x8002A6A2u : np_step>=5 ? 0x8002A66Au : 0;
                        if(size!=128 || memcmp(response,"NPBA",4) || strings!=112 || memcmp(response+strings,"result",7) ||
                           word(tree+4)!=1 || word(tree+28) || word(tree+32)!=1 || word(tree+36)!=status || word(52)) return 49;
                        if(basic_cycle && np_step<6) {
                            ++np_step;packet[272]=1; // Same ID with a different number is still a duplicate.
                            if(np_step==2) packet[264]='2';
                            if(np_step==3) {
                                memset(packet,0,sizeof packet);memcpy(packet,"NPBA",4);put(4,0x110);put(8,64);put(12,28);
                                put(16,96);put(24,96);put(28,24);put(32,128);put(40,128);put(48,128);
                                for(u32 offset:{72u,76u,80u,84u,88u}) put(offset,UINT32_MAX);
                                memcpy(packet+96,"basicGetInitialPresence",24);
                                packet_size=128;
                            }
                            if(np_step==5) {
                                memset(packet+96,0,32);memcpy(packet+96,"basicGetEvent",14);put(28,14);
                                put(32,112);put(40,112);put(48,112);packet_size=112;
                            }
                            const auto cursor=vm_read32(mapped+8);
                            for(u32 i=0;i<packet_size;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                            vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+packet_size)%0x7C00);vm_write32(mapped+16,packet_size);
                            vm_write32(mapped+20,2);vm_write32(mapped+24,1);
                            c.gpr[3]=condition;if(sys_cond_signal(&c)) return 50;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 51;
                            continue;
                        }
                        if(basic_cycle) {
                            c.gpr[3]=basic_queue;c.gpr[4]=0x33000;c.gpr[5]=2;c.gpr[6]=0x33100;
                            if(sys_event_queue_tryreceive(&c) || vm_read32(0x33100)!=1 ||
                               !vm_read64(0x33000) || vm_read64(0x33008)!=0x10C || vm_read64(0x33010) || vm_read64(0x33018)!=7) return 54;
                        }
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 52;
                        puts("NP Basic context: original result, identity, duplicate rejection, one inline completion and repeatable NO_EVENT without bodies");return 0;
                    }
                    if(np) {
                        const bool session=np_status || np_step==3;
                        const u32 result=tree+28+(session ? 16 : 0);
                        if(size!=(session ? 144u : 128u) || memcmp(response,"NPMG",4) || strings!=(session ? 128u : 112u) || memcmp(response+strings,"result",7) ||
                           word(tree+4)!=(session ? 2u : 1u) || word(result) || word(result+4)!=1 || word(result+8) || word(52)) return 45;
                        if(session && (word(tree+28)!=7 || word(tree+32)!=1 || word(tree+36)!=UINT32_MAX || memcmp(response+strings+7,"status",7))) return 56;
                        if(np_cycle && np_step<3) {
                            ++np_step;
                            const char* command=np_step==1 ? "managerRegisterCallbackExt" : np_step==2 ? "managerUnregisterCallbackExt" : "managerGetStatus";
                            memset(packet+96,0,32);put(28,(u32)strlen(command)+1);memcpy(packet+96,command,strlen(command)+1);
                            const auto cursor=vm_read32(mapped+8);
                            for(u32 i=0;i<128;++i) vm_write8(mapped+0x400+(cursor+i)%0x7C00,packet[i]);
                            vm_write32(mapped+12,cursor);vm_write32(mapped+8,(cursor+128)%0x7C00);vm_write32(mapped+16,128);
                            vm_write32(mapped+20,2);vm_write32(mapped+24,1);
                            c.gpr[3]=condition;if(sys_cond_signal(&c)) return 46;
                            c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 47;
                            continue;
                        }
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 48;
                        puts("NP callback subscription: original NPMG result, replacement and removal without synthetic notification");return 0;
                    }
                    if(game) {
                        if(memcmp(response,"GAME",4) || strings>size-6 || memcmp(response+strings,game_close ? "close" : "open",game_close ? 6 : 5)) return 36;
                        const u32 status=game_error ? 0x8002CB05u : game_busy ? 0x8002CB23u : game_unopened ? 0x8002CB22u : 0;
                        if(word(tree+36)!=status || word(tree+4)!=(game_close ? 3u : 5u)) return 37;
                        if(status) {
                            if(word(52)) return 41;
                            for(u32 a=1;a<word(tree+4);++a) {
                                const u32 address=tree+28+a*16;
                                if(word(address)!=UINT32_MAX || word(address+4) || word(address+8) || word(address+12)) return 42;
                            }
                        } else if(game_close) {
                            if(word(52) || word(tree+48)!=3 || word(tree+64)!=3 ||
                               strcmp((char*)response+strings+word(tree+52),"/dev_bdvd/PS3_GAME") ||
                               strcmp((char*)response+strings+word(tree+68),"/dev_bdvd/PS3_GAME/USRDIR")) return 43;
                            vm_write32(0x33000,0xA5A5A5A5);
                            if((u32)cellGameContentPermit((char*)(uintptr_t)0x33000,nullptr)!=0x8002CB22u ||
                               vm_read32(0x33000)!=0xA5A5A5A5 || cellGameBootCheckHost(nullptr,nullptr,nullptr,nullptr)) return 44;
                        } else {
                            if(word(tree+52)!=1 || word(tree+68) || file>size-12 || !word(file) ||
                               word(file+4) || word(file+8) || word(tree+84)!=0 || word(tree+88)!=12 ||
                               word(tree+96)!=3 || word(tree+104)!=8 ||
                               memcmp(response+strings+word(tree+100),"PS3_GAME",9)) return 38;
                            if(cellGameContentPermit((char*)(uintptr_t)0x33000,(char*)(uintptr_t)0x33100) ||
                               strcmp((char*)vm_base+0x33000,"/dev_bdvd/PS3_GAME") ||
                               strcmp((char*)vm_base+0x33100,"/dev_bdvd/PS3_GAME/USRDIR")) return 39;
                        }
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 40;
                        puts("Sysutil GAME bootCheck: original GAME layout, measured storage and shared content session");return 0;
                    }
                    if(strings>size-7 || tree>size-44 || memcmp(response+strings,"result",7) || vm_read32(mapped+20)!=2) return 25;
                    if(gamma) {
                        if(strcmp(argv[2],"gamma") || word(tree+36) || file>size-8 ||
                           memcmp(response+file,packet+192,8) || word(file) || word(file+4)!=0x3F800000u ||
                           cellAvconfExt_display_gamma()!=1.0f) return 158;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 159;
                        puts("Sysutil identity gamma: primary output and exact IEEE payload preserved in the existing shared state");return 0;
                    }
                    if(audio_config) {
                        u8 current[20]{};
                        if(word(tree+36) || word(tree+100)!=28 || file>size-28 ||
                           memcmp(response+file,packet+192,28) || cellAudioOutGetStateHost(0,0,current) ||
                           current[11]!=1 || current[13]!=2) return 177;
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 178;
                        puts("Sysutil audio configuration: synchronous stereo/Type A commit, shared state and original reply without video dependency");return 0;
                    }
                    if(audio_info) {
                        if(strcmp(argv[2],"audio_info")) {
                            const u32 error=!strcmp(argv[2],"audio_info_invalid")?0x8002B242u:0x8002B243u;
                            if(word(tree+36)!=error || word(12)!=44 || word(52)) return 174;
                        } else {
                            u8 expected[136]={2,1,1};expected[9]=2;expected[10]=4;expected[15]=1;
                            if(word(tree+36) || word(tree+100)!=144 || file>size-144 ||
                               word(file) || word(file+4) || memcmp(response+file+8,expected,136)) return 175;
                        }
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 176;
                        puts("Sysutil audio device info: original 144-byte payload, virtual analog stereo48, exact fields/errors and no video dependency");return 0;
                    }
                    if(audio_count) {
                        const auto expected=!strcmp(argv[2],"audio_count")?1u:0u;
                        if(word(tree+36) || word(52)!=16 || word(file)!=(strcmp(argv[2],"audio_count_secondary")?0u:1u) || word(file+4)!=expected) return 170;
                        puts("Audio device count: measured native primary, absent secondary, no video dependency and exact original payload");return 0;
                    }
                    if(audio_state) {
                        if(strcmp(argv[2],"audio_state")) {
                            if(word(tree+36)!=0x8002B244u || word(12)!=44 || word(52)) return 150;
                        } else {
                            const u8 expected[20]={0,0,0,0,0,0,0,0,0,0,0,0,0,2,4,0,0,0,0,1};
                            if(word(tree+36) || word(tree+100)!=28 || file>size-28 || word(file) || word(file+4) ||
                               memcmp(response+file+8,expected,sizeof expected)) return 151;
                        }
                        c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 152;
                        puts("Sysutil audio state: shared native stereo configuration and measured host availability");return 0;
                    }
                    if(state_error) {
                        if(word(tree+36)!=0x8002B223u || word(12)!=44 || word(52)) return 29;
                    } else {
                        if(file>size-8 || word(tree+36) || word(file) || word(file+4)!=(configure ? 0x02000200u : failed || state || device ? 0u : 1u)) return 25;
                        if(configure && (file>size-28 || memcmp(response+file,packet+192,28))) return 34;
                        if(state) {
                            const u8 expected[16]={0,1,0,0,0,0,0,0,2,1,0,2,0,0,0,1};
                            if(file>size-24 || memcmp(response+file+8,expected,16)) return 30;
                        }
                        if(device) {
                            if(file>size-464 || response[file+8] || response[file+9]!=1 ||
                               response[file+10] || response[file+11] ||
                               response[file+12]!=1 || response[file+13]!=1 || response[file+14]!=1 ||
                               response[file+40]!=2 || response[file+41]!=1 || response[file+43]!=2 ||
                               response[file+46] || response[file+47]!=1 || word(file+36)!=0xFFFFu || word(file+460)) return 31;
                            for(u32 i=20;i<36;++i) if(response[file+i]!=255) return 32;
                            for(u32 i=48;i<464;++i) if(response[file+i]) return 33;
                        }
                    }
                    vm_write32(mapped+12,vm_read32(mapped+8));vm_write32(mapped+16,0);
                    vm_write32(mapped+20,0);vm_write32(mapped+24,0);
                    c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 26;
                    puts("Sysutil video reply: real IPC wakeup, backend availability, pending retention and original PARA layout");return 0;
                }
                c.gpr[3]=mutex;if(sys_mutex_unlock(&c)) return 27;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            return 28;
        }
        puts("Offline Sysutil producer: bounded AVC backing, persistent writes, two IPC rings and real kernel synchronization");return 0;
    }
    if(argc>=2 && !strcmp(argv[1],"spu_isolation")) {
        constexpr u32 address=0x3EAA0;
        spu_begin_image(710);spu_register_function(address,own_gameos_spu);
        spu_begin_isolated_image(711);spu_register_function(address,own_isolated_spu);spu_begin_image(0);
        auto* game=new spu_context{};auto* isolated=new spu_context{};
        spu_context_init(game,0);spu_context_init(isolated,0);
        const uint8_t code[]={0,0,1,1,0x40,0x80,4,0x83,0,0,0,0};
        memcpy(isolated->ls+0x200,code,sizeof code);
        game->image_id=710;isolated->image_id=711;isolated->execution_domain=SPU_EXECUTION_ISOLATED;
        spu_begin_isolated_image(712);own_iso_spu_recomp_register();spu_begin_image(0);
        if(argc==3) {
            if(!strcmp(argv[2],"registration")) spu_begin_image(711);
            if(!strcmp(argv[2],"lifecycle")) spu_lifted_thread_run(isolated,nullptr);
            if(!strcmp(argv[2],"dma")) { u128 command{};command._u32[0]=0x40;spu_wrch(isolated,21,command); }
            if(!strcmp(argv[2],"read")) spu_channel_word(isolated,13);
            if(!strcmp(argv[2],"count")) spu_rchcnt(isolated,29);
            if(!strcmp(argv[2],"stop-domain")) { isolated->execution_domain=99;spu_stop(isolated); }
            if(!strcmp(argv[2],"domain")) { isolated->execution_domain=99;spu_lifted_lookup(isolated,address); }
            if(!strcmp(argv[2],"no-producer")) spu_run_with_halt(own_iso_spu_func_00000200,isolated);
            if(!strcmp(argv[2],"service")) {
                OwnIsolatedService service{99,0};isolated->isolated_owner=&service;isolated->isolated_stop=own_isolated_service;
                spu_run_with_halt(own_iso_spu_func_00000200,isolated);
            }
            if(!strcmp(argv[2],"resume")) {
                OwnIsolatedService service{0,2};isolated->image_id=712;isolated->isolated_owner=&service;isolated->isolated_stop=own_isolated_service;
                isolated->gpr[3]._u32[0]=5;spu_run_with_halt(own_iso_spu_func_00000200,isolated);
            }
            return 1;
        }
        if(spu_lifted_lookup(game,address)!=own_gameos_spu || spu_lifted_lookup(isolated,address)!=own_isolated_spu ||
            spu_lifted_lookup(nullptr,address)!=own_gameos_spu) return 2;
        spu_lifted_lookup(game,address)(game);spu_lifted_lookup(isolated,address)(isolated);
        if(game->gpr[3]._u32[0]!=17 || isolated->gpr[3]._u32[0]!=23) return 3;
        game->image_id=711;isolated->image_id=710;
        if(spu_lifted_lookup(game,address) || spu_lifted_lookup(isolated,address)) return 4;
        isolated->image_id=0;if(spu_lifted_lookup(isolated,address)) return 5;
        for(unsigned redirect=0;redirect<2;++redirect) {
            OwnIsolatedService service{0,redirect};isolated->image_id=712;isolated->isolated_owner=&service;isolated->isolated_stop=own_isolated_service;
            isolated->gpr[3]._u32[0]=5;isolated->status=SPU_STATUS_RUNNING;
            if(!spu_run_with_halt(own_iso_spu_func_00000200,isolated) || service.requests!=2 ||
               isolated->gpr[3]._u32[0]!=(redirect?17u:9u) || isolated->stop_code || isolated->pc!=0x20C || isolated->status!=SPU_STATUS_STOPPED_BY_STOP) return 6;
        }
        delete game;delete isolated;puts("SPU execution domains: shared registry, exact isolated image, no cross-domain or wildcard dispatch");return 0;
    }
    if(argc==2 && !strcmp(argv[1],"storage_volume_fallback")) {
        char output[1100];ps3_native_storage_translate("/dev_flash2/etc",output,sizeof output,nullptr);return 1;
    }
    if(argc==2 && !strcmp(argv[1],"storage_volume")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_fs_register();uint8_t root_control[32]{};root_control[0]=0x40;ppu_process_set_control(root_control,sizeof root_control);
        ppu_context c{};c.gpr[1]=0x3FF00;
        auto invoke=[&](u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        strcpy((char*)vm_base+0x31200,"/dev_flash2/etc");
        if(invoke(811,0x31200,0700)) return 2;
        memset(vm_base+0x31300,0xA5,64);
        if(invoke(808,0x31200,0x31301) || vm_read32(0x31301)!=0040711 || vm_read32(0x31305) ||
           vm_read64(0x31301+36)!=2048 || vm_read64(0x31301+44)!=512 || vm_base[0x31300]!=0xA5 || vm_base[0x31335]!=0xA5) return 3;
        if(invoke(808,0x31200,UINT64_C(0x100031301))!=(u32)CELL_EFAULT) return 4;
        strcpy((char*)vm_base+0x31200,"/dev_flash2");
        if(invoke(805,0x31200,0x31100)) return 5;
        const u32 fd=vm_read32(0x31100);
        memset(vm_base+0x31400,0xA5,272);
        if(invoke(806,fd,0x31401,0x31108) || vm_read64(0x31108)!=258 || vm_base[0x31401]!=1 ||
           std::string((char*)vm_base+0x31403)!="etc" || vm_base[0x31400]!=0xA5 || vm_base[0x31503]!=0xA5) return 6;
        memset(vm_base+0x31401,0xA5,258);
        if(invoke(806,fd,0x31401,0x31108) || vm_read64(0x31108)) return 7;
        for(unsigned i=0;i<258;++i) if(vm_base[0x31401+i]!=0xA5) return 8;
        if(invoke(807,fd) || invoke(807,fd)!=(u32)CELL_EBADF) return 9;
        strcpy((char*)vm_base+0x31200,"/dev_flash2/missing");
        memset(vm_base+0x31300,0xA5,64);
        if(invoke(808,0x31200,0x31301)!=(u32)CELL_ENOENT) return 10;
        for(unsigned i=0;i<64;++i) if(vm_base[0x31300+i]!=0xA5) return 11;
        if(ps3_native_fs_existing_mount("CELL_FS_IOS:BUILTIN_FLASH","CELL_FS_FAT","/dev_flash2","")!=(s32)CELL_EBUSY) return 12;
        strcpy((char*)vm_base+0x31200,"/dev_flash2/etc/xRegistry.sys");
        if(invoke(801,0x31200,0x242,0x31100,0600)) return 13;
        const u32 writer=vm_read32(0x31100);
        for(u32 i=0;i<7000;++i) vm_base[0x32000+i]=uint8_t(i*7);
        if(invoke(803,writer,0x32000,7000,0x31108) || vm_read64(0x31108)!=7000) return 14;
        if(invoke(809,writer,0x31301) || vm_read64(0x31301+36)!=7000 || vm_read32(0x31301)!=0100600) return 15;
        if(invoke(801,0x31200,0x42,0x31100,0600) || invoke(804,vm_read32(0x31100))) return 23;
        if(invoke(801,0x31200,0,0x31100)) return 16;
        const u32 reader=vm_read32(0x31100);if(reader==writer) return 17;
        memset(vm_base+0x34000,0xA5,7100);
        if(invoke(802,reader,0x34000,7100,0x31108) || vm_read64(0x31108)!=7000 || memcmp(vm_base+0x32000,vm_base+0x34000,7000) || vm_base[0x34000+7000]!=0xA5) return 18;
        if(invoke(818,writer,-1,0,0x31108)!=(u32)CELL_EINVAL || invoke(818,writer,-3,2,0x31108) || vm_read64(0x31108)!=6997) return 19;
        memcpy(vm_base+0x32000,"END",3);
        if(invoke(803,writer,0x32000,3,0x31108) || invoke(818,reader,-3,2,0x31108) || invoke(802,reader,0x34000,3,0x31108) || memcmp(vm_base+0x34000,"END",3)) return 20;
        if(invoke(803,reader,0x32000,3,0x31108)!=(u32)CELL_EBADF || vm_read64(0x31108)) return 21;
        if(invoke(804,reader) || invoke(804,writer) || invoke(804,writer)!=(u32)CELL_EBADF) return 22;
        puts("Virtual FAT through LV2: shared descriptors, big-endian stat/dirent, EOF, intact canaries");return 0;
    }
    if(argc==3 && !strcmp(argv[1],"fat_volume")) try {
        native_fat::Volume volume(std::filesystem::u8path(argv[2]));
        try { volume.mkdir("/etc",0700); } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_EEXIST) return 1; }
        try { volume.mkdir("/etc/backup",0700); } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_EEXIST) return 2; }
        const auto stat=volume.stat("/etc/backup");
        if(stat.mode!=0040711 || stat.uid || stat.gid || stat.size!=2048 || stat.block!=512 || stat.mtime<=0) return 3;
        try { volume.mkdir("/etc/backup",0700);return 4; } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_EEXIST) return 5; }
        try { volume.stat("/etc/xRegistry.sys");return 6; } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_ENOENT) return 7; }
        try { volume.mkdir("/../escape",0700);return 8; } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_EINVAL) return 9; }
        try { native_fat::Volume duplicate(std::filesystem::u8path(argv[2]));return 11; } catch(const std::runtime_error&) {}
        const std::string filename="/etc/ação-😺.sys";bool exists=true;
        try { volume.stat(filename); } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_ENOENT) return 12;exists=false; }
        std::vector<uint8_t> payload(7000);for(size_t i=0;i<payload.size();++i) payload[i]=uint8_t(i*13);
        if(!exists) {
            const auto entry=volume.open(filename,0x42,0600);
            if(volume.write(entry,4093,payload.data(),7000)!=7000 || volume.size(entry)!=11093) return 13;
            try { volume.write(entry,UINT32_MAX,payload.data(),1);return 14; } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_ENOSPC) return 15; }
            const auto cleared=volume.open(filename,0x242,0600);if(volume.size(cleared)) return 16;
            if(volume.write(cleared,4093,payload.data(),7000)!=7000) return 17;
            volume.sync();
        }
        const auto entry=volume.open(filename,0x42,0600);std::vector<uint8_t> actual(12000,0xA5);
        if(volume.read(entry,0,actual.data(),12000)!=11093 || actual[11093]!=0xA5 || memcmp(actual.data()+4093,payload.data(),7000)) return 18;
        for(size_t i=0;i<4093;++i) if(actual[i]) return 19;
        if(volume.fstat(entry).mode!=0100600 || volume.read(entry,11093,actual.data(),1)) return 20;
        std::vector<uint8_t> full(16*1024*1024);
        constexpr uint32_t capacity=((32768-1-2*32-32)/4)*2048;
        try { volume.write(entry,0,full.data(),capacity);return 24; } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_ENOSPC) { fprintf(stderr,"Unexpected FAT exhaustion status %08X\n",(unsigned)e.code);return 25; } }
        if(volume.size(entry)!=11093 || volume.read(entry,4093,actual.data(),7000)!=7000 || memcmp(actual.data(),payload.data(),7000)) return 26;
        uint32_t cursor=0;uint8_t dirent[258];bool named=false;
        while(volume.readdir("/etc",cursor,dirent)) if(std::string((char*)dirent+2)=="ação-😺.sys") named=true;
        if(!named) return 21;
        for(unsigned i=0;i<65;++i) {
            const auto child="/etc/F"+std::to_string(i);
            try { volume.open(child,0,0); } catch(const native_fat::Error& e) { if(e.code!=(int32_t)CELL_ENOENT) return 22;volume.open(child,0x242,0600); }
        }
        if(volume.stat("/etc").size!=4096) return 23;
        puts("Virtual FAT: persistent allocated directories, original attribute/stat mapping, path errors");return 0;
    } catch(const std::exception& e) { fprintf(stderr,"FAT rejected: %s\n",e.what());return 10; }
    if(argc>=2 && !strcmp(argv[1],"diagnostic_pause")) {
        ppu_context suspended{};suspended.thread_id=2;suspended.gpr[11]=999;
        suspended.gpr[3]=0x123456789ABCDEF0ull;suspended.lr=0x45678;suspended.cia=0x12340;
        if(argc==3) {
            if(!strcmp(argv[2],"conditional")) { suspended.gpr[11]=22;suspended.gpr[5]=1; }
            ps3_native_syscall_gate(&suspended);return 10;
        }
        int32_t priorities[4]{1000,500,1,1};
        ppu_scheduler_begin();
        ppu_scheduler_register(1,&priorities[0]);ppu_scheduler_start(1);
        ppu_scheduler_attach(1);ppu_scheduler_checkpoint(1);
        ppu_scheduler_register(2,&priorities[1]);ppu_scheduler_start(2);
        std::atomic<bool> returned{false};std::atomic<unsigned> admitted{0};
        std::thread paused([&] {
            ppu_scheduler_attach(2);ppu_scheduler_checkpoint(2);
            ps3_native_syscall_gate(&suspended);returned=true;
        });
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(ppu_scheduler_diagnostic_count()!=1) {
            ppu_scheduler_checkpoint(1);std::this_thread::yield();
            if(std::chrono::steady_clock::now()>deadline) std::abort();
        }
        ppu_scheduler_wake(2);
        for(unsigned id:{3,4}) { ppu_scheduler_register(id,&priorities[id-1]);ppu_scheduler_start(id); }
        ppu_scheduler_block_current();
        auto work=[&](unsigned id) {
            ppu_scheduler_attach(id);ppu_scheduler_checkpoint(id);++admitted;
            while(admitted.load()!=2) {
                if(std::chrono::steady_clock::now()>deadline) std::abort();
                std::this_thread::yield();
            }
            ppu_scheduler_finish(id);
        };
        std::thread first(work,3),second(work,4);first.join();second.join();
        if(returned || ppu_scheduler_diagnostic_count()!=1 || suspended.gpr[3]!=0x123456789ABCDEF0ull) std::abort();
        ppu_scheduler_wake(1);ppu_scheduler_checkpoint(1);ppu_scheduler_finish(1);
        puts("Diagnostic suspension: no result, wake ignored, both PPE permits available to other threads");
        std::fflush(stdout);
        // The supervisor terminates this diagnostic; the suspended worker must never return.
        std::_Exit(0);
    }
    if(argc==2 && !strncmp(argv[1],"product_mode_",13)) {
        lv2_init_syscalls();uint8_t control[32]{};
        const bool secondary=!strncmp(argv[1],"product_mode_secondary_",23);
        guest_process_id process=0;
        if(secondary) {
            if(vm_init() || !(process=guest_process_create()) || !guest_process_bind(process)) return 6;
        }
        if(!strcmp(argv[1],"product_mode_masked")) control[27]=8;
        if(strcmp(argv[1],"product_mode_attributes")) ppu_process_set_control(control,sizeof control);
        ppu_context ctx{};ctx.gpr[11]=873;
        if(!strncmp(argv[1],"product_mode_virtual",20)) {
            if(vm_init() || vm_commit(0x10000,0x1000)) return 8;
            g_ppu_main_stack_addr=0x10000;g_ppu_main_stack_size=0x1000;
            uint8_t value=0xA5;
            if(ps3_native_sm_product_mode(&value) || value!=0xA5 || !ps3_native_sm_begin() ||
               !ps3_native_sm_product_mode(&value) || value!=0xFF || ps3_native_sm_product_mode(nullptr)) return 9;
            const auto query=[&](u64 address) { ctx.gpr[3]=address;lv2_syscall(&ctx);return (u32)ctx.gpr[3]; };
            memset(vm_base+0x10000,0xA5,32);
            if(query(0x10009) || query(0)!=(u32)CELL_EINVAL || query(UINT64_C(0x100010009))!=(u32)CELL_EFAULT ||
               query(0x20000)!=(u32)CELL_EFAULT) return 10;
            for(unsigned i=0;i<32;++i) if(vm_base[0x10000+i]!=(i==9?0xFF:0xA5)) return 11;
            const auto child=guest_process_create();
            if(!child || !guest_process_bind(child) || !guest_process_map_private(0x10000,0x10000) ||
               !ppu_process_set_control(control,sizeof control)) return 12;
            memset(guest_process_base()+0x10000,0x5A,32);
            if(query(0x10009)) return 13;
            for(unsigned i=0;i<32;++i) if(guest_process_base()[0x10000+i]!=(i==9?0xFF:0x5A)) return 14;
            if(!guest_process_bind(0) || !guest_process_destroy(child)) return 15;
            for(unsigned i=0;i<32;++i) if(vm_base[0x10000+i]!=(i==9?0xFF:0xA5)) return 16;
#ifdef _WIN32
            _putenv_s("PS3_PRODUCT_MODE","");
#else
            unsetenv("PS3_PRODUCT_MODE");
#endif
            if(!ps3_native_sm_begin()) return 17;
            value=0xA5;if(ps3_native_sm_product_mode(&value) || value!=0xA5) return 18;
            if(!strcmp(argv[1],"product_mode_virtual_reset")) { query(0x10009);return 19; }
            vm_shutdown();puts("Virtual product mode: one session policy, process-local one-byte copyout, bounds and reset");return 0;
        }
        if(!strcmp(argv[1],"product_mode_experimental")) {
            if(vm_init() || vm_commit(0x10000,0x1000)) return 1;
            g_ppu_main_stack_addr=0x10000;g_ppu_main_stack_size=0x1000;
            memset(vm_base+0x10000,0xA5,32);ctx.gpr[3]=0x10009;
            lv2_syscall(&ctx);if(ctx.gpr[3]) return 2;
            for(unsigned i=0;i<32;++i) if(vm_base[0x10000+i]!=(i==9 ? 0xFF : 0xA5)) return 3;
            vm_base[0x10009]=0xA5;ctx.gpr[3]=UINT64_C(0x100010009);lv2_syscall(&ctx);
            if((u32)ctx.gpr[3]!=(u32)CELL_EFAULT || vm_base[0x10009]!=0xA5) return 4;
            ctx.gpr[3]=0;lv2_syscall(&ctx);if((u32)ctx.gpr[3]!=(u32)CELL_EINVAL) return 5;
            vm_shutdown();puts("Explicit product-mode diagnostic: one byte, intact canaries, null/wide errors");return 0;
        }
        ctx.gpr[3]=!strcmp(argv[1],"product_mode_unbound") ||
                   !strcmp(argv[1],"product_mode_secondary_unbound") ? 0x10000 : 0;
        lv2_syscall(&ctx);
        if(secondary && (!guest_process_bind(0) || !guest_process_destroy(process))) return 7;
        return (strcmp(argv[1],"product_mode_null") && strcmp(argv[1],"product_mode_secondary_null")) ||
            (u32)ctx.gpr[3]!=(u32)CELL_EINVAL;
    }
    if(argc==3 && (!strcmp(argv[1],"storage_readonly_open") || !strcmp(argv[1],"storage_readonly_unknown"))) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        for(const char* mount:{"/dev_bdvd","/dev_flash"}) for(const char* tail:{"/own","/missing/new"})
            for(u32 flags:{1u,2u,0x241u,0x242u,0x441u,0xC1u}) {
                const auto path=std::string(mount)+tail;strcpy((char*)vm_base+0x31000,path.c_str());
                ppu_context c{};c.gpr[11]=801;c.gpr[3]=0x31000;c.gpr[4]=flags;
                if(!strcmp(argv[1],"storage_readonly_unknown")) c.gpr[4]=0x10001;
                c.gpr[5]=0x31400;c.gpr[6]=flags&0x40 ? 0600:0;
                memset(vm_base+0x313FC,0xA5,12);lv2_syscall(&c);
                if((u32)c.gpr[3]!=(u32)CELL_EROFS) return 2;
                for(unsigned byte=0;byte<12;++byte) if(vm_read8(0x313FC+byte)!=0xA5) return 3;
            }
        puts("Read-only disc/firmware writes: existing/missing paths, create/truncate/append/exclusive denied without descriptor writes");return 0;
    }
    if(argc==3 && !strcmp(argv[1],"storage_processes")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        ppu_context c{};
        const auto invoke=[&](u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;c.gpr[7]=0;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        const auto path=[&](const char* value) { std::strcpy((char*)guest_process_base()+0x31000,value); };
        memset(vm_base+0x30000,0xA5,0x10000);path("/dev_hdd0/own");
        if(invoke(801,0x31000,0,0x31200)) return 2;
        const u32 root_file=vm_read32(0x31200);
        if(invoke(802,root_file,0x31400,2,0x31300) || vm_read64(0x31300)!=2 || memcmp(vm_base+0x31400,"ow",2)) return 3;
        const std::vector<uint8_t> before(vm_base+0x30000,vm_base+0x40000);
        const auto child=guest_process_create();
        if(!child || !guest_process_bind(child) || !guest_process_map_private(0x30000,0x10000)) return 4;
        auto* memory=guest_process_base();memset(memory+0x30000,0x5A,0x10000);
        const auto foreign_read=invoke(802,root_file,0x31400,1,0x31300);
        const auto foreign_count=vm_read64(0x31300);
        const auto foreign_close=invoke(804,root_file);
        if(foreign_read!=(u32)CELL_EBADF || foreign_count!=UINT64_C(0x5A5A5A5A5A5A5A5A) || foreign_close!=(u32)CELL_EBADF) {
            std::fprintf(stderr,"Foreign filesystem descriptor: read=%08X count=%016llX close=%08X\n",foreign_read,(unsigned long long)foreign_count,foreign_close);return 5;
        }
        path("/dev_hdd0/own");
        if(invoke(808,0x31000,0x31600) || vm_read64(0x31624)!=5 ||
           invoke(801,0x31000,0,0x31200) || vm_read32(0x31200)!=root_file) return 6;
        const u32 child_file=vm_read32(0x31200);
        if(invoke(802,child_file,0x31400,5,0x31300) || vm_read64(0x31300)!=5 || memcmp(memory+0x31400,"owned",5) ||
           invoke(809,child_file,0x31600) || vm_read64(0x31624)!=5 ||
           invoke(818,child_file,0,0,0x31300) || vm_read64(0x31300) || invoke(820,child_file)!=(u32)CELL_EBADF) return 7;
        path("/dev_flash/own");vm_write32(0x31204,0x5A5A5A5A);
        if(invoke(801,0x31000,0x241,0x31204,0600)!=(u32)CELL_EROFS || vm_read32(0x31204)!=0x5A5A5A5A) return 8;
        uint8_t control[32]={0x40};if(!ppu_process_set_control(control,sizeof control)) return 19;
        path("/dev_hdd0/child-dir");
        if(invoke(811,0x31000,0700) || invoke(811,0x31000,0700)!=(u32)CELL_EEXIST ||
           !std::filesystem::is_directory(std::filesystem::u8path(argv[2])/std::filesystem::u8path("HDD-ação")/"child-dir")) return 20;
        path("/dev_hdd0");
        if(invoke(822,0x31000,0x32500,0x32510,0x32520) || !vm_read64(0x32500) ||
           !vm_read64(0x32510) || !vm_read64(0x32520) ||
           invoke(840,0x31000,0x32540,0x32550) || !vm_read64(0x32540) || vm_read64(0x32550)>vm_read64(0x32540)) return 21;
        path("/dev_flash");if(invoke(805,0x31000,0x31208)) return 9;
        const u32 child_dir=vm_read32(0x31208);
        if(invoke(806,child_dir,0x31708,0x31820) || vm_read64(0x31820)!=258 ||
           vm_read64(0x31700)!=UINT64_C(0x5A5A5A5A5A5A5A5A) || vm_read64(0x3180A)!=UINT64_C(0x5A5A5A5A5A5A5A5A)) return 10;
        path("/dev_flash/own");if(invoke(801,0x31000,0,0x3120C)) return 11;
#ifdef _WIN32
        const auto host_path=(std::filesystem::u8path(argv[2])/"firmware"/"own").wstring();
        auto exclusive=CreateFileW(host_path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(exclusive!=INVALID_HANDLE_VALUE) { CloseHandle(exclusive);return 17; }
        if(GetLastError()!=ERROR_SHARING_VIOLATION) return 18;
#endif
        if(!guest_process_bind(0) || memcmp(vm_base+0x30000,before.data(),before.size()) ||
           invoke(804,child_dir)!=(u32)CELL_EBADF || !guest_process_destroy(child)) return 12;
#ifdef _WIN32
        exclusive=CreateFileW(host_path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(exclusive==INVALID_HANDLE_VALUE) return 13;
        CloseHandle(exclusive);
#endif
        if(invoke(802,root_file,0x31400,3,0x31300) || vm_read64(0x31300)!=3 || memcmp(vm_base+0x31400,"ned",3) ||
           invoke(804,root_file)) return 14;
        const auto next=guest_process_create();
        if(!next || !guest_process_bind(next) || !guest_process_map_private(0x30000,0x10000)) return 15;
        memset(guest_process_base()+0x30000,0,0x10000);
        if(invoke(804,child_file)!=(u32)CELL_EBADF || invoke(807,child_dir)!=(u32)CELL_EBADF ||
           !guest_process_bind(0) || !guest_process_destroy(next)) return 16;
        puts("Filesystem process isolation: same descriptor numbers, independent positions and copyout, readonly firmware, real close on teardown");return 0;
    }
    if(argc==3 && !strncmp(argv[1],"storage_raw",11)) {
        // The console's boot order: raw checks, CELL_FS_SIMPLEFS, unmount, then the real volume.
        if(vm_init() || vm_commit(0x30000,0x20000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_fs_register();ppu_context c{};c.gpr[1]=0x3FF00;
        auto invoke=[&](u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0,u64 f=0,u64 g=0,u64 h=0,u64 i=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;c.gpr[7]=f;c.gpr[8]=g;c.gpr[9]=h;c.gpr[10]=i;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        const u64 disk=UINT64_C(0x0101000000000007);const auto region=[&](u64 n) { return disk|n<<32; };
        uint8_t control[32]{};ppu_process_set_control(control,sizeof control);
        if(invoke(600,disk,0,0x31000)!=(u32)CELL_EPERM || invoke(838,0x31000)!=(u32)CELL_EPERM) return 2;
        control[0]=0x40;ppu_process_set_control(control,sizeof control);
        u64 sectors[4]{};
        for(u32 n=0;n<3;++n) { if(invoke(609,region(n),0x31000) || !(sectors[n]=vm_read64(0x31028)) || vm_read32(0x31030)!=512) return 3; }
        if(invoke(609,region(3),0x31000)!=(u32)CELL_EINVAL || invoke(600,region(3),0,0x31000)!=(u32)CELL_ENOENT ||
           sectors[0]!=8+sectors[1]+sectors[2]) return 4;
        u32 handles[3];
        for(u32 n=0;n<3;++n) { if(invoke(600,region(n),0,0x31000)) return 5;handles[n]=vm_read32(0x31000); }
        const auto read=[&](u32 n,u64 at,u32 count) { return invoke(602,handles[n],0,at,count,0x32000,0x31010,0); };
        if(read(0,0,1) || vm_read32(0x31010)!=1 || vm_read64(0x32010)!=0x0FACE0FF || vm_read64(0x32018)!=0xDEADFACE ||
           vm_read64(0x32030)!=8 || vm_read64(0x32038)!=sectors[1] ||
           vm_read64(0x320C0)!=8+sectors[1] || vm_read64(0x320C8)!=sectors[2]) return 6;
        if(read(0,sectors[0],1)!=(u32)CELL_EINVAL || read(1,sectors[1]-1,2)!=(u32)CELL_EINVAL ||
           invoke(602,0x45FFFF00,0,0,1,0x32000,0x31010)!=(u32)CELL_ESRCH) return 7;
        if(read(2,0,1) || vm_base[0x321FE]!=0x55 || vm_base[0x321FF]!=0xAA || memcmp(vm_base+0x32052,"FAT32",5)) return 8;
        memset(vm_base+0x31100,0,32);vm_base[0x3110B]=0xEC;vm_write32(0x3110C,1);vm_write32(0x31110,1);vm_write32(0x31114,1);vm_write32(0x31118,512);
        vm_write64(0x31130,1);
        if(invoke(616,handles[0],2,0x31100,32,0x32000,512,0x31130) || vm_read64(0x31130) || vm_base[0x32000]!=0x40 || vm_base[0x32001] ||
           vm_base[0x320D5]!=0x40) return 21;
        u64 lba48=0;for(u32 i=0;i<8;++i) lba48|=u64(vm_base[0x320C8+i])<<(8*i);
        if(lba48!=sectors[0] || invoke(616,handles[0],2,0x31100,32,0,512,0x31130)!=(u32)CELL_EFAULT) return 22;
        if(!strcmp(argv[1],"storage_raw_command")) { vm_base[0x3110B]=0xCA;invoke(616,handles[0],2,0x31100,32,0x32000,512,0x31130);return 23; }
        if(!strcmp(argv[1],"storage_raw_data")) { read(1,sectors[1]/2|1,1);return 9; }
        // The unmounted volume answers no path until something is mounted there.
        strcpy((char*)vm_base+0x31200,"/dev_hdd0");strcpy((char*)vm_base+0x31240,"/dev_hdd0/own");
        strcpy((char*)vm_base+0x31280,"CELL_FS_UTILITY:HDD0");strcpy((char*)vm_base+0x312C0,"CELL_FS_SIMPLEFS");
        strcpy((char*)vm_base+0x31300,"CELL_FS_IOS:PATA1_HDD_DRIVE");strcpy((char*)vm_base+0x31340,"CELL_FS_UFS");
        if(invoke(801,0x31240,0,0x31000)!=(u32)CELL_ENOTMOUNTED || invoke(808,0x31240,0x31400)!=(u32)CELL_ENOTMOUNTED ||
           invoke(805,0x31200,0x31000)!=(u32)CELL_ENOTMOUNTED) return 10;
        if(invoke(837,0x31280,0x312C0,0x31200) || invoke(837,0x31300,0x31340,0x31200)!=(u32)CELL_EBUSY) return 11;
        if(invoke(801,0x31200,2,0x31000)) return 12;
        const u32 fd=vm_read32(0x31000);
        if(invoke(809,fd,0x31400) || vm_read64(0x31424)!=sectors[1]*512) return 13;
        if(invoke(818,fd,65536,0,0x31008) || vm_read64(0x31008)!=65536 || invoke(802,fd,0x33000,8192,0x31008) || vm_read64(0x31008)!=8192) return 14;
        // fsck_ffs 4.93 0xCBFE9A0..0xCBFED6C: location, sizes, and the last group's copy.
        const u32 fs=0x33000,groups=vm_read32(fs+0x2C),fragment=vm_read32(fs+0x34);
        if(vm_read32(fs+0x55C)!=0x19540119 || vm_read64(fs+0x3E8)!=65536 || vm_read32(fs+0x30)<4096 ||
           vm_read32(fs+0x68)>8192 || fragment>>vm_read32(fs+0x64)!=512 || fragment*vm_read32(fs+0x38)!=vm_read32(fs+0x30) ||
           vm_read64(fs+0x438)*fragment!=sectors[1]*512 || vm_base[fs+0xD1]!=1 || vm_read32(fs+0x520)!=2 ||
           (vm_read64(fs+0x438)+vm_read32(fs+0xBC)-1)/vm_read32(fs+0xBC)!=groups) return 15;
        const u64 copy=(u64(vm_read32(fs+0xBC))*(groups-1)+vm_read32(fs+8))*fragment;
        if(invoke(818,fd,copy,0,0x31008) || invoke(802,fd,0x36000,8192,0x31008) || memcmp(vm_base+fs,vm_base+0x36000,8192)) return 16;
        if(!strcmp(argv[1],"storage_raw_write")) { invoke(803,fd,0x33000,512,0x31008);return 17; }
        if(invoke(838,0x31200)!=(u32)CELL_EBUSY || invoke(804,fd) || invoke(838,0x31200)) return 18;
        if(invoke(837,0x31300,0x31340,0x31200) || invoke(837,0x31280,0x312C0,0x31200)!=(u32)CELL_EBUSY ||
           invoke(801,0x31240,0,0x31000) || invoke(802,vm_read32(0x31000),0x33000,5,0x31008) || memcmp(vm_base+0x33000,"owned",5) ||
           invoke(804,vm_read32(0x31000))) return 19;
        for(const u32 handle:handles) if(invoke(601,handle) || invoke(601,handle)!=(u32)CELL_ENOENT) return 20;
        return 0;
    }
    if(argc==3 && (!strcmp(argv[1],"storage_devices") || !strcmp(argv[1],"storage_escape") || !strcmp(argv[1],"storage_info_missing") || !strcmp(argv[1],"storage_list_limit"))) {
        namespace fs=std::filesystem;
        const auto root=fs::u8path(argv[2]);
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_fs_register();ppu_context c{};c.gpr[1]=0x3FF00;
        auto invoke=[&](u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        char first[4096],second[4096],third[4096];
        if(!strcmp(argv[1],"storage_list_limit")) {
            uint8_t root_control[32]{};root_control[0]=0x40;ppu_process_set_control(root_control,sizeof root_control);
            invoke(611,0,0,4097,UINT64_MAX);return 29;
        }
        if(!strcmp(argv[1],"storage_escape")) {
            ps3_native_storage_translate("/dev_hdd0/../escaped",first,sizeof first,nullptr);return 2;
        }
        if(!strcmp(argv[1],"storage_info_missing")) {
            uint8_t root_control[32]{};root_control[0]=0x40;ppu_process_set_control(root_control,sizeof root_control);
            invoke(609,UINT64_C(0x0100000000000001),0x31040);return 25;
        }
        const auto same=[&] {
            if(!ps3_native_storage_translate("/dev_hdd0/own",first,sizeof first,nullptr) ||
                cellfs_translate_path("/dev_hdd0/own",second,sizeof second)) return false;
            sys_fs_translate_path("/dev_hdd0/own",third,sizeof third);
            return !strcmp(first,second) && !strcmp(first,third) && fs::exists(fs::u8path(first));
        };
        if(!same()) return 3;
        if(!ps3_native_storage_translate("/dev_flash2",first,sizeof first,nullptr) ||
            fs::u8path(first)!=root/"flash2" ||
            ps3_native_fs_existing_mount("CELL_FS_IOS:BUILTIN_FLASH","CELL_FS_FAT","/dev_flash2",first)!=(s32)CELL_EBUSY) return 19;
        if(!ps3_native_storage_translate("/dev_hdd0",first,sizeof first,nullptr) ||
            ps3_native_fs_existing_mount("CELL_FS_IOS:PATA1_HDD_DRIVE","CELL_FS_UFS","/dev_hdd0",first)!=(s32)CELL_EBUSY) return 50;
        strcpy((char*)vm_base+0x31200,"/dev_hdd0/own");
        c.gpr[4]=0;c.gpr[5]=0x31100;c.gpr[6]=c.gpr[7]=c.gpr[8]=0;
        call(c,"cellFsOpen",0x31200);if(c.gpr[3]) return 4;
        const u32 fd=vm_read32(0x31100);
        c.gpr[4]=0x31300;c.gpr[5]=5;c.gpr[6]=0x31108;call(c,"cellFsRead",fd);
        if(c.gpr[3] || vm_read64(0x31108)!=5 || memcmp(vm_base+0x31300,"owned",5)) return 5;
        call(c,"cellFsClose",fd);if(c.gpr[3]) return 6;
        strcpy((char*)vm_base+0x31200,"/dev_flash/own");
        if(invoke(801,0x31200,0,0x31100) || invoke(802,vm_read32(0x31100),0x31300,5,0x31108) ||
           vm_read64(0x31108)!=5 || memcmp(vm_base+0x31300,"owned",5) || invoke(804,vm_read32(0x31100))) return 27;
        if(invoke(801,0x31200,1,0x31100)!=(u32)CELL_EROFS) return 28;
        vm_write32(0x31010,1);vm_write32(0x31014,1);
        if(invoke(128,0x31000,0x31010,0,32)) return 7;
        const u32 q=vm_read32(0x31000);uint8_t control[32]{};
        ppu_process_set_control(control,sizeof control);vm_write32(0x31040,0xA5A5A5A5);
        if(invoke(609,UINT64_C(0x0100000000000001),0x31040)!=(u32)CELL_EPERM ||
            vm_read32(0x31040)!=0xA5A5A5A5) return 24;
        if(invoke(600,UINT64_C(0x0101000000000007),0,0x31040)!=(u32)CELL_EPERM ||
            vm_read32(0x31040)!=0xA5A5A5A5) return 47;
        if(invoke(612,0,q,0x31040)!=(u32)CELL_EPERM || vm_read32(0x31040)!=0xA5A5A5A5) return 8;
        vm_write32(0x31804,0xA5A5A5A5);
        if(invoke(610,UINT64_MAX,0x31804)!=(u32)CELL_EPERM ||
           invoke(611,0,0,4097,UINT64_MAX)!=(u32)CELL_EPERM || vm_read32(0x31804)!=0xA5A5A5A5) return 40;
        control[0]=0x40;ppu_process_set_control(control,sizeof control);
        if(invoke(610,0x31800,0x31804) || vm_read32(0x31804)!=2) return 41;
        const u32 device_revision=vm_read32(0x31800);
        if(invoke(610,0x31808,0x31808) || vm_read32(0x31808)!=2 ||
           invoke(610,0x3180C,UINT64_MAX)!=(u32)CELL_EFAULT || vm_read32(0x3180C)!=device_revision) return 42;
        vm_write32(0x31804,0xA5A5A5A5);
        if(invoke(610,UINT64_MAX,0x31804)!=(u32)CELL_EFAULT || vm_read32(0x31804)!=0xA5A5A5A5 ||
           invoke(610,0x31800,0x31804) || vm_read32(0x31800)!=device_revision) return 43;
        if(invoke(611,device_revision,0,2,0x31810) ||
           vm_read64(0x31810)!=UINT64_C(0x0100000000000001) ||
           vm_read64(0x31818)!=UINT64_C(0x0101000000000007)) return 44;
        vm_write64(0x31820,UINT64_C(0xA5A5A5A5A5A5A5A5));
        if(invoke(611,device_revision+1,0,2,0x31820)!=(u32)CELL_EINVAL ||
           vm_read64(0x31820)!=UINT64_C(0xA5A5A5A5A5A5A5A5) ||
           invoke(611,device_revision,0,0,UINT64_MAX)!=(u32)CELL_EINVAL ||
           invoke(611,device_revision,UINT32_MAX,1,0x31820)!=(u32)CELL_EINVAL ||
           invoke(611,device_revision,0,2,UINT64_MAX)!=(u32)CELL_EFAULT) return 45;
        if(invoke(611,(UINT64_C(1)<<32)|device_revision,(UINT64_C(1)<<32)|1,(UINT64_C(1)<<32)|1,0x31820) ||
           vm_read64(0x31820)!=UINT64_C(0x0101000000000007)) return 46;
        if(invoke(609,UINT64_C(0x0101000000000042),0x31040)!=(u32)CELL_EINVAL ||
            invoke(609,UINT64_C(0x0101000000000042),0)!=(u32)CELL_EINVAL ||
            vm_read32(0x31040)!=0xA5A5A5A5) return 26;
        for(const u64 device:{UINT64_C(0),UINT64_C(0x0101000000000007),UINT64_C(0x0100000000000001)})
            if(invoke(600,device,0,0x31040)!=(u32)CELL_ENOENT || vm_read32(0x31040)!=0xA5A5A5A5) return 48;
        // Whole-device capacities exist only under the declared virtual profile.
#ifdef _WIN32
        _putenv_s("PS3_STORAGE_PROFILE","virtual-fat16-v1");
#else
        setenv("PS3_STORAGE_PROFILE","virtual-fat16-v1",1);
#endif
        for(const u64 device:{UINT64_C(0x0101000000000007),UINT64_C(0x0100000000000001)}) {
            memset(vm_base+0x31C00,0xA5,72);
            const bool flash=device==UINT64_C(0x0100000000000001);
            if(invoke(609,device,0x31C00) || strcmp((char*)vm_base+0x31C00,"unnamed") || vm_read64(0x31C20) ||
               (flash ? vm_read64(0x31C28)!=0x80000 : !vm_read64(0x31C28)) || vm_read32(0x31C30)!=512 ||
               vm_read32(0x31C34)!=1 || vm_read64(0x31C38)!=UINT64_C(0x0001010000000001) ||
               vm_read64(0x31C40)!=UINT64_C(0xA5A5A5A5A5A5A5A5) ||
               invoke(609,device,UINT64_MAX)!=(u32)CELL_EFAULT) return 49;
        }
#ifdef _WIN32
        _putenv_s("PS3_STORAGE_PROFILE","");
#else
        unsetenv("PS3_STORAGE_PROFILE");
#endif
        if(invoke(612,99,q,0x31040)!=(u32)CELL_ESRCH || invoke(612,0,0,0x31040)!=(u32)CELL_ESRCH ||
            invoke(612,0,q,UINT64_MAX)!=(u32)CELL_EFAULT || invoke(612,0,q,0x31040)) return 9;
        const u32 source=vm_read32(0x31040);std::set<u64> devices;
        const u64 event_source=UINT64_C(0x8000000000000000)|source;
        for(unsigned i=0;i<2;++i) {
            if(invoke(130,q,0,1000) || c.gpr[4]!=event_source || c.gpr[5]!=0x101 || c.gpr[6]) return 10;
            devices.insert(c.gpr[7]);
        }
        if(devices!=std::set<u64>{UINT64_C(0x0101000000000007),UINT64_C(0x0100000000000001)} ||
            invoke(130,q,0,1)!=(u32)CELL_ETIMEDOUT || invoke(128,0x31000,0x31010,0,32)) return 11;
        const u32 q2=vm_read32(0x31000);
        if(invoke(612,0,q2,0x31044) || vm_read32(0x31044)!=source || invoke(130,q2,0,1)!=(u32)CELL_ETIMEDOUT) return 12;
        std::memset(vm_base+0x31900,0xA5,128);
        const auto observer=guest_process_create();
        if(!observer || !guest_process_bind(observer) || !guest_process_map_private(0x30000,0x10000) ||
            !ppu_process_set_control(control,sizeof control)) return 49;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        vm_write32(0x31010,1);vm_write32(0x31014,1);vm_write32(0x31900,0xA5A5A5A5);
        if(invoke(128,0x31000,0x31010,0,32) || invoke(612,0,q,0x31900)!=(u32)CELL_ESRCH ||
            vm_read32(0x31900)!=0xA5A5A5A5) return 50;
        const u32 observer_queue=vm_read32(0x31000);
        if(invoke(612,0,observer_queue,0x31900) || vm_read32(0x31900)!=source ||
            invoke(610,0x31910,0x31914) || vm_read32(0x31910)!=device_revision || vm_read32(0x31914)!=2 ||
            invoke(611,device_revision,0,2,0x31920) ||
            std::set<u64>{vm_read64(0x31920),vm_read64(0x31928)}!=devices || !guest_process_bind(0)) return 51;
        for(unsigned i=0;i<128;++i) if(vm_read8(0x31900+i)!=0xA5) return 52;
        const auto change=[](const char* name,const fs::path& path) {
#ifdef _WIN32
            const std::wstring key(name,name+strlen(name));_wputenv_s(key.c_str(),path.c_str());
#else
            setenv(name,path.c_str(),1);
#endif
        };
        const auto pair=[&](u32 queue,u64 device) {
            for(u64 kind:{0x102ull,0x101ull})
                if(invoke(130,queue,0,1000) || c.gpr[4]!=event_source || c.gpr[5]!=kind || c.gpr[6] || c.gpr[7]!=device) return false;
            return true;
        };
        change("PS3_HDD0_ROOT",root/"other");
        if(!same() || fs::u8path(first)!=root/"other"/"own" || !pair(q,UINT64_C(0x0101000000000007)) ||
            !pair(q2,UINT64_C(0x0101000000000007))) return 13;
        if(!guest_process_bind(observer) || !pair(observer_queue,UINT64_C(0x0101000000000007)) ||
            invoke(129,observer_queue,0) || !guest_process_bind(0) || !guest_process_destroy(observer)) return 53;
        if(invoke(611,device_revision,0,2,0x31810)!=(u32)CELL_EINVAL ||
           invoke(610,0x31800,0x31804) || vm_read32(0x31800)==device_revision || vm_read32(0x31804)!=2) return 47;
        const auto epoch=sys_event_queue_generation(q);
        if(invoke(129,q,0) || invoke(128,0x31000,0x31010,0,32) || vm_read32(0x31000)!=q || sys_event_queue_generation(q)==epoch) return 14;
        change("PS3_FLASH3_ROOT",root/"other");
        if(!same() || !pair(q2,UINT64_C(0x0100000000000001)) || invoke(130,q,0,1)!=(u32)CELL_ETIMEDOUT) return 15;
        if(invoke(612,0,q,0x31040) || vm_read32(0x31040)!=source) return 16;
        change("PS3_FLASH2_ROOT",root/"other");
        if(!same() || !pair(q,UINT64_C(0x0100000000000001)) || !pair(q2,UINT64_C(0x0100000000000001))) return 17;
        change("PS3_VFS_DISC",fs::path("present"));
        if(!ps3_native_storage_translate("/dev_bdvd/firmware/own",first,sizeof first,nullptr) ||
            fs::u8path(first)!=root/"firmware"/"own" || !fs::exists(fs::u8path(first))) return 20;
        if(invoke(610,0x31800,0x31804) || vm_read32(0x31804)!=3 ||
           invoke(611,vm_read32(0x31800),0,3,0x31810) ||
           vm_read64(0x31818)!=UINT64_C(0x0101000000000006)) return 48;
        for(u32 route:{q,q2})
            if(invoke(130,route,0,1000) || c.gpr[4]!=event_source || c.gpr[5]!=0x101 || c.gpr[6] ||
                c.gpr[7]!=UINT64_C(0x0101000000000006)) return 21;
        change("PS3_VFS_DISC",fs::path("none"));
        if(!same()) return 22;
        for(u32 route:{q,q2})
            if(invoke(130,route,0,1000) || c.gpr[4]!=event_source || c.gpr[5]!=0x102 || c.gpr[6] ||
                c.gpr[7]!=UINT64_C(0x0101000000000006)) return 23;
        if(invoke(129,q,0) || invoke(129,q2,0)) return 18;
        vm_shutdown();puts("Single storage catalog: Unicode backing, three VFS paths, real I/O, root permissions, initial media, remount ordering, stable context and stale queue rejection");return 0;
    }
    if ((argc==2 || argc==3) && !strcmp(argv[1],"process_threads")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        lv2_init_syscalls();ppu_install_thread_trampoline();ppu_thread_register_main();
        if(ppu_mm_take().ld_span<=0 || ppu_mm_take().st_span<=0) return 21;
        // A single-precision transfer must not quiet signaling NaNs in packed data.
        for(u32 word:{0x7f800001u,0xff812345u,0x7fc12345u,0xff800000u,0x80000000u,1u,0x3fc00000u}) {
            bool update=false;
            for(auto transfer:{own_memory_func_00031090,own_memory_func_000310A0,
                               own_memory_func_000310B0,own_memory_func_000310C0}) {
                ppu_context fp{};fp.thread_id=1;
                fp.gpr[3]=0x36200;fp.gpr[4]=0x36300;fp.gpr[5]=4;
                vm_write32(0x36204,word);vm_write32(0x36304,~word);
                transfer(&fp);
                if(vm_read32(0x36304)!=word || fp.gpr[3]!=(update?0x36204:0x36200) ||
                   fp.gpr[4]!=(update?0x36304:0x36300)) return 40;
                u64 wide;memcpy(&wide,&fp.fpr[1],sizeof wide);
                if(word==0x7f800001u && wide!=UINT64_C(0x7ff0000020000000)) return 41;
                update=!update;
            }
        }
        ppu_context root_memory{};root_memory.thread_id=1;root_memory.gpr[3]=0x36000;
        vm_write32(0x36000,0x87654321);own_memory_func_00031070(&root_memory);
        if(root_memory.gpr[4]!=0x87654321) return 22;
        root_memory.gpr[3]=0x36100;own_memory_func_00031080(&root_memory);
        if(vm_read32(0x36100)!=0x87654321) return 23;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        root_memory.gpr[3]=0x36007;own_memory_func_00031040(&root_memory);
        const auto* root_vector=reinterpret_cast<const u8*>(&root_memory.vr[2]);
        for(unsigned i=0;i<16;++i)
            if(root_vector[i]!=(i<4 ? u8(0x87654321u>>(24-i*8)) : 0)) return 24;
        root_memory.gpr[3]=0x36107;own_memory_func_00031050(&root_memory);
        if(vm_read32(0x36100)!=0x87654321 || vm_read32(0x3610C)) return 25;
        vm_write32(0x34000,0xDEADBEEF);
        const auto root_pid=(u32)sys_process_getpid();
        guest_process_id processes[]={guest_process_create(),guest_process_create()};u64 ids[2]{},mains[2]{};u32 stacks[2]{},pids[2]{};
        for(unsigned i=0;i<2;++i) {
            if(!processes[i] || !guest_process_bind(processes[i]) || !guest_process_map_private(0x10000,0x30000)) return 2;
            mains[i]=ppu_thread_register_main_priority(1000+i);
            if(!mains[i] || mains[i]==1 || ppu_thread_register_main()!=mains[i]) return 15;
            if(argc==3) {
                ppu_context invalid{};invalid.thread_id=mains[i];
                invalid.gpr[3]=!strcmp(argv[2],"raw_unmapped") ? 0x50000000 : UINT64_C(0x100036000);
                if(!strcmp(argv[2],"raw_store_wrap")) own_memory_func_00031050(&invalid);
                else own_memory_func_00031000(&invalid);
                return 17;
            }
            ppu_register_function(0x12400,i ? process_worker_second : process_worker_first);
            const u8 control[32]{};if(!ppu_process_set_control(control,sizeof control)) return 18;
            vm_write32(0x31000,0x1234A000+i);
            vm_write32(0x31200,0x12400);vm_write32(0x31204,0x12340000+i);
            ppu_context c{};c.thread_id=mains[i];c.gpr[11]=1;lv2_syscall(&c);
            pids[i]=(u32)c.gpr[3];if(!pids[i] || pids[i]==root_pid || pids[i]!=(u32)sys_process_getpid()) return 19;
            vm_write32(0x31220,0x31200);vm_write32(0x31224,0x3F000);
            c.gpr[11]=52;c.gpr[3]=0x32000;c.gpr[4]=0x31220;c.gpr[5]=0x34000;
            c.gpr[6]=0;c.gpr[7]=1000;c.gpr[8]=0x4000;c.gpr[9]=1;c.gpr[10]=0;
            lv2_syscall(&c);if(c.gpr[3]) return 3;
            ids[i]=vm_read64(0x32000);if(!ids[i] || ids[i]>PPU_THREAD_MAX) return 4;
            c.gpr[11]=53;c.gpr[3]=ids[i];lv2_syscall(&c);if(c.gpr[3]) return 20;
            stacks[i]=g_ppu_threads[ids[i]-1].stack_addr;
            if(!guest_process_range_backed(stacks[i],0x4000) ||
               guest_process_range_backed(stacks[i]-vm_host_page_size(),vm_host_page_size()) ||
               !ppu_thread_stack_range_backed(stacks[i],0x4000)) return 5;
        }
        if(ids[0]==ids[1] || pids[0]==pids[1] || !guest_process_bind(0) || (u32)sys_process_getpid()!=root_pid) return 6;
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while((!process_worker_ready[0] || !process_worker_ready[1]) && std::chrono::steady_clock::now()<deadline) std::this_thread::yield();
        if(!process_worker_ready[0] || !process_worker_ready[1] || vm_read32(0x34000)!=0xDEADBEEF) return 7;
        if(guest_process_destroy(processes[0]) || guest_process_destroy(processes[1])) return 8;
        if(!guest_process_bind(processes[1])) return 9;
        ppu_context c{};c.thread_id=mains[1];
        for(auto number:{44,48,45}) {
            c.gpr[11]=number;c.gpr[3]=ids[0];c.gpr[4]=0x35000;lv2_syscall(&c);
            if((u32)c.gpr[3]!=(u32)CELL_ESRCH) return 10;
        }
        if(ppu_thread_stack_range_backed(stacks[0],16)) return 10;
        int32_t priority;if(!ppu_thread_priority(ids[0],&priority) || priority!=1000) return 11;
        process_workers_release=true;
        for(unsigned i=0;i<2;++i) {
            if(!guest_process_bind(processes[i])) return 12;
            c={};c.thread_id=mains[i];c.gpr[11]=44;c.gpr[3]=ids[i];c.gpr[4]=0x35000;lv2_syscall(&c);
            if(c.gpr[3] || vm_read64(0x35000)!=0x1122334455667700ull+i ||
               vm_read32(0x34000)!=0x1234A000+i || guest_process_range_backed(stacks[i],16)) return 13;
            if(!ppu_thread_unregister_main(mains[i])) return 16;
        }
        if(!guest_process_bind(0) || !guest_process_destroy(processes[0]) || !guest_process_destroy(processes[1]) ||
           guest_process_release(processes[0]) || guest_process_retain(processes[0]) || vm_read32(0x34000)!=0xDEADBEEF) return 14;
        vm_shutdown();puts("PPU workers inherit guest address spaces, dispatch equal PCs independently, retain process/stack lifetimes and reject foreign IDs");return 0;
    }
    if ((argc==2 || argc==3) && !strcmp(argv[1],"process_events")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_thread_register_main();vm_write32(0x31000,0xDEADBEEF);
        const guest_process_id processes[]={guest_process_create(),guest_process_create()};
        u64 mains[2]{},pids[2]{},epochs[2]{};u32 queues[2]{},ports[2]{},locals[2]{};
        ppu_context c{};
        auto call=[&](u32 n,u64 a=0,u64 b=0,u64 d=0,u64 e=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        const u64 key=UINT64_C(0x8000AA5500000010);
        for(unsigned i=0;i<2;++i) {
            if(!processes[i] || !guest_process_bind(processes[i]) ||
               !guest_process_map_private(0x30000,0x10000)) return 2;
            mains[i]=ppu_thread_register_main();c.thread_id=mains[i];
            if(call(1)) { pids[i]=c.gpr[3]; } else return 3;
            vm_write32(0x31020,1);vm_write32(0x31024,1);vm_write64(0x31028,0x4142434445464748ull+i);
            vm_write32(0x31000,0xA5A5A5A5);
            if(call(128,UINT64_C(0x100031000),0x31020,key+i,4)!=(u32)CELL_EFAULT ||
               call(128,0x31000,0x40000,key+i,4)!=(u32)CELL_EFAULT ||
               vm_read32(0x31000)!=0xA5A5A5A5 || call(128,0x31000,0x31020,key+i,4)) return 4;
            queues[i]=vm_read32(0x31000);epochs[i]=sys_event_queue_generation(queues[i]);
            if(!queues[i] || !epochs[i] || call(134,0x31004,3,0) || call(134,0x31008,1,0)) return 5;
            ports[i]=vm_read32(0x31004);locals[i]=vm_read32(0x31008);
            if(!ports[i] || !locals[i] || sys_event_find_queue_by_key(key+i)!=queues[i]) return 6;
        }
        if(!guest_process_bind(0) || vm_read32(0x31000)!=0xDEADBEEF) return 7;
        c.thread_id=1;
        for(unsigned i=0;i<2;++i) if(call(129,queues[i])!=(u32)CELL_ESRCH ||
            call(138,ports[i])!=(u32)CELL_ESRCH) return 8;
        for(unsigned i=0;i<2;++i) {
            const unsigned other=1-i;
            if(!guest_process_bind(processes[i])) return 9;
            c.thread_id=mains[i];
            if(argc==3) { sys_event_init(nullptr);return 25; }
            if(call(128,0x31010,0x31020,key+other,4)!=(u32)CELL_EEXIST) return 10;
            for(u32 n:{129,130,131,133}) if(call(n,queues[other])!=(u32)CELL_ESRCH) return 11;
            for(u32 n:{135,137,138}) if(call(n,ports[other])!=(u32)CELL_ESRCH) return 12;
            if(call(140,ports[other],key+i)!=(u32)CELL_ESRCH ||
               call(136,locals[i],queues[other])!=(u32)CELL_ESRCH ||
               call(136,locals[i],queues[i]) || call(138,locals[i],11,22,33) ||
               call(130,queues[i],0,1000) || c.gpr[4]!=((pids[i]<<32)|locals[i]) ||
               c.gpr[5]!=11 || c.gpr[6]!=22 || c.gpr[7]!=33 ||
               call(137,locals[i]) || call(135,locals[i])) return 13;
        }
        for(unsigned i=0;i<2;++i) {
            const unsigned other=1-i;
            if(!guest_process_bind(processes[i])) return 24;
            c.thread_id=mains[i];
            if(call(140,ports[i],key+other) ||
               call(138,ports[i],UINT64_C(0x1122334455667788),UINT64_C(0x8877665544332211),i)) return 14;
        }
        for(unsigned i=0;i<2;++i) {
            const unsigned other=1-i;
            if(!guest_process_bind(processes[i])) return 15;
            c.thread_id=mains[i];
            vm_write32(0x31100,0xA5A5A5A5);
            if(call(131,queues[i],0x31080,4,0x31100) || vm_read32(0x31100)!=1 ||
               vm_read64(0x31080)!=((pids[other]<<32)|ports[other]) ||
               vm_read64(0x31088)!=UINT64_C(0x1122334455667788) ||
               vm_read64(0x31090)!=UINT64_C(0x8877665544332211) || vm_read64(0x31098)!=other ||
               call(137,ports[i]) || !ppu_thread_unregister_main(mains[i])) return 16;
        }
        if(!guest_process_bind(0) || guest_process_destroy(processes[0]) || guest_process_destroy(processes[1])) return 17;
        for(unsigned i=0;i<2;++i) {
            if(!guest_process_bind(processes[i])) return 18;
            c.thread_id=ppu_thread_register_main();
            if(call(135,ports[i]) || !ppu_thread_unregister_main(c.thread_id)) return 19;
        }
        if(!guest_process_bind(0) || guest_process_destroy(processes[0]) || guest_process_destroy(processes[1])) return 20;
        for(unsigned i=0;i<2;++i) {
            if(!guest_process_bind(processes[i])) return 21;
            c.thread_id=ppu_thread_register_main();
            if(call(129,queues[i]) || !ppu_thread_unregister_main(c.thread_id) ||
               sys_event_queue_push_generation(queues[i],epochs[i],1,2,3,4)!=(int32_t)CELL_ESRCH) return 22;
        }
        if(!guest_process_bind(0) || !guest_process_destroy(processes[0]) || !guest_process_destroy(processes[1]) ||
           vm_read32(0x31000)!=0xDEADBEEF) return 23;
        vm_shutdown();puts("LV2 event queues/ports retain their process, reject foreign handles, transfer real IPC records and preserve private BE outputs");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"scheduler_order")) {
        // Thread 4 outranks three peers. The peers must fill released contexts
        // in start order (3,1,2), regardless of host worker arrival order.
        int32_t priority[] = {100,100,100,50};
        ppu_scheduler_begin();
        for (unsigned id=1;id<=4;++id) ppu_scheduler_register(id,&priority[id-1]);
        for (unsigned id : {3u,1u,2u,4u}) ppu_scheduler_start(id);
        std::atomic<unsigned> admitted{},released{};
        auto signal=[](std::atomic<unsigned>& bits,unsigned mask) {
            bits.fetch_or(mask);
            bits.notify_all();
        };
        auto await_all=[](std::atomic<unsigned>& bits,unsigned mask) {
            for (unsigned v=bits.load(); (v&mask)!=mask; v=bits.load()) bits.wait(v);
        };
        std::thread workers[4];
        for (unsigned id=1;id<=4;++id) workers[id-1]=std::thread([&,id] {
            const unsigned bit=1u<<(id-1);
            ppu_scheduler_attach(id);
            ppu_scheduler_checkpoint(id);
            signal(admitted,bit);
            await_all(released,bit);
            ppu_scheduler_finish(id);
        });
        await_all(admitted,12);
        bool ok=admitted.load()==12;
        signal(released,8);
        await_all(admitted,13);
        ok=ok && admitted.load()==13;
        signal(released,4);
        await_all(admitted,15);
        signal(released,3);
        for (auto& worker : workers) worker.join();
        return ok ? 0 : 1;
    }
    if (argc==2 && !strcmp(argv[1],"scheduler_capacity")) {
        // Sparse physical IDs, including the highest bit. No worker may
        // reuse another worker's core or the one left for the PPU.
        constexpr uint64_t available = UINT64_C(0x8000000000000555);
        uint64_t used = 0;
        for (unsigned i=0; i<=6; ++i) {
            const auto core = cell_worker_core(available, i, 6);
            if (!core || (core & (core-1)) || (core & used) || !(core & available)) return 21;
            used |= core;
        }
        if (used != available || cell_worker_core(0x3F, 0, 6) ||
            cell_worker_core(available, 7, 6) || cell_worker_core(available, 0, 5) ||
            cell_worker_core(0xff00, 0, 6) != 0x100 || cell_worker_core(0xff00, 6, 6) != 0x4000) return 22;
        // Every table slot is schedulable: the last one outranks and inherits like the first.
        static int32_t priorities[PPU_THREAD_MAX];
        ppu_scheduler_begin();
        for(unsigned id=1;id<=PPU_THREAD_MAX;++id) {
            priorities[id-1]=1000;ppu_scheduler_register(id,&priorities[id-1]);
        }
        ppu_scheduler_start(1);ppu_scheduler_attach(1);ppu_scheduler_checkpoint(1);
        priorities[PPU_THREAD_MAX-1]=10;ppu_scheduler_start(PPU_THREAD_MAX);
        std::atomic<bool> entered{false};
        std::thread last([&] {
            ppu_scheduler_attach(PPU_THREAD_MAX);ppu_scheduler_checkpoint(PPU_THREAD_MAX);
            entered=true;ppu_scheduler_finish(PPU_THREAD_MAX);
        });
        last.join();
        if(!entered || !ppu_scheduler_thread_finished(PPU_THREAD_MAX) || ppu_scheduler_thread_finished(2)) return 2;
        ppu_scheduler_finish(1);
        puts("PPU scheduler admits and retires the last thread slot");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"process_scheduler")) {
        if(vm_init()) return 1;
        const auto first=guest_process_create(),second=guest_process_create();
        if(!first || !second) return 2;
        ppu_scheduler_begin();int32_t priorities[]={10,30,20};
        for(unsigned i=0;i<3;++i) {
            const auto process=i==2 ? second : first;
            if(!guest_process_bind(process)) return 3;
            if(i!=1 && !guest_process_map_private(0x30000,0x10000)) return 4;
            ppu_scheduler_register(i+1,&priorities[i]);ppu_scheduler_start(i+1);
        }
        if(!guest_process_bind(0)) return 5;
        std::atomic<bool> entered[3]{},release{false},failed{false};std::thread workers[3];
        for(unsigned i=0;i<3;++i) workers[i]=std::thread([&,i] {
            const auto process=i==2 ? second : first;
            if(!guest_process_bind(process)) std::abort();
            ppu_scheduler_attach(i+1);ppu_scheduler_checkpoint(i+1);
            vm_write32(0x30000+(i==1?4:0),0x12340000+i);entered[i]=true;
            while(!release.load()) {
                if(guest_process_current()!=process) failed=true;
                ppu_scheduler_checkpoint(i+1);std::this_thread::yield();
            }
            ppu_scheduler_finish(i+1);
            if(!guest_process_bind(0)) std::abort();
        });
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while((!entered[0] || !entered[2]) && std::chrono::steady_clock::now()<deadline) std::this_thread::yield();
        const bool admitted=entered[0] && entered[2] && !entered[1];
        const bool retained=!guest_process_destroy(first) && !guest_process_destroy(second);
        release=true;for(auto& worker:workers) worker.join();
        if(!admitted || !retained || failed || !entered[1]) return 6;
        if(!guest_process_bind(first) || vm_read32(0x30000)!=0x12340000 || vm_read32(0x30004)!=0x12340001 ||
           !guest_process_bind(second) || vm_read32(0x30000)!=0x12340002 || vm_read32(0x30004) ||
           !guest_process_bind(0) || !guest_process_destroy(first) || !guest_process_destroy(second)) return 7;
        vm_shutdown();puts("Guest processes share two PPE contexts and priority admission while retaining isolated memory and host-worker ownership");return 0;
    }
    if (argc==3 && !strcmp(argv[1],"event_receivers")) {
        const bool priority=!strcmp(argv[2],"priority") || !strcmp(argv[2],"priority_live");
        const bool live=!strcmp(argv[2],"priority_live"),cancel=!strcmp(argv[2],"cancel"),destroy=!strcmp(argv[2],"destroy");
        event_receiver_timeout=!strcmp(argv[2],"timeout");
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();ppu_install_thread_trampoline();
        ppu_context c{};c.thread_id=ppu_thread_register_main_priority(1000);
        vm_write32(0x31000,priority?2:1);vm_write32(0x31004,SYS_PPU_QUEUE);
        c.gpr[5]=0;c.gpr[6]=3;if(scheduled_call(&c,128,0x31400,0x31000)) return 2;
        event_receiver_queue=vm_read32(0x31400);
        ppu_register_function(0x12600,event_receiver_worker);ppu_thread_scheduler_begin();
        auto wait_count=[&](unsigned target) {
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(4);
            for(;;) {
                auto& q=g_sys_event_queues[event_receiver_queue-1];
#ifdef _WIN32
                EnterCriticalSection(&q.lock);const unsigned count=q.waiters;LeaveCriticalSection(&q.lock);
#else
                pthread_mutex_lock(&q.lock);const unsigned count=q.waiters;pthread_mutex_unlock(&q.lock);
#endif
                if(count==target) break;
                ppu_scheduler_checkpoint(c.thread_id);std::this_thread::yield();
                if(std::chrono::steady_clock::now()>until) std::abort();
            }
        };
        u64 tids[3];
        for(unsigned i=0;i<3;++i) {
            event_receiver_status[i]=0xFFFFFFFFu;
            vm_write32(0x31100+i*16,0x12600);vm_write32(0x31104+i*16,0x76540000);
            vm_write32(0x31200+i*8,0x31100+i*16);vm_write32(0x31204+i*8,0x37030);
            c.gpr[5]=i;c.gpr[6]=0;c.gpr[7]=i?100:1500;c.gpr[8]=0x10000;c.gpr[9]=1;c.gpr[10]=0;
            if(scheduled_call(&c,52,0x31300+i*8,0x31200+i*8)) return 3;
            tids[i]=vm_read64(0x31300+i*8);if(scheduled_call(&c,53,tids[i])) return 4;
            wait_count(i+1);
        }
        if(scheduled_call(&c,129,event_receiver_queue,0)!=(u32)CELL_EBUSY) return 13;
        if(live && scheduled_call(&c,47,tids[0],50)) return 5;
        if(cancel) sys_event_queue_cancel_by_id(event_receiver_queue);
        else if(destroy) { if(scheduled_call(&c,129,event_receiver_queue,1)) return 6; }
        else if(!event_receiver_timeout) {
            for(u32 value : {11u,22u,33u})
                if(sys_event_queue_push_by_id(event_receiver_queue,0x123456789ABCDEF0ull,value,0x1122334455667788ull,0x8877665544332211ull)) return 7;
        }
        for(unsigned i=0;i<3;++i) {
            if(scheduled_call(&c,44,tids[i],0x31500+i*8) || vm_read64(0x31500+i*8)!=i) return 8;
            const u32 expected=event_receiver_timeout?(u32)CELL_ETIMEDOUT:cancel||destroy?(u32)CELL_ECANCELED:0;
            if(event_receiver_status[i]!=expected) return 9;
            if(!expected) {
                const u32 values[3]={priority&&!live?33u:11u,priority&&!live?11u:22u,priority&&!live?22u:33u};
                if(event_receiver_value[i]!=values[i]) return 10;
            }
        }
        if(destroy) {
            c.gpr[5]=0;c.gpr[6]=3;
            if(scheduled_call(&c,128,0x31400,0x31000) || vm_read32(0x31400)!=event_receiver_queue) return 14;
        }
        {
            if(cancel) sys_event_queue_uncancel_by_id(event_receiver_queue);
            if(sys_event_queue_push_by_id(event_receiver_queue,7,8,9,10)) return 11;
            c.gpr[5]=1;if(scheduled_call(&c,130,event_receiver_queue,0) || c.gpr[4]!=7 || c.gpr[5]!=8 || c.gpr[6]!=9 || c.gpr[7]!=10 ||
                scheduled_call(&c,129,event_receiver_queue,0)) return 12;
        }
        ppu_scheduler_finish(c.thread_id);vm_shutdown();
        puts("Verified scheduled event receivers: exclusive delivery, FIFO/priority, live priority, timeout/cancel and pending-receiver lifetime");return 0;
    }
    if (argc>=2 && (!strcmp(argv[1],"scheduler") || !strcmp(argv[1],"scheduler_pi") || !strcmp(argv[1],"scheduler_privileged"))) {
        scheduler_pi=!strcmp(argv[1],"scheduler_pi");
        const bool privileged=!strcmp(argv[1],"scheduler_privileged");
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_install_thread_trampoline();
        ppu_context c{};c.thread_id=ppu_thread_register_main_priority(1000);
        if (privileged) {
            uint8_t control[32]{};ppu_process_set_control(control,sizeof(control));
            if (scheduled_call(&c,47,c.thread_id,(u64)(int64_t)-200)!=(u32)CELL_EINVAL) return 16;
            control[0]=0x20;ppu_process_set_control(control,sizeof(control));
        }
        if (scheduler_pi) {
            vm_write32(0x31000,3);vm_write32(0x31004,0x20);
            vm_write32(0x31008,0x200);vm_write32(0x3100C,0x2000);
            c.gpr[5]=0;if(scheduled_call(&c,100,0x31040,0x31000)) return 2;
            scheduler_mutex=vm_read32(0x31040);
        }
        ppu_register_function(0x12400,scheduler_low);ppu_register_function(0x12500,scheduler_high);
        ppu_thread_scheduler_begin();
        if(ppu_thread_unregister_main(c.thread_id)) return 18;
        if (argc==3 && !strcmp(argv[2],"foreign")) {
            std::thread foreign([] { ppu_scheduler_checkpoint(1); });foreign.join();return 12;
        }
        if (argc==3 && !strcmp(argv[2],"unregistered")) { ppu_scheduler_checkpoint(64);return 13; }
        if (argc==3 && !strcmp(argv[2],"process")) {
            auto other=guest_process_create();if(!other || !guest_process_bind(other)) return 14;
            ppu_scheduler_checkpoint(1);return 15;
        }
        auto create=[&](u32 slot,u32 entry,int priority) {
            vm_write32(0x31100+slot*16,entry);vm_write32(0x31104+slot*16,0x76540000);
            vm_write32(0x31200+slot*8,0x31100+slot*16);vm_write32(0x31204+slot*8,0x37030);
            c.gpr[5]=0;c.gpr[6]=0;c.gpr[7]=priority;c.gpr[8]=0x10000;c.gpr[9]=1;c.gpr[10]=0;
            if(scheduled_call(&c,52,0x31300+slot*8,0x31200+slot*8)) std::abort();
            return vm_read64(0x31300+slot*8);
        };
        const auto low=create(0,0x12400,1500),high=create(1,0x12500,scheduler_pi?1:privileged?3199:1600);
        if (scheduled_call(&c,53,low)) return 3;
        auto wait=[&](auto predicate) {
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while (!predicate()) { ppu_scheduler_checkpoint(c.thread_id);std::this_thread::yield();if(std::chrono::steady_clock::now()>until) std::abort(); }
        };
        wait([&]{return scheduler_low_started.load();});
        if (scheduled_call(&c,53,high)) return 4;
        if (scheduler_pi) {
            wait([&]{int32_t p;return __atomic_load_n(&g_sys_mutexes[scheduler_mutex-1].waiters,__ATOMIC_SEQ_CST)==1 && ppu_thread_priority(low,&p) && p==1;});
            int32_t effective;
            if (!ppu_thread_priority(low,&effective) || effective!=1) return 5;
            const auto queried=scheduled_call(&c,48,low,0x31400);
            if (queried || vm_read32(0x31400)!=1) {
                fprintf(stderr,"Inherited priority query status=%08X value=%u effective=%d\n",queried,vm_read32(0x31400),effective);return 5;
            }
            if (scheduled_call(&c,47,high,5) || !ppu_thread_priority(low,&effective) || effective!=5) return 6;
        } else {
            if (scheduler_high_started) return 7;
            if (scheduled_call(&c,47,high,privileged?(u64)(int64_t)-200:1)) return 8;
            wait([&]{return scheduler_high_started.load();});
            if (privileged && (scheduled_call(&c,48,high,0x31400) || (int32_t)vm_read32(0x31400)!=-200)) return 17;
            const auto counter=scheduler_counter.load();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (counter!=scheduler_counter.load()) return 9;
        }
        scheduler_release=true;
        if (scheduled_call(&c,44,low,0x31500) || vm_read64(0x31500)!=0x10 ||
            scheduled_call(&c,44,high,0x31508) || vm_read64(0x31508)!=0x20) return 10;
        if (scheduler_pi && (scheduler_restored!=1500 || !scheduler_high_started || scheduled_call(&c,101,scheduler_mutex))) return 11;
        ppu_scheduler_finish(c.thread_id);vm_shutdown();
        puts(scheduler_pi ? "Verified mutex priority inheritance, live donor update and immediate withdrawal" : "Verified two-context admission, live priority preemption and exit/join");return 0;
    }
    if ((argc==2 || argc==3) && (!strcmp(argv[1],"bluetooth_empty") || !strcmp(argv[1],"bluetooth_profile"))) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        const auto process=argc==3 ? guest_process_create() : 0;
        vm_write64(0x31000,0x123456789ABCDEF0ull);
        if(argc==3 && (!process || !guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000))) return 6;
        auto receive=[](u32 channel,u64 a=0x31000) {
            ppu_context c{};c.gpr[11]=579;c.gpr[3]=channel;c.gpr[4]=a;
            c.gpr[5]=0x31004;c.gpr[6]=0x31008;c.gpr[7]=0x3100C;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if(receive(2,0)!=(u32)CELL_EINVAL || receive(2)!=0x80111003u ||
           receive(UINT32_MAX)!=0x80111003u) return 2;
        for(u32 offset=0;offset<16;offset+=4) vm_write32(0x31000+offset,0xA5A5A5A5);
        if(!strcmp(argv[1],"bluetooth_profile")) { receive(0);return 3; }
        if(receive(0)!=0x80113006u || receive(1)!=0x80113006u) return 4;
        for(u32 offset=0;offset<16;offset+=4) if(vm_read32(0x31000+offset)!=0xA5A5A5A5) return 5;
        if(process && (!guest_process_bind(0) || !guest_process_destroy(process) ||
           vm_read64(0x31000)!=0x123456789ABCDEF0ull)) return 7;
        vm_shutdown();puts("Absent Bluetooth audio endpoints return the original error without publishing outputs; null-before-channel validation verified");return 0;
    }
    if (argc==2 && (!strcmp(argv[1],"net_infoctl") || !strcmp(argv[1],"net_infoctl_missing") ||
                    !strcmp(argv[1],"net_infoctl_unaudited"))) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls(); ppu_thread_register_main();
        const uint8_t control[32]={};
        if (!ppu_process_set_control(control,sizeof control)) return 7;
        ppu_process_set_authority(0x1070000400000001ull);
        auto invoke=[](u32 n,u64 a,u64 b=0,u64 d=0) {
            ppu_context c{};c.thread_id=1;c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;lv2_syscall(&c);return (s32)(u32)c.gpr[3];
        };
        vm_write32(0x31000,1);vm_write32(0x31004,0x10);vm_write32(0x31008,0x200);vm_write32(0x3100C,0x2000);
        vm_write32(0x31040,0x200);
        if (invoke(100,0x31100,0x31000)) return 2;
        const u32 mid=vm_read32(0x31100);
        if (invoke(105,0x31104,mid,0x31040)) return 3;
        const u32 cid=vm_read32(0x31104);
        // 4.93 0x121734: a 32-byte copy-in (EFAULT), then the command table:
        // slots outside 4..0x64 and unused slots return EINVAL.
        vm_write32(0x31200,mid);vm_write32(0x31204,cid);
        if (invoke(722,0x35,0x100031200ull)!=-14 || invoke(722,0x35,0x3FFF0)!=-14 ||
            invoke(722,3,0x31200)!=-22 || invoke(722,0x65,0x31200)!=-22 ||
            invoke(722,0x36,0x31200)!=-22 || invoke(722,0xC,0x31200)!=-22) return 4;
        // Command 0x35 binds the thread's notification pair and may replace it.
        if (invoke(722,0x35,0x31200) || invoke(722,0x35,0x31200)) return 5;
        // Command 0x34 stores the resolver text that command 9 returns; the names
        // behind 0x39..0x3C need privilege and are cut to the caller's size.
        memcpy(vm_base+0x31500,"retry:1",8);
        vm_write64(0x31220,0x31520);vm_write32(0x31228,8);vm_write64(0x31240,0x31500);vm_write64(0x31260,0x3FFFF);
        vm_write8(0x3FFFF,'x');
        if (invoke(722,9,0x31220)!=-22 || invoke(722,0x34,0x31240) || invoke(722,9,0x31220) ||
            memcmp(vm_base+0x31520,"retry:1",8)) return 8;
        vm_write32(0x31228,7); if (invoke(722,9,0x31220)!=-22 || invoke(722,0x39,0x31240)!=-22) return 9;
        if (invoke(722,0x34,0x31260)!=-12) return 10;
        vm_write32(0x31228,8); if (invoke(722,9,0x31220)!=-22) return 11;
        const uint8_t root[32]={0x40};
        if (!ppu_process_set_control(root,sizeof root)) return 7;
        memset(vm_base+0x31520,0,8); vm_write32(0x31228,3);
        if (invoke(722,0x3B,0x31220)!=-22 || invoke(722,0x39,0x31240) || invoke(722,0x3B,0x31220) ||
            memcmp(vm_base+0x31520,"ret",4) || invoke(722,0x3C,0x31220)!=-22) return 12;
        if (!ppu_process_set_control(control,sizeof control)) return 7;
        // Syscall 725 (0x12674C): size, name length, name words, then the family.
        // Without an interface the interface list and the routes are empty.
        auto sysctl=[](u64 name,u64 words,u64 size,u64 set=0) {
            ppu_context c{};c.thread_id=1;c.gpr[11]=725;c.gpr[3]=name;c.gpr[4]=words;c.gpr[6]=size;c.gpr[7]=set;lv2_syscall(&c);return (s32)(u32)c.gpr[3];
        };
        const u32 names[6]={4,17,0,0,4,0};
        for (u32 i=0;i<6;++i) vm_write32(0x31300+i*4,names[i]);
        vm_write64(0x31340,0x1234);
        if (sysctl(0x31300,6,0x100031340ull)!=-14 || sysctl(0x31300,1,0)!=-22 || sysctl(0x31300,13,0)!=-22 ||
            sysctl(0x3FFF0,6,0)!=-14 || sysctl(0x31300,2,0)!=-21 || sysctl(0x31300,3,0)!=-21 ||
            sysctl(0x31300,6,0x31340,0x31300)!=-1 || sysctl(0x31300,5,0x31340)!=-22 || vm_read64(0x31340)!=0x1234) return 8;
        for (u32 operation : {1u,2u,4u}) {
            vm_write32(0x31310,operation);vm_write64(0x31340,0x1234);
            // Without a buffer only lo0's link record is announced, a tenth larger.
            if (sysctl(0x31300,6,0x31340) || vm_read64(0x31340)!=(operation==4 ? 774 : 0)) return 9;
        }
        vm_write32(0x31310,3);if (sysctl(0x31300,6,0x31340)!=-22) return 10;
        vm_write32(0x31304,2);if (sysctl(0x31300,6,0x31340)!=-42) return 11;
        vm_write32(0x31300,1);if (sysctl(0x31300,6,0x31340)!=-45) return 12;
        if (!strcmp(argv[1],"net_infoctl_missing")) { vm_write32(0x31204,cid+1); invoke(722,0x35,0x31200); return 6; }
        if (!strcmp(argv[1],"net_infoctl_unaudited")) { invoke(722,0x64,0x31200); return 6; }
        vm_shutdown(); puts("Offline sys_net infoctl: copy-in fault, command table bounds, notification pair binding"); return 0;
    }
    if (argc==2 && (!strcmp(argv[1],"net_eurus") || !strcmp(argv[1],"net_eurus_link"))) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();
        uint8_t control[32]={};
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        ppu_process_set_authority(0x1070000400000001ull);
        auto post=[](u64 command,u64 buffer,u64 size) {
            ppu_context c{};c.thread_id=1;c.gpr[11]=726;c.gpr[3]=command;c.gpr[4]=buffer;c.gpr[5]=size;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        // 4.93 0x1211CC admits root or authority 0x1070000409000001 (EACCES).
        if (post(UINT64_MAX,0x31000,16)!=(u32)-13) return 3;
        ppu_process_set_authority(0x1070000409000001ull);
        if (post(UINT64_MAX,0,16) || post(UINT64_MAX,0x100031000ull,16)!=(u32)-14 ||
            post(UINT64_MAX,0x3FFF8,16)!=(u32)-14) return 4;
        control[0]=0x40; ppu_process_set_authority(0x1070000400000001ull);
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        // No Eurus wireless device: the command is refused, the buffer unchanged.
        for (u32 i=0;i<16;i+=4) vm_write32(0x31000+i,0xA5A50000u+i);
        if (post(UINT64_MAX,0x31000,16)!=0x8001000Cu || post(0x1001,0x31000,16)!=0x8001000Cu) return 5;
        for (u32 i=0;i<16;i+=4) if (vm_read32(0x31000+i)!=0xA5A50000u+i) return 6;
        if (!strcmp(argv[1],"net_eurus_link")) { post(0x1037,0x31000,16); return 7; }
        // Syscall 721 selector 4 closes the process's sockets: none exist offline.
        auto abort_net=[](u64 selector) {
            ppu_context c{};c.thread_id=1;c.gpr[11]=721;c.gpr[3]=selector;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if (abort_net(4) || abort_net(0x100000004ull) || abort_net(5)!=(u32)-22) return 8;
        vm_shutdown(); puts("Offline Eurus post: admission, null buffer, copy faults, absent wireless device; socket abort"); return 0;
    }
    if (argc==2 && (!strcmp(argv[1],"net_socket") || !strcmp(argv[1],"net_socket_send"))) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls(); ppu_thread_register_main();
        const uint8_t control[32]={};
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        auto net=[](u32 n,u64 a=0,u64 b=0,u64 d=0,u64 e=0,u64 f=0,u64 g=0) {
            ppu_context c{};c.thread_id=1;c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;c.gpr[7]=f;c.gpr[8]=g;
            lv2_syscall(&c);return (s32)(u32)c.gpr[3];
        };
        auto elapsed=[&](auto call) {
            const auto start=std::chrono::steady_clock::now(); call();
            return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        };
        // 4.93 0x122974 hands descriptors out in order and does not reuse one at once.
        if (net(713,2,2) || net(713,2,1)!=1 || net(714,0) || net(714,0)!=-9 || net(713,2,2)!=2) return 3;
        // Interface requests: descriptor, copy-in, then no interface (ENXIO).
        memset(vm_base+0x31000,0,0x1000);
        if (net(724,9,0xC0206911u,0x31000)!=-9 || net(724,2,0xC0206911u,0x3FFF0)!=-14 ||
            net(724,2,0xC0206911u,0x31000)!=-6 || net(724,2,0x80206910u,0x31000)!=-6 ||
            net(724,2,0xDFFF6911u,0x31000)!=-25) return 4;
        // Peer-to-peer settings are kept without a network.
        if (net(713,2,6)!=3 || net(724,3,0x200050C8u) || net(724,3,0xC00250D0u,0x31700) || vm_read16(0x31700)!=3658) return 29;
        vm_write64(0x31730,0x1122334455667788ull); vm_write64(0x31738,1);
        if (net(724,3,0x802450C9u,0x31720) || net(724,3,0xC02450CAu,0x31760) || vm_read64(0x31770)!=0x1122334455667788ull ||
            net(724,3,0x200050C8u) || net(724,3,0xC02450CAu,0x31760) || vm_read64(0x31770) || net(714,3)) return 30;
        // lo0 has no address yet: every valid binding and connection is EADDRNOTAVAIL.
        vm_write8(0x31001,2);
        if (net(701,2,0,16)!=-22 || net(701,2,0x31000,15)!=-22 || net(701,0,0x31000,16)!=-9 ||
            net(701,2,0x3FFF8,16)!=-14 || net(701,2,0x31000,16)!=-49 || net(702,1,0x31000,16)!=-49 ||
            net(702,2,0x31000,16)!=-49 || net(702,2,0x31000,17)!=-22) return 5;
        vm_write8(0x31001,3); if (net(702,2,0x31000,16)!=-47) return 6;
        // Options: SO_NBIO, unknown names, a buffer over the maximum, multicast TTL and membership.
        vm_write32(0x31100,1);
        if (net(711,2,0xFFFF,0x1100,0x31100,4) || net(711,2,0xFFFF,0x1100,0x31100,3)!=-22 ||
            net(711,2,0xFFFF,2,0x31100,4)!=-42 || net(711,2,0,10,0x31100,4) || net(711,0,0,10,0x31100,4)!=-9) return 7;
        vm_write32(0x31100,0x90001); if (net(711,2,0xFFFF,0x1001,0x31100,4)!=-55) return 8;
        vm_write32(0x31100,0xE0000001); vm_write32(0x31104,0); if (net(711,2,0,12,0x31100,8)!=-49) return 9;
        // poll: argument rules, an unknown descriptor, a sendable datagram socket, a real timeout.
        vm_write32(0x31200,2); vm_write32(0x31204,0x00050000);
        vm_write32(0x31208,77); vm_write32(0x3120C,0x00010000);
        if (net(715,0,1,0)!=-22 || net(715,0x31200,0,0)!=-22 || net(715,0x31200,2,1000)!=2 ||
            vm_read32(0x31204)!=0x00050004 || vm_read32(0x3120C)!=0x00010020) return 10;
        vm_write32(0x31204,0x00010000);
        s32 result=-1;
        if (elapsed([&]{result=net(715,0x31200,1,60);})<59 || result || vm_read32(0x31204)!=0x00010000) return 11;
        // select: count and timeout rules, one writable datagram socket, a real timeout.
        vm_write32(0x31300,1u<<2); vm_write32(0x31304,1u<<2|1u<<1);
        vm_write64(0x31400,0); vm_write64(0x31408,60000);
        if (net(716,0)!=-22 || net(716,1025)!=-22 || net(716,3,0,0,0,0x3FFF8)!=-14 ||
            net(716,3,0x31300,0x31304,0,0x31400)!=1 || vm_read32(0x31300) || vm_read32(0x31304)!=1u<<2) return 12;
        vm_write32(0x31300,1u<<2);
        if (elapsed([&]{result=net(716,3,0x31300,0,0,0x31400);})<59 || result || vm_read32(0x31300)) return 13;
        vm_write32(0x31300,1u<<5); if (net(716,6,0x31300,0,0,0x31400)!=-9) return 14;
        if (!strcmp(argv[1],"net_socket_send")) { net(709,2,0x31000,0); return 15; }
        // Datagrams: no source address to send from, nothing to receive, an unbound name.
        vm_write8(0x31001,2);
        if (net(711,2,0,4,0x31100,4) || net(711,2,0,4,0x31100,1)!=-22 || net(711,1,6,1,0x31100,4)) return 22;
        if (net(710,2,0,4)!=-22 || net(710,0,0x31000,4)!=-9 || net(710,2,0x31000,4)!=-39 || net(710,1,0x31000,4)!=-57 ||
            net(710,2,0x31000,4,0,0x31000,16)!=-49 || net(710,2,0x31000,0x2401,0,0x31000,16)!=-40 ||
            net(710,2,0x31000,4,0,0x31000,11)!=-22 || net(710,2,0x3FFFE,4,0,0x31000,16)!=-14) return 23;
        if (net(707,2,0x31000,0)!=-22 || net(707,2,0x31000,4)!=-35 || net(707,1,0x31000,4)!=-57) return 24;  // SO_NBIO is set
        vm_write32(0x31100,0); if (net(711,2,0xFFFF,0x1100,0x31100,4)) return 25;
        if (net(707,2,0x31000,4,0x80)!=-35 || net(711,2,0xFFFF,0x1006,0x31400,16) ||
            elapsed([&]{result=net(707,2,0x31000,4);})<59 || result!=-35) return 26;
        vm_write32(0x31500,16);
        if (net(704,2,0x31510,0x31500) || vm_read32(0x31510)!=0x10020000 || vm_read32(0x31514)) return 27;
        if (net(713,2,2)!=4 || net(712,4,3)!=-22 || net(712,4,2) || net(707,4,0x31000,4) ||
            net(710,4,0x31000,4,0,0x31000,16)!=-32 || net(714,4)) return 28;
        // Device control: no device answers, and an unreadable buffer is found first.
        if (net(723,0,0x80080005u,0x31000,4)!=-1 || net(723,0,0x80080005u,0x3FFFE,4)!=-14 || net(723,0,16,0,0)!=-1) return 17;
        if (net(713,0,2)!=-43 || net(713,17,3)!=6 || net(714,6)) return 18;
        // Syscall 721: an abort ends the current wait and, once, the next one.
        if (net(721,0,77)!=-9 || net(721,0,1)!=-14 || net(721,1,99)!=-14 || net(721,1,1,1)!=-2 || net(721,2,1) ||
            net(721,1,1) || net(721,2,1)!=8 || net(721,2,1)) return 19;
        vm_write32(0x31204,0x00010000);
        std::thread waker([&]{
            ppu_context c{};c.thread_id=2;c.gpr[11]=721;c.gpr[3]=1;c.gpr[4]=1;
            std::this_thread::sleep_for(std::chrono::milliseconds(50)); lv2_syscall(&c);
        });
        result=net(715,0x31200,1,(u64)-1); waker.join();
        if (result!=-4 || net(721,1,1) || net(716,3,0,0,0,0)!=-4) return 20;
        // Selector 3 releases the thread's network context.
        if (net(721,3,1)!=1 || net(721,3,1)) return 21;
        // Selector 4 of syscall 721 closes what the process still holds.
        if (net(721,4)!=2 || net(714,1)!=-9 || net(721,4)) return 16;
        vm_shutdown(); puts("Offline sockets: descriptors, absent interface and address errors, readiness, poll/select timeouts"); return 0;
    }
    if (argc==2 && (!strcmp(argv[1],"net_loopback") || !strcmp(argv[1],"net_loopback_traffic"))) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls(); ppu_thread_register_main();
        uint8_t control[32]={0x40};
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        auto net=[](u32 n,u64 a=0,u64 b=0,u64 d=0,u64 e=0,u64 f=0,u64 g=0) {
            ppu_context c{};c.thread_id=1;c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;c.gpr[7]=f;c.gpr[8]=g;
            lv2_syscall(&c);return (s32)(u32)c.gpr[3];
        };
        auto name=[](u32 at,u32 address,u32 port=0) { vm_write32(at,0x10020000|port); vm_write32(at+4,address); };
        memset(vm_base+0x31000,0,0x1000);
        const u32 block=0x31000, list=0x31400, size=0x31200;
        vm_write32(block,0x6C6F3000);  // "lo0", the interface the kernel attaches itself
        if (net(713,2,2) || net(724,0,0xC0206911u,block) || vm_read16(block+16)!=0x8008 ||
            net(724,0,0xC0206921u,block)!=-49 || net(724,0,0x80206919u,block)!=-49) return 3;
        // The interface list for index 1 (sysctl 4.17.0.0.4.1): one link record until lo0 has its address.
        const u32 mib[6]={4,17,0,0,4,1}; for (u32 i=0;i<6;++i) vm_write32(0x31100+i*4,mib[i]);
        vm_write64(size,0);
        if (net(725,0x31100,6,0,size) || vm_read64(size)!=193) return 4;
        if (net(725,0x31100,6,list,size) || vm_read64(size)!=176 || vm_read32(list)!=0x00B0030F || vm_read32(list+4)!=0x10 ||
            vm_read32(list+8)!=0xFFFF8008u || vm_read16(list+12)!=1 || vm_read32(list+28)!=0x8170 ||
            vm_read32(list+152)!=0x18120001 || vm_read32(list+160)!=0x6C6F3000) return 5;
        // What the original VSH sends: raise lo0, give it 127.0.0.1/8, reject the rest of the network.
        vm_write16(block+16,0x8009);
        if (net(724,0,0x80206910u,block) || net(724,0,0xC0206911u,block) || vm_read16(block+16)!=0x8009) return 6;
        name(block+16,0x7F000001); vm_write64(block+32,0); vm_write64(block+40,0); name(block+48,0xFF000000);
        if (net(724,0,0x8040691Au,block) || net(724,0,0xC0206921u,block) || vm_read32(block+20)!=0x7F000001 ||
            net(724,0,0xC0206925u,block) || vm_read32(block+20)!=0xFF000000) return 7;
        const u32 route=0x31600;
        memset(vm_base+route,0,168); vm_write32(route,168u<<16|0x301); vm_write32(route+8,0x80B); vm_write32(route+12,7);
        name(route+120,0x7F000000); name(route+136,0x7F000001); name(route+152,0xFF000000);
        if (net(713,17,3)!=1 || net(710,1,route,168)!=168 || net(710,1,route,168)!=-17 || net(714,1)) return 8;
        vm_write64(size,200);
        if (net(725,0x31100,6,list,size)!=-12 || vm_read64(size)!=176) return 9;
        vm_write64(size,0x200);
        if (net(725,0x31100,6,list,size) || vm_read64(size)!=236 || vm_read32(list+176)!=0x003C030C ||
            vm_read32(list+180)!=0xA4 || vm_read32(list+196)!=0x05020000 || vm_read32(list+200)!=0xFF000000 ||
            vm_read32(list+208)!=0x7F000001 || vm_read32(list+224)!=0x7F000001) return 10;
        // Local names: any or loopback only, one owner per port, an ephemeral port on request.
        name(block,0,15740); name(block+32,0x0A000001,15740); name(block+48,0x7F000001);
        if (net(713,2,1)!=2 || net(701,2,block+32,16)!=-49 || net(701,2,block,16) || net(701,2,block,16)!=-22 ||
            net(713,2,1)!=3 || net(701,3,block,16)!=-48 || net(701,3,block+48,16)) return 11;
        vm_write32(size,16);
        if (net(704,2,list,size) || vm_read32(list)!=(0x10020000|15740) || net(704,3,list,size) ||
            vm_read16(list+2)<0xC00F || vm_read32(list+4)!=0x7F000001) return 12;
        // A listening stream has no client; another destination still has no source address.
        if (net(700,2,list,size)!=-22 || net(706,2,0)!=-22 || net(706,2,5) || net(700,0,list,size)!=-45) return 13;
        vm_write32(0x31300,1); if (net(711,2,0xFFFF,0x1100,0x31300,4) || net(700,2,list,size)!=-35) return 14;
        vm_write32(0x31300,1u<<2); vm_write64(0x31500,0); vm_write64(0x31508,1000);
        if (net(716,3,0x31300,0,0,0x31500) || vm_read32(0x31300)) return 15;
        if (net(710,0,block,4,0,block+32,16)!=-49 || net(713,2,1)!=4 || net(702,4,block+32,16)!=-49) return 16;
        if (!strcmp(argv[1],"net_loopback_traffic")) { name(block+32,0x7F000001,80); net(702,4,block+32,16); return 17; }
        vm_shutdown(); puts("Loopback interface: list, address, route, local names, listening without a client"); return 0;
    }
    if (argc==2 && (!strcmp(argv[1],"net_ethernet") || !strcmp(argv[1],"net_ethernet_address") || !strcmp(argv[1],"net_ethernet_control"))) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls(); ppu_thread_register_main();
        uint8_t control[32]={0x40};
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        auto net=[](u32 n,u64 a=0,u64 b=0,u64 d=0,u64 e=0,u64 f=0,u64 g=0) {
            ppu_context c{};c.thread_id=1;c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;c.gpr[7]=f;c.gpr[8]=g;
            lv2_syscall(&c);return (s32)(u32)c.gpr[3];
        };
        memset(vm_base+0x31000,0,0x1000);
        const u32 block=0x31000, list=0x31400, size=0x31200, word=0x31240;
        // A port without a cable: 4.93 names it eth0 to eth2 and knows no other.
        vm_write32(block,0x65746830);
        if (net(713,2,2) || net(724,0,0xC0206911u,block) || vm_read16(block+16)!=0x8802) return 3;
        vm_write32(block,0x65746833); if (net(724,0,0xC0206911u,block)!=-6) return 4;
        vm_write32(block,0x65746830);
        if (!strcmp(argv[1],"net_ethernet_address")) { vm_write8(block+17,2); net(724,0,0x8040691Au,block); return 5; }
        if (!strcmp(argv[1],"net_ethernet_control")) { net(723,block,0x80010000u,word,4); return 5; }
        // Raised it runs; lowered it keeps running (0x11FC78). It never has an address.
        vm_write16(block+16,0x8803);
        if (net(724,0,0x80206910u,block) || net(724,0,0xC0206911u,block) || vm_read16(block+16)!=0x8843) return 6;
        vm_write16(block+16,0x8842);
        if (net(724,0,0x80206910u,block) || net(724,0,0xC0206911u,block) || vm_read16(block+16)!=0x8842 ||
            net(724,0,0xC0206921u,block)!=-49 || net(724,0,0x80206919u,block)!=-49) return 7;
        // Hardware address: locally administered, never a real console's.
        if (net(724,0,0xC020698Cu,block) || vm_read16(block+16)!=0x0612 || (vm_read8(block+18)&3)!=2) return 8;
        const u64 address=vm_read64(block+16)<<16;
        vm_write32(block+16,1501); if (net(724,0,0x8020697Fu,block)!=-22) return 9;
        vm_write32(block+16,1400); if (net(724,0,0x8020697Fu,block)) return 10;
        // Its link record (index 2): type, address and header lengths, frame size, name and address.
        const u32 mib[6]={4,17,0,0,4,2}; for (u32 i=0;i<6;++i) vm_write32(0x31100+i*4,mib[i]);
        vm_write64(size,0x200);
        if (net(725,0x31100,6,list,size) || vm_read64(size)!=176 || vm_read16(list+12)!=2 || vm_read32(list+16)!=0x06060E00 ||
            vm_read32(list+28)!=1400 || vm_read32(list+44)!=10000000 || vm_read32(list+152)!=0x18120002 ||
            vm_read32(list+156)!=0x06040600 || vm_read32(list+160)!=0x65746830 ||
            vm_read32(list+164)!=(u32)(address>>32) || vm_read16(list+168)!=(u16)(address>>16)) return 11;
        // Traffic profiles: version, slot and limits, then the lock on the active one.
        const u32 profile=0x31800; memset(vm_base+profile,0,528); vm_write32(profile,0x65746830);
        if (net(724,0,0x8210698Fu,profile)!=-2) return 12;
        vm_write16(profile+16,0x101); vm_write16(profile+18,4); if (net(724,0,0x8210698Fu,profile)!=-22) return 13;
        vm_write16(profile+18,0); vm_write32(profile+48,0x3FF); if (net(724,0,0x8210698Fu,profile)!=-22) return 14;
        vm_write32(profile+48,0x400); if (net(724,0,0x8210698Fu,profile)) return 15;
        vm_write32(profile+24,0x10000);
        if (net(724,0,0x8210698Fu,profile) || net(724,0,0x8210698Fu,profile)!=-17) return 16;
        // Device control: no link, a valid mode, a wrong size, another device.
        vm_write32(word,77);
        if (net(723,block,0x80020001u,word,4) || vm_read32(word) || net(723,block,0x80020001u,word,2)!=(s32)0x80010002u) return 17;
        vm_write32(word,3); if (net(723,block,0x81020000u,word,4)!=(s32)0x80010002u) return 18;
        vm_write32(word,0); if (net(723,block,0x81020000u,word,4) || net(723,0,0x80020001u,word,4)!=-1) return 19;
        // One event queue follows an interface at a time.
        const u32 queue=sys_event_queue_create_direct(0,4), watch=0x31260;
        vm_write64(watch,queue); vm_write64(watch+8,7); vm_write64(watch+16,block);
        if (!queue || net(722,0x38,watch) || net(722,0x37,watch) || net(722,0x37,watch)!=-22 || net(722,0x38,watch) ||
            net(722,0x37,watch)) return 20;
        vm_write64(watch+16,0); if (net(722,0x38,watch)!=-22) return 21;
        vm_shutdown(); puts("Ethernet port without a cable: flags, addresses, list, profiles, control, events"); return 0;
    }
    if (argc==2 && !strcmp(argv[1],"hw_config_flag")) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();
        uint8_t control[32]={};
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        auto flag=[](u64 out) { ppu_context p{}; p.gpr[11]=561; p.gpr[3]=out; lv2_syscall(&p); return (u32)p.gpr[3]; };
        vm_write32(0x31000,0xFFFFFFFFu);
        // 4.93 0xB4378 refuses regular processes before touching the output.
        if (flag(0x31000)!=(u32)CELL_ENOSYS || vm_read32(0x31000)!=0xFFFFFFFFu) return 3;
        control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (flag(0)!=0x8011A001u || flag(0x100031000ull)!=(u32)CELL_EFAULT) return 4;
        // The virtual console declares sys.hw.config bit 19 clear.
        if (flag(0x31000) || vm_read32(0x31000)) return 5;
        vm_shutdown(); puts("sys.hw.config flag: root admission, null and fault order, declared clear bit"); return 0;
    }
    if (argc==2 && (!strcmp(argv[1],"time_rtc") || !strcmp(argv[1],"time_rtc_eeprom"))) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();
        uint8_t control[32]={};
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        auto rtc=[](u64 out) { ppu_context p{}; p.gpr[11]=119; p.gpr[3]=out; lv2_syscall(&p); return (u32)p.gpr[3]; };
        vm_write64(0x31000,UINT64_MAX);
        // 4.93 0x22EFC refuses regular processes before reading the RTC.
        if (rtc(0x31000)!=(u32)CELL_ENOSYS || vm_read64(0x31000)!=UINT64_MAX) return 3;
        control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (rtc(0)!=(u32)CELL_EFAULT || rtc(0x100031000ull)!=(u32)CELL_EFAULT) return 4;
        // The virtual console's RTC counts host UTC seconds since 2000-01-01.
        // time() may read a coarser clock that turns the second later.
        auto host=[]() { return (u64)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()-946684800u; };
        const u64 before=host();
        if (rtc(0x31000)) return 5;
        const u64 after=host(), value=vm_read64(0x31000);
        if (value<before || value>after) return 6;
        // Syscall 146 (root) moves the time of day read by 145; the RTC stays host time.
        auto now=[]() { ppu_context p{}; p.gpr[11]=145; p.gpr[3]=0x31010; p.gpr[4]=0x31018; lv2_syscall(&p); return (u32)p.gpr[3]; };
        auto set=[](u64 sec,u64 nsec) { ppu_context p{}; p.gpr[11]=146; p.gpr[3]=sec; p.gpr[4]=nsec; lv2_syscall(&p); return (u32)p.gpr[3]; };
        if (set(1325376000ull,500000000ull) || now()) return 7;
        if (vm_read64(0x31010)<1325376000ull || vm_read64(0x31010)>1325376002ull || vm_read64(0x31018)>=1000000000ull) return 8;
        if (rtc(0x31000) || vm_read64(0x31000)<before) return 9;
        control[0]=0;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (set(0,0)!=(u32)CELL_ENOSYS || now() || vm_read64(0x31010)<1325376000ull || vm_read64(0x31010)>1325376002ull) return 10;
        // Syscall 143 needs root; afterwards 144 returns the stored minute offsets.
        auto zone=[](u64 number,u64 a,u64 b) { ppu_context p{}; p.gpr[11]=number; p.gpr[3]=a; p.gpr[4]=b; lv2_syscall(&p); return (u32)p.gpr[3]; };
        if (zone(143,(u64)-180,60)!=(u32)CELL_ENOSYS) return 11;
        control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (zone(143,0xFFFFFFFFFFFFFF4Cull,60) || zone(144,0x31020,0x31024)) return 12;
        if (vm_read32(0x31020)!=0xFFFFFF4Cu || vm_read32(0x31024)!=60u) return 13;
        // Syscall 375 stores the system software version once (root only).
        auto version=[](u64 value) { ppu_context p{}; p.gpr[11]=375; p.gpr[3]=value; lv2_syscall(&p); return (u32)p.gpr[3]; };
        if (version(UINT64_MAX)!=(u32)CELL_EEXIST || version(49300) || version(49300)!=(u32)CELL_EEXIST) return 14;
        control[0]=0;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (version(1)!=(u32)CELL_ENOSYS) return 15;
        // Syscall 863 packet 0x600B: admission, packet range, audited EEPROM offset.
        auto update=[](u64 packet,u64 offset,u64 out) { ppu_context p{}; p.gpr[11]=863; p.gpr[3]=packet; p.gpr[4]=offset; p.gpr[5]=out; lv2_syscall(&p); return (u32)p.gpr[3]; };
        vm_write8(0x31030,0x00);
        if (update(0x600B,0x48C42,0x31030)!=(u32)CELL_ENOSYS || vm_read8(0x31030)) return 16;
        control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (update(0x6000,0,0)!=0x8001051Du || update(0x6014,0,0)!=0x8001051Du) return 17;
        if (update(0x600B,0x48C42,0x100031030ull)!=0x80010509u || update(0x600B,0x48C42,0x31030) || vm_read8(0x31030)!=0xFF) return 18;
        if (!strcmp(argv[1],"time_rtc_eeprom")) { update(0x600B,0x48C06,0x31030); return 19; }
        // Syscall 875: the virtual console declares sys.flash.boot 0.
        auto boot=[](u64 out) { ppu_context p{}; p.gpr[11]=875; p.gpr[3]=out; lv2_syscall(&p); return (u32)p.gpr[3]; };
        vm_write64(0x31040,UINT64_MAX);
        if (boot(0)!=(u32)CELL_EINVAL || boot(0x100031040ull)!=(u32)CELL_EFAULT || boot(0x31040) || vm_read64(0x31040)) return 21;
        auto bare=[](u64 number) { ppu_context p{}; p.gpr[11]=number; lv2_syscall(&p); return (u32)p.gpr[3]; };
        // Syscall 874: no sys.flash.ext node leaves the kernel's 0xFF byte.
        auto extension=[](u64 out) { ppu_context p{}; p.gpr[11]=874; p.gpr[3]=out; lv2_syscall(&p); return (u32)p.gpr[3]; };
        vm_write16(0x31048,0);
        if (extension(0)!=(u32)CELL_EINVAL || extension(0x100031048ull)!=(u32)CELL_EFAULT || extension(0x31048) || vm_read16(0x31048)!=0xFF00) return 27;
        // Syscalls 584/591/598: no Bluetooth controller, so readiness stays the kernel's raw -10.
        if (bare(584) || bare(591) || bare(598)!=0xFFFFFFF6u) return 29;
        // Syscall 638 command 4 starts the motion controller service once.
        auto call3=[](u64 number,u64 a,u64 b,u64 d) { ppu_context p{}; p.gpr[11]=number; p.gpr[3]=a; p.gpr[4]=b; p.gpr[5]=d; lv2_syscall(&p); return (u32)p.gpr[3]; };
        if (call3(638,4,0,0) || call3(638,4,0,0)!=(u32)CELL_EINVAL) return 30;
        // Syscall 865 packet 2 fills exactly the requested bytes with random data.
        for (u32 i=0;i<80;i+=8) vm_write64(0x31080+i,0);
        if (call3(865,3,0x31080,64)!=0x8001051Du || call3(865,2,0x31080,0)!=0x80010501u ||
            call3(865,2,0x100031080ull,64)!=0x80010509u || call3(865,2,0x31080,64) || vm_read64(0x310C0) || vm_read64(0x310C8)) return 31;
        if (!vm_read64(0x31080) && !vm_read64(0x31088) && !vm_read64(0x310B0) && !vm_read64(0x310B8)) return 32;
        // Syscalls 386/392/393/398: LED kinds, buzzer, clear hardware word, console text.
        vm_write8(0x31090,0xA5);vm_write64(0x31098,UINT64_MAX);
        if (call3(386,0,1,0)!=(u32)CELL_EINVAL || call3(386,1,1,0) || call3(386,4,1,0)!=(u32)CELL_EINVAL || call3(392,100,4,6) ||
            call3(393,0x100031090ull,0x31098,0)!=(u32)CELL_EFAULT || call3(393,0x31090,0x31098,0) || vm_read8(0x31090) || vm_read64(0x31098) ||
            call3(398,0x100031090ull,4,0) || call3(398,0x31090,0,0)) return 33;
        // Syscall 866: no secure clock, reported as never initialized without a time.
        auto secure=[](u64 packet,u64 flag,u64 time,u64 status) { ppu_context p{}; p.gpr[11]=866; p.gpr[3]=packet; p.gpr[4]=flag; p.gpr[5]=time; p.gpr[6]=status; lv2_syscall(&p); return (u32)p.gpr[3]; };
        vm_write64(0x31420,0xA5);vm_write64(0x31428,0xA5);
        if (secure(0x3002,2,0x31420,0x31428)!=0x80010509u || secure(0x3002,0,0x31420,0x100031428ull)!=0x80010509u || vm_read64(0x31428)!=0xA5 ||
            secure(0x3000,0,0,0)!=0x8001051Du || secure(0x3002,0,0x31420,0x31428)!=0x8001050Fu || vm_read64(0x31428)!=2 || vm_read64(0x31420)!=0xA5) return 38;
        // Syscall 27: argument order of the original loader; the Marlin core is not executable here.
        ppu_context child{}; child.gpr[11]=324;child.gpr[3]=0x31400;child.gpr[4]=0x100000;lv2_syscall(&child);
        if (child.gpr[3]) return 35;
        const u32 container=vm_read32(0x31400);
        auto spawn=[&](u64 block,u64 size,u64 owner,u64 control_ea,u64 attributes) {
            ppu_context p{}; p.gpr[11]=27; p.gpr[3]=0x31404; p.gpr[4]=2006; p.gpr[6]=block; p.gpr[7]=size; p.gpr[8]=owner; p.gpr[9]=control_ea; p.gpr[10]=attributes;
            lv2_syscall(&p); return (u32)p.gpr[3];
        };
        const char marlin[]="/dev_flash/vsh/module/mcore.self";
        vm_write64(0x31500,0x31510);vm_write64(0x31508,0);memcpy(vm_base+0x31510,marlin,sizeof marlin);
        vm_write32(0x31404,0xA5A5A5A5);vm_write8(0x31600,2);
        if (spawn(0x31500,0x40,container,0x3FFF0,0x31700)!=(u32)CELL_EFAULT || spawn(0x31500,0x40,container,0x31600,0x31700)!=(u32)CELL_EINVAL) return 36;
        vm_write8(0x31600,0xFF);
        if (spawn(0x31500,0x40,container,0x31600,0x3FFF8)!=(u32)CELL_EFAULT || spawn(0x31500,0x40,container+1,0x31600,0x31700)!=(u32)CELL_ESRCH ||
            spawn(0x31500,0x10001,container,0x31600,0x31700)!=(u32)CELL_EAGAIN || spawn(0x3FFF0,0x40,container,0x31600,0x31700)!=(u32)CELL_EFAULT ||
            spawn(0x31500,0x40,container,0x31600,0x31700)!=(u32)CELL_ENOEXEC || vm_read32(0x31404)!=0xA5A5A5A5) return 37;
        // Packet 0x600C keeps the two boot words that start erased.
        if (update(0x600B,0x48C18,0x31049) || vm_read8(0x31049)!=0xFF || update(0x600C,0x48C1F,0x5A) ||
            update(0x600B,0x48C1F,0x31049) || vm_read8(0x31049)!=0x5A || update(0x600B,0x48C1E,0x31049) || vm_read8(0x31049)!=0xFF) return 28;
        // Syscalls 54/55: PPU pool shares 273 (game) and 265 (system) sum to 256.
        auto pool=[](u64 number,u64 a,u64 b) { ppu_context p{}; p.gpr[11]=number; p.gpr[3]=a; p.gpr[4]=b; lv2_syscall(&p); return (u32)p.gpr[3]; };
        if (pool(54,273,0x31050) || vm_read32(0x31050)!=128 || pool(54,265,0x31054) || vm_read32(0x31054)!=128 ||
            pool(54,266,0x31050)!=(u32)CELL_ESRCH || pool(54,273,0x100031050ull)!=(u32)CELL_EFAULT ||
            pool(55,265,100)!=(u32)CELL_ESRCH || pool(55,273,257)!=(u32)CELL_EINVAL || pool(55,273,100) ||
            pool(54,273,0x31050) || vm_read32(0x31050)!=100 || pool(54,265,0x31054) || vm_read32(0x31054)!=156) return 22;
        control[0]=0;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (pool(55,273,0)!=(u32)CELL_ENOSYS || pool(54,273,0x31050)!=(u32)CELL_ENOSYS) return 23;
        for (u32 number : {27u,386u,392u,393u,398u,584u,638u}) if (call3(number,1,0x31090,0)!=(u32)CELL_ENOSYS) return 34;
        // Syscall 378: no external system manager event source; polls answer EAGAIN.
        auto sm_event=[](u64 mode) { ppu_context p{}; p.gpr[11]=378; p.gpr[3]=0x31060; p.gpr[4]=0x31068; p.gpr[5]=0x31070; p.gpr[6]=mode; lv2_syscall(&p); return (u32)p.gpr[3]; };
        if (sm_event(1)!=(u32)CELL_ENOSYS) return 24;
        control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (sm_event(1)!=(u32)CELL_EAGAIN || sm_event(2)!=(u32)CELL_EINVAL || sm_event(0x100000001ull)!=(u32)CELL_EAGAIN) return 25;
        // 4.93 null table entries (0x26D2A0) answer ENOSYS; implemented numbers keep their handlers.
        auto plain=[](u64 number) { ppu_context p{}; p.gpr[11]=number; p.gpr[3]=0x31060; lv2_syscall(&p); return (u32)p.gpr[3]; };
        if (plain(699)!=(u32)CELL_ENOSYS || plain(1023)!=(u32)CELL_ENOSYS || plain(0)!=(u32)CELL_ENOSYS ||
            !lv2_syscall_null_493(699) || lv2_syscall_null_493(956) || lv2_syscall_null_493(700) || lv2_syscall_null_493(378)) return 26;
        vm_shutdown(); puts("Console RTC, LV2 time of day and zone, set-once system version, PPU pool shares, SM external event polls: root admission and errors"); return 0;
    }
    if (argc==2 && !strcmp(argv[1],"rsx_head_routing")) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();
        uint8_t control[32]={};
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        auto route=[](u64 head,u64 unit) {
            ppu_context p{}; p.gpr[11]=677; p.gpr[3]=1; p.gpr[4]=head; p.gpr[5]=unit;
            lv2_syscall(&p); return (u32)p.gpr[3];
        };
        auto cursor=[](u64 head,u64 mode) {
            ppu_context p{}; p.gpr[11]=677; p.gpr[3]=0x205; p.gpr[4]=head; p.gpr[5]=mode; p.gpr[6]=p.gpr[7]=~0ull;
            lv2_syscall(&p); return (u32)p.gpr[3];
        };
        // LV2 E9BA4: a regular process is refused before LV1 sees the packet.
        if (route(0,0)!=(u32)CELL_EINVAL || cursor(1,1)!=(u32)CELL_EINVAL) return 3;
        { ppu_context p{}; p.gpr[11]=677; p.gpr[3]=3; p.gpr[4]=1; lv2_syscall(&p); if ((u32)p.gpr[3]!=(u32)CELL_EINVAL) return 3; }
        control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        // LV1 223B54 compares the low words (cmplwi) and rejects heads and
        // units above 1; LV2 reports EINVAL.
        if (route(2,0)!=(u32)CELL_EINVAL || route(0,2)!=(u32)CELL_EINVAL ||
            route(0x100000002ull,0)!=(u32)CELL_EINVAL) return 4;
        // The identity map from LV1 223DB8 may be restated.
        if (route(0,0) || route(1,1) || route(0x100000000ull,0x100000000ull)) return 5;
        // LV2 EBBE8: one cursor suspension per head, undone once; other heads and modes are EINVAL.
        if (cursor(2,1)!=(u32)CELL_EINVAL || cursor(1,3)!=(u32)CELL_EINVAL || cursor(1,2)!=(u32)CELL_EINVAL ||
            cursor(1,1) || cursor(1,1)!=(u32)CELL_EINVAL ||
            cursor(1,2) || cursor(1,2)!=(u32)CELL_EINVAL) return 7;
        // Device attribute 3 links the heads' programmed sync source (LV1 223750/223510).
        auto link=[](u64 value) {
            ppu_context p{}; p.gpr[11]=677; p.gpr[3]=3; p.gpr[4]=value; p.gpr[5]=p.gpr[6]=p.gpr[7]=~0ull;
            lv2_syscall(&p); return (u32)p.gpr[3];
        };
        if (link(0x100000000ull) || (cellGcm_syscall_set_sync_mode(0,CELL_GCM_DISPLAY_HSYNC),
            cellGcm_syscall_programmed_sync(1)!=CELL_GCM_DISPLAY_HSYNC) || cellGcm_syscall_sync_mode(1)!=CELL_GCM_DISPLAY_VSYNC ||
            link(0) || cellGcm_syscall_programmed_sync(1)!=CELL_GCM_DISPLAY_VSYNC ||
            cellGcm_syscall_programmed_sync(0)!=CELL_GCM_DISPLAY_HSYNC) return 8;
        cellGcm_syscall_set_sync_mode(0,CELL_GCM_DISPLAY_VSYNC);
        // 223B54 stores any map: heads may swap units or share one.
        if (sys_rsx_heads_routed() || sys_rsx_head_unit(1)!=1 || route(0,1) || route(1,0) || !sys_rsx_heads_routed() ||
            sys_rsx_head_unit(0)!=1 || sys_rsx_head_unit(1) || route(0,0) || route(1,1) || sys_rsx_heads_routed()) return 9;
        vm_shutdown(); puts("RSX head routing and cursor suspension: root admission, LV1 bounds and the display-unit map"); return 0;
    }
    if (argc==2 && (!strcmp(argv[1],"av_manager") || !strcmp(argv[1],"av_manager_ytrap") || !strcmp(argv[1],"av_manager_mute"))) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
#ifdef _WIN32
        _putenv("PS3_AV_DISPLAY=hdmi-720p-stereo");
#else
        setenv("PS3_AV_DISPLAY","hdmi-720p-stereo",1);
#endif
        uint8_t control[32]={};
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        lv2_init_syscalls();
        auto invoke=[](u32 number,u64 a=0,u64 b=0,u64 c=0) {
            ppu_context p{}; p.gpr[11]=number; p.gpr[3]=a; p.gpr[4]=b; p.gpr[5]=c;
            lv2_syscall(&p); return (u32)p.gpr[3];
        };
        // 4.93 0x182C8: no root capability is ENOSYS, a second initialize is EPERM.
        if (invoke(367)!=(u32)CELL_ENOSYS || invoke(369,0x31000,8,0)!=(u32)CELL_ENOSYS) return 3;
        control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        if (invoke(368,0x32000,16,0)!=(u32)CELL_ESRCH || invoke(369,0x31000,8,0)!=(u32)CELL_ESRCH) return 4;
        if (invoke(367) || invoke(367)!=(u32)CELL_EPERM) return 5;
        if (invoke(368,0x32000,0,9) || invoke(368,0x32000,16,2)!=(u32)CELL_EINVAL ||
            invoke(369,0x31000,0,9) || invoke(369,0x31000,8,4)!=(u32)CELL_EINVAL ||
            invoke(369,0x100031000ull,8,0)!=(u32)CELL_EFAULT || invoke(368,0x32000,16,0)) return 6;
        auto header=[](u32 at,u16 size,u32 cid) { vm_write16(at,0x205);vm_write16(at+2,size-4);vm_write32(at+4,cid); };
        auto receive=[&](u32 expected_size,u32 cid,u32 status) {
            for (u32 i=0;i<0x400;i+=8) vm_write64(0x32000+i,0);
            const u32 got=invoke(368,0x32000,expected_size,0);
            return got==expected_size && vm_read16(0x32000)==0x205 && vm_read16(0x32002)==expected_size-4 &&
                vm_read32(0x32004)==(cid|0x80000000u) && vm_read32(0x32008)==status;
        };
        // A packet split across sends is answered once complete.
        header(0x31000,8,0x01000001);
        if (invoke(369,0x31000,4,2)!=4 || invoke(368,0x32000,64,0) ||
            invoke(369,0x31004,4,0)!=4 || !receive(12,0x01000001,0)) return 7;
        header(0x31000,12,0x1);vm_write32(0x31008,0x80000000u);
        if (invoke(369,0x31000,12,0)!=12 || !receive(16,0x1,0) || vm_read32(0x3200C)) return 17;
        header(0x31000,8,0x01000006);
        if (invoke(369,0x31000,8,0)!=8 || !receive(16,0x01000006,0) || vm_read32(0x3200C)) return 18;
        // BKSV list: the virtual HDMI_0 sink has no receiver identity; other ports do not exist.
        header(0x31000,12,0x5);vm_write32(0x31008,0xFFFFu);
        if (invoke(369,0x31000,12,0)!=12 || !receive(20,0x5,0) || vm_read16(0x3200C) ||
            vm_read16(0x3200E) || vm_read32(0x32010)) return 22;
        header(0x31000,12,0x5);vm_write32(0x31008,0x00010000u);
        if (invoke(369,0x31000,12,0)!=12 || !receive(12,0x5,4)) return 23;
        // Y-trap filter: the VSH's observed {0xFFFF, 0} form is acknowledged.
        header(0x31000,12,0x10004);vm_write32(0x31008,0xFFFF0000u);
        if (invoke(369,0x31000,12,0)!=12 || !receive(12,0x10004,0)) return 24;
        // Audio mute on AV MULTI: on/off are acknowledged; it renders no host output.
        for (u32 mute : {1u, 0u}) {
            header(0x31000,12,0x20002);vm_write32(0x31008,0x00100000u|mute);
            if (invoke(369,0x31000,12,0)!=12 || !receive(12,0x20002,0)) return 26;
        }
        // AVB audio parameters for AV MULTI are acknowledged like its mute.
        header(0x31000,48,0x04000001);vm_write32(0x31008,0);vm_write32(0x3100C,1);
        header(0x31010,32,0x20001);vm_write32(0x31018,0x00100000u);
        if (invoke(369,0x31000,48,0)!=48 || !receive(12,0x04000001,0)) return 28;
        if (!strcmp(argv[1],"av_manager_mute")) {
            header(0x31000,12,0x20002);vm_write32(0x31008,0x00100002u);invoke(369,0x31000,12,0);return 27;
        }
        if (!strcmp(argv[1],"av_manager_ytrap")) {
            header(0x31000,12,0x10004);vm_write32(0x31008,0xFFFF0001u);invoke(369,0x31000,12,0);return 25;
        }
        header(0x31000,44,0x20004);vm_write32(0x31008,0x00820000);
        header(0x3102C,44,0x20004);vm_write32(0x31034,0x01820000);
        header(0x31058,44,0x20004);vm_write32(0x31060,0x00400000);
        if (invoke(369,0x31000,132,0)!=132 || !receive(12,0x20004,0) || !receive(12,0x20004,4) ||
            !receive(12,0x20004,4)) return 19;
        header(0x31000,8,0x3);
        if (invoke(369,0x31000,8,1)!=8 || !receive(20,0x3,0) || vm_read16(0x3200C)!=1 ||
            vm_read16(0x3200E)!=1 || vm_read16(0x32010)!=1) return 8;
        header(0x31000,12,0x4);vm_write32(0x31008,0);
        if (invoke(369,0x31000,12,0)!=12 || !receive(216,0x4,0) || vm_read8(0x3200C)!=0 ||
            vm_read8(0x3200C+11)!=1 || vm_read32(0x3200C+28)!=7 || vm_read32(0x3200C+32)!=4 ||
            vm_read16(0x3200C+86)!=1 || vm_read8(0x3200C+88)!=1 || vm_read8(0x3200C+89)!=2) return 9;
        header(0x31000,12,0x4);vm_write32(0x31008,0x00100000);
        if (invoke(369,0x31000,12,0)!=12 || !receive(220,0x4,0) || vm_read8(0x3200C)!=0x10 ||
            vm_read8(0x3200C+11)!=3 || vm_read32(0x3200C+28)!=0xFFFFFFFFu) return 20;
        header(0x31000,24,0x01000003);header(0x31018,16,0x30003);vm_write32(0x31020,0);
        if (invoke(369,0x31000,40,0)!=40 || !receive(12,0x01000003,0x0F) || !receive(12,0x30003,4)) return 21;
        // HDCP-off behavior is refused on a retail AV Manager; normal mode re-reports the sink.
        header(0x31000,12,0x40001);vm_write32(0x31008,0x01000000);
        if (invoke(369,0x31000,12,0)!=12 || !receive(12,0x40001,0x12)) return 10;
        header(0x31000,12,0x6);vm_write32(0x31008,3);
        header(0x3100C,12,0x40001);vm_write32(0x31014,0xFF000000);
        if (invoke(369,0x31000,24,0)!=24 || !receive(12,0x6,0) || !receive(12,0x40001,0)) return 11;
        if (invoke(368,0x32000,8,0)!=8 || vm_read32(0x32004)!=0x10000001u || vm_read16(0x32002)!=4 ||
            invoke(368,0x32000,212,0)!=212 || vm_read32(0x32004)!=0x10000002u || vm_read16(0x32002)!=208 ||
            vm_read8(0x32008+11)!=1) return 12;
        // The HDMI audio mode names the serial input behind the front pair; other ports do not.
        auto audio=[&](u32 port,u32 enable,u32 map) {
            header(0x31000,68,0x02000002);for (u32 i=8;i<68;i+=4) vm_write32(0x31000+i,0);
            vm_write8(0x31008,port);vm_write32(0x3100C,0xFFF);vm_write32(0x31014,3);vm_write32(0x31018,3);
            vm_write32(0x3101C,1);vm_write32(0x31024,enable);vm_write32(0x3102C,map);
            return invoke(369,0x31000,68,0)==68 && receive(12,0x02000002,0);
        };
        if (ps3_native_av_audio_front_lane() || !audio(0,0x00010000,0x01020300) || ps3_native_av_audio_front_lane()!=2 ||
            !audio(0x10,0x01000000,0x00010203) || ps3_native_av_audio_front_lane()!=2 ||
            !audio(0,0x01000000,0x01020300) || ps3_native_av_audio_front_lane()!=-1 ||
            !audio(0,0x01000000,0x00010203) || ps3_native_av_audio_front_lane()) return 40;
        // The shown port follows the head carrying its AV resolution, whichever head that is.
        u32 scan[5]{};
        auto scanout=[&](u32 units=3) { return ps3_native_av_scanout(units,scan,scan+1,scan+2,scan+3,scan+4); };
        if (scanout()) return 29;
        auto route=[&](u32 vid,u32 format,u32 av_vid,u32 aspect,u32 port=0) {
            header(0x31000,136,0x04000001);vm_write32(0x31008,0x00020000);vm_write32(0x3100C,0x00010000);
            for (u32 head=0;head<2;++head) {
                const u32 at=0x31010+head*48;header(at,48,0x01000002);
                for (u32 i=8;i<48;i+=4) vm_write32(at+i,0);
                vm_write32(at+8,head);vm_write32(at+16,head?vid:5);vm_write32(at+20,head?1280:720);
                vm_write32(at+24,head?720:480);vm_write32(at+28,head?5120:2880);vm_write32(at+36,head?format:0);
            }
            header(0x31070,24,0x10001);for (u32 i=8;i<24;i+=4) vm_write32(0x31070+i,0);
            vm_write16(0x31078,port);vm_write16(0x3107A,av_vid);vm_write8(0x31083,aspect);
            return invoke(369,0x31000,136,0)==136 && receive(12,0x04000001,0);
        };
        if (!route(9,0,2,0) || !scanout() || scan[0]!=1 || scan[1]!=1280 || scan[2]!=720 || scan[3]!=5120 || !scan[4]) return 30;
        if (!route(9,0,1,1) || !scanout() || scan[0] || scan[1]!=720 || scan[2]!=480 || scan[4]) return 31;
        // No matching head or another pixel layout has no answer; HDMI takes head A of two candidates.
        if (!route(9,0,3,0) || scanout() || !route(5,0,1,0) || !scanout() || scan[0] ||
            !route(9,1,2,0) || scanout()) return 32;
        // AV MULTI shows a unit HDMI does not carry, prefers head B and reads its 480i as 0x10.
        auto disable=[&](u32 port) {
            header(0x31000,12,0x10003);vm_write32(0x31008,port<<16);
            return invoke(369,0x31000,12,0)==12 && receive(12,0x10003,0);
        };
        if (!route(5,0,1,0) || scanout(2) || !route(0x10,0,0,0,0x10) || !scanout() || scan[0] || !scanout(2) || scan[0]!=1 || !scanout(1)) return 33;
        if (!disable(0) || !scanout() || scan[0]!=1 || scanout(1)) return 34;
        if (!route(0x10,0,0,0,0x10) || !scanout() || scan[0]!=1 || !route(1,0,0,0,0x10) || scanout()) return 35;
        if (!route(5,0,1,0,0x10) || !disable(0x10) || scanout()) return 36;
        // An enabled receiver learns that the HDMI link is authenticated, without any KSV,
        // after each HDMI signal and link reset; AV MULTI and an idle port report nothing.
        auto authenticated=[&] {
            for (u32 i=0;i<16;i+=4) vm_write32(0x32000+i,0xFFFFFFFFu);
            return invoke(368,0x32000,12,0)==12 && vm_read16(0x32002)==8 && vm_read32(0x32004)==0x10000003u && !vm_read32(0x32008);
        };
        auto relink=[&] {
            header(0x31000,12,0x40001);vm_write32(0x31008,0xFF000000);
            return invoke(369,0x31000,12,0)==12 && receive(12,0x40001,0) &&
                invoke(368,0x32000,8,0)==8 && vm_read32(0x32004)==0x10000001u &&
                invoke(368,0x32000,212,0)==212 && vm_read32(0x32004)==0x10000002u;
        };
        auto idle=[&] { return invoke(368,0x32000,64,0)==0; };
        if (!route(9,0,2,0) || !idle()) return 37;
        header(0x31000,12,0x6);vm_write32(0x31008,4);
        if (invoke(369,0x31000,12,0)!=12 || !receive(12,0x6,0) || !idle()) return 38;
        if (!route(9,0,2,0) || !authenticated() || !idle() || !relink() || !authenticated() || !idle()) return 39;
        if (!route(0x10,0,0,0,0x10) || !idle() || !disable(0) || !relink() || !idle()) return 40;
        // A blocking receiver waits for the reply; a faulting copy dequeues it.
        std::atomic<bool> done{false}; u32 result=0;
        std::thread receiver([&] { result=invoke(368,0x32000,64,1); done=true; });
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        if (done.load()) { receiver.join(); return 13; }
        header(0x31000,8,0x02000001);
        if (invoke(369,0x31000,8,0)!=8) { receiver.join(); return 14; }
        receiver.join();
        if (result!=12 || vm_read32(0x32004)!=0x82000001u) return 15;
        header(0x31000,8,0x01000001);
        if (invoke(369,0x31000,8,0)!=8 || invoke(368,0x100032000ull,12,0)!=(u32)CELL_EFAULT ||
            invoke(368,0x32000,64,0)) return 16;
        vm_shutdown(); puts("AV Manager VUART: root/initialize rules, modes, fragmented packets, monitor info, HDMI events, blocking receive and copy faults"); return 0;
    }
    if (argc>=2 && (!strcmp(argv[1],"usb_empty") || !strcmp(argv[1],"usb_process"))) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        uint8_t control[32]={};
        if (argc==3 && !strcmp(argv[2],"permission")) control[27]=8;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        lv2_init_syscalls();
        const auto process=!strcmp(argv[1],"usb_process") ? guest_process_create() : 0;
        if(!strcmp(argv[1],"usb_process") && !process) return 14;
        if(process) {
            vm_write32(0x31000,0xDEADBEEF);
            if(!guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000) ||
               !ppu_process_set_control(control,sizeof control)) return 14;
        }
        auto invoke=[](u32 number,u64 a,u64 b=0,u64 c=0,u64 d=0) {
            ppu_context p{}; p.gpr[11]=number; p.gpr[3]=a; p.gpr[4]=b; p.gpr[5]=c; p.gpr[6]=d;
            lv2_syscall(&p); return (u32)p.gpr[3];
        };
        if (argc==3) { invoke(530,0x31000); return 3; }
        if (invoke(530,0x100031000ull)!=(u32)CELL_EFAULT || invoke(530,0x31000) || invoke(530,0x31004)) return 4;
        const u32 first=vm_read32(0x31000),second=vm_read32(0x31004);
        if(process) {
            if(!guest_process_bind(0) || vm_read32(0x31000)!=0xDEADBEEF ||
               invoke(531,first)!=(u32)CELL_ESRCH || invoke(532,first,0x32000,1)!=(u32)CELL_ESRCH ||
               guest_process_destroy(process) || !guest_process_bind(process)) return 15;
        }
        auto driver=[&](u32 handle,const char* name,u32 number=563) {
            ppu_write_coherent(0x33000,name,(u32)strlen(name)+1);
            return invoke(number,handle,0x33000,strlen(name));
        };
        if (invoke(563,0,0,0)!=(u32)CELL_EINVAL ||
            invoke(563,0,0x33000,0)!=(u32)CELL_ESRCH ||
            invoke(563,first,0x100033000ull,9)!=(u32)CELL_EFAULT ||
            driver(first,"usb_video")!=0 || driver(second,"usb_video",535)!=0x80111005u) return 11;
        for (u32 i=1;i<32;++i) {
            const auto name="driver_"+std::to_string(i);
            if (driver(second,name.c_str(),i%2 ? 535 : 563)!=i) return 12;
        }
        if (driver(first,"extra")!=0x80111009u || driver(first,"driver_31")!=0x80111005u) return 13;
        vm_write64(0x32000,0xA5A5A5A5A5A5A5A5ull);
        if (!first || first==second || invoke(532,first,0,0)!=(u32)CELL_EINVAL ||
            invoke(532,first,0x32000,255)!=(u32)CELL_EINVAL || invoke(532,first,0x32000,254) ||
            invoke(532,first,UINT64_MAX,0) || vm_read64(0x32000)!=0xA5A5A5A5A5A5A5A5ull) return 5;
        for (bool fault : {false,true}) {
            if (fault) { if (invoke(530,0x31000)) return 6; }
            const auto handle=fault ? vm_read32(0x31000) : first;
            if (fault && handle==first) return 7;
            for (u32 off : {0u,16u,32u}) vm_write64(0x32000+off,0xA5A5A5A5A5A5A5A5ull);
            std::atomic<bool> started{false},done{false}; u32 result=0;
            std::thread receiver([&] {
                if(process && !guest_process_bind(process)) std::abort();
                started=true;
                result=invoke(540,handle,0x32000,fault ? UINT64_MAX : 0x32010,0x32020);
                done=true;
                if(process && !guest_process_bind(0)) std::abort();
            });
            while (!started.load()) std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            const bool early=done || vm_read64(0x32000)!=0xA5A5A5A5A5A5A5A5ull;
            const auto closed=invoke(531,handle); receiver.join();
            if (early || closed || result!=(fault ? (u32)CELL_EFAULT : 0u) || vm_read64(0x32000)!=4 ||
                vm_read64(0x32010)!=(fault ? 0xA5A5A5A5A5A5A5A5ull : 0u) ||
                vm_read64(0x32020)!=(fault ? 0xA5A5A5A5A5A5A5A5ull : 0u)) return 8;
            if (invoke(531,handle)!=(u32)CELL_ESRCH || invoke(540,handle,0,0,0)!=(u32)CELL_ESRCH ||
                invoke(532,handle,0x32000,1)!=(u32)CELL_ESRCH || invoke(532,second,0x32000,1)) return 9;
        }
        if (invoke(531,second)) return 10;
        if(process && (!guest_process_bind(0) || !guest_process_destroy(process))) return 16;
        vm_shutdown(); puts("Empty USB bus: real global driver registry, duplicates/capacity, client isolation, pending receive, close event and copy faults"); return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"lwcond_queue")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        ppu_thread_register_main();
        for(unsigned id:{2u,3u}) {
            g_ppu_threads[id-1].state=PPU_THREAD_STATE_RUNNING;
            g_ppu_threads[id-1].ctx.thread_id=id;g_ppu_threads[id-1].priority=id==2?200:100;
        }
        auto invoke=[](u64 tid,u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0) {
            ppu_context c{};c.thread_id=tid;c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        auto until=[](auto predicate) {
            const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(2);
            while(!predicate()) { if(std::chrono::steady_clock::now()>end) std::abort();std::this_thread::yield(); }
        };
        for(unsigned protocol:{1u,2u}) {
            if(invoke(1,95,0x31000,protocol,0x31200)) return 2;
            const u32 mid=vm_read32(0x31000);
            auto create=[&] {
                if(invoke(1,111,0x31004,mid,0x31220)) std::abort();return vm_read32(0x31004);
            };
            u32 cid=create();
            auto pending=[&] {
                auto& c=g_sys_conds[cid-1];
#ifdef _WIN32
                EnterCriticalSection(&c.signal_lock);
#else
                pthread_mutex_lock(&c.signal_lock);
#endif
                const unsigned count=g_sys_mutexes[mid-1].cond_count;
#ifdef _WIN32
                LeaveCriticalSection(&c.signal_lock);
#else
                pthread_mutex_unlock(&c.signal_lock);
#endif
                return count;
            };
            if(invoke(1,113,UINT32_MAX,mid,1)!=(u32)CELL_ESRCH ||
               invoke(1,113,cid,UINT32_MAX,1)!=(u32)CELL_ESRCH ||
               invoke(1,115,cid,mid,UINT32_MAX,1)!=(u32)CELL_EPERM ||
               invoke(1,115,cid,mid,UINT32_MAX,3)!=(u32)CELL_ENOENT ||
               invoke(1,115,cid,UINT32_MAX,UINT32_MAX,2)) return 3;
            if(invoke(1,113,cid,mid,1000)!=(u32)CELL_ETIMEDOUT || pending() ||
               invoke(1,97,mid,1000)) return 4;
            for(unsigned mode:{1u,2u,3u}) {
                std::atomic<bool> done{false};u32 result=UINT32_MAX;
                std::thread waiter([&] { result=invoke(2,113,cid,mid);done=true; });
                until([&]{return pending()==1;});
                if(done || invoke(1,112,cid)!=(u32)CELL_EBUSY ||
                   invoke(1,96,mid)!=(u32)CELL_EBUSY || invoke(1,97,mid,1000)) std::abort();
                if(invoke(1,115,cid,mode==2?UINT32_MAX:mid,UINT32_MAX,mode)) std::abort();
                if(mode==1) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    if(done || invoke(1,98,mid)) std::abort();
                }
                waiter.join();
                if(result!=(mode==2?(u32)CELL_EBUSY:0u) || pending()) return 5;
            }
            std::atomic<bool> completed[2]{};u32 results[2]={UINT32_MAX,UINT32_MAX};
            std::thread first([&] { results[0]=invoke(2,113,cid,mid);completed[0]=true; });
            until([&]{return pending()==1;});
            std::thread second([&] { results[1]=invoke(3,113,cid,mid);completed[1]=true; });
            until([&]{return pending()==2;});
            if(invoke(1,97,mid,1000) || invoke(1,116,cid,mid,1)!=2 ||
               completed[0] || completed[1] || invoke(1,98,mid)) std::abort();
            const unsigned selected=protocol==1?0:1;
            until([&]{return completed[selected].load();});
            if(completed[1-selected] || invoke(1,98,mid)) std::abort();
            first.join();second.join();if(results[0] || results[1] || pending()) return 6;
            std::atomic<bool> expired{false};u32 timed_result=0;
            std::thread timed([&] { timed_result=invoke(2,113,cid,mid,100000);expired=true; });
            until([&]{return pending()==1;});
            if(invoke(1,97,mid,1000) || invoke(1,115,cid,mid,UINT32_MAX,1)) std::abort();
            timed.join();if(!expired || timed_result!=(u32)CELL_ETIMEDOUT || pending() || g_sys_mutexes[mid-1].waiters) return 7;
            std::atomic<bool> ended{false},destroyed{false};u32 end_result=UINT32_MAX,destroy_result=UINT32_MAX;
            std::thread ending([&] { end_result=invoke(2,113,cid,mid);ended=true; });
            until([&]{return pending()==1;});
            if(invoke(1,97,mid,1000) || invoke(1,115,cid,mid,UINT32_MAX,1)) std::abort();
            std::thread destroy([&] { destroy_result=invoke(3,112,cid);destroyed=true; });
            until([&] {
                auto& c=g_sys_conds[cid-1];
#ifdef _WIN32
                EnterCriticalSection(&c.signal_lock);const bool closing=c.closing;LeaveCriticalSection(&c.signal_lock);
#else
                pthread_mutex_lock(&c.signal_lock);const bool closing=c.closing;pthread_mutex_unlock(&c.signal_lock);
#endif
                return closing;
            });
            const u32 replacement=create();
            if(replacement==cid || ended || destroyed || invoke(1,113,cid,mid,1)!=(u32)CELL_ESRCH || invoke(1,98,mid)) std::abort();
            ending.join();destroy.join();
            if(end_result || destroy_result || pending() || invoke(1,112,replacement) || invoke(1,96,mid)) return 8;
        }
        vm_shutdown();puts("Original lwcond queues: release token, signal modes, FIFO/priority transfer, timeout across queues and retained destruction");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"kernel_condition")) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();
        ppu_thread_register_main(); g_ppu_threads[1].state=PPU_THREAD_STATE_RUNNING;
        g_ppu_threads[1].ctx.thread_id=2; g_ppu_threads[1].priority=1001;
        auto invoke=[](u64 tid,u32 n,u64 a,u64 b=0,u64 d=0) {
            ppu_context c{};c.thread_id=tid;c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        for (u32 protocol : {1u,2u}) {
            vm_write32(0x31000,protocol);vm_write32(0x31004,0x10);
            vm_write32(0x31008,0x200);vm_write32(0x3100C,0x2000);vm_write32(0x31040,0x200);
            if (invoke(1,100,0x31100,0x31000)) return 2;
            const u32 mid=vm_read32(0x31100);
            if (invoke(1,105,0x31104,mid,0x31040)) return 3;
            const u32 cid=vm_read32(0x31104);
            if (invoke(2,107,cid)!=(u32)CELL_EPERM || invoke(1,103,mid) || invoke(1,103,mid)) return 4;
            std::thread signaller([&] {
                if (invoke(2,103,mid) || invoke(2,106,cid)!=(u32)CELL_EBUSY ||
                    invoke(2,108,cid) || invoke(2,109,cid) || invoke(2,104,mid)) std::abort();
            });
            if (invoke(1,107,cid)) std::abort();
            signaller.join();
            // 4.93 0x217FC: an expired timed wait returns ETIMEDOUT with the
            // recursive mutex reacquired at its previous depth.
            const auto started=std::chrono::steady_clock::now();
            if (invoke(1,107,cid,20000)!=(u32)CELL_ETIMEDOUT ||
                std::chrono::steady_clock::now()-started<std::chrono::milliseconds(20)) return 9;
            if (g_sys_mutexes[mid-1].owner_tid!=1 || g_sys_mutexes[mid-1].lock_count!=2 ||
                invoke(1,104,mid) || invoke(1,104,mid) || invoke(1,106,cid) || invoke(1,101,mid) ||
                invoke(1,107,cid)!=(u32)CELL_ESRCH) return 5;
        }
        // 4.93 0x1EF60 wakes the head of a queue in protocol order: arrival for
        // FIFO, priority otherwise. 0x21348 wakes one named thread, or EPERM.
        for(unsigned i=1;i<=3;++i) {
            g_ppu_threads[i].state=PPU_THREAD_STATE_RUNNING;g_ppu_threads[i].ctx.thread_id=i+1;
            g_ppu_threads[i].priority=i==1?1500:i==2?1200:1700;
        }
        for (u32 protocol : {1u,2u}) {
            vm_write32(0x31000,protocol);
            if (invoke(1,100,0x31100,0x31000)) return 20;
            const u32 mid=vm_read32(0x31100);
            if (invoke(1,105,0x31104,mid,0x31040)) return 21;
            const u32 cid=vm_read32(0x31104);
            if (invoke(1,110,cid,2)!=(u32)CELL_EPERM || invoke(1,110,cid,60)!=(u32)CELL_ESRCH ||
                invoke(1,110,cid+90,2)!=(u32)CELL_ESRCH) return 22;
            for (bool targeted : {false,true}) {
                std::atomic<u32> woken{0},order[3]{};
                std::vector<std::thread> waiters;
                for(u64 tid=2;tid<=4;++tid) {
                    std::atomic<bool> owned{false};
                    waiters.emplace_back([&,tid] {
                        if(invoke(tid,102,mid)) std::abort();
                        owned=true;
                        if(invoke(tid,107,cid)) std::abort();
                        // The mutex serializes waiters; publish the count after its entry.
                        const u32 slot=woken;order[slot]=u32(tid);woken=slot+1;
                        if(invoke(tid,104,mid)) std::abort();
                    });
                    while(!owned) std::this_thread::yield();
                    // Owning the mutex again proves this waiter is queued.
                    if(invoke(1,102,mid) || invoke(1,104,mid)) return 23;
                }
                const u32 expected[3]={targeted?4u:protocol==1?2u:3u,targeted?3u:protocol==1?3u:2u,targeted?2u:4u};
                for(unsigned i=0;i<3;++i) {
                    if(targeted?invoke(1,110,cid,expected[i]):invoke(1,108,cid)) std::abort();
                    const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(3);
                    while(woken<=i) { std::this_thread::yield();if(std::chrono::steady_clock::now()>until) std::abort(); }
                    if(order[i]!=expected[i]) { std::fprintf(stderr,"protocol=%u wake %u was thread %u\n",protocol,i,order[i].load());std::_Exit(24); }
                }
                for(auto& waiter:waiters) waiter.join();
            }
            if(invoke(1,106,cid) || invoke(1,101,mid)) return 25;
        }
        vm_shutdown(); puts("Kernel condition wait: atomic release, retained wake, timeout, recursion restore, ownership, busy destruction, wake order and targeted signal");return 0;
    }

    if(argc==2 && !strcmp(argv[1],"thread_detach")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_install_thread_trampoline();
        ppu_context c{};c.thread_id=ppu_thread_register_main();
        vm_write32(0x31000,0x31100);vm_write32(0x31004,0x37030);
        vm_write32(0x31100,0x12400);vm_write32(0x31104,0x76540000);
        ppu_register_function(0x12400,staged_worker);
        auto detach=[&](u64 id) { c.gpr[11]=45;c.gpr[3]=id;lv2_syscall(&c);return (u32)c.gpr[3]; };
        if(detach(9999)!=(u32)CELL_ESRCH || detach(c.thread_id)!=(u32)CELL_EINVAL) return 2;
        for(bool before_start:{true,false}) {
            staged_calls=0;staged_release=false;
            c.gpr[11]=52;c.gpr[3]=0x31080;c.gpr[4]=0x31000;c.gpr[5]=0;c.gpr[6]=0;
            c.gpr[7]=1001;c.gpr[8]=0x10000;c.gpr[9]=1;c.gpr[10]=0;lv2_syscall(&c);
            if(c.gpr[3]) return 3;
            const auto id=vm_read64(0x31080);
            if(before_start) {
                g_ppu_threads[id-1].joining=1;
                if(detach(id)!=(u32)CELL_EBUSY) return 4;
                g_ppu_threads[id-1].joining=0;
                if(detach(UINT64_C(0x100000000)|id) || detach(id)!=(u32)CELL_EINVAL) return 5;
            }
            c.gpr[11]=53;c.gpr[3]=id;lv2_syscall(&c);if(c.gpr[3]) return 6;
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while(!staged_calls) { if(std::chrono::steady_clock::now()>deadline) std::abort();std::this_thread::yield(); }
            if(!before_start && (detach(id) || detach(id)!=(u32)CELL_EINVAL)) return 7;
            c.gpr[11]=44;c.gpr[3]=id;c.gpr[4]=0;lv2_syscall(&c);
            if((u32)c.gpr[3]!=(u32)CELL_EINVAL) return 8;
            staged_release=true;int32_t priority;
            while(ppu_thread_priority(id,&priority)) {
                if(std::chrono::steady_clock::now()>deadline) std::abort();std::this_thread::yield();
            }
            if(detach(id)!=(u32)CELL_ESRCH) return 9;
        }
        vm_shutdown();puts("PPU detach: created/running lifecycle, repeated detach, joiner busy, ID truncation and exit reaping");return 0;
    }
    if (argc>=2 && !strcmp(argv[1],"thread_staged")) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls(); ppu_install_thread_trampoline();
        ppu_context c{}; c.thread_id=ppu_thread_register_main();
        vm_write32(0x31000,0x31100); vm_write32(0x31004,0x37030);
        vm_write32(0x31100,0x12400); vm_write32(0x31104,0x76540000);
        ppu_register_function(0x12400,staged_worker);
        auto create=[&](u64 out,u64 parameters) {
            c.gpr[11]=52; c.gpr[3]=out; c.gpr[4]=parameters;
            c.gpr[5]=0x1122334455667788ull; c.gpr[6]=0x8877665544332211ull;
            c.gpr[7]=1001; c.gpr[8]=0x10000; c.gpr[9]=1; c.gpr[10]=0;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        if (create(0x100031080ull,0x31000)!=(u32)CELL_EFAULT ||
            create(0x31080,0x100031000ull)!=(u32)CELL_EFAULT || create(0x31080,0x31000)) return 2;
        const u64 id=vm_read64(0x31080);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (!id || staged_calls || g_ppu_threads[id-1].state!=PPU_THREAD_STATE_CREATED) return 3;
        auto priority=[&](u64 tid,u32 value) { c.gpr[11]=47; c.gpr[3]=tid; c.gpr[4]=value; lv2_syscall(&c); return (u32)c.gpr[3]; };
        if (priority(9999,1002)!=(u32)CELL_ESRCH || priority(id,3200)!=(u32)CELL_EINVAL || priority(id,1002)) return 7;
        c.gpr[11]=48; c.gpr[3]=id; c.gpr[4]=0x31090; lv2_syscall(&c);
        if (c.gpr[3] || vm_read32(0x31090)!=1002) return 8;
        auto start=[&](u64 tid) { c.gpr[11]=53; c.gpr[3]=tid; lv2_syscall(&c); return (u32)c.gpr[3]; };
        if (start(9999)!=(u32)CELL_ESRCH || start(id)) return 4;
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        while (!staged_calls.load(std::memory_order_acquire) && std::chrono::steady_clock::now()<until) std::this_thread::yield();
        if (!staged_calls || vm_read64(0x32000)!=0x1122334455667788ull ||
            vm_read64(0x32008)!=0x8877665544332211ull || vm_read64(0x32010)!=0x37030 ||
            vm_read64(0x32018)!=0x76540000 || start(id)!=(u32)CELL_EBUSY) return 5;
        if (argc==3) { priority(id,1001); return 9; }
        staged_release=1;
        c.gpr[11]=44; c.gpr[3]=id; c.gpr[4]=0x31088; lv2_syscall(&c);
        if (c.gpr[3] || vm_read64(0x31088)!=0xBEEF || start(id)!=(u32)CELL_ESRCH) return 6;
        vm_shutdown(); puts("Original PPU staged create/start: no early entry, OPD, TLS, two arguments, invalid ranges, repeated start and join"); return 0;
    }

    if (argc == 2 && !strncmp(argv[1], "gpu_protected_", 14)) {
        if (vm_init() || vm_commit(0xC0100000, 0x10000)) return 1;
        *(volatile uint32_t*)(vm_base + 0xC0100000) = 0x12345678;
        if (ps3_native_gpu_protect(15, 0xC0100000, 0x10000) ||
            ps3_native_gpu_protect(2, 0xC0100001, 0x10000) ||
            !ps3_native_gpu_protect(2, 0xC0100000, 0x10000)) return 2;
        if (!strcmp(argv[1], "gpu_protected_read")) return *(volatile uint32_t*)(vm_base + 0xC0100000);
        if (!strcmp(argv[1], "gpu_protected_write")) { *(volatile uint32_t*)(vm_base + 0xC0100000) = 1; return 3; }
        if (strcmp(argv[1], "gpu_protected_lifetime")) return 4;
        if (!ps3_native_gpu_protect(2, 0xC0100000, 0x10000) ||
            ps3_native_gpu_protect(3, 0xC0100000, 0x10000) || !ps3_native_gpu_protect(2, 0, 0) ||
            *(volatile uint32_t*)(vm_base + 0xC0100000) != 0x12345678) return 5;
        *(volatile uint32_t*)(vm_base + 0xC0100000) = 0x87654321;
        puts("Verified compressed VM guard bounds, overlap rejection, idempotence and unused release without changing memory");
        vm_shutdown(); return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "input_query_unverified")) {
        lv2_init_syscalls(); ppu_context c{};
        c.gpr[11] = 514; c.gpr[3] = 13; c.gpr[4] = UINT64_MAX; c.gpr[5] = 1;
        lv2_syscall(&c); return 1;
    }
    if (argc == 2 && !strcmp(argv[1], "input_focus")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 5;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls();
        auto call = [](u64 number, u64 a) { ppu_context c{}; c.gpr[11] = number; c.gpr[3] = a; lv2_syscall(&c); return (u32)c.gpr[3]; };
        const u32 pid = call(1, 0);
        // Without root control attributes 511 changes nothing and 508/509 are ENOSYS.
        const uint8_t user[32]{}; ppu_process_set_control(user, sizeof user);
        if (call(511, pid) || call(510, 0) != 2) return 1;
        if (call(508, pid) != (u32)CELL_ENOSYS || call(509, pid) != (u32)CELL_ENOSYS) return 2;
        uint8_t root[32]{}; root[0] = 0x40; ppu_process_set_control(root, sizeof root);
        if (call(508, pid) != (u32)CELL_EPERM) return 3;
        // 511 keeps only the low word; the owner without focus reads 0.
        if (call(511, 0x100000000ull | pid) || call(510, 0)) return 4;
        if (call(508, pid + 1) != (u32)CELL_EPERM || call(510, 0)) return 5;
        if (call(508, pid) || call(510, 0) != 1) return 6;
        if (call(509, pid) || call(510, 0)) return 7;
        // Another owner: the caller reads 1 without focus and 0 with it.
        if (call(511, pid + 1) || call(510, 0) != 1) return 8;
        if (call(508, pid + 1) || call(510, 0)) return 9;
        vm_shutdown(); puts("Input focus: root owner claim, acquire/release, EPERM/ENOSYS and the focus query"); return 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "input_wrapper") || !strcmp(argv[1], "input_wrapper_normal") || !strcmp(argv[1], "input_wrapper_routes") || !strcmp(argv[1], "input_wrapper_unverified"))) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 5;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context c{};
        if((u32)ps3_native_input_wrapper(3,0,0)!=(u32)CELL_EINVAL) return 11;
        if((u32)ps3_native_input_wrapper(2,0,0)!=(u32)CELL_EINVAL) return 16;
        for (unsigned type = 0; type < 5; ++type) {
            // Pad presence uses a deterministic host source in input.hid.
            if(type==1) continue;
            memset(vm_base + 0x31000, 0xA5, 3); vm_write8(0x31001, uint8_t(type));
            c.gpr[11] = 514; c.gpr[3] = 14; c.gpr[4] = 0x31001; c.gpr[5] = 1;
            lv2_syscall(&c);
            if ((u32)c.gpr[3] != (type >= 1 && type <= 3 ? 0 : (u32)CELL_EINVAL) ||
                vm_read8(0x31000) != 0xA5 || vm_read8(0x31001) != type || vm_read8(0x31002) != 0xA5) return 6;
        }
        c.gpr[3] = 14; c.gpr[4] = UINT64_MAX; lv2_syscall(&c);
        if ((u32)c.gpr[3] != (u32)CELL_EFAULT) return 7;
        // 513 stores a slot's registration byte and record (4.93 0xC3620/0x288464).
        auto reg=[](u64 cmd,u64 flag,u64 buf,u64 size) { ppu_context r{}; r.gpr[11]=513; r.gpr[3]=cmd; r.gpr[4]=flag; r.gpr[5]=buf; r.gpr[6]=size; lv2_syscall(&r); return (u32)r.gpr[3]; };
        auto query=[](uint8_t type) { vm_write8(0x31001,type); ppu_context q{}; q.gpr[11]=514; q.gpr[3]=14; q.gpr[4]=0x31001; q.gpr[5]=1; lv2_syscall(&q); return (u32)q.gpr[3]; };
        if (reg(0x100,0,0x31010,4) || reg(0x100,0,0x31010,17)!=0x8001000Cu || reg(0x400,0,0x31010,4)!=(u32)CELL_EINVAL ||
            reg(0x207,1,0x31010,4)!=(u32)CELL_EINVAL || reg(0x201,1,UINT64_MAX,4)!=(u32)CELL_EFAULT || query(2) ||
            reg(0x201,1,0x31010,4) || query(2)!=1 || reg(0x201,0,0x31010,0) || query(2)) return 18;
        // 514 command 13 carries the same registration in a 12-byte buffer.
        auto carried=[](u32 word,uint8_t flag,u64 buf) { vm_write32(0x31020,word); vm_write8(0x31024,flag); ppu_context r{}; r.gpr[11]=514; r.gpr[3]=13; r.gpr[4]=buf; r.gpr[5]=12; lv2_syscall(&r); return (u32)r.gpr[3]; };
        if (carried(0x305,1,0x31020) || query(3)!=1 || carried(0x305,0,0x31020) || query(3) ||
            carried(0x407,0,0x31020)!=(u32)CELL_EINVAL || carried(0x305,1,UINT64_MAX)!=(u32)CELL_EFAULT) return 19;
        c.gpr[11] = 510; c.gpr[3] = c.gpr[4] = c.gpr[5] = UINT64_MAX;
        lv2_syscall(&c); if (c.gpr[3] != 2) return 3;
        lv2_syscall(&c); if (c.gpr[3] != 2) return 4;
        c.gpr[11] = 621; c.gpr[3] = !strcmp(argv[1], "input_wrapper_unverified") ? 1 : !strcmp(argv[1], "input_wrapper") ? 10 : 0;
        c.gpr[4] = c.gpr[5] = UINT64_MAX;
        lv2_syscall(&c); if (c.gpr[3]) return 1;
        c.gpr[3] = 10; lv2_syscall(&c);
        if ((u32)c.gpr[3] != (u32)CELL_EINVAL) return 2;
        if(!strcmp(argv[1],"input_wrapper")) { c.gpr[3]=0;lv2_syscall(&c);if(c.gpr[3]) return 8; }
        c.gpr[3]=0;lv2_syscall(&c);if((u32)c.gpr[3]!=(u32)CELL_EINVAL) return 9;
        c.gpr[3]=10;lv2_syscall(&c);if((u32)c.gpr[3]!=(u32)CELL_EINVAL) return 10;
        memset(vm_base+0x31000,0xA5,40);
        if((u32)ps3_native_input_wrapper(3,UINT32_MAX,0x31004)!=(u32)CELL_EPERM) return 12;
        if((u32)ps3_native_input_wrapper(2,UINT32_MAX,0x31004)!=(u32)CELL_EPERM) return 17;
        for(u64 bad:{0ull,0x40000ull,0x100031004ull}) {
            c.gpr[3]=2;c.gpr[4]=UINT64_MAX;c.gpr[5]=bad;lv2_syscall(&c);
            if((u32)c.gpr[3]!=(u32)(bad ? CELL_EFAULT : CELL_EINVAL)) return 18;
        }
        c.gpr[3]=2;c.gpr[5]=0x31011;lv2_syscall(&c);
        if(c.gpr[3] || vm_read8(0x31010)!=0xA5 || vm_read8(0x31011)!=1 || vm_read8(0x31012)!=0xA5) return 19;
        memset(vm_base+0x31000,0xA5,40);
        for(u64 bad:{0ull,0x40000ull,0x3FFF0ull,0xFFFFFFF0ull,0x100031004ull}) {
            c.gpr[3]=3;c.gpr[4]=UINT64_MAX;c.gpr[5]=bad;lv2_syscall(&c);
            if((u32)c.gpr[3]!=(u32)(bad ? CELL_EFAULT : CELL_EINVAL)) return 13;
        }
        c.gpr[3]=3;c.gpr[5]=0x31004;lv2_syscall(&c);
        if(c.gpr[3] || vm_read32(0x31000)!=0xA5A5A5A5 || vm_read32(0x31024)!=0xA5A5A5A5) return 14;
        for(unsigned offset=4;offset<36;++offset) if(vm_read8(0x31000+offset)) return 15;
        puts("Input wrapper promotes initialization and enumerates the actual absence of Move devices on disabled routes, preserving owner, bounds and canaries");
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"process_config")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();vm_write32(0x31004,0xDEADBEEF);
        const guest_process_id processes[]={guest_process_create(),guest_process_create()};
        u32 queues[2]{},configs[2]{};ppu_context c{};
        auto call=[&](u32 n,u64 a=0,u64 b=0,u64 d=0,u64 e=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        const u64 key=0x8000000000001030ull;
        for(unsigned i=0;i<2;++i) {
            if(!processes[i] || !guest_process_bind(processes[i]) || !guest_process_map_private(0x30000,0x10000)) return 2;
            vm_write32(0x31020,1);vm_write32(0x31024,1);
            if(call(128,0x31000,0x31020,0,8) || call(516,vm_read32(0x31000),0x31004)) return 3;
            queues[i]=vm_read32(0x31000);configs[i]=vm_read32(0x31004);
            if(i && (call(516,queues[0],0x31010)!=(u32)CELL_ESRCH ||
                     call(517,configs[0])!=(u32)CELL_ESRCH)) return 4;
        }
        if(!guest_process_bind(processes[0])) return 5;
        c.gpr[7]=0;c.gpr[8]=1;c.gpr[9]=0x31008;
        if(call(519,configs[0],key,1,0)) return 6;
        const u32 listener=vm_read32(0x31008);
        if(!guest_process_bind(processes[1])) return 7;
        vm_write64(0x32000,0x1234567890ABCDEFull);
        c.gpr[7]=0x32000;c.gpr[8]=8;c.gpr[9]=0x3100C;
        if(call(521,configs[0],key,0,1)!=(u32)CELL_ESRCH || call(521,configs[1],key,0,1)) return 8;
        const u32 service=vm_read32(0x3100C);vm_write64(0x32000,0);
        if(!guest_process_bind(processes[0]) || call(522,configs[0],service)!=(u32)CELL_ESRCH ||
           call(130,queues[0],0,1000) || c.gpr[5]!=configs[0] || c.gpr[6]>>32!=1 || c.gpr[7]!=48) return 9;
        const u32 event=(u32)c.gpr[6];
        if(call(518,configs[1],event,0x33000,48)!=(u32)CELL_ESRCH ||
           call(518,configs[0],event,0x33000,48) || vm_read32(0x33000)!=listener ||
           vm_read64(0x33008)!=key || vm_read64(0x33028)!=0x1234567890ABCDEFull ||
           call(520,configs[0],listener)) return 10;
        if(!guest_process_bind(0) || vm_read32(0x31004)!=0xDEADBEEF ||
           guest_process_destroy(processes[0]) || guest_process_destroy(processes[1])) return 11;
        if(!guest_process_bind(processes[1]) || call(522,configs[1],service)) return 12;
        for(unsigned i=0;i<2;++i) {
            if(!guest_process_bind(processes[i]) || call(517,configs[i]) || call(129,queues[i],0) ||
               !guest_process_bind(0) || !guest_process_destroy(processes[i])) return 13;
        }
        puts("Config process isolation: queue ownership, private outputs, real cross-process notifications, immutable payload and service/session lifetime");return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "config_", 7)) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context c{};
        const auto invoke = [&](u32 number, u64 a = 0, u64 b = 0, u64 d = 0, u64 e = 0) {
            c.gpr[11] = number; c.gpr[3] = a; c.gpr[4] = b; c.gpr[5] = d; c.gpr[6] = e;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        vm_write32(0x31010, 1); vm_write32(0x31014, 1);
        if (invoke(516, 0, UINT64_MAX) != (u32)CELL_ESRCH || invoke(128, 0x31000, 0x31010, 0, 32)) return 2;
        const u32 queue = vm_read32(0x31000); const u64 epoch = sys_event_queue_generation(queue);
        vm_write32(0x3103F, 0xA5A5A5A5); vm_write32(0x31047, 0xA5A5A5A5);
        if (!epoch || invoke(516, queue, UINT64_MAX) != (u32)CELL_EFAULT || invoke(516, queue, 0x31043)) return 3;
        const u32 first = vm_read32(0x31043);
        if (!first || vm_read32(0x3103F) != 0xA5A5A5A5 || vm_read32(0x31047) != 0xA5A5A5A5 ||
            invoke(516, queue, 0x31050)) return 4;
        const u32 second = vm_read32(0x31050);
        const auto listen = [&](u32 config, u64 service, u64 size = 0, u32 mode = 1) {
            c.gpr[7] = size; c.gpr[8] = mode; c.gpr[9] = 0x31058;
            return invoke(519, config, service, 1, 0);
        };
        const u64 service_key=UINT64_C(0x8000000000001030);
        const auto service=[&](u32 config,u64 key,u64 data=0x32000,u64 size=52,u64 out=0x31060) {
            c.gpr[7]=data;c.gpr[8]=size;c.gpr[9]=out;
            return invoke(521,config,key,0,1);
        };
        if (!strcmp(argv[1],"config_once_match")) {
            if (listen(first,service_key,0,0)) return 10;
            service(second,service_key);return 11;
        }
        if (!strcmp(argv[1],"config_events")) {
            for (u32 i=0;i<52;++i) vm_base[0x32000+i]=uint8_t(i+1);
            if (listen(first,service_key)) return 10;
            const u32 subscription=vm_read32(0x31058);
            if (service(second,service_key)) return 11;
            const u32 registered=vm_read32(0x31060);
            memset(vm_base+0x32000,0xEE,52);
            if (invoke(130,queue,0,1) || c.gpr[4]!=1 || c.gpr[5]!=first ||
                c.gpr[6]>>32!=1 || c.gpr[7]!=92) return 12;
            const u32 event=(u32)c.gpr[6];
            memset(vm_base+0x33000,0xA5,100);
            if (invoke(518,second,event,0x33000,100)!=(u32)CELL_ESRCH ||
                invoke(518,first,event,0x33000,100) || vm_read32(0x33000)!=subscription ||
                vm_read32(0x33004)!=1 || vm_read64(0x33008)!=service_key || vm_read64(0x33010) ||
                vm_read64(0x33018)!=1 || vm_read32(0x33020)!=52 || vm_read32(0x33024)!=0xA5A5A5A5 ||
                vm_read32(0x3305C)!=0xA5A5A5A5 || invoke(518,first,event,0x33000,100)!=(u32)CELL_ESRCH) return 13;
            for (u32 i=0;i<52;++i) if(vm_base[0x33028+i]!=i+1) return 14;
            if (invoke(522,second,registered) || invoke(130,queue,0,1) || c.gpr[6]>>32 || c.gpr[7]!=24) return 15;
            const u32 removed=(u32)c.gpr[6];
            if (invoke(518,first,removed,0x33000,24) || vm_read32(0x33004) ||
                vm_read64(0x33008)!=service_key || vm_read64(0x33018)!=1) return 16;
            // A later subscription receives retained registrations in order.
            if (service(second,service_key) || listen(first,service_key)) return 17;
            u32 event_ids[2];
            for(auto& id:event_ids) { if(invoke(130,queue,0,1)) return 18;id=(u32)c.gpr[6]; }
            if (event_ids[0]==event_ids[1] || invoke(518,first,event_ids[0],0x33000,91)!=(u32)CELL_EINVAL ||
                invoke(518,first,event_ids[0],0x33000,100)!=(u32)CELL_ESRCH ||
                invoke(518,first,event_ids[1],UINT64_MAX,100)!=(u32)CELL_EFAULT ||
                invoke(518,first,event_ids[1],0x33000,100)!=(u32)CELL_ESRCH) return 19;
            vm_shutdown();puts("Config events: real queue delivery, owned IDs, endian headers, immutable payload, registration/removal, late subscription, consumed size/copy failures");return 0;
        }
        if (!strcmp(argv[1],"config_pad_manager") || !strcmp(argv[1],"config_pad_unverified")) {
            // LDD input mode keeps the native pad poll off host devices.
            const auto commands=(std::filesystem::temp_directory_path()/"ps3native-pad-manager-absent").string();
#ifdef _WIN32
            _putenv_s("PS3_NATIVE_INPUT_MODE","ldd");_putenv_s("PS3_NATIVE_INPUT_FILE",commands.c_str());
#else
            setenv("PS3_NATIVE_INPUT_MODE","ldd",1);setenv("PS3_NATIVE_INPUT_FILE",commands.c_str(),1);
#endif
            const auto device_listen=[&](u32 config,u64 filter,u64 size,u32 out) {
                c.gpr[7]=size;c.gpr[8]=1;c.gpr[9]=out;return invoke(519,config,17,1,filter);
            };
            memset(vm_base+0x32000,0,26);vm_base[0x32000]=1;
            memset(vm_base+0x32020,0,26);vm_base[0x32020]=2;
            // 0xA0B88: an unreadable filter fails; mask 1 matches pads, mask 2 does not.
            if (device_listen(first,UINT64_MAX,26,0x31058)!=(u32)CELL_EFAULT ||
                device_listen(first,0x32000,26,0x31058) || device_listen(second,0x32020,26,0x3105C)) return 30;
            const u32 subscription=vm_read32(0x31058);
            uint8_t descriptor[26]{};descriptor[0]=1;descriptor[1]=5;
            if (!strcmp(argv[1],"config_pad_unverified")) {
                descriptor[1]=1;ps3_native_config_pad_publish(3,descriptor,"USB pad descriptor bytes 14-21 need measured HID interface data",1);
                return 31;
            }
            ps3_native_config_pad_publish(3,descriptor,nullptr,1);
            if (invoke(130,queue,0,1) || c.gpr[5]!=first || c.gpr[6]>>32!=1 || c.gpr[7]!=66) return 32;
            const u32 event=(u32)c.gpr[6];
            if (invoke(518,first,event,0x33000,66) || vm_read32(0x33000)!=subscription || vm_read32(0x33004)!=1 ||
                vm_read64(0x33008)!=17 || vm_read64(0x33010)!=3 || vm_read64(0x33018)!=1 ||
                vm_read32(0x33020)!=26 || vm_read8(0x33028)!=1 || vm_read8(0x33029)!=5) return 33;
            for (u32 i=2;i<26;++i) if (vm_read8(0x33028+i)) return 34;
            // The second session's class mask excluded the pad: nothing else is queued.
            ps3_native_config_pad_publish(3,descriptor,nullptr,0);
            if (invoke(130,queue,0,1) || c.gpr[5]!=first || c.gpr[6]>>32 || c.gpr[7]!=24 ||
                invoke(130,queue,0,1)!=(u32)CELL_ETIMEDOUT) return 35;
            vm_shutdown();puts("Pad manager service 0x11: filter copy-in, class-mask matching, port descriptor event and removal");return 0;
        }
        if (strcmp(argv[1], "config_session")) {
            const bool producer = !strcmp(argv[1], "config_producer_unverified");
            if (!strcmp(argv[1], "config_bt_audio_routed")) { listen(first, 0x20); return 7; }
            listen(first, producer ? 0x30 : UINT64_C(0x8000000000000002),
                   !strcmp(argv[1], "config_filter_unverified") ? 4 : 0,
                   !strcmp(argv[1], "config_mode_unverified") ? 2 : 1);
            return 7;
        }
        // USB/Bluetooth audio (0x20) has no producer while both routes are empty.
#ifdef _WIN32
        _putenv_s("PS3_USB_DEVICES","none");_putenv_s("PS3_BLUETOOTH_DEVICES","none");
#else
        setenv("PS3_USB_DEVICES","none",1);setenv("PS3_BLUETOOTH_DEVICES","none",1);
#endif
        if (listen(first, 0x20)) return 8;
        if (listen(first, UINT64_C(0x8000000000000002))) return 8;
        const u32 listener = vm_read32(0x31058);
        if (service(0,1)!=(u32)CELL_EINVAL || service(0,service_key)!=(u32)CELL_ESRCH ||
            service(first,service_key,UINT64_MAX)!=(u32)CELL_EFAULT ||
            service(first,service_key,0x32000,52,UINT64_MAX)!=(u32)CELL_EFAULT ||
            service(first,service_key)) return 12;
        const u32 registered=vm_read32(0x31060);
        if (service(second,service_key)) return 13;
        const u32 another=vm_read32(0x31060);
        if (registered==another || invoke(522,first,registered) || invoke(522,first,registered)!=(u32)CELL_ESRCH ||
            invoke(522,second,another)) return 14;
        if (!listener || invoke(520, second, listener) != (u32)CELL_ESRCH ||
            invoke(130, queue, 0, 1) != (u32)CELL_ETIMEDOUT || invoke(520, first, listener) ||
            invoke(520, first, listener) != (u32)CELL_ESRCH ||
            listen(first, UINT64_C(0x8000000000000002), 0, 0)) return 9;
        // I/O error listener: one session at a time, released by its owner or its close.
        if (invoke(524,UINT32_MAX)!=(u32)CELL_ESRCH || invoke(525,first)!=(u32)CELL_EPERM || invoke(524,first) ||
            invoke(524,second)!=(u32)CELL_EEXIST || invoke(525,second)!=(u32)CELL_EPERM || invoke(525,first) ||
            invoke(524,second) || invoke(130,queue,0,1)!=(u32)CELL_ETIMEDOUT) return 36;
        // PPU exception queue and buffer: one queue per process, bound to its generation.
        uint8_t root[32]{};ppu_process_set_control(root,sizeof root);
        if (invoke(945,queue)!=0x80010401u) return 39;
        root[0]=0x40;ppu_process_set_control(root,sizeof root);
        if (invoke(944,UINT32_MAX)!=(u32)CELL_ESRCH || invoke(945,queue)!=0x8001042Bu || invoke(944,queue) ||
            invoke(944,queue)!=0x80010429u || invoke(945,UINT32_MAX)!=(u32)CELL_ESRCH || invoke(945,queue) ||
            invoke(945,queue)!=0x8001042Bu) return 37;
        if (invoke(976,0)!=(u32)CELL_EFAULT || invoke(976,0x31064) || !vm_read32(0x31064) ||
            invoke(977,0)!=(u32)CELL_ESRCH || invoke(977,vm_read32(0x31064)) ||
            invoke(977,vm_read32(0x31064))!=(u32)CELL_ESRCH) return 38;
        // 984: sixteen generator bytes, never a short or unbacked output.
        memset(vm_base+0x31068,0,40);
        if (invoke(984,0x31068,15)!=(u32)CELL_EINVAL || invoke(984,0,16)!=(u32)CELL_EFAULT || vm_read64(0x31068) ||
            invoke(984,0x31068,16) || invoke(984,0x31078,32) || !memcmp(vm_base+0x31068,vm_base+0x31078,16) ||
            vm_read64(0x31088)) return 40;
        if (!second || second == first || invoke(517, UINT32_MAX) != (u32)CELL_ESRCH ||
            invoke(129, queue, 0) || sys_event_queue_generation(queue) ||
            invoke(516, queue, 0x31050) != (u32)CELL_ESRCH ||
            invoke(128, 0x31000, 0x31010, 0, 32)) return 5;
        if (vm_read32(0x31000) != queue || sys_event_queue_generation(queue) == epoch ||
            invoke(517, first) || invoke(517, first) != (u32)CELL_ESRCH ||
            invoke(517, second) || invoke(129, queue, 0)) return 6;
        vm_shutdown(); puts("Config sessions: queue identities, bounds, owned listeners, no fabricated events, close and queue replacement verified");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "prx_malloc")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        ppu_context c{}; c.gpr[1] = 0x3FF00;
        call(c, "_sys_malloc", 0xE90); const u32 first = (u32)c.gpr[3];
        call(c, "_sys_malloc", 31); const u32 second = (u32)c.gpr[3];
        if (!first || !second || first == second || (first & 15) || (second & 15) ||
            !ps3_native_guest_range_backed(first, 0xE90) || !ps3_native_guest_range_backed(second, 31)) return 2;
        vm_write8(first, 0x31); vm_write8(first + 0xE8F, 0x73);
        vm_write8(second, 0x22); vm_write8(second + 30, 0x44);
        call(c, "_sys_malloc", UINT32_MAX);
        if (c.gpr[3] || vm_read8(first) != 0x31 || vm_read8(first + 0xE8F) != 0x73 ||
            vm_read8(second) != 0x22 || vm_read8(second + 30) != 0x44) return 3;
        vm_shutdown(); puts("PRX malloc returns distinct aligned guest allocations and preserves them after exhaustion");
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "sm_params")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context ctx{};
        auto query = [&](u64 a = 0x31008, u64 b = 0x31028, u64 c = 0x31048, u64 d = 0x31068) {
            ctx.gpr[11] = 380; ctx.gpr[3] = a; ctx.gpr[4] = b; ctx.gpr[5] = c; ctx.gpr[6] = d;
            lv2_syscall(&ctx); return (u32)ctx.gpr[3];
        };
        uint8_t control[32] = {};
        if (!ppu_process_set_control(control, sizeof control) || query(UINT64_MAX) != 0x80010003u) return 2;
        control[0] = 0x40;
        if (!ppu_process_set_control(control, sizeof control)) return 3;
        const auto session = ps3_native_sm_begin();
        if (!session) return 4;
        auto enable_events = [&] {
            ctx.gpr[11] = 382; ctx.gpr[3] = UINT64_MAX;
            lv2_syscall(&ctx); return ctx.gpr[3];
        };
        control[0] = 0x20;
        if (!ppu_process_set_control(control, sizeof control) || enable_events() ||
            ps3_native_sm_events_enabled(session)) return 18;
        control[0] = 0x40;
        if (!ppu_process_set_control(control, sizeof control) || enable_events() != 1 ||
            enable_events() != 1 || !ps3_native_sm_events_enabled(session) ||
            ps3_native_sm_events_enabled(session - 1)) return 19;
        if (argc == 3 && !strcmp(argv[2], "experimental")) {
            if (query() || vm_read64(0x31008) || vm_read64(0x31028) ||
                vm_read64(0x31048) != 0x200 || vm_read64(0x31068) != 7) return 17;
            puts("Explicit experimental SM boot: four original u64 outputs retain reference values"); return 0;
        }
        if (argc == 3 && !strcmp(argv[2], "pending")) { query(); return 5; }
        uint8_t packet[32] = {1,16,0,0,0,0,0,16,0,11};
        packet[16] = 2;
        packet[17] = 0x12; packet[18] = 0x34;
        const uint8_t words[] = {0x89,0xAB,0xCD,0xEF,1,0x23,0x45,0x67,0x89,0xAB,0xCD,0xEF};
        memcpy(packet + 20, words, sizeof words);
        if (ps3_native_sm_receive_boot(session - 1, packet, 32) ||
            ps3_native_sm_receive_boot(session, packet, 31) || !ps3_native_sm_receive_boot(session, packet, 32)) return 6;
        for (const unsigned byte : {16u, 19u}) {
            const auto saved = packet[byte];
            packet[byte] = 1;
            packet[17] = 0xFF;
            if (ps3_native_sm_receive_boot(session, packet, 32) || query() || vm_read64(0x31008) != 0x12) return 16;
            packet[byte] = saved; packet[17] = 0x12;
        }
        packet[9] = 12;
        if (ps3_native_sm_receive_boot(session, packet, 32)) return 7;
        packet[9] = 11;
        memset(vm_base + 0x31000, 0xA5, 0x80);
        if (query() || vm_read64(0x31008) != 0x12 || vm_read64(0x31028) != 0x34 ||
            vm_read64(0x31048) != UINT64_C(0x89ABCDEF) || vm_read64(0x31068) != UINT64_C(0x0123456789ABCDEF)) return 8;
        for (u32 base : {0x31000u, 0x31020u, 0x31040u, 0x31060u})
            if (vm_read64(base) != UINT64_C(0xA5A5A5A5A5A5A5A5) || vm_read64(base + 16) != UINT64_C(0xA5A5A5A5A5A5A5A5)) return 9;
        memset(vm_base + 0x31000, 0xA5, 0x80);
        if (query(0x31008, 0x31028, 0x31048, UINT64_MAX) != (u32)CELL_EFAULT ||
            vm_read64(0x31008) != 0x12 || vm_read64(0x31028) != 0x34 ||
            vm_read64(0x31048) != UINT64_C(0xA5A5A5A5A5A5A5A5)) return 10;
        if (query(0x31008, 0x31028, UINT64_MAX, 0x31068) != (u32)CELL_EFAULT ||
            vm_read64(0x31068) != UINT64_C(0x0123456789ABCDEF)) return 14;
        packet[17] = 0x56;
        if (!ps3_native_sm_receive_boot(session, packet, 32) || query() || vm_read64(0x31008) != 0x56) return 15;
        const auto next = ps3_native_sm_begin();
        if (!next || next == session || ps3_native_sm_receive_boot(session, packet, 32)) return 11;
        if (ps3_native_sm_events_enabled(next) || ps3_native_sm_events_enabled(session)) return 20;
        if (argc == 3 && !strcmp(argv[2], "reset")) { query(); return 12; }
        if (!ps3_native_sm_receive_boot(next, packet, 32) || query()) return 13;
        vm_shutdown(); puts("Synthetic SM packet mapping: four coherent u64s, permissions, write order, session reset and stale ingress"); return 0;
    }
    if(argc==2 && (!strcmp(argv[1],"rwlock_queue") || !strcmp(argv[1],"rwlock_queue_priority"))) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        const u32 protocol=!strcmp(argv[1],"rwlock_queue_priority") ? 2 : 1;
        for(unsigned i=0;i<7;++i) {
            g_ppu_threads[i].state=PPU_THREAD_STATE_RUNNING;g_ppu_threads[i].ctx.thread_id=i+1;
            g_ppu_threads[i].priority=i==2 ? 100 : 1000;g_ppu_threads[i].blocked=0;
        }
        auto call=[&](ppu_context& c,u32 number,u64 id,u64 timeout=0) {
            c.gpr[11]=number;c.gpr[3]=id;c.gpr[4]=timeout;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        auto pending=[&](unsigned tid) {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while(!__atomic_load_n(&g_ppu_threads[tid-1].blocked,__ATOMIC_SEQ_CST)) {
                if(std::chrono::steady_clock::now()>deadline) std::abort();std::this_thread::yield();
            }
        };
        ppu_context owner{};owner.thread_id=1;
        memset(vm_base+0x31000,0,32);vm_write32(0x31000,protocol);vm_write32(0x31004,0x200);
        vm_write64(0x31018,UINT64_C(0x4F776E52574C6F63));
        vm_write32(0x31100,0xA5A5A5A5);vm_write32(0x31108,0xA5A5A5A5);
        if(call(owner,120,0x31104,0x31000)) return 2;
        const u32 id=vm_read32(0x31104);
        if(vm_read32(0x31100)!=0xA5A5A5A5 || vm_read32(0x31108)!=0xA5A5A5A5 ||
           memcmp(g_sys_rwlocks[id-1].name,"OwnRWLoc",8) || call(owner,125,id) ||
           call(owner,125,id)!=(u32)CELL_EDEADLK || call(owner,148,id)!=(u32)CELL_EDEADLK ||
           call(owner,123,id)!=(u32)CELL_EBUSY || call(owner,124,id)!=(u32)CELL_EPERM) return 3;
        lv2_syscall_table again{};sys_rwlock_init(&again);
        ppu_context foreign{};foreign.thread_id=7;
        if(call(foreign,127,id)!=(u32)CELL_EPERM || call(owner,121,id)!=(u32)CELL_EBUSY) return 4;
        std::atomic<unsigned> writers_done{0},readers_ready{0};unsigned order[3]{};std::thread writers[3],readers[2];
        for(unsigned i=0;i<3;++i) {
            writers[i]=std::thread([&,i] {
                ppu_context c{};c.thread_id=i+2;if(call(c,125,id)) std::abort();
                order[writers_done.fetch_add(1)]=i;if(call(c,127,id)) std::abort();
            });pending(i+2);
        }
        for(unsigned i=0;i<2;++i) {
            readers[i]=std::thread([&,i] {
                ppu_context c{};c.thread_id=i+5;if(call(c,122,id) || writers_done.load()!=3) std::abort();
                readers_ready.fetch_add(1);
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
                while(readers_ready.load()!=2) {if(std::chrono::steady_clock::now()>deadline) std::abort();std::this_thread::yield();}
                if(call(c,124,id)) std::abort();
            });pending(i+5);
        }
        if(call(owner,121,id)!=(u32)CELL_EBUSY || call(owner,127,id)) std::abort();
        for(auto& thread:writers) thread.join();for(auto& thread:readers) thread.join();
        if(order[0]!=(protocol==1 ? 0u : 1u) || order[1]!=(protocol==1 ? 1u : 0u) || order[2]!=2 || readers_ready!=2) return 5;
        if(call(owner,122,id)) return 6;
        g_ppu_threads[1].blocked=0;g_ppu_threads[2].blocked=0;std::atomic<u32> timed{0};std::atomic<bool> joined_reader{false};
        std::thread timeout([&] {ppu_context c{};c.thread_id=2;timed=call(c,125,id,1000000);});pending(2);
        std::thread reader([&] {ppu_context c{};c.thread_id=3;if(call(c,122,id)) std::abort();joined_reader=true;if(call(c,124,id)) std::abort();});pending(3);
        if(call(owner,123,id)!=(u32)CELL_EBUSY || call(owner,148,id)!=(u32)CELL_EBUSY || call(owner,121,id)!=(u32)CELL_EBUSY) std::abort();
        timeout.join();reader.join();
        if(timed!=(u32)CELL_ETIMEDOUT || !joined_reader || call(owner,124,id) || call(owner,125,id) ||
           call(owner,127,id) || call(owner,121,id) || call(owner,122,id)!=(u32)CELL_ESRCH) return 7;
        puts("RW locks: FIFO/guest priority, writer preference, reader batch, timed writer removal, ownership and retained lifecycle verified");return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "mutex_named")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context ctx{}; ctx.thread_id = 17;
        auto invoke = [&](u32 number, u64 a, u64 b = 0) {
            ctx.gpr[11] = number; ctx.gpr[3] = a; ctx.gpr[4] = b; lv2_syscall(&ctx); return (u32)ctx.gpr[3];
        };
        vm_write32(0x31000, 2); vm_write32(0x31004, 0x20);
        vm_write32(0x31008, 0x100); vm_write32(0x3100C, 0x2000);
        vm_write64(0x31010, UINT64_C(0x8123456789ABCDEF)); vm_write32(0x31018, 1);
        vm_write32(0x31100, 0xA5A5A5A5); vm_write32(0x31108, 0xA5A5A5A5);
        vm_write32(0x31018,2);vm_write32(0x31104,0xA5A5A5A5);
        if (invoke(100,0x31104,0x31000)!=(u32)CELL_ESRCH || vm_read32(0x31104)!=0xA5A5A5A5) return 7;
        vm_write32(0x31018,1);
        if (invoke(100, 0x31104, 0x31000)) return 2;
        const u32 id = vm_read32(0x31104);
        if (argc==3) {
            vm_write32(0x31018,2);
            if(invoke(100,0x31104,0x31000)) return 8;
            const u32 alias=vm_read32(0x31104);
            if(invoke(100,0x31104,0x31000)) return 9;
            const u32 other=vm_read32(0x31104);
            if(alias==id || other==alias || invoke(103,id) || invoke(102,alias)!=(u32)CELL_EDEADLK ||
                invoke(101,id)!=(u32)CELL_EBUSY || invoke(104,alias)) return 10;
            vm_write32(0x31300,0x200);vm_write32(0x31304,0);vm_write64(0x31308,0);
            ctx.gpr[5]=0x31300;
            if(invoke(105,0x31110,alias)) return 11;
            const u32 condition=vm_read32(0x31110);
            if(invoke(101,id) || invoke(103,id)!=(u32)CELL_ESRCH || invoke(103,alias)) return 12;
            g_ppu_threads[16].state=PPU_THREAD_STATE_RUNNING;g_ppu_threads[16].ctx.thread_id=17;g_ppu_threads[16].priority=1000;
            g_ppu_threads[17].state=PPU_THREAD_STATE_RUNNING;g_ppu_threads[17].ctx.thread_id=18;g_ppu_threads[17].priority=1000;
            std::thread signal([&] {
                ppu_context c{};c.thread_id=18;
                const auto raw=[&](u32 number,u32 handle) {c.gpr[11]=number;c.gpr[3]=handle;c.gpr[4]=0;lv2_syscall(&c);return (u32)c.gpr[3];};
                if(raw(102,other) || raw(108,condition) || raw(104,other)) std::abort();
            });
            if(invoke(107,condition,0)) std::abort();signal.join();
            if(g_sys_mutexes[id-1].owner_tid!=17 || invoke(104,other) || invoke(101,alias) ||
                invoke(103,alias)!=(u32)CELL_ESRCH || invoke(101,other)!=(u32)CELL_EPERM ||
                invoke(106,condition) || invoke(101,other) || invoke(101,other)!=(u32)CELL_ESRCH) return 13;
            vm_write32(0x31018,1);
            if(invoke(100,0x31104,0x31000) || invoke(101,vm_read32(0x31104))) return 14;
            vm_shutdown();puts("Named mutex imports: distinct handles share one object, owner/condition lifetime, stale imports and final namespace release verified");return 0;
        }
        vm_write32(0x31104, 0xA5A5A5A5);
        if (invoke(100, 0x31104, 0x31000) != (u32)CELL_EEXIST || vm_read32(0x31104) != 0xA5A5A5A5 ||
            vm_read32(0x31100) != 0xA5A5A5A5 || vm_read32(0x31108) != 0xA5A5A5A5) return 3;
        if (invoke(103, id) || invoke(101, id) != (u32)CELL_EBUSY || invoke(104, id) || invoke(101, id)) return 4;
        if (invoke(100, 0x31104, 0x31000) || invoke(101, vm_read32(0x31104))) return 5;
        vm_write64(0x31010, 0);
        if (invoke(100, 0x31104, 0x31000) != (u32)CELL_EINVAL) return 6;
        vm_shutdown(); puts("Exclusive named mutex preserves key uniqueness, real locking and destruction"); return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "process_debug")) {
        lv2_init_syscalls(); ppu_context ctx{};
        ctx.gpr[11] = 1; lv2_syscall(&ctx); const u32 pid = (u32)ctx.gpr[3];
        const auto privilege = [&]() {
            ctx.gpr[11] = 512; ctx.gpr[3] = pid; ctx.gpr[4] = UINT64_MAX;
            lv2_syscall(&ctx); return (u32)ctx.gpr[3];
        };
        auto cleanup = [&](u64 mode, u64 reserved = 0) {
            ctx.gpr[11] = 988; ctx.gpr[3] = mode; ctx.gpr[4] = reserved;
            lv2_syscall(&ctx); return (u32)ctx.gpr[3];
        };
        for (u32 mode : {0u, 3u, 15u, 17u, UINT32_MAX})
            if (cleanup(mode) != (u32)CELL_EINVAL) return 1;
        if (cleanup(1, 1) != (u32)CELL_EINVAL) return 2;
        uint8_t control[32] = {};
        if (ppu_process_set_control(control, 31) || ppu_process_set_control(nullptr, 32) ||
            !ppu_process_set_control(control, 32) || cleanup(1) != (u32)CELL_EINVAL || privilege()) return 3;
        for (unsigned flags = 0; flags < 256; ++flags) {
            control[0] = 0x1F;
            control[31] = (u8)flags;
            if (!ppu_process_set_control(control, 32)) return 9;
            ctx.gpr[11] = 871; ctx.gpr[3] = 1; ctx.gpr[4] = ctx.gpr[5] = UINT64_MAX;
            lv2_syscall(&ctx);
            if ((u32)ctx.gpr[3] != (u32)CELL_ENOSYS) return 10;
        }
        control[0] = 0x40;
        if (!ppu_process_set_control(control, 32) || privilege() != 1) return 4;
        for (u32 mode : {1u, 2u, 4u, 8u, 16u}) if (cleanup(mode)) return 5;
        if (cleanup(UINT64_C(0x100000001), UINT64_C(0x100000000))) return 6;
        control[0] = 0x3F; memset(control + 1, 0xFF, 31);
        if (!ppu_process_set_control(control, 32) || cleanup(1) != (u32)CELL_EINVAL || privilege()) return 7;
        if (!ppu_process_set_control(nullptr, 0)) return 8;
        puts("Process debug cleanup validates modes, original control attributes and empty object state");
        return 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "process_authority") || !strcmp(argv[1], "authority_normalize"))) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        u8 control[32]{};
        if (!strcmp(argv[1], "authority_normalize")) control[0]=0x80;
        if (!ppu_process_set_control(control, 32)) return 2;
        ppu_process_set_authority(0x1122334455667788ull);
        lv2_init_syscalls(); ppu_context c{};
        vm_write64(0x31000, UINT64_MAX); vm_write64(0x31008, UINT64_MAX);
        c.gpr[11]=871; c.gpr[3]=2; c.gpr[4]=0x31000; c.gpr[5]=UINT64_MAX;
        lv2_syscall(&c);
        if (c.gpr[3] || vm_read64(0x31000)!=0x1122334455667788ull || vm_read64(0x31008)!=UINT64_MAX) return 3;
        c.gpr[11]=871; c.gpr[3]=2; c.gpr[4]=UINT64_MAX;
        lv2_syscall(&c);
        if (c.gpr[3] || vm_read64(0x31000)!=0x1122334455667788ull) return 4;
        c.gpr[11]=871; c.gpr[3]=3; lv2_syscall(&c);
        if ((u32)c.gpr[3]!=(u32)CELL_ENOSYS) return 5;
        puts("Original SELF authority query: exact endian bytes, bounds, ignored copy-out error and denied debug query verified"); return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "process_debug_unbound")) {
        lv2_init_syscalls(); ppu_context ctx{};
        ctx.gpr[11] = 988; ctx.gpr[3] = 1; lv2_syscall(&ctx); return 1;
    }
    if (argc == 2 && !strncmp(argv[1], "process_io_", 11)) {
        lv2_init_syscalls(); ppu_context ctx{}; ctx.gpr[11] = 1; lv2_syscall(&ctx);
        if (!strcmp(argv[1], "process_io_other")) {
            u8 control[32]{}; ppu_process_set_control(control, 32); ++ctx.gpr[3];
        }
        ctx.gpr[11] = 512; lv2_syscall(&ctx); return 1;
    }
    if (argc == 3 && !strcmp(argv[1], "appliance")) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();uint8_t control[32]{};control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 2;
        memset(guest_process_base()+0x31000,0xA5,32);
        const bool secondary=strstr(argv[2],"secondary")!=nullptr;
        if (secondary) {
            const auto process=guest_process_create();
            if (!process || !guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000)) return 3;
        }
        memset(guest_process_base()+0x31000,0xA5,32);ppu_context ctx{};
        auto query=[&](u64 package,u64 output) {
            ctx.gpr[11]=867;ctx.gpr[3]=package;ctx.gpr[4]=output;lv2_syscall(&ctx);return ctx.gpr[3];
        };
        if(!strncmp(argv[2],"virtual",7)) {
            if(!ps3_native_sm_begin() || !ppu_process_set_control(control,sizeof control))return 20;
            if(!strcmp(argv[2],"virtual_type")) {query(0x19002,0x31008);return 21;}
            control[0]=0x3F;memset(control+1,0xFF,7);
            if(!ppu_process_set_control(control,sizeof control) ||
               query(0x19004,0x31008)!=u64(int64_t(int32_t(CELL_ENOSYS))))return 23;
            memset(control,0,sizeof control);control[0]=0x40;
            if(!ppu_process_set_control(control,sizeof control))return 24;
            if(query(0x100019004,0x31008)!=u64(int64_t(int32_t(0x8001051D))))return 25;
            for(u64 address:{u64(0),u64(0x100031008),u64(0x3FFFC),UINT64_MAX})
                if(query(0x19004,address)!=u64(int64_t(int32_t(0x80010509))))return 26;
            for(unsigned i=0;i<32;++i)if(vm_read8(0x31000+i)!=0xA5)return 27;
            if(query(0x19004,0x31008) || vm_read64(0x31008)!=0x0001008F00130006ull)return 28;
            for(unsigned i=0;i<32;++i)if((i<8 || i>=16) && vm_read8(0x31000+i)!=0xA5)return 29;
            // The virtual console holds no identity; the output stays untouched.
            for(u64 package:{u64(0x19003),u64(0x19005)})
                if(query(package,0x31010)!=u64(int64_t(int32_t(0x8001050F))) || vm_read64(0x31010)!=0xA5A5A5A5A5A5A5A5ull)return 22;
            ctx.gpr[11]=872;ctx.gpr[3]=0x31010;lv2_syscall(&ctx);
            if((u32)ctx.gpr[3]!=0x8001000Cu || vm_read64(0x31010)!=0xA5A5A5A5A5A5A5A5ull)return 37;
            if(secondary) {
                const auto child=guest_process_current();
                if(!guest_process_bind(0))return 30;
                for(unsigned i=0;i<32;++i)if(vm_read8(0x31000+i)!=0xA5)return 31;
                if(query(0x19004,0x31008) || vm_read64(0x31008)!=0x0001008F00130006ull ||
                   !guest_process_destroy(child))return 32;
            }
#ifdef _WIN32
            _putenv_s("PS3_APPLIANCE_PROFILE","");
#else
            unsetenv("PS3_APPLIANCE_PROFILE");
#endif
            uint8_t value[8]{};
            if(!ps3_native_sm_pscode(value) || query(0x19004,0x31008) || !ps3_native_sm_begin())return 33;
            memset(value,0xA5,sizeof value);
            if(ps3_native_sm_pscode(value))return 34;
            for(auto byte:value)if(byte!=0xA5)return 35;
            if(!strcmp(argv[2],"virtual_reset")) {query(0x19004,0x31008);return 36;}
            puts("Virtual appliance: shared immutable session class, permission ordering, complete copyout, bounds, isolated memory and reset");return 0;
        }
        if (strstr(argv[2],"unbound")) {
            ppu_process_set_control(nullptr,0);query(0,UINT64_MAX);return 4;
        }
        if (!strncmp(argv[2],"query",5)) {
            if (!ppu_process_set_control(control,sizeof control)) return 5;
            query(0x19004,strstr(argv[2],"null") ? 0 : 0x31008);return 6;
        }
        if (strncmp(argv[2],"errors",6)) return 7;
        control[0]=0x3F;memset(control+1,0xFF,7);
        if (!ppu_process_set_control(control,sizeof control)) return 8;
        for (u64 package:{u64(0),u64(0x19004),UINT64_MAX})
            for (u64 output:{u64(0),u64(0x31008),UINT64_MAX})
                if (query(package,output)!=u64(int64_t(int32_t(CELL_ENOSYS)))) return 9;
        memset(control,0,sizeof control);control[0]=0x40;
        if (!ppu_process_set_control(control,sizeof control)) return 10;
        for (u64 package:{u64(0),u64(0x19001),u64(0x19007),u64(0x100019004),UINT64_MAX})
            for (u64 output:{u64(0),u64(0x31008),UINT64_MAX})
                if (query(package,output)!=u64(int64_t(int32_t(0x8001051Du)))) return 11;
        for (unsigned i=0;i<32;++i) if (vm_read8(0x31000+i)!=0xA5) return 12;
        if (secondary && (!guest_process_bind(0) || query(0,0)!=u64(int64_t(int32_t(0x8001051Du))))) return 13;
        puts("AIM argument errors: control threshold, ordering, full-width package, untouched output and process isolation");return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "access_", 7)) {
        lv2_init_syscalls(); ppu_context ctx{};
        uint8_t control[32]{};
        if (!strcmp(argv[1], "access_elevated")) control[0] = 0x20;
        if (!strcmp(argv[1], "access_delegated")) control[27] = 8;
        if (strcmp(argv[1], "access_unbound") && !ppu_process_set_control(control, 32)) return 2;
        ctx.gpr[11] = 871; ctx.gpr[3] = !strcmp(argv[1], "access_command") ? 2 : 1;
        ctx.gpr[4] = ctx.gpr[5] = UINT64_MAX;
        lv2_syscall(&ctx); return 1;
    }
    if(argc==3 && (!strcmp(argv[1],"storage_cache_write") || !strcmp(argv[1],"storage_cache_foreign") ||
                  !strcmp(argv[1],"storage_cache_rmdir_foreign") || !strcmp(argv[1],"storage_cache_unlink_foreign") ||
                  !strcmp(argv[1],"storage_cache_rmdir_escape"))) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();u8 control[32]{};ppu_process_set_control(control,sizeof control);
        cellGame_set_title_id("TEST00001");char mounted[1055]{};
        const auto result=ps3_native_cache_mount("own-cache",mounted,sizeof mounted);
        if((result!=0 && result!=1) || strcmp(mounted,"/dev_hdd1")) return 2;
        if(!strcmp(argv[1],"storage_cache_rmdir_escape")) { ps3_native_storage_rmdir("/dev_hdd1/../other");return 43; }
        if(!strcmp(argv[1],"storage_cache_foreign") || !strcmp(argv[1],"storage_cache_rmdir_foreign") || !strcmp(argv[1],"storage_cache_unlink_foreign")) {
            const auto other=guest_process_create();if(!other || !guest_process_bind(other)) return 3;
            if(!ppu_process_set_control(control,sizeof control)) return 7;
            if(!strcmp(argv[1],"storage_cache_rmdir_foreign")) ps3_native_storage_rmdir("/dev_hdd1/own-dir");
            else if(!strcmp(argv[1],"storage_cache_unlink_foreign")) ps3_native_storage_unlink("/dev_hdd1/own-dir/cache.idx");
            else ps3_native_storage_mkdir("/dev_hdd1/foreign",0700);
            return 4;
        }
        strcpy((char*)vm_base+0x31000,"/dev_hdd1/own-dir");ppu_context ctx{};
        ctx.gpr[11]=811;ctx.gpr[3]=0x31000;ctx.gpr[4]=0700;lv2_syscall(&ctx);
        if(ctx.gpr[3]) return 5;
        ctx.gpr[3]=0x31000;lv2_syscall(&ctx);u32 mode=0;
        if((u32)ctx.gpr[3]!=(u32)CELL_EEXIST || !ps3_native_storage_directory_mode("/dev_hdd1/own-dir",&mode) || mode!=0700) return 6;
        auto invoke=[&](u32 number,u64 a=0,u64 b=0,u64 d=0,u64 e=0) {
            ctx.gpr[11]=number;ctx.gpr[3]=a;ctx.gpr[4]=b;ctx.gpr[5]=d;ctx.gpr[6]=e;ctx.gpr[7]=ctx.gpr[8]=0;
            lv2_syscall(&ctx);return (u32)ctx.gpr[3];
        };
        strcpy((char*)vm_base+0x31000,"/dev_hdd1/control-dir");
        memset(vm_base+0x31600,0xA5,0x30);
        vm_write32(0x31604,0x28);vm_write32(0x31608,0x10);vm_write32(0x3160C,0x20);
        vm_write32(0x31610,(u32)strlen((char*)vm_base+0x31000));vm_write32(0x31614,0x31000);
        vm_write32(0x3161C,0700);
        if(invoke(817,UINT64_MAX,0xE0000005,0x31604,0x28) || vm_read32(0x31624) ||
           !ps3_native_storage_directory_mode("/dev_hdd1/control-dir",&mode) || mode!=0700 ||
           vm_read32(0x31600)!=0xA5A5A5A5 || vm_read32(0x31620)!=0xA5A5A5A5 ||
           vm_read32(0x31618)!=0xA5A5A5A5 || vm_read32(0x31628)!=0xA5A5A5A5 || vm_read32(0x3162C)!=0xA5A5A5A5) return 40;
        if(invoke(817,UINT64_MAX,0xE0000005,0x31604,0x28) || vm_read32(0x31624)!=(u32)CELL_EEXIST) return 41;
        vm_write32(0x31614,0x3FFFF);vm_write32(0x31624,0xA5A5A5A5);
        if(invoke(817,UINT64_MAX,0xE0000005,0x31604,0x28)!=(u32)CELL_EFAULT ||
           vm_read32(0x31624)!=0xA5A5A5A5 || invoke(817,UINT64_MAX,0xE0000005,UINT64_MAX,0x28)!=(u32)CELL_EFAULT) return 42;
        strcpy((char*)vm_base+0x31000,"/dev_hdd1/own-dir/cache.idx");
        vm_write32(0x31200,0xA5A5A5A5);
        if(invoke(801,0x31000,0x43,0x31200,0600)!=(u32)CELL_EINVAL || vm_read32(0x31200)!=0xA5A5A5A5 ||
            invoke(801,0x31000,0x42,0x31200,0600)) return 8;
        const u32 fd=vm_read32(0x31200);memcpy(vm_base+0x31400,"cache-bytes",11);
        if(invoke(803,fd,0x31400,11,0x31208) || vm_read64(0x31208)!=11 ||
            invoke(818,fd,0,0,0x31210) || vm_read64(0x31210) ||
            invoke(802,fd,0x31500,11,0x31208) || vm_read64(0x31208)!=11 || memcmp(vm_base+0x31500,"cache-bytes",11) ||
            invoke(820,fd,UINT64_MAX) || invoke(804,fd) || invoke(820,fd)!=(u32)CELL_EBADF) return 9;
        if(invoke(801,0x31000,0x42,0x31200,0600)) return 10;
        const u32 reopened=vm_read32(0x31200);
        if(invoke(802,reopened,0x31500,11,0x31208) || vm_read64(0x31208)!=11 ||
            memcmp(vm_base+0x31500,"cache-bytes",11) || invoke(804,reopened)) return 11;
        vm_write32(0x31200,0xA5A5A5A5);
        if(invoke(801,0x31000,0xC2,0x31200,0600)!=(u32)CELL_EEXIST || vm_read32(0x31200)!=0xA5A5A5A5) return 12;
        u64 sector=0,allocation=0,logical=0;
        if(ps3_native_storage_geometry("/dev_hdd1",&sector,&allocation,&logical) || !sector || allocation<sector || logical!=sector) return 13;
        const auto reset=[&] { memset(vm_base+0x31600,0xA5,0x40); };
        reset();
        if(invoke(822,0x31000,0x31608,0x31618,0x31628) || vm_read64(0x31608)!=sector ||
            vm_read64(0x31618)!=allocation || vm_read64(0x31628)!=logical) return 14;
        for(unsigned i=0;i<0x40;++i) if((i<8 || (i>=16 && i<24) || (i>=32 && i<40) || i>=48) && vm_read8(0x31600+i)!=0xA5) return 15;
        reset();
        if(invoke(822,0x31000,0x31608,0,0x31628)!=(u32)CELL_EFAULT || vm_read64(0x31608)!=sector ||
            vm_read64(0x31618)!=UINT64_C(0xA5A5A5A5A5A5A5A5) || vm_read64(0x31628)!=UINT64_C(0xA5A5A5A5A5A5A5A5)) return 16;
        reset();
        if(invoke(822,0x31000,0x31608,0x31618,0)!=(u32)CELL_EFAULT || vm_read64(0x31608)!=UINT64_C(0xA5A5A5A5A5A5A5A5)) return 17;
        if(invoke(822,0x31000,0x31608,0x31618,0x40000)!=(u32)CELL_EFAULT || vm_read64(0x31608)!=sector || vm_read64(0x31618)!=allocation) return 18;
        reset();
        if(invoke(822,UINT64_MAX,0x31608,0x31618,0x31628)!=(u32)CELL_EFAULT || vm_read64(0x31608)!=UINT64_C(0xA5A5A5A5A5A5A5A5)) return 19;
        if(invoke(808,0x31000,0x31700) || vm_read64(0x31700+44)!=allocation) return 20;
        u32 free_unit=0;u64 free_blocks=0;
        if(ps3_native_storage_free_size("/dev_hdd1",&free_unit,&free_blocks) || free_unit!=allocation) return 21;
        strcpy((char*)vm_base+0x31000,"/dev_hdd1");reset();
        if(invoke(840,0x31000,0x31608,0x31618) || !vm_read64(0x31608) || vm_read64(0x31618)>vm_read64(0x31608) ||
            vm_read64(0x31608)%allocation || vm_read64(0x31618)%allocation) return 22;
        const u64 capacity=vm_read64(0x31608);reset();
        if(invoke(840,0x31000,0x31608,0x40000)!=(u32)CELL_EFAULT || vm_read64(0x31608)!=capacity ||
            vm_read64(0x31618)!=UINT64_C(0xA5A5A5A5A5A5A5A5)) return 23;
        reset();vm_write64(0x32000,0x1122334455667788);
        if(invoke(841,0x31608) || !vm_read64(0x31608) || vm_read64(0x31608)>5 || invoke(841,0)!=(u32)CELL_EFAULT ||
            invoke(841,0x40000)!=(u32)CELL_EFAULT) return 78;
        const u32 volumes=(u32)vm_read64(0x31608),records=0x32000;
        if(invoke(842,0,1,0x31618)!=(u32)CELL_EFAULT || invoke(842,records,8,0)!=(u32)CELL_EFAULT ||
            invoke(842,0x3FFF0,8,0x31618)!=(u32)CELL_EFAULT || vm_read64(0x31618)!=UINT64_C(0xA5A5A5A5A5A5A5A5)) return 79;
        if(invoke(842,records,0,0x31618) || vm_read64(0x31618) || vm_read64(records)!=0x1122334455667788) return 80;
        memset(vm_base+records,0xA5,0x94*6);
        if(invoke(842,records,8,0x31618) || vm_read64(0x31618)!=volumes || vm_read8(records+0x94*volumes)!=0xA5) return 81;
        const auto* last=(const char*)vm_base+records+0x94*(volumes-1);
        if(strcmp(last,"/dev_hdd1") || strcmp(last+0x20,"CELL_FS_FAT") || strcmp(last+0x40,"CELL_FS_IOS:PATA1_HDD_DRIVE") ||
            vm_read64(records+0x94*(volumes-1)+0x80)!=UINT64_C(0x0101000000000007) || vm_read64(records+0x94*(volumes-1)+0x88)) return 82;
        memset(vm_base+records,0xA5,0x94);
        std::printf("Native capacity bytes=%llu\n",(unsigned long long)capacity);
        std::printf("Native geometry sector=%llu allocation=%llu logical=%llu\n",(unsigned long long)sector,(unsigned long long)allocation,(unsigned long long)logical);
        const auto remove_control=[&](const char* path,u32 expected,u32 opcode=0xE0000007) {
            strcpy((char*)vm_base+0x31000,path);memset(vm_base+0x31600,0xA5,0x28);
            vm_write32(0x31604,0x20);vm_write32(0x31608,0x10);vm_write32(0x3160C,0x18);
            vm_write32(0x31610,(u32)strlen(path)+1);vm_write32(0x31614,0x31000);
            if(invoke(817,UINT64_MAX,opcode,0x31604,0x20) || vm_read32(0x3161C)!=expected) return false;
            for(u32 at:{0u,0x18u,0x20u,0x24u}) if(vm_read32(0x31600+at)!=0xA5A5A5A5) return false;
            return true;
        };
        const char* empty="/dev_hdd1/remove-ação";
        if(ps3_native_storage_mkdir(empty,0700) || !remove_control(empty,0) ||
           !remove_control(empty,(u32)CELL_ENOENT) ||
           !remove_control("/dev_hdd1/own-dir",(u32)CELL_ENOTEMPTY) ||
           !remove_control("/dev_hdd1/own-dir/cache.idx",(u32)CELL_ENOTDIR) ||
           ps3_native_storage_rmdir("/dev_flash")!=(int32_t)CELL_EROFS) return 44;
        strcpy((char*)vm_base+0x31000,empty);
        if(invoke(801,0x31000,0x42,0x31200,0600)) return 46;
        const u32 removed_fd=vm_read32(0x31200);
        if(invoke(803,removed_fd,0x31400,11,0x31208) || invoke(804,removed_fd) ||
           !remove_control(empty,0,0xE0000006) || !remove_control(empty,(u32)CELL_ENOENT,0xE0000006) ||
           !remove_control("/dev_hdd1/own-dir",(u32)CELL_EISDIR,0xE0000006) ||
           ps3_native_storage_unlink("/dev_flash/own")!=(int32_t)CELL_EROFS) return 47;
        for(u32 opcode:{0xE0000007u,0xE0000006u}) {
            vm_write32(0x31614,0x3FFFF);vm_write32(0x3161C,0xA5A5A5A5);
            if(invoke(817,UINT64_MAX,opcode,0x31604,0x20)!=(u32)CELL_EFAULT ||
               vm_read32(0x3161C)!=0xA5A5A5A5 ||
               invoke(817,UINT64_MAX,opcode,UINT64_MAX,0x20)!=(u32)CELL_EFAULT) return 45;
        }
        // Exercise the interval between the FS server and its caller's
        // return checkpoint without assuming how long a host flush takes.
        strcpy((char*)vm_base+0x31000,"/dev_hdd1/own-dir/cache.idx");
        if(invoke(801,0x31000,0x42,0x31200,0600)) return 50;
        const u32 sync_fd=vm_read32(0x31200);
        int32_t priorities[]={10,20,20};
        ctx.thread_id=1;
        ppu_scheduler_begin();
        for(unsigned i=1;i<=3;++i) {
            ppu_scheduler_register(i,&priorities[i-1]);
            ppu_scheduler_start(i);
        }
        ppu_scheduler_attach(1);
        {
            PpuSchedulerService service(1);
            ctx.gpr[3]=sync_fd;
            if(ps3_native_fs_dispatch(820,&ctx)) return 51;
            std::atomic<unsigned> active{0};
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            auto peer=[&](unsigned id) {
                ppu_scheduler_attach(id);
                ppu_scheduler_checkpoint(id);
                ++active;
                while(active.load()!=2) {
                    if(std::chrono::steady_clock::now()>until) std::abort();
                    std::this_thread::yield();
                }
                ppu_scheduler_finish(id);
            };
            std::thread first(peer,2),second(peer,3);
            first.join();second.join();
        }
        if(invoke(804,sync_fd)) return 52;
        ppu_scheduler_finish(1);
        puts("Mounted utility cache: owner mkdir/rmdir/unlink, real I/O, durable sync scheduling, retained contents, measured geometry and partial-copy bounds verified");return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "fs_udf_query")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        lv2_init_syscalls();
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        const bool isolated=argc==3 && !strncmp(argv[2],"process",7);
        guest_process_id process=0;
        if(isolated) {
            memset(vm_base+0x30000,0x6D,0x10000);process=guest_process_create();
            if(!process || !guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000)) return 12;
        }
        auto* memory=guest_process_base();
        ppu_context c{};
        const bool ufs=argc==3 && (!strcmp(argv[2],"hdd0") || !strcmp(argv[2],"hdd0_missing"));
        const bool cache=argc==3 && !strcmp(argv[2],"cache");
        const bool flash=argc==3 && (!strcmp(argv[2],"flash") || !strcmp(argv[2],"process_flash"));
        const bool fat=flash || cache || (argc==3 && (!strcmp(argv[2],"flash2") || !strcmp(argv[2],"flash3")));
        const char* path = ufs ? (!strcmp(argv[2],"hdd0_missing") ? "/dev_hdd0/missing" : "/dev_hdd0/own") : flash ? "/dev_flash" : cache ? "/dev_hdd1" : fat ? (!strcmp(argv[2],"flash3") ? "/dev_flash3/own" : "/dev_flash2/own") :
            argc == 3 && !strcmp(argv[2], "mount") ? "/dev_usb000/own" : "/dev_bdvd/PS3_GAME/own";
        memcpy(memory + 0x31200, path, strlen(path) + 1);
        memset(memory + 0x31000, 0xA5, 0x28);
        vm_write32(0x31004, 0x20); vm_write32(0x31008, 0x10); vm_write32(0x3100C, 0x18);
        vm_write32(0x31010, (u32)strlen(path)); vm_write32(0x31014, 0x31200); vm_write32(0x31018, 0);
        auto query = [&](u64 argument) {
            c.gpr[11] = 817; c.gpr[3] = UINT64_MAX;
            c.gpr[4] = argc == 3 && (!strcmp(argv[2], "opcode") || !strcmp(argv[2], "process_opcode")) ? 0xC0000099u : 0xFFFFFFFFC0000006ull;
            c.gpr[5] = argument; c.gpr[6] = 0x20; lv2_syscall(&c); return (u32)c.gpr[3];
        };
        if (query(UINT64_MAX) != (u32)CELL_EFAULT || query(0x31004) ||
            vm_read32(0x3101C) != (ufs ? (!strcmp(argv[2],"hdd0_missing") ? (u32)CELL_ENOENT : 0u) : fat ? (u32)CELL_EINVAL : 0x80010037u) || vm_read32(0x31020) ||
            vm_read32(0x31000) != 0xA5A5A5A5 || vm_read32(0x31024) != 0xA5A5A5A5 ||
            vm_read32(0x31004) != 0x20 || vm_read32(0x31014) != 0x31200) return 2;
        vm_write32(0x31014, 0x3FFFF);
        vm_write32(0x3101C, 0xA5A5A5A5);
        if (query(0x31004) != (u32)CELL_EFAULT || vm_read32(0x3101C) != 0xA5A5A5A5) return 3;
        if(flash && !isolated) {
            // Directory-backed /dev_flash entries read as FAT entries without
            // attributes on 512-byte sectors (maintainer decision).
            memcpy(memory+0x31300,"/dev_flash/own",15);memset(memory+0x31400,0xA5,0x40);
            c.gpr[11]=808;c.gpr[3]=0x31300;c.gpr[4]=0x31400;lv2_syscall(&c);
            if(c.gpr[3] || vm_read32(0x31400)!=0100600u || vm_read32(0x31404)!=UINT32_MAX || vm_read32(0x31408)!=UINT32_MAX ||
               vm_read64(0x31424)!=5 || vm_read64(0x3142C)!=512 || vm_read32(0x31434)!=0xA5A5A5A5u) return 20;
        }
        if(ufs) {
            c.gpr[11]=808;c.gpr[3]=0x31200;c.gpr[4]=0x31400;lv2_syscall(&c);
            const u32 status=(u32)c.gpr[3];
            memset(vm_base+0x31080,0xA5,0x58);
            vm_write32(0x31084,0x50);vm_write32(0x31088,0x10);vm_write32(0x3108C,0x18);
            vm_write32(0x31090,(u32)strlen(path));vm_write32(0x31094,0x31200);
            // The kernel copies exactly count bytes and appends its own terminator.
            vm_write8(0x31200+(u32)strlen(path),'X');
            auto stat_control=[&](u64 packet) {
                c.gpr[11]=817;c.gpr[3]=UINT64_MAX;c.gpr[4]=0xE0000001;c.gpr[5]=packet;c.gpr[6]=0x50;
                lv2_syscall(&c);return (u32)c.gpr[3];
            };
            if(stat_control(0x31084) || vm_read32(0x3109C)!=status ||
               (!status && memcmp(vm_base+0x310A0,vm_base+0x31400,52)) ||
               vm_read32(0x31080)!=0xA5A5A5A5 || vm_read32(0x310D4)!=0xA5A5A5A5 ||
               vm_read32(0x31098)!=0xA5A5A5A5 || stat_control(UINT64_MAX)!=(u32)CELL_EFAULT) return 4;
            vm_write32(0x31094,0x3FFFF);vm_write32(0x3109C,0xA5A5A5A5);
            if(stat_control(0x31084)!=(u32)CELL_EFAULT || vm_read32(0x3109C)!=0xA5A5A5A5) return 5;
            uint32_t unit=0,after_unit=0;uint64_t before=0,after=0;
            if(ps3_native_storage_free_size("/dev_hdd0",&unit,&before)) return 6;
            memset(vm_base+0x31500,0xA5,0x30);
            c.gpr[11]=817;c.gpr[3]=UINT64_MAX;c.gpr[4]=0xC0000002;c.gpr[5]=0x31504;c.gpr[6]=0x28;
            lv2_syscall(&c);
            if(c.gpr[3] || ps3_native_storage_free_size("/dev_hdd0",&after_unit,&after) || unit!=after_unit || vm_read32(0x31520)!=unit) return 7;
            const auto available=vm_read64(0x31524),low=before<after ? before : after,high=before>after ? before : after;
            if((available<low && low-available>16384) || (available>high && available-high>16384)) return 8;
            for(u32 offset=0;offset<0x20;++offset) if(memory[0x31500+offset]!=0xA5) return 9;
            if(vm_read32(0x3152C)!=0xA5A5A5A5) return 10;
            c.gpr[11]=817;c.gpr[3]=UINT64_MAX;c.gpr[4]=0xC0000002;c.gpr[5]=UINT64_MAX;c.gpr[6]=0x28;
            lv2_syscall(&c);if((u32)c.gpr[3]!=(u32)CELL_EFAULT) return 11;
        }
        if(isolated) {
            if(!guest_process_bind(0) || !guest_process_destroy(process)) return 13;
            for(unsigned i=0;i<0x10000;++i) if(vm_base[0x30000+i]!=0x6D) return 14;
        }
        vm_shutdown(); puts("Original filesystem control result, endian layout, pointer bounds and untouched fields verified");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "sysutil_clients")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        ppu_context c{}; c.gpr[1] = 0x3FF00;
        auto invoke = [&](u32 nid, u64 service, u64 opd = 0) {
            c.gpr[3] = service; c.gpr[4] = opd; ps3_hle_call(nid, &c); return (u32)c.gpr[3];
        };
        constexpr u32 reg = 0x886D0747, unreg = 0x40C7538E;
        for (u32 i = 0; i < 32; ++i) if (invoke(reg, 0x100 + i, 0x31100 + i * 8)) return 2;
        if (invoke(reg, 0x200, 0x31300) != 0x8002B004 ||
            invoke(unreg, 0xFFFF) != 0x8002B005 || invoke(unreg, 0x108) ||
            invoke(reg, 0x100000101ull, 0x31300) || invoke(unreg, 0x101) ||
            invoke(unreg, 0x101) || invoke(unreg, 0x101) != 0x8002B005) return 3;
        for (u32 i = 0; i < 32; ++i) if (i != 1 && i != 8 && invoke(unreg, 0x100 + i)) return 4;
        for (u32 i = 0; i < 32; ++i) if (invoke(reg, i + 1, 0)) return 5;
        if (invoke(reg, 99) != 0x8002B004) return 6;
        for (u32 i = 0; i < 32; ++i) if (invoke(unreg, i + 1)) return 7;
        vm_shutdown(); puts("Verified sysutil local client callback capacity, duplicates, first-match removal, signed errors and slot reuse");
        return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "semaphore_post", 14)) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context c{};
        const bool isolated=!strcmp(argv[1],"semaphore_post_process");
        const auto process=isolated ? guest_process_create() : 0;
        if(isolated) {
            vm_write32(0x31040,0xDEADBEEF);
            if(!process || !guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000)) return 12;
        }
        auto call = [&](u32 number, u64 a, u64 b = 0, u64 d = 0, u64 e = 0) {
            c.gpr[11] = number; c.gpr[3] = a; c.gpr[4] = b; c.gpr[5] = d; c.gpr[6] = e;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        const bool fifo = !strcmp(argv[1], "semaphore_post_fifo");
        vm_write32(0x31000, fifo ? 1 : 2); vm_write32(0x31004, 0x200);
        vm_write64(0x31018,0x4F776E53656D2121ull);
        if(isolated && call(90,UINT64_C(0x100031040),0x31000,0,1)!=(u32)CELL_EFAULT) return 13;
        if (call(90, 0x31040, 0x31000, 0, INT32_MAX)) return 2;
        const u32 id = vm_read32(0x31040);
        if(memcmp(g_sys_semaphores[id-1].name,"OwnSem!!",8)) return 14;
        if(isolated) {
            lv2_syscall_table repeated{};sys_semaphore_init(&repeated);
            if(!guest_process_bind(0) || vm_read32(0x31040)!=0xDEADBEEF ||
               call(91,id)!=(u32)CELL_ESRCH || call(94,id,1)!=(u32)CELL_ESRCH ||
               guest_process_destroy(process) || !guest_process_bind(process)) return 15;
            if(call(114,id,UINT64_C(0x100031044))!=(u32)CELL_EFAULT ||
               call(114,id,0x40000)!=(u32)CELL_EFAULT || call(114,id,0x31044) || vm_read32(0x31044)) return 16;
        }
        if (call(94, id, 0) != (u32)CELL_EINVAL || call(94, id, UINT64_MAX) != (u32)CELL_EINVAL ||
            call(94, id + 1, 0) != (u32)CELL_ESRCH || call(94, id, INT32_MAX) ||
            call(94, id, 1) != (u32)CELL_EBUSY) return 3;
        c.gpr[3] = id; c.gpr[4] = 0x31044;
        if (sys_semaphore_get_value(&c) || vm_read32(0x31044) != INT32_MAX) return 4;
        c.gpr[3] = id; c.gpr[4] = 0;
        if (sys_semaphore_wait(&c) || call(94, id, 0x100000001ull)) return 5;
        if (call(91, id) || call(94, id, 1) != (u32)CELL_ESRCH) return 6;
        if (strcmp(argv[1], "semaphore_post")) {
            if (call(90, 0x31040, 0x31000, 0, 1)) return 7;
            const u32 pending = vm_read32(0x31040);
            auto& sem = g_sys_semaphores[pending - 1];
            g_ppu_threads[1].state = PPU_THREAD_STATE_RUNNING;
            g_ppu_threads[1].ctx.thread_id = 2; g_ppu_threads[1].priority = 100;
            std::thread waiter([&] {
                if(isolated && !guest_process_bind(process)) std::abort();
                ppu_context wait{};
                wait.thread_id = !strcmp(argv[1], "semaphore_post_identity") ? 0 :
                    !strcmp(argv[1], "semaphore_post_priority") ? 0x12345 : 2;
                wait.gpr[3] = pending;
                if (sys_semaphore_wait(&wait)) std::abort();
            });
            bool registered = false;
            for (unsigned i = 0; i < 2000 && !registered; ++i) {
                registered = __atomic_load_n(&sem.waiters, __ATOMIC_SEQ_CST) != 0;
                if (!registered) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if (!registered) std::abort();
            if (call(91, pending) != (u32)CELL_EBUSY || call(93, pending) != (u32)CELL_EBUSY ||
                call(94, pending, 1)) std::abort();
            waiter.join();
            if (__atomic_load_n(&sem.waiters, __ATOMIC_SEQ_CST) || call(93, pending) != (u32)CELL_EBUSY) return 8;
            c.thread_id = 1;
            for (const unsigned usec : {30u, 500u, 1000u, 1001u}) {
                const auto before = std::chrono::steady_clock::now();
                if (call(92, pending, usec) != (u32)CELL_ETIMEDOUT ||
                    std::chrono::steady_clock::now() - before < std::chrono::microseconds(usec) ||
                    __atomic_load_n(&sem.waiters, __ATOMIC_SEQ_CST) || call(94, pending, 1) ||
                    call(93, pending)) return 9;
            }
            // A grant racing a short deadline must be consumed exactly once.
            std::thread grant([&] {
                if (isolated && !guest_process_bind(process)) std::abort();
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (!__atomic_load_n(&sem.waiters, __ATOMIC_SEQ_CST)) {
                    if (std::chrono::steady_clock::now() >= deadline) std::abort();
                    std::this_thread::yield();
                }
                ppu_context post{};
                post.gpr[3] = pending; post.gpr[4] = 1;
                if (sys_semaphore_post(&post)) std::abort();
            });
            c.thread_id = 2;
            const auto grant_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            for (;;) {
                const auto result = call(92, pending, 1000);
                if (!result) break;
                if (result != (u32)CELL_ETIMEDOUT || std::chrono::steady_clock::now() >= grant_deadline) std::abort();
            }
            c.thread_id = 1;
            grant.join();
            if (__atomic_load_n(&sem.waiters, __ATOMIC_SEQ_CST) || call(93, pending) != (u32)CELL_EBUSY) return 17;
            for (unsigned i = 0; i < 4; ++i) {
                g_ppu_threads[i].state = PPU_THREAD_STATE_RUNNING;
                g_ppu_threads[i].ctx.thread_id = i + 1;
                g_ppu_threads[i].priority = i == 2 ? 100 : 1000;
            }
            for (unsigned round = 0; round < 2; ++round) {
                std::atomic<unsigned> completed{0}; unsigned observed[3]{};
                std::thread waiting[3];
                for (unsigned i = 0; i < 3; ++i) {
                    waiting[i] = std::thread([&, i] {
                        if(isolated && !guest_process_bind(process)) std::abort();
                        ppu_context wait{}; wait.thread_id = i + 2; wait.gpr[11] = 92; wait.gpr[3] = pending;
                        lv2_syscall(&wait); if (wait.gpr[3]) std::abort();
                        observed[completed.fetch_add(1)] = i;
                    });
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                    while (__atomic_load_n(&sem.waiters, __ATOMIC_SEQ_CST) != (int)i + 1) {
                        if (std::chrono::steady_clock::now() > deadline) std::abort();
                        std::this_thread::yield();
                    }
                }
                if (call(94, pending, 5) != (u32)CELL_EBUSY || completed.load()) std::abort();
                if (round == 0) for (unsigned i = 0; i < 3; ++i) {
                    if (call(94, pending, 1) || call(93, pending) != (u32)CELL_EBUSY) std::abort();
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                    while (completed.load() != i + 1) {
                        if (std::chrono::steady_clock::now() > deadline) std::abort();
                        std::this_thread::yield();
                    }
                } else if (call(94, pending, 4) || call(93, pending) || call(93, pending) != (u32)CELL_EBUSY) std::abort();
                for (auto& thread : waiting) thread.join();
                if (completed != 3 || (round == 0 && (observed[0] != (fifo ? 0u : 1u) ||
                    observed[1] != (fifo ? 1u : 0u) || observed[2] != 2))) return 10;
            }
            if (call(91, pending)) return 11;
        }
        if(isolated && (!guest_process_bind(0) || !guest_process_destroy(process))) return 17;
        vm_shutdown(); puts("LV2 semaphore post: real count, signed ABI, overflow, handle lifetime and rejected inputs verified");
        return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "memory_hierarchy", 16)) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls(); ppu_context c{};
        auto direct = [&](u32 number,u64 a,u64 b=0,u64 d=0,u64 e=0) -> u32 {
            c.gpr[3]=a; c.gpr[4]=b; c.gpr[5]=d; c.gpr[6]=e;
            if(guest_process_current() && !strcmp(argv[1],"memory_hierarchy_gate")) {
                c.gpr[11]=number;lv2_syscall(&c);return (u32)c.gpr[3];
            }
            switch(number) {
            case 324:return (u32)sys_memory_container_create(&c);
            case 325:return (u32)sys_memory_container_destroy(&c);
            case 343:return (u32)sys_memory_container_get_size(&c);
            case 330:return (u32)sys_mmapper_allocate_address(&c);
            case 331:return (u32)sys_mmapper_free_address(&c);
            case 332:return (u32)sys_mmapper_allocate_shared_memory(&c);
            case 334:return (u32)sys_mmapper_map_shared_memory(&c);
            case 348:return (u32)sys_memory_allocate(&c);
            case 349:return (u32)sys_memory_free(&c);
            case 350:return (u32)sys_memory_allocate_from_container(&c);
            default:return (u32)sys_memory_get_user_memory_size(&c);
            }
        };
        if (direct(352,0x31000)) return 2;
        const u32 initial=vm_read32(0x31004);
        if (getenv("PS3_MEMORY_BOOT_DIAGNOSTIC") && vm_read32(0x31000)!=240u*1024u*1024u) return 30;
        if (!strcmp(argv[1],"memory_hierarchy_resource_policy")) {
            for (unsigned i=0; i<10; ++i) if (direct(324,0x31014,0x100000)) return 24;
            direct(324,0x31014,0x100000); return 25;
        }
        if (direct(348,0x10000,0x200,0x31010) || direct(324,0x31014,0x400000)) return 3;
        const u32 root_address=vm_read32(0x31010), parent=vm_read32(0x31014);
        if (!sys_memory_range_backed(root_address,0x10000) ||
            sys_memory_range_backed(root_address,0x10001) ||
            sys_memory_range_backed(root_address,0)) return 31;
        if ((parent & 0xFFFF0000u) != 0x3F000000u) return 21;
        vm_write32(root_address,0xABCD1234);
        if (direct(352,0x31000)) return 4;
        const u32 reserved=vm_read32(0x31004);
        if (reserved != initial-0x410000) return 5;
        u32 foreign_shared=0;
        if (!strcmp(argv[1],"memory_hierarchy_foreign_shared")) {
            if (direct(332,UINT64_C(0xFFFF000000000000),0x10000,0x200,0x31018)) return 26;
            foreign_shared=vm_read32(0x31018);
        }
        const auto child=guest_process_create();
        if (!child || !guest_process_bind(child) || !guest_process_map_private(0x30000,0x10000)) return 6;
        if (!strcmp(argv[1],"memory_hierarchy_unbound")) { direct(352,0x31000); return 7; }
        if (sys_memory_bind_process(child,parent) || sys_memory_bind_process(UINT64_MAX,parent) ||
            !sys_memory_bind_process(0,parent) || sys_memory_bind_process(0,parent)) return 8;
        if (foreign_shared) {
            if(direct(334,0x40000000,foreign_shared,0x4000F)!=(u32)CELL_ESRCH ||
               sys_memory_range_backed(0x40000000,4)) return 27;
            puts("Unimported shared memory IDs rejected before mapping");return 0;
        }
        if (!strcmp(argv[1],"memory_hierarchy_reset")) { sys_memory_init(nullptr); return 9; }
        if (!strcmp(argv[1],"memory_hierarchy_live_reset")) {
            if (!guest_process_bind(0)) return 10;
            sys_memory_init(nullptr); return 11;
        }
        if(direct(330,0x10000000,0,0x10000000,UINT64_C(0x10003101C))!=(u32)CELL_EFAULT ||
           direct(330,0x10000000,0,0x10000000,0x40000)!=(u32)CELL_EFAULT ||
           direct(330,0x10000000,0,0x10000000,0x3101C)) return 19;
        const u32 virtual_address=vm_read32(0x3101C);
        if (!strcmp(argv[1],"memory_hierarchy_mapped_release")) {
            if (direct(332,UINT64_C(0xFFFF000000000000),0x10000,0x200,0x31018) ||
                direct(334,virtual_address,vm_read32(0x31018),0x4000F)) return 28;
            direct(331,virtual_address); return 29;
        }
        if (!virtual_address || guest_process_range_backed(virtual_address,0x10000) ||
            sys_memory_range_backed(virtual_address,4) || direct(331,virtual_address) ||
            direct(331,virtual_address)!=(u32)CELL_EINVAL) return 20;
        if (direct(352,0x31000) || vm_read32(0x31000)!=0x400000 || vm_read32(0x31004)!=0x400000 ||
            direct(348,0x100000,0x400,0x31010)) return 12;
        const u32 first=vm_read32(0x31010);
        if (first != root_address) return 13;
        vm_write32(first,0x76543210);
        const auto sibling=guest_process_create();
        if (!sibling || !guest_process_bind(sibling) || !guest_process_map_private(0x30000,0x10000) ||
            !sys_memory_bind_process(child,UINT32_MAX) || direct(352,0x31000) ||
            vm_read32(0x31004)!=0x300000 || direct(348,0x10000,0x200,0x31010)) return 22;
        const u32 sibling_address=vm_read32(0x31010);
        vm_write32(sibling_address,0xBADF00D);
        if (!guest_process_bind(child) || vm_read32(first)!=0x76543210 || direct(352,0x31000) ||
            vm_read32(0x31004)!=0x2F0000 || !guest_process_bind(sibling) || direct(349,sibling_address) ||
            !guest_process_bind(0) || !guest_process_destroy(sibling) || !guest_process_bind(child)) return 23;
        if (direct(324,0x31014,0x300000)) return 14;
        const u32 nested=vm_read32(0x31014);
        if (direct(352,0x31000) || vm_read32(0x31000)!=0x100000 || vm_read32(0x31004) ||
            direct(348,0x10000,0x200,0x31018)!=(u32)CELL_ENOMEM ||
            direct(325,parent)!=(u32)CELL_EBUSY || direct(349,first) ||
            direct(350,0x100000,nested,0x400,0x31010) ||
            direct(350,0x10000,nested,0x200,0x31018)) return 15;
        const u32 second=vm_read32(0x31010), other=vm_read32(0x31018);
        vm_write32(second,0x11223344);
        if (!guest_process_bind(0) || guest_process_destroy(child) ||
            vm_read32(root_address)!=0xABCD1234 ||
            direct(349,other)!=(u32)CELL_EINVAL || sys_memory_range_backed(other,4) ||
            direct(352,0x31000) || vm_read32(0x31004)!=reserved ||
            direct(325,parent)!=(u32)CELL_EBUSY) return 16;
        if (!guest_process_bind(child) || vm_read32(second)!=0x11223344 ||
            direct(325,nested)!=(u32)CELL_EBUSY || direct(349,second) || direct(349,other) ||
            direct(325,nested) || direct(352,0x31000) || vm_read32(0x31000)!=0x400000 ||
            vm_read32(0x31004)!=0x400000) return 17;
        if (!guest_process_bind(0) || !guest_process_destroy(child) || direct(325,parent) ||
            direct(349,root_address) || direct(352,0x31000) || vm_read32(0x31004)!=initial) return 18;
        vm_shutdown(); puts("Hierarchical LV2 memory: inherited reservation, nested quotas, private backing, exhaustion, busy teardown and exact capacity return"); return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "memory_container")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context c{};
        auto call = [&](u32 number, u64 a, u64 b = 0, u64 d = 0, u64 e = 0) {
            c.gpr[11] = number; c.gpr[3] = a; c.gpr[4] = b; c.gpr[5] = d; c.gpr[6] = e;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        if (call(352, 0x31000)) return 2;
        const u32 total = vm_read32(0x31000), available = vm_read32(0x31004);
        vm_write32(0x31010, 0xA5A5A5A5);
        if (call(324, 0x31010, 0xFFFFF) != (u32)CELL_ENOMEM ||
            call(324, 0x31010, 0x100000000ull) != (u32)CELL_ENOMEM ||
            call(324, UINT64_MAX, 0x100000) != (u32)CELL_EFAULT || vm_read32(0x31010) != 0xA5A5A5A5) return 3;
        if (call(324, 0x31010, 0x180000)) return 4;
        const u32 first = vm_read32(0x31010);
        if (call(352, 0x31000) || vm_read32(0x31000) != total - 0x100000 ||
            vm_read32(0x31004) != available - 0x100000 || call(343, 0x31020, first) ||
            vm_read32(0x31020) != 0x100000 || vm_read32(0x31024) != 0x100000) return 5;
        if (call(350, 0x100001, first, 0x400, 0x31030) != (u32)CELL_EALIGN ||
            call(350, 0x100000, first, 0x100000400ull, 0x31030) != (u32)CELL_EINVAL ||
            call(350, 0x100000, first, 0x400, UINT64_MAX) != (u32)CELL_EFAULT ||
            call(350, 0x100000, first, 0x400, 0x31030)) return 6;
        const u32 allocation = vm_read32(0x31030);
        vm_write32(allocation, 0x11223344);
        if ((allocation & 0xFFFFF) || vm_read32(allocation) != 0x11223344 ||
            call(343, 0x31020, first) || vm_read32(0x31024) ||
            call(350, 0x10000, first, 0x200, 0x31034) != (u32)CELL_ENOMEM ||
            call(325, first) != (u32)CELL_EBUSY) return 7;
        if (call(352, 0x31000) || vm_read32(0x31004) != available - 0x100000 ||
            call(324, 0x31014, available - 0x100000)) return 8;
        const u32 second = vm_read32(0x31014);
        if (call(352, 0x31000) || vm_read32(0x31004) ||
            call(348, 0x10000, 0x200, 0x31038) != (u32)CELL_ENOMEM ||
            call(324, 0x31018, 0x100000) != (u32)CELL_ENOMEM ||
            call(332, 0x12345678, 0x10000, 0x8200, 0x31038) != (u32)CELL_ENOMEM ||
            call(350, 0x10000, second, 0x200, 0x31034)) return 9;
        const u32 second_allocation = vm_read32(0x31034);
        if (call(349, allocation) || call(325, first) ||
            call(350, 0x10000, first, 0x200, 0x31038) != (u32)CELL_ESRCH ||
            call(343, 0x31020, first) != (u32)CELL_ESRCH ||
            call(343, UINT64_MAX, second) != (u32)CELL_EFAULT ||
            call(349, second_allocation) || call(325, second) || call(352, 0x31000) ||
            vm_read32(0x31000) != total || vm_read32(0x31004) != available) return 10;
        if (call(324, 0x31010, 0x100000) || vm_read32(0x31010) == first ||
            call(325, first) != (u32)CELL_ESRCH || call(325, vm_read32(0x31010))) return 11;
        vm_shutdown(); puts("LV2 containers: reservation, quotas, page alignment, busy destroy, real backing, bounds and stale handles verified");
        return 0;
    }
    if(argc==3 && (!strcmp(argv[1],"prx_process") || !strcmp(argv[1],"prx_process_empty"))) {
        if(vm_init() || vm_commit(0x30000,0x10000) || ppu_load_elf(argv[2])!=0x20000) return 1;
        if (!strcmp(argv[1],"prx_process_empty")) {
            if (ppu_prx_resident_registered("_sysProcessElf") || vm_read32(0x20000)!=0x10000) return 2;
            vm_shutdown();puts("Empty PRX parameter segment: ELF loaded without a phantom process resident");return 0;
        }
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_register_function(0x10000,+[](ppu_context*){});
        memcpy(vm_base+0x31100,"_sysProcessElf",15);
        vm_write64(0x31000,0x30);vm_write64(0x31008,2);vm_write32(0x31028,0x20000);
        ppu_context c{};c.gpr[11]=484;c.gpr[3]=0x31100;c.gpr[4]=0x31000;lv2_syscall(&c);
        if(c.gpr[3]) return 2;
        vm_write64(0x31008,1);c.gpr[3]=0x31100;lv2_syscall(&c);
        if((u32)c.gpr[3]!=0x80011910u) return 3;
        puts("Process PRX metadata: original loader resident found and linked before CRT registration");return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "prx_registration",16)) {
        const bool combined = !strcmp(argv[1], "prx_registration_combined");
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context c{};
        auto call = [&](u32 number, u64 a, u64 b = 0) {
            c.gpr[11] = number; c.gpr[3] = a; c.gpr[4] = b;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        memcpy(vm_base + 0x31100, "ownElf", 7); memcpy(vm_base + 0x31120, "ownLib", 7);
        vm_write64(0x31000, 0x30); vm_write64(0x31008, 1);
        vm_write64(0x31018, UINT64_MAX); // Ignored by the original kernel, including combined registration.
        vm_write32(0x31020, 0x31200); vm_write32(0x31024, 0x2C);
        vm_write8(0x31200, 0x2C); vm_write16(0x31202, 1); vm_write16(0x31204, 9);
        vm_write16(0x31206, 2); vm_write32(0x31210, 0x31120);
        vm_write32(0x31214, 0x31500); vm_write32(0x31218, 0x31600);
        vm_write32(0x31500, 0x11223344); vm_write32(0x31504, 0x55667788);
        vm_write32(0x31600, 0x41424344); vm_write32(0x31604, 0x45464748);
        ppu_register_function(0x12380, +[](ppu_context* ctx) { ctx->gpr[3] = 0xDEAD; });
        ppu_register_function(0x12400, +[](ppu_context* ctx) { ctx->gpr[3] = 42; });
        vm_write32(0x31700, 0x12380); vm_write32(0x31704, 0x30000);
        vm_write32(0x31710, 0x12400); vm_write32(0x31714, 0x30000);
        if (call(484, 0x31100, 0) != (u32)CELL_EINVAL ||
            call(484, 0x31100, UINT64_MAX) != (u32)CELL_EFAULT) return 2;
        vm_write64(0x31000, 0x31);
        if (call(484, 0x31100, 0x31000) != (u32)CELL_EINVAL) return 3;
        vm_write64(0x31000, 0x30);
        if (combined) { vm_write64(0x31008, 3); vm_write32(0x31028, 0x31700); }
        if (call(484, 0x31100, 0x31000) || call(484, 0x31100, 0x31000) != 0x80011910u ||
            vm_read32(0x31600) != (combined ? 0x31700u : 0x41424344u)) return 4;
        if (!combined) {
            vm_write64(0x31008, 2); vm_write32(0x31020, 0); vm_write32(0x31024, 0);
            vm_write32(0x31028, 0x31700); vm_write32(0x31218, 0x3FFFC);
            if (call(484, 0x31100, 0x31000) != (u32)CELL_EFAULT || vm_read32(0x31600) != 0x41424344) return 5;
            vm_write32(0x31218, 0x31600);
            if (call(484, 0x31100, 0x31000) || vm_read32(0x31600) != 0x31700 || vm_read32(0x31604) != 0x31700) return 6;
        }
        // The process CRT and sysmodule register different resident ELF names.
        memcpy(vm_base+0x31140,"secondElf",10);
        vm_write64(0x31008,3);vm_write32(0x31020,0);vm_write32(0x31024,0);
        if(call(484,0x31140,0x31000) || call(484,0x31140,0x31000)!=0x80011910u ||
           call(484,0x31100,0x31000)!=0x80011910u || vm_read32(0x31600)!=0x31700) return 16;
        c.ctr = vm_read32(vm_read32(0x31600)); c.gpr[2] = vm_read32(vm_read32(0x31600) + 4); ps3_indirect_call(&c); if (c.gpr[3] != 0xDEAD) return 7;
        vm_write8(0x31300, 0x1C); vm_write16(0x31302, 1); vm_write16(0x31304, 9);
        vm_write16(0x31306, 1); vm_write16(0x31308, 1); vm_write32(0x31310, 0x31120);
        const bool unlink=!strcmp(argv[1],"prx_registration_unlink");
        if (unlink) vm_write16(0x31308,0);
        vm_write32(0x31314, 0x31520); vm_write32(0x31318, 0x31540);
        vm_write32(0x31520, 0x11223344); vm_write32(0x31524, 0xAABBCCDD);
        vm_write32(0x31318, unlink ? 0x3FFFE : 0x3FFFC);
        if (call(486, 0x40000) != (u32)CELL_EFAULT ||
            call(486, 0x31300) || vm_read32(0x31600) != 0x31700) return 8;
        vm_write32(0x31318, 0x31540); vm_write32(0x31540, 0x31710);
        vm_write32(0x31544, 0x31800);
        if (call(486, 0x31300) || vm_read32(0x31600) != 0x31710 || vm_read32(0x31604) != 0x31700) return 9;
        c.ctr = vm_read32(vm_read32(0x31600)); c.gpr[2] = vm_read32(vm_read32(0x31600) + 4); ps3_indirect_call(&c); if (c.gpr[3] != 42) return 10;
        if (call(486, 0x31300) || vm_read32(0x31600) != 0x31710 || vm_read32(0x31604) != 0x31700) return 11;
        c.gpr[1]=0x3FF00; c.gpr[2]=0x12345678; c.thread_id=1; c.lr=0x12480;
        const char* name=!strcmp(argv[1],"prx_registration_namespace") ? "otherLib" : "ownLib";
        if (!strcmp(argv[1],"prx_registration_descriptor")) vm_write32(0x31714,0x30004);
        if (!strcmp(argv[1],"prx_registration_frame")) c.gpr[1]=UINT64_MAX;
        ps3_native_prx_import(name,!strcmp(argv[1],"prx_registration_version") ? 2 : 1,0x11223344,&c);
        if (c.gpr[3]!=42 || c.gpr[2]!=0x12345678 || vm_read64(0x3FF28)!=0x12345678) return 12;
        if (ppu_prx_unlink_libraries(0x31300,0x3131C)!=1 || vm_read32(0x31600)!=0x31700u) return 13;
        c.ctr=vm_read32(vm_read32(0x31600)); ps3_indirect_call(&c);
        if (c.gpr[3]!=0xDEAD) return 14;
        vm_shutdown(); puts("Original PRX tables: pending weak imports, real error OPD, late AOT binding, opaque variable exports and invalid bounds verified");
        return 0;
    }
#ifdef _WIN32
    if (argc == 2 && !strcmp(argv[1], "spu_atomic_stripes")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        // A transfer crossing the boundary owns both lines but permits unrelated writes.
        auto held=spu_lockline_range(0x3007f,2);
        std::atomic<unsigned> ready{0}, done{0};
        auto write=[&](unsigned bit, uint32_t address) {
            ready.fetch_or(bit);
            auto guard=spu_lockline_range(address,1);
            done.fetch_or(bit);
            spu_lockline_release(guard,0);
        };
        std::thread first(write,1,0x30000), second(write,2,0x30080), other(write,4,0x30100);
        std::thread barrier([&] {
            while (!(done.load()&4)) std::this_thread::yield();
            ready.fetch_or(8);
            spu_lockline_lock();
            done.fetch_or(8);
            spu_lockline_unlock();
        });
        auto until=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(ready.load()!=15 && std::chrono::steady_clock::now()<until) std::this_thread::yield();
        const bool independent=ready.load()==15 && done.load()==4;
        spu_lockline_release(held,0);
        first.join();second.join();other.join();barrier.join();
        if(!independent || done.load()!=15) return 2;
        // Reversed reservation retargets must take the same ordered pair.
        auto turn=[](uint32_t a,uint32_t b) {
            for(unsigned i=0;i<20000;++i) {
                auto guard=spu_lockline_pair(a,b,0);
                spu_lockline_release(guard,0);
            }
        };
        std::thread peer(turn,0x30080,0x30000);
        turn(0x30000,0x30080);
        peer.join();
        // The barrier keeps every user of a line out, more threads than counters too.
        {
            std::atomic<int> inside{0},met{0};std::atomic<unsigned> entered{0};std::atomic<bool> over{false};
            volatile unsigned together=0;
            std::vector<std::thread> crowd;
            for(unsigned n=0;n<72;++n) crowd.emplace_back([&,n] {
                for(unsigned i=0;i<400 || !over.load();++i) {
                    auto guard=i&1?spu_lockline_pair(0x30000+n*128,0x30000+n*128,1):spu_lockline_range(0x30000+n*128,1);
                    inside.fetch_add(1);entered.fetch_add(1);
                    if(together&1) met.fetch_add(1);
                    inside.fetch_sub(1);
                    spu_lockline_release(guard,i&1);
                    if(!(i%16)) std::this_thread::yield();
                }
            });
            std::thread rival([&] { for(unsigned i=0;i<2000;++i) { spu_lockline_lock();if(inside.load()) met.fetch_add(1);together=together+1;together=together+1;spu_lockline_unlock(); } });
            for(unsigned i=0;i<2000;++i) { spu_lockline_lock();if(inside.load()) met.fetch_add(1);together=together+1;together=together+1;spu_lockline_unlock(); }
            rival.join();over=true;
            for(auto& thread:crowd) thread.join();
            if(met.load() || together!=8000 || entered.load()<72*400) return 8;
        }
        // A wide PUT over marked lines waits for the busy line's own 1 KiB only: the
        // lines before it land and stay usable, and only peers lose reservations.
        {
            static spu_context issuer{},rival{};
            spu_context_init(&issuer,2);spu_context_init(&rival,3);
            spu_lockline_lock();spu_coh_mark_device_locked(0x34000,0x2000);
            spu_coh_reserve(&issuer,0x34000);spu_coh_reserve(&rival,0x34080);
            issuer.resv_ea=0x34000;issuer.resv_valid=1;rival.resv_ea=0x34080;rival.resv_valid=1;
            static ppu_context inside{},outside{};
            ppu_resv_register(&inside);ppu_resv_register(&outside);
            inside.reserve_addr=0x34644;outside.reserve_addr=0x36000;
            spu_lockline_unlock();
            for(unsigned i=0;i<0x2000;++i) issuer.ls[0x8000+i]=uint8_t(i*7+(i>>7));
            auto last=spu_lockline_range(0x35f80,1);
            std::thread transfer([&]{
                issuer.mfc_lsa=0x8000;issuer.mfc_eal=0x34000;issuer.mfc_size=0x2000;
                spu_wrch(&issuer,MFC_Cmd,spu_splat_u32(MFC_PUT_CMD));
            });
            until=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while(__atomic_load_n(vm_base+0x35bff,__ATOMIC_ACQUIRE)!=issuer.ls[0x9BFF] &&
                  std::chrono::steady_clock::now()<until) std::this_thread::yield();
            auto free_line=spu_lockline_range(0x34100,1);
            const bool partial=!memcmp(vm_base+0x34000,issuer.ls+0x8000,0x1c00) && !vm_base[0x35f81];
            spu_lockline_release(free_line,0);spu_lockline_release(last,0);
            transfer.join();
            if(!partial || memcmp(vm_base+0x34000,issuer.ls+0x8000,0x2000)) return 5;
            if(!issuer.resv_valid || rival.resv_valid || !(rival.event_status & SPU_EVENT_LR)) return 6;
            if(inside.reserve_addr!=UINT64_C(0x100000000) || outside.reserve_addr!=0x36000) return 7;
            outside.reserve_addr=UINT64_C(0x100000000);
            spu_coh_unregister(&issuer);spu_coh_unregister(&rival);
        }
        static spu_context owner{};
        spu_context_init(&owner,1);
        owner.mfc_lsa=0x8000;owner.mfc_eal=0x30080;
        spu_wrch(&owner,MFC_Cmd,spu_splat_u32(0xD0));
        if(spu_channel_word(&owner,MFC_RdAtomicStat)!=4 || !owner.resv_valid) return 3;
        vm_write64(0x3007c,0);
        if(owner.resv_valid || !(owner.event_status & SPU_EVENT_LR)) return 4;
        spu_coh_unregister(&owner);
        return 0;
    }
#endif
    if (argc == 2 && !strcmp(argv[1], "spu_atomic_readers")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        static spu_context readers[6]{};
        memset(vm_base+0x30000,0x11,128);
        auto read_line=[](spu_context& c) {
            spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xD0));
            return spu_channel_word(&c,MFC_RdAtomicStat)==4;
        };
        for(auto& c:readers) {
            spu_context_init(&c,0);c.mfc_lsa=0x8000;c.mfc_eal=0x30000;
            if(!read_line(c)) return 2;
        }
        std::atomic<bool> begin{false},valid{true};
        std::thread workers[6];
        const auto start=std::chrono::steady_clock::now();
        for(unsigned k=0;k<6;++k) workers[k]=std::thread([&,k] {
            auto& c=readers[k];
            while(!begin.load(std::memory_order_acquire)) std::this_thread::yield();
            for(unsigned i=0;i<30000;++i) {
                if(!read_line(c) || !c.resv_valid || (c.event_status & SPU_EVENT_LR) ||
                   memcmp(c.ls+0x8000,c.resv_line,128)) valid=false;
                for(unsigned j=0;j<128;++j) if(c.ls[0x8000+j]!=0x11) valid=false;
            }
        });
        begin.store(true,std::memory_order_release);
        for(auto& worker:workers) worker.join();
        const auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now()-start).count();
        spu_lockline_lock();memset(vm_base+0x30000,0x22,128);
        spu_coh_notify_write_range(0x30000,128);spu_lockline_unlock();
        for(auto& c:readers) {
            if(c.resv_valid || !(c.event_status & SPU_EVENT_LR)) valid=false;
            for(unsigned j=0;j<128;++j) if(c.ls[0x8000+j]!=0x11 || c.resv_line[j]!=0x11) valid=false;
            if(!read_line(c)) valid=false;
            for(unsigned j=0;j<128;++j) if(c.ls[0x8000+j]!=0x22 || c.resv_line[j]!=0x22) valid=false;
            spu_coh_unregister(&c);
        }
        // The event may arrive before the read, while polling or after the
        // reader sleeps. An unrelated pending bit must never satisfy the mask.
        auto& waiting=readers[0];spu_context_init(&waiting,0);
        waiting.event_mask=SPU_EVENT_LR;
        std::atomic<unsigned> requested{0};
        std::thread writer([&] {
            for(unsigned round=1;round<=256;++round) {
                while(requested.load(std::memory_order_acquire)<round) std::this_thread::yield();
                if(round%64==0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                SPU_EVENT_SET(&waiting,SPU_EVENT_LR);
                spu_ch_wake(&waiting);
            }
        });
        for(unsigned round=1;round<=256;++round) {
            SPU_EVENT_CLEAR(&waiting,SPU_EVENT_LR);SPU_EVENT_SET(&waiting,1u);
            requested.store(round,std::memory_order_release);
            if(spu_channel_word(&waiting,SPU_RdEventStat)!=SPU_EVENT_LR) valid=false;
        }
        writer.join();
        // Reusing a context in a different process must replace its holder identity.
        auto& moved=readers[0];spu_context_init(&moved,0);
        moved.mfc_lsa=0x8000;moved.mfc_eal=0x30000;
        if(!read_line(moved)) return 4;
        const auto child=guest_process_create();
        if(!child || !guest_process_bind(child) || !guest_process_map_private(0x30000,0x10000)) return 5;
        memset(vm_base+0x30000,0x33,128);
        if(!read_line(moved) || !read_line(moved)) return 6;
        if(!guest_process_bind(0)) return 7;
        vm_write32(0x30000,0x44444444);
        if(!moved.resv_valid || (moved.event_status & SPU_EVENT_LR)) valid=false;
        if(!guest_process_bind(child)) return 8;
        vm_write32(0x30000,0x55555555);
        if(moved.resv_valid || !(moved.event_status & SPU_EVENT_LR)) valid=false;
        spu_coh_unregister(&moved);
        if(!guest_process_bind(0) || !guest_process_destroy(child)) return 9;
        vm_shutdown();
        std::printf("GETLLAR: six readers, 180,000 snapshots in %lld us; peer invalidation and process migration\n",
                    (long long)elapsed);
        return valid ? 0 : 3;
    }
    if (argc == 2 && !strcmp(argv[1], "spu_atomic_snapshot")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        static spu_context reader{};spu_context_init(&reader,0);
        memset(vm_base+0x30000,0x11,128);
        reader.mfc_lsa=0x8000;reader.mfc_eal=0x30000;
        auto read_line=[&] {
            spu_wrch(&reader,MFC_Cmd,spu_splat_u32(0xD0));
            return spu_channel_word(&reader,MFC_RdAtomicStat)==4;
        };
        if(!read_line()) return 2;
        // A writer may be preempted halfway through its locked 128-byte
        // commit. Losing a reservation cannot repair an already torn load.
        std::atomic<bool> begin{false},half_ready{false},read_attempt{false};
        std::thread writer([&] {
            while(!begin.load(std::memory_order_acquire)) std::this_thread::yield();
            for(unsigned i=0;i<10000;++i) {
                const int value=i&1 ? 0x11 : 0x22;
                spu_lockline_lock();
                memset(vm_base+0x30000,value,64);
                if(!i) {
                    half_ready.store(true,std::memory_order_release);
                    while(!read_attempt.load(std::memory_order_acquire)) std::this_thread::yield();
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                std::this_thread::yield();
                memset(vm_base+0x30040,value,64);
                if (i&1) spu_coh_notify_write_range(0x30000,128);
                else spu_coh_notify_write(0x30000);
                spu_lockline_unlock();
            }
        });
        begin.store(true,std::memory_order_release);
        while(!half_ready.load(std::memory_order_acquire)) std::this_thread::yield();
        read_attempt.store(true,std::memory_order_release);
        bool coherent=true;
        for(unsigned i=0;i<20000;++i) {
            if(!read_line()) { coherent=false;break; }
            const auto value=reader.ls[0x8000];
            for(unsigned j=0;j<128;++j) if(reader.ls[0x8000+j]!=value) coherent=false;
            if((value!=0x11 && value!=0x22) || memcmp(reader.ls+0x8000,reader.resv_line,128)) coherent=false;
            if(!coherent) {
                std::fprintf(stderr,"GETLLAR torn snapshot: first=%02X second=%02X iteration=%u\n",reader.ls[0x8000],reader.ls[0x8040],i);
                break;
            }
        }
        writer.join();spu_coh_unregister(&reader);vm_shutdown();
        if(!coherent) return 3;
        puts("GETLLAR: 20,000 complete snapshots against 10,000 split, serialized peer writes");return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "event_ipc")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context c{};
        auto call = [&](u32 number, u64 a, u64 b = 0, u64 d = 0, u64 e = 0) {
            c.gpr[11] = number; c.gpr[3] = a; c.gpr[4] = b; c.gpr[5] = d; c.gpr[6] = e;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        const u64 key = 0x123456789ABCDEF0ull, source = 0x1122334455667788ull;
        vm_write32(0x31010, 1); vm_write32(0x31014, 1); vm_write64(0x31018, 0);
        if (call(128, 0x31000, 0x31010, key, 2)) return 2;
        const u32 queue = vm_read32(0x31000);
        vm_write32(0x31000, 0xA5A5A5A5);
        if (call(134, 0x31000, 2, source) != (u32)CELL_EINVAL || vm_read32(0x31000) != 0xA5A5A5A5 ||
            call(134, 0x31000, 3, source)) return 3;
        const u32 port = vm_read32(0x31000);
        if (call(140, port, 0) != (u32)CELL_EINVAL || call(140, port, key + 1) != (u32)CELL_ESRCH ||
            call(136, port, queue) != (u32)CELL_EINVAL || call(140, port, key) ||
            call(140, port, key) != (u32)CELL_EISCONN || call(135, port) != (u32)CELL_EISCONN) return 4;
        if (call(138, port, 0x1111222233334444ull, 0x5555666677778888ull, 0x9999AAAABBBBCCCCull) ||
            call(130, queue, 0, 1000) || c.gpr[4] != source || c.gpr[5] != 0x1111222233334444ull ||
            c.gpr[6] != 0x5555666677778888ull || c.gpr[7] != 0x9999AAAABBBBCCCCull) return 5;
        if(call(138,port,0x1020304050607080ull,9,10) || call(138,port,11,12,13)) return 40;
        // Zero/negative limits do not consume; records and count allow byte
        // alignment, retain FIFO order, and use distinct big-endian fields.
        if(call(131,queue,0,0,0x31201) || vm_read32(0x31201) ||
           call(131,queue,0,UINT32_MAX,0x31201) || vm_read32(0x31201) ||
           call(131,queue,0x31101,INT32_MAX,0x31201) || vm_read32(0x31201)!=2 ||
           vm_read64(0x31101)!=source || vm_read64(0x31109)!=0x1020304050607080ull ||
           vm_read64(0x31111)!=9 || vm_read64(0x31119)!=10 ||
           vm_read64(0x31121)!=source || vm_read64(0x31129)!=11 || vm_read64(0x31131)!=12 || vm_read64(0x31139)!=13) return 41;
        if(call(131,queue,0,1,0x31201) || vm_read32(0x31201)) return 42;
        // The kernel detaches events before copyout; a bad record pointer
        // leaves count untouched and does not put consumed events back.
        vm_write32(0x31201,0xA5A5A5A5);
        if(call(138,port,14) || call(131,queue,UINT64_MAX,1,0x31201)!=(u32)CELL_EFAULT ||
           vm_read32(0x31201)!=0xA5A5A5A5 || call(131,queue,0,1,0x31201) || vm_read32(0x31201)) return 43;
        if(call(138,port,15) || call(131,queue,0x31100,1,0)!=(u32)CELL_EFAULT ||
           vm_read64(0x31108)!=15 || call(131,queue,0,1,0x31201) || vm_read32(0x31201)) return 44;
        vm_write32(0x31014,SYS_SPU_QUEUE);
        if(call(128,0x31004,0x31010,0,2)) return 45;
        const auto spu_queue=vm_read32(0x31004);vm_write32(0x31201,0xA5A5A5A5);
        if(call(131,spu_queue,0,0,0x31201)!=(u32)CELL_EINVAL || vm_read32(0x31201)!=0xA5A5A5A5 ||
           call(129,spu_queue,0) || call(131,0,0,0,0)!=(u32)CELL_ESRCH) return 46;
        vm_write32(0x31014,SYS_PPU_QUEUE);
        if (call(133,0)!=(u32)CELL_ESRCH || call(138,port,1) || call(138,port,2) || call(133,queue) ||
            call(130,queue,0,1)!=(u32)CELL_ETIMEDOUT || call(133,queue) ||
            call(138,port,3) || call(130,queue,0,1) || c.gpr[5]!=3) return 8;
        if (call(129, queue, 0) || call(138, port) != (u32)CELL_ENOTCONN ||
            call(128, 0x31000, 0x31010, key, 2) || call(138, port) != (u32)CELL_ENOTCONN ||
            call(140, port, key)) return 6;
        const u32 replacement = vm_read32(0x31000);
        if (call(137, port) || call(137, port) != (u32)CELL_ENOTCONN || call(135, port) ||
            call(135, port) != (u32)CELL_ESRCH || call(129, replacement, 0)) return 7;
        vm_shutdown(); puts("IPC ports and tryreceive: keyed connection, FIFO BE batches, signed limits, copyout failures, type errors and no stale routing verified");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "lv2dbg_selector")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        ppu_context c{}; c.gpr[1] = 0x3FF00; c.gpr[3] = 0x2E; c.lr = 0x12345678;
        const ppu_context saved = c;
        lv2_init_syscalls();
        ppu_context debug{}; debug.gpr[11] = 956;
        for (u64 argument : {u64(0), u64(1), u64(UINT64_MAX)}) {
            for (unsigned i = 3; i <= 10; ++i) debug.gpr[i] = argument;
            lv2_syscall(&debug);
            if ((u32)debug.gpr[3] != (u32)CELL_ENOSYS) return 7;
        }
        memset(vm_base + 0x3FD00, 0xA5, 512);
        const auto query = [&]() {
            const int result = ps3_native_lv2dbg_cex(&c);
            if (memcmp(&c, &saved, sizeof c)) return -1;
            for (unsigned i = 0; i < 512; ++i) if (vm_base[0x3FD00 + i] != 0xA5) return -2;
            return result;
        };
        const int file_result = query();
        if (file_result < 0) return 2;
        u8 params[64]{}; params[0x1F] = 1;
        if (!ppu_process_set_paramsfo(params, 64) || query() != 1) return 3;
        params[0x17] = 1;
        if (!ppu_process_set_paramsfo(params, 64) || query() != 0) return 4;
        params[0x1F] = 0;
        if (!ppu_process_set_paramsfo(params, 64) || query() != file_result) return 5;
        params[0] = 0xFF;
        if (!ppu_process_set_paramsfo(params, 64) || query() != file_result) return 6;
        std::printf("[lv2dbg-cex] %d\n", file_result);
        vm_shutdown(); return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "process_paramsfo")) {
        const auto previous_stack = ppu_primary_stack_size();
        if (ppu_process_set_spawn_attributes(3072, 0x10) || ppu_process_set_spawn_attributes(1001, 1) ||
            ppu_process_set_spawn_attributes(1001, 0x80) || ppu_primary_stack_size() != previous_stack) return 9;
        if (!ppu_process_set_spawn_attributes(1001, 0x10) || ppu_primary_stack_size() != 0x8000 ||
            !ppu_process_set_spawn_attributes(1001, 0) || ppu_primary_stack_size() != 0x8000 ||
            !ppu_process_set_spawn_attributes(1001, 0x70) || ppu_primary_stack_size() != 0x100000) return 10;
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls();
        auto query = [](u64 address) {
            ppu_context c{}; c.gpr[11] = 30; c.gpr[3] = address;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        memset(vm_base + 0x31000, 0xA5, 80);
        if (query(0x31008) != (u32)CELL_ENOENT || query(UINT64_MAX) != (u32)CELL_ENOENT) return 2;
        for (unsigned i = 0; i < 80; ++i) if (vm_base[0x31000 + i] != 0xA5) return 3;
        u8 data[64]; for (unsigned i = 0; i < 64; ++i) data[i] = (u8)(i ^ 0x5A);
        if (ppu_process_set_paramsfo(data, 63) || ppu_process_set_paramsfo(nullptr, 64) ||
            !ppu_process_set_paramsfo(data, 64)) return 4;
        if (query(UINT64_MAX) != (u32)CELL_EFAULT || query(0x40000) != (u32)CELL_EFAULT || query(0x31008)) return 5;
        if (memcmp(vm_base + 0x31008, data, 64)) return 6;
        for (unsigned i = 0; i < 8; ++i)
            if (vm_base[0x31000 + i] != 0xA5 || vm_base[0x31048 + i] != 0xA5) return 7;
        data[0] = 0xFF;
        if (!ppu_process_set_paramsfo(data, 64) || query(UINT64_MAX) != (u32)CELL_ENOENT ||
            !ppu_process_set_paramsfo(nullptr, 0) || query(0x31008) != (u32)CELL_ENOENT) return 8;
        vm_shutdown(); puts("Opaque process PARAMSFO: absent data, original bytes, bounds and absence-before-pointer validation verified");
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"process_mutexes")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();vm_write32(0x31000,0xDEADBEEF);
        const auto a=guest_process_create(),b=guest_process_create();
        ppu_context c{};c.thread_id=1;
        auto call=[&](u32 n,u64 p=0,u64 q=0) {
            c.gpr[11]=n;c.gpr[3]=p;c.gpr[4]=q;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if(!a || !b || !guest_process_bind(a) || !guest_process_map_private(0x30000,0x10000)) return 2;
        vm_write32(0x31020,2);vm_write32(0x31024,0x10);vm_write32(0x31028,0x100);
        vm_write32(0x3102C,0x2000);vm_write64(0x31030,0xABCDEF1234567890ull);vm_write32(0x31038,1);
        vm_write64(0x31040,0x4F776E4D75746578ull);
        if(call(100,0x40000,0x31020)!=(u32)CELL_EFAULT || call(100,0x31000,0x31020)) return 3;
        const u32 regular=vm_read32(0x31000);
        if(memcmp(g_sys_mutexes[regular-1].name,"OwnMutex",8) || call(103,regular) ||
           call(103,regular) || call(104,regular) || call(104,regular)) return 4;
        vm_write32(0x31060,0x100);vm_write32(0x31064,1);vm_write64(0x31068,0x1234567890ABCDEFull);
        vm_write64(0x31070,0x4F776E436F6E6421ull);c.gpr[5]=0x31060;
        if(call(105,0x31008,regular)) return 16;
        const u32 condition=vm_read32(0x31008);
        if(memcmp(g_sys_conds[condition-1].name,"OwnCond!",8)) return 17;
        c.gpr[5]=0x31100;c.gpr[6]=0;c.gpr[7]=0;
        if(call(95,0x31004,2)) return 5;
        const u32 light=vm_read32(0x31004);
        if(call(98,light) || call(99,light) || call(99,light)!=(u32)CELL_EBUSY) return 6;
        if(!guest_process_bind(b) || !guest_process_map_private(0x30000,0x10000)) return 7;
        for(u32 n:{101u,102u,103u,104u}) if(call(n,regular)!=(u32)CELL_ESRCH) return 8;
        for(u32 n:{96u,97u,98u,99u,117u}) if(call(n,light)!=(u32)CELL_ESRCH) return 9;
        for(u32 n:{106u,107u,108u}) if(call(n,condition)!=(u32)CELL_ESRCH) return 18;
        vm_write32(0x31020,2);vm_write32(0x31024,0x10);vm_write32(0x31028,0x100);
        vm_write32(0x3102C,0x2000);vm_write64(0x31030,0xABCDEF1234567890ull);vm_write32(0x31038,2);
        if(call(100,0x31000,0x31020)) return 10;
        const u32 imported=vm_read32(0x31000);
        if(!imported || imported==regular || call(103,imported) || call(104,imported)) return 11;
        vm_write32(0x31060,0x100);vm_write32(0x31064,2);vm_write64(0x31068,0x1234567890ABCDEFull);
        c.gpr[5]=0x31060;
        if(call(105,0x31008,imported)) return 19;
        const u32 imported_condition=vm_read32(0x31008);
        if(call(103,imported) || call(107,imported_condition,30)!=(u32)CELL_ETIMEDOUT ||
           call(104,imported) || call(108,imported_condition)) return 20;
        if(!guest_process_bind(a) || call(103,imported)!=(u32)CELL_ESRCH ||
           call(108,imported_condition)!=(u32)CELL_ESRCH || call(106,condition) || call(101,regular)) return 12;
        if(!guest_process_bind(0) || vm_read32(0x31000)!=0xDEADBEEF || guest_process_destroy(a) ||
           guest_process_destroy(b)) return 13;
        if(!guest_process_bind(a) || call(96,light) || !guest_process_bind(0) || !guest_process_destroy(a)) return 14;
        if(!guest_process_bind(b) || call(103,imported) || call(104,imported) ||
           call(106,imported_condition) || call(101,imported) ||
           !guest_process_bind(0) || !guest_process_destroy(b)) return 15;
        puts("Process mutexes: private attributes/outputs, recursive locks, foreign-handle rejection, real IPC imports and lifetime");return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "kernel_lwmutex")) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls();
        auto call = [](ppu_context& c, u32 number, u32 id, u64 value = 0) {
            c.gpr[11] = number; c.gpr[3] = id; c.gpr[4] = value;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        ppu_context owner{}; owner.thread_id = 1;
        for (unsigned protocol : {1u,2u}) {
            memset(vm_base + 0x31100, 0xA5, 24);
            owner.gpr[5] = 0x31100; owner.gpr[6] = 0x80000001; owner.gpr[7] = 0x6C776D7574657800ull;
            if (call(owner, 95, 0x31000, protocol)) return 2;
            const u32 id = vm_read32(0x31000);
            for (unsigned byte = 0; byte < 24; ++byte)
                if (vm_base[0x31100 + byte] != 0xA5) return 3;
            if (!id || call(owner, 103, id) != (u32)CELL_ESRCH || call(owner, 99, id) != (u32)CELL_EBUSY) return 4;
            const auto before = std::chrono::steady_clock::now();
            if (call(owner, 97, id, 30) != (u32)CELL_ETIMEDOUT ||
                std::chrono::steady_clock::now() - before < std::chrono::microseconds(30)) return 5;
            if (call(owner, 98, id) || call(owner, 98, id) || call(owner, 99, id) ||
                call(owner, 99, id) != (u32)CELL_EBUSY) return 6;
            if (call(owner, 117, id) || call(owner, 99, id) != (u32)CELL_EBUSY ||
                call(owner, 97, id) != (u32)CELL_EBUSY) return 7;
            if (call(owner, 117, id) || call(owner, 98, id) || call(owner, 97, id)) return 8;
            for (unsigned i = 0; i < 4; ++i) {
                g_ppu_threads[i].state = PPU_THREAD_STATE_RUNNING;
                g_ppu_threads[i].ctx.thread_id = i + 1;
                g_ppu_threads[i].priority = i == 2 ? 100 : 1000;
            }
            std::atomic<unsigned> count{0}; unsigned order[3]{}; std::thread workers[3];
            for (unsigned i = 0; i < 3; ++i) {
                workers[i] = std::thread([&, i] {
                    ppu_context c{}; c.thread_id = i + 2;
                    if (call(c, 97, id)) std::abort();
                    order[count.fetch_add(1)] = i;
                    if (call(c, 98, id)) std::abort();
                });
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (__atomic_load_n(&g_sys_mutexes[id - 1].waiters, __ATOMIC_SEQ_CST) != int(i + 1)) {
                    if (std::chrono::steady_clock::now() > deadline) std::abort();
                    std::this_thread::yield();
                }
            }
            if (call(owner, 96, id) != (u32)CELL_EBUSY || call(owner, 98, id)) std::abort();
            for (auto& worker : workers) worker.join();
            if (count != 3 || order[0] != (protocol == 1 ? 0u : 1u) ||
                order[1] != (protocol == 1 ? 1u : 0u) || order[2] != 2) return 9;
            owner.gpr[5]=0x31200;owner.gpr[6]=0x4F776E436F6E6421ull;
            if (call(owner,111,0,id)!=(u32)CELL_EFAULT || call(owner,111,0x31004,0)!=(u32)CELL_ESRCH ||
                call(owner,111,0x31004,id)) return 12;
            const u32 condition=vm_read32(0x31004);
            const auto& stored=g_sys_conds[condition-1];
            if (!stored.kernel_lw || stored.mutex_id || stored.protocol!=protocol || stored.lw_control!=0x31200 ||
                memcmp(stored.name,"OwnCond!",8) || call(owner,106,condition)!=(u32)CELL_ESRCH ||
                call(owner,108,condition)!=(u32)CELL_ESRCH) return 13;
            owner.gpr[5]=1;
            if (call(owner,116,condition,0)!=(u32)CELL_ESRCH || call(owner,116,condition,id) ||
                call(owner,116,condition,id)) return 15;
            if (call(owner, 99, id) || call(owner, 96, id) || call(owner, 99, id) != (u32)CELL_ESRCH) return 10;
            if (call(owner,112,condition) || call(owner,112,condition)!=(u32)CELL_ESRCH) return 14;
        }
        vm_write32(0x31000, 0xCAFEBABE);
        if (call(owner, 95, 0x31000, 3) != (u32)CELL_EINVAL || vm_read32(0x31000) != 0xCAFEBABE) return 11;
        vm_shutdown(); puts("Kernel lwmutex/lwcond: original controls untouched, copied protocol/name, distinct types, signal tokens, timeouts, ordering and lifetime verified");
        return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "mutex_queue", 11)) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls();
        ppu_context owner{}; owner.thread_id = 1;
        auto mutex_call = [](ppu_context& c, u32 number, u32 id, u64 value = 0) {
            c.gpr[11] = number; c.gpr[3] = id; c.gpr[4] = value;
            lv2_syscall(&c); return (u32)c.gpr[3];
        };
        const bool priority = !strcmp(argv[1], "mutex_queue_priority");
        const bool inherit = !strcmp(argv[1], "mutex_queue_inherit");
        vm_write32(0x31010, inherit ? 3 : priority ? 2 : 1);
        vm_write32(0x31014, 0x10); vm_write32(0x31018, 0x200); vm_write32(0x3101C, 0x2000);
        if (mutex_call(owner, 100, 0x31000, 0x31010)) return 2;
        const u32 id = vm_read32(0x31000);
        if (mutex_call(owner, 102, id) || mutex_call(owner, 102, id)) return 3;
        // These are fixture-owned guest identities; no host scheduling determines their order.
        for (unsigned i = 0; i < 4; ++i) {
            g_ppu_threads[i].state = PPU_THREAD_STATE_RUNNING;
            g_ppu_threads[i].ctx.thread_id = i + 1;
            g_ppu_threads[i].priority = i == 2 ? 100 : 1000;
        }
        ppu_context timed{}; timed.thread_id = 4;
        const auto before = std::chrono::steady_clock::now();
        if (!inherit && (mutex_call(timed, 102, id, 30) != (u32)CELL_ETIMEDOUT ||
            std::chrono::steady_clock::now() - before < std::chrono::microseconds(30) ||
            __atomic_load_n(&g_sys_mutexes[id - 1].waiters, __ATOMIC_SEQ_CST))) return 4;
        std::atomic<unsigned> order{0}; unsigned observed[3]{};
        std::thread waiters[3];
        for (unsigned i = 0; i < 3; ++i) {
            waiters[i] = std::thread([&, i] {
                ppu_context c{}; c.thread_id = i + 2;
                if (mutex_call(c, 102, id)) std::abort();
                observed[order.fetch_add(1)] = i;
                if (mutex_call(c, 104, id)) std::abort();
            });
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (__atomic_load_n(&g_sys_mutexes[id - 1].waiters, __ATOMIC_SEQ_CST) != (int)i + 1) {
                if (std::chrono::steady_clock::now() > deadline) std::abort();
                std::this_thread::yield();
            }
        }
        if (mutex_call(owner, 101, id) != (u32)CELL_EBUSY || mutex_call(owner, 104, id) || order.load()) std::abort();
        if (mutex_call(owner, 104, id)) std::abort();
        for (auto& w : waiters) w.join();
        if (order != 3 || observed[0] != (priority ? 1u : 0u) ||
            observed[1] != (priority ? 0u : 1u) || observed[2] != 2) return 5;
        vm_write32(0x31060, 0x200);
        owner.gpr[11] = 105; owner.gpr[3] = 0x31050; owner.gpr[4] = id; owner.gpr[5] = 0x31060;
        lv2_syscall(&owner);
        if (owner.gpr[3] || mutex_call(owner, 102, id) || mutex_call(owner, 102, id)) return 6;
        const u32 condition = vm_read32(0x31050);
        std::thread signal([&] {
            ppu_context c{}; c.thread_id = 2;
            if (mutex_call(c, 102, id)) std::abort();
            c.gpr[3] = condition;
            if (sys_cond_signal(&c) || mutex_call(c, 104, id)) std::abort();
        });
        owner.gpr[3] = condition; owner.gpr[4] = 1000000;
        const auto signalled_result = sys_cond_wait(&owner);
        signal.join();
        if (signalled_result || g_sys_mutexes[id - 1].lock_count != 2 || g_sys_mutexes[id - 1].owner_tid != 1) return 7;
        owner.gpr[3] = condition; owner.gpr[4] = 30;
        if ((u32)sys_cond_wait(&owner) != (u32)CELL_ETIMEDOUT || g_sys_mutexes[id - 1].lock_count != 2) return 8;
        owner.gpr[11] = 106; owner.gpr[3] = condition; lv2_syscall(&owner);
        if (owner.gpr[3] || mutex_call(owner, 104, id) || mutex_call(owner, 104, id) || mutex_call(owner, 101, id)) return 9;
        puts("Verified guest mutex FIFO/priority ordering, recursive release, timed cancellation and retained lifetime");
        vm_shutdown(); return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "video_clock", 11)) {
        // 399 ticks per 5 microseconds. Bracket the read so scheduling
        // delays cannot be mistaken for disagreement about the origin.
        const u64 before_us = ps3_system_time_us();
        const u64 tb = ppu_timebase_now();
        const u64 after_us = ps3_system_time_us();
        if (tb < before_us * 399 / 5 || tb > (after_us + 1) * 399 / 5) return 6;
        u64 edge = UINT64_MAX;
        const u64 epoch = 50000000, period = 1331330, end = epoch + period * 60000u;
        if (!strcmp(argv[1], "video_clock_edge")) { cellGcmVideoTick(epoch); return 5; }
        if (gcm_video_wait_ms(epoch, 4) != 4 ||
            cellGcmVideoNext(epoch, &edge) || edge != UINT64_MAX ||
            gcm_video_wait_ms(epoch, 4) != 4 || gcm_video_wait_ms(epoch, 0) ||
            gcm_video_wait_ms(epoch + period - 79801, 4) != 2 ||
            gcm_video_wait_ms(epoch + period - 79800, 4) != 1 ||
            gcm_video_wait_ms(epoch + period - 1, 4) != 1 ||
            gcm_video_wait_ms(epoch + period, 4) || gcm_video_wait_ms(end, 4) ||
            cellGcmVideoNext(epoch + period - 1, &edge) || !cellGcmVideoNext(epoch + period, &edge) ||
            edge != epoch + period || cellGcmVideoNext(edge, &edge)) return 1;
        if (!strcmp(argv[1], "video_clock_reverse")) { cellGcmVideoNext(edge - 1, &edge); return 2; }
        for (u64 i = 2; i <= 60000; ++i)
            if (!cellGcmVideoNext(end, &edge) || edge != epoch + i * period) return 3;
        if (edge != end || cellGcmVideoNext(edge, &edge) || gcm_video_wait_ms(end, 4) != 4) return 4;
        puts("Verified RSX 60000/1001 video phase, sub-millisecond edges and lossless catch-up"); return 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "process_sfo") || !strcmp(argv[1], "strncmp_invalid"))) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        ppu_context info{}; info.gpr[1] = 0x3FF00;
        auto compare = [&](u64 a, u64 b, u64 n) {
            info.gpr[4] = b; info.gpr[5] = n; call(info, "_sys_strncmp", a); return (s32)info.gpr[3];
        };
        vm_write8(0x3FFFF, 'A'); vm_write8(0x3FFFE, 'B');
        if (!strcmp(argv[1], "strncmp_invalid")) { compare(0x3FFFF, 0x3FFFF, 2); return 2; }
        if (compare(0, 0, 0) || compare(0x3FFFF, 0x3FFFE, 2) >= 0 ||
            compare(0x3FFFE, 0x3FFFF, 2) <= 0 || compare(0x3FFFF, 0x3FFFF, 1)) return 6;
        vm_write32(0x31000, 0xA5A5A5A5);
        cellGame_set_title_id(""); call(info, "sys_process_get_paramsfo", 0x31000);
        if ((u32)info.gpr[3] != (u32)CELL_ENOENT || vm_read32(0x31000) != 0xA5A5A5A5) return 2;
        cellGame_set_title_id("TEST00001");
        call(info, "sys_process_get_paramsfo", 0x31000);
        if ((u32)info.gpr[3] != (u32)CELL_ENOENT || vm_read32(0x31000) != 0xA5A5A5A5) return 7;
        u8 opaque[64]{}; std::memcpy(opaque + 1, "TEST00001", 9); opaque[63] = 0x5A;
        if (!ppu_process_set_paramsfo(opaque, sizeof opaque)) return 8;
        for (u64 invalid : {0ull, 0x3FFE0ull, 0x100031000ull}) {
            call(info, "sys_process_get_paramsfo", invalid);
            if ((u32)info.gpr[3] != (u32)CELL_EFAULT) return 3;
        }
        vm_write32(0x30FFC, 0xA5A5A5A5); vm_write32(0x31040, 0xA5A5A5A5);
        call(info, "sys_process_get_paramsfo", 0x31000);
        if (info.gpr[3] || memcmp(vm_base + 0x31000, opaque, sizeof opaque) ||
            vm_read32(0x30FFC) != 0xA5A5A5A5 || vm_read32(0x31040) != 0xA5A5A5A5) return 4;
        vm_shutdown(); std::puts("Verified opaque process parameters, shared LV2/import state and failed-call preservation"); return 0;
    }
    if ((argc==2 || argc==3) && !strcmp(argv[1],"rsxaudio")) {
        if(vm_init()||vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};
        const bool private_device=argc==3 && !strcmp(argv[2],"process");
        u32 device_queues[3]{};
        const u32 foreign_queue=private_device ? sys_event_queue_create_direct(UINT64_C(0x8000FFFFFFFE0000),16) : 0;
        const auto process=private_device ? guest_process_create() : 0;
        vm_write32(0x31000,0xDEADBEEF);
        if(private_device && (!process || !guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000))) return 33;
        auto invoke=[&](u32 number,u64 a,u64 b=0) {
            c.gpr[11]=number;c.gpr[3]=a;c.gpr[4]=b;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        vm_write32(0x31000,0xA5A5A5A5);
        if(invoke(650,UINT64_C(0x100031000))!=(u32)CELL_EFAULT || invoke(650,0x40000)!=(u32)CELL_EFAULT ||
            vm_read32(0x31000)!=0xA5A5A5A5 || invoke(650,0x31000)) return 2;
        const u32 id=vm_read32(0x31000);
        if(!id||invoke(650,0x31004)!=(u32)CELL_EINVAL || ps3_native_guest_range_backed(VM_AUDIO_BASE,4)) return 3;
        if(private_device && (!guest_process_bind(0) || guest_process_destroy(process) ||
           vm_read32(0x31000)!=0xDEADBEEF || invoke(651,id)!=(u32)CELL_ESRCH ||
           invoke(652,id,0x31010)!=(u32)CELL_ESRCH || !guest_process_bind(process))) return 34;
        if(argc==3 && !strcmp(argv[2],"mixer")) { cellAudioInit();return 4; }
        if(argc==3 && !strcmp(argv[2],"unimported")) { vm_read32(VM_AUDIO_BASE);return 5; }
        if(argc==3 && !strcmp(argv[2],"raw-unimported")) {
            const volatile u32 value=*(volatile u32*)(vm_base+VM_AUDIO_BASE);(void)value;return 5;
        }
        vm_write64(0x31010,UINT64_MAX);
        if(invoke(652,id+1,0x31010)!=(u32)CELL_ESRCH || invoke(652,id,UINT64_C(0x100031010))!=(u32)CELL_EFAULT ||
            vm_read64(0x31010)!=UINT64_MAX || invoke(652,id,0x31010)) return 6;
        const u32 address=(u32)vm_read64(0x31010);
        if(address!=VM_AUDIO_BASE || !ps3_native_guest_range_backed(address,0x20000) ||
            ps3_native_guest_range_backed(address+0x1FFFF,2) || vm_read32(address+0x1C6CC)!=0x8000 ||
            vm_read32(address+0x1C6D0)!=0xDEADBEEF || vm_read64(address+0x1C7D0)) return 7;
        vm_write32(address,0x12345678);
        if(invoke(654,id)!=(u32)CELL_ESRCH || vm_read32(address+0x1C004)) return 12;
        if(private_device) {
            if(!foreign_queue) return 36;
            for(u32 port=0;port<3;++port) vm_write32(address+0x1C694+port*0x14,foreign_queue);
            if(invoke(654,id)!=(u32)CELL_ESRCH || vm_read32(address+0x1C004)) return 37;
        }
        for(u32 port=0;port<3;++port) {
            const u32 queue=sys_event_queue_create_direct(UINT64_C(0x8000FFFFFFFF0000)+port,16);
            if(!queue) return 13;
            device_queues[port]=queue;
            vm_write32(address+0x1C694+port*0x14,queue);
        }
        if(invoke(654,id+1)!=(u32)CELL_ESRCH || invoke(654,id)) return 14;
        for(u32 port=0;port<3;++port) {
            const u32 ring=address+0x1C000+port*0x230;
            if(vm_read32(ring+4)!=100 || vm_read32(ring+0x20)!=address+0x18000 ||
               vm_read32(ring) || vm_read32(ring+8) || vm_read64(ring+0x28)) return 15;
            for(u32 entry=0;entry<16;++entry) {
                const u32 dma=vm_read32(ring+0x4C+entry*0x20);
                const u32 offset=port==0?entry*0x1000:0x10000+(port-1)*0x4000+entry*0x400;
                if(dma!=address+offset || !ps3_native_guest_range_backed(dma,port?0x400:0x1000) ||
                   vm_read32(ring+0x30+entry*0x20)) return 16;
            }
        }
        if(argc==3 && (!strcmp(argv[2],"stale-queue") || !strcmp(argv[2],"stale-start"))) {
            if(!strcmp(argv[2],"stale-start") && invoke(656,id)) return 25;
            const u32 queue=vm_read32(address+0x1C694);
            const u64 generation=sys_event_queue_generation(queue);
            c.gpr[3]=queue;c.gpr[4]=0;
            if(sys_event_queue_destroy(&c)) return 20;
            if(sys_event_queue_create_direct(UINT64_C(0x123456789),16)!=queue) return 21;
            if(sys_event_queue_push_generation(queue,generation,7,8,9,10)!=(s32)CELL_ESRCH ||
               g_sys_event_queues[queue-1].count) return 26;
            invoke(!strcmp(argv[2],"stale-start")?657:656,id);return 22;
        }
        if(invoke(656,id+1)!=(u32)CELL_ESRCH || invoke(656,id)) return 17;
        if(private_device || (argc==3 && !strcmp(argv[2],"active"))) {
            for(u32 port=0;port<3;++port) {
                const u32 ring=address+0x1C000+port*0x230;
                vm_write32(ring,port!=1);vm_write32(ring+8,4);vm_write32(ring+0x10,16);
                vm_write64(ring+0x28,123);
                for(u32 entry=0;entry<16;++entry) {
                    const u32 item=ring+0x30+entry*0x20;
                    vm_write32(item,1);vm_write32(item+4,0xCAFE);
                    vm_write64(item+8,123);vm_write64(item+0x10,456);
                    vm_write32(item+0x18,address+entry*0x100);
                }
            }
            if(invoke(657,id)) return 18;
            u64 sources[3]{};
            for(u32 port=0;port<3;++port) {
                const u32 ring=address+0x1C000+port*0x230;
                ppu_context receive{};receive.gpr[3]=vm_read32(address+0x1C694+port*0x14);
                receive.gpr[4]=0x31300;receive.gpr[5]=1;receive.gpr[6]=0x31400;
                if(sys_event_queue_tryreceive(&receive) || vm_read32(0x31400)!=(port!=1)) return 27;
                if(port!=1) {
                    sources[port]=vm_read64(0x31300);
                    if(!sources[port] || vm_read64(0x31308)!=port || vm_read64(0x31310) ||
                       vm_read64(0x31318) || vm_read32(ring+8) || vm_read64(ring+0x28)) return 28;
                } else if(vm_read32(ring+8)!=4 || vm_read64(ring+0x28)!=123) return 29;
                for(u32 entry=0;entry<16;++entry) {
                    const u32 item=ring+0x30+entry*0x20;
                    if(vm_read32(item)!=(port==1) || vm_read32(item+4)!=0xCAFE ||
                       vm_read64(item+8)!=(port==1?123u:0u) || vm_read64(item+0x10)!=(port==1?456u:0u) ||
                       vm_read32(item+0x18)!=address+entry*0x100) return 30;
                }
                if(sys_event_queue_tryreceive(&receive) || vm_read32(0x31400)) return 31;
            }
            if(sources[0]==sources[2] || invoke(658,id)) return 32;
            for(u32 port=0;port<3;++port) vm_write32(address+0x1C000+port*0x230,0);
            // The inactive ring must still be preserved by a later empty start.
            vm_write32(address+0x1C238,0);vm_write64(address+0x1C258,0);
        }
        for(u32 port=0;port<3;++port) {
            vm_write64(address+0x1C7D0+port*0x100,0x123456789ABCDEF0);
            vm_write32(address+0x1C7D8+port*0x100,17);
        }
        if(
           invoke(657,id) || vm_read32(address+0x1C008) || vm_read64(address+0x1C028) ||
           invoke(655,id+1)!=(u32)CELL_ESRCH || invoke(655,id)) return 17;
        for(u32 port=0;port<3;++port)
            if(vm_read64(address+0x1C7D0+port*0x100) || vm_read32(address+0x1C7D8+port*0x100)) return 19;
        if(invoke(653,id,0x40000)!=(u32)CELL_EFAULT || !ps3_native_guest_range_backed(address,4)) return 8;
        vm_write64(0x31010,0x11223344); // Original helper ignores this value.
        if(invoke(653,id,0x31010) || ps3_native_guest_range_backed(address,4)) return 9;
        if(argc==3 && !strcmp(argv[2],"revoked")) { vm_read32(address);return 10; }
        if(argc==3 && !strcmp(argv[2],"raw-revoked")) {
            const volatile u32 value=*(volatile u32*)(vm_base+address);(void)value;return 10;
        }
        if(invoke(652,id,0x31010) || vm_read32(address)!=0x12345678 || invoke(651,id) ||
            ps3_native_guest_range_backed(address,4) || invoke(651,id)!=(u32)CELL_ESRCH ||
            invoke(652,id,0x31010)!=(u32)CELL_ESRCH || invoke(650,0x31000) || vm_read32(0x31000)==id ||
            invoke(651,vm_read32(0x31000))) return 11;
        if(argc==3 && !strcmp(argv[2],"handoff")) {
            ps3_load_prx_modules();c.gpr[1]=0x3FF00;
            vm_write64(0x31200,2);vm_write64(0x31208,8);vm_write64(0x31210,0);vm_write32(0x31218,0x3F800000);
            if(cellAudioInit()) return 23;
            c.gpr[4]=0x31100;call(c,"cellAudioPortOpen",0x31200);
            if(c.gpr[3] || cellAudioPortClose(vm_read32(0x31100)) || cellAudioQuit()) return 23;
            if(invoke(650,0x31000) || invoke(651,vm_read32(0x31000))) return 24;
            puts("Real host audio adapter reopened after original-device revocation, then released output ownership for a new original context");
        }
        if(private_device) {
            for(auto queue:device_queues) {
                c.gpr[3]=queue;c.gpr[4]=0;if(sys_event_queue_destroy(&c)) return 38;
            }
            if(!guest_process_bind(0) || !guest_process_destroy(process) || vm_read32(0x31000)!=0xDEADBEEF) return 35;
            c.gpr[3]=foreign_queue;c.gpr[4]=0;if(sys_event_queue_destroy(&c)) return 39;
        }
        vm_shutdown();puts("RSX Audio LV2 context: initialization bytes, coherent endian output, imported backing, revocation, retention and stale handles verified");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"event_flag_create")) {
        if (vm_init()||vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};
        auto create=[&](u64 out=0x31000,u64 attr=0x31100) {
            c.gpr[11]=82;c.gpr[3]=out;c.gpr[4]=attr;c.gpr[5]=0xFEDCBA9876543210ull;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        vm_write32(0x31000,0xA5A5A5A5);
        vm_write32(0x31100,2);vm_write32(0x31104,0x200);vm_write32(0x31114,0x10000);
        memcpy(vm_base+0x31118,"OwnFlag!",8);
        if (create(UINT64_C(0x100031000))!=(u32)CELL_EFAULT || create(0x31000,0x3FFF0)!=(u32)CELL_EFAULT) return 2;
        vm_write32(0x31114,0);
        if (create()!=(u32)CELL_EINVAL || vm_read32(0x31000)!=0xA5A5A5A5) return 3;
        vm_write32(0x31114,0x10000);
        if (create()) return 4;
        const u32 id=vm_read32(0x31000);const auto& f=g_sys_event_flags[id-1];
        if (!id || f.protocol!=2 || f.type!=0x10000 || f.pattern!=0xFEDCBA9876543210ull || memcmp(f.name,"OwnFlag!",8)) return 5;
        vm_write32(0x31114,0x20000);
        if (create()||vm_read32(0x31000)==id) return 6;
        vm_write32(0x31104,0x100);vm_write32(0x31110,1);vm_write64(0x31108,0x80004D494F323221ull);
        if (create()) return 7;
        const u32 named=vm_read32(0x31000);
        if (create()!=(u32)CELL_EEXIST || vm_read32(0x31000)!=named ||
            g_sys_event_flags[named-1].ipc_key!=0x80004D494F323221ull) return 8;
        vm_write64(0x31108,0);
        if (create()!=(u32)CELL_EINVAL) return 9;
        vm_write32(0x31104,0x200);
        c.gpr[11]=82;c.gpr[3]=0x31000;c.gpr[4]=0x31100;c.gpr[5]=0;lv2_syscall(&c);
        if(c.gpr[3]) return 10;
        const auto combined=vm_read32(0x31000);
        std::atomic<bool> failed{false};std::thread writers[8];
        for(unsigned i=0;i<8;++i) writers[i]=std::thread([&,i] {
            for(unsigned bit=i;bit<64;bit+=8) {
                ppu_context set{};set.gpr[11]=87;set.gpr[3]=combined;set.gpr[4]=UINT64_C(1)<<bit;
                lv2_syscall(&set);if(set.gpr[3]) failed.store(true);
            }
        });
        for(auto& writer:writers) writer.join();
        c.gpr[11]=87;c.gpr[3]=0;c.gpr[4]=UINT64_MAX;lv2_syscall(&c);
        if(failed.load() || g_sys_event_flags[combined-1].pattern!=UINT64_MAX || (u32)c.gpr[3]!=(u32)CELL_ESRCH) return 11;
        c.gpr[11]=87;c.gpr[3]=combined;c.gpr[4]=0;lv2_syscall(&c);
        if(c.gpr[3] || g_sys_event_flags[combined-1].pattern!=UINT64_MAX) return 12;
        std::atomic<bool> ready{false},finish{false};
        std::thread racing_set([&] {
            ready.store(true);
            do {
                ppu_context set{};set.gpr[11]=87;set.gpr[3]=combined;set.gpr[4]=1;lv2_syscall(&set);
                if(set.gpr[3] && (u32)set.gpr[3]!=(u32)CELL_ESRCH) failed.store(true);
            } while(!finish.load());
        });
        while(!ready.load()) std::this_thread::yield();
        c.gpr[11]=83;c.gpr[3]=combined;lv2_syscall(&c);const auto destroyed=c.gpr[3];
        finish.store(true);racing_set.join();
        if(destroyed || failed.load() || g_sys_event_flags[combined-1].active) return 13;
        c.gpr[11]=83;c.gpr[3]=combined;lv2_syscall(&c);
        if((u32)c.gpr[3]!=(u32)CELL_ESRCH) return 14;
        c.gpr[11]=87;c.gpr[3]=combined;c.gpr[4]=1;lv2_syscall(&c);
        if((u32)c.gpr[3]!=(u32)CELL_ESRCH) return 15;
        c.gpr[11]=82;c.gpr[3]=0x31000;c.gpr[4]=0x31100;c.gpr[5]=0x8000000000000000ull;lv2_syscall(&c);
        if(c.gpr[3] || vm_read32(0x31000)!=combined || g_sys_event_flags[combined-1].pattern!=0x8000000000000000ull) return 16;
        vm_shutdown();puts("LV2 event flags: original attributes, concurrent OR/destruction, rejected IDs and slot reuse verified");return 0;
    }
    if(argc==2 && !strcmp(argv[1],"event_flag_processes")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();vm_write32(0x31000,0xDEADBEEF);
        const auto a=guest_process_create(),b=guest_process_create();
        ppu_context c{};
        auto call=[&](u32 n,u64 p,u64 q=0,u64 r=0) {
            c.gpr[11]=n;c.gpr[3]=p;c.gpr[4]=q;c.gpr[5]=r;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        for(auto process:{a,b}) {
            if(!process || !guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000)) return 2;
            vm_write32(0x31100,2);vm_write32(0x31104,0x100);vm_write32(0x31114,0x10000);
            vm_write64(0x31108,UINT64_C(0x80004F776E466C67));vm_write32(0x31110,1);
            vm_write64(0x31118,0x4F776E466C616721ull);
        }
        if(!guest_process_bind(a) || call(82,UINT64_C(0x100031000),0x31100,1)!=(u32)CELL_EFAULT ||
           call(82,0x31000,UINT64_C(0x100031100),1)!=(u32)CELL_EFAULT || call(82,0x31000,0x31100,1)) return 3;
        const u32 id=vm_read32(0x31000);
        if(!id || call(118,id,0) || g_sys_event_flags[id-1].pattern || call(87,id,1) ||
           call(118,id,UINT64_MAX) || g_sys_event_flags[id-1].pattern!=1) return 12;
        if(memcmp(g_sys_event_flags[id-1].name,"OwnFlag!",8) || call(87,id,2) ||
           g_sys_event_flags[id-1].pattern!=3 || !guest_process_bind(b) ||
           call(87,id,4)!=(u32)CELL_ESRCH || call(118,id,0)!=(u32)CELL_ESRCH || call(83,id)!=(u32)CELL_ESRCH) return 4;
        vm_write32(0x31110,2);vm_write64(0x31108,UINT64_C(0x80004F776E466C68));
        vm_write32(0x31000,0xA5A5A5A5);
        if(call(82,0x31000,0x31100,UINT64_MAX)!=(u32)CELL_ESRCH || vm_read32(0x31000)!=0xA5A5A5A5) return 6;
        vm_write64(0x31108,UINT64_C(0x80004F776E466C67));
        if(call(82,0x31000,0x31100,UINT64_MAX)) return 7;
        const u32 imported=vm_read32(0x31000);
        vm_write32(0x31110,3);
        if(!imported || imported==id || call(82,0x31000,0x31100,UINT64_MAX)) return 8;
        const u32 second=vm_read32(0x31000);
        if(call(118,imported,~UINT64_C(1)) || g_sys_event_flags[id-1].pattern!=2 ||
           call(87,second,1) || g_sys_event_flags[id-1].pattern!=3) return 13;
        if(second==imported || g_sys_event_flags[id-1].pattern!=3) return 9;
        if(!guest_process_bind(0) || guest_process_destroy(a) || vm_read32(0x31000)!=0xDEADBEEF ||
           call(87,id,8)!=(u32)CELL_ESRCH || call(83,imported)!=(u32)CELL_ESRCH || !guest_process_bind(a) ||
           call(87,imported,8)!=(u32)CELL_ESRCH || g_sys_event_flags[id-1].pattern!=3 || call(83,id) ||
           call(83,id)!=(u32)CELL_ESRCH || !guest_process_bind(0) || !guest_process_destroy(a) ||
           !guest_process_bind(b) || call(83,imported) || call(87,second,4) ||
           g_sys_event_flags[id-1].pattern!=7 || call(83,second) || g_sys_event_flags[id-1].active ||
           call(83,second)!=(u32)CELL_ESRCH) return 5;
        vm_write32(0x31110,2);
        if(call(82,0x31000,0x31100,8)!=(u32)CELL_ESRCH) return 10;
        vm_write32(0x31110,3);
        if(call(82,0x31000,0x31100,8) || g_sys_event_flags[vm_read32(0x31000)-1].pattern!=8 ||
           call(83,vm_read32(0x31000)) || !guest_process_bind(0) || !guest_process_destroy(b)) return 11;
        puts("Event flag processes: private attributes, bounded pointers, named import/create modes, preserved shared bits, owned handles and retained final references");return 0;
    }
    if(argc==2 && !strcmp(argv[1],"spu_container_group")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();
        ppu_context c{};
        auto call=[&](u32 n,u64 p,u64 q=0,u64 r=0,u64 s=0) {
            c.gpr[11]=n;c.gpr[3]=p;c.gpr[4]=q;c.gpr[5]=r;c.gpr[6]=s;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if(call(169,6,0) || call(324,0x31014,0x100000)) return 2;
        const u32 container=vm_read32(0x31014);
        vm_write32(0x31000,0);vm_write32(0x31004,0);vm_write32(0x31008,4);vm_write32(0x3100C,container+1);
        if(call(170,0x31020,1,100,0x31000)!=(u32)CELL_ESRCH) return 3;
        vm_write32(0x3100C,container);
        if(call(170,0x31020,5,100,0x31000)!=(u32)CELL_ENOMEM || call(170,0x31020,1,15,0x31000)!=(u32)CELL_EINVAL) return 4;
        if(call(170,0x31020,4,100,0x31000) || !vm_read32(0x31020) || call(343,0x31030,container) || vm_read32(0x31034)) return 5;
        if(call(170,0x31024,1,100,0x31000)!=(u32)CELL_ENOMEM) return 6;
        puts("Container SPU groups: saved contexts charged to the named container, ESRCH/ENOMEM/priority bounds");return 0;
    }
    if(argc==2 && (!strcmp(argv[1],"spu_kernel_image") || !strcmp(argv[1],"spu_kernel_image_layout"))) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();
        { ppu_context init{};init.gpr[11]=169;init.gpr[3]=6;lv2_syscall(&init);if(init.gpr[3]) return 1; }
        ppu_context c{};
        auto call=[&](u32 n,u64 p,u64 q=0,u64 r=0,u64 s=0) {
            c.gpr[11]=n;c.gpr[3]=p;c.gpr[4]=q;c.gpr[5]=r;c.gpr[6]=s;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        const u32 elf=0x32000,image=0x31A00;
        vm_write32(elf,0x7F454C46);vm_write32(elf+4,0x01020100);
        vm_write32(elf+16,0x00020017);vm_write32(elf+20,1);vm_write32(elf+24,0x100);vm_write32(elf+28,52);
        vm_write32(elf+40,0x00340020);vm_write32(elf+44,0x00020000);
        const u32 loads[2][8]={{1,0x80,0x100,0x100,16,16,5,16},{1,0x90,0x200,0x200,16,0x30,6,16}};
        for(u32 i=0;i<2;++i) for(u32 j=0;j<8;++j) vm_write32(elf+52+i*32+j*4,loads[i][j]);
        vm_write32(elf+0x80,0xABCDEF01);vm_write32(elf+0x90,0x11223344);
        if(!strcmp(argv[1],"spu_kernel_image_layout")) { vm_write32(elf+52+32+20,0x28); call(157,image,elf,0xA0,0); return 2; }
        for(u32 i=0;i<4;++i) vm_write32(image+i*4,0xA5A5A5A5);
        if(call(157,image,elf,0xA0,1)!=(u32)CELL_EINVAL || call(157,UINT64_C(0x100031A00),elf,0xA0,0)!=(u32)CELL_EFAULT ||
           call(157,image,UINT64_C(0x100032000),0xA0,0)!=(u32)CELL_EFAULT || vm_read32(image)!=0xA5A5A5A5) return 3;
        if(call(157,image,elf,0xA0,0) || vm_read32(image)!=1 || vm_read32(image+4)>>24!=0x22 ||
           vm_read32(image+8) || vm_read32(image+12)) return 4;
        vm_write32(elf+0x80,0);  // the kernel keeps its own copy
        vm_write32(0x31000,9);vm_write32(0x31004,0x31100);vm_write32(0x31008,0);
        vm_write64(0x31100,0x4B65726E656C0000ull);
        if(call(170,0x31020,1,100,0x31000)) return 5;
        const u32 group=vm_read32(0x31020);
        c.gpr[11]=172;c.gpr[3]=0x31024;c.gpr[4]=group;c.gpr[5]=0;c.gpr[6]=image;c.gpr[7]=0x31900;c.gpr[8]=0x31800;
        lv2_syscall(&c);
        const u32 tid=vm_read32(0x31024);
        if(c.gpr[3] || !tid || spu_thread_get_group_id(tid)!=group) return 6;
        vm_write32(0x31B00,1);vm_write32(0x31B04,2);vm_write32(0x31B10,1);vm_write32(0x31B14,1);
        if(call(128,0x31B20,0x31B00,0,8) || call(128,0x31B24,0x31B10,0,8)) return 9;
        const u32 spu_queue=vm_read32(0x31B20),ppu_queue=vm_read32(0x31B24);
        if(call(193,tid,spu_queue+100,7)!=(u32)CELL_ESRCH || call(193,tid+100,spu_queue,7)!=(u32)CELL_ESRCH ||
           call(193,tid,ppu_queue,7)!=(u32)CELL_EINVAL || call(193,tid,spu_queue,0x102107) ||
           call(193,tid,spu_queue,8)!=(u32)CELL_EBUSY || call(193,tid,ppu_queue+0,0x102107)!=(u32)CELL_EINVAL) return 10;
        static spu_context waiter{};
        spu_lifted_thread_desc w{};w.tid=tid;w.group_id=group;w.entry=0x100;
        spu_lifted_thread_setup(&waiter,&w);
        auto serve=[&](u32 spuq) { spu_channel_write(&waiter.ch_out_mbox,spuq);return g_spu_gameos_stop_service && g_spu_gameos_stop_service(&waiter); };
        auto answer=[&](std::initializer_list<u32> words) {
            for(const u32 word:words) if(!spu_channel_has_data(&waiter.ch_in_mbox) || spu_channel_read(&waiter.ch_in_mbox)!=word) return false;
            return !spu_channel_has_data(&waiter.ch_in_mbox);
        };
        if(sys_event_queue_push_by_id(spu_queue,0x11,0x100000022ull,0x33,0x44) || !serve(0x102107) ||
           !answer({0,0x22,0x33,0x44}) || !serve(9) || !answer({(u32)CELL_EINVAL})) return 11;
        std::thread producer([&]{ std::this_thread::sleep_for(std::chrono::milliseconds(50));sys_event_queue_push_by_id(spu_queue,0x11,5,6,7); });
        const bool woke=serve(0x102107);producer.join();
        if(!woke || !answer({0,5,6,7})) return 12;
        if(call(191,tid,ppu_queue,3,33)!=(u32)CELL_EINVAL || call(191,tid,ppu_queue,1,64)!=(u32)CELL_EINVAL ||
           call(191,tid+100,ppu_queue,1,33)!=(u32)CELL_ESRCH || call(191,tid,ppu_queue+100,1,33)!=(u32)CELL_ESRCH ||
           call(191,tid,ppu_queue,1,33)) return 13;
        spu_channel_write(&waiter.ch_out_mbox,0x77);
        if(!g_spu_user_event_hook || !g_spu_user_event_hook(&waiter,(33u<<24)|0x123) || !answer({0}) ||
           call(131,ppu_queue,0x31C00,4,0x31C80) || vm_read32(0x31C80)!=1 ||
           vm_read64(0x31C00)!=UINT64_C(0xFFFFFFFF53505501) || vm_read64(0x31C08)!=tid ||
           vm_read64(0x31C10)!=((UINT64_C(33)<<32)|0x123) || vm_read64(0x31C18)!=0x77) return 14;
        static spu_context deployed{};
        static const uint8_t kernel[32]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0x12,0x34,0x56,0x78};
        const u32 segments[][6]={{1,0x100,16,0,16,0},{2,0x110,16,0,0,0}};
        spu_lifted_thread_desc d{};d.entry=0x100;d.segment_words=&segments[0][0];d.segment_count=2;
        d.source_memory=kernel;d.source_size=32;spu_lifted_thread_setup(&deployed,&d);
        if(spu_ls_read32(&deployed,0x100)!=0x12345678 || spu_ls_read32(&deployed,0x110)) return 7;
        puts("Kernel SPU images: audited import arguments, kernel-owned copy, type-1 initialize and kernel-source deployment; SPU queue binding and blocking receive_event");return 0;
    }
    if(argc==2 && !strcmp(argv[1],"spu_process_groups")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();vm_write32(0x31020,0xDEADBEEF);
        const auto a=guest_process_create(),b=guest_process_create();
        ppu_context c{};const uint8_t control[32]={0x40};
        auto call=[&](u32 n,u64 p,u64 q=0,u64 r=0,u64 s=0) {
            c.gpr[11]=n;c.gpr[3]=p;c.gpr[4]=q;c.gpr[5]=r;c.gpr[6]=s;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        for(auto process:{a,b}) {
            if(!process || !guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000) ||
               !ppu_process_set_control(control,sizeof control)) return 2;
            vm_write32(0x31000,9);vm_write32(0x31004,0x31100);vm_write32(0x31008,0x20A);
            vm_write64(0x31100,0x4F776E417564696Full);vm_write8(0x31108,0);
            vm_write32(0x31020,0xA5A5A5A5);
        }
        if(!guest_process_bind(a) || call(170,UINT64_C(0x100031020),1,6,0x31000)!=(u32)CELL_EFAULT ||
           call(170,0x31020,1,6,UINT64_C(0x100031000))!=(u32)CELL_EFAULT ||
           vm_read32(0x31020)!=0xA5A5A5A5 || call(170,0x31020,1,6,0x31000)) return 3;
        const u32 first=vm_read32(0x31020);
        if(!guest_process_bind(b) || call(171,first)!=(u32)CELL_ESRCH ||
           call(170,0x31020,1,6,0x31000)!=(u32)CELL_EBUSY || vm_read32(0x31020)!=0xA5A5A5A5) return 4;
        if(!guest_process_bind(0) || vm_read32(0x31020)!=0xDEADBEEF || guest_process_destroy(a) ||
           call(171,first)!=(u32)CELL_ESRCH || !guest_process_bind(a) || call(171,first) ||
           call(171,first)!=(u32)CELL_ESRCH || !guest_process_bind(0) || !guest_process_destroy(a)) return 5;
        if(!guest_process_bind(b) || call(170,0x31020,1,6,0x31000)) return 6;
        const u32 second=vm_read32(0x31020);
        if(!second || second==first || call(171,second)) return 7;
        if(!ps3_spu_image_record(0x31600,0x31500) || !guest_process_bind(0) || ps3_spu_image_source_ea(0x31600) ||
           !guest_process_bind(b) || ps3_spu_image_source_ea(0x31600)!=0x31500) return 8;
        ps3_spu_image_forget(0x31600);
        if(ps3_spu_image_source_ea(0x31600) || call(170,0x31020,1,6,0x31000)) return 9;
        const u32 group=vm_read32(0x31020);
        vm_write32(0x31604,0x100);vm_write32(0x31608,0x31700);vm_write32(0x3160C,1);
        vm_write32(0x31700,1);vm_write32(0x31704,0x100);vm_write32(0x31708,16);vm_write32(0x31710,0x31500);
        vm_write32(0x31500,0xABCDEF01);
        auto initialize=[&](u64 out,u64 image,u64 attr,u64 args,u32 id) {
            c.gpr[11]=172;c.gpr[3]=out;c.gpr[4]=id;c.gpr[5]=0;c.gpr[6]=image;c.gpr[7]=attr;c.gpr[8]=args;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if(initialize(UINT64_C(0x100031024),0x31600,0x31900,0x31800,group)!=(u32)CELL_EFAULT ||
           initialize(0x31024,UINT64_C(0x100031600),0x31900,0x31800,group)!=(u32)CELL_EFAULT ||
           initialize(0x31024,0x31600,UINT64_C(0x100031900),0x31800,group)!=(u32)CELL_EFAULT ||
           initialize(0x31024,0x31600,0x31900,UINT64_C(0x100031800),group)!=(u32)CELL_EFAULT ||
           initialize(0x31024,0x31600,0x31900,0x31800,group)) return 10;
        const u32 tid=vm_read32(0x31024);
        if(!tid || spu_thread_get_group_id(tid)!=group) return 11;
        auto configure=[&](u32 id) {
            c.gpr[11]=248;c.gpr[3]=id;c.gpr[4]=0x10F;c.gpr[5]=0x14D5;c.gpr[6]=0x2BC;c.gpr[7]=0xA5A;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if(configure(first)!=(u32)CELL_ESRCH || configure(group) || configure(group)!=(u32)CELL_ESTAT) return 14;
        static spu_context deployed{};
        const u32 segments[][6]={{1,0x100,16,0,0x31500,0},{2,0x110,16,0,0x1234ABCD,0}};
        spu_lifted_thread_desc d{};d.entry=0x100;d.segment_words=&segments[0][0];d.segment_count=2;
        spu_lifted_thread_setup(&deployed,&d);
        if(spu_ls_read32(&deployed,0x100)!=0xABCDEF01 || spu_ls_read32(&deployed,0x11C)!=0x1234ABCD) return 12;
        if(!guest_process_bind(0) || spu_thread_get_group_id(tid) || guest_process_destroy(b)) return 13;
        puts("System SPU processes: private metadata/deployment, full pointer bounds, owned handles/image records, unique physical class and process residency");return 0;
    }
    if ((argc==2 || argc==3) && !strcmp(argv[1],"audio_configure")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        u8 config[16]={2};config[15]=1;
        if(argc==3) {
            u32 option=0,wait=1;
            if(!strcmp(argv[2],"surround")) config[0]=6;
            if(!strcmp(argv[2],"downmixer")) config[15]=2;
            if(!strcmp(argv[2],"option")) option=1;
            if(!strcmp(argv[2],"wait")) wait=2;
            if(!strcmp(argv[2],"probe")) own_audio_output=-1;
            return ps3_native_audio_configure(0,config,option,wait);
        }
        if(ps3_native_audio_configure(0,nullptr,0,1)!=(int32_t)0x8002B242u ||
           ps3_native_audio_configure(2,config,0,1)!=(int32_t)0x8002B242u ||
           ps3_native_audio_configure(1,config,0,1)!=(int32_t)0x8002B245u) return 2;
        for(u8 mode:{1u,0u,1u}) {
            config[15]=mode;
            if(ps3_native_audio_configure(0,config,0,1)) return 3;
            std::array<u8,24> state;state.fill(0xA5);
            if(cellAudioOutGetStateHost(0,0,state.data()) || state[11]!=mode || state[13]!=2 ||
               state[14]!=4 || state[19]!=1 || state[20]!=0xA5) return 4;
            memset(vm_base+0x31000,0xA5,24);
            if(cellAudioOutGetConfiguration(0,(CellAudioOutConfiguration*)(uintptr_t)0x31000,nullptr,0) ||
               vm_read32(0x31000)!=0x02000000 || vm_read32(0x3100C)!=mode || vm_read32(0x31010)!=0xA5A5A5A5u) return 5;
        }
        own_audio_output=0;config[15]=0;
        if(ps3_native_audio_configure(0,config,0,1)!=(int32_t)0x8002B244u) return 6;
        own_audio_output=1;u8 state[20]{};
        if(cellAudioOutGetStateHost(0,0,state) || state[11]!=1) return 7;
        puts("Native stereo configuration: Type A identity policy, shared state/configuration endian ABI, repeat updates and failed endpoint preserves state");return 0;
    }
    if ((argc==2 || argc==3) && !strcmp(argv[1],"audio_device_info")) {
        static_assert(sizeof(CellAudioOutSoundMode)==8);
        static_assert(sizeof(CellAudioOutDeviceInfo)==136);
        static_assert(offsetof(CellAudioOutDeviceInfo,latency)==6);
        static_assert(offsetof(CellAudioOutDeviceInfo,availableModes)==8);
        static_assert(offsetof(CellAudioOutSoundMode,layout)==4);
        std::array<uint8_t,152> bytes;bytes.fill(0xA5);
        auto* info=bytes.data()+8;
        if(argc==3) {
            if(!strcmp(argv[2],"probe")) own_audio_output=-1;
            return ps3_native_audio_device_info(!strcmp(argv[2],"secondary")?1:0,0,info);
        }
        if(ps3_native_audio_device_info(0,0,info)) return 4;
        const u8 expected[136]={2,1,1,0,0,0,0,0,0,2,4,0,0,0,0,1};
        if(memcmp(info,expected,sizeof expected)) return 5;
        for(unsigned i=0;i<8;++i) if(bytes[i]!=0xA5 || bytes[144+i]!=0xA5) return 6;
        bytes.fill(0xA5);
        if(ps3_native_audio_device_info(0,0,nullptr)!=(int32_t)0x8002B242u ||
           ps3_native_audio_device_info(2,0,info)!=(int32_t)0x8002B242u ||
           ps3_native_audio_device_info(0,1,info)!=(int32_t)0x8002B243u ||
           ps3_native_audio_device_info(0,UINT32_MAX,info)!=(int32_t)0x8002B243u) return 1;
        own_audio_output=0;
        if(ps3_native_audio_device_info(0,0,info)!=(int32_t)0x8002B243u) return 2;
        for(auto byte:bytes) if(byte!=0xA5) return 3;
        puts("Audio device info: original 136-byte ABI, virtual analog stereo48, exact endian/layout, errors preserve output and canaries");return 0;
    }
    if ((argc==2 || argc==3) && !strcmp(argv[1],"spu_group_log")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};
        auto call=[&](u64 command,u64 output=0) {
            c.gpr[11]=254;c.gpr[3]=command;c.gpr[4]=output;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        vm_write32(0x31000,0xA5A5A5A5u);
        if(argc==3) {
            if(!strcmp(argv[2],"enable")) return call(0);
            if(!strcmp(argv[2],"initial")) return call(2,0x31000);
            if(!strcmp(argv[2],"reenable")) { if(call(1)) return 2;return call(0); }
            return 3;
        }
        if(call(3,0x31000)!=(u32)CELL_EINVAL || call(UINT32_MAX)!=(u32)CELL_EINVAL ||
           vm_read32(0x31000)!=0xA5A5A5A5u) return 4;
        if(call(1) || call(0x100000001ull,UINT64_MAX) || vm_read32(0x31000)!=0xA5A5A5A5u) return 5;
        if(call(2)!=(u32)CELL_EFAULT || call(2,0x100000000ull)!=(u32)CELL_EFAULT ||
           call(2,0xFFFFFFFE)!=(u32)CELL_EFAULT || call(2,0x20000)!=(u32)CELL_EFAULT) return 6;
        vm_write32(0x31004,0xCAFEBABEu);
        if(call(2,0x31001) || vm_read32(0x31000)!=0xA5000000u || vm_read32(0x31004)!=0x01FEBABEu) return 7;
        const auto other=guest_process_create();
        if(!other || !guest_process_bind(other) || call(1,UINT64_MAX) || !guest_process_bind(0) ||
           !guest_process_destroy(other) || call(2,0x31000) || vm_read32(0x31000)!=1) return 8;
        vm_shutdown();puts("SPU group log: verified disable, session scope, signed command ABI, BE copyout, canaries and errors; enabled producer remains blocked");return 0;
    }
    if((argc==2 || argc==3) && !strcmp(argv[1],"spu_system_workload")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};uint8_t control[32]{};control[0]=0x40;
        if(!ppu_process_set_control(control,sizeof control)) return 2;
        auto call=[&](u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0,u64 f=0,u64 h=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
            c.gpr[7]=f;c.gpr[8]=h;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        auto create=[&](u32 type,u32 count) {
            vm_write32(0x31008,type);return call(170,0x31020,count,128,0x31000);
        };
        if(create(0x20A,1) || call(169,6)) return 3;
        vm_write32(0x31020,0xA5A5A5A5);
        if(create(0x20,1)!=(u32)CELL_EINVAL || vm_read32(0x31020)!=0xA5A5A5A5 ||
           create(0x20,6)) return 4;
        const u32 first=vm_read32(0x31020);
        if(create(0x20,2)!=(u32)CELL_EBUSY || vm_read32(0x31020)!=first ||
           create(0x18,1)!=(u32)CELL_EBUSY || call(169,6) || call(171,first)) return 5;
        if(create(0x20,6)) return 6;
        const u32 next=vm_read32(0x31020);
        if(argc==3) {
            const u32 words[]={0x00000200,0x40200000,0x40200000,0x40200000};
            for(unsigned i=0;i<4;++i) vm_write32(0x31500+i*4,words[i]);
            vm_write32(0x31604,0x100);vm_write32(0x31608,0x31700);vm_write32(0x3160C,1);
            vm_write32(0x31700,1);vm_write32(0x31704,0x100);vm_write32(0x31708,16);vm_write32(0x31710,0x31500);
            // Deliberately reverse logical numbers relative to context slots.
            for(unsigned i=0;i<6;++i)
                if(call(172,0x31024,next,5-i,0x31600,0x31900,0x31800)) return 8;
            if(call(250,UINT32_MAX,0)!=(u32)CELL_ESRCH || call(250,next,0x40)!=(u32)CELL_EINVAL ||
               call(250,next,0x20) || call(250,next,0x100000001ull) || call(250,next,0)) return 9;
            memset(vm_base+0x31B00,0xA5,80);
            if(call(253,UINT32_MAX,UINT64_MAX)!=(u32)CELL_ESRCH ||
               call(253,next,0x3FFF0)!=(u32)CELL_EFAULT ||
               call(253,next,UINT64_C(0x100031B00))!=(u32)CELL_EFAULT ||
               vm_read32(0x31B00)!=0xA5A5A5A5) return 12;
            const u64 before=ppu_timebase_now();
            if(call(253,next,0x31B00)) return 13;
            const u64 first_time=vm_read64(0x31B08),after=ppu_timebase_now();
            if(!(u32)first_time || first_time<before || first_time>after || vm_read32(0x31B40)!=0xA5A5A5A5) return 14;
            for(unsigned i=0;i<64;++i) if((i<8 || i>=16) && vm_read8(0x31B00+i)) return 15;
            if(call(253,next,0x31B00) || vm_read64(0x31B08)<first_time) return 16;
            const auto observer=guest_process_create();
            if(!observer || !guest_process_bind(observer) || call(250,next,1)!=(u32)CELL_ESRCH ||
               call(253,next,0x31B00)!=(u32)CELL_ESRCH || !guest_process_bind(0) || create(0,1)) return 10;
            if(call(250,vm_read32(0x31020),0)!=(u32)CELL_EINVAL ||
               call(253,vm_read32(0x31020),0x31B00)!=(u32)CELL_EINVAL) return 11;
            vm_shutdown();puts("SPU cooperative state: victim slots, clear, mask ABI, verified no-handoff counters, real timebase, bounded copyout and process isolation");return 0;
        }
        if(next==first || call(171,first)!=(u32)CELL_ESRCH || call(171,next) || create(0x18,5)) return 7;
        const u32 exclusive=vm_read32(0x31020);
        if(call(250,UINT32_MAX,0)!=(u32)CELL_ESRCH || call(250,exclusive,0)!=(u32)CELL_EINVAL) return 8;
        vm_shutdown();puts("SPU system workload: N-1 exclusive reservation, singleton, invalid count, coexistence with system audio, destroy and recreate");return 0;
    }
    if ((argc==2 || argc==3) && !strcmp(argv[1],"spu_admission")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};uint8_t control[32]{};control[0]=0x40;
        if(!ppu_process_set_control(control,sizeof control)) return 2;
        auto call=[&](u32 syscall,u64 a,u64 b=0,u64 d=0,u64 e=0,u64 f=0,u64 h=0) {
            c.gpr[11]=syscall;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;c.gpr[7]=f;c.gpr[8]=h;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        auto create=[&](u32 type,u32 count) {
            vm_write32(0x31008,type);
            if(call(170,0x31020,count,type==0x20A?6:127,0x31000)) std::abort();
            return vm_read32(0x31020);
        };
        const auto audio=create(0x20A,1);
        if(call(169,6)) return 3;
        const auto exclusive=create(0x18,5);
        const auto normal=create(0,argc==3?2:1);
        const u32 words[]={(0x00du<<21)|(29u<<7)|7u,(0x10du<<21)|(28u<<7)|7u,0x102u,0x40200000u};
        for(u32 i=0;i<4;++i) vm_write32(0x31500+i*4,words[i]);
        vm_write32(0x31604,0x100);vm_write32(0x31608,0x31700);vm_write32(0x3160C,1);
        vm_write32(0x31700,1);vm_write32(0x31704,0x100);vm_write32(0x31708,16);vm_write32(0x31710,0x31500);
        spu_begin_image(901);spu_register_function(0x100,admission_fixture);spu_begin_image(0);
        const spu_overlay_code_segment code{0x100,16,vm_base+0x31500};
        if(!spu_overlay_register_initial_image(901,&code,1)) return 4;
        u32 threads[7]{};unsigned initialized=0;
        for(auto group:{exclusive,normal}) {
            const unsigned count=group==exclusive?5:argc==3?2:1;
            for(unsigned i=0;i<count;++i) {
                if(call(172,0x31024,group,i,0x31600,0x31900,0x31800)) return 5;
                threads[initialized++]=vm_read32(0x31024);
            }
            if(call(173,group)) return 6;
        }
        while(admission_fixture_entered.load()!=6) std::this_thread::yield();
        if(call(173,audio)!=(u32)CELL_ESTAT) return 7;
        for(unsigned i=0;i<6;++i) if(call(190,threads[i],0)) return 8;
        for(auto group:{exclusive,normal})
            if(call(178,group,0x31028,0x3102C) || vm_read32(0x31028)!=2 || vm_read32(0x3102C)) return 9;
        // An actual completed group releases execution admission for a new run.
        if(call(173,normal)) return 10;
        while(admission_fixture_entered.load()!=7) std::this_thread::yield();
        if(call(190,threads[5],0) || call(178,normal,0x31028,0x3102C)) return 11;
        puts("SPU admission: six actual AOT workers, idle system object excluded, channel waits retain residence, completion releases and restart reacquires");return 0;
    }
    if ((argc == 2 || argc == 3) && !strcmp(argv[1], "spu_system_group")) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};uint8_t control[32]{};
        if (!ppu_process_set_control(control,sizeof(control))) return 2;
        vm_write32(0x31008,0x20A);vm_write32(0x31020,0xA5A5A5A5);
        auto create = [&](u32 count,int32_t priority) {
            c.gpr[11]=170;c.gpr[3]=0x31020;c.gpr[4]=count;c.gpr[5]=(u64)(int64_t)priority;
            c.gpr[6]=0x31000;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if (create(1,6)!=(u32)CELL_EINVAL || vm_read32(0x31020)!=0xA5A5A5A5) return 3;
        control[0]=0x40;if (!ppu_process_set_control(control,sizeof(control))) return 4;
        if (create(2,6)!=(u32)CELL_EINVAL || create(1,-1)!=(u32)CELL_EINVAL || create(1,256)!=(u32)CELL_EINVAL || create(1,6)) return 5;
        const u32 id=vm_read32(0x31020);
        if (!id || id==0xA5A5A5A5 || create(1,6)!=(u32)CELL_EBUSY || vm_read32(0x31020)!=id) return 6;
        if(argc==3 && !strcmp(argv[2],"exclusive_budget")) {
            c.gpr[11]=169;c.gpr[3]=6;c.gpr[4]=0;lv2_syscall(&c);if(c.gpr[3]) return 40;
            vm_write32(0x31008,0x18);
            if(create(5,127)) return 41;
            const auto first=vm_read32(0x31020);
            c.gpr[11]=169;c.gpr[3]=6;c.gpr[4]=0;lv2_syscall(&c);if(c.gpr[3]) return 47;
            c.gpr[11]=169;c.gpr[3]=6;c.gpr[4]=1;lv2_syscall(&c);if((u32)c.gpr[3]!=(u32)CELL_EBUSY) return 48;
            if(create(1,127)!=(u32)CELL_EBUSY || vm_read32(0x31020)!=first) return 42;
            vm_write32(0x31008,0x20A);
            if(create(1,6)!=(u32)CELL_EBUSY) return 46;
            // Saved contexts reserve memory, not simultaneous physical residence.
            vm_write32(0x31008,0);
            c.gpr[11]=352;c.gpr[3]=0x31030;lv2_syscall(&c);if(c.gpr[3]) return 49;
            const u32 available=vm_read32(0x31034);
            if(create(1,127)) return 50;
            const u32 saved=vm_read32(0x31020);
            if(saved==id || saved==first || create(6,127)) return 51;
            c.gpr[11]=352;c.gpr[3]=0x31030;lv2_syscall(&c);
            if(c.gpr[3] || vm_read32(0x31034)!=available-7*0x40000u) return 52;
            puts("SPU reservations: unique system class, five exclusive SPUs, independent saved contexts with real memory accounting and exact limits");return 0;
        }
        // Original clients fill this descriptor without visiting the HLE parser.
        const u32 words[]={(0x00du<<21)|(29u<<7)|7u,(0x10du<<21)|(28u<<7)|7u,0x102u,0x40200000u};
        for (u32 i=0;i<4;++i) vm_write32(0x31500+i*4,words[i]);
        vm_write32(0x31604,0x100);vm_write32(0x31608,0x31700);vm_write32(0x3160C,1);
        vm_write32(0x31700,1);vm_write32(0x31704,0x100);vm_write32(0x31708,16);vm_write32(0x31710,0x31500);
        const bool mailbox_test=argc==3 && !strcmp(argv[2],"mailbox");
        const bool group_exit_test=argc==3 && !strcmp(argv[2],"group_exit");
        spu_begin_image(901);
        if(mailbox_test) spu_register_function(0x100,mailbox_fixture);
        else if(group_exit_test) spu_register_function(0x100,group_exit_fixture);
        else thread_spu_recomp_register();
        spu_begin_image(0);
        const spu_overlay_code_segment code{0x100,16,vm_base+0x31500};
        if (!spu_overlay_register_initial_image(901,&code,1)) return 7;
        if (argc==3 && !strcmp(argv[2],"ambiguous")) {
            spu_begin_image(902);thread_spu_recomp_register();spu_begin_image(0);
            if (!spu_overlay_register_initial_image(902,&code,1)) return 8;
        }
        c.gpr[11]=172;c.gpr[3]=0x31024;c.gpr[4]=id;c.gpr[5]=1;c.gpr[6]=0x31600;c.gpr[7]=0x31900;c.gpr[8]=0x31800;
        lv2_syscall(&c);if(c.gpr[3]) return 9;
        const u32 tid=vm_read32(0x31024);
        // LV2 retains the descriptor copied at initialize, even if the client reuses its storage.
        vm_write32(0x31608,0);vm_write32(0x31710,0xFFFFFFFF);
        if (argc==3 && !strcmp(argv[2],"configuration")) {
            auto configure = [&](u32 group,u64 last) {
                c.gpr[11]=248;c.gpr[3]=group;c.gpr[4]=0x10F;c.gpr[5]=0x14D5;c.gpr[6]=0x2BC;c.gpr[7]=last;
                lv2_syscall(&c);return (u32)c.gpr[3];
            };
            control[0]=0;ppu_process_set_control(control,sizeof(control));
            if (configure(id,0xA5A)!=(u32)CELL_ENOSYS) return 13;
            control[0]=0x40;ppu_process_set_control(control,sizeof(control));
            if (configure(UINT32_MAX,0xA5A)!=(u32)CELL_ESRCH || configure(id,0)!=(u32)CELL_EINVAL ||
                configure(id,0xA5A) || configure(id,0xA5A)!=(u32)CELL_ESTAT) return 14;
        }
        if (argc==3 && !strcmp(argv[2],"mutation")) vm_write32(0x31500,words[0]^1);
        c.gpr[11]=173;c.gpr[3]=id;lv2_syscall(&c);if(c.gpr[3]) return 10;
        if(group_exit_test) {
            auto join=[&]{c.gpr[11]=178;c.gpr[3]=id;c.gpr[4]=0x31028;c.gpr[5]=0x3102C;lv2_syscall(&c);return (u32)c.gpr[3];};
            // The group reports the mailbox status with cause 1.
            if(join() || vm_read32(0x31028)!=1 || vm_read32(0x3102C)!=0xFFFFFFF9u) return 24;
            // The stopped group starts again and the next completion is its own.
            c.gpr[11]=173;c.gpr[3]=id;lv2_syscall(&c);if(c.gpr[3]) return 26;
            c.gpr[11]=190;c.gpr[3]=tid;c.gpr[4]=42;lv2_syscall(&c);if(c.gpr[3]) return 27;
            if(join() || vm_read32(0x31028)!=2 || vm_read32(0x3102C)) return 25;
            puts("SPU group exit: cause 1 with the mailbox status, restartable group");return 0;
        }
        auto read_ls=[&](u64 thread,u64 offset,u64 output,u64 size) {
            c.gpr[11]=182;c.gpr[3]=thread;c.gpr[4]=offset;c.gpr[5]=output;c.gpr[6]=size;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        memset(vm_base+0x31A00,0xA5,24);
        if(read_ls(UINT32_MAX,0x40000,0,4)!=(u32)CELL_EINVAL ||
           read_ls(UINT32_MAX,0x100,0,4)!=(u32)CELL_ESRCH ||
           read_ls(tid,0x101,0x31A08,2)!=(u32)CELL_EINVAL ||
           read_ls(tid,0x100,0x31A08,3)!=(u32)CELL_EINVAL ||
           read_ls(tid,0x100,0x31A08,UINT64_C(0x100000004))!=(u32)CELL_EINVAL ||
           read_ls(tid,0xFFFFFFFF,0x31A08,8)!=(u32)CELL_EINVAL ||
           vm_read64(0x31A08)!=UINT64_C(0xA5A5A5A5A5A5A5A5)) return 15;
        for(u32 size:{1u,2u,4u,8u}) {
            u64 expected=0;for(u32 i=0;i<size;++i) expected=(expected<<8)|vm_base[0x31500+i];
            if(read_ls(tid,UINT64_C(0x100000100),0x31A08,size) || vm_read64(0x31A08)!=expected ||
               vm_read64(0x31A00)!=UINT64_C(0xA5A5A5A5A5A5A5A5) ||
               vm_read64(0x31A10)!=UINT64_C(0xA5A5A5A5A5A5A5A5)) return 16;
        }
        if(read_ls(tid,0x3FFF8,0x31A08,8) || vm_read64(0x31A08) ||
           read_ls(tid,0x100,UINT64_C(0x100031A08),4)!=(u32)CELL_EFAULT ||
           read_ls(tid,0x100,0x3FFFC,4)!=(u32)CELL_EFAULT ||
           read_ls(tid,0x100,0,4)!=(u32)CELL_EFAULT) return 17;
        auto send_mailbox=[&](u64 thread,u64 value) {
            c.gpr[11]=190;c.gpr[3]=thread;c.gpr[4]=value;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if(send_mailbox(UINT32_MAX,1)!=(u32)CELL_ESRCH) return 18;
        if(mailbox_test) {
            while(!mailbox_fixture_context.load()) std::this_thread::yield();
            auto* spu=mailbox_fixture_context.load();
            // Exercise a wrapped queue head, then overflow without a consumer.
            for(unsigned cycle=0;cycle<65;++cycle) {
                for(u32 word=1;word<=5;++word) if(send_mailbox(tid,UINT64_C(0x100000000)+word)) return 19;
                if(spu->ch_in_mbox.count!=4 || !(spu->event_status & 0x10)) return 20;
                for(u32 expected:{1u,2u,3u,5u}) if(spu_channel_read(&spu->ch_in_mbox)!=expected) return 21;
                if(spu->ch_in_mbox.count) return 22;
            }
        }
        if(send_mailbox(tid,42)) return 11;
        mailbox_fixture_release=true;
        c.gpr[11]=178;c.gpr[3]=id;c.gpr[4]=0x31028;c.gpr[5]=0x3102C;lv2_syscall(&c);
        if(c.gpr[3]||vm_read32(0x31028)!=2||vm_read32(0x3102C)) return 12;
        vm_shutdown();puts("Original system SPU: privilege, class reservation and descriptor without HLE parser executed through verified AOT and joined");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"mapper_unmap")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};const uint8_t control[32]{};
        if(!ppu_process_set_control(control,sizeof control)) return 2;
        auto call=[&](u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if(call(352,0x31030)) return 3;
        const u32 before=vm_read32(0x31034);
        const auto producer=guest_process_create(),consumer=guest_process_create();
        u32 reservations[2]{};
        for(unsigned i=0;i<2;++i) {
            if(!guest_process_bind(i?consumer:producer) || !guest_process_map_private(0x30000,0x10000) ||
               !sys_memory_bind_process(0,UINT32_MAX) || !ppu_process_set_control(control,sizeof control) ||
               call(330,0x10000000,0,0,0x31000)) return 4;
            reservations[i]=vm_read32(0x31000);
        }
        const u64 key=UINT64_C(0x80004F574E554D50);
        if(!guest_process_bind(producer) || call(332,key,0x10000,0xC200,0x31010)) return 5;
        const u32 owned=vm_read32(0x31010),source=reservations[0]+0x20000;
        if(call(334,source,owned,0x40000)) return 6;
        vm_write32(source+16,0xA1B2C3D4);
        if(!guest_process_bind(consumer)) return 7;
        vm_write32(0x31020,0xDEADBEEF);
        if(call(329,owned)!=(u32)CELL_ESRCH || call(335,source,0x31020)!=(u32)CELL_EINVAL ||
           vm_read32(0x31020)!=0xDEADBEEF || call(332,key,0x10000,0x200,0x31010)) return 8;
        const u32 imported=vm_read32(0x31010),view=reservations[1],alias=view+0x40000;
        if(imported==owned || call(334,view,imported,0x40000) || call(334,alias,imported,0x40000)) return 9;
        if(call(335,view,0x10)!=(u32)CELL_EFAULT || !guest_process_range_backed(view,0x10000) ||
           vm_read32(view+16)!=0xA1B2C3D4 || call(335,view+1,0x31020)!=(u32)CELL_EINVAL ||
           vm_read32(0x31020)!=0xDEADBEEF || call(329,imported)!=(u32)CELL_EBUSY) return 10;
        // The kernel copies the handle before unmapping, even when output aliases that view.
        if(call(335,view,view+16) || guest_process_range_backed(view,4) || sys_memory_range_backed(view,4) ||
           vm_read32(alias+16)!=imported || !guest_process_bind(producer) || vm_read32(source+16)!=imported) return 11;
        if(call(329,owned)!=(u32)CELL_EBUSY || call(335,source,0x31020) || vm_read32(0x31020)!=owned ||
           sys_memory_range_backed(source,4) || call(329,owned) || call(329,owned)!=(u32)CELL_ESRCH ||
           sys_mmapper_shared_size(owned) || !g_sys_mmapper_shared[owned-1].active || call(331,reservations[0])) return 12;
        if(!guest_process_bind(0) || guest_process_destroy(producer) || call(352,0x31030) ||
           vm_read32(0x31034)!=before-0x10000 || !guest_process_bind(consumer)) return 13;
        if(call(329,imported)!=(u32)CELL_EBUSY || call(335,alias,0x31020) || vm_read32(0x31020)!=imported ||
           call(335,alias,0x31020)!=(u32)CELL_EINVAL || vm_read32(0x31020)!=imported || call(329,imported) ||
           g_sys_mmapper_shared[owned-1].active || call(329,imported)!=(u32)CELL_ESRCH ||
           call(332,key,0x10000,0x200,0x31010)!=(u32)CELL_ESRCH || call(331,reservations[1])) return 14;
        if(call(332,UINT64_C(0xFFFF000000000000),0x10000,0x200,0x31010)) return 16;
        const u32 replacement=vm_read32(0x31010);
        if(replacement==owned || call(329,owned)!=(u32)CELL_ESRCH || call(329,replacement)) return 17;
        if(!guest_process_bind(0) || call(352,0x31030) || vm_read32(0x31034)!=before ||
           !guest_process_destroy(producer) || !guest_process_destroy(consumer)) return 15;
        vm_shutdown();puts("LV2 mapper unmap: process-local handles, exact views, fault preservation, copyout before unmap, aliases and final-reference quota release");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"reservation_running")) {
        // A scheduler reports which threads may run; breaks visit only those.
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        constexpr uint64_t none=UINT64_C(0x100000000);
        static ppu_context contexts[2]{};
        ppu_context& local=contexts[0];
        ppu_resv_register(&local);ppu_resv_resume();
        auto peer_store=[](uint32_t address) {
            std::thread([&] { const uint32_t value=7;ppu_write_coherent(address,&value,sizeof value); }).join();
        };
        local.reserve_addr=0x30040;peer_store(0x300C0);
        if(local.reserve_addr!=0x30040) return 2;
        peer_store(0x30044);
        if(local.reserve_addr!=none) return 3;
        // Losing the permit ends the reservation, as a context switch does.
        local.reserve_addr=0x30040;ppu_resv_suspend();
        if(local.reserve_addr!=none) return 4;
        ppu_resv_resume();local.reserve_addr=0x30040;
        // Stores to a line reachable through a shared view take the lock-free path.
        spu_lockline_lock();spu_coh_mark_shared_range_locked(0x30000,0x10000);spu_lockline_unlock();
        std::thread([] { vm_write32(0x30048,9); }).join();
        if(local.reserve_addr!=none) return 5;
        // Warm the writer's range on a different line. Even a range hit
        // must invalidate either granule of a crossing byte-reversed store.
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        for (uint32_t line : {0x30000u,0x30080u}) {
            local.reserve_addr=line;
            std::thread([] {
                ppu_raw_store(0x30200,0,8);
                ppu_raw_store(0x3007C,UINT64_C(0x0807060504030201),8);
            }).join();
            if(local.reserve_addr!=none || vm_read32(0x3007C)!=0x01020304 ||
               vm_read32(0x30080)!=0x05060708) return 8;
        }
        g_ppu_main_stack_addr=g_ppu_main_stack_size=0;
        // A thread that resumes and reserves either reads the peer's store or loses
        // the reservation to it, however its permit changes interleave with stores.
        std::atomic<bool> stop{false},missed{false};
        std::thread writer([&] { for(uint32_t value=1;!stop;++value) vm_write32(0x30084,value); });
        auto reserve=[&](ppu_context& context,unsigned step) {
            for(unsigned i=0;i<40000 && !missed;++i) {
                if(i%step==0) {ppu_resv_suspend();ppu_resv_resume();}
                context.reserve_addr=0x30080;
                std::atomic_thread_fence(std::memory_order_seq_cst);
                const uint32_t seen=vm_read32(0x30084);
                while(vm_read32(0x30084)==seen) std::this_thread::yield();
                const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(2);
                while(static_cast<volatile uint64_t&>(context.reserve_addr)!=none)
                    if(std::chrono::steady_clock::now()>until) {missed=true;break;}
            }
        };
        std::thread worker([&] {
            ppu_resv_register(&contexts[1]);ppu_resv_resume();reserve(contexts[1],3);ppu_resv_suspend();
        });
        reserve(local,5);worker.join();stop=true;writer.join();
        if(missed) return 6;
        // A second context on one host thread cannot be reported: visit them all.
        static ppu_context second{};ppu_resv_register(&second);
        second.reserve_addr=0x30040;peer_store(0x30040);
        if(second.reserve_addr!=none) return 7;
        vm_shutdown();puts("PPU reservations: running threads, permit loss, shared-view stores and concurrent resumes");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"reservation_zero")) {
        if(vm_init()) return 1;
        const auto owner=guest_process_create(),other=guest_process_create();
        if(!owner || !other || !guest_process_bind(owner) ||
           !guest_process_map_private(0,0x10000) || !guest_process_map_private(0x20000,0x10000)) return 2;
        static ppu_context reservation{};
        const auto saved=g_active_ctx;g_active_ctx=nullptr;
        ppu_resv_register(&reservation);
        // The graphics backend publishes complete 128-byte lines. A full
        // store must invalidate both reservations even for identical bytes.
        static spu_context reader;
        spu_context_init(&reader,0);
        spu_lockline_lock();spu_coh_reserve(&reader,0x20200);
        reader.resv_ea=0x20200;reader.resv_valid=1;spu_lockline_unlock();
        const uint8_t line[128]{};
        reservation.reserve_addr=0x2027C;
        ppu_write_coherent(0x20200,line,sizeof line);
        spu_coh_unregister(&reader);
        if(reservation.reserve_addr!=UINT64_C(0x100000000) || reader.resv_valid ||
           !(reader.event_status&SPU_EVENT_LR)) return 21;
        // A private write invalidates its entire line, even with unchanged
        // bytes, but neither the neighbouring line nor the same VA elsewhere.
        const uint32_t same_line_value=0;
        reservation.reserve_addr=0x2017C;
        ppu_write_coherent(0x20180,&same_line_value,sizeof same_line_value);
        if(reservation.reserve_addr!=0x2017C || !guest_process_bind(other) ||
           !guest_process_map_private(0x20000,0x10000)) return 12;
        ppu_write_coherent(0x20100,&same_line_value,sizeof same_line_value);
        if(reservation.reserve_addr!=0x2017C || !guest_process_bind(owner)) return 13;
        ppu_write_coherent(0x20100,&same_line_value,sizeof same_line_value);
        if(reservation.reserve_addr!=UINT64_C(0x100000000)) return 14;
        spu_lockline_lock();spu_coh_reserve(nullptr,0x40);spu_coh_reserve(nullptr,0x20040);spu_lockline_unlock();
        // Device notifications may cover low VA; the PPU adapter rejects low-EA instructions.
        auto device_write=[&](uint32_t address,uint32_t value) {
            memcpy(guest_process_base()+address,&value,sizeof value);
            spu_lockline_lock();spu_coh_notify_write(address);spu_lockline_unlock();
        };
        // A device has no local PPU to spare. Private reservations in another
        // process and the adjacent granule survive, even at the same VA.
        reservation.reserve_addr=0x2017C;
        if(!guest_process_bind(other)) return 15;
        device_write(0x20104,0);
        if(reservation.reserve_addr!=0x2017C || !guest_process_bind(owner)) return 16;
        device_write(0x20180,0);
        if(reservation.reserve_addr!=0x2017C) return 17;
        device_write(0x20104,0);
        if(reservation.reserve_addr!=UINT64_C(0x100000000)) return 18;
        // A PPU notification must still spare the issuing context only.
        static ppu_context issuer{};
        ppu_resv_register(&issuer);
        issuer.reserve_addr=0x20140;
        reservation.reserve_addr=0x2017C;
        g_active_ctx=&issuer;
        device_write(0x20104,0);
        g_active_ctx=nullptr;
        if(issuer.reserve_addr!=0x20140 || reservation.reserve_addr!=UINT64_C(0x100000000)) return 19;
        device_write(0x20104,0);
        if(issuer.reserve_addr!=UINT64_C(0x100000000)) return 20;
        reservation.reserve_addr=0;
        device_write(0x20040,1);
        if(reservation.reserve_addr!=0) return 3;
        device_write(0x40,2);
        if(reservation.reserve_addr!=UINT64_C(0x100000000)) return 4;
        if(!guest_process_unmap(0,0x10000)) return 5;
        const auto backing=guest_shared_create(0x10000);
        if(!backing || !guest_process_map_shared(backing,0,0,0x10000) ||
           !guest_process_map_shared(backing,0x40000,0,0x10000) || !guest_shared_close(backing)) return 6;
        reservation.reserve_addr=0;
        if(!guest_process_bind(other) || !guest_process_map_private(0,0x10000)) return 7;
        device_write(0x40,3);
        if(reservation.reserve_addr!=0 || !guest_process_bind(owner)) return 8;
        device_write(0x40040,4);
        uint32_t actual;memcpy(&actual,guest_process_base()+0x40,sizeof actual);
        if(reservation.reserve_addr!=UINT64_C(0x100000000) || actual!=4) return 9;
        reservation.reserve_addr=0;
        const uint32_t value=5;
        ppu_write_coherent(0x40040,&value,sizeof value);
        if(reservation.reserve_addr!=UINT64_C(0x100000000)) return 10;
        g_active_ctx=saved;
        if(!guest_process_bind(0) || !guest_process_destroy(owner) || !guest_process_destroy(other)) return 11;
        vm_shutdown();puts("PPU address-zero reservations: unrelated writes, same granule, shared aliases, private processes and bulk notifications");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"mapper_processes")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};const uint8_t control[32]{};
        if(!ppu_process_set_control(control,sizeof control)) return 18;
        ppu_process_set_authority(0x1003);
        auto call=[&](u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0,u64 f=0,u64 g=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;c.gpr[7]=f;c.gpr[8]=g;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if(call(352,0x31030)) return 2;
        const u32 before=vm_read32(0x31034);
        const auto producer=guest_process_create(),consumer=guest_process_create();
        u32 reservations[2]{},objects[2]{};
        for(unsigned i=0;i<2;++i) {
            if(!guest_process_bind(i?consumer:producer) || !guest_process_map_private(0x30000,0x10000) ||
               !sys_memory_bind_process(0,UINT32_MAX) || !ppu_process_set_control(control,sizeof control)) return 3;
            ppu_process_set_authority(i?0x1002:0x1001);
            if(call(330,0x10000000,0,0,0x31000)) return 4;
            reservations[i]=vm_read32(0x31000);
        }
        const u64 key=UINT64_C(0x80004F574E4D454D);
        if(!guest_process_bind(producer) || call(332,key,0x10000,0xC200,0x31010)) return 5;
        objects[0]=vm_read32(0x31010);
        if(call(337,reservations[0],objects[0],0x40000,0x31020)) return 6;
        const u32 source=vm_read32(0x31020);
        vm_write32(source+16,0xA1B2C3D4);
        if(!guest_process_bind(0) || call(330,0x10000000,0,0,0x31000)) return 7;
        const u32 root_reservation=vm_read32(0x31000);
        c.gpr[3]=key;c.gpr[4]=0x10000;c.gpr[5]=0x200;c.gpr[6]=UINT64_C(0x100031010);
        if((u32)sys_mmapper_allocate_shared_memory(&c)!=(u32)CELL_EFAULT) return 17;
        if(call(334,root_reservation,objects[0],0x40000)!=(u32)CELL_ESRCH ||
           call(332,key,0x10000,0xC200,0x31010)!=(u32)CELL_EEXIST ||
           call(332,key,0x20000,0x200,0x31010)!=(u32)CELL_EPERM ||
           call(332,key,0x10000,0x200,0x31010)) return 8;
        const u32 imported=vm_read32(0x31010);
        if(imported==objects[0] || call(332,key,0x10000,0x200,0x31010)!=(u32)CELL_EEXIST ||
           sys_mmapper_shared_size(imported)!=0x10000 || call(337,root_reservation,imported,0x40000,0x31020)) return 9;
        const u32 root_view=vm_read32(0x31020);
        if(vm_read32(root_view+16)!=0xA1B2C3D4 || call(334,root_view+0x20000,imported,0x40000) ||
           call(334,root_view,imported,0x40000)!=(u32)CELL_EBUSY) return 10;
        vm_write32(root_view+0x20014,0x11223344);
        if(vm_read32(root_view+20)!=0x11223344 || call(352,0x31030) || vm_read32(0x31034)!=before-0x10000 ||
           !guest_process_bind(producer) || vm_read32(source+20)!=0x11223344) return 11;
        static ppu_context private_reservation{},root_reservation_context{};
        const auto previous_context=g_active_ctx;
        ppu_resv_register(&private_reservation);
        private_reservation.reserve_addr=source+0x30;
        if(!guest_process_bind(0)) return 19;
        ppu_resv_register(&root_reservation_context);
        root_reservation_context.reserve_addr=root_view+0x20030;g_active_ctx=&root_reservation_context;
        if(!ppu_stwcx32(root_view+0x20030,0,0) || private_reservation.reserve_addr!=UINT64_C(0x100000000) ||
           !guest_process_bind(producer)) return 20;
        g_active_ctx=&private_reservation;
        if(ppu_stwcx32(source+0x30,0,0xBAD)) return 21;
        g_active_ctx=previous_context;private_reservation.reserve_addr=source+0x30;
        static spu_context locked{};spu_context_init(&locked,0xF00D);
        locked.resv_ea=source+0x50;locked.resv_valid=1;
        unsigned wakes=0;spu_coh_watch watch{};
        spu_lockline_lock();spu_coh_reserve(&locked,source+0x50);
        spu_coh_watch_add(&watch,source+0x80,[](void* p){++*static_cast<unsigned*>(p);},&wakes);spu_lockline_unlock();
        const auto losses=g_spu_lr_raise;
        const auto producer_mask=spu_lockline_range(source+0x50,4);
        spu_lockline_release(producer_mask,0);
        if(!guest_process_bind(0)) return 22;
        const auto alias_mask=spu_lockline_range(root_view+0x20050,4);
        spu_lockline_release(alias_mask,0);
        if(alias_mask!=producer_mask) return 41;
        const uint32_t zero=0;
        // A same-value host copy cannot detect a guest reservation loss on its own.
        memcpy(vm_base+root_view+0x20050,&zero,4);
        if(!locked.resv_valid || locked.event_status || private_reservation.reserve_addr!=source+0x30) return 28;
        ppu_write_coherent(root_view+0x20050,&zero,4);
        if(locked.resv_valid || !(locked.event_status & SPU_EVENT_LR) || g_spu_lr_raise!=losses+1 || wakes ||
           private_reservation.reserve_addr!=UINT64_C(0x100000000)) return 23;
        ppu_write_coherent(root_view+0x20080,&zero,4);
        if(wakes!=1 || !guest_process_bind(producer)) return 24;
        locked.event_status=0;locked.resv_ea=0x31080;locked.resv_valid=1;
        spu_lockline_lock();spu_coh_reserve(&locked,0x31080);spu_lockline_unlock();
        if(!guest_process_bind(0)) return 25;
        vm_write32(0x31080,0x1234);
        if(!locked.resv_valid || locked.event_status) return 26;
        spu_lockline_lock();spu_coh_watch_remove(&watch);spu_lockline_unlock();spu_coh_unregister(&locked);
        if(!guest_process_bind(producer)) return 27;
        vm_write64(0x31100,0x1002);vm_write64(0x31108,UINT64_MAX);vm_write64(0x31110,3);
        if(call(339,key+1,0x10000,0x200,0x31100,1,0x31010)) return 12;
        objects[1]=vm_read32(0x31010);
        if(call(337,reservations[0],objects[1],0x40000,0x31020)) return 13;
        const u32 restricted=vm_read32(0x31020);vm_write32(restricted,0x55667788);
        if(!guest_process_bind(0) || call(332,key+1,0x10000,0x200,0x31010)) return 14;
        const u32 denied=vm_read32(0x31010);
        if(call(334,root_view+0x40000,denied,0x40000)!=(u32)CELL_EPERM ||
           sys_memory_range_backed(root_view+0x40000,4) || !guest_process_bind(consumer) ||
           call(334,reservations[1],imported,0x40000)!=(u32)CELL_ESRCH ||
           call(332,key+1,0x10000,0x200,0x31010)) return 15;
        if(call(337,reservations[1],vm_read32(0x31010),0x40000,0x31020) ||
           vm_read32(vm_read32(0x31020))!=0x55667788 || !guest_process_bind(0) ||
           guest_process_destroy(producer) || guest_process_destroy(consumer)) return 16;
        puts("LV2 named memory: owned imports, real aliases, PPU/SPU granules and ABA rejection, scoped notifications, unchanged physical charge and masked ACLs; live references retain processes");return 0;
    }
    if (argc==2 && !strcmp(argv[1],"mapper_lock_line")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();ppu_context c{};
        auto invoke=[&](u32 n,u64 a,u64 b=0,u64 d=0,u64 e=0) {
            c.gpr[11]=n;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        const auto observer=guest_process_create();
        if(!observer) return 2;
        // Access belongs to the reserved region, not the object's handle or
        // its numerical address segment. Check both SPU classes independently.
        for(u64 rights: {0ull,2ull,1ull,8ull,3ull}) {
            c.gpr[3]=0x10000000;c.gpr[4]=rights;c.gpr[5]=0;c.gpr[6]=0x31000;
            // The launch gate deliberately permits only all-access regions.
            // Exercise the LV2 permission query directly for narrower fixtures.
            if(sys_mmapper_allocate_address(&c)) return 3;
            const u32 region=vm_read32(0x31000);
            if(invoke(14,region,2)!=(u32)CELL_EINVAL ||
               invoke(332,UINT64_C(0xFFFF000000000000),0x10000,0x200,0x31004)) return 4;
            const u32 object=vm_read32(0x31004);
            if(invoke(334,region,object,0x40000)) return 5;
            for(u64 flags: {1ull,2ull,3ull}) {
                const u32 expected=(!rights || (rights&flags)==flags) ? 0 : (u32)CELL_EPERM;
                if(invoke(14,region+0x1234,flags)!=expected ||
                   invoke(14,region+0xFFFF,flags)!=expected) return 6;
            }
            if(invoke(14,region,0)!=(u32)CELL_EINVAL ||
               invoke(14,region,UINT64_C(0x100000002))!=(u32)CELL_EINVAL ||
               invoke(14,region+0x10000,2)!=(u32)CELL_EINVAL ||
               !guest_process_bind(observer) || invoke(14,region,2)!=(u32)CELL_EINVAL ||
               !guest_process_bind(0) || invoke(335,region,0x31008) ||
               invoke(14,region,2)!=(u32)CELL_EINVAL || invoke(329,object) || invoke(331,region)) return 7;
        }
        vm_shutdown();puts("LV2 lock-line query: mapper permissions, both SPU classes, boundaries, unmap and process isolation");return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "mapper_search")) {
        if (vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000; g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls(); ppu_context c{};
        auto invoke = [&](u32 number,u64 a,u64 b=0,u64 d=0,u64 e=0) {
            c.gpr[11]=number;c.gpr[3]=a;c.gpr[4]=b;c.gpr[5]=d;c.gpr[6]=e;
            lv2_syscall(&c);return (u32)c.gpr[3];
        };
        if (invoke(330,0x10000000,0,0,0x31000)) return 2;
        const u32 region=vm_read32(0x31000);
        u32 ids[3];
        for (unsigned i=0;i<3;++i) {
            if (invoke(332,UINT64_C(0xFFFF000000000000),i==2 ? 0x100000 : 0x10000,i==2 ? 0x400 : 0x200,0x31004)) return 3;
            ids[i]=vm_read32(0x31004);
        }
        if (invoke(352,0x31010)) return 4;
        const u32 available=vm_read32(0x31014);
        vm_write32(0x31008,0xA5A5A5A5);
        if (invoke(337,region,UINT32_MAX,0x40000,0x31008)!=(u32)CELL_ESRCH ||
            invoke(337,region+0x100000,ids[0],0x40000,0x31008)!=(u32)CELL_EINVAL ||
            invoke(337,region,ids[0],0x40000,UINT64_C(0x100031008))!=(u32)CELL_EFAULT ||
            invoke(337,region,ids[0],0x40000,0x40000)!=(u32)CELL_EFAULT ||
            vm_read32(0x31008)!=0xA5A5A5A5 || sys_memory_range_backed(region,4)) return 5;
        // A fixed mapping and search must consume the same reservation.
        c.gpr[3]=region;c.gpr[4]=ids[0];c.gpr[5]=0x40000;
        if (invoke(334,region,ids[0],0x40000)) return 6;
        vm_write32(region,0x12345678);
        if (invoke(337,region,ids[1],0x40000,0x31008) || vm_read32(0x31008)!=region+0x10000 ||
            invoke(337,region,ids[2],0x40000,0x3100C) || vm_read32(0x3100C)!=region+0x100000 ||
            !sys_memory_range_backed(region+0x10000,0x10000) ||
            !sys_memory_range_backed(region,0x20000) ||
            sys_memory_range_backed(region,0x20001) ||
            !sys_memory_range_backed(region+0x100000,0x100000) || vm_read32(region)!=0x12345678) return 7;
        const u32 large=vm_read32(0x3100C);
        if (vm_read32(large) || vm_read32(large+0xFFFFC)) return 8;
        vm_write32(large+0xFFFFC,0xABCDEF01);
        if (vm_read32(region)!=0x12345678 || vm_read32(large+0xFFFFC)!=0xABCDEF01 ||
            invoke(352,0x31010) || vm_read32(0x31014)!=available) return 9;
        uint8_t control[32]{};const u64 authority=0x1070000500000001ull;
        if (!ppu_process_set_control(control,sizeof(control))) return 10;
        ppu_process_set_authority(authority);
        auto extended = [&](u64 key,u64 input=0x31080,u64 count=1,u64 output=0x31020) {
            c.gpr[11]=339;c.gpr[3]=key;c.gpr[4]=0x10000;c.gpr[5]=0x200;
            c.gpr[6]=input;c.gpr[7]=count;c.gpr[8]=output;lv2_syscall(&c);return (u32)c.gpr[3];
        };
        vm_write64(0x31080,authority);vm_write64(0x31088,UINT64_MAX);vm_write64(0x31090,1);
        vm_write32(0x31020,0xA5A5A5A5);
        if (extended(0x1234,0x31080,0)!=(u32)CELL_EINVAL || extended(0x1234,0x31080,17)!=(u32)CELL_EINVAL ||
            extended(0x1234,0x3FFF8)!=(u32)CELL_EFAULT ||
            extended(0x1234,0x31080,1,UINT64_C(0x100031020))!=(u32)CELL_EFAULT ||
            vm_read32(0x31020)!=0xA5A5A5A5 || extended(0x1234)) return 11;
        const u32 restricted=vm_read32(0x31020);
        vm_write64(0x31090,3);
        if (invoke(337,region,restricted,0x40000,0x31024)!=(u32)CELL_EPERM ||
            extended(0x1234)!=(u32)CELL_EEXIST || extended(0x1235)) return 12;
        const u32 writable=vm_read32(0x31020);
        if (g_sys_mmapper_shared[writable-1].access_count!=1 ||
            g_sys_mmapper_shared[writable-1].access[0].rights!=3 ||
            invoke(337,region,writable,0x40000,0x31024)) return 13;
        vm_write64(0x31090,2);
        if (extended(0x1236)!=(u32)CELL_EPERM) return 14;
        vm_shutdown();puts("LV2 mapper search: object sizes, shared reservation holes, alignment, backing, quota and rejected outputs verified");return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "mapper_named", 12)) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context memory{}; memory.gpr[1] = 0x3FF00;
        auto named = [&](u64 key, u64 size, u64 flags, u64 output = 0x31000) {
            memory.gpr[11] = 332; memory.gpr[3] = key; memory.gpr[4] = size;
            memory.gpr[5] = flags; memory.gpr[6] = output; lv2_syscall(&memory); return (u32)memory.gpr[3];
        };
        const u64 key = 0x123456789ABCDEF0ull;
        vm_write32(0x31000, 0xA5A5A5A5);
        if (!strcmp(argv[1], "mapper_named_pointer")) { named(key, 0x10000, 0xC200, 0x40000); return 2; }
        if (named(key, 0x10000, 0x200) != (u32)CELL_ESRCH || vm_read32(0x31000) != 0xA5A5A5A5) return 3;
        memory.gpr[11] = 352; memory.gpr[3] = 0x31010; lv2_syscall(&memory);
        if (memory.gpr[3]) return 4;
        const u32 available = vm_read32(0x31014);
        if (named(key, 0x10000, 0xC200) || !vm_read32(0x31000)) return 5;
        const u32 id = vm_read32(0x31000);
        if (named(key, 0x10000, 0xC200) != (u32)CELL_EEXIST || vm_read32(0x31000) != id ||
            named(key, 0x10000, 0x200) != (u32)CELL_EEXIST ||
            named(key, 0x20000, 0x200) != (u32)CELL_EPERM ||
            named(key, 0x100000, 0x400) != (u32)CELL_EPERM ||
            named(key, 0x20000, 0xC200) != (u32)CELL_EEXIST ||
            named(key + 1, 0x10000, 0x200) != (u32)CELL_ESRCH) return 6;
        memory.gpr[11] = 352; memory.gpr[3] = 0x31010; lv2_syscall(&memory);
        if (memory.gpr[3] || vm_read32(0x31014) != available - 0x10000) return 7;
        if (named(key + 1, 0x10000, 0x8200) || vm_read32(0x31000) == id) return 8;
        if (named(0xFFFF000000000000ull, 0x10000, 0x200)) return 9;
        const u32 first_anonymous = vm_read32(0x31000);
        if (named(0xFFFF000000000000ull, 0x10000, 0x200) || vm_read32(0x31000) == first_anonymous) return 10;
        if (named(key + 2, 0, 0x8200) != (u32)CELL_EALIGN ||
            named(key + 2, 1, 0x8200) != (u32)CELL_EALIGN ||
            named(key + 2, 0x10000, 0xA200) != (u32)CELL_EINVAL) return 11;
        vm_shutdown(); puts("Verified named mapper creation modes, missing names, geometry errors, quotas and independent anonymous objects"); return 0;
    }
    if (argc == 2 && (!strncmp(argv[1], "rsx_memory", 10) || !strncmp(argv[1], "rsx_context", 11))) {
        if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        lv2_init_syscalls(); ppu_context memory{}; memory.gpr[1] = 0x3FF00;
        auto allocate = [&](u64 handle, u64 address, u64 size) {
            memory.gpr[11] = 668; memory.gpr[3] = handle; memory.gpr[4] = address; memory.gpr[5] = size;
            memory.gpr[6] = !strcmp(argv[1], "rsx_memory_attributes") ? 1 : 0x80000;
            memory.gpr[7] = 0x300000; memory.gpr[8] = 15; memory.gpr[9] = 8;
            lv2_syscall(&memory); return (u32)memory.gpr[3];
        };
        vm_write32(0x31000, 0xA5A5A5A5); vm_write64(0x31010, 0xA5A5A5A5A5A5A5A5ull);
        if (!strcmp(argv[1], "rsx_memory_query")) { allocate(0x31000, 0x31010, 0); return 2; }
        if (!strcmp(argv[1], "rsx_memory_attributes")) { allocate(0x31000, 0x31010, 0x100000); return 2; }
        for (u64 invalid : {0ull, 0xFFFFFFFEull, 0x100031000ull})
            if (allocate(invalid, 0x31010, 0x100000) != (u32)CELL_EFAULT) return 3;
        if (allocate(0x31000, 0x100031010ull, 0x100000) != (u32)CELL_EFAULT ||
            allocate(0x31000, 0x31000, 0x100000) != (u32)CELL_EFAULT) return 4;
        for (u64 invalid : {1ull, 0x100001ull, 0x10100000ull, 0x100000000ull})
            if (allocate(0x31000, 0x31010, invalid) != (u32)CELL_ENOMEM || vm_read32(0x31000) != 0xA5A5A5A5 ||
                vm_read64(0x31010) != 0xA5A5A5A5A5A5A5A5ull) return 5;
        if (allocate(0x31000, 0x31010, 0x200000) || !vm_read32(0x31000)) return 6;
        const u64 local = vm_read64(0x31010);
        if (local > UINT32_MAX || !ps3_native_guest_range_backed((u32)local, 0x200000) ||
            ps3_native_guest_range_backed((u32)local, 0x200001) || vm_read32((u32)local) ||
            vm_read32((u32)local + 0x1FFFFC)) return 7;
        vm_write32((u32)local + 0x1FFFFC, 0xCAFEBABE);
        if (!strncmp(argv[1], "rsx_context", 11)) {
            const u32 handle = vm_read32(0x31000);
            g_ps3_guest_caller = callback;
            cellGcmSetVBlankHandler((CellGcmVBlankHandler)(uintptr_t)0x37000);
            memory.gpr[11] = 675; memory.gpr[3] = 0x31140; memory.gpr[4] = 0; memory.gpr[5] = 8;
            lv2_syscall(&memory);
            if (memory.gpr[3] || vm_read64(0x31140) != VM_RSX_DEVICE_BASE || vm_read32(VM_RSX_DEVICE_BASE + 0x30)) return 32;
            auto context = [&](u64 output, u64 object, u64 flags) {
                memory.gpr[11] = 670; memory.gpr[3] = output;
                memory.gpr[4] = 0x31110; memory.gpr[5] = 0x31120; memory.gpr[6] = 0x31130;
                memory.gpr[7] = object; memory.gpr[8] = flags;
                lv2_syscall(&memory); return (u32)memory.gpr[3];
            };
            vm_write32(0x31100, 0xA5A5A5A5);
            if (ps3_native_guest_range_backed(VM_RSX_CONTEXT_BASE, 4) ||
                context(0x100031100ull, handle, 0) != (u32)CELL_EFAULT ||
                context(0x31110, handle, 0) != (u32)CELL_EFAULT ||
                context(0x31100, handle + 1, 0) != (u32)CELL_EINVAL ||
                vm_read32(0x31100) != 0xA5A5A5A5) return 9;
            if (!strcmp(argv[1], "rsx_context_flags")) { context(0x31100, handle, 0x10); return 2; }
            const u64 mode = !strcmp(argv[1], "rsx_context_masked") ? 0x820 : 0x20;
            const bool display_owner = !strcmp(argv[1], "rsx_context_system_owner");
#ifdef _WIN32
            if (display_owner) _putenv_s("PS3_BOOT_PATH", "/dev_flash/vsh/module/vsh.self");
#else
            if (display_owner) setenv("PS3_BOOT_PATH", "/dev_flash/vsh/module/vsh.self", 1);
#endif
            if (context(0x31100, handle, mode) || !vm_read32(0x31100)) return 10;
            if (vm_read32(VM_RSX_DEVICE_BASE + 0x30) != (display_owner ? 0u : 1u)) return 33;
            if (display_owner) { puts("The original VSH display owner starts without a flip acknowledgement"); return 0; }
            if (!strcmp(argv[1], "rsx_context_multiple")) { context(0x31100, handle, 0); return 2; }
            const u32 driver = VM_RSX_CONTEXT_BASE + 0x100000, reports = driver + 0x100000;
            const u32 queue = vm_read32(driver + 0x12D0);
            if (vm_read64(0x31110) != VM_RSX_CONTEXT_BASE || vm_read64(0x31120) != driver ||
                vm_read64(0x31130) != reports || !ps3_native_guest_range_backed(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE) ||
                ps3_native_guest_range_backed(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE + 1) ||
                vm_read32(driver) != 0x211 || vm_read32(driver + 8) != 0x200000 ||
                vm_read32(driver + 0x2C) != 0x1000 || vm_read32(driver + 0x34) != 0x1400 || vm_read32(driver + 0x54) != mode ||
                vm_read32(driver + 0x12C0) != ((mode & 0x800) ? 0 : UINT32_MAX) ||
                !queue ||
                cellGcm_control_guest_addr() != VM_RSX_CONTEXT_BASE + 0x40 ||
                vm_read64(reports + 0x1400) != UINT64_MAX || vm_read32(reports + 0x1408) ||
                vm_read32(reports + 0x140C) != UINT32_MAX) return 11;
            memory.gpr[11]=669;memory.gpr[3]=handle;lv2_syscall(&memory);
            if(u32(memory.gpr[3])!=u32(CELL_EINVAL) || vm_read32((u32)local+0x1FFFFC)!=0xCAFEBABE) return 312;
            rsx_state state{}; rsx_state_init(&state);
            rsx_backend semaphore_backend{}; semaphore_backend.submit = synthetic_submit;
            if (strcmp(argv[1], "rsx_context_semaphore_backend")) rsx_set_backend(&semaphore_backend);
            synthetic_semaphore_target = reports + 0x20;
            vm_write32(synthetic_semaphore_target, 0xA5A5A5A5);
            vm_write32(VM_HLE_INJECT_BASE + 0x20, 0xA5A5A5A5);
            rsx_process_method(&state, 0x1D6C, 0x20);
            rsx_process_method(&state, 0x1D74, 0x12345678);
            if (vm_read32(reports + 0x20) != 0x12345678 ||
                vm_read32(VM_HLE_INJECT_BASE + 0x20) != 0xA5A5A5A5 || synthetic_semaphore_early || synthetic_submits != 1) return 13;
            synthetic_semaphore_target = 0; synthetic_submits = 0; rsx_set_backend(nullptr);
            if (mode & 0x800) {
                rsx_raise_user_cmd(0x55667788);
                memory.gpr[11] = 130; memory.gpr[3] = queue; memory.gpr[4] = 0x31200; memory.gpr[5] = 1000;
                lv2_syscall(&memory);
                if ((u32)memory.gpr[3] != (u32)CELL_ETIMEDOUT) return 34;
            }
            vm_write32(driver + 0x12C0, 0x80);
            rsx_raise_user_cmd(0x12345678);
            memory.gpr[11] = 130; memory.gpr[3] = queue; memory.gpr[4] = 0x31200; memory.gpr[5] = 1000;
            lv2_syscall(&memory);
            if (memory.gpr[3] || !memory.gpr[4] || memory.gpr[5] || memory.gpr[6] != 0x80 ||
                memory.gpr[7] || vm_read32(driver + 0x12CC) != 0x12345678) return 12;
            const bool report_collision = strstr(argv[1], "_report_consumer_getl_collision") != nullptr;
            memory.gpr[11] = 348; memory.gpr[3] = report_collision ? 0x200000 : 0x100000;
            memory.gpr[4] = 0x400; memory.gpr[5] = 0x31210;
            lv2_syscall(&memory);
            if (memory.gpr[3]) return 14;
            const u32 mapped = vm_read32(0x31210), id = vm_read32(0x31100);
            auto iomap = [&](u64 object, u64 io, u64 ea, u64 size, u64 flags) {
                memory.gpr[11] = 672; memory.gpr[3] = object; memory.gpr[4] = io;
                memory.gpr[5] = ea; memory.gpr[6] = size; memory.gpr[7] = flags;
                lv2_syscall(&memory); return (u32)memory.gpr[3];
            };
            const u64 attributes = !strcmp(argv[1],"rsx_context_iomap_strict") ? 0xF000000000000800ull : 0xE000000000000800ull;
            if (iomap(id + 1, 0, mapped, 0x100000, attributes) != (u32)CELL_EINVAL ||
                iomap(id, 1, mapped, 0x100000, attributes) != (u32)CELL_EINVAL ||
                iomap(id, 0, mapped + 1, 0x100000, attributes) != (u32)CELL_EINVAL ||
                iomap(id, 0, 0x100000000ull + mapped, 0x100000, attributes) != (u32)CELL_EINVAL ||
                iomap(id, 0x10000000, mapped, 0x100000, attributes) != (u32)CELL_EINVAL ||
                iomap(id, 0, mapped, 0x100001, attributes) != (u32)CELL_EINVAL ||
                iomap(id, 0, 0x59900000, 0x100000, attributes) != (u32)CELL_EINVAL || gcm_io_offset_to_ea(0)) return 15;
            if (!strcmp(argv[1], "rsx_context_iomap_flags")) { iomap(id, 0, mapped, 0x100000, 1); return 2; }
            if (iomap(id, 0, mapped, 0x100000, attributes) || gcm_io_offset_to_ea(0xFFFFC) != mapped + 0xFFFFC ||
                gcm_io_offset_to_ea(0x100000) || vm_read64(reports + 0x1000) != UINT64_MAX) return 16;
            if (!strcmp(argv[1],"rsx_context_iomap_coherence")) {
                /* IO-mapped lines stay ordered for SPU line commits; a PPU
                 * store there notifies only reservations and watches. */
                const u32 line=mapped+0x2000,held=mapped+0x2080,watched=mapped+0x2100;
                if(!spu_coh_is_reserved(line) || !spu_coh_is_reserved(held) || spu_coh_line_notified(line)) return 150;
                static spu_context peer{};spu_context_init(&peer,0xF00E);
                peer.resv_ea=held;peer.resv_valid=1;
                spu_lockline_lock();spu_coh_reserve(&peer,held);spu_lockline_unlock();
                if(!spu_coh_line_notified(held) || spu_coh_line_notified(line) || spu_coh_reserve_fast(&peer,line)) return 151;
                const auto losses=g_spu_lr_raise;
                vm_write32(line,0x1234);
                if(!peer.resv_valid || peer.event_status || g_spu_lr_raise!=losses || vm_read32(line)!=0x1234) return 152;
                vm_write32(held+4,0x5678);
                if(peer.resv_valid || !(peer.event_status & SPU_EVENT_LR) || g_spu_lr_raise!=losses+1) return 153;
                unsigned wakes=0;spu_coh_watch watch{};
                spu_lockline_lock();spu_coh_watch_add(&watch,watched,[](void* p){++*static_cast<unsigned*>(p);},&wakes);spu_lockline_unlock();
                vm_write32(watched+4,1);
                if(wakes!=1 || !spu_coh_line_notified(watched)) return 154;
                spu_lockline_lock();spu_coh_watch_remove(&watch);spu_lockline_unlock();spu_coh_unregister(&peer);
                vm_shutdown();
                puts("PPU stores to RSX IO lines notify only reservations and watches");return 0;
            }
            if (!strncmp(argv[1],"rsx_context_prefetch",20)) {
                rsx_backend backend{};backend.submit=synthetic_submit;rsx_set_backend(&backend);
                memset(vm_base+mapped+0x1000,0,128);
                const u32 commands[]={0x40060,0x66616661,0x40064,0x50,0x40068,1,0x40064,0x60,0x4006C,7};
                for(unsigned i=0;i<10;++i) vm_write32(mapped+0x1000+i*4,commands[i]);
                vm_write32(reports+0x50,0);vm_write32(reports+0x60,0);
                cellGcm_syscall_set_fifo(0x1080,0x1000);cellGcm_rsx_process_fifo();
                const bool remap=!strcmp(argv[1],"rsx_context_prefetch_remap");
                if(vm_read32(reports+0x60) || (!remap && vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1080)) return 148;
                if(remap) {
                    memory.gpr[11]=348;memory.gpr[3]=0x100000;memory.gpr[4]=0x400;memory.gpr[5]=0x31230;
                    lv2_syscall(&memory);if(memory.gpr[3]) return 149;
                    const u32 replacement=vm_read32(0x31230);
                    memcpy(vm_base+replacement,vm_base+mapped,0x100000);
                    vm_write32(replacement+0x1024,9);
                    cellGcm_syscall_iounmap(0,0x100000);cellGcm_syscall_iomap(replacement,0,0x100000);
                } else vm_write32(mapped+0x1024,9);
                vm_write32(reports+0x50,1);cellGcm_rsx_process_fifo();
                if(vm_read32(reports+0x60)!=7 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1080) return 148;
                rsx_set_backend(nullptr);vm_shutdown();
                puts("FIFO GET exposes fetched bytes while pending execution retains them across backing reuse");return 0;
            }
            if (!strcmp(argv[1],"rsx_context_read_ahead")) {
                rsx_backend backend{};backend.submit=synthetic_submit;rsx_set_backend(&backend);
                // Lines may be fetched together, but never past a wait, nor a
                // control word that is still ahead.
                memset(vm_base+mapped+0x1000,0,0x400);
                auto put=[&](u32 at,std::initializer_list<u32> words) {
                    for(u32 w:words) {vm_write32(mapped+at,w);at+=4;}
                };
                put(0x1000,{0x40060,0x66616661});
                put(0x1090,{0x40064,0x50,0x40068,1});
                put(0x1120,{0x40064,0x60,0x4006C,7});
                put(0x1200,{0x20001200});                 // branch to itself
                put(0x1290,{0x40064,0x70,0x4006C,5});
                vm_write32(reports+0x50,0);vm_write32(reports+0x60,0);vm_write32(reports+0x70,0);
                const u32 get=VM_RSX_CONTEXT_BASE+0x44;
                cellGcm_syscall_set_fifo(0x1300,0x1000);cellGcm_rsx_process_fifo();
                if(vm_read32(reports+0x60) || vm_read32(get)>0x1100) return 150;
                vm_write32(mapped+0x112C,9);              // behind the wait
                vm_write32(reports+0x50,1);cellGcm_rsx_process_fifo();
                if(vm_read32(reports+0x60)!=9 || vm_read32(reports+0x70) || vm_read32(get)!=0x1200) return 151;
                vm_write32(mapped+0x129C,6);              // behind the branch
                vm_write32(mapped+0x1200,0);cellGcm_rsx_process_fifo();
                if(vm_read32(reports+0x70)!=6 || vm_read32(get)!=0x1300) return 152;
                rsx_set_backend(nullptr);vm_shutdown();
                puts("FIFO read-ahead stops at waits and control words, and GET follows the executing line");return 0;
            }
            if (!strncmp(argv[1],"rsx_context_acquire",19)) {
                rsx_backend backend{};backend.submit=synthetic_submit;rsx_set_backend(&backend);
                const bool primitive=!strcmp(argv[1],"rsx_context_acquire_primitive");
                const bool host=primitive || !strcmp(argv[1],"rsx_context_acquire_host");
                if(host) cellGcm_register_rsx_host();
                auto pump=host ? cellGcm_host_process_fifo : cellGcm_rsx_process_fifo;
                const u32 commands[]={0x40060,0x66616661,0x40064,0x50,
                    0x40000000u|(2u<<18)|0x68,1,2,0x40064,0x60,0x4006C,7};
                for (unsigned i=0;i<11;++i) vm_write32(mapped+0x1000+i*4,commands[i]);
                vm_write32(reports+0x50,0);vm_write32(reports+0x60,0);
                cellGcm_syscall_set_fifo(0x102C,0x1000);pump();
                if (vm_read32(reports+0x60) || vm_read32(VM_RSX_CONTEXT_BASE+0x44)<0x1018 ||
                    vm_read32(VM_RSX_CONTEXT_BASE+0x44)>0x102C) return 147;
                vm_write32(reports+0x50,1);pump();
                if (vm_read32(reports+0x60) || vm_read32(VM_RSX_CONTEXT_BASE+0x44)<0x101C ||
                    vm_read32(VM_RSX_CONTEXT_BASE+0x44)>0x102C) return 147;
                if (!strcmp(argv[1],"rsx_context_acquire_replace")) vm_write32(mapped+0x1018,3);
                vm_write32(reports+0x50,2);
                if (host) {
                    // An expired scanout deadline must not consume the acquired
                    // packet, advance GET or release the following label.
                    u64 edge = 0;
                    const u64 epoch = ppu_timebase_now();
                    if (cellGcmVideoNext(epoch, &edge)) return 148;
                    const u32 get = vm_read32(VM_RSX_CONTEXT_BASE+0x44);
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    pump();
                    if (vm_read32(reports+0x60) || vm_read32(VM_RSX_CONTEXT_BASE+0x44) != get)
                        return 149;
                    const u64 through = ppu_timebase_now() + 2 * 1331330ull;
                    while (cellGcmVideoNext(through, &edge)) cellGcmVideoTick(edge);
                }
                pump();
                if (vm_read32(reports+0x60)!=7 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x102C) {
                    fprintf(stderr,"Pending acquire did not resume: GET=%08X label=%u result=%u\n",
                        vm_read32(VM_RSX_CONTEXT_BASE+0x44),vm_read32(reports+0x50),vm_read32(reports+0x60));
                    return 147;
                }
                if (primitive) {
                    // Cross the scanout deadline between BEGIN and END. A
                    // context switch there would submit only part of the draw.
                    unsigned draws=0;
                    backend.userdata=&draws;
                    backend.draw_arrays=[](void* user,u32,u32,u32) {
                        if (++*static_cast<unsigned*>(user)==1)
                            std::this_thread::sleep_for(std::chrono::milliseconds(75));
                    };
                    u32 cursor=0x1200;
                    auto emit=[&](u32 method,u32 value) {
                        vm_write32(mapped+cursor,(1u<<18)|method);
                        vm_write32(mapped+cursor+4,value);cursor+=8;
                    };
                    emit(NV4097_SET_BEGIN_END,5);
                    for (unsigned i=0;i<130;++i) emit(NV4097_DRAW_ARRAYS,(2u<<24)|i*3);
                    emit(NV4097_SET_BEGIN_END,0);
                    emit(NV4097_SET_BEGIN_END,5);
                    emit(NV4097_DRAW_ARRAYS,2u<<24);
                    emit(NV4097_SET_BEGIN_END,0);
                    cellGcm_syscall_set_fifo(cursor,0x1200);
                    auto advance_video=[] {
                        u64 next=0;
                        const u64 horizon=ppu_timebase_now()+2*1331330ull;
                        while (cellGcmVideoNext(horizon,&next)) cellGcmVideoTick(next);
                    };
                    // GET includes prefetched words. Count actual draws to
                    // distinguish fetching the next primitive from issuing it.
                    advance_video();pump();
                    if (draws!=130) {
                        fprintf(stderr,"RSX deadline expected 130 draws, got %u\n",draws);
                        return 150;
                    }
                    advance_video();pump();
                    if (draws!=131 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=cursor) return 151;
                }
                rsx_set_backend(nullptr);vm_shutdown();
                puts("Multiple pending acquires resume without replaying prior arguments or refetching their captured bytes");return 0;
            }
            if (!strncmp(argv[1],"rsx_context_report_round",24)) {
                const u32 taskset=0x33000,spurs=0x32000,target=mapped+0x2000;
                const bool expired=strstr(argv[1],"expired")!=nullptr;
                char ring[40];snprintf(ring,sizeof ring,"%X,1",target);
#ifdef _WIN32
                _putenv_s("GCM_REPORT_SPU_HOLD_MS",expired?"1":"2000");_putenv_s("GCM_ROUND_RING",ring);
#else
                setenv("GCM_REPORT_SPU_HOLD_MS",expired?"1":"2000",1);setenv("GCM_ROUND_RING",ring,1);
#endif
                vm_write64(taskset+0x60,spurs);vm_write32(taskset+0x30,0x80000000);
                ps3_native_spurs_observe_taskset(taskset,spurs,1);
                if(strstr(argv[1],"scope")) {
                    vm_write64(0x34060,spurs);vm_write32(0x34030,0x80000000);
                    ps3_native_spurs_observe_taskset(0x34000,spurs,1);
                }
                memset(vm_base+target,0xA5,64);synthetic_report_target=0;
                rsx_backend backend{};backend.report=synthetic_report;rsx_set_backend(&backend);
                // First ordinary report must complete; the second waits in the same NI packet.
                const u32 words[]={0x401A8,0xBAD68000,0x40081800,0x01002010,0x01002000};
                for(unsigned i=0;i<5;++i) vm_write32(mapped+0x1000+i*4,words[i]);
                vm_write32(VM_RSX_CONTEXT_BASE+0x44,0x1000);
                vm_write32(VM_RSX_CONTEXT_BASE+0x40,0x1014);cellGcm_rsx_process_fifo();
                if(synthetic_report_calls!=1 || vm_read32(target+12)!=0xA5A5A5A5 ||
                    vm_read32(VM_RSX_CONTEXT_BASE+0x44)>0x1014) return 160;
                if(expired) {std::this_thread::sleep_for(std::chrono::milliseconds(10));cellGcm_rsx_process_fifo();return 161;}
                // Neither arguments already executed nor the deferred report may be refetched.
                vm_write32(mapped+0x100C,0x01002030);vm_write32(mapped+0x1010,0x01002020);
                vm_write32(taskset+0x50,0x80000000);cellGcm_rsx_process_fifo();
                if(synthetic_report_calls!=2 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1014 ||
                    vm_read64(target)!=0x12345678ABCDEF01ull || vm_read32(target+8)!=0x89ABCDEF ||
                    vm_read32(target+12) || vm_read32(target+32)!=0xA5A5A5A5 || vm_read32(target+48)!=0xA5A5A5A5) return 162;
                vm_write32(taskset+0x50,0);vm_write32(mapped+0x1014,0x41800);vm_write32(mapped+0x1018,0x01002000);
                vm_write32(VM_RSX_CONTEXT_BASE+0x40,0x101C);cellGcm_rsx_process_fifo();
                if(synthetic_report_calls!=2) return 163;
                vm_write32(taskset+0x50,0x80000000);cellGcm_rsx_process_fifo();
                if(synthetic_report_calls!=3 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x101C) return 163;
                puts("Original-SPURS report coordination: ordinary reports bypass, selected reports defer before any flip, captured bytes resume once");return 0;
            }
            if (!strncmp(argv[1],"rsx_context_report_consumer",27)) {
                const u32 taskset=0x33000,spurs=0x32000;
                const bool stale=strstr(argv[1],"stale")!=nullptr;
                const bool failed=strstr(argv[1],"failed")!=nullptr;
                const bool recreated=strstr(argv[1],"recreated")!=nullptr;
                const bool expired=strstr(argv[1],"expired")!=nullptr;
                const bool staggered=strstr(argv[1],"staggered")!=nullptr;
                const bool early=strstr(argv[1],"staggered_early")!=nullptr;
                const bool renewed=strstr(argv[1],"staggered_early_renewed")!=nullptr;
                vm_write64(taskset+0x60,spurs);vm_write32(taskset+0x30,0xC0000000);
                vm_write32(taskset+0x50,staggered?0xC0000000:0x80000000);
                ps3_native_spurs_observe_taskset(taskset,spurs,1);
                rsx_backend backend{};backend.report=synthetic_report;rsx_set_backend(&backend);
                const u32 words[]={0x401A8,0xBAD68000,0x41800,0x01002010,0x41800,0x01002300};
                for(unsigned i=0;i<6;++i) vm_write32(mapped+0x1000+i*4,words[i]);
                vm_write32(VM_RSX_CONTEXT_BASE+0x44,0x1000);
                vm_write32(VM_RSX_CONTEXT_BASE+0x40,0x1010);cellGcm_rsx_process_fifo();
                if(synthetic_report_calls!=1 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1010) return 164;
                static spu_context c{};spu_context_init(&c,7);
                auto read=[&](u32 offset) {
                    c.mfc_lsa=0x8000;c.mfc_eal=mapped+offset;c.mfc_size=16;
                    if(strstr(argv[1],"getl")) {
                        spu_ls_write32(&c,0x7000,16);
                        spu_ls_write32(&c,0x7004,c.mfc_eal);
                        c.mfc_eal=0x7000;c.mfc_size=8;
                        spu_wrch(&c,MFC_Cmd,spu_splat_u32(MFC_GETL_CMD));
                        return;
                    }
                    const u32 command=strstr(argv[1],"getb") ? MFC_GETB_CMD :
                        strstr(argv[1],"getf") ? MFC_GETF_CMD : MFC_GET_CMD;
                    spu_wrch(&c,MFC_Cmd,spu_splat_u32(command));
                };
                const bool workload=strstr(argv[1],"_workload")!=nullptr;
                const bool switched=strstr(argv[1],"_switch")!=nullptr;
                const bool other_owner=strstr(argv[1],"_other_owner")!=nullptr;
                const bool reread=strstr(argv[1],"_reread")!=nullptr;
                if(workload) {
                    spu_ls_write32(&c,0x1C4,spurs);
                    spu_ls_write32(&c,0x1DC,4);
                }
                if(report_collision) {
                    // Toggling bits 20 and 8 leaves the folded report key unchanged.
                    // Identical bytes at that other address cannot signal a report.
                    const u32 alias=(mapped+0x2010)^0x100100;
                    if(alias<mapped || alias+16>mapped+0x200000) return 211;
                    memcpy(vm_base+alias,vm_base+mapped+0x2010,16);
                    read(alias-mapped);
                } else {
                    if(stale) vm_write32(mapped+0x201C,1);
                    read(0x2010);
                    if(stale) vm_write32(mapped+0x201C,0);
                }
                if(switched) spu_ls_write32(&c,0x1DC,12);
                if(other_owner) spu_ls_write32(&c,0x1C4,spurs+128);
                if(reread) read(0x2010);
                c.mfc_lsa=0x9000;c.mfc_eal=taskset;c.mfc_size=128;
                spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xD0));
                c.ls[0x9040]=staggered?0xC0:0x80;
                if(failed) c.resv_valid=0;
                spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xB4));
                if(bool(c.atomic_stat)!=failed || vm_read32(taskset+0x40)!=(failed?0:staggered?0xC0000000:0x80000000)) return 165;
                if(early) {
                    // Task two finishes before the first report poll. A new
                    // unrelated job must not inherit its old dependency.
                    spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xD0));
                    c.ls[0x9040]=0x80;
                    spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xB4));
                    if(c.atomic_stat) return 177;
                    if(renewed) {
                        // A fresh observed signal really does need a second wait.
                        read(0x2010);
                        c.mfc_lsa=0x9000;c.mfc_eal=taskset;c.mfc_size=128;
                        spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xD0));
                        c.ls[0x9040]=0xC0;
                        spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xB4));
                        if(c.atomic_stat) return 178;
                    } else vm_write32(taskset+0x50,0x80000000);
                }
                if(recreated) {
                    ps3_native_spurs_observe_taskset(taskset,spurs,0);
                    ps3_native_spurs_observe_taskset(taskset,spurs,1);
                }
                vm_write32(VM_RSX_CONTEXT_BASE+0x40,0x1018);
                cellGcm_rsx_process_fifo();
                // Switching workload leaves the task signal intact but
                // cannot hold the next report without a read of its own.
                if(((switched && !other_owner) || report_collision) && !reread) {
                    if(synthetic_report_calls!=2 || vm_read32(taskset+0x40)!=0x80000000) return 180;
                } else if(!stale && !failed && !recreated) {
                    if(staggered && !early) {
                        // The second recipient finishes, then takes unrelated work
                        // before the first recipient finishes its report.
#ifdef _WIN32
                        // Only the Windows FIFO walker exposes a kick event.
                        const HANDLE kick=(HANDLE)cellGcm_fifo_kick_event();
                        if(!kick) return 170;
                        (void)WaitForSingleObject(kick,0);
#endif
                        auto finish=[&](u32 ea,bool fail) {
                            c.mfc_lsa=0x9000;c.mfc_eal=ea;c.mfc_size=128;
                            spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xD0));
                            c.ls[0x9040]=0x80;
                            if(fail) c.resv_valid=0;
                            spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xB4));
                            return bool(c.atomic_stat)==fail;
                        };
                        // The same address in another process must not wake our waiter.
                        const auto owner=guest_process_current(),other=guest_process_create();
                        if(!other || !guest_process_bind(other) ||
                           !guest_process_map_private(0x30000,0x10000)) return 173;
                        vm_write32(taskset+0x30,0xC0000000);
                        vm_write32(taskset+0x40,0xC0000000);
                        vm_write32(taskset+0x50,0xC0000000);
                        if(!finish(taskset,false)) return 174;
#ifdef _WIN32
                        if(WaitForSingleObject(kick,0)!=WAIT_TIMEOUT) return 174;
#endif
                        const auto child_flags=vm_read32(taskset+0x40);
                        if(!guest_process_bind(owner) || !guest_process_destroy(other)) return 175;
                        if(child_flags!=0x80000000 || vm_read32(taskset+0x40)!=0xC0000000) {
                            std::fprintf(stderr,"taskset flags child=%08X owner=%08X\n",child_flags,vm_read32(taskset+0x40));
                            return 176;
                        }
                        vm_write32(0x34030,0xC0000000);
                        vm_write32(0x34040,0xC0000000);
                        vm_write32(0x34050,0xC0000000);
                        if(!finish(0x34000,false) || !finish(taskset,true)) return 171;
#ifdef _WIN32
                        if(WaitForSingleObject(kick,0)!=WAIT_TIMEOUT) return 171;
#endif
                        if(!finish(taskset,false)) return 172;
#ifdef _WIN32
                        if(WaitForSingleObject(kick,0)!=WAIT_OBJECT_0) return 172;
#endif
                        if(vm_read32(taskset+0x40)!=0x80000000) return 172;
                        cellGcm_rsx_process_fifo();
                        if(synthetic_report_calls!=1) return 169;
                        vm_write32(taskset+0x50,0x80000000);
                    }
                    read(0x2010); // Even the signalling SPU must remain runnable.
                    cellGcm_rsx_process_fifo();
                    if(synthetic_report_calls!=1 || vm_read32(taskset+0x40)!=(renewed?0xC0000000:0x80000000) ||
                       vm_read64(mapped+0x2300)==0x12345678ABCDEF01ull) return 166;
                    if(expired) std::this_thread::sleep_for(std::chrono::milliseconds(300));
                    else {
                        if(renewed) {
                            vm_write32(taskset+0x40,0x40000000);
                            cellGcm_rsx_process_fifo();
                            if(synthetic_report_calls!=1) return 179;
                        }
                        const u32 zero=0;ppu_write_coherent(taskset+0x40,&zero,4);
                    }
                    cellGcm_rsx_process_fifo();
                    if(ps3_native_spurs_round_busy(nullptr,nullptr)!=(expired?2:renewed?0:1) ||
                       vm_read32(taskset+0x40)!=(expired?0x80000000:0)) return 167;
                }
                read(0x2300);
                if(synthetic_report_calls!=2 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1018 ||
                   vm_read64(mapped+0x2300)!=0x12345678ABCDEF01ull ||
                   memcmp(c.ls+0x8000,vm_base+mapped+0x2300,16)) return 168;
                return 0;
            }
            if (!strcmp(argv[1],"rsx_context_report_bystander")) {
                // While the tasks one report signalled still run, a report known to signal
                // nothing passes; one that signalled before, or is new, waits for them.
                const u32 taskset=0x33000,spurs=0x32000;
                vm_write64(taskset+0x60,spurs);vm_write32(taskset+0x30,0x80000000);vm_write32(taskset+0x50,0x80000000);
                ps3_native_spurs_observe_taskset(taskset,spurs,1);
                rsx_backend backend{};backend.report=synthetic_report;rsx_set_backend(&backend);
                const u32 words[]={0x401A8,0xBAD68000,0x41800,0x01002300,0x41800,0x01002010,
                    0x41800,0x01002300,0x41800,0x01002010,0x41800,0x01002400};
                for(unsigned i=0;i<12;++i) vm_write32(mapped+0x1000+i*4,words[i]);
                auto run=[](u32 put) { vm_write32(VM_RSX_CONTEXT_BASE+0x40,put);cellGcm_rsx_process_fifo(); };
                vm_write32(VM_RSX_CONTEXT_BASE+0x44,0x1000);run(0x1018);
                if(synthetic_report_calls!=2) return 170;
                static spu_context c{};spu_context_init(&c,7);
                auto signal=[&] {
                    c.mfc_lsa=0x8000;c.mfc_eal=mapped+0x2010;c.mfc_size=16;spu_wrch(&c,MFC_Cmd,spu_splat_u32(MFC_GET_CMD));
                    c.mfc_lsa=0x9000;c.mfc_eal=taskset;c.mfc_size=128;spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xD0));
                    c.ls[0x9040]=0x80;spu_wrch(&c,MFC_Cmd,spu_splat_u32(0xB4));
                };
                const u32 zero=0;signal();
                if(c.atomic_stat || vm_read32(taskset+0x40)!=0x80000000) return 171;
                run(0x1020);
                if(synthetic_report_calls!=3 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1020) return 172;
                run(0x1028);
                if(synthetic_report_calls!=3) return 173;
                ppu_write_coherent(taskset+0x40,&zero,4);run(0x1028);
                if(synthetic_report_calls!=4) return 174;
                signal();run(0x1030);
                if(c.atomic_stat || synthetic_report_calls!=4) return 175;
                ppu_write_coherent(taskset+0x40,&zero,4);run(0x1030);
                return synthetic_report_calls==5 && vm_read32(VM_RSX_CONTEXT_BASE+0x44)==0x1030 ? 0 : 176;
            }
            if (!strcmp(argv[1],"rsx_context_report_publication")) {
                synthetic_report_target = mapped + 0x2000;
                memset(vm_base + synthetic_report_target, 0xA5, 16);
                struct Publication { unsigned wakes; bool torn; bool early_cursor; } observed{};
                spu_coh_watch watch{};
                spu_lockline_lock();
                spu_coh_watch_add(&watch, synthetic_report_target, [](void* opaque) {
                    auto& result = *static_cast<Publication*>(opaque);
                    ++result.wakes;
                    if (!vm_read32(synthetic_report_target + 12) &&
                        (vm_read64(synthetic_report_target) != 0x12345678ABCDEF01ull ||
                         vm_read32(synthetic_report_target + 8) != 0x89ABCDEF)) result.torn = true;
                }, &observed);
                spu_lockline_unlock();
                rsx_backend backend{}; backend.userdata=&observed;
                backend.report=[](void* user,u32 method,u32 argument,u64* timestamp,u32* value) {
                    if (vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1010)
                        static_cast<Publication*>(user)->early_cursor=true;
                    return synthetic_report(nullptr,method,argument,timestamp,value);
                };
                rsx_set_backend(&backend);
                vm_write32(mapped + 0x1000, 0x40000 | 0x1A8);
                vm_write32(mapped + 0x1004, 0xBAD68000);
                vm_write32(mapped + 0x1008, 0x40000 | 0x1800);
                vm_write32(mapped + 0x100C, 0x01002000);
                vm_write32(VM_RSX_CONTEXT_BASE + 0x44, 0x1000);
                vm_write32(VM_RSX_CONTEXT_BASE + 0x40, 0x1010);
                cellGcm_rsx_process_fifo();
                spu_lockline_lock(); spu_coh_watch_remove(&watch); spu_lockline_unlock();
                if (!observed.wakes || observed.torn || synthetic_report_early ||
                    vm_read64(synthetic_report_target) != 0x12345678ABCDEF01ull ||
                    vm_read32(synthetic_report_target + 8) != 0x89ABCDEF ||
                    vm_read32(synthetic_report_target + 12)) return 143;
                if (observed.early_cursor) return 146;
                return 0;
            }
            if (!strcmp(argv[1],"rsx_context_snapshot_vp")) {
                struct Snapshot {
                    rsx_state state{};
                    std::atomic<unsigned> clears{0};
                    std::atomic<bool> start{false}, half{false}, done{false};
                } observed;
                rsx_backend backend{}; backend.userdata=&observed;
                backend.set_render_target=[](void* user,const rsx_state* state) {static_cast<Snapshot*>(user)->state=*state;};
                backend.clear=[](void* user,u32,u32,float,u8) {
                    auto& s=*static_cast<Snapshot*>(user);
                    if (!s.clears.fetch_add(1)) {
                        s.start.store(true);
                        while (!s.half.load()) std::this_thread::yield();
                    } else s.done.store(true);
                };
                backend.submit=[](void*) {return 1;};
                rsx_set_backend(&backend);
                vm_write32(mapped+0x1000,0x40000|NV4097_CLEAR_SURFACE);vm_write32(mapped+0x1004,0);
                vm_write32(mapped+0x1008,(16u<<18)|NV4097_SET_TRANSFORM_PROGRAM);
                for (unsigned i=0;i<16;++i) vm_write32(mapped+0x100C+i*4,0x11111111);
                vm_write32(mapped+0x104C,0x40000|NV4097_CLEAR_SURFACE);vm_write32(mapped+0x1050,0);
                u8 replacement[128];memcpy(replacement,vm_base+mapped+0x1000,128);
                memset(replacement+12,0x22,64);
                cellGcm_syscall_set_fifo(0x1054,0x1000);
                std::thread writer([&] {
                    while (!observed.start.load()) std::this_thread::yield();
                    spu_lockline_lock();memcpy(vm_base+mapped+0x1000,replacement,64);
                    observed.half.store(true);
                    while (!observed.done.load()) std::this_thread::yield();
                    memcpy(vm_base+mapped+0x1040,replacement+64,64);
                    spu_coh_notify_write(mapped+0x1000);spu_lockline_unlock();
                });
                cellGcm_rsx_process_fifo();writer.join();
                if (observed.clears.load()!=2 || observed.state.vp_ucode_write!=64 ||
                    vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1054) return 144;
                for (unsigned i=0;i<64;++i) if (observed.state.vp_ucode[i]!=0x11) return 144;
                // A load slot plus 32 constant words crosses the cache-line boundary.
                vm_write32(mapped+0x1100,(33u<<18)|NV4097_SET_TRANSFORM_CONSTANT_LOAD);
                vm_write32(mapped+0x1104,7);
                for (unsigned i=0;i<32;++i) vm_write32(mapped+0x1108+i*4,0x3F800000+i);
                vm_write32(mapped+0x1188,0x40000|NV4097_CLEAR_SURFACE);vm_write32(mapped+0x118C,0);
                cellGcm_syscall_set_fifo(0x1190,0x1100);cellGcm_rsx_process_fifo();
                for (unsigned i=0;i<32;++i) {
                    u32 bits;memcpy(&bits,&observed.state.vertex_constants[7+i/4][i%4],4);
                    if (bits!=0x3F800000+i) return 145;
                }
                if (vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1190) return 145;
                // A non-incrementing NO_OPERATION crosses several captured
                // lines. Its arguments must never be decoded as commands.
                const u32 serial=observed.state.state_serial;
                vm_write32(mapped+0x1200,0x40000000u|(96u<<18)|0x100u);
                for(unsigned i=0;i<96;++i) vm_write32(mapped+0x1204+i*4,0x40000u|NV4097_CLEAR_SURFACE);
                vm_write32(mapped+0x1384,0x40000u|NV4097_CLEAR_SURFACE);
                vm_write32(mapped+0x1388,0);
                cellGcm_syscall_set_fifo(0x138C,0x1200);cellGcm_rsx_process_fifo();
                if(vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x138C || observed.clears.load()!=4 ||
                   observed.state.state_serial!=serial+97) return 146;
                rsx_set_backend(nullptr);vm_shutdown();
                puts("Vertex-program uploads retain the fetched FIFO line while an SPU replaces its backing");return 0;
            }
            if (!strcmp(argv[1],"rsx_context_snapshot")) {
                rsx_state observed{};rsx_backend backend{};backend.userdata=&observed;
                backend.set_render_target=[](void* user,const rsx_state* state) {*(rsx_state*)user=*state;};
                backend.clear=[](void*,u32,u32,float,u8) {};
                backend.submit=[](void*) {return 1;};
                rsx_set_backend(&backend);
                u8 line[128]{};
                for(unsigned word=0;word<32;++word) {
                    const u32 value=word?1u:(0x40000000u|(31u<<18)|NV4097_SET_DEPTH_MASK);
                    for(unsigned byte=0;byte<4;++byte) line[word*4+byte]=u8(value>>(24-byte*8));
                }
                memset(vm_base+mapped+0x1000,0,128);
                vm_write32(mapped+0x1080,0x40000|NV4097_CLEAR_SURFACE);vm_write32(mapped+0x1084,0);
                cellGcm_syscall_set_fifo(0x1088,0x1000);
                std::atomic<bool> half_ready{false},read_attempt{false};
                std::thread writer([&] {
                    spu_lockline_lock();
                    memcpy(vm_base+mapped+0x1000,line,64);
                    half_ready.store(true,std::memory_order_release);
                    while(!read_attempt.load(std::memory_order_acquire)) std::this_thread::yield();
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    memcpy(vm_base+mapped+0x1040,line+64,64);
                    spu_coh_notify_write(mapped+0x1000);spu_lockline_unlock();
                });
                while(!half_ready.load(std::memory_order_acquire)) std::this_thread::yield();
                read_attempt.store(true,std::memory_order_release);
                cellGcm_rsx_process_fifo();writer.join();
                if(observed.depth_mask!=1 || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1088) return 142;
                // Skip a full snapshot of NOPs, then cross another snapshot in
                // one non-incrementing packet. Only its last argument clears depth writes.
                constexpr u32 packet=0x247C, count=257, clear=packet+4+count*4;
                memset(vm_base+mapped+0x2000,0,packet-0x2000);
                vm_write32(mapped+packet,0x40000000u|(count<<18)|NV4097_SET_DEPTH_MASK);
                for(u32 i=0;i<count;++i) vm_write32(mapped+packet+4+i*4,i+1<count);
                vm_write32(mapped+clear,0x40000|NV4097_CLEAR_SURFACE);
                vm_write32(mapped+clear+4,0);
                cellGcm_syscall_set_fifo(clear+8,0x2000);
                cellGcm_rsx_process_fifo();
                if(observed.depth_mask || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=clear+8) return 142;
                rsx_set_backend(nullptr);vm_shutdown();
                puts("RSX consumes a complete FIFO cache line across a serialized split SPU commit");return 0;
            }
            if (!strncmp(argv[1],"rsx_context_park",16)) {
                rsx_state observed{};rsx_backend backend{};backend.userdata=&observed;
                backend.set_render_target=[](void* user,const rsx_state* state) {*(rsx_state*)user=*state;};
                backend.clear=[](void*,u32,u32,float,u8) { if(vm_read32(synthetic_semaphore_target)) synthetic_semaphore_early=1; };
                backend.submit=[](void*) {return 1;}; // No GPU work in this FIFO ordering fixture.
                rsx_set_backend(&backend);synthetic_semaphore_target=reports+0x40;
                vm_write32(reports+0x40,0);vm_write32(reports+0x50,0);
                const bool cycle=!strcmp(argv[1],"rsx_context_park_cycle");
                const u32 resume=cycle?0x1008:0x1004;u32 offset=resume;
                auto emit=[&](u32 method,u32 value) {vm_write32(mapped+offset,0x40000|method);vm_write32(mapped+offset+4,value);offset+=8;};
                emit(NV4097_SET_DEPTH_MASK,1);emit(NV4097_CLEAR_SURFACE,0);
                emit(0x64,0x40);emit(0x6C,2);emit(0x64,0x50);emit(0x6C,3);
                vm_write32(mapped+0x1000,!strcmp(argv[1],"rsx_context_park_badbranch")?0x20200000:cycle?0x20001004:0x20001000);
                if(cycle) vm_write32(mapped+0x1004,0x20001000);
                cellGcm_syscall_set_fifo(offset,0x1000);
                for(unsigned tick=0;tick<(cycle?10u:32u);++tick) {
                    cellGcm_rsx_process_fifo();
                    if(vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1000 || vm_read32(VM_RSX_CONTEXT_BASE+0x40)!=offset ||
                       vm_read32(reports+0x40) || vm_read32(reports+0x50) || observed.depth_mask) return 140;
                    std::this_thread::sleep_for(std::chrono::milliseconds(4));
                }
                vm_write32(mapped+0x1000,0x20000000|resume);cellGcm_rsx_process_fifo();
                if(vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=offset || observed.depth_mask!=1 ||
                   vm_read32(reports+0x40)!=2 || vm_read32(reports+0x50)!=3 || synthetic_semaphore_early) return 141;
                rsx_set_backend(nullptr);vm_shutdown();
                puts("FIFO self-JUMP retains pending draws and labels past the legacy timeout, then resumes the original patched stream in order");return 0;
            }
            if (!strncmp(argv[1], "rsx_context_m2mf", 16)) {
                rsx_state observed{}; rsx_backend backend{}; backend.userdata=&observed;
                backend.set_render_target=[](void* user,const rsx_state* state) {*(rsx_state*)user=*state;};
                backend.clear=[](void*,u32,u32,float,u8) {};
                backend.submit=[](void*) {return 1;}; // CPU-only routing fixture has no recorded GPU work.
                rsx_set_backend(&backend);u32 offset=0x1000;
                auto emit=[&](u32 method,u32 value) {vm_write32(mapped+offset,0x40000|method);vm_write32(mapped+offset+4,value);offset+=8;};
                emit(NV4097_SET_DEPTH_MASK,1);emit(NV4097_SET_BLEND_FUNC_SFACTOR,0x302);
                emit(NV4097_SET_BLEND_FUNC_DFACTOR,0x303);emit(NV4097_SET_BLEND_EQUATION,0x8006);
                emit(NV4097_SET_COLOR_MASK,0x01010101);
                if(strcmp(argv[1],"rsx_context_m2mf_unbound")) emit(0x2000,0x31337303);
                emit(0x2180,0x66604200);emit(0x2184,0xFEED0001);emit(0x2188,0xFEED0000);
                emit(0x230C,0);emit(0x2310,0);emit(0x2314,0);emit(0x2318,0);
                emit(0x231C,0);emit(0x2320,0);emit(0x2324,0x101);
                if(!strcmp(argv[1],"rsx_context_m2mf_launch")) emit(0x2328,0);
                if(!strcmp(argv[1],"rsx_context_m2mf_rebind")) emit(0x2000,0xDEADBEEF);
                emit(NV4097_CLEAR_SURFACE,0);
                cellGcm_syscall_set_fifo(offset,0x1000);cellGcm_rsx_process_fifo();
                if(observed.depth_mask!=1 || observed.blend_sfactor!=0x302 || observed.blend_dfactor!=0x303 ||
                   observed.blend_equation!=0x8006 || observed.color_mask!=0x01010101u) return 120;
                if(vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=offset) return 121;
                rsx_set_backend(nullptr);vm_shutdown();
                puts("NV0039 binding selects independent copy state; NV4097 colour/blend routing and FIFO order verified");return 0;
            }
            if (!strcmp(argv[1], "rsx_context_iomap_overlap")) { iomap(id, 0, mapped, 0x100000, attributes); return 2; }
            if (!strncmp(argv[1], "rsx_context_iounmap", 19)) {
                auto unmap = [&](u64 object, u64 io, u64 size) {
                    memory.gpr[11] = 673; memory.gpr[3] = object; memory.gpr[4] = io; memory.gpr[5] = size;
                    lv2_syscall(&memory); return (u32)memory.gpr[3];
                };
                if (unmap(id+1,0,0x100000) != (u32)CELL_EINVAL || unmap(id,0,0) != (u32)CELL_EINVAL ||
                    unmap(id,1,0x100000) != (u32)CELL_EINVAL || unmap(id,0,0x100001) != (u32)CELL_EINVAL ||
                    unmap(id,0xFF00000,0x200000) != (u32)CELL_EINVAL || gcm_io_offset_to_ea(0) != mapped) return 101;
                rsx_backend backend{}; backend.submit = synthetic_submit; rsx_set_backend(&backend);
                synthetic_unmap_io = 0; synthetic_unmap_ea = mapped;
                if (!strncmp(argv[1],"rsx_context_iounmap_get",23)) {
                    const bool changed=!strcmp(argv[1],"rsx_context_iounmap_get_other");
                    u32 remapped=mapped;
                    if(changed) {
                        memory.gpr[11]=348;memory.gpr[3]=0x100000;memory.gpr[4]=0x400;memory.gpr[5]=0x31210;
                        lv2_syscall(&memory);if(memory.gpr[3]) return 134;
                        remapped=vm_read32(0x31210);
                    }
                    const u32 commands[]={0x40064,0x40,0x4006C,2,0x40064,0x50,0x4006C,3};
                    if(changed) for(u32 i=0;i<8;++i)
                        vm_write32(remapped+0x1000+i*4,i==3?4:i==7?5:commands[i]);
                    for(u32 i=0;i<8;++i) vm_write32(mapped+0x1000+i*4,commands[i]);
                    vm_write32(reports+0x40,0);vm_write32(reports+0x50,0);
                    cellGcm_syscall_set_fifo(0x1020,0x1000);
                    if(unmap(id,0,0x100000)) return 130;
                    synthetic_unmap_ea=0;
                    for(u32 tick=0;tick<32;++tick) {
                        cellGcm_rsx_process_fifo();
                        if(vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1000 ||
                           vm_read32(VM_RSX_CONTEXT_BASE+0x40)!=0x1020 ||
                           vm_read32(reports+0x40) || vm_read32(reports+0x50)) return 131;
                    }
                    if(iomap(id,0,remapped,0x100000,attributes)) return 132;
                    cellGcm_rsx_process_fifo();
                    if(vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1020 ||
                       vm_read32(reports+0x40)!=(changed?4u:2u) || vm_read32(reports+0x50)!=(changed?5u:3u)) return 133;
                    rsx_set_backend(nullptr);vm_shutdown();
                    puts("Unmapped FIFO GET retains pending commands for 32 ticks, then executes both ordered releases after the original mapping returns");return 0;
                }
                if (!strcmp(argv[1],"rsx_context_iounmap_pending")) {
                    memory.gpr[11]=348;memory.gpr[3]=0x100000;memory.gpr[4]=0x400;memory.gpr[5]=0x31210;
                    lv2_syscall(&memory);if(memory.gpr[3]) return 111;
                    const u32 other=vm_read32(0x31210);
                    if(iomap(id,0x1000000,other,0x100000,attributes)) return 112;
                    const u32 commands[]={0x40064,0x30,0x40068,1,0x40064,0x40,0x4006C,2};
                    for(u32 i=0;i<8;++i) vm_write32(mapped+0x1000+i*4,commands[i]);
                    vm_write32(reports+0x30,0);vm_write32(reports+0x40,0);
                    memory.gpr[11]=674;memory.gpr[3]=id;memory.gpr[4]=1;
                    memory.gpr[5]=0x1000;memory.gpr[6]=0x1020;memory.gpr[7]=memory.gpr[8]=0;
                    lv2_syscall(&memory);if(memory.gpr[3]) return 113;
                    cellGcm_rsx_process_fifo();
                    const u32 pending_get=vm_read32(VM_RSX_CONTEXT_BASE+0x44);
                    if(pending_get<0x1010 || pending_get>0x1020) return 114;
                    synthetic_unmap_io=0x1000000;synthetic_unmap_ea=other;synthetic_submits=0;
                    if(unmap(id,0x1000000,0x100000) || synthetic_unmap_early || synthetic_submits!=1 ||
                       gcm_io_offset_to_ea(0x1000000) || gcm_io_offset_to_ea(0x1000)!=mapped+0x1000 ||
                       vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=pending_get ||
                       vm_read32(VM_RSX_CONTEXT_BASE+0x40)!=0x1020 || vm_read32(reports+0x40)) return 115;
                    synthetic_unmap_ea=0;vm_write32(reports+0x30,1);cellGcm_rsx_process_fifo();
                    if(vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1020 || vm_read32(reports+0x40)!=2) return 116;
                    rsx_set_backend(nullptr);vm_shutdown();
                    puts("IO unmap: completed recorded GPU work, preserved pending FIFO/semaphore, actual later release order");return 0;
                }
                if (!strcmp(argv[1], "rsx_context_iounmap_backend")) { backend.submit = nullptr; unmap(id,0,0x100000); return 2; }
                if (unmap(0x100000000ull+id,0x100000000ull,0x100100000ull) || synthetic_unmap_early ||
                    synthetic_submits != 1 || gcm_io_offset_to_ea(0)) return 102;
                synthetic_unmap_ea = 0;
                if (!strcmp(argv[1],"rsx_context_iounmap_main")) { cellGcmResolveLocated(0,0); return 2; }
                vm_write32(0x31230, 0xA5A5A5A5);
                if (cellGcmAddressToOffset(mapped,(u32*)(uintptr_t)0x31230) != CELL_GCM_ERROR_FAILURE ||
                    vm_read32(0x31230) != 0xA5A5A5A5 || unmap(id,0,0x100000)) return 103;
                memory.gpr[11]=348; memory.gpr[3]=0x500000; memory.gpr[4]=0x400; memory.gpr[5]=0x31210;
                lv2_syscall(&memory); if(memory.gpr[3]) return 104;
                const u32 extra = vm_read32(0x31210);
                if (iomap(id,0x1000000,extra,0x300000,attributes) ||
                    iomap(id,0x1400000,extra+0x300000,0x200000,attributes)) return 105;
                if(cellGcmGetOffsetTable((CellGcmOffsetTable*)(uintptr_t)0x31240)) return 106;
                const u32 ea_table=vm_read32(0x31244), io_table=vm_read32(0x31240);
                if(unmap(id,0x1100000,0x100000) || gcm_io_offset_to_ea(0x1000000)!=extra ||
                    gcm_io_offset_to_ea(0x1100000) || gcm_io_offset_to_ea(0x1200000)!=extra+0x200000 ||
                    vm_read16(ea_table+17*2)!=0xFFFF || vm_read16(io_table+((extra>>20)+1)*2)!=0xFFFF) return 107;
                if(unmap(id,0x1200000,0x300000) || gcm_io_offset_to_ea(0x1200000) ||
                    gcm_io_offset_to_ea(0x1400000) || gcm_io_offset_to_ea(0x1500000)!=extra+0x400000) return 108;
                for(unsigned i=0;i<600;++i) {
                    if(iomap(id,0x1100000,extra+0x100000,0x100000,attributes) || unmap(id,0x1100000,0x100000)) return 109;
                }
                if(cellGcmUnmapEaIoAddress(extra) || cellGcmUnmapIoAddress(0x1500000) ||
                    gcm_io_offset_to_ea(0x1000000) || gcm_io_offset_to_ea(0x1500000)) return 110;
                rsx_set_backend(nullptr); vm_shutdown();
                puts("Verified ordered IO unmap, partial ranges, holes, mirrors, retained mappings and metadata reuse"); return 0;
            }
            auto attribute = [&](u64 object, u64 packet, u64 get, u64 put, u64 value = 0) {
                memory.gpr[11] = 674; memory.gpr[3] = object; memory.gpr[4] = packet;
                memory.gpr[5] = get; memory.gpr[6] = put; memory.gpr[7] = value; memory.gpr[8] = 0;
                lv2_syscall(&memory); return (u32)memory.gpr[3];
            };
            if (attribute(id + 1, 1, 4, 8) != (u32)CELL_EINVAL ||
                attribute(id, 1, 1, 8) != (u32)CELL_EINVAL ||
                attribute(id, 1, 0x100000000ull, 8) != (u32)CELL_EINVAL ||
                attribute(id, 1, 0x100000, 8) != (u32)CELL_EINVAL ||
                vm_read64(VM_RSX_CONTEXT_BASE + 0x40)) return 17;
            if (!strcmp(argv[1], "rsx_context_attribute")) { attribute(id, 0x106, 0, 0); return 2; }
            if (!strcmp(argv[1], "rsx_context_vblank_head")) { attribute(id, 0x108, 0, 2, 1); return 2; }
            if (!strcmp(argv[1], "rsx_context_vblank_secondary")) { attribute(id, 0x108, 1, 2, 2); return 2; }
            if (!strcmp(argv[1], "rsx_context_vblank_fixed")) { attribute(id, 0x108, 1, 3, 1); return 2; }
            if (!strcmp(argv[1], "rsx_context_vblank_reserved")) { attribute(id, 0x108, 1, 1, 1); return 2; }
            if (attribute(id + 1, 0x108, 1, 2, 1) != (u32)CELL_EINVAL ||
                attribute(id, 0x108, 2, 2, 1) != (u32)-17 ||
                attribute(id, 0x108, 1, 0, 1) != (u32)-17 ||
                attribute(id, 0x108, 1, 5, 1) != (u32)-17 ||
                attribute(id, 0x108, 1, 2, 0) != (u32)-17 ||
                attribute(id, 0x108, 1, 2, 3) != (u32)-17 ||
                attribute(id, 0x108, 0x100000001ull, 0x100000002ull, 0x100000001ull)) return 70;
            auto sync_mode = [&](u64 head, u64 selector) {
                memory.gpr[11] = 677; memory.gpr[3] = 0x202; memory.gpr[4] = head;
                memory.gpr[5] = selector; memory.gpr[6] = 0; memory.gpr[7] = 0;
                lv2_syscall(&memory); return memory.gpr[3];
            };
            if (!strcmp(argv[1], "rsx_context_device_attribute")) { sync_mode(1, 2); return 2; }
            if (sync_mode(0, 1) != 2 || sync_mode(1, 1) != 2 || sync_mode(2, 1) != 255) return 20;
            auto alternate_timing = [&](u32 head, u32 enabled) {
                memory.gpr[11] = 677; memory.gpr[3] = 2; memory.gpr[4] = head;
                memory.gpr[5] = enabled; memory.gpr[6] = memory.gpr[7] = 0;
                lv2_syscall(&memory);return (u32)memory.gpr[3];
            };
            if (cellGcm_syscall_alternate_timing(0) || cellGcm_syscall_alternate_timing(1) ||
                alternate_timing(1,1) || !cellGcm_syscall_alternate_timing(1) || cellGcm_syscall_alternate_timing(0) ||
                alternate_timing(0,UINT32_MAX) || !cellGcm_syscall_alternate_timing(0) ||
                alternate_timing(2,0) != (u32)-17 || !cellGcm_syscall_alternate_timing(1) ||
                sync_mode(0,1)!=2 || sync_mode(1,1)!=2 ||
                alternate_timing(0,0) || alternate_timing(1,0) ||
                cellGcm_syscall_alternate_timing(0) || cellGcm_syscall_alternate_timing(1)) return 21;
            if (!strcmp(argv[1], "rsx_context_alternate_timing")) return 0;
            if (!strcmp(argv[1], "rsx_context_sync_mode")) { attribute(id, 0x101, 1, 3); return 2; }
            if (attribute(id, 0x101, 1, 2) || sync_mode(1, 1) != 2 ||
                attribute(id, 0x101, 2, 2) != (u32)-17) return 22;
            const u64 tile_range = (1ull << 32) | 0xF0000, tile_format = (0x200ull << 32) | 0x4001E000;
            if (attribute(id, 0x300, 0, tile_range, tile_format) || !cellGcmGetTileInfo(0)->bound ||
                cellGcmGetTileInfo(0)->offset || cellGcmGetTileInfo(0)->size != 0x100000 ||
                cellGcmGetTileInfo(0)->pitch != 0x200 || cellGcmGetTileInfo(0)->format) return 23;
            if (attribute(id, 0x300, 15, tile_range, tile_format) != (u32)-17 ||
                attribute(id, 0x300, 0, tile_range, tile_format | 0x800) != (u32)-17 ||
                !cellGcmGetTileInfo(0)->bound || cellGcmGetTileInfo(0)->size != 0x100000) return 24;
            if (!strcmp(argv[1], "rsx_context_tile_compressed")) { attribute(id, 0x300, 0, tile_range, tile_format | (9ull << 26)); return 2; }
            if (attribute(id, 0x300, 0, 0, 0) || cellGcmGetTileInfo(0)->bound) return 25;
            const u64 main_tile_range = (0x80000002ull << 32) | 0x800F0000;
            rsx_tile main_tile{};
            if (attribute(id, 0x300, 0, main_tile_range, tile_format) ||
                !rsx_tiling_find(1, 0x40, 16, &main_tile) || main_tile.size != 0x100000 || main_tile.pitch != 0x200 ||
                attribute(id, 0x300, 0, 0, 0) || rsx_tiling_find(1, 0x40, 16, &main_tile)) return 26;
            auto zcull = [&](u64 slot, u64 range, u64 offset, u64 status) {
                memory.gpr[11] = 674; memory.gpr[3] = id; memory.gpr[4] = 0x301;
                memory.gpr[5] = slot; memory.gpr[6] = range; memory.gpr[7] = offset; memory.gpr[8] = status;
                lv2_syscall(&memory); return (u32)memory.gpr[3];
            };
            const u64 region_range = 0x2100400040ull, region_status = 0xFF80500400202000ull;
            if (zcull(8, region_range, 0x20000, region_status) != (u32)-17 ||
                zcull(0, region_range | 1, 0x20000, region_status) != (u32)-17 ||
                zcull(0, region_range, 0x20000, region_status | 1) != (u32)-17) return 60;
            semaphore_backend.set_zcull = !strcmp(argv[1], "rsx_context_zcull_backend") ? nullptr : synthetic_zcull;
            rsx_set_backend(&semaphore_backend);
            if (zcull(0, region_range, 0x20001, region_status) != (u32)-17 ||
                zcull(0, region_range, 3ull * 1024 * 1024 << 32, region_status) != (u32)-17 ||
                zcull(0, region_range, 0x20000, (region_status & ~(15ull << 44)) | (8ull << 44)) != (u32)-17 ||
                zcull(0, region_range, 0x20000, (region_status & ~(0x3FFull << 34)) | (2ull << 34)) != (u32)-17 ||
                synthetic_zcull_calls || rsx_zcull_get(0)->bound) return 61;
            if (zcull(0, region_range, 0x20000, region_status) || synthetic_zcull_early || synthetic_zcull_calls != 1 ||
                rsx_zcull_get(0) != cellGcmGetZcullInfo(0) || !rsx_zcull_get(0)->bound ||
                rsx_zcull_get(0)->offset != 0x20000 || rsx_zcull_get(0)->width != 64 ||
                rsx_zcull_get(0)->height != 64 || rsx_zcull_get(0)->sRef != 128 || rsx_zcull_get(0)->sMask != 255) return 62;
            if(!strcmp(argv[1],"rsx_context_zcull_views")) {
                CellGcmZcullInfo view=*rsx_zcull_get(0);view.aaFormat=4;view.cullStart=0x10000;
                if(rsx_zcull_set(4,&view,0x100000) || rsx_zcull_find(0x20000,2,0,64,64)!=0 ||
                   rsx_zcull_find(0x20000,2,4,64,64)!=4 || rsx_zcull_find(0x20000,2,3,64,64)!=-3 ||
                   rsx_zcull_find(0x20000,2,0,65,64)!=-3 || rsx_zcull_find(0x30000,2,0,64,64)!=-1) return 180;
                const auto other=guest_process_create();
                if(!other || !guest_process_bind(other) || rsx_zcull_find(0x20000,2,0,64,64)!=-1 ||
                   rsx_zcull_set(4,&view,0x100000)!=-17 || !guest_process_bind(0)) return 181;
                view.aaFormat=0;view.cullStart=0x20000;
                if(rsx_zcull_set(5,&view,0x100000) || rsx_zcull_find(0x20000,2,0,64,64)!=-2) return 182;
                synthetic_zcull_old_bound=1;synthetic_zcull_old_offset=view.offset;view.bound=0;
                if(rsx_zcull_set(5,&view,0x100000) || rsx_zcull_find(0x20000,2,0,64,64)!=0) return 183;
                puts("ZCULL view matching: shared address, distinct AA, bounds, ambiguity, unbind and process isolation");return 0;
            }
            if (!strcmp(argv[1], "rsx_context_zcull_overlap")) { zcull(1, region_range, 0x30000, region_status); return 2; }
            synthetic_zcull_old_bound = 1; synthetic_zcull_old_offset = 0x20000;
            if (zcull(0, region_range, 0x20000, region_status & 0xFFFFFFFF00000000ull) || synthetic_zcull_early ||
                rsx_zcull_get(0)->bound || synthetic_zcull_calls != 2 || rsx_zcull_get(8)) return 63;
            synthetic_zcull_old_bound = 0; synthetic_zcull_old_offset = 0;
            const u64 stencil_never = region_status & ~(15ull << 44);
            if (zcull(7, region_range, (8192ull << 32) | 0x40000, stencil_never) ||
                rsx_zcull_get(7)->sFunc || !rsx_zcull_get(7)->bound || synthetic_zcull_calls != 3) return 64;
            synthetic_zcull_old_bound = 1; synthetic_zcull_old_offset = 0x40000;
            if (zcull(7, region_range, (8192ull << 32) | 0x40000, stencil_never & 0xFFFFFFFF00000000ull) ||
                rsx_zcull_get(7)->bound || synthetic_zcull_calls != 4) return 65;
            synthetic_submits = 0; rsx_set_backend(nullptr);
            if (attribute(id, 0x104, 0, (64ull << 32) | 64, 256ull << 32)) return 27;
            auto* display = cellGcmGetDisplayBufferByFlipIndex(0);
            if (!display || display->width != 64 || display->height != 64 || display->pitch != 256 || display->offset ||
                !attribute(id, 0x104, 0, (65ull << 32) | 64, 256ull << 32) ||
                !attribute(id, 0x104, 0, (64ull << 32) | 0xFFFFFFFFu, 256ull << 32) ||
                display->width != 64 || display->height != 64) return 28;
            rsx_set_backend(&semaphore_backend);
            const u32 commands[] = {0x40064, 0x30, 0x40068, 1, 0x40064, 0x40, 0x4006C, 2};
            for (u32 i = 0; i < 8; ++i) vm_write32(mapped + 0x1000 + i * 4, commands[i]);
            vm_write32(reports + 0x30, 0); vm_write32(reports + 0x40, 0);
            if (attribute(id, 1, 0x1000, 0x1020)) return 29;
            cellGcm_rsx_process_fifo();
            if (vm_read32(VM_RSX_CONTEXT_BASE + 0x44) < 0x1010 ||
                vm_read32(VM_RSX_CONTEXT_BASE + 0x44) > 0x1020 || vm_read32(reports + 0x40)) return 30;
            vm_write32(reports + 0x30, 1); cellGcm_rsx_process_fifo();
            if (vm_read32(VM_RSX_CONTEXT_BASE + 0x44) != 0x1020 || vm_read32(reports + 0x40) != 2 ||
                attribute(id, 1, 0, 0)) return 31;
            const u32 dma_commands[] = {0x40060, 0x56616661, 0x40064, 0x30, 0x40068, 1,
                0x40060, 0x66616661, 0x40064, 0x30, 0x40068, 2, 0x40064, 0x40, 0x4006C, 3};
            for (u32 i = 0; i < 16; ++i) vm_write32(mapped + 0x1000 + i * 4, dma_commands[i]);
            if (!strcmp(argv[1], "rsx_context_semaphore_dma")) vm_write32(mapped + 0x1004, 0xDEADBEEF);
            if (attribute(id, 1, 0x1000, 0x1040)) return 34;
            cellGcm_rsx_process_fifo();
            if (vm_read32(VM_RSX_CONTEXT_BASE + 0x44) < 0x1030 ||
                vm_read32(VM_RSX_CONTEXT_BASE + 0x44) > 0x1040 || vm_read32(reports + 0x40) != 2 ||
                vm_read32(VM_RSX_DEVICE_BASE + 0x30) != 1) return 35;
            vm_write32(reports + 0x30, 2); cellGcm_rsx_process_fifo();
            if (vm_read32(VM_RSX_CONTEXT_BASE + 0x44) != 0x1040 || vm_read32(reports + 0x40) != 3 ||
                vm_read32(VM_RSX_DEVICE_BASE + 0x40) || attribute(id, 1, 0, 0)) return 36;
            vm_write32(mapped + 0x1000, 0x40050); vm_write32(mapped + 0x1004, 0x12345678);
            vm_write32(mapped + 0x1008, 0x40050); vm_write32(mapped + 0x100C, 0x87654321);
            if (attribute(id, 1, 0x1000, 0x1010)) return 51;
            synthetic_reference_control = VM_RSX_CONTEXT_BASE + 0x40;
            vm_write32(synthetic_reference_control + 8, 0xA5A5A5A5);
            if (!strcmp(argv[1], "rsx_context_reference_backend")) semaphore_backend.submit = nullptr;
            cellGcm_rsx_process_fifo(); cellGcm_rsx_process_fifo();
            if (synthetic_reference_early || synthetic_reference_checks != 2 ||
                vm_read32(synthetic_reference_control + 4) != 0x1010 || vm_read32(synthetic_reference_control + 8) != 0x87654321) return 52;
            synthetic_reference_control = 0;
            if (attribute(id, 1, 0, 0)) return 53;
            if (!strcmp(argv[1], "rsx_context_device_release") || !strcmp(argv[1], "rsx_context_device_payload")) {
                const bool payload=!strcmp(argv[1],"rsx_context_device_payload");
                const u32 release[] = {0x40060,0x56616661,0x40064,0x30,0x4006C,payload?1u:0u};
                vm_write32(VM_RSX_DEVICE_BASE+0x30,0);
                for (u32 i=0;i<6;++i) vm_write32(mapped+0x1000+i*4,release[i]);
                attribute(id,1,0x1000,0x1018);cellGcm_rsx_process_fifo();
                if(!payload || vm_read32(VM_RSX_DEVICE_BASE+0x30)!=1 ||
                    vm_read32(cellGcm_control_guest_addr()+4)!=0x1018) return 37;
                vm_write32(VM_RSX_DEVICE_BASE+0x30,0);
                u64 edge=0;const u64 epoch=ppu_timebase_now(),period=79800000ull*1001/60000;
                if(cellGcmVideoNext(epoch,&edge) || !cellGcmVideoNext(epoch+period,&edge)) return 74;
                cellGcmVideoTick(edge);
                if(vm_read32(VM_RSX_DEVICE_BASE+0x30)) return 75;
                puts("Original NV406E payload is stored; VBlank does not synthesize an unqueued acknowledgement");
                return 0;
            }
            if (!strcmp(argv[1], "rsx_context_main_surface")) {
                vm_write32(mapped + 0x1000, 0x40194); vm_write32(mapped + 0x1004, 0xFEED0001);
                if(attribute(id, 1, 0x1000, 0x1008)) return 50;
                cellGcm_rsx_process_fifo();
                return vm_read32(cellGcm_control_guest_addr()+4)!=0x1008;

            }
            if (attribute(id, 0x104, 1, (64ull << 32) | 64, (256ull << 32) | 0x10000)) return 38;
            const bool cpu_flip=!strcmp(argv[1],"rsx_context_cpu_flip");
            const bool crossline=!strcmp(argv[1],"rsx_context_flip_crossline");
            const u32 flip_base=crossline?0x1038:0x1000;
            const u32 flip_header=flip_base+0x44,flip_put=flip_base+(cpu_flip?0x44:0x4C);
            const u32 original_flip[] = {0x4E944, 1, 0x40060, 0x56616661, 0x40064, 0x30, 0x4006C, 0,
                0x40064, 0x30, 0x40068, 1, 2, 0x40064, 0x10, 0x4006C, UINT32_MAX, 0x4E924, 0x8000010F};
            for (u32 i = 0; i < 19; ++i) vm_write32(mapped + flip_base + i * 4, original_flip[i]);
            if(!strcmp(argv[1],"rsx_context_flip_selector")) vm_write32(mapped+flip_header+4,0x80000102);
            vm_write32(mapped, 0x40060); vm_write32(mapped + 4, 0x66616661);
            vm_write32(mapped + 8, 0x40194); vm_write32(mapped + 12, 0xFEED0000); vm_write32(mapped + 16, 0x20000);
            vm_write32(driver + 0x12C0, 0x52);
            for (u32 i = 0; i < 16; i += 4) vm_write32(reports + 0x10 + i, 0xA5A5A5A5);
            semaphore_backend.scanout = synthetic_scanout;
            synthetic_scanout_reports = reports; synthetic_scanout_driver = driver;
            u64 edge = 0;
            const u64 epoch = ppu_timebase_now(), period = 1331330;
            if(cellGcmVideoHsyncDeadline(epoch,1)) return 80;
            if (!strcmp(argv[1], "rsx_context_direct_flip")) {
                // LV1 224F80: an argument without bit 31 is a surface offset, latched at the
                // next vertical sync by the display unit the AV Manager routed to HDMI.
#ifdef _WIN32
                _putenv("PS3_AV_DISPLAY=hdmi-720p-stereo");
#else
                setenv("PS3_AV_DISPLAY","hdmi-720p-stereo",1);
#endif
                uint8_t control[32]={0x40};
                if (!ppu_process_set_control(control,sizeof control)) return 91;
                auto uart=[&](u64 number,u64 a,u64 b) { ppu_context p{};p.gpr[11]=number;p.gpr[3]=a;p.gpr[4]=b;lv2_syscall(&p);return (u32)p.gpr[3]; };
                const u32 av=0x32000;
                for (u32 i=0;i<88;i+=4) vm_write32(av+i,0);
                auto packet=[](u32 at,u16 size,u32 cid) { vm_write16(at,0x205);vm_write16(at+2,size-4);vm_write32(at+4,cid); };
                packet(av,88,0x04000001);vm_write16(av+8,1);vm_write16(av+12,1);
                packet(av+16,48,0x01000002);vm_write32(av+24,1);vm_write32(av+32,9);
                vm_write32(av+36,64);vm_write32(av+40,64);vm_write32(av+44,256);
                packet(av+64,24,0x10001);vm_write16(av+74,2);
                if (uart(367,0,0) || uart(369,av,88)!=88) return 92;
                auto receive = [&](u64 flags) {
                    memory.gpr[11] = 130; memory.gpr[3] = queue; memory.gpr[4] = 0x31200; memory.gpr[5] = 1000;
                    lv2_syscall(&memory); return !memory.gpr[3] && memory.gpr[6] == flags;
                };
                if (cellGcmVideoNext(epoch, &edge)) return 98;
                static u32 shown[6];
                semaphore_backend.scanout_mode=[](void*,u32 offset,u32 pitch,u32 width,u32 height,int wide) {
                    ++shown[0];shown[1]=offset;shown[2]=pitch;shown[3]=width;shown[4]=height;shown[5]=(u32)wide;return 1;
                };
                vm_write32(mapped+0x1000,0x4E924);vm_write32(mapped+0x1004,0x20000);
                const u64 presented=cellGcm_original_frames_presented();
                vm_write32(reports+0x10,0xA5A5A5A5);
                if (attribute(id,1,0x1000,0x1008)) return 93;
                cellGcm_rsx_process_fifo();
                if (!receive(0x40)) return 94;
                if (shown[0]) return 99;
                if (!(vm_read32(driver+0x1100)&0x40000000u)) return 100;
                // GET covers the fetched argument while the flip itself still waits.
                if (vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1008) return 101;
                for (unsigned frame=0;!shown[0] && frame<240;++frame) {
                    if (!cellGcmVideoNext(ppu_timebase_now()+period,&edge)) return 95;
                    cellGcmVideoTick(edge);
                    if (!receive(2)) return 96;
                    cellGcm_rsx_process_fifo();
                }
                if (!receive(0x10) || shown[0]!=1 || shown[1]!=0x20000 || shown[2]!=256 || shown[3]!=64 || shown[4]!=64 || !shown[5] ||
                    vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1008 || vm_read64(driver+0x10F8)!=edge || vm_read32(driver+0x1104)!=0x20000 ||
                    vm_read32(driver+0x1108)!=UINT32_MAX || (vm_read32(driver+0x1100)&0xC0000000u)!=0x80000000u ||
                    cellGcm_original_frames_presented()!=presented+1) return 97;
                // The acquire behind a flip waits for a label that another guest thread, the
                // display handler, clears. A tile change completes it within its bound.
                const u32 acquire[]={0x40060,0x66616661,0x40064,0x10,0x40068,0};
                for (u32 i=0;i<6;++i) vm_write32(mapped+0x1008+i*4,acquire[i]);
                vm_write32(reports+0x10,1);
                vm_write32(VM_RSX_CONTEXT_BASE+0x40,0x1020);
                cellGcm_rsx_process_fifo();
                if (vm_read32(VM_RSX_CONTEXT_BASE+0x44)==0x1020 && !vm_read32(reports+0x10)) return 102;
                std::thread handler([&] { std::this_thread::sleep_for(std::chrono::milliseconds(40));vm_write32(reports+0x10,0); });
                const u32 changed=attribute(id,0x300,0,0,0);
                handler.join();
                if (changed || vm_read32(reports+0x10) || vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1020) return 103;
                // Behind the next flip the RSX passes the acquire and a label release before the
                // guest can learn of the flip, and the guest learns of it before more rendering.
                static u32 order[4];
                static ppu_context* caller;caller=&memory;
                static int (*queued)(u64*);
                queued=[](u64* flags) {
                    ppu_context poll=*caller;
                    poll.gpr[11]=131;poll.gpr[3]=order[3];poll.gpr[4]=0x31240;poll.gpr[5]=1;poll.gpr[6]=0x31280;
                    vm_write32(0x31280,0);lv2_syscall(&poll);
                    *flags=vm_read32(0x31280)?vm_read64(0x31250):0;return (int)vm_read32(0x31280);
                };
                order[3]=queue;
                semaphore_backend.finish_releases=[](void*,int,u32,u32) {};
                semaphore_backend.queue_release=[](void*,u32 address,u32 value,int) {
                    u64 flags=0;order[0]=1+(u32)queued(&flags);vm_write32(address,value);return 1;
                };
                semaphore_backend.clear=[](void*,u32,u32,float,u8) {
                    u64 flags=0;order[1]=1+(u32)queued(&flags);order[2]=(u32)flags;
                };
                const u32 behind[]={0x4E924,0x20000,0x40060,0x66616661,0x40064,0x10,0x40068,0,
                    0x41D6C,0x90,0x41D70,0x00120034,0x41D94,0xF0};
                for (u32 i=0;i<14;++i) vm_write32(mapped+0x1020+i*4,behind[i]);
                vm_write32(reports+0x10,1);
                vm_write32(VM_RSX_CONTEXT_BASE+0x40,0x1020+sizeof behind);
                cellGcm_rsx_process_fifo();
                if (!receive(0x40) || order[0]) return 104;
                for (unsigned frame=0;shown[0]==1 && frame<240;++frame) {
                    if (!cellGcmVideoNext(ppu_timebase_now()+period,&edge)) return 105;
                    cellGcmVideoTick(edge);
                    if (!receive(2)) return 106;
                    cellGcm_rsx_process_fifo();
                }
                if (shown[0]!=2 || order[0]!=1 || order[1]!=2 || order[2]!=0x10 ||
                    vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=0x1020+sizeof behind) {
                    fprintf(stderr,"flip order shown=%u release=%u clear=%u flags=%X get=%X\n",shown[0],order[0],order[1],order[2],
                        vm_read32(VM_RSX_CONTEXT_BASE+0x44));return 107;
                }
                puts("RSX flip by surface offset: vertical sync latch, routed head geometry, events, head completion state and order of the event");
                return 0;
            }
            if (cellGcmVideoNext(epoch, &edge) || attribute(id, 1, flip_base, flip_put)) return 39;
            if(cellGcmVideoHsyncDeadline(epoch-1,1) || cellGcmVideoHsyncDeadline(epoch,2) ||
               cellGcmVideoHsyncDeadline(epoch,1)!=epoch+4260) return 81;
            cellGcm_syscall_set_alternate_timing(1,1);
            if(cellGcmVideoHsyncDeadline(epoch,1)!=epoch+53250 ||
               cellGcmVideoHsyncDeadline(epoch+period/2,1)!=epoch+period/2+4260 ||
               cellGcmVideoHsyncDeadline(epoch+period,1)!=epoch+period+53250) return 82;
            cellGcm_syscall_set_alternate_timing(1,0);
            const bool hsync=cpu_flip || !strcmp(argv[1],"rsx_context_hsync");
            if(hsync) {
                synthetic_scanout_mode=1;
                if(attribute(id,0x101,1,1) || sync_mode(1,16)!=1 || sync_mode(1,1)!=2) return 83;
            }
            const unsigned before_queue = synthetic_submits;
            synthetic_queue_delay = true;
            if (!strcmp(argv[1], "rsx_context_queue_backend")) semaphore_backend.submit = nullptr;
            cellGcm_rsx_process_fifo();
            const u64 queue_finished = ppu_timebase_now();
            // GET covers the acquire argument; execution still awaits the original VBlank acknowledgement.
            if (synthetic_submits != before_queue + 1 || vm_read32(VM_RSX_CONTEXT_BASE + 0x44) < flip_base+0x30 ||
                vm_read32(VM_RSX_CONTEXT_BASE + 0x44) > flip_put ||
                vm_read32(VM_RSX_DEVICE_BASE + 0x30) || vm_read32(reports + 0x10) != 0xA5A5A5A5 ||
                vm_read32(driver + 0x1100) != 0x40000002 || synthetic_scanout_calls) return 40;
            auto receive = [&](u64 flags) {
                memory.gpr[11] = 130; memory.gpr[3] = queue; memory.gpr[4] = 0x31200; memory.gpr[5] = 1000;
                lv2_syscall(&memory); return !memory.gpr[3] && memory.gpr[6] == flags;
            };
            if (!receive(0x40) || cellGcmVideoNext(epoch + period - 1, &edge)) return 41;
            if(!strcmp(argv[1],"rsx_context_flip_pending")) {
                // A shared-device write cannot replace this queue's retained VBlank completion.
                vm_write32(VM_RSX_DEVICE_BASE+0x30,1);cellGcm_rsx_process_fifo();
                if(synthetic_scanout_calls || cellGcm_original_frames_presented() ||
                   vm_read32(driver+0x1100)!=0x40000002) return 90;
                vm_write32(VM_RSX_DEVICE_BASE+0x30,0);
            }
            cellGcm_rsx_process_fifo();
            if (vm_read32(VM_RSX_DEVICE_BASE + 0x30)) return 42;
            if (!strcmp(argv[1], "rsx_context_queue_metadata")) attribute(id, 0x104, 1, (64ull << 32) | 64, (256ull << 32) | 0x10000);
            u64 ticks = 0;
            while (cellGcmVideoNext(ppu_timebase_now() + period, &edge)) {
                cellGcmVideoTick(edge); ++ticks;
                if (!receive(2) || (edge <= synthetic_queue_completed && vm_read32(VM_RSX_DEVICE_BASE + 0x30))) return 48;
                if (vm_read32(VM_RSX_DEVICE_BASE + 0x30)) break;
                if (ticks > 240) return 49;
            }
            if (edge <= synthetic_queue_completed || edge > queue_finished + period ||
                vm_read64(driver + 0x1118) != edge || vm_read64(driver + 0x1128) != ticks ||
                vm_read32(driver + 0x1114) != (u32)edge || vm_read32(driver + 0x1134) != (u32)(edge >> 32) ||
                vm_read32(VM_RSX_DEVICE_BASE + 0x30) != 1) return 43;
            ppu_gcm_pump(); if (gcm_callbacks) return 54;
            if(cpu_flip) {
                cellGcm_rsx_process_fifo();
                if(synthetic_scanout_calls || cellGcm_original_frames_presented() ||
                    vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=flip_header ||
                    attribute(id,0x102,2,0x80000001)!=(u32)-17 ||
                    attribute(id,0x102,1,0x80000001)) return 85;
            }
            if (!strcmp(argv[1], "rsx_context_scanout_backend")) semaphore_backend.scanout = nullptr;
            cellGcm_rsx_process_fifo();
            if (vm_read32(VM_RSX_CONTEXT_BASE + 0x44) != flip_put || synthetic_scanout_calls != 1 ||
                vm_read32(reports + 0x10) != UINT32_MAX || (vm_read32(driver + 0x1100) & 0x80000000u) ||
                cellGcm_original_frames_presented()) return 44;
            if(crossline) {
                vm_write32(mapped+flip_header,0);vm_write32(mapped+flip_header+4,0);
            }
            if(hsync) {
                for(unsigned poll=0;poll<9;++poll) cellGcm_rsx_process_fifo();
                if(vm_read32(VM_RSX_CONTEXT_BASE+0x44)!=flip_put || cellGcm_original_frames_presented()) return 84;
                while(ppu_timebase_now()<edge) std::this_thread::yield();
            }
            const u64 scanout_start=ppu_timebase_now();
            synthetic_scanout_result = 1; cellGcm_rsx_process_fifo();
            if(hsync) {
                const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(1);
                while(!cellGcm_original_frames_presented() && std::chrono::steady_clock::now()<limit) cellGcm_rsx_process_fifo();
            }
            if (!receive(0x10) || synthetic_scanout_calls != (hsync?11u:2u) || synthetic_scanout_early ||
                vm_read32(VM_RSX_CONTEXT_BASE + 0x44) != flip_put || vm_read32(driver + 0x1108) != 1 ||
                (hsync ? vm_read64(driver+0x10F8)<scanout_start+4260 : vm_read64(driver+0x10F8)!=edge) || vm_read32(driver + 0x1100) != 0x80000002 ||
                cellGcm_original_frames_presented() != 1) return 45;
            for (u32 i = 0; i < 16; i += 4) if (vm_read32(reports + 0x10 + i)) return 46;
            if (attribute(id, 1, 0, 0)) return 47;
            const u64 count_before_disable = vm_read64(driver + 0x1128);
            const u64 time_before_disable = vm_read64(driver + 0x1118);
            if (attribute(id, 0x108, 1, 4, 1) ||
                !cellGcmVideoNext(epoch + period * (ticks + 2), &edge)) return 71;
            cellGcmVideoTick(edge);
            memory.gpr[11] = 130; memory.gpr[3] = queue; memory.gpr[4] = 0x31200; memory.gpr[5] = 1000;
            lv2_syscall(&memory);
            if ((u32)memory.gpr[3] != (u32)CELL_ETIMEDOUT ||
                vm_read64(driver + 0x1128) != count_before_disable ||
                vm_read64(driver + 0x1118) != time_before_disable) return 72;
            if (attribute(id, 0x108, 1, 2, 1) || attribute(id, 0x108, 1, 2, 1) ||
                !cellGcmVideoNext(epoch + period * (ticks + 3), &edge)) return 73;
            cellGcmVideoTick(edge);
            if (!receive(2) || vm_read64(driver + 0x1128) != count_before_disable + 1 ||
                vm_read64(driver + 0x1118) != edge) return 74;
            rsx_set_backend(nullptr); synthetic_submits = 0;
            const u32 flip_status = driver + 0x10C0;
            if (attribute(id, 0x10A, 0, 0, 0x80000000) || vm_read32(flip_status) != 0x80000000 ||
                attribute(id, 0x10A, 0, 0x80000000, 0x123) || vm_read32(flip_status) != 0x80000123 ||
                attribute(id, 0x10A, 2, 0, 0) != (u32)-17 || vm_read32(flip_status) != 0x80000123 ||
                attribute(id, 0x10A, 0, 0x100000000ull, 0) != (u32)-17 || vm_read32(flip_status) != 0x80000123) return 19;
            rsx_backend fifo_backend{}; fifo_backend.submit = synthetic_submit;
            rsx_set_backend(&fifo_backend);
            vm_write32(mapped, 0); vm_write32(mapped + 4, 0);
            if (attribute(id, 1, 0, 8) || attribute(id, 1, 0, 0) ||
                vm_read32(VM_RSX_CONTEXT_BASE + 0x40) || vm_read32(VM_RSX_CONTEXT_BASE + 0x44)) return 48;
            synthetic_submits = 0;
            if (attribute(id, 1, 4, 8) || vm_read32(VM_RSX_CONTEXT_BASE + 0x40) != 8 ||
                vm_read32(VM_RSX_CONTEXT_BASE + 0x44) != 4 || synthetic_submits != 1 || synthetic_report_early) return 18;
            if (!strcmp(argv[1], "rsx_context_fifo_pending")) {
                if (attribute(id, 1, 0, 0)) return 49;
                const u32 acquire[] = {0x40060, 0x66606660, 0x40064, 0x90, 0x40068, 0x12345678};
                for (u32 i = 0; i < 6; ++i) vm_write32(mapped + i * 4, acquire[i]);
                if (attribute(id, 1, 0, 24)) return 50;
                attribute(id, 1, 0, 0); return 2;
            }
            rsx_set_backend(nullptr);
            vm_shutdown(); std::puts("Verified RSX context backing, ABI, real interrupt delivery and shared control"); return 0;
        }
        vm_write32(0x31004, 0xA5A5A5A5);
        if (allocate(0x31004, 0x31020, 0x100000) != (u32)CELL_ENOMEM || vm_read32(0x31004) != 0xA5A5A5A5 ||
            vm_read32((u32)local + 0x1FFFFC) != 0xCAFEBABE) return 8;
        vm_shutdown(); std::puts("Verified real RSX local allocation, capacity, backing, endian outputs and failed-call preservation");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "audio_host")) {
        if (vm_init()) return 1;
        if (vm_commit(0x30000, 0x10000)) return 4;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        ps3_load_prx_modules();
        ppu_context audio{};
        audio.gpr[1] = 0x3FF00;
        const u32 param = 0x31000, output = 0x31100, config = 0x31204;
        for (unsigned cycle = 0; cycle < 2; ++cycle) {
            if (cellAudioInit() || (u32)cellAudioInit() != (u32)CELL_AUDIO_ERROR_ALREADY_INIT) return 2;
            vm_write64(param, 3); vm_write64(param + 8, 8); vm_write64(param + 16, 0);
            vm_write64(param + 24, 0); vm_write32(output, 0xA5A5A5A5);
            audio.gpr[4] = output; call(audio, "cellAudioPortOpen", param);
            if ((u32)audio.gpr[3] != (u32)CELL_AUDIO_ERROR_PARAM || vm_read32(output) != 0xA5A5A5A5) return 5;
            u32 first_buffer = 0;
            for (u32 port = 0; port < 8; ++port) {
                vm_write64(param, port & 1 ? 2 : 8);
                audio.gpr[4] = output; call(audio, "cellAudioPortOpen", param);
                if (audio.gpr[3] || vm_read32(output) != port) return 6;
                vm_write32(config - 4, 0xA5A5A5A5); vm_write32(config + 32, 0xA5A5A5A5);
                audio.gpr[4] = config; call(audio, "cellAudioGetPortConfig", port);
                const u32 buffer = vm_read32(config + 28), bytes = vm_read32(config + 24), index = vm_read32(config);
                if (audio.gpr[3] || vm_read32(config - 4) != 0xA5A5A5A5 || vm_read32(config + 32) != 0xA5A5A5A5 ||
                    vm_read32(config + 4) != 1 || vm_read64(config + 8) != (port & 1 ? 2u : 8u) ||
                    vm_read64(config + 16) != 8 || bytes != (port & 1 ? 16384u : 65536u) ||
                    !ps3_native_guest_range_backed(buffer, bytes) || ps3_native_guest_range_backed(buffer + bytes, 4) ||
                    !ps3_native_guest_range_backed(index, 8) || vm_read64(index)) return 7;
                if (!port) first_buffer = buffer;
            }
            vm_write32(output, 0xA5A5A5A5);
            audio.gpr[4] = output; call(audio, "cellAudioPortOpen", param);
            if ((u32)audio.gpr[3] != (u32)CELL_AUDIO_ERROR_PORT_FULL || vm_read32(output) != 0xA5A5A5A5) return 8;
            call(audio, "cellAudioPortStart", 0);
            if (audio.gpr[3]) return 11;
            audio.gpr[4] = config; call(audio, "cellAudioGetPortConfig", 0);
            if (audio.gpr[3] || vm_read32(config + 4) != 2) return 12;
            const u32 read_index = vm_read32(config);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            while (!vm_read64(read_index) && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if (!vm_read64(read_index) || vm_read64(read_index) >= 8) return 13;
            call(audio, "cellAudioPortStop", 0);
            if (audio.gpr[3]) return 14;
            const u64 stopped_index = vm_read64(read_index);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (vm_read64(read_index) != stopped_index) return 15;
            for (u32 port = 0; port < 8; ++port) {
                call(audio, "cellAudioPortClose", port);
                if (audio.gpr[3]) return 9;
            }
            if (ps3_native_guest_range_backed(first_buffer, 4)) return 10;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (cellAudioQuit() || (u32)cellAudioQuit() != (u32)CELL_AUDIO_ERROR_NOT_INIT) return 3;
        }
        vm_shutdown();
        std::puts("Verified real host audio consumption/start/stop and eight guest ports twice; no game PCM supplied");
        return 0;
    }
    ppu_context ctx{};
    ctx.gpr[1] = 0xD00FFFF0;
    if (argc == 2 && (!strcmp(argv[1], "language") || !strcmp(argv[1], "language_other") || !strcmp(argv[1], "enter_button"))) {
        if (vm_init()) return 1;
        g_ppu_main_stack_addr = 0xD0100000; g_ppu_main_stack_size = 0x20000;
        const u32 output = 0xD0101004;
        for (u32 a = output - 4; a <= output + 4; a += 4) vm_write32(a, 0xA5A5A5A5);
        ctx.gpr[4] = output;
        const bool button = !strcmp(argv[1], "enter_button");
        const u32 preference = button ? 0x112 : !strcmp(argv[1], "language_other") ? 0x116 : 0x111;
        call(ctx, "cellSysutilGetSystemParamInt", preference);
        const auto language = vm_read32(output);
        if (ctx.gpr[3] || language > (button ? 1u : 19u) || vm_read32(output - 4) != 0xA5A5A5A5 ||
            vm_read32(output + 4) != 0xA5A5A5A5) return 1;
        std::printf("[language-value] %u\n", language);
        for (const u64 bad : {0ull, 0xFFFFFFFEull, 0x1D0101004ull}) {
            ctx.gpr[4] = bad; call(ctx, "cellSysutilGetSystemParamInt", preference);
            if ((u32)ctx.gpr[3] != (u32)CELL_SYSUTIL_ERROR_VALUE || vm_read32(output) != language) return 2;
        }
        vm_shutdown(); return 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "tty") || !strcmp(argv[1], "tty_spu") || !strcmp(argv[1], "tty_channel"))) {
        if (vm_init()) return 1;
        lv2_init_syscalls();
        g_ppu_main_stack_addr = 0xD0100000; g_ppu_main_stack_size = 0x20000;
        const u32 data = 0xD0102000, count = 0xD0101000, size = 0x4011;
        for (u32 i = 0; i < size; ++i) vm_base[data + i] = (uint8_t)(i % 251);
        vm_write32(count - 4, 0xA5A5A5A5); vm_write32(count + 4, 0xA5A5A5A5);
        ctx.gpr[11] = 403; ctx.gpr[3] = !strcmp(argv[1], "tty_channel") ? 3 : !strcmp(argv[1], "tty_spu") ? 2 : 0;
        ctx.gpr[4] = data; ctx.gpr[5] = size; ctx.gpr[6] = count;
        lv2_syscall(&ctx);
        if (ctx.gpr[3] || vm_read32(count) != size || vm_read32(count - 4) != 0xA5A5A5A5 ||
            vm_read32(count + 4) != 0xA5A5A5A5) return 1;
        ctx.gpr[3] = 0; ctx.gpr[4] = 0x1D0102000ull; lv2_syscall(&ctx);
        if ((u32)ctx.gpr[3] != (u32)CELL_EFAULT || vm_read32(count) != size) return 2;
        ctx.gpr[3] = 0; ctx.gpr[4] = data; ctx.gpr[6] = 0xFFFFFFFE; lv2_syscall(&ctx);
        if ((u32)ctx.gpr[3] != (u32)CELL_EFAULT || vm_read32(count) != size) return 3;
        ctx.gpr[3] = 16; ctx.gpr[6] = count; lv2_syscall(&ctx);
        if ((u32)ctx.gpr[3] != (u32)CELL_EINVAL) return 4;
        ctx.gpr[3] = 0; ctx.gpr[4] = 0; ctx.gpr[5] = 0; lv2_syscall(&ctx);
        if (ctx.gpr[3] || vm_read32(count)) return 5;
        vm_shutdown();
        return 0;
    }
    if (argc >= 2 && !strncmp(argv[1], "fs", 2)) {
        if (!strcmp(argv[1], "fs_not_ready")) {
            call(ctx, "cellSysmoduleLoadModule", 0xE);
            return 1;
        }
        if (argc != 3 || vm_init() != 0) return 1;
        lv2_init_syscalls();
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        ctx.gpr[1] = 0xD00FFFF0;
        ppu_vfs_root = argv[2];
        ppu_fs_register();
        if(!strncmp(argv[1],"fs_mkdir",8)) {
            uint8_t control[32]{};control[0]=0x40;ppu_process_set_control(control,sizeof control);
            auto make=[&](const char* path,u32 mode=0700) {
                strcpy((char*)vm_base+0x30000,path);ctx.gpr[11]=811;ctx.gpr[3]=0x30000;ctx.gpr[4]=mode;
                lv2_syscall(&ctx);return (u32)ctx.gpr[3];
            };
            if(!strcmp(argv[1],"fs_mkdir_mode")) { make("/dev_hdd0/unsupported",01755);return 20; }
            if(!strcmp(argv[1],"fs_mkdir_rights")) {
                control[0]=0;ppu_process_set_control(control,sizeof control);make("/dev_hdd0/denied");return 21;
            }
            if(!strcmp(argv[1],"fs_mkdir_escape")) { make("/dev_hdd0/escape/outside");return 22; }
            auto write_open=[&](const char* path,u32 flags=2,u32 mode=0) {
                strcpy((char*)vm_base+0x30000,path);ctx.gpr[11]=801;ctx.gpr[3]=0x30000;
                ctx.gpr[4]=flags;ctx.gpr[5]=0x31000;ctx.gpr[6]=mode;ctx.gpr[7]=ctx.gpr[8]=0;
                lv2_syscall(&ctx);return (u32)ctx.gpr[3];
            };
            if(!strcmp(argv[1],"fs_mkdir_existing_write")) {
                control[0]=0;ppu_process_set_control(control,sizeof control);write_open("/dev_hdd0/own.txt");return 23;
            }
            if(strcmp(argv[1],"fs_mkdir_stat")) {
                ctx.gpr[11]=811;ctx.gpr[3]=UINT64_C(0x100030000);ctx.gpr[4]=0700;lv2_syscall(&ctx);
                if((u32)ctx.gpr[3]!=(u32)CELL_EFAULT) return 1;
                if(make("relative")!=(u32)CELL_ENOENT || make("/dev_bdvd/new")!=(u32)CELL_EROFS ||
                   make("/dev_hdd0/absent/child")!=(u32)CELL_ENOENT ||
                   make("/dev_hdd0/own.txt/child")!=(u32)CELL_ENOTDIR ||
                   make("/dev_hdd0/own.txt")!=(u32)CELL_EEXIST) return 2;
                if(make("/dev_hdd0/ação") || make("/dev_hdd0/ação")!=(u32)CELL_EEXIST) return 3;
                vm_write32(0x31000,0xA5A5A5A5);
                if(write_open("/dev_hdd0/absent")!=(u32)CELL_ENOENT ||
                   write_open("/dev_hdd0/own.txt/child")!=(u32)CELL_ENOTDIR ||
                   write_open("/dev_bdvd/own.txt")!=(u32)CELL_EROFS ||
                   write_open("/dev_hdd0/ação")!=(u32)CELL_EISDIR || vm_read32(0x31000)!=0xA5A5A5A5) return 6;
                if(make("/dev_hdd0/shared",0755)) return 7;
                // Root control owns the whole internal HDD: existing and newly created files.
                for(const u32 flags:{2u,0x42u}) {
                    if(write_open(flags==2 ? "/dev_hdd0/own.txt" : "/dev_hdd0/shared/new",flags,flags==2 ? 0 : 0666)) return 8;
                    ctx.gpr[11]=804;ctx.gpr[3]=vm_read32(0x31000);lv2_syscall(&ctx);if(ctx.gpr[3]) return 9;
                }
                // Path control E000000F: chmod with the mkdir layout and its own completion word.
                auto change=[&](const char* path,u32 mode) {
                    strcpy((char*)vm_base+0x30000,path);vm_write32(0x33000,0x28);vm_write32(0x33004,0x10);vm_write32(0x33008,0x20);
                    vm_write32(0x3300C,(u32)strlen(path)+1);vm_write32(0x33010,0x30000);vm_write32(0x33018,mode);vm_write32(0x33020,0xA5A5A5A5);
                    ctx.gpr[11]=817;ctx.gpr[3]=UINT64_MAX;ctx.gpr[4]=0xE000000Fu;ctx.gpr[5]=0x33000;ctx.gpr[6]=0x28;lv2_syscall(&ctx);
                    return ctx.gpr[3] ? 0xFFFFFFFFu : vm_read32(0x33020);
                };
                auto path_call=[&](u32 number,const char* path,u64 argument=0) {
                    strcpy((char*)vm_base+0x30000,path);ctx.gpr[11]=number;ctx.gpr[3]=0x30000;ctx.gpr[4]=argument;
                    lv2_syscall(&ctx);return (u32)ctx.gpr[3];
                };
                if(change("/dev_hdd0/shared/new",0640) || path_call(808,"/dev_hdd0/shared/new",0x32000) ||
                   vm_read32(0x32000)!=(0x8000|0640) || change("/dev_hdd0/absent",0600)!=(u32)CELL_ENOENT) return 11;
                // Syscall 847 grows with zeroes and shrinks; 839 synchronizes the whole mount.
                if(path_call(847,"/dev_hdd0/shared/new",0x100000) || path_call(808,"/dev_hdd0/shared/new",0x32000) ||
                   vm_read64(0x32024)!=0x100000 || path_call(847,"/dev_hdd0/shared/new",3) ||
                   path_call(808,"/dev_hdd0/shared/new",0x32000) || vm_read64(0x32024)!=3 ||
                   path_call(847,"/dev_hdd0/shared/new",UINT64_MAX)!=(u32)CELL_EINVAL ||
                   path_call(847,"/dev_hdd0/absent",1)!=(u32)CELL_ENOENT) return 12;
                if(path_call(839,"/dev_hdd0")) return 13;
                // Path control E000000B renames inside one mount and never replaces an entry silently.
                {
                    auto rename=[&](const char* from,const char* to) {
                        strcpy((char*)vm_base+0x30000,from);strcpy((char*)vm_base+0x30400,to);
                        const u32 request[]={0x30,0x10,0x28,(u32)strlen(from)+1,0x30000,0,(u32)strlen(to)+1,0x30400,0,0,0xA5A5A5A5,0};
                        for(u32 i=0;i<12;++i) vm_write32(0x33000+i*4,request[i]);
                        ctx.gpr[11]=817;ctx.gpr[3]=UINT64_MAX;ctx.gpr[4]=0xE000000Bu;ctx.gpr[5]=0x33000;ctx.gpr[6]=0x30;lv2_syscall(&ctx);
                        return ctx.gpr[3] ? 0xFFFFFFFFu : vm_read32(0x33028);
                    };
                    if(rename("/dev_hdd0/absent","/dev_hdd0/shared/moved")!=(u32)CELL_ENOENT ||
                       rename("/dev_hdd0/shared/new","/dev_hdd0/none/moved")!=(u32)CELL_ENOENT ||
                       rename("/dev_hdd0/shared/new","/dev_flash/moved")!=(u32)CELL_EXDEV ||
                       rename("/dev_hdd0/shared/new","/dev_hdd0/shared/moved") ||
                       path_call(808,"/dev_hdd0/shared/new",0x32000)!=(u32)CELL_ENOENT ||
                       path_call(808,"/dev_hdd0/shared/moved",0x32000) || vm_read64(0x32024)!=3 || vm_read32(0x32000)!=(0x8000|0640) ||
                       rename("/dev_hdd0/shared","/dev_hdd0/renamed") || rename("/dev_hdd0/renamed","/dev_hdd0/shared") ||
                       rename("/dev_hdd0/shared/moved","/dev_hdd0/shared/new")) return 44;
                }
                // Syscall 832 resizes through the descriptor: offset kept, new space reads as zeroes.
                {
                    if(write_open("/dev_hdd0/shared/new",2,0)) return 41;
                    const u32 file=vm_read32(0x31000);
                    auto on_file=[&](u32 number,u64 a,u64 b=0,u64 d=0) {
                        ctx.gpr[11]=number;ctx.gpr[3]=file;ctx.gpr[4]=a;ctx.gpr[5]=b;ctx.gpr[6]=d;lv2_syscall(&ctx);return (u32)ctx.gpr[3];
                    };
                    strcpy((char*)vm_base+0x33200,"abcdef");
                    if(on_file(803,0x33200,6,0x33240) || on_file(832,2) || on_file(832,8) || on_file(832,UINT64_MAX)!=(u32)CELL_EINVAL ||
                       on_file(818,0,1,0x33240) || vm_read64(0x33240)!=6 || on_file(818,0,0,0x33240) ||
                       on_file(802,0x33210,16,0x33240) || vm_read64(0x33240)!=8 ||
                       memcmp(vm_base+0x33210,"ab\0\0\0\0\0\0",8) || on_file(804,0)) return 42;
                    ctx.gpr[11]=832;ctx.gpr[3]=file;ctx.gpr[4]=1;lv2_syscall(&ctx);
                    if((u32)ctx.gpr[3]!=(u32)CELL_EBADF) return 43;
                }
                // Syscall 815 stores {actime, modtime}; its structure is copied before the path is resolved.
                vm_write64(0x33100,1000000000);vm_write64(0x33108,1100000000);
                if(path_call(815,"/dev_hdd0/shared/new",0x33100) || path_call(808,"/dev_hdd0/shared/new",0x32000) ||
                   vm_read64(0x32014)!=1100000000 || path_call(815,"/dev_hdd0/shared/new")!=(u32)CELL_EFAULT ||
                   path_call(815,"/dev_hdd0/absent",0x33100)!=(u32)CELL_ENOENT) return 40;
                // Path control E0000017 is the same resize with its size in the request.
                auto control_call=[&](u32 op,u32 bytes,int fd=-1) {
                    ctx.gpr[11]=817;ctx.gpr[3]=(u64)(int64_t)fd;ctx.gpr[4]=op;ctx.gpr[5]=bytes ? 0x33000 : 0;ctx.gpr[6]=bytes;
                    lv2_syscall(&ctx);return (u32)ctx.gpr[3];
                };
                auto resize=[&](const char* path,u64 size) {
                    strcpy((char*)vm_base+0x30000,path);vm_write32(0x33000,0x28);vm_write32(0x33004,0x10);vm_write32(0x33008,0x20);
                    vm_write32(0x3300C,(u32)strlen(path)+1);vm_write32(0x33010,0x30000);vm_write64(0x33018,size);vm_write32(0x33020,0xA5A5A5A5);
                    return control_call(0xE0000017,0x28) ? 0xFFFFFFFFu : vm_read32(0x33020);
                };
                if(resize("/dev_hdd0/shared/new",0x12345) || path_call(808,"/dev_hdd0/shared/new",0x32000) ||
                   vm_read64(0x32024)!=0x12345 || resize("/dev_hdd0/absent",1)!=(u32)CELL_ENOENT) return 14;
                // Control C0000008: UFS accepts one cache request, FAT mounts have nothing to size.
                auto buffer=[&](const char* path,u32 size,u32 flags) {
                    strcpy((char*)vm_base+0x30000,path);memset(vm_base+0x33000,0,0x30);vm_write32(0x33004,0xC0000008);
                    vm_write64(0x33010,0xFFFFFFFF);vm_write32(0x33018,size);vm_write32(0x3301C,flags);
                    vm_write32(0x33020,0x30000);vm_write32(0x33024,(u32)strlen(path));vm_write32(0x33028,0xA5A5A5A5);
                    const auto result=control_call(0xC0000008,0x30);return result==vm_read32(0x33028) ? result : 0xFFFFFFFFu;
                };
                if(buffer("/dev_hdd0",0x60000,0x803)!=(u32)CELL_EINVAL || buffer("/dev_hdd0",0x60000,0x802) ||
                   buffer("/dev_hdd0",0,0x802)!=(u32)CELL_EBUSY || buffer("/dev_flash2",0x60000,0x804) ||
                   buffer("/dev_flash2",0x60000,0x802)) return 15;
                // C0000022/23 answer VSH alone, without a descriptor.
                ppu_process_set_authority(UINT64_C(0x1010000001000003));
                if(control_call(0xC0000022,0)!=(u32)CELL_ENOSYS) return 16;
                ppu_process_set_authority(UINT64_C(0x10700005FF000001));
                if(control_call(0xC0000022,0) || control_call(0xC0000023,0) || control_call(0xC0000022,0,3)!=(u32)CELL_ENOSYS) return 17;
            }
            strcpy((char*)vm_base+0x30000,"/dev_hdd0/shared");
            ctx.gpr[11]=808;ctx.gpr[3]=0x30000;ctx.gpr[4]=0x32000;lv2_syscall(&ctx);
            if(ctx.gpr[3] || vm_read32(0x32000)!=(0x4000|0755)) return 10;
            strcpy((char*)vm_base+0x30000,"/dev_hdd0/ação");
            ctx.gpr[11]=808;ctx.gpr[3]=0x30000;ctx.gpr[4]=0x32000;lv2_syscall(&ctx);
            if(ctx.gpr[3] || vm_read32(0x32000)!=(0x4000|0700)) return 4;
            uint32_t mode=0;
            if(!ps3_native_storage_directory_mode("/dev_hdd0/ação",&mode) || mode!=0700) return 5;
            vm_shutdown();puts("Real mkdir: Unicode, private permissions, persistent stat, existing/missing/file-parent/readonly errors");return 0;
        }
        if (!strncmp(argv[1],"fs_dir",6)) {
            const char* volume=!strcmp(argv[1],"fs_dir_flash3") ? "/dev_flash3" : "/dev_flash2";
            auto raw=[&](u32 sc,u64 a,u64 b=0,u64 d=0) {
                ctx.gpr[11]=sc; ctx.gpr[3]=a; ctx.gpr[4]=b; ctx.gpr[5]=d;
                lv2_syscall(&ctx); return (u32)ctx.gpr[3];
            };
            strcpy((char*)vm_base+0x30300,!strcmp(argv[1],"fs_dir_mount_device") ? "unknown-device" : "CELL_FS_IOS:BUILTIN_FLASH");
            strcpy((char*)vm_base+0x30400,"CELL_FS_FAT"); strcpy((char*)vm_base+0x30500,volume);
            uint8_t attributes[32]{}; ppu_process_set_control(attributes,sizeof attributes);
            if (raw(837,0x30300,0x30400,0x30500)!=(u32)CELL_EPERM) return 107;
            attributes[0]=0x40; ppu_process_set_control(attributes,sizeof attributes);
            ctx.gpr[6]=ctx.gpr[7]=ctx.gpr[8]=ctx.gpr[10]=0; ctx.gpr[9]=UINT64_MAX;
            if (raw(837,UINT64_MAX,0x30400,0x30500)!=(u32)CELL_EFAULT || raw(837,0x30300,0x30400,0x30500)!=(u32)CELL_EBUSY) return 108;
            strcpy((char*)vm_base+0x30000,!strcmp(argv[1],"fs_dir_escape") ? "/dev_flash2/escape" : volume);
            vm_write32(0x31000,0xA5A5A5A5);
            if (raw(805,0x30000,0x100031000ull)!=(u32)CELL_EFAULT || vm_read32(0x31000)!=0xA5A5A5A5) return 100;
            if (raw(805,0x30000,0x31000)) return 101;
            const u32 fd=vm_read32(0x31000);
            if (raw(806,fd,0x32000,0)!=(u32)CELL_EFAULT || raw(806,fd,0x100032000ull,0x31010)!=(u32)CELL_EFAULT) return 102;
            for (unsigned i=0;;++i) {
                if (i>100 || raw(806,fd,0x32000,0x31010)) return 103;
                const auto bytes=vm_read64(0x31010);
                if (!bytes) break;
                if (bytes!=258 || strlen((char*)vm_base+0x32002)!=vm_base[0x32001]) return 104;
                printf("[directory-entry] %u %s\n",vm_base[0x32000],(char*)vm_base+0x32002);
            }
            if (raw(807,fd) || raw(807,fd)!=(u32)CELL_EBADF || raw(806,fd,0x32000,0x31010)!=(u32)CELL_EBADF) return 105;
            strcpy((char*)vm_base+0x30000,(std::string(volume)+"/own.txt").c_str());
            if (raw(805,0x30000,0x31000)!=(u32)CELL_ENOTDIR) return 106;
            vm_shutdown(); return 0;
        }
        if (!strncmp(argv[1], "fs_data", 7)) {
            ps3_load_prx_modules();
            cellGame_set_title_id("TEST00001");
            g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
            const bool broken = !strcmp(argv[1], "fs_data_broken");
            const bool escape = !strcmp(argv[1], "fs_data_escape");
            const bool content=!strncmp(argv[1],"fs_data_content",15);
            const bool present = content || !strcmp(argv[1], "fs_data_present") || !strcmp(argv[1], "fs_data_size");
            std::strcpy((char*)vm_base + 0x30300, escape ? "../outside" : "TEST00001");
            std::memset(vm_base + 0x30400, 0xA5, 20);
            ctx.gpr[4] = 0x30300; ctx.gpr[5] = !strcmp(argv[1], "fs_data_present") ? 0 : 0x30404;
            call(ctx, "cellGameDataCheck", 3);
            const u32 expected = escape ? 0x8002CB07u : broken ? 0x8002CB05u : present ? 0 : 2;
            if ((u32)ctx.gpr[3] != expected || vm_read32(0x30400) != 0xA5A5A5A5 ||
                vm_read32(0x30410) != 0xA5A5A5A5) return 1;
            if (!broken && !escape) {
                if (ctx.gpr[5]) {
                    if (vm_read32(0x30408) != (present ? UINT32_MAX : 0) || vm_read32(0x3040C) != 3) return 2;
                    std::printf("[data-space-kb] %u\n", vm_read32(0x30404));
                }
                ctx.gpr[4] = 0x30300; ctx.gpr[5] = 0;
                call(ctx, "cellGameDataCheck", 3);
                if ((u32)ctx.gpr[3] != 0x8002CB23u) return 3;
            }
            if (!strcmp(argv[1], "fs_data_permit")) {
                ctx.gpr[4] = 0x30600; call(ctx, "cellGameContentPermit", 0x30500);
                return ctx.gpr[3] || vm_read8(0x30500) || vm_read8(0x30600) ? 4 : 0;
            }
            if(content) {
                u8 attributes[32]{};if(!ppu_process_set_control(attributes,sizeof attributes)) return 40;
                char info[128]{},user[128]{};
                if(cellGameContentPermitHost(info,user) || strcmp(user,"/dev_hdd0/game/TEST00001/USRDIR")) return 41;
                if(!strcmp(argv[1],"fs_data_content_foreign")) {
                    const auto process=guest_process_create();if(!process || !guest_process_bind(process) ||
                        !ppu_process_set_control(attributes,sizeof attributes)) return 42;
                    ps3_native_storage_mkdir("/dev_hdd0/game/TEST00001/USRDIR/foreign",0700);return 43;
                }
                if(!strcmp(argv[1],"fs_data_content_escape")) {
                    ps3_native_storage_mkdir("/dev_hdd0/game/TEST00002/USRDIR/escape",0700);return 44;
                }
                if(ps3_native_storage_mkdir("/dev_hdd0/game/TEST00001/USRDIR/ação//",0700) ||
                    ps3_native_storage_mkdir("/dev_hdd0/game/TEST00001/USRDIR/ação/",0700)!=(int32_t)CELL_EEXIST ||
                    ps3_native_storage_mkdir("/dev_hdd0/game/TEST00001/USRDIR/ação",0700)!=(int32_t)CELL_EEXIST) return 45;
                strcpy((char*)vm_base+0x30A00,"/dev_hdd0/game/TEST00001/USRDIR/ação/cache.idx");
                memset(vm_base+0x30D00,0xA5,0x38);
                vm_write32(0x30D04,0x30);vm_write32(0x30D08,0x10);vm_write32(0x30D0C,0x28);
                vm_write32(0x30D10,(u32)strlen((char*)vm_base+0x30A00));vm_write32(0x30D14,0x30A00);
                vm_write32(0x30D1C,0x42);vm_write32(0x30D20,0600);vm_write32(0x30D24,0);
                auto open_control=[&](u64 packet) {
                    ctx.gpr[11]=817;ctx.gpr[3]=UINT64_MAX;ctx.gpr[4]=0xE0000004;ctx.gpr[5]=packet;ctx.gpr[6]=0x30;
                    lv2_syscall(&ctx);return (u32)ctx.gpr[3];
                };
                if(open_control(UINT64_MAX)!=(u32)CELL_EFAULT || open_control(0x30D04) || vm_read32(0x30D2C) ||
                   vm_read32(0x30D00)!=0xA5A5A5A5 || vm_read32(0x30D34)!=0xA5A5A5A5 ||
                   vm_read32(0x30D18)!=0xA5A5A5A5 || vm_read32(0x30D28)!=0xA5A5A5A5) return 46;
                const u32 fd=vm_read32(0x30D30);memcpy(vm_base+0x30B00,"own-data",8);
                ctx.gpr[11]=803;ctx.gpr[3]=fd;ctx.gpr[4]=0x30B00;ctx.gpr[5]=8;ctx.gpr[6]=0x30C00;
                lv2_syscall(&ctx);if(ctx.gpr[3] || vm_read64(0x30C00)!=8) return 47;
                ctx.gpr[11]=804;ctx.gpr[3]=fd;lv2_syscall(&ctx);if(ctx.gpr[3]) return 48;
                vm_write32(0x30D1C,0);vm_write32(0x30D20,0);
                if(open_control(0x30D04) || vm_read32(0x30D2C)) return 49;
                const u32 read_fd=vm_read32(0x30D30);
                ctx.gpr[11]=802;ctx.gpr[3]=read_fd;ctx.gpr[4]=0x30B20;ctx.gpr[5]=8;ctx.gpr[6]=0x30C00;
                lv2_syscall(&ctx);if(ctx.gpr[3] || vm_read64(0x30C00)!=8 || memcmp(vm_base+0x30B20,"own-data",8)) return 50;
                ctx.gpr[11]=804;ctx.gpr[3]=read_fd;lv2_syscall(&ctx);if(ctx.gpr[3]) return 51;
                strcpy((char*)vm_base+0x30A00,"/dev_hdd0/game/TEST00001/USRDIR/ação/absent.idx");
                vm_write32(0x30D10,(u32)strlen((char*)vm_base+0x30A00));
                if(open_control(0x30D04) || vm_read32(0x30D2C)!=(u32)CELL_ENOENT || vm_read32(0x30D30)!=UINT32_MAX) return 52;
                puts("Permitted game-data writes: actual private directory/file, process and title namespace isolation");return 0;
            }
            if (!strncmp(argv[1], "fs_data_install", 15)) {
                std::memset(vm_base + 0x30700, 0, 212);
                std::strcpy((char*)vm_base + 0x30700, "Own instalação");
                std::strcpy((char*)vm_base + 0x30780, "TEST00001");
                std::strcpy((char*)vm_base + 0x3078C, "01.23");
                ctx.gpr[4] = 0x30500; ctx.gpr[5] = 0x30600;
                call(ctx, "cellGameCreateGameData", 0x30700);
                if (ctx.gpr[3] || std::strncmp((char*)vm_base + 0x30500, "/dev_hdd0/.native-install/", 25)) return 5;
                if (!strcmp(argv[1], "fs_data_install_unload")) {
                    call(ctx, "cellSysmoduleLoadModule", 0x3E);
                    call(ctx, "cellSysmoduleUnloadModule", 0x3E);
                    return 9;
                }
                if (!strcmp(argv[1], "fs_data_install_stage")) return 0;
                call(ctx, "cellSysmoduleLoadModule", 0xE);
                const std::string filename = std::string((char*)vm_base + 0x30600) +
                    (!strcmp(argv[1], "fs_data_install_escape") ? "/escape.bin" : "/ação.bin");
                std::strcpy((char*)vm_base + 0x30A00, filename.c_str());
                ctx.gpr[4] = 0x202; ctx.gpr[5] = 0x100030900ull; ctx.gpr[6] = ctx.gpr[7] = 0;
                call(ctx, "cellFsOpen", 0x30A00);
                if ((u32)ctx.gpr[3] != (u32)CELL_EFAULT) return 10;
                ctx.gpr[4] = !strcmp(argv[1], "fs_data_install_escape") ? 0x202 : 0xC2;
                ctx.gpr[5] = 0x30900; call(ctx, "cellFsOpen", 0x30A00);
                if (ctx.gpr[3]) return 11;
                const u32 data_fd = vm_read32(0x30900);
                uint8_t payload[20]; for (unsigned i = 0; i < 20; ++i) payload[i] = (uint8_t)i;
                std::memcpy(vm_base + 0x30B00, payload, 20);
                ctx.gpr[4] = 0x30B00; ctx.gpr[5] = 20; ctx.gpr[6] = 0x30B00;
                call(ctx, "cellFsWrite", data_fd);
                if (ctx.gpr[3] || vm_read64(0x30B00) != 20) return 12;
                call(ctx, "cellFsFsync", data_fd); if (ctx.gpr[3]) return 25;
                ctx.gpr[4] = 0x30C00; call(ctx, "cellFsFstat", data_fd);
                if (ctx.gpr[3] || vm_read64(0x30C24) != 20 || vm_read64(0x30C2C) != 4096) return 13;
                ctx.gpr[4] = 0; ctx.gpr[5] = 0; ctx.gpr[6] = 0x30910; call(ctx, "cellFsLseek", data_fd);
                if (ctx.gpr[3] || vm_read64(0x30910)) return 14;
                ctx.gpr[4] = 0x30B00; ctx.gpr[5] = 20; ctx.gpr[6] = 0x30910; call(ctx, "cellFsRead", data_fd);
                if (ctx.gpr[3] || vm_read64(0x30910) != 20 || std::memcmp(vm_base + 0x30B00, payload, 20)) return 15;
                ctx.gpr[4] = 0xC2; ctx.gpr[5] = 0x30920; ctx.gpr[6] = ctx.gpr[7] = 0;
                call(ctx, "cellFsOpen", 0x30A00);
                if ((u32)ctx.gpr[3] != (u32)CELL_EEXIST) return 16;
                call(ctx, "cellFsClose", data_fd); if (ctx.gpr[3]) return 17;
                ctx.gpr[4] = 0x402; ctx.gpr[5] = 0x30900; ctx.gpr[6] = ctx.gpr[7] = 0;
                call(ctx, "cellFsOpen", 0x30A00); if (ctx.gpr[3]) return 18;
                const u32 append_fd = vm_read32(0x30900);
                vm_write8(0x30B00, 0xEE); ctx.gpr[4] = 0x30B00; ctx.gpr[5] = 1; ctx.gpr[6] = 0x30910;
                call(ctx, "cellFsWrite", append_fd); if (ctx.gpr[3] || vm_read64(0x30910) != 1) return 19;
                call(ctx, "cellFsClose", append_fd); if (ctx.gpr[3]) return 20;
                ctx.gpr[4] = 0; ctx.gpr[5] = 0x30900; ctx.gpr[6] = ctx.gpr[7] = 0;
                call(ctx, "cellFsOpen", 0x30A00); if (ctx.gpr[3]) return 21;
                const u32 read_fd = vm_read32(0x30900);
                call(ctx, "cellFsFsync", read_fd);
                if ((u32)ctx.gpr[3] != (u32)CELL_EBADF) return 26;
                ctx.gpr[4] = 0x30B00; ctx.gpr[5] = 21; ctx.gpr[6] = 0x30910;
                call(ctx, "cellFsRead", read_fd);
                if (ctx.gpr[3] || vm_read64(0x30910) != 21 || std::memcmp(vm_base + 0x30B00, payload, 20) || vm_read8(0x30B14) != 0xEE) return 22;
                call(ctx, "cellFsClose", read_fd); if (ctx.gpr[3]) return 23;
                call(ctx, "cellFsFsync", read_fd);
                if ((u32)ctx.gpr[3] != (u32)CELL_EBADF) return 27;
                ctx.gpr[4] = 0x30C00; call(ctx, "cellFsStat", 0x30A00);
                if (ctx.gpr[3] || vm_read64(0x30C24) != 21) return 24;
                std::strcpy((char*)vm_base + 0x30800, "Updated title"); ctx.gpr[4] = 0x30800;
                call(ctx, "cellGameSetParamString", 1); if (ctx.gpr[3]) return 7;
                std::strcpy((char*)vm_base + 0x30800, "Título local"); ctx.gpr[4] = 0x30800;
                call(ctx, "cellGameSetParamString", 19); if (ctx.gpr[3]) return 8;
                if (!strcmp(argv[1], "fs_data_install_race")) {
                    namespace fs = std::filesystem;
#ifdef _WIN32
                    fs::path hdd(_wgetenv(L"PS3_HDD0_ROOT"));
#else
                    fs::path hdd(std::getenv("PS3_HDD0_ROOT"));
#endif
                    fs::create_directories(hdd / "game/TEST00001");
                }
                ctx.gpr[4] = 0x30600; call(ctx, "cellGameContentPermit", 0x30500);
                if (ctx.gpr[3] || std::strcmp((char*)vm_base + 0x30500, "/dev_hdd0/game/TEST00001") ||
                    std::strcmp((char*)vm_base + 0x30600, "/dev_hdd0/game/TEST00001/USRDIR")) return 6;
            }
            vm_shutdown(); return 0;
        }
        if (!strcmp(argv[1], "fs_boot") || !strcmp(argv[1], "fs_boot_broken")) {
            ps3_load_prx_modules();
            vm_write32(0x30040,0xA5A5A5A5);
            ctx.gpr[4] = 0x30010; ctx.gpr[5] = 0x30020; ctx.gpr[6] = 0x30040;
            call(ctx, "cellGameBootCheck", 0x30000);
            if (!strcmp(argv[1], "fs_boot_broken")) { vm_shutdown(); return (int64_t)ctx.gpr[3] < 0 ? 0 : 94; }
            if (ctx.gpr[3] || vm_read32(0x30000) != 1 || vm_read32(0x30010) != 0 ||
                vm_read32(0x30040)!=0xA5A5A5A5 ||
                vm_read32(0x30024) || vm_read32(0x30028)) return 52;
            std::printf("[boot-space-kb] %u\n", vm_read32(0x30020));
            call(ctx, "cellSysmoduleLoadModule", 0x3E);
            call(ctx, "cellSysmoduleUnloadModule", 0x3E);
            if (ctx.gpr[3]) return 285;
            call(ctx, "cellSysmoduleIsLoaded", 0x3E);
            if ((u32)ctx.gpr[3] != 0x80012003u) return 286;
            call(ctx, "cellSysmoduleLoadModule", 0x3E);
            ctx.gpr[4] = 0x30010; ctx.gpr[5] = 0x30020; ctx.gpr[6] = 0x30040;
            call(ctx, "cellGameBootCheck", 0x30000);
            if (ctx.gpr[3]) return 287;
            ctx.gpr[4] = 0x30300; ctx.gpr[5] = 32;
            call(ctx, "cellGameGetParamString", 100);
            if (ctx.gpr[3] || std::strcmp((char*)vm_base + 0x30300, "TEST00001")) return 54;
            ctx.gpr[4] = 0x30200;
            call(ctx, "cellGameContentPermit", 0x30100);
            if (ctx.gpr[3] || std::strcmp((char*)vm_base + 0x30100, "/dev_bdvd/PS3_GAME") ||
                std::strcmp((char*)vm_base + 0x30200, "/dev_bdvd/PS3_GAME/USRDIR")) return 53;
            vm_shutdown(); return 0;
        }
        call(ctx, "cellSysmoduleIsLoaded", 0xE);
        if ((int64_t)ctx.gpr[3] >= 0) return 18;
        call(ctx, "cellSysmoduleLoadModule", 0xE);
        if (ctx.gpr[3]) return 19;
        call(ctx, "cellSysmoduleIsLoaded", 0xE);
        if (ctx.gpr[3]) return 20;
        if (!strcmp(argv[1], "fs_relative")) {
            for (const char* relative : {"PS3_GAME/own.txt", "./PS3_GAME/own.txt", "../outside.txt", "", "C:\\host-file", "CON"}) {
                std::strcpy((char*)vm_base + 0x30000, relative);
                for (bool raw : {false, true}) {
                    vm_write32(0x31000, 0xA5A5A5A5);
                    ctx.gpr[4] = 0; ctx.gpr[5] = 0x31000; ctx.gpr[6] = ctx.gpr[7] = ctx.gpr[8] = 0;
                    if (raw) { ctx.gpr[11] = 801; ctx.gpr[3] = 0x30000; lv2_syscall(&ctx); }
                    else call(ctx, "cellFsOpen", 0x30000);
                    if ((u32)ctx.gpr[3] != (u32)CELL_ENOENT || vm_read32(0x31000) != 0xA5A5A5A5) return 95;
                    std::memset(vm_base + 0x32100, 0xA5, 52); ctx.gpr[4] = 0x32100;
                    if (raw) { ctx.gpr[11] = 808; ctx.gpr[3] = 0x30000; lv2_syscall(&ctx); }
                    else call(ctx, "cellFsStat", 0x30000);
                    if ((u32)ctx.gpr[3] != (u32)CELL_ENOENT) return 96;
                    for (unsigned i = 0; i < 52; ++i) if (vm_base[0x32100 + i] != 0xA5) return 97;
                }
            }
            vm_shutdown(); return 0;
        }
        std::string path = !strcmp(argv[1], "fs_traversal") ? "/dev_bdvd/../outside.txt" :
                           !strcmp(argv[1], "fs_edat") ? "/dev_bdvd/PS3_GAME/protected.edat" : "/dev_bdvd/PS3_GAME/own.txt";
        std::memcpy(vm_base + 0x30000, path.c_str(), path.size() + 1);
        const bool raw_fs = !std::strcmp(argv[1], "fs_syscall");
        auto file_call = [&](const char* name, u64 argument) {
            if (!raw_fs) { call(ctx, name, argument); return; }
            const u32 number = !std::strcmp(name, "cellFsRead") ? 802 :
                !std::strcmp(name, "cellFsClose") ? 804 : !std::strcmp(name, "cellFsStat") ? 808 :
                !std::strcmp(name, "cellFsFstat") ? 809 : 818;
            ctx.gpr[11] = number; ctx.gpr[3] = argument; lv2_syscall(&ctx);
        };
        ctx.gpr[4] = !strcmp(argv[1], "fs_write") ? 1 : 0;
        ctx.gpr[5] = 0x31000;
        if (!std::strcmp(argv[1], "fs")) {
            ctx.gpr[11] = 801; ctx.gpr[3] = 0x30000; ctx.gpr[6] = ctx.gpr[7] = ctx.gpr[8] = 0;
            lv2_syscall(&ctx);
        } else call(ctx, "cellFsOpen", 0x30000);
        if (strcmp(argv[1], "fs") != 0 && !raw_fs) return 1;
        if (ctx.gpr[3]) return 21;
        auto fd = vm_read32(0x31000);
        auto offset_read=[&](u32 a,u64 offset,u32 buffer,u64 size) {
            std::memset(vm_base+a,0xA5,56);vm_write32(a+0x10,fd);vm_write32(a+0x14,buffer);
            vm_write64(a+0x18,offset);vm_write64(a+0x20,size);
            ppu_context request{};request.gpr[3]=fd;request.gpr[4]=UINT64_C(0xFFFFFFFF8000000A);
            request.gpr[5]=a;request.gpr[6]=56;
            return ps3_native_fs_dispatch(817,&request);
        };
        for(const u64 offset:{0ull,11ull,32ull}) {
            std::memset(vm_base+0x32500,0xA5,16);
            const auto count=offset==0 ? 8u : offset==11 ? 2u : 0u;
            if(offset_read(0x32400,offset,0x32500,8) || vm_read32(0x32428) || vm_read64(0x32430)!=count ||
               vm_read32(0x32400)!=0xA5A5A5A5 || vm_read32(0x3242C)!=0xA5A5A5A5 ||
               vm_read8(0x32500+count)!=0xA5 ||
               (count && std::memcmp(vm_base+0x32500,"own-fixture\0!"+offset,count))) return 98;
        }
        if(offset_read(0x32400,0,0,0) || vm_read64(0x32430) ||
           (u32)offset_read(0x32400,0,0xFFFFFFFC,8)!=(u32)CELL_EFAULT ||
           vm_read32(0x32428)!=(u32)CELL_EFAULT || vm_read64(0x32430)) return 99;
        ppu_context invalid{};invalid.gpr[3]=fd;invalid.gpr[4]=0x8000000Au;
        invalid.gpr[5]=0x32400;invalid.gpr[6]=55;
        vm_write32(0x32428,0xA5A5A5A5);
        if((u32)ps3_native_fs_dispatch(817,&invalid)!=(u32)CELL_EINVAL || vm_read32(0x32428)!=0xA5A5A5A5) return 100;
        invalid.gpr[5]=UINT64_C(0x100032400);invalid.gpr[6]=56;
        if((u32)ps3_native_fs_dispatch(817,&invalid)!=(u32)CELL_EFAULT || vm_read32(0x32428)!=0xA5A5A5A5) return 101;
        std::atomic<unsigned> offset_failures{0};std::thread readers[4];
        for(unsigned i=0;i<4;++i) readers[i]=std::thread([&,i] {
            const u32 a=0x34000+i*0x1000,buffer=a+0x100;
            for(unsigned n=0;n<8;++n)
                if(offset_read(a,i,buffer,3) || vm_read64(a+0x30)!=3 ||
                    std::memcmp(vm_base+buffer,"own-fixture"+i,3)) ++offset_failures;
        });
        for(auto& reader:readers) reader.join();
        ctx.gpr[4]=0;ctx.gpr[5]=1;ctx.gpr[6]=0x31020;file_call("cellFsLseek",fd);
        if(offset_failures || ctx.gpr[3] || vm_read64(0x31020)) return 102;
        std::memset(vm_base + 0x32100, 0xA5, 60);
        ctx.gpr[4] = 0x32104; file_call("cellFsFstat", fd);
        if (ctx.gpr[3] || vm_read64(0x32128) != 13 || vm_read64(0x32130) != 2048 ||
            vm_read32(0x32104) != 0x8124 || vm_read32(0x32108) != UINT32_MAX ||
            vm_read32(0x3210C) != UINT32_MAX || vm_read32(0x32100) != 0xA5A5A5A5 ||
            vm_read32(0x32138) != 0xA5A5A5A5) return 27;
        std::printf("[fstat-mtime] %llu\n", (unsigned long long)vm_read64(0x32118));
        for (const u64 invalid : {0ull, 0xFFFFFFFEull, 0x100032104ull}) {
            ctx.gpr[4] = invalid; file_call("cellFsFstat", fd);
            if ((u32)ctx.gpr[3] != (u32)CELL_EFAULT || vm_read64(0x32128) != 13) return 28;
        }
        ctx.gpr[4] = 0x32000; ctx.gpr[5] = 64; ctx.gpr[6] = 0x31010;
        file_call("cellFsRead", fd);
        if (ctx.gpr[3] || vm_read64(0x31010) != 13 || std::memcmp(vm_base + 0x32000, "own-fixture\0!", 13)) return 22;
        ctx.gpr[4] = 0x32104; file_call("cellFsFstat", fd);
        if (ctx.gpr[3]) return 29;
        ctx.gpr[4] = 0; ctx.gpr[5] = 1; ctx.gpr[6] = 0x31020; file_call("cellFsLseek", fd);
        if (ctx.gpr[3] || vm_read64(0x31020) != 13) return 30;
        file_call("cellFsClose", fd);
        if (ctx.gpr[3]) return 23;
        ctx.gpr[4] = 0x32104; file_call("cellFsFstat", fd);
        if ((u32)ctx.gpr[3] != (u32)CELL_EBADF) return 31;
        file_call("cellFsClose", fd);
        if ((int64_t)ctx.gpr[3] >= 0) return 24;
        vm_shutdown();
        std::puts("Verified typed HLE FS activation, real reads/counts and closed-handle error");
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) != "spu_join_scheduler" && strncmp(argv[1], "mutex_", 6) && strncmp(argv[1], "rw_", 3) && std::string(argv[1]) != "gcm_prepared_multiple" && std::string(argv[1]) != "gcm_prepared_backend_missing") {
        if (!strcmp(argv[1], "callback_missing")) {
            if (vm_init()) return 1;
            vm_write32(0x38000, 0x12380); vm_write32(0x38004, 0);
            ppu_guest_call(0x38000, 0,0,0,0,0,0,0,0);
        }
        if (!strcmp(argv[1], "callback_ct_missing")) ppu_guest_call_ct(0x12380, 0, 0,0,0,0,0,0,0,0);
        if (!strcmp(argv[1], "hle")) ps3_hle_call(0xDEADBEEFu, &ctx);
        if (!strcmp(argv[1], "ppu")) ppu_unlifted_stub(0x12340, &ctx);
        if (!strcmp(argv[1], "syscall")) { ctx.gpr[11] = 0xFFFF; lv2_syscall(&ctx); }
        if (!strcmp(argv[1], "unaudited_syscall")) { ctx.gpr[11] = 110; lv2_syscall(&ctx); }
        if (!strcmp(argv[1], "indirect_null")) { ctx.ctr = 0; ps3_indirect_call(&ctx); }
        if (!strcmp(argv[1], "storage_budget")) ps3_native_install_charge(1024ull * 1024 * 1024 + 1);
        if (!strcmp(argv[1], "ppu_null_read")) { if (vm_init()) return 1; volatile auto value = vm_read32(0); (void)value; }
        if (!strcmp(argv[1], "audio_probe") || !strcmp(argv[1], "audio_option")) {
            if (vm_init()) return 1;
            own_audio_output = -1;
            ctx.gpr[4] = 0; ctx.gpr[5] = 4; ctx.gpr[6] = !strcmp(argv[1], "audio_option") ? 1 : 0;
            call(ctx, "cellAudioOutGetSoundAvailability", 0);
        }
        if (!strcmp(argv[1], "sdk_missing")) {
            if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
            g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
            lv2_init_syscalls();
            ctx.gpr[11] = 348; ctx.gpr[3] = 0x10000; ctx.gpr[4] = 0x200; ctx.gpr[5] = 0x30000;
            lv2_syscall(&ctx);
            if (ctx.gpr[3]) return 1;
            const auto output = vm_read32(0x30000);
            ctx.gpr[11] = 1; lv2_syscall(&ctx);
            ctx.gpr[11] = 25; ctx.gpr[4] = output; lv2_syscall(&ctx);
        }
        if (!strcmp(argv[1], "rtc_calendar_invalid")) {
            if (vm_init()) return 1;
            ppu_sysprx_register();
            ctx.gpr[4] = 0; ctx.gpr[5] = 1;
            call(ctx, "cellRtcGetDayOfWeek", 2026);
        }
        if (!strcmp(argv[1], "indirect")) { ctx.ctr = 0x12340; ps3_indirect_call(&ctx); }
        if (!strcmp(argv[1], "spu")) { static spu_context spu{}; spu_interp_run(&spu, 0x100); }
        if (!strcmp(argv[1], "spu_indirect")) { static spu_context spu{}; spu.pc = 0x12340; spu_indirect_branch(&spu); }
        if (!strcmp(argv[1], "spurs_poll")) {
            static spu_context spu{}; spu.policy_mode = 1; spu.pc = SPURS_PM_SELECT_WORKLOAD_LS;
            spu_indirect_branch(&spu);
        }
        const uint8_t unprepared[64] = {1, 2, 3, 4};
        if (!strcmp(argv[1], "spu_missing")) spu_workload_dispatch(unprepared, sizeof(unprepared), 0);
        if (!strcmp(argv[1], "spu_missing_async")) spu_workload_dispatch_async(unprepared, sizeof(unprepared), 0);
        if (!strcmp(argv[1], "spu_missing_job")) spu_workload_dispatch_job(unprepared, sizeof(unprepared), 0, 0);
        if (!strcmp(argv[1], "sysutil_no_dispatcher")) call(ctx, "cellSysutilCheckCallback", 0);
        if (!strcmp(argv[1], "provider_not_registered")) call(ctx, "cellSysmoduleLoadModule", 0x18);
        if (!strcmp(argv[1], "gcm_unaudited")) call(ctx, "cellGcmSetZcull", 0);
        if (!strcmp(argv[1], "gcm_debug_level")) call(ctx, "cellGcmSetDebugOutputLevel", 3);
        if (!strcmp(argv[1], "gcm_timestamp_index")) call(ctx, "cellGcmGetTimeStamp", 2048);
        if (!strcmp(argv[1], "tile_compressed")) { ctx.gpr[8] = 10; call(ctx, "cellGcmSetTileInfo", 0); }
        if (!strcmp(argv[1], "io_unbacked")) {
            ctx.gpr[4] = 0x100000; ctx.gpr[5] = 0x20000;
            call(ctx, "cellGcmMapMainMemory", 0x40000000);
        }
        if (!strcmp(argv[1], "thread_flags")) { ctx.gpr[8] = 2; call(ctx, "sys_ppu_thread_create", 0); }
        if (!strcmp(argv[1], "thread_exit_unowned")) {
            if (vm_init()) return 1;
            ppu_sysprx_register();
            ctx.gpr[1] = 0xD00FFFF0; call(ctx, "sys_ppu_thread_exit", 0);
        }
        if (!strcmp(argv[1], "thread_exit_syscall_unowned")) {
            lv2_init_syscalls();ctx.gpr[11]=41;lv2_syscall(&ctx);
        }
        if (!strcmp(argv[1], "audited_not_registered")) {
            if (vm_init()) return 1;
            ctx.gpr[1] = 0xD00FFFF0; call(ctx, "sys_ppu_thread_exit", 0);
        }
        if (!strcmp(argv[1], "raw_spu_unreviewed")) { ctx.gpr[11] = 160; lv2_syscall(&ctx); }
        if (!strcmp(argv[1], "spu_image_protected")) {
            ctx.gpr[5] = 0; call(ctx, "sys_spu_image_import", 0);
        }
        if (!strcmp(argv[1], "once_invalid")) call(ctx, "sys_ppu_thread_once", 0x40000000);
        if (!strcmp(argv[1], "memory_unbacked")) {
            ctx.gpr[4] = 0; ctx.gpr[5] = 16; call(ctx, "_sys_memset", 0x40000000);
        }
        if (!strcmp(argv[1], "memory_overlap") || !strcmp(argv[1], "string_unterminated")) {
            if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
            g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
            lv2_init_syscalls();
            ctx.gpr[11] = 348; ctx.gpr[3] = 0x10000; ctx.gpr[4] = 0x200; ctx.gpr[5] = 0x30000;
            lv2_syscall(&ctx);
            if (ctx.gpr[3]) return 1;
            auto address = vm_read32(0x30000);
            if (!strcmp(argv[1], "string_unterminated")) {
                std::memset(vm_base + address, 0xA5, 0x10000);
                ctx.gpr[4] = address; call(ctx, "_sys_strcpy", address + 16);
            }
            ctx.gpr[4] = address; ctx.gpr[5] = 16; call(ctx, "_sys_memcpy", address + 1);
        }
        if (!strcmp(argv[1], "spurs_missing_policy")) {
            // Internal negative control; this does not enable the guest SPURS initializer.
            if (vm_init()) return 1;
            auto spurs = (CellSpurs*)(uintptr_t)0x40000;
            if (cellSpursInitialize(spurs, 1, 100, 1000, 0)) return 1;
            std::memset(vm_base + 0x42000, 0x5A, 64);
            std::memset(vm_base + 0x42100, 1, 8);
            if (cellSpursAddWorkload(spurs, (u32*)(uintptr_t)0x42200,
                (void*)(uintptr_t)0x42000, 64, 0, (u8*)(uintptr_t)0x42100, 1, 1)) return 1;
            std::this_thread::sleep_for(std::chrono::seconds(2));
        }
        return 1; // Every unsupported path must terminate before reaching here.
    }
    if (vm_init() != 0) return 1;
    ctx.gpr[1] = 0xD00FFFF0;
    ppu_sysprx_register();
    lv2_init_syscalls();
    // Own synthetic image data and GCM command buffer, separate from the main stack.
    sys_memory_set_image_query([](uint64_t a, uint64_t end) -> uint64_t {
        if (a >= 0x200000 && a < 0x300000 && end > a) return 0x300000;
        return a < 0x40000 && end > 0x20000 ? 0x40000 : a;
    });
    ctx.gpr[11] = 1; lv2_syscall(&ctx);
#ifdef _WIN32
    const auto process_id = (uint32_t)_getpid();
#else
    const auto process_id = (uint32_t)getpid();
#endif
    if (ctx.gpr[3] != process_id || !process_id) return 181;
    lv2_syscall(&ctx);
    if (ctx.gpr[3] != process_id) return 182;
    call(ctx, "sceNpTerm", 0);
    if ((int64_t)ctx.gpr[3] != (int32_t)0x8002aa01u) return 44;
    ctx.gpr[4] = 0x40000;
    call(ctx, "sceNpInit", 0x1000);
    if ((int64_t)ctx.gpr[3] != (int32_t)0x8002aa0Fu) return 45;
    ctx.gpr[4] = 0;
    call(ctx, "sceNpInit", 0x20000);
    if ((int64_t)ctx.gpr[3] != (int32_t)0x8002aa03u) return 46;
    ctx.gpr[4] = 0x40000;
    call(ctx, "sceNpInit", 0x20000);
    if (ctx.gpr[3]) return 47;
    call(ctx, "sceNpInit", 0x20000);
    if ((int64_t)ctx.gpr[3] != (int32_t)0x8002aa02u) return 48;
    call(ctx, "sceNpManagerGetStatus", 0x25000);
    if (ctx.gpr[3] || (int32_t)vm_read32(0x25000) != -1) return 49;
    call(ctx, "sceNpTerm", 0);
    if (ctx.gpr[3]) return 50;
    call(ctx, "sceNpManagerGetStatus", 0x25000);
    if ((int64_t)ctx.gpr[3] != (int32_t)0x8002aa01u) return 51;
    call(ctx, "cellSysmoduleLoadModule", 0x15);
    if (ctx.gpr[3]) return 36;
    ps3_hle_register(ps3_compute_nid("sys_net_initialize_network_ex"),
                    "sys_net_initialize_network_ex", (void*)sys_net_initialize_network_ex);
    call(ctx, "cellSysmoduleLoadModule", 0);
    if (ctx.gpr[3]) return 246;
    call(ctx, "cellSysmoduleIsLoaded", 0);
    if (ctx.gpr[3]) return 247;
    ctx.gpr[4] = 0x12340; ctx.gpr[5] = 0x24000;
    call(ctx, "cellSysutilRegisterCallback", 0);
    if (ctx.gpr[3]) return 37;
    g_ps3_guest_caller = callback;
    cellSysutilQueueEvent(0, 0xABCD, 0x4321);
    call(ctx, "cellSysutilCheckCallback", 0);
    if (ctx.gpr[3] || callbacks != 1) return 38;
    call(ctx, "cellSysutilUnregisterCallback", 0);
    cellSysutilQueueEvent(0, 0xABCD, 0x4321);
    call(ctx, "cellSysutilCheckCallback", 0);
    if (ctx.gpr[3] || callbacks != 1) return 39;
    call(ctx, "cellSysutilRegisterCallback", 4);
    if ((int64_t)ctx.gpr[3] >= 0) return 40;
    // Original guest attribute layout, exact size, BE fields, signed errors and non-NUL prefix.
    call(ctx, "cellSysmoduleLoadModule", 0xA);
    if (ctx.gpr[3]) return 30;
    std::memset(vm_base + 0x33000, 0xA5, 520);
    ctx.gpr[4] = 2; ctx.gpr[5] = 0x450001; ctx.gpr[6] = 5;
    ctx.gpr[7] = 100; ctx.gpr[8] = 1001; ctx.gpr[9] = 1;
    call(ctx, "_cellSpursAttributeInitialize", 0x33000);
    if (ctx.gpr[3] || vm_read32(0x33000) != 2 || vm_read32(0x33004) != 0x450001 ||
        vm_read32(0x33008) != 5 || vm_read32(0x3300C) != 100 || vm_read32(0x33010) != 1001 ||
        vm_read8(0x33014) != 1 || vm_read8(0x331FF) || vm_read32(0x33200) != 0xA5A5A5A5) return 31;
    std::memcpy(vm_base + 0x34000, "123456789012345", 15);
    ctx.gpr[4] = 0x34000; ctx.gpr[5] = 15;
    call(ctx, "cellSpursAttributeSetNamePrefix", 0x33000);
    if (ctx.gpr[3] || std::memcmp(vm_base + 0x33015, vm_base + 0x34000, 15) || vm_read32(0x33024) != 15) return 32;
    ctx.gpr[5] = 16;
    call(ctx, "cellSpursAttributeSetNamePrefix", 0x33000);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x33024) != 15) return 33;
    call(ctx, "_cellSpursAttributeInitialize", 0x33001);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x33000) != 2) return 34;
    call(ctx, "_cellSpursAttributeInitialize", 0);
    if ((int64_t)ctx.gpr[3] >= 0) return 35;
    struct LockLineCase { uint32_t address; uint64_t flags; uint32_t result; };
    const LockLineCase lock_lines[] = {
        {0x10000, 2, 0}, {0x10000000, 3, 0}, {0x20000000, 1, 0},
        {0x10000, 0, 0x80010002}, {0x10000, 4, 0x80010002},
        {0x10000, 0x100000002ull, 0x80010002},
        {0xD0000000, 2, 0x80010009}, {0xF0000000, 1, 0x80010009},
        {0xF0000000, 2, 0}, {0x90000000, 2, 0x80010002},
    };
    for (const auto& check : lock_lines) {
        ctx.gpr[11] = 14; ctx.gpr[3] = check.address; ctx.gpr[4] = check.flags;
        lv2_syscall(&ctx);
        if ((uint32_t)ctx.gpr[3] != check.result) return 141;
    }
    ctx.gpr[11] = 147; lv2_syscall(&ctx);
    if (ctx.gpr[3] != 79800000) return 11;
    auto wall_before = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    ctx.gpr[11] = 145; ctx.gpr[3] = 0x26000; ctx.gpr[4] = 0x26008; lv2_syscall(&ctx);
    auto wall_after = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (ctx.gpr[3] != 0 || vm_read64(0x26000) < (uint64_t)wall_before ||
        vm_read64(0x26000) > (uint64_t)wall_after || vm_read64(0x26008) >= 1000000000) return 12;
    call(ctx, "cellSysmoduleLoadModule", 9);
    if (ctx.gpr[3]) return 41;
    call(ctx, "cellSysmoduleInitialize", 0xDEADBEEF);
    if (ctx.gpr[3]) return 236;
    call(ctx, "cellSysmoduleInitialize", 0);
    if (ctx.gpr[3]) return 237;
    call(ctx, "cellSysmoduleIsLoaded", 9);
    if (ctx.gpr[3]) return 238;
    call(ctx, "cellRtcGetCurrentTick", 0x26010);
    auto rtc_seconds = vm_read64(0x26010) / 1000000 - 62135596800ull;
    if (ctx.gpr[3] || rtc_seconds < (uint64_t)wall_before || rtc_seconds > (uint64_t)wall_after + 1) return 42;
    call(ctx, "cellRtcGetCurrentTick", 0);
    if ((int64_t)ctx.gpr[3] >= 0) return 43;
    const u32 dates[][4] = {{1,1,1,1}, {1970,1,1,4}, {1900,3,1,4}, {2000,2,29,2}, {2026,11,15,0}};
    for (const auto& date : dates) {
        ctx.gpr[4] = date[1]; ctx.gpr[5] = date[2];
        call(ctx, "cellRtcGetDayOfWeek", date[0]);
        if (ctx.gpr[3] != date[3]) return 235;
    }
    for (unsigned a = 0x27000; a < 0x27014; a += 4) vm_write32(a, 0xA5A5A5A5);
    ctx.gpr[11] = 144; ctx.gpr[3] = 0x27004; ctx.gpr[4] = 0x2700C; lv2_syscall(&ctx);
    auto zone = (int32_t)vm_read32(0x27004), dst = (int32_t)vm_read32(0x2700C);
    if (ctx.gpr[3] != 0 || zone < -1440 || zone > 1440 || dst < -180 || dst > 180 ||
        vm_read32(0x27000) != 0xA5A5A5A5 || vm_read32(0x27008) != 0xA5A5A5A5 || vm_read32(0x27010) != 0xA5A5A5A5) return 13;
    ctx.gpr[3] = 0; ctx.gpr[4] = 0x2700C; lv2_syscall(&ctx);
    if (ctx.gpr[3] == 0) return 14;
    g_ppu_main_stack_addr = 0xD0100000; g_ppu_main_stack_size = 0x20000;
    const u32 mutex_out = 0xD0101000, mutex_attr = mutex_out + 16;
    std::memset(vm_base + mutex_attr, 0, 40);
    vm_write32(mutex_attr, 1); vm_write32(mutex_attr + 4, 0x10);
    vm_write32(mutex_attr + 8, 0x200); vm_write32(mutex_attr + 12, 0x2000);
    if (argc > 1 && !strcmp(argv[1], "mutex_shared")) vm_write32(mutex_attr + 8, 0x100);
    if (argc > 1 && !strcmp(argv[1], "mutex_adaptive")) vm_write32(mutex_attr + 12, 0x1000);
    std::memcpy(vm_base + mutex_attr + 32, "ownmutex", 8);
    vm_write32(mutex_out - 4, 0xA5A5A5A5); vm_write32(mutex_out + 4, 0xA5A5A5A5);
    ctx.gpr[11] = 100; ctx.gpr[3] = mutex_out; ctx.gpr[4] = mutex_attr;
    lv2_syscall(&ctx);
    const u32 mutex_id = vm_read32(mutex_out);
    if (ctx.gpr[3] || !mutex_id || vm_read32(mutex_out - 4) != 0xA5A5A5A5 ||
        vm_read32(mutex_out + 4) != 0xA5A5A5A5) return 237;
    ctx.thread_id = 17;
    call(ctx, "sceNpTrophyTerm", 0);
    if ((u32)ctx.gpr[3] != 0x80022902u) return 295;
    ctx.gpr[4] = ctx.gpr[5] = 0; ctx.gpr[6] = 1;
    call(ctx, "sceNpTrophyInit", 0);
    if ((u32)ctx.gpr[3] != 0x80022903u) return 296;
    ctx.gpr[6] = 0; call(ctx, "sceNpTrophyInit", 0);
    if (ctx.gpr[3]) return 297;
    call(ctx, "sceNpTrophyInit", 0);
    if ((u32)ctx.gpr[3] != 0x80022901u) return 298;
    call(ctx, "sceNpTrophyTerm", 0);
    if (ctx.gpr[3]) return 299;
    ctx.gpr[4] = 0; ctx.gpr[5] = 4; ctx.gpr[6] = 0;
    call(ctx, "cellAudioOutGetSoundAvailability", 0);
    if (ctx.gpr[3] != 2) return 288;
    own_audio_output = 0;
    call(ctx, "cellAudioOutGetSoundAvailability", 0);
    if (ctx.gpr[3]) return 289;
    own_audio_output = 1;
    for (u32 coding : {1u, 2u}) {
        ctx.gpr[4] = coding; call(ctx, "cellAudioOutGetSoundAvailability", 0);
        if (ctx.gpr[3]) return 290;
    }
    ctx.gpr[4] = 0; call(ctx, "cellAudioOutGetSoundAvailability", 1);
    if (ctx.gpr[3]) return 291;
    std::memset(vm_base + 0xD0101200, 0, 16); vm_write8(0xD0101200, 2);
    ctx.gpr[4] = 0xD0101200; ctx.gpr[5] = ctx.gpr[6] = 0;
    call(ctx, "cellAudioOutConfigure", 0);
    if (ctx.gpr[3]) return 292;
    own_audio_output = 0; call(ctx, "cellAudioOutConfigure", 0);
    if ((u32)ctx.gpr[3] != 0x8002B244u) return 293;
    own_audio_output = 1;
    ctx.gpr[4] = 0x1D0101200ull; call(ctx, "cellAudioOutConfigure", 0);
    if ((u32)ctx.gpr[3] != 0x8002B242u) return 294;
    for (const u32 operation : {102u, 103u}) {
        ctx.gpr[11] = operation; ctx.gpr[3] = mutex_id; ctx.gpr[4] = 0;
        lv2_syscall(&ctx); if (ctx.gpr[3]) return 242;
    }
    ctx.gpr[11] = 101; ctx.gpr[3] = mutex_id; lv2_syscall(&ctx);
    if ((u32)ctx.gpr[3] != (u32)CELL_EBUSY) return 243;
    std::thread mutex_other([&] {
        ppu_context other{}; other.thread_id = 18;
        other.gpr[11] = 103; other.gpr[3] = mutex_id; lv2_syscall(&other);
        if ((u32)other.gpr[3] != (u32)CELL_EBUSY) std::abort();
        other.gpr[11] = 104; other.gpr[3] = mutex_id; lv2_syscall(&other);
        if ((u32)other.gpr[3] != (u32)CELL_EPERM) std::abort();
    });
    mutex_other.join();
    for (unsigned depth = 0; depth < 2; ++depth) {
        ctx.gpr[11] = 104; ctx.gpr[3] = mutex_id; lv2_syscall(&ctx);
        if (ctx.gpr[3]) return 244;
    }
    ctx.gpr[3] = mutex_id; lv2_syscall(&ctx);
    if ((u32)ctx.gpr[3] != (u32)CELL_EPERM) return 245;
    std::thread mutex_next([&] {
        ppu_context other{}; other.thread_id = 18;
        other.gpr[11] = 103; other.gpr[3] = mutex_id; lv2_syscall(&other);
        if (other.gpr[3]) std::abort();
        other.gpr[11] = 104; other.gpr[3] = mutex_id; lv2_syscall(&other);
        if (other.gpr[3]) std::abort();
    });
    mutex_next.join();
    const u32 cond_attr = mutex_attr + 48, cond_out = mutex_out + 96;
    std::memset(vm_base + cond_attr, 0, 24); vm_write32(cond_attr, 0x200);
    auto kernel_cond = [&](u32 number, u64 a, u64 b = 0, u64 c = 0) {
        ctx.gpr[11] = number; ctx.gpr[3] = a; ctx.gpr[4] = b; ctx.gpr[5] = c;
        lv2_syscall(&ctx); return (u32)ctx.gpr[3];
    };
    vm_write32(cond_out - 4, 0xA5A5A5A5); vm_write32(cond_out + 4, 0xA5A5A5A5);
    for (u64 invalid : {0ull, 0xFFFFFFFEull, 0x1D0101060ull})
        if (kernel_cond(105, invalid, mutex_id, cond_attr) != (u32)CELL_EFAULT) return 268;
    if (kernel_cond(105, cond_out, 0, cond_attr) != (u32)CELL_ESRCH ||
        kernel_cond(105, cond_out, mutex_id, cond_attr)) return 269;
    const u32 cond_id = vm_read32(cond_out);
    if (!cond_id || vm_read32(cond_out - 4) != 0xA5A5A5A5 ||
        vm_read32(cond_out + 4) != 0xA5A5A5A5 ||
        kernel_cond(101, mutex_id) != (u32)CELL_EPERM ||
        kernel_cond(106, cond_id) || kernel_cond(106, cond_id) != (u32)CELL_ESRCH) return 270;
    ctx.gpr[11] = 101; ctx.gpr[3] = mutex_id; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 238;
    ctx.gpr[3] = mutex_id; lv2_syscall(&ctx);
    if ((u32)ctx.gpr[3] != (u32)CELL_ESRCH) return 239;
    vm_write32(mutex_out, 0xA5A5A5A5);
    for (const u64 invalid_out : {0ull, 0xFFFFFFFEull, 0x1D0101000ull}) {
        ctx.gpr[11] = 100; ctx.gpr[3] = invalid_out; ctx.gpr[4] = mutex_attr;
        lv2_syscall(&ctx);
        if ((u32)ctx.gpr[3] != (u32)CELL_EFAULT || vm_read32(mutex_out) != 0xA5A5A5A5) return 240;
    }
    vm_write32(mutex_attr, 0);
    ctx.gpr[3] = mutex_out; lv2_syscall(&ctx);
    if ((u32)ctx.gpr[3] != (u32)CELL_EINVAL || vm_read32(mutex_out) != 0xA5A5A5A5) return 241;
    vm_write32(mutex_attr, 2); vm_write32(mutex_attr + 4, 0x20);
    ctx.gpr[3] = mutex_out; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 248;
    const u32 nonrecursive_id = vm_read32(mutex_out);
    ctx.gpr[11] = 102; ctx.gpr[3] = nonrecursive_id; ctx.gpr[4] = 0; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 249;
    for (const u32 operation : {102u, 103u}) {
        ctx.gpr[11] = operation; ctx.gpr[3] = nonrecursive_id; lv2_syscall(&ctx);
        if ((u32)ctx.gpr[3] != (u32)CELL_EDEADLK) return 250;
    }
    ctx.gpr[11] = 104; ctx.gpr[3] = nonrecursive_id; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 251;
    ctx.gpr[11] = 101; ctx.gpr[3] = nonrecursive_id; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 252;
    auto create_mutexes = [&](unsigned index) {
        ppu_context local{}; local.thread_id = 31 + index;
        const u32 output = 0xD0101300 + index * 128;
        for (unsigned i = 0; i < 32; ++i) {
            local.gpr[11] = 100; local.gpr[3] = output; local.gpr[4] = mutex_attr;
            lv2_syscall(&local);
            const u32 id = vm_read32(output);
            if (local.gpr[3] || !id) std::abort();
            for (const u32 operation : {102u, 104u, 101u}) {
                local.gpr[11] = operation; local.gpr[3] = id; local.gpr[4] = 0;
                lv2_syscall(&local); if (local.gpr[3]) std::abort();
            }
        }
    };
    std::thread creator_first(create_mutexes, 0), creator_second(create_mutexes, 1);
    creator_first.join(); creator_second.join();
    auto rw = [&](u32 number, u64 a, u64 b = 0) {
        ctx.gpr[11] = number; ctx.gpr[3] = a; ctx.gpr[4] = b;
        lv2_syscall(&ctx); return (u32)ctx.gpr[3];
    };
    std::memset(vm_base + mutex_attr, 0, 32);
    vm_write32(mutex_attr, 2); vm_write32(mutex_attr + 4, 0x200);
    if (rw(120, 0, mutex_attr) != (u32)CELL_EFAULT ||
        rw(120, 0x1D0101000ull, mutex_attr) != (u32)CELL_EFAULT) return 253;
    vm_write32(mutex_attr, 0);
    if (rw(120, mutex_out, mutex_attr) != (u32)CELL_EINVAL) return 254;
    vm_write32(mutex_attr, 2);
    if (rw(120, mutex_out, mutex_attr)) return 255;
    const u32 rw_id = vm_read32(mutex_out);
    if (!rw_id || rw(122, rw_id) || rw(123, rw_id) || rw(148, rw_id) != (u32)CELL_EBUSY ||
        rw(121, rw_id) != (u32)CELL_EBUSY) return 256;
    std::thread reader_release([&] {
        ppu_context other{}; other.thread_id = 18;
        for (unsigned i = 0; i < 2; ++i) {
            other.gpr[11] = 124; other.gpr[3] = rw_id; lv2_syscall(&other);
            if (other.gpr[3]) std::abort();
        }
    });
    reader_release.join();
    if (rw(124, rw_id) != (u32)CELL_EPERM || rw(125, rw_id) ||
        rw(148, rw_id) != (u32)CELL_EDEADLK || rw(123, rw_id) != (u32)CELL_EBUSY) return 257;
    std::thread other_writer([&] {
        ppu_context other{}; other.thread_id = 18;
        other.gpr[11] = 127; other.gpr[3] = rw_id; lv2_syscall(&other);
        if ((u32)other.gpr[3] != (u32)CELL_EPERM) std::abort();
        if (argc > 1 && !strcmp(argv[1], "rw_no_thread")) {
            other.thread_id=0;
            other.gpr[11] = 122; other.gpr[3] = rw_id; lv2_syscall(&other);
        }
    });
    other_writer.join();
    if (rw(127, rw_id) || rw(121, rw_id) || rw(122, rw_id) != (u32)CELL_ESRCH) return 258;
    ctx.gpr[11] = 49; ctx.gpr[3] = 0x28000; lv2_syscall(&ctx);
    if (ctx.gpr[3] != 0 || vm_read32(0x28000) != 0xD0100000 || vm_read32(0x28004) != 0x20000) return 15;
    ctx.gpr[3] = 0; lv2_syscall(&ctx);
    if (ctx.gpr[3] == 0) return 16;
    ctx.gpr[3] = 0xFFFFFFFC; lv2_syscall(&ctx);
    if (ctx.gpr[3] == 0) return 17;
    ctx.gpr[11] = 352; ctx.gpr[3] = 0x25000; lv2_syscall(&ctx);
    auto available = vm_read32(0x25004);
    ctx.gpr[11] = 348; ctx.gpr[3] = 0x10000; ctx.gpr[4] = 0x200; ctx.gpr[5] = 0x25010; lv2_syscall(&ctx);
    if (ctx.gpr[3] != 0) return 6;
    auto allocation = vm_read32(0x25010);
    if (!allocation || vm_read32(allocation) != 0 || vm_read32(allocation + 0xFFFC) != 0) return 7;
    ctx.gpr[11] = 352; ctx.gpr[3] = 0x25000; lv2_syscall(&ctx);
    if (vm_read32(0x25004) != available - 0x10000) return 8;
    const u32 local_output = allocation + 0x100;
    vm_write8(local_output - 1, 0xA5); vm_write8(local_output + 16, 0x5A);
    // Bracket the same clock used by cellRtc: time() can have a different
    // second-boundary resolution (Windows CRT, glibc's coarse vDSO clock).
    auto local_epoch = []() -> std::time_t {
#ifdef _WIN32
        _timeb sample{};
        if (_ftime_s(&sample)) std::abort();
        return sample.time;
#else
        timeval sample{};
        if (gettimeofday(&sample, nullptr)) std::abort();
        return sample.tv_sec;
#endif
    };
    const auto local_before = local_epoch();
    call(ctx, "cellRtcGetCurrentClockLocalTime", local_output);
    const auto local_after = local_epoch();
    auto matches_local = [&](std::time_t epoch) {
        std::tm date{};
#ifdef _WIN32
        if (localtime_s(&date, &epoch)) return false;
#else
        if (!localtime_r(&epoch, &date)) return false;
#endif
        return vm_read16(local_output) == date.tm_year + 1900 && vm_read16(local_output + 2) == date.tm_mon + 1 &&
            vm_read16(local_output + 4) == date.tm_mday && vm_read16(local_output + 6) == date.tm_hour &&
            vm_read16(local_output + 8) == date.tm_min && vm_read16(local_output + 10) == date.tm_sec;
    };
    if (ctx.gpr[3] || (!matches_local(local_before) && !matches_local(local_after)) || vm_read32(local_output + 12) >= 1000000 ||
        vm_read8(local_output - 1) != 0xA5 || vm_read8(local_output + 16) != 0x5A) return 233;
    for (u64 invalid : {0ull, 0xFFFFFFF8ull, 0x100000000ull + local_output}) {
        call(ctx, "cellRtcGetCurrentClockLocalTime", invalid);
        if ((u32)ctx.gpr[3] != 0x80010602 || vm_read8(local_output - 1) != 0xA5 || vm_read8(local_output + 16) != 0x5A) return 234;
    }
    ctx.gpr[11] = 349; ctx.gpr[3] = allocation; lv2_syscall(&ctx);
    if (ctx.gpr[3] != 0) return 9;
    ctx.gpr[11] = 352; ctx.gpr[3] = 0x25000; lv2_syscall(&ctx);
    if (vm_read32(0x25004) != available) return 10;
    ctx.gpr[11] = 330; ctx.gpr[3] = 0x10000000; ctx.gpr[4] = 0x40F;
    ctx.gpr[5] = 0; ctx.gpr[6] = 0x35000; lv2_syscall(&ctx);
    auto reserved_a = vm_read32(0x35000);
    if (ctx.gpr[3] || !reserved_a || (reserved_a & 0xFFFFFFFu)) return 55;
    ctx.gpr[3] = 0x10000000; ctx.gpr[5] = 0x20000000; ctx.gpr[6] = 0x35004; lv2_syscall(&ctx);
    auto reserved_b = vm_read32(0x35004);
    if (ctx.gpr[3] || !reserved_b || (reserved_b & 0x1FFFFFFFu) ||
        (reserved_a < reserved_b + 0x10000000u && reserved_b < reserved_a + 0x10000000u)) return 56;
    ctx.gpr[11] = 352; ctx.gpr[3] = 0x25000; lv2_syscall(&ctx);
    auto mapper_before = vm_read32(0x25004);
    ctx.gpr[4] = 0x400; ctx.gpr[5] = 0x35100;
    call(ctx, "sys_mmapper_allocate_memory", 0x100000);
    auto shared_id = vm_read32(0x35100);
    if (ctx.gpr[3] || !shared_id) return 81;
    ctx.gpr[11] = 352; ctx.gpr[3] = 0x25000; lv2_syscall(&ctx);
    if (vm_read32(0x25004) != mapper_before - 0x100000) return 82;
    ctx.gpr[4] = shared_id; ctx.gpr[5] = 0xF;
    call(ctx, "sys_mmapper_map_memory", reserved_a);
    if (ctx.gpr[3] || vm_read32(reserved_a) || vm_read32(reserved_a + 0xFFFFC)) return 83;
    vm_write32(reserved_a, 0xAABBCCDD);
    if (vm_read32(reserved_a) != 0xAABBCCDD) return 84;
    const u32 rsx_address = reserved_a + 0x200, rsx_secondary = rsx_address + 16;
    auto device_map = [&](u64 a, u64 b, u32 device) {
        ctx.gpr[11] = 675; ctx.gpr[3] = a; ctx.gpr[4] = b; ctx.gpr[5] = device;
        lv2_syscall(&ctx); return (u32)ctx.gpr[3];
    };
    if (ps3_native_guest_range_backed(VM_RSX_DEVICE_BASE, 4)) return 270;
    vm_write64(rsx_address, 0xA5A5A5A5A5A5A5A5ull); vm_write64(rsx_secondary, 0x123456789ABCDEF0ull);
    if (device_map(rsx_address, rsx_secondary, 9) != (u32)CELL_EINVAL ||
        vm_read64(rsx_address) != 0xA5A5A5A5A5A5A5A5ull) return 271;
    for (u64 bad : {0ull, 0xFFFFFFFEull, 0x100000000ull + rsx_address})
        if (device_map(bad, rsx_secondary, 8) != (u32)CELL_EFAULT) return 272;
    if (device_map(rsx_address, 0xFFFFFFFEull, 8) != (u32)CELL_EFAULT ||
        device_map(rsx_address, rsx_secondary, 8) || vm_read64(rsx_address) != VM_RSX_DEVICE_BASE ||
        vm_read64(rsx_secondary) != 0x123456789ABCDEF0ull ||
        !ps3_native_guest_range_backed(VM_RSX_DEVICE_BASE, VM_RSX_DEVICE_SIZE) ||
        ps3_native_guest_range_backed(VM_RSX_DEVICE_BASE, VM_RSX_DEVICE_SIZE + 1)) return 273;
    vm_write32(VM_RSX_DEVICE_BASE + VM_RSX_DEVICE_SIZE - 4, 0xCAFEBABE);
    if (device_map(rsx_address, 0, 8) || vm_read64(rsx_address) != VM_RSX_DEVICE_BASE ||
        vm_read32(VM_RSX_DEVICE_BASE + VM_RSX_DEVICE_SIZE - 4) != 0xCAFEBABE) return 274;
    const auto semaphore_attr = reserved_a + 0x4000, semaphore_output = reserved_a + 0x4100;
    std::memset(vm_base + semaphore_attr, 0, 32);
    vm_write32(semaphore_attr, 2); vm_write32(semaphore_attr + 4, 0x200);
    vm_write32(semaphore_output, 0xA5A5A5A5);
    ctx.gpr[11] = 90; ctx.gpr[3] = semaphore_output; ctx.gpr[4] = semaphore_attr;
    ctx.gpr[5] = 2; ctx.gpr[6] = 1; lv2_syscall(&ctx);
    if ((uint32_t)ctx.gpr[3] != 0x80010002 || vm_read32(semaphore_output) != 0xA5A5A5A5) return 142;
    ctx.gpr[3] = semaphore_output; ctx.gpr[5] = 0; vm_write32(semaphore_attr, 3); lv2_syscall(&ctx);
    if ((uint32_t)ctx.gpr[3] != 0x80010002 || vm_read32(semaphore_output) != 0xA5A5A5A5) return 143;
    ctx.gpr[3] = semaphore_output; vm_write32(semaphore_attr, 2); lv2_syscall(&ctx);
    const auto semaphore_id = vm_read32(semaphore_output);
    if (ctx.gpr[3] || !semaphore_id || semaphore_id == 0xA5A5A5A5) return 144;
    ctx.gpr[11] = 91; ctx.gpr[3] = semaphore_id; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 145;
    ctx.gpr[3] = semaphore_id; lv2_syscall(&ctx);
    if ((uint32_t)ctx.gpr[3] != 0x80010005) return 146;
    const auto image_source = reserved_a + 0x6000, image_output = reserved_a + 0x6200;
    std::memset(vm_base + image_source, 0, 256);
    std::memcpy(vm_base + image_source, "\177ELF\1\2\1", 7);
    vm_write32(image_source + 16, 0x00020017); vm_write32(image_source + 20, 1);
    vm_write32(image_source + 24, 0x100); vm_write32(image_source + 28, 52);
    vm_write32(image_source + 40, 0x00340020); vm_write32(image_source + 44, 0x00010000);
    vm_write32(image_source + 52, 1); vm_write32(image_source + 56, 128);
    vm_write32(image_source + 60, 0x100); vm_write32(image_source + 68, 4);
    vm_write32(image_source + 72, 8); vm_write32(image_source + 76, 5);
    vm_write32(image_source + 80, 16); vm_write32(image_source + 128, 0x2000);
    std::memset(vm_base + image_output, 0xA5, 16);
    ctx.gpr[4] = image_source; ctx.gpr[5] = 1;
    vm_write32(image_source + 68, 9);
    call(ctx, "sys_spu_image_import", image_output);
    if ((uint32_t)ctx.gpr[3] != 0x80010007 || vm_read32(image_output) != 0xA5A5A5A5) return 149;
    vm_write32(image_source + 68, 4); vm_write32(image_source + 56, 0xFFFFFFFC);
    call(ctx, "sys_spu_image_import", image_output);
    if ((uint32_t)ctx.gpr[3] != 0x80010007 || vm_read32(image_output) != 0xA5A5A5A5) return 150;
    vm_write32(image_source + 56, 128);
    call(ctx, "sys_spu_image_import", image_output);
    const auto image_segments = vm_read32(image_output + 8);
    if (ctx.gpr[3] || vm_read32(image_output) != 0 || vm_read32(image_output + 4) != 0x100 ||
        vm_read32(image_output + 12) != 2 || !image_segments || vm_read32(image_segments) != 1 ||
        vm_read32(image_segments + 4) != 0x100 || vm_read32(image_segments + 8) != 4 ||
        vm_read32(image_segments + 16) != image_source + 128 || vm_read32(image_segments + 20) ||
        vm_read32(image_segments + 24) != 2 || vm_read32(image_segments + 28) != 0x104 ||
        vm_read32(image_segments + 32) != 4 || vm_read32(image_segments + 40)) return 151;
    ctx.gpr[4] = 0x400; ctx.gpr[5] = 0x35104;
    vm_write32(0x35104, 0xA5A5A5A5);
    call(ctx, "sys_mmapper_allocate_memory", 0x123);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x35104) != 0xA5A5A5A5) return 85;
    call(ctx, "sys_mmapper_allocate_memory", 0x40000000);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x35104) != 0xA5A5A5A5) return 86;
    ctx.gpr[11] = 330; ctx.gpr[4] = 0;
    vm_write32(0x35008, 0xA5A5A5A5); ctx.gpr[3] = 0x1000; ctx.gpr[6] = 0x35008; lv2_syscall(&ctx);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x35008) != 0xA5A5A5A5) return 57;
    ctx.thread_id = 17;
    ctx.gpr[4] = 0x20000; ctx.gpr[5] = 0x100000; ctx.gpr[6] = 0x200000;
    call(ctx, "_cellGcmInitBody", 0x36000);
    auto gcm_context = vm_read32(0x36000);
    if (ctx.gpr[3] || !gcm_context || vm_read32(gcm_context) != 0x200000 ||
        vm_read32(gcm_context + 4) != 0x21FFFC || vm_read32(gcm_context + 8) != 0x200000 ||
        vm_read32(vm_read32(gcm_context + 12)) != VM_HLE_INJECT_BASE + 0x2F00u) {
        fprintf(stderr,"GCM fixture initialization failed: result=%llX context=%X injection=%X\n",
            (unsigned long long)ctx.gpr[3],gcm_context,VM_HLE_INJECT_BASE);return 58;
    }
    vm_write32(0x36004, 0xA5A5A5A5);
    ctx.gpr[4] = 0x20000; ctx.gpr[5] = 0x100000; ctx.gpr[6] = 0x200000;
    call(ctx, "_cellGcmInitBody", 0x36004);
    if ((int64_t)ctx.gpr[3] != (int32_t)CELL_GCM_ERROR_FAILURE || vm_read32(0x36004) != 0xA5A5A5A5) return 59;
    call(ctx, "cellGcmGetConfiguration", 0x36100);
    if (ctx.gpr[3] || vm_read32(0x36100) != 0xC0000000 || vm_read32(0x36104) != 0x200000 ||
        vm_read32(0x3610C) != 0x100000) return 60;
    ctx.gpr[4] = 0x36120; call(ctx, "cellGcmAddressToOffset", 0x200040);
    if (ctx.gpr[3] || vm_read32(0x36120) != 0x40) return 61;
    ctx.gpr[4] = 0x36120; call(ctx, "cellGcmAddressToOffset", 0xC0000100);
    if (ctx.gpr[3] || vm_read32(0x36120) != 0x100) return 62;
    ctx.gpr[4] = 0x36120; call(ctx, "cellGcmAddressToOffset", 0x12000000);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x36120) != 0x100) return 63;
    call(ctx, "cellGcmGetControlRegister", 0);
    if (ctx.gpr[3] != VM_HLE_INJECT_BASE + 0x2000u) return 64;
    call(ctx, "cellGcmGetLabelAddress", 3);
    vm_write32(ctx.gpr[3], 0x12345678);
    if (vm_read32(VM_HLE_INJECT_BASE + 0x30u) != 0x12345678) return 65;
    call(ctx, "cellVideoOutGetNumberOfDevice", 0); if (ctx.gpr[3]) return 66;
    synthetic_video_ready = 1; // ABI fixture only; real GPU validation is separate.
    call(ctx, "cellVideoOutGetNumberOfDevice", 0); if (ctx.gpr[3] != 1) return 66;
    call(ctx, "cellVideoOutGetNumberOfDevice", 1); if (ctx.gpr[3] != 0) return 67;
    ctx.gpr[4] = 0; ctx.gpr[5] = 0x36200; call(ctx, "cellVideoOutGetState", 0);
    if (ctx.gpr[3] || vm_read8(0x36200) || vm_read8(0x36208) != 2 || vm_read8(0x3620B) != 2) return 68;
    ctx.gpr[4] = 0x36300; call(ctx, "cellVideoOutGetResolution", 2);
    if (ctx.gpr[3] || vm_read16(0x36300) != 1280 || vm_read16(0x36302) != 720) return 69;
    ctx.gpr[4] = 1; ctx.gpr[5] = 0x36200; call(ctx, "cellVideoOutGetState", 0);
    if ((int64_t)ctx.gpr[3] >= 0) return 70;
    ctx.gpr[4] = 0; ctx.gpr[5] = 0x36400;
    synthetic_video_ready = 0;
    call(ctx, "cellVideoOutGetDeviceInfo", 0);
    if ((int64_t)ctx.gpr[3] >= 0) return 71;
    synthetic_video_ready = 1; // ABI fixture only; real GPU validation is a separate test.
    std::memset(vm_base + 0x36400, 0xA5, 464);
    call(ctx, "cellVideoOutGetDeviceInfo", 0);
    if (ctx.gpr[3] || vm_read8(0x36404) != 1 || vm_read8(0x36405) != 1 ||
        vm_read8(0x36420) != 2 || vm_read32(0x365C8) != 0xA5A5A5A5) return 72;
    ctx.gpr[4] = 1; ctx.gpr[5] = 0; ctx.gpr[6] = 0;
    call(ctx, "cellVideoOutGetResolutionAvailability", 0); if (ctx.gpr[3]) return 73;
    ctx.gpr[4] = 2; call(ctx, "cellVideoOutGetResolutionAvailability", 0); if (ctx.gpr[3] != 1) return 74;
    std::memset(vm_base + 0x36600, 0, 16);
    vm_write8(0x36600, 2); vm_write8(0x36602, 2); vm_write32(0x3660C, 5120);
    ctx.gpr[4] = 0x36600; call(ctx, "cellVideoOutConfigure", 0); if (ctx.gpr[3]) return 75;
    ctx.gpr[4] = 0x36620; call(ctx, "cellVideoOutGetConfiguration", 0);
    if (ctx.gpr[3] || std::memcmp(vm_base + 0x36600, vm_base + 0x36620, 16)) return 76;
    call(ctx, "cellGcmGetTiledPitchSize", 0x1400); if (ctx.gpr[3] != 0x1400) return 77;
    call(ctx, "cellGcmGetTiledPitchSize", 0x10001); if (ctx.gpr[3]) return 78;
    vm_write32(0x37000, 0x12340); vm_write32(0x37004, 0);
    call(ctx, "cellGcmSetVBlankHandler", 0x37000);
    cellGcmTickVBlank(); ppu_gcm_pump();
    if (gcm_callbacks != 1) return 79;
    call(ctx, "cellGcmSetVBlankHandler", 0);
    cellGcmTickVBlank(); ppu_gcm_pump();
    if (gcm_callbacks != 1) return 80;
    ctx.gpr[4] = 0x100000; ctx.gpr[5] = 0x36700;
    call(ctx, "cellGcmMapMainMemory", reserved_a);
    if (ctx.gpr[3] || !vm_read32(0x36700)) return 87;
    auto mapped_io = vm_read32(0x36700);
    ctx.gpr[4] = 0x36704; call(ctx, "cellGcmAddressToOffset", reserved_a + 16);
    if (ctx.gpr[3] || vm_read32(0x36704) != mapped_io + 16) return 88;
    ctx.gpr[4] = 1; ctx.gpr[5] = 0x100000; ctx.gpr[6] = 0x20000;
    ctx.gpr[7] = 0x200; ctx.gpr[8] = 0; ctx.gpr[9] = 0; ctx.gpr[10] = 1;
    call(ctx, "cellGcmSetTileInfo", 1);
    rsx_tile tile{};
    if (ctx.gpr[3] || rsx_tiling_find(1, 0x100000, 16, &tile)) return 89;
    call(ctx, "cellGcmBindTile", 1);
    if (ctx.gpr[3] || !rsx_tiling_find(1, 0x100000, 16, &tile) || tile.pitch != 0x200 || tile.bank != 1) return 90;
    call(ctx, "cellGcmUnbindTile", 1);
    if (ctx.gpr[3] || rsx_tiling_find(1, 0x100000, 16, &tile)) return 91;
    ctx.gpr[4] = 0x10000; ctx.gpr[5] = 5120; ctx.gpr[6] = 1280; ctx.gpr[7] = 720;
    call(ctx, "cellGcmSetDisplayBuffer", 0);
    if (ctx.gpr[3] || !cellGcmOffsetIsDisplay(0x10000)) return 92;
    call(ctx, "cellGcmSetVBlankHandler", 0x37000);
    cellGcmTickVBlank();
    auto sleep_start = std::chrono::steady_clock::now();
    ctx.gpr[11] = 141; ctx.gpr[3] = 2000; lv2_syscall(&ctx);
    auto slept = std::chrono::steady_clock::now() - sleep_start;
    if (ctx.gpr[3] || gcm_callbacks != 2 || slept < std::chrono::microseconds(2000)) {
        std::fprintf(stderr, "usleep elapsed=%lldus callbacks=%u\n",
            (long long)std::chrono::duration_cast<std::chrono::microseconds>(slept).count(), gcm_callbacks);
        return 93;
    }
    call(ctx, "cellGcmSetVBlankHandler", 0);
    call(ctx, "sys_ppu_thread_get_id", 0x24000);
    if (vm_read64(0x24000) != 17) return 5;
    call(ctx, "_sys_process_atexitspawn", 0x21000);
    call(ctx, "_sys_process_atexitspawn", 0x22000);
    call(ctx, "_sys_process_at_Exitspawn", 0x23000);
    if (ps3_process_spawn_callback(0) != 0x21000 || ps3_process_spawn_callback(1) != 0x23000) return 2;
    vm_write32(0x21000, 2);
    vm_write32(0x21004, 0x20);
    ctx.gpr[4] = 0x21000;
    call(ctx, "sys_lwmutex_create", 0x20000);
    if (vm_read32(0x20008) != 0x22 || vm_read32(0x20000) != 0) return 3;
    unsigned value = 0;
    auto worker = [&](unsigned id) {
        ppu_context local{}; local.thread_id = id; local.gpr[1] = 0xD0200000 + id * 0x10000;
        for (unsigned i = 0; i < 1000; ++i) {
            call(local, "sys_lwmutex_lock", 0x20000);
            unsigned previous = value;
            std::this_thread::yield();
            value = previous + 1;
            call(local, "sys_lwmutex_unlock", 0x20000);
        }
    };
    std::thread first(worker, 1), second(worker, 2);
    first.join(); second.join();
    call(ctx, "sys_lwmutex_lock", 0x20000);
    call(ctx, "sys_lwmutex_destroy", 0x20000);
    if ((u32)ctx.gpr[3] != (u32)CELL_EBUSY) return 277;
    call(ctx, "sys_lwmutex_unlock", 0x20000);
    call(ctx, "sys_lwmutex_destroy", 0x20000);
    if (ctx.gpr[3] || vm_read32(0x20000) != 0xFFFFFFFEu) return 278;
    call(ctx, "sys_lwmutex_lock", 0x20000);
    if ((u32)ctx.gpr[3] != (u32)CELL_ESRCH) return 279;
    call(ctx, "sys_lwmutex_destroy", 0x20000);
    if ((u32)ctx.gpr[3] != (u32)CELL_ESRCH) return 280;
    ctx.gpr[4] = 0x21000; call(ctx, "sys_lwmutex_create", 0x20000);
    if (ctx.gpr[3] || vm_read32(0x20000)) return 281;
    call(ctx, "sys_time_get_system_time", 0);
    auto before = ctx.gpr[3];
    call(ctx, "sys_time_get_system_time", 0);
    if (ctx.gpr[3] < before || value != 2000 || vm_read32(0x20000) != 0) return 4;
    ctx.gpr[13] = 0xE001234;
    g_active_ctx = &ctx;
    vm_write32(0x38000, 0x12380); vm_write32(0x38004, 0x12340000);
    ppu_register_function(0x12380, native_guest_callback);
    auto callback_result = ppu_guest_call(0x38000, 10,2,0,0,0,0,0,0);
    if (callback_result != 12 || g_active_ctx != &ctx || callback_tls != ctx.gpr[13] ||
        callback_tid != 17 || callback_toc != 0x12340000) return 95;
    callback_result = ppu_guest_call_ct(0x12380, 0x12340000, 10,3,0,0,0,0,0,0);
    if (callback_result != 13 || g_active_ctx != &ctx || callback_tls != ctx.gpr[13] || callback_tid != 17) return 96;
    g_active_ctx = nullptr;
    ppu_install_thread_trampoline();
    ctx.thread_id = ppu_thread_register_main_priority(2000);
    ctx.gpr[11] = 48; ctx.gpr[3] = ctx.thread_id; ctx.gpr[4] = 0x39020; lv2_syscall(&ctx);
    if (ctx.gpr[3] || vm_read32(0x39020) != 2000) return 106;
    vm_write32(0x39020, 0xA5A5A5A5); ctx.gpr[3] = 9999; lv2_syscall(&ctx);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x39020) != 0xA5A5A5A5) return 107;
    vm_write32(0x39100, 0x12400); vm_write32(0x39104, 0);
    std::memcpy(vm_base + 0x39300, "own worker", 11);
    ppu_register_function(0x12400, native_guest_thread);
    vm_write32(0xD0101120, 0x12420); vm_write32(0xD0101124, 0xABCD0000);
    ppu_register_function(0x12420, native_thread_atexit);
    call(ctx, "sys_ppu_thread_register_atexit", 0x139120000ull);
    if ((u32)ctx.gpr[3] != (u32)CELL_EFAULT) return 271;
    call(ctx, "sys_ppu_thread_register_atexit", 0xD0101120);
    if (ctx.gpr[3]) return 272;
    call(ctx, "sys_ppu_thread_register_atexit", 0xD0101120);
    if ((u32)ctx.gpr[3] != (u32)CELL_EPERM) return 273;
    ctx.gpr[4] = 0x39100; ctx.gpr[5] = 0x39200; ctx.gpr[6] = 1001;
    ctx.gpr[7] = 0x10000; ctx.gpr[8] = 1; ctx.gpr[9] = 0x39300;
    call(ctx, "sys_ppu_thread_create", 0x39000);
    auto worker_id = vm_read64(0x39000);
    if (ctx.gpr[3] || !worker_id || worker_id == ctx.thread_id) return 97;
    ctx.gpr[11] = 44; ctx.gpr[3] = worker_id; ctx.gpr[4] = 0x39010; lv2_syscall(&ctx);
    if (ctx.gpr[3] || vm_read64(0x39010) != 0x1122334455667788ull ||
        vm_read32(0x39200) != 0xC0FFEE || continued_after_exit.load()) return 98;
    if (thread_atexit_calls.load() != 1 || thread_frame_destructors.load()!=1) return 274;
    call(ctx, "sys_ppu_thread_unregister_atexit", 0xD0101120);
    if (ctx.gpr[3]) return 275;
    call(ctx, "sys_ppu_thread_unregister_atexit", 0xD0101120);
    if ((u32)ctx.gpr[3] != (u32)CELL_ESRCH) return 276;
    native_exit_syscall=true;
    ctx.gpr[4]=0x39100;ctx.gpr[5]=0x39200;ctx.gpr[6]=1001;
    ctx.gpr[7]=0x10000;ctx.gpr[8]=1;ctx.gpr[9]=0x39300;
    call(ctx,"sys_ppu_thread_create",0x39000);
    if(ctx.gpr[3]) return 277;
    ctx.gpr[11]=44;ctx.gpr[3]=vm_read64(0x39000);ctx.gpr[4]=0x39010;lv2_syscall(&ctx);
    if(ctx.gpr[3] || vm_read64(0x39010)!=0x1122334455667788ull || continued_after_exit ||
       thread_frame_destructors!=2 || thread_atexit_calls!=1) return 278;
    native_exit_syscall=false;
    for (unsigned i = 0; i < 8; ++i) {
        vm_write32(0xD0101140 + i * 8, 0x12420);
        vm_write32(0xD0101144 + i * 8, 0xABCD0000);
        call(ctx, "sys_ppu_thread_register_atexit", 0xD0101140 + i * 8);
        if (ctx.gpr[3]) return 282;
    }
    call(ctx, "sys_ppu_thread_register_atexit", 0xD0101120);
    if ((u32)ctx.gpr[3] != (u32)CELL_ENOMEM) return 283;
    for (unsigned i = 0; i < 8; ++i) {
        call(ctx, "sys_ppu_thread_unregister_atexit", 0xD0101140 + i * 8);
        if (ctx.gpr[3]) return 284;
    }
    ctx.gpr[11] = 169; ctx.gpr[3] = 6; ctx.gpr[4] = 6; lv2_syscall(&ctx);
    if ((int64_t)ctx.gpr[3] >= 0) return 99;
    ctx.gpr[3] = 6; ctx.gpr[4] = 1; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 100;
    // Internal pool test only: guest raw-SPU creation/start remain outside the execution allowlist.
    ctx.gpr[11] = 160; ctx.gpr[3] = 0x39400; ctx.gpr[4] = 0;
    if (!lv2_try_syscall(&ctx) || ctx.gpr[3]) return 101;
    auto raw_id = vm_read32(0x39400);
    ctx.gpr[11] = 169; ctx.gpr[3] = 6; ctx.gpr[4] = 0; lv2_syscall(&ctx);
    if ((int64_t)ctx.gpr[3] >= 0) return 102;
    ctx.gpr[11] = 160; ctx.gpr[3] = 0x39404; vm_write32(0x39404, 0xA5A5A5A5);
    if (!lv2_try_syscall(&ctx) || (int64_t)ctx.gpr[3] >= 0 || vm_read32(0x39404) != 0xA5A5A5A5) return 103;
    ctx.gpr[11] = 161; ctx.gpr[3] = raw_id; if (!lv2_try_syscall(&ctx) || ctx.gpr[3]) return 104;
    ctx.gpr[11] = 169; ctx.gpr[3] = 6; ctx.gpr[4] = 0; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 105;
    const auto condition_mutex = reserved_a + 0x9000, condition = reserved_a + 0x9040;
    const auto condition_attr = reserved_a + 0x9060, condition_mutex_attr = reserved_a + 0x9080;
    vm_write32(condition_mutex_attr, 1); vm_write32(condition_mutex_attr + 4, 0x10);
    std::memcpy(vm_base + condition_attr, "own-cond", 8);
    ctx.gpr[4] = condition_mutex_attr; call(ctx, "sys_lwmutex_create", condition_mutex);
    ctx.gpr[4] = condition_mutex; ctx.gpr[5] = condition_attr; call(ctx, "sys_lwcond_create", condition);
    const auto condition_id = vm_read32(condition + 4);
    if (ctx.gpr[3] || vm_read32(condition) != condition_mutex || !condition_id) return 174;
    ctx.gpr[4] = 200; call(ctx, "sys_lwcond_wait", condition);
    if ((uint32_t)ctx.gpr[3] != CELL_EPERM) return 175;
    ctx.gpr[4] = 0; call(ctx, "sys_lwmutex_lock", condition_mutex); call(ctx, "sys_lwmutex_lock", condition_mutex);
    const auto condition_start = std::chrono::steady_clock::now();
    ctx.gpr[4] = 300; call(ctx, "sys_lwcond_wait", condition);
    if ((uint32_t)ctx.gpr[3] != CELL_ETIMEDOUT ||
        std::chrono::steady_clock::now() - condition_start < std::chrono::microseconds(300) ||
        vm_read32(condition_mutex) != ctx.thread_id || vm_read32(condition_mutex + 12) != 2) return 176;
    call(ctx, "sys_lwmutex_unlock", condition_mutex); call(ctx, "sys_lwmutex_unlock", condition_mutex);
    std::atomic<bool> condition_entered{false}, condition_finished{false}, condition_failed{false};
    std::thread condition_thread([&] {
        ppu_context local{}; local.thread_id = 18; local.gpr[1] = 0xD030FFF0;
        local.gpr[4] = 0; call(local, "sys_lwmutex_lock", condition_mutex);
        condition_entered.store(true);
        local.gpr[4] = 0; call(local, "sys_lwcond_wait", condition);
        condition_failed.store(local.gpr[3] || vm_read32(condition_mutex) != 18);
        call(local, "sys_lwmutex_unlock", condition_mutex);
        condition_finished.store(true);
    });
    while (!condition_entered.load()) std::this_thread::yield();
    ctx.gpr[4] = 0; call(ctx, "sys_lwmutex_lock", condition_mutex);
    call(ctx, "sys_lwcond_destroy", condition);
    const bool refused_destroy = (uint32_t)ctx.gpr[3] == CELL_EBUSY;
    call(ctx, "sys_lwcond_signal", condition);
    const bool signal_succeeded = ctx.gpr[3] == 0, waiter_blocked = !condition_finished.load();
    call(ctx, "sys_lwmutex_unlock", condition_mutex);
    condition_thread.join();
    if (!refused_destroy || !signal_succeeded || !waiter_blocked || condition_failed.load()) return 177;
    call(ctx, "sys_lwcond_signal_all", condition);
    if (ctx.gpr[3]) return 178;
    call(ctx, "sys_lwcond_destroy", condition);
    if (ctx.gpr[3] || vm_read32(condition + 4) != 0xFFFFFFFE) return 179;
    call(ctx, "sys_lwcond_destroy", condition);
    if ((uint32_t)ctx.gpr[3] != CELL_ESRCH) return 180;
    const auto group_attr = reserved_a + 0x7000, group_output = reserved_a + 0x7100;
    ps3_hle_register(ps3_compute_nid("cellPadInit"), "cellPadInit", (void*)cellPadInit);
    ps3_hle_register(ps3_compute_nid("cellPadEnd"), "cellPadEnd", (void*)cellPadEnd);
    call(ctx, "cellPadEnd", 0);
    if ((u32)ctx.gpr[3] != 0x80121104) return 217;
    const u32 pad_info = group_attr + 0x200;
    call(ctx, "cellPadGetInfo2", pad_info);
    if ((u32)ctx.gpr[3] != (u32)CELL_PAD_ERROR_NOT_OPENED) return 242;
    call(ctx, "cellPadInit", 0);
    if ((u32)ctx.gpr[3] != 0x80121102) return 218;
    call(ctx, "cellPadInit", 128);
    if ((u32)ctx.gpr[3] != 0x80121102) return 219;
    call(ctx, "cellPadInit", 4);
    if (ctx.gpr[3]) return 220;
    vm_write32(pad_info - 4, 0xA5A5A5A5); vm_write32(pad_info + sizeof(CellPadInfo2), 0xA5A5A5A5);
    call(ctx, "cellPadGetInfo2", pad_info);
    if (ctx.gpr[3] || vm_read32(pad_info) != 4 || vm_read32(pad_info + 4) > 4 ||
        vm_read32(pad_info - 4) != 0xA5A5A5A5 || vm_read32(pad_info + sizeof(CellPadInfo2)) != 0xA5A5A5A5) return 243;
    u32 connected_pads = 0;
    for (u32 port = 0; port < 7; ++port) {
        const u32 status = vm_read32(pad_info + 12 + port * 4), caps = vm_read32(pad_info + 68 + port * 4);
        if (status & CELL_PAD_STATUS_CONNECTED) {
            ++connected_pads;
            if (port >= 4 || !(caps & CELL_PAD_CAPABILITY_PS3_CONFORMITY) ||
                (caps & (CELL_PAD_CAPABILITY_PRESS_MODE | CELL_PAD_CAPABILITY_SENSOR_MODE))) return 244;
        } else if (caps) return 245;
    }
    if (connected_pads != vm_read32(pad_info + 4)) return 246;
    for (u64 bad : {0ull, 0xFFFFFFFEull, 0x100000000ull + pad_info}) {
        call(ctx, "cellPadGetInfo2", bad);
        if ((u32)ctx.gpr[3] != (u32)CELL_PAD_ERROR_INVALID_PARAMETER) return 247;
    }
    call(ctx, "cellPadInit", 4);
    if ((u32)ctx.gpr[3] != 0x80121103) return 221;
    call(ctx, "cellPadEnd", 0);
    if (ctx.gpr[3]) return 222;
    vm_write32(group_attr, 0); vm_write32(group_attr + 4, 0); vm_write32(group_attr + 8, 0x18);
    auto create_group = [&](uint32_t count) {
        ctx.gpr[11] = 170; ctx.gpr[3] = group_output; ctx.gpr[4] = count;
        ctx.gpr[5] = 127; ctx.gpr[6] = group_attr; lv2_syscall(&ctx);
        return (uint32_t)ctx.gpr[3];
    };
    vm_write32(group_output, 0xA5A5A5A5); vm_write32(group_attr, 129);
    if (create_group(5) != 0x80010002 || vm_read32(group_output) != 0xA5A5A5A5) return 154;
    vm_write32(group_attr, 0);
    if (create_group(5) || !vm_read32(group_output) || vm_read32(group_output) == 0xA5A5A5A5) return 155;
    const auto first_spu_group = vm_read32(group_output);
    vm_write32(group_output, 0xA5A5A5A5);
    if (create_group(2) != 0x8001000A || vm_read32(group_output) != 0xA5A5A5A5) return 156;
    vm_write32(group_attr + 8, 0);
    ctx.gpr[11] = 352; ctx.gpr[3] = 0x25000; lv2_syscall(&ctx);
    const auto available_before_context = vm_read32(0x25004);
    if (create_group(1) || vm_read32(group_output) == first_spu_group) return 157;
    const auto event_spu_group = vm_read32(group_output);
    ctx.gpr[11] = 352; ctx.gpr[3] = 0x25000; lv2_syscall(&ctx);
    if (ctx.gpr[3] || vm_read32(0x25004) != available_before_context - 0x40000) return 216;
    ctx.gpr[11] = 173; ctx.gpr[3] = 9999; lv2_syscall(&ctx);
    if ((u32)ctx.gpr[3] != CELL_ESRCH) return 195;
    ctx.gpr[11] = 173; ctx.gpr[3] = first_spu_group; lv2_syscall(&ctx);
    if ((u32)ctx.gpr[3] != CELL_ESTAT) return 196;
    ctx.gpr[11] = 169; ctx.gpr[3] = 6; ctx.gpr[4] = 1; lv2_syscall(&ctx);
    if ((uint32_t)ctx.gpr[3] != 0x8001000A) return 158;
    const auto thread_attr = reserved_a + 0x7200, thread_args = reserved_a + 0x7300, thread_output = reserved_a + 0x7400;
    vm_write32(thread_output + 16, 0xA5A5A5A5); vm_write32(thread_output + 20, 0xA5A5A5A5);
    ctx.gpr[11] = 178; ctx.gpr[3] = 9999; ctx.gpr[4] = thread_output + 16; ctx.gpr[5] = thread_output + 20; lv2_syscall(&ctx);
    if ((u32)ctx.gpr[3] != CELL_ESRCH || vm_read32(thread_output + 16) != 0xA5A5A5A5 || vm_read32(thread_output + 20) != 0xA5A5A5A5) return 212;
    ctx.gpr[11] = 178; ctx.gpr[3] = first_spu_group; lv2_syscall(&ctx);
    if ((u32)ctx.gpr[3] != CELL_ESTAT || vm_read32(thread_output + 16) != 0xA5A5A5A5 || vm_read32(thread_output + 20) != 0xA5A5A5A5) return 213;
    vm_write32(thread_attr, 0); vm_write32(thread_attr + 4, 0); vm_write32(thread_attr + 8, 0);
    for (uint32_t i = 0; i < 4; ++i) vm_write64(thread_args + i * 8, 0x1122334400000042ull + i);
    auto initialize_spu = [&](uint32_t index) {
        ctx.gpr[11] = 172; ctx.gpr[3] = thread_output; ctx.gpr[4] = first_spu_group;
        ctx.gpr[5] = index; ctx.gpr[6] = image_output; ctx.gpr[7] = thread_attr; ctx.gpr[8] = thread_args;
        lv2_syscall(&ctx); return (uint32_t)ctx.gpr[3];
    };
    vm_write32(thread_output, 0xA5A5A5A5);
    if (initialize_spu(0) != 0x80010002 || vm_read32(thread_output) != 0xA5A5A5A5) return 161;
    vm_write32(image_source + 68, 16); vm_write32(image_source + 72, 32);
    ctx.gpr[4] = image_source; ctx.gpr[5] = 1; call(ctx, "sys_spu_image_import", image_output);
    if (ctx.gpr[3] || initialize_spu(0)) return 162;
    static spu_context deployed_spu{};
    spu_lifted_thread_desc deployed_desc{};
    deployed_desc.tid = 0x1234; deployed_desc.group_id = first_spu_group;
    deployed_desc.entry = 0x100; deployed_desc.img_ea = image_output; deployed_desc.image_id = 901;
    deployed_desc.args[0] = 0x1122334455667788ull;
    const auto deploy_segments = vm_read32(image_output + 8);
    vm_write32(deploy_segments + 40, 0x1234ABCD);
    spu_lifted_thread_setup(&deployed_spu, &deployed_desc);
    if (deployed_spu.pc != 0x100 || deployed_spu.image_id != 901 || deployed_spu.gpr[1]._u32[0] ||
        deployed_spu.gpr[3]._u32[0] != 0x11223344 || deployed_spu.gpr[3]._u32[1] != 0x55667788 ||
        std::memcmp(deployed_spu.ls + 0x100, vm_base + image_source + 128, 16)) return 197;
    for (u32 i = 0; i < 16; i += 4)
        if (spu_ls_read32(&deployed_spu, 0x110 + i) != 0x1234ABCD) return 198;
    vm_write32(deploy_segments + 40, 0);
    const auto prepared_spu = vm_read32(thread_output);
    if (!prepared_spu || prepared_spu == 0xA5A5A5A5 || spu_thread_get_group_id(prepared_spu) != first_spu_group) return 163;
    vm_write32(thread_output, 0xA5A5A5A5);
    if (initialize_spu(0) != 0x8001000A || vm_read32(thread_output) != 0xA5A5A5A5 ||
        initialize_spu(256) != 0x80010002 || vm_read32(thread_output) != 0xA5A5A5A5) return 164;
    vm_write32(thread_attr + 8, 2);
    if (initialize_spu(1) || vm_read32(thread_output) == prepared_spu) return 165;
    ctx.gpr[3] = thread_output; ctx.gpr[4] = event_spu_group; ctx.gpr[5] = 0; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 168;
    const auto event_spu_thread = vm_read32(thread_output);
    const auto once_opd = reserved_a + 0x2000, once_control = once_opd + 0x20;
    vm_write32(once_opd, 0x12480); vm_write32(once_opd + 4, 0);
    vm_write32(once_control, 0);
    ppu_register_function(0x12480, native_once_initializer);
    g_ps3_guest_caller = nullptr;
    if (!sys_ppu_thread_once(once_control, once_opd) || vm_read32(once_control)) return 108;
    g_ps3_guest_caller = synchronous_guest;
    std::atomic<bool> second_started{false}, second_finished{false}, once_bad{false};
    auto once_worker = [&](bool second) {
        ppu_context local{}; local.thread_id = second ? 102 : 101;
        local.gpr[1] = second ? 0xD032FFF0 : 0xD031FFF0;
        local.gpr[1] = second ? 0xD040FFF0 : 0xD030FFF0;
        g_active_ctx = &local;
        if (second) second_started.store(true);
        local.gpr[4] = once_opd; call(local, "sys_ppu_thread_once", once_control);
        if (vm_read32(once_control) != 1 || vm_read32(0x39600) != 0xC001C0DE) once_bad.store(true);
        if (second) second_finished.store(true);
        g_active_ctx = nullptr;
    };
    std::thread once_first(once_worker, false);
    while (!once_entered.load()) std::this_thread::yield();
    if (vm_read32(once_control) != 0) once_bad.store(true);
    std::thread once_second(once_worker, true);
    while (!second_started.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    bool returned_early = second_finished.load();
    once_release.store(true);
    once_first.join(); once_second.join();
    if (returned_early || once_bad.load() || once_callback_bad.load() ||
        !once_callback_stack.load() || ps3_native_guest_range_backed(once_callback_stack.load(), 24) || once_calls != 1 ||
        sys_ppu_thread_once(once_control, once_opd) || once_calls != 1) return 109;
    const auto event_attr = reserved_a + 0x2100, event_output = event_attr + 0x20;
    vm_write32(event_attr, 1); vm_write32(event_attr + 4, 1);
    vm_write64(event_attr + 8, 0x4F574E5445535400ull);
    auto create_queue = [&](uint64_t key, int size) {
        ctx.gpr[11] = 128; ctx.gpr[3] = event_output; ctx.gpr[4] = event_attr;
        ctx.gpr[5] = key; ctx.gpr[6] = size; lv2_syscall(&ctx);
        return (int64_t)ctx.gpr[3];
    };
    vm_write32(event_output, 0xA5A5A5A5);
    if (create_queue(0, 0) >= 0 || vm_read32(event_output) != 0xA5A5A5A5 ||
        create_queue(0, 128) >= 0) return 110;
    vm_write32(event_attr, 99);
    if (create_queue(0, 127) >= 0 || vm_read32(event_output) != 0xA5A5A5A5) return 111;
    vm_write32(event_attr, 1);
    if (create_queue(0x12345678, 127) || !vm_read32(event_output)) return 112;
    auto first_queue = vm_read32(event_output);
    vm_write32(event_output, 0xA5A5A5A5);
    if (create_queue(0x12345678, 127) >= 0 || vm_read32(event_output) != 0xA5A5A5A5) return 113;
    if (create_queue(0, 1) || vm_read32(event_output) == first_queue) return 114;
    const auto one_slot_queue = vm_read32(event_output);
    ctx.gpr[11] = 134; ctx.gpr[3] = event_output; ctx.gpr[4] = 1;
    ctx.gpr[5] = 0xFFFFFFFF0000DEADull; lv2_syscall(&ctx);
    if (ctx.gpr[3] || !vm_read32(event_output)) return 116;
    const auto event_port = vm_read32(event_output);
    ctx.gpr[11] = 136; ctx.gpr[3] = event_port; ctx.gpr[4] = 0; lv2_syscall(&ctx);
    if ((int64_t)ctx.gpr[3] >= 0) return 117;
    ctx.gpr[3] = event_port; ctx.gpr[4] = first_queue; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 118;
    ctx.gpr[3] = event_port; lv2_syscall(&ctx);
    if ((int64_t)ctx.gpr[3] >= 0) return 119;
    ctx.gpr[11] = 134; ctx.gpr[3] = event_output; ctx.gpr[4] = 1; ctx.gpr[5] = 0; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 183;
    const auto anonymous_port = vm_read32(event_output);
    auto send_port = [&](uint32_t port) {
        ctx.gpr[11] = 138; ctx.gpr[3] = port; ctx.gpr[4] = 0x1111222233334444ull;
        ctx.gpr[5] = 0x5555666677778888ull; ctx.gpr[6] = 0x9999AAAABBBBCCCCull; lv2_syscall(&ctx);
        return (uint32_t)ctx.gpr[3];
    };
    if (send_port(anonymous_port) != CELL_ENOTCONN) return 184;
    ctx.gpr[11] = 136; ctx.gpr[3] = anonymous_port; ctx.gpr[4] = one_slot_queue; lv2_syscall(&ctx);
    if (ctx.gpr[3] || send_port(anonymous_port) || send_port(anonymous_port) != CELL_EBUSY) return 185;
    ctx.gpr[11] = 130; ctx.gpr[3] = one_slot_queue; ctx.gpr[4] = 0; ctx.gpr[5] = 2000; lv2_syscall(&ctx);
    if (ctx.gpr[3] || ctx.gpr[4] != (((uint64_t)process_id << 32) | anonymous_port) ||
        ctx.gpr[5] != 0x1111222233334444ull || ctx.gpr[6] != 0x5555666677778888ull ||
        ctx.gpr[7] != 0x9999AAAABBBBCCCCull) return 186;
    if (send_port(event_port)) return 187;
    ctx.gpr[11] = 130; ctx.gpr[3] = first_queue; ctx.gpr[4] = 0; ctx.gpr[5] = 2000; lv2_syscall(&ctx);
    if (ctx.gpr[3] || ctx.gpr[4] != 0xFFFFFFFF0000DEADull) return 188;
    if (create_queue(0, 1)) return 189;
    const auto unmatched_queue = vm_read32(event_output);
    if (send_port(unmatched_queue) != CELL_ESRCH) return 190;
    ctx.gpr[11] = 130; ctx.gpr[3] = unmatched_queue; ctx.gpr[4] = 0; ctx.gpr[5] = 200; lv2_syscall(&ctx);
    if ((uint32_t)ctx.gpr[3] != CELL_ETIMEDOUT) return 191;
    // A raw receive returns four registers and never writes its dummy buffer.
    std::memset(vm_base + event_output + 8, 0xA5, 32);
    const auto event_clock = std::chrono::steady_clock::now();
    ctx.gpr[11] = 130; ctx.gpr[3] = first_queue; ctx.gpr[4] = event_output + 8;
    ctx.gpr[5] = 200; lv2_syscall(&ctx);
    if ((uint32_t)ctx.gpr[3] != 0x8001000B ||
        std::chrono::steady_clock::now() - event_clock < std::chrono::microseconds(200)) return 147;
    std::atomic<bool> receive_entered{false}, receive_finished{false};
    ppu_context receiver{};
    receiver.gpr[11] = 130; receiver.gpr[3] = first_queue; receiver.gpr[4] = event_output + 8;
    receiver.thread_id = 18;
    std::thread receive_thread([&] {
        receive_entered.store(true); lv2_syscall(&receiver); receive_finished.store(true);
    });
    while (!receive_entered.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const bool premature_receive = receive_finished.load();
    const auto pushed = sys_event_queue_push_by_id(first_queue, 0x123456789ABCDEF0ull, 2, 3, 4);
    receive_thread.join();
    if (pushed || premature_receive || receiver.gpr[3] || receiver.gpr[4] != 0x123456789ABCDEF0ull ||
        receiver.gpr[5] != 2 || receiver.gpr[6] != 3 || receiver.gpr[7] != 4 ||
        vm_read64(event_output + 8) != 0xA5A5A5A5A5A5A5A5ull) return 148;
    const auto port_output = reserved_a + 0x8400;
    auto connect_spu_group = [&](uint32_t group, uint32_t queue, uint64_t mask) {
        ctx.gpr[11] = 251; ctx.gpr[3] = group; ctx.gpr[4] = queue;
        ctx.gpr[5] = mask; ctx.gpr[6] = port_output; lv2_syscall(&ctx);
        return (uint32_t)ctx.gpr[3];
    };
    auto disconnect_spu_group = [&](uint32_t group, uint64_t port) {
        ctx.gpr[11] = 252; ctx.gpr[3] = group; ctx.gpr[4] = port; lv2_syscall(&ctx);
        return (uint32_t)ctx.gpr[3];
    };
    if(disconnect_spu_group(9999,64)!=CELL_EINVAL || disconnect_spu_group(9999,63)!=CELL_ESRCH ||
       disconnect_spu_group(first_spu_group,63) || disconnect_spu_group(first_spu_group,63)) return 301;
    vm_write32(port_output, 0xA5A5A5A5);
    if (connect_spu_group(first_spu_group, first_queue, 2) != CELL_ESTAT ||
        connect_spu_group(event_spu_group, 9999, 2) != CELL_ESRCH ||
        connect_spu_group(event_spu_group, first_queue, 0) != CELL_EINVAL ||
        vm_read32(port_output) != 0xA5A5A5A5) return 169;
    if (connect_spu_group(event_spu_group, first_queue, 1ull << 63) ||
        vm_read8(port_output) != 63 || vm_read8(port_output + 1) != 0xA5) return 170;
    vm_write32(port_output, 0xA5A5A5A5);
    if (connect_spu_group(event_spu_group, first_queue, 1ull << 63) != CELL_EISCONN ||
        vm_read32(port_output) != 0xA5A5A5A5 ||
        connect_spu_group(event_spu_group, first_queue, (1ull << 63) | 2) || vm_read8(port_output) != 1) return 171;
    static spu_context event_spu{};
    spu_context_init(&event_spu, event_spu_thread);
    event_spu.spu_id = event_spu_thread; event_spu.spu_group_id = event_spu_group;
    spu_channel_write(&event_spu.ch_out_mbox, 0xCAFEBABE);
    if (!g_spu_user_event_hook || !g_spu_user_event_hook(&event_spu, 0x3F001234) ||
        event_spu.ch_out_mbox.count || event_spu.ch_in_mbox.count != 1 || event_spu.ch_in_mbox.value) return 172;
    if(disconnect_spu_group(event_spu_group,63) || disconnect_spu_group(event_spu_group,63)) return 302;
    spu_channel_read(&event_spu.ch_in_mbox);spu_channel_write(&event_spu.ch_out_mbox,0xFEED);
    if(!g_spu_user_event_hook(&event_spu,0x3F005678) || event_spu.ch_out_mbox.count ||
       event_spu.ch_in_mbox.count!=1 || spu_channel_read(&event_spu.ch_in_mbox)!=CELL_ENOTCONN) return 303;
    // Disconnect affects future sends; the first event must remain queued.
    ctx.gpr[11] = 130; ctx.gpr[3] = first_queue; ctx.gpr[4] = 0; ctx.gpr[5] = 2000; lv2_syscall(&ctx);
    if (ctx.gpr[3] || ctx.gpr[4] != 0xFFFFFFFF53505501ull || ctx.gpr[5] != event_spu_thread ||
        ctx.gpr[6] != 0x3F00001234ull || ctx.gpr[7] != 0xCAFEBABE) return 173;
    if(connect_spu_group(event_spu_group,unmatched_queue,1ull<<63) || vm_read8(port_output)!=63) return 304;
    spu_channel_write(&event_spu.ch_out_mbox,0x12345678);
    if(!g_spu_user_event_hook(&event_spu,0x3F001111) || spu_channel_read(&event_spu.ch_in_mbox)) return 305;
    ctx.gpr[11]=130;ctx.gpr[3]=unmatched_queue;ctx.gpr[4]=0;ctx.gpr[5]=2000;lv2_syscall(&ctx);
    if(ctx.gpr[3] || ctx.gpr[5]!=event_spu_thread || ctx.gpr[6]!=0x3F00001111ull || ctx.gpr[7]!=0x12345678) return 306;
    spu_channel_write(&event_spu.ch_out_mbox,0x87654321);
    if(!g_spu_user_event_hook(&event_spu,0x01002222) || spu_channel_read(&event_spu.ch_in_mbox)) return 307;
    ctx.gpr[11]=130;ctx.gpr[3]=first_queue;ctx.gpr[4]=0;ctx.gpr[5]=2000;lv2_syscall(&ctx);
    if(ctx.gpr[3] || ctx.gpr[6]!=0x0100002222ull || ctx.gpr[7]!=0x87654321 ||
       disconnect_spu_group(event_spu_group,63) || connect_spu_group(event_spu_group,first_queue,1ull<<63)) return 308;
    auto connect_lifecycle = [&](uint32_t group, uint32_t queue, uint32_t type) {
        ctx.gpr[11] = 185; ctx.gpr[3] = group; ctx.gpr[4] = queue; ctx.gpr[5] = type; lv2_syscall(&ctx);
        return (uint32_t)ctx.gpr[3];
    };
    if (connect_lifecycle(9999, first_queue, 2) != CELL_ESRCH ||
        connect_lifecycle(event_spu_group, first_queue, 3) != CELL_EINVAL ||
        connect_lifecycle(event_spu_group, first_queue, 4) != CELL_EINVAL ||
        connect_lifecycle(event_spu_group, 9999, 2) != CELL_ESRCH) return 192;
    if (connect_lifecycle(event_spu_group, first_queue, 2) ||
        connect_lifecycle(event_spu_group, 9999, 2) != CELL_EBUSY ||
        connect_lifecycle(event_spu_group, unmatched_queue, 1)) return 193;
    ctx.gpr[11] = 186; ctx.gpr[3] = event_spu_group; ctx.gpr[4] = 2; lv2_syscall(&ctx);
    if (ctx.gpr[3] || connect_lifecycle(event_spu_group, first_queue, 2) ||
        connect_lifecycle(event_spu_group, unmatched_queue, 1) != CELL_EBUSY) return 194;
    ctx.gpr[11] = 130; ctx.gpr[3] = unmatched_queue; ctx.gpr[4] = 0; ctx.gpr[5] = 200; lv2_syscall(&ctx);
    if ((uint32_t)ctx.gpr[3] != CELL_ETIMEDOUT) return 195;
    const u32 thread_words[] = {(0x00du << 21) | (29u << 7) | 7u,
        (0x10du << 21) | (28u << 7) | 7u, 0x102u, 0x40200000u};
    for (u32 i = 0; i < 4; ++i) vm_write32(image_source + 128 + i * 4, thread_words[i]);
    spu_begin_image(901); thread_spu_recomp_register(); spu_begin_image(0);
    spu_workload_register_img(spu_workload_fingerprint(vm_base + image_source, 144), thread_spu_func_00000100, 901, "own thread exit");
    const spu_overlay_code_segment thread_code{0x100, 16, vm_base + image_source + 128};
    if (!spu_overlay_register_initial_image(901, &thread_code, 1)) return 203;
    ctx.gpr[11] = 173; ctx.gpr[3] = event_spu_group; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 204;
    ctx.gpr[11] = 130; ctx.gpr[3] = unmatched_queue; ctx.gpr[4] = 0; ctx.gpr[5] = 1000; lv2_syscall(&ctx);
    if (ctx.gpr[3] || ctx.gpr[4] != 0xFFFFFFFF53505500ull || ctx.gpr[5] != event_spu_group || ctx.gpr[6] || ctx.gpr[7]) return 205;
    const bool scheduled_join=argc==2 && !std::strcmp(argv[1],"spu_join_scheduler");
    int32_t join_priorities[]={100,10,20};
    std::atomic<bool> peer_started{false},peer_release{false};
    std::thread peer;
    if(scheduled_join) {
        ctx.thread_id=1;ppu_scheduler_begin();
        for(unsigned id=1;id<=3;++id) ppu_scheduler_register(id,&join_priorities[id-1]);
        ppu_scheduler_start(1);ppu_scheduler_attach(1);ppu_scheduler_checkpoint(1);
        ppu_scheduler_start(2);ppu_scheduler_start(3);
        peer=std::thread([&] {
            ppu_scheduler_attach(2);ppu_scheduler_checkpoint(2);peer_started=true;
            while(!peer_release) ppu_scheduler_checkpoint(2);
            ppu_scheduler_finish(2);
        });
    }
    std::atomic<bool> join_entered{false}, join_finished{false};
    u32 join_result = UINT32_MAX;
    const auto join_cause = reserved_a + 0x9500, join_status = join_cause + 4;
    vm_write32(join_cause, 0xA5A5A5A5); vm_write32(join_status, 0xA5A5A5A5);
    std::thread group_joiner([&] {
        ppu_context local{}; local.thread_id = scheduled_join?3:120; local.gpr[1] = 0xD033FFF0;
        if(scheduled_join) { ppu_scheduler_attach(3);ppu_scheduler_checkpoint(3); }
        local.gpr[11] = 178; local.gpr[3] = event_spu_group;
        local.gpr[4] = join_cause; local.gpr[5] = join_status;
        join_entered.store(true); lv2_syscall(&local);
        join_result = (u32)local.gpr[3]; join_finished.store(true);
        if(scheduled_join) ppu_scheduler_finish(3);
    });
    if(scheduled_join) {
        do { ppu_scheduler_checkpoint(1);std::this_thread::yield(); }
        while(!peer_started || !join_entered);
        if(join_finished) std::abort();
    }
    while (!join_entered.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const bool joined_early = join_finished.load() || vm_read32(join_cause) != 0xA5A5A5A5 || vm_read32(join_status) != 0xA5A5A5A5;
    // Internal mailbox delivery; guest syscall 190 retains its separate audit gate.
    ctx.gpr[11] = 190; ctx.gpr[3] = event_spu_thread; ctx.gpr[4] = 42;
    if (!lv2_try_syscall(&ctx) || ctx.gpr[3]) std::abort();
    if(scheduled_join) { peer_release=true;ppu_scheduler_block_current();peer.join(); }
    group_joiner.join();
    if (joined_early || join_result || vm_read32(join_cause) != 2 || vm_read32(join_status) != 0) return 211;
    if(scheduled_join) {
        ppu_scheduler_checkpoint(1);ppu_scheduler_finish(1);
        puts("SPU group join releases a PPE context while pending; lower-priority producer runs and completion stays ordered");
        return 0;
    }
    const auto thread_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        // Internal completion check; guest syscall 165 remains gated pending its full state audit.
        ctx.gpr[11] = 165; ctx.gpr[3] = event_spu_thread; ctx.gpr[4] = thread_output;
        if (!lv2_try_syscall(&ctx)) return 206;
        if ((u32)ctx.gpr[3] != CELL_ESTAT) break;
        std::this_thread::yield();
    } while (std::chrono::steady_clock::now() < thread_deadline);
    if (ctx.gpr[3] || vm_read32(thread_output) != 42) return 207;
    ctx.gpr[11] = 173; ctx.gpr[3] = event_spu_group; lv2_syscall(&ctx);
    if (ctx.gpr[3]) return 214;
    ctx.gpr[11] = 130; ctx.gpr[3] = unmatched_queue; ctx.gpr[4] = 0; ctx.gpr[5] = 1000; lv2_syscall(&ctx);
    if (ctx.gpr[3] || ctx.gpr[4] != 0xFFFFFFFF53505500ull || ctx.gpr[5] != event_spu_group) return 215;
    ctx.gpr[11] = 190; ctx.gpr[3] = event_spu_thread; ctx.gpr[4] = 17;
    if (!lv2_try_syscall(&ctx) || ctx.gpr[3]) return 216;
    ctx.gpr[11] = 178; ctx.gpr[3] = event_spu_group; ctx.gpr[4] = join_cause; ctx.gpr[5] = join_status; lv2_syscall(&ctx);
    if (ctx.gpr[3] || vm_read32(join_cause) != 2 || vm_read32(join_status)) return 217;
    ctx.gpr[11] = 165; ctx.gpr[3] = event_spu_thread; ctx.gpr[4] = thread_output;
    if (!lv2_try_syscall(&ctx) || ctx.gpr[3] || vm_read32(thread_output) != 17) return 218;
    {   // An executed group releases its threads and saved contexts, then its id.
        auto group_call = [&](u32 number, u64 first, u64 second = 0) {
            ctx.gpr[11] = number; ctx.gpr[3] = first; ctx.gpr[4] = second; lv2_try_syscall(&ctx); return (u32)ctx.gpr[3];
        };
        if (group_call(352, thread_output)) return 640;
        const u32 available = vm_read32(thread_output + 4);
        if (group_call(171, event_spu_group)) return 641;
        if (group_call(171, event_spu_group) != (u32)CELL_ESRCH || group_call(165, event_spu_thread, thread_output) != (u32)CELL_ESRCH ||
            group_call(184, event_spu_thread) != (u32)CELL_ESRCH) return 642;
        if (group_call(352, thread_output) || vm_read32(thread_output + 4) != available + 0x40000u) return 643;
    }
    const auto command_start = vm_read32(gcm_context + 8);
    const auto control = (u32)(uintptr_t)cellGcmGetControlRegister();
    const auto previous_put = vm_read32(control), previous_flips = cellGcm_flip_request_count();
    rsx_backend report_backend{}; report_backend.report = synthetic_report; report_backend.submit = synthetic_submit;
    auto* previous_backend = rsx_get_backend(); rsx_set_backend(&report_backend);
    ps3_hle_register(ps3_compute_nid("cellGcmSetFlipImmediate"), "cellGcmSetFlipImmediate", (void*)cellGcmSetFlipImmediate);
    if (ps3_compute_nid("cellGcmSetDebugOutputLevel") != 0x51C9D62Bu) return 240;
    for (u32 level = 0; level <= 2; ++level) call(ctx, "cellGcmSetDebugOutputLevel", level);
    if (ps3_compute_nid("cellGcmGetFlipStatus") != 0x72A577CEu ||
        ps3_compute_nid("cellGcmResetFlipStatus") != 0xB2E761D4u) return 241;
    call(ctx, "cellGcmResetFlipStatus", 0);
    call(ctx, "cellGcmGetFlipStatus", 0);
    if (ctx.gpr[3] != CELL_GCM_FLIP_STATUS_WAITING) return 248;
    cellGcmTickFlip();
    call(ctx, "cellGcmGetFlipStatus", 0);
    if (ctx.gpr[3] != CELL_GCM_FLIP_STATUS_WAITING || cellGcm_flip_request_count() != previous_flips) return 249;
    call(ctx, "cellGcmSetFlipImmediate", 0);
    if ((u32)ctx.gpr[3] != 0x802100FF || cellGcm_flip_request_count() != previous_flips) return 223;
    call(ctx, "cellGcmSetFlipImmediate", 8);
    if ((u32)ctx.gpr[3] != 0x802100FF || cellGcm_flip_request_count() != previous_flips) return 224;
    ctx.gpr[4] = 7; call(ctx, "cellGcmSetPrepareFlip", gcm_context);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(gcm_context + 8) != command_start) return 120;
    ctx.gpr[4] = 0; call(ctx, "cellGcmSetPrepareFlip", gcm_context);
    if (argc > 1 && std::string(argv[1]) == "gcm_prepared_multiple") {
        ctx.gpr[4] = 0; call(ctx, "cellGcmSetPrepareFlip", gcm_context); return 225;
    }
    if (ctx.gpr[3] != 1 || vm_read32(command_start) != 0x0004E944 || vm_read32(command_start + 4) ||
        vm_read32(gcm_context + 8) != command_start + 8 ||
        vm_read32(control) != previous_put + 8 || cellGcm_flip_request_count() != previous_flips ||
        cellGcm_take_flip_pending()) return 121;
    call(ctx, "cellGcmSetFlipImmediate", 0);
    if ((u32)ctx.gpr[3] != 0x802100FF) return 226;
    call(ctx, "cellGcmSetFlipImmediate", 1);
    if (ctx.gpr[3] || cellGcm_take_flip_pending()) return 227;
    cellGcmTickFlip();
    if (cellGcm_flip_request_count() != previous_flips + 1 || cellGcm_take_flip_pending()) return 122;
    if (argc > 1 && std::string(argv[1]) == "gcm_prepared_backend_missing") report_backend.submit = nullptr;
    cellGcm_rsx_process_fifo();
    if (synthetic_submits != 1 || cellGcm_flip_request_count() != previous_flips + 1 || !cellGcm_take_flip_pending() ||
        cellGcm_take_flip_pending()) return 123;
    // Polling and pumping must not deliver a completed flip ahead of the video tick,
    // even with an inherited upstream adaptive pacing setting.
    (void)cellGcmGetFlipStatus();
    ppu_gcm_pump();
    if (cellGcmGetFlipStatus() != CELL_GCM_FLIP_STATUS_WAITING) return 250;
    cellGcmTickFlip(); ppu_gcm_pump();
    if (cellGcmGetFlipStatus()) return 228;
    for (u32 ordinal = 2; ordinal <= 8; ++ordinal) {
        ctx.gpr[4] = 0; call(ctx, "cellGcmSetPrepareFlip", gcm_context);
        const u32 index = ordinal & 7;
        if (ctx.gpr[3] != index || cellGcm_take_flip_pending()) return 229;
        cellGcm_rsx_process_fifo();
        if (cellGcm_take_flip_pending() || cellGcm_flip_request_count() != previous_flips + ordinal - 1) return 230;
        call(ctx, "cellGcmSetFlipImmediate", index);
        if (ctx.gpr[3] || !cellGcm_take_flip_pending() || cellGcm_flip_request_count() != previous_flips + ordinal) return 231;
        cellGcmTickFlip(); ppu_gcm_pump();
        if (cellGcmGetFlipStatus()) return 232;
    }
    auto report_method = [&](u32 method, u32 argument) {
        const auto cursor = vm_read32(gcm_context + 8);
        vm_write32(cursor, (1u << 18) | method); vm_write32(cursor + 4, argument);
        vm_write32(gcm_context + 8, cursor + 8); vm_write32(control, cursor + 8 - 0x200000);
        cellGcm_rsx_process_fifo();
    };
    report_method(0x17C8, 1); report_method(0x17CC, 1);
    report_method(0x1800, (1u << 24) | (7 * 16));
    call(ctx, "cellGcmGetTimeStamp", 7);
    if (ctx.gpr[3] != 0x12345678ABCDEF01ull || cellGcmGetReportDataAddress(7)->value != 0x89ABCDEF) return 208;
    synthetic_report_target = reserved_a + 0x9000;
    std::memset(vm_base + synthetic_report_target - 1, 0xA5, 18);
    report_method(0x1A8, 0xBAD68000);
    report_method(0x1800, (1u << 24) | (mapped_io + 0x9000));
    if (synthetic_report_early || synthetic_report_calls != 4 || vm_read64(synthetic_report_target) != 0x12345678ABCDEF01ull ||
        vm_read32(synthetic_report_target + 8) != 0x89ABCDEF || vm_read32(synthetic_report_target + 12) ||
        vm_read8(synthetic_report_target - 1) != 0xA5 || vm_read8(synthetic_report_target + 16) != 0xA5) return 209;
    report_method(0x1A8, 0x66626660); rsx_set_backend(previous_backend);
    ctx.gpr[4] = 0x21000; ctx.gpr[5] = 0x22000; ctx.gpr[6] = 0x23000;
    call(ctx, "_sys_spu_printf_initialize", 0x20000);
    if (ctx.gpr[3] || ps3_spu_printf_callback(0) != 0x20000 ||
        ps3_spu_printf_callback(1) != 0x21000 || ps3_spu_printf_callback(2) != 0x22000 ||
        ps3_spu_printf_callback(3) != 0x23000 || ps3_spu_printf_callback(4)) return 124;
    call(ctx, "_sys_spu_printf_finalize", 0);
    if (ctx.gpr[3] || ps3_spu_printf_callback(0) || ps3_spu_printf_callback(1) ||
        ps3_spu_printf_callback(2) || ps3_spu_printf_callback(3)) return 125;
    call(ctx, "_sys_spu_printf_attach_group", first_spu_group);
    if ((uint32_t)ctx.gpr[3] != 0x8001000F) return 166;
    const auto printf_opd = reserved_a + 0x8000;
    vm_write32(printf_opd, 0x12380); vm_write32(printf_opd + 4, 0x12340000);
    ctx.gpr[4] = printf_opd; ctx.gpr[5] = printf_opd; ctx.gpr[6] = printf_opd;
    call(ctx, "_sys_spu_printf_initialize", printf_opd);
    const auto original_toc = ctx.gpr[2], original_stack = ctx.gpr[1], original_tls = ctx.gpr[13];
    for (const char* name : {"_sys_spu_printf_attach_group", "_sys_spu_printf_detach_group",
         "_sys_spu_printf_attach_thread", "_sys_spu_printf_detach_thread"}) {
        ctx.gpr[4] = 0; call(ctx, name, first_spu_group);
        if (ctx.gpr[3] != first_spu_group || ctx.gpr[1] != original_stack || ctx.gpr[2] != original_toc ||
            ctx.gpr[13] != original_tls || callback_tls != original_tls || callback_tid != ctx.thread_id ||
            callback_toc != 0x12340000 || g_active_ctx) return 167;
    }
    call(ctx, "_sys_spu_printf_finalize", 0);
    vm_write32(0x33028, 0x40);
    call(ctx, "cellSpursAttributeEnableSpuPrintfIfAvailable", 0x33000);
    if (ctx.gpr[3] || vm_read32(0x33028) != 0x10000040) return 126;
    call(ctx, "cellSpursAttributeEnableSpuPrintfIfAvailable", 0x33001);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x33028) != 0x10000040) return 127;
    ctx.gpr[4] = 0x18; call(ctx, "cellSpursAttributeSetSpuThreadGroupType", 0x33000);
    if (ctx.gpr[3] || vm_read32(0x33028) != 0x30000040) return 128;
    ctx.gpr[4] = 99; call(ctx, "cellSpursAttributeSetSpuThreadGroupType", 0x33000);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x33028) != 0x30000040) return 129;
    ctx.gpr[4] = 0; call(ctx, "cellSpursAttributeSetSpuThreadGroupType", 0x33000);
    if (ctx.gpr[3] || vm_read32(0x33028) != 0x10000040) return 130;
    vm_write32(0x33028, 0x40000040);
    ctx.gpr[4] = 0x18; call(ctx, "cellSpursAttributeSetSpuThreadGroupType", 0x33000);
    if ((int64_t)ctx.gpr[3] >= 0 || vm_read32(0x33028) != 0x40000040) return 131;
    const auto bulk = reserved_a + 0x3078, bulk_source = reserved_a + 0x3200;
    call(ctx, "cellGcmGetTimeStamp", 2047);
    if (ctx.gpr[3]) return 199;
    auto* report = cellGcmGetReportDataAddress(2047);
    if (!report) return 200;
    report->timestamp = 0x12345678ABCDEF01ull;
    call(ctx, "cellGcmGetTimeStamp", 2047);
    if (ctx.gpr[3] != 0x12345678ABCDEF01ull || report->timestamp != ctx.gpr[3]) return 201;
    call(ctx, "cellGcmGetTimeStamp", 2047);
    if (ctx.gpr[3] != 0x12345678ABCDEF01ull) return 202;
    std::memcpy(vm_base + bulk_source, "own-absent-module", 18);
    ctx.gpr[4] = 0; ctx.gpr[5] = 0; call(ctx, "sys_prx_get_module_id_by_name", bulk_source);
    if ((s32)ctx.gpr[3] != (s32)0x8001112E) return 180;
    vm_write32(bulk, 0xCAFEBABE);
    ctx.gpr[4] = 0; ctx.gpr[5] = bulk; call(ctx, "sys_prx_get_module_id_by_name", bulk_source);
    if ((s32)ctx.gpr[3] != (s32)0x80010002 || vm_read32(bulk) != 0xCAFEBABE) return 181;
    ctx.gpr[4] = 1; ctx.gpr[5] = 0; call(ctx, "sys_prx_get_module_id_by_name", bulk_source);
    if ((s32)ctx.gpr[3] != (s32)0x80010002) return 182;
    ctx.gpr[4] = 0; call(ctx, "sys_prx_get_module_id_by_name", 0);
    if ((s32)ctx.gpr[3] != (s32)0x80010002) return 183;
    std::memcpy(vm_base + bulk_source, "own-string", 11);
    vm_write8(bulk - 1, 0x12); vm_write8(bulk + 11, 0x34);
    ctx.gpr[4] = bulk_source; call(ctx, "_sys_strcpy", bulk);
    if (ctx.gpr[3] != bulk || std::memcmp(vm_base + bulk, "own-string", 11) ||
        vm_read8(bulk - 1) != 0x12 || vm_read8(bulk + 11) != 0x34) return 152;
    std::memcpy(vm_base + bulk_source, "-tail", 6); vm_write8(bulk + 16, 0x56);
    ctx.gpr[4] = bulk_source; call(ctx, "_sys_strcat", bulk);
    if (ctx.gpr[3] != bulk || std::memcmp(vm_base + bulk, "own-string-tail", 16) ||
        vm_read8(bulk - 1) != 0x12 || vm_read8(bulk + 16) != 0x56) return 153;
    std::memcpy(vm_base + bulk_source, "XYZ", 3); vm_write8(bulk + 18, 0x78);
    ctx.gpr[4] = bulk_source; ctx.gpr[5] = 2; call(ctx, "_sys_strncat", bulk);
    if (ctx.gpr[3] != bulk || std::memcmp(vm_base + bulk, "own-string-tailXY", 18) ||
        vm_read8(bulk + 18) != 0x78) return 159;
    call(ctx, "_sys_strlen", bulk);
    if (ctx.gpr[3] != 17) return 160;
    vm_write8(bulk - 1, 0x12); vm_write8(bulk + 32, 0x34);
    static ppu_context reserved_ppu{};
    reserved_ppu.reserve_addr = (bulk & ~127u) + 128 + 80;
    ppu_resv_register(&reserved_ppu);
    static spu_context reserved_spu{};
    reserved_spu.resv_ea = bulk & ~127u; reserved_spu.resv_valid = 1;
    spu_lockline_lock(); spu_coh_reserve(&reserved_spu, bulk); spu_lockline_unlock();
    ctx.gpr[4] = 0xA5; ctx.gpr[5] = 32; call(ctx, "_sys_memset", bulk);
    if (ctx.gpr[3] != bulk || vm_read8(bulk - 1) != 0x12 || vm_read8(bulk + 32) != 0x34 ||
        reserved_ppu.reserve_addr <= UINT32_MAX || reserved_spu.resv_valid || !(reserved_spu.event_status & SPU_EVENT_LR)) return 132;
    for (unsigned i = 0; i < 32; ++i) if (vm_read8(bulk + i) != 0xA5) return 133;
    g_active_ctx = &reserved_ppu;
    if (ppu_stwcx32((bulk & ~127u) + 128 + 80, 0, 1)) return 134;
    g_active_ctx = nullptr;
    spu_coh_unregister(&reserved_spu);
    std::memset(vm_base + bulk_source, 0x5A, 32);
    ctx.gpr[4] = bulk_source; ctx.gpr[5] = 32; call(ctx, "_sys_memcpy", bulk);
    if (ctx.gpr[3] != bulk || std::memcmp(vm_base + bulk, vm_base + bulk_source, 32) ||
        vm_read8(bulk - 1) != 0x12 || vm_read8(bulk + 32) != 0x34) return 135;
    reserved_ppu.reserve_addr = bulk & ~127u;
    reserved_spu.resv_ea = bulk & ~127u; reserved_spu.resv_valid = 1; reserved_spu.event_status = 0;
    spu_lockline_lock(); spu_coh_reserve(&reserved_spu, bulk); spu_lockline_unlock();
    const u8 own_host_payload[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    ppu_write_coherent(bulk, own_host_payload, sizeof own_host_payload);
    if (std::memcmp(vm_base + bulk, own_host_payload, sizeof own_host_payload) ||
        reserved_ppu.reserve_addr <= UINT32_MAX || reserved_spu.resv_valid || !(reserved_spu.event_status & SPU_EVENT_LR)) return 210;
    spu_coh_unregister(&reserved_spu);
    static ppu_context untouched_ppu{};
    ppu_resv_register(&untouched_ppu);
    const u32 shard_bulk=reserved_a+0xB3F8;
    static spu_context bulk_first{}, bulk_last{}, bulk_outside{};
    // Eight bytes remain before the next line. Exercise both sides of the
    // one-line cutoff and wrap the 1024 physical-line shards on a large copy.
    for (const u32 size : {1u,8u,9u,127u,128u,129u,1025u,16385u,131073u}) {
        const u32 last_line=(shard_bulk+size-1)&~127u;
        vm_write8(shard_bulk-1,0x12);vm_write8(shard_bulk+size,0x34);
        reserved_ppu.reserve_addr=last_line+80;
        untouched_ppu.reserve_addr=last_line+128;
        spu_context* holders[]={&bulk_first,&bulk_last,&bulk_outside};
        const u32 lines[]={shard_bulk&~127u,last_line,last_line+128};
        unsigned wakes=0, outside_wakes=0;
        spu_coh_watch covered_watch{}, outside_watch{};
        spu_lockline_lock();
        for (unsigned i=0;i<3;++i) {
            holders[i]->resv_ea=lines[i];holders[i]->resv_valid=1;holders[i]->event_status=0;
            spu_coh_reserve(holders[i],lines[i]);
        }
        spu_coh_watch_add(&covered_watch,last_line,[](void* p){++*static_cast<unsigned*>(p);},&wakes);
        spu_coh_watch_add(&outside_watch,last_line+128,[](void* p){++*static_cast<unsigned*>(p);},&outside_wakes);
        spu_lockline_unlock();
        ctx.gpr[4]=0x6D;ctx.gpr[5]=size;call(ctx,"_sys_memset",shard_bulk);
        if (ctx.gpr[3]!=shard_bulk || reserved_ppu.reserve_addr<=UINT32_MAX ||
            untouched_ppu.reserve_addr!=last_line+128 || vm_read8(shard_bulk-1)!=0x12 ||
            vm_read8(shard_bulk+size)!=0x34) return 211;
        for (u32 i=0;i<size;++i) if (vm_read8(shard_bulk+i)!=0x6D) return 212;
        if (bulk_first.resv_valid || bulk_last.resv_valid || !bulk_outside.resv_valid ||
            !(bulk_first.event_status&SPU_EVENT_LR) || !(bulk_last.event_status&SPU_EVENT_LR) ||
            bulk_outside.event_status || wakes!=1 || outside_wakes) return 213;
        spu_lockline_lock();spu_coh_watch_remove(&covered_watch);spu_coh_watch_remove(&outside_watch);spu_lockline_unlock();
        for (auto holder:holders) spu_coh_unregister(holder);
    }
    // Lines no SPU has reserved skip the lock-line lock but still break PPU
    // reservations; one reserved line inside the range restores the locked path.
    u32 plain_bulk=0;
    for (u32 line=0x34000; !plain_bulk && line<0x3C000; line+=128)
        if (!spu_coh_line_notified(line) && !spu_coh_line_notified(line+128) && !spu_coh_line_notified(line+256))
            plain_bulk=line+0x10;
    if (!plain_bulk) return 214;
    const u32 plain_size=300, plain_last=(plain_bulk+plain_size-1)&~127u;
    reserved_ppu.reserve_addr=plain_last+8;
    ctx.gpr[4]=0x3C;ctx.gpr[5]=plain_size;call(ctx,"_sys_memset",plain_bulk);
    if (ctx.gpr[3]!=plain_bulk || reserved_ppu.reserve_addr<=UINT32_MAX) return 215;
    for (u32 i=0;i<plain_size;++i) if (vm_read8(plain_bulk+i)!=0x3C) return 216;
    if (spu_coh_line_notified(plain_bulk&~127u)) return 217;
    static spu_context middle_holder{};
    const u32 middle_line=(plain_bulk&~127u)+128;
    middle_holder.resv_ea=middle_line;middle_holder.resv_valid=1;middle_holder.event_status=0;
    spu_lockline_lock();spu_coh_reserve(&middle_holder,middle_line);spu_lockline_unlock();
    ctx.gpr[4]=0x4B;ctx.gpr[5]=plain_size;call(ctx,"_sys_memset",plain_bulk);
    if (middle_holder.resv_valid || !(middle_holder.event_status&SPU_EVENT_LR) ||
        vm_read8(plain_bulk)!=0x4B || vm_read8(plain_bulk+plain_size-1)!=0x4B) return 218;
    spu_coh_unregister(&middle_holder);
    vm_shutdown();
    std::puts("Verified first-callback retention, real mutual exclusion and monotonic clock");
    return 0;
}
