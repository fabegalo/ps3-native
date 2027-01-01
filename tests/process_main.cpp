#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "guest_process.h"
#include "spu_coherency.h"
#include "native_lle.h"
#include "native_scheduler.h"
#include "cellGcmSys.h"
#include "rsx_commands.h"
#define PPU_CONTEXT_H
#include "sys_rwlock.h"
#include "sys_ppu_thread.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

extern "C" {
uint8_t* vm_base = nullptr;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
void ps3_indirect_call(ppu_context*);
uint32_t ppu_function_count(void);
int ppu_process_set_control(const void*, uint32_t);
int32_t ppu_process_debug_cleanup(uint32_t, uint32_t);
extern PPU_THREAD_LOCAL ppu_context* g_active_ctx;
void ps3_native_hle_gate(uint32_t, ppu_context*);
void ps3_native_syscall_gate(ppu_context*);
int ps3_native_lle_dispatch(uint32_t, ppu_context*);
uint32_t ppu_load_elf(const char*);
uint32_t ppu_load_elf_memory(const void*,uint32_t);
int ppu_process_set_boot_path(const char*);
int ppu_run(uint32_t,uint32_t);
void lv2_init_syscalls(void);
void lv2_syscall(ppu_context*);
uint32_t ppu_thread_allocate_main_stack(uint32_t);
uint32_t ppu_primary_stack_size(void);
void ppu_write_coherent(uint32_t,const void*,uint32_t);
void ppu_resv_register(ppu_context*);
extern ppu_context* volatile g_ppu_main_ctx;
extern uint32_t g_ps3_sdk_version;
extern int g_ps3_sdk_version_valid;
int ps3_native_guest_range_backed(uint32_t,uint32_t);
uint32_t process_inline_read32(uint32_t);
void process_inline_write32(uint32_t,uint32_t);
void* process_inline_pointer(uint32_t);
uint32_t cellGcm_syscall_bringup_at(uint32_t,uint32_t);
int cellGcm_syscall_bind_context(uint32_t,uint32_t);
int cellGcm_syscall_context_bound(void);
uint32_t cellGcm_syscall_sync_mode(uint32_t);
void cellGcm_syscall_set_sync_mode(uint32_t,uint32_t);
void cellGcm_syscall_iomap(uint32_t,uint32_t,uint32_t);
uint32_t gcm_io_offset_to_ea(uint32_t);
uint32_t cellGcm_semaphore_address(uint32_t);
CellGcmZcullInfo* rsx_zcull_get(uint32_t);
void cellGcm_check_secondary_fifo(void);
int cellGcmVideoNext(uint64_t,uint64_t*);
void cellGcmVideoTick(uint64_t);
uint64_t ppu_timebase_now(void);
void sys_rsx_visit_contexts(void (*)(void*),void*);
int sys_memory_bind_process(uint64_t,uint32_t);
}
static std::atomic<unsigned> failures{0};
static const char* entry_mode="";
#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr, "process check failed: %s at %d\n", #expression, __LINE__); ++failures; } } while (0)
static void first(ppu_context* ctx) { ctx->gpr[3] = vm_read32(0x10000) + 1; }
static void second(ppu_context* ctx) { ctx->gpr[3] = vm_read32(0x10000) + 2; }
static void root_entry(ppu_context* ctx) {
    CHECK(!guest_process_current() && ctx->gpr[13]==VM_PPU_TLS_BASE+0x7000 &&
        vm_read32(VM_PPU_TLS_BASE)==0x11223344 && vm_read32(VM_PPU_TLS_BASE+4)==0);
    func_00010000(ctx);CHECK(vm_read32(0x20010)==42);
}
static void process_crt_start(ppu_context* ctx) {
    NativeLleExecution execution(0x09000000);
    CHECK(ctx->gpr[11]==0x20000 && ctx->gpr[7]==ctx->thread_id && ctx->thread_id!=1);
    vm_write32(0x09000030,1);
    if(!std::strcmp(entry_mode,"crt_bad_tls")) ctx->gpr[13]=UINT64_MAX;
    ctx->gpr[2]=0x20000;ctx->ctr=0x10000;ps3_indirect_call(ctx);std::abort();
}
static const uint8_t process_crt_image[128]={9,0,0,0x40,9,0,0,0x70};
static const NativeLleFunction process_crt_functions[]={{0x09000040,process_crt_start}};
static const NativeLleExport process_crt_exports[]={{0xD00DC0DE,0x09000000}};
static const NativeLleModule process_crt=[] {
    NativeLleModule m{"liblv2","sysPrxForUser",0x09000000,sizeof process_crt_image,process_crt_image,
        process_crt_functions,1,process_crt_exports,1,0x09000000};m.execution_tracked=true;return m;
}();
static void process_entry(ppu_context* ctx) {
    CHECK(guest_process_current() && ctx->thread_id!=1 && ctx->gpr[7]==ctx->thread_id);
    CHECK(ctx->gpr[8]==0x20014 && ctx->gpr[9]==4 && ctx->gpr[10]==8);
    CHECK(ctx->gpr[13]==VM_PPU_TLS_BASE+0x7000 && vm_read32(VM_PPU_TLS_BASE)==0x11223344 &&
        vm_read32(VM_PPU_TLS_BASE+4)==0 && g_ppu_main_ctx==nullptr);
    CHECK(ctx==ppu_thread_main_context(ctx->thread_id));
    ctx->gpr[11]=1;lv2_syscall(ctx);const auto pid=ctx->gpr[3];
    vm_write32(0x2000C,0xA5A5A5A5);
    ctx->gpr[11]=25;ctx->gpr[3]=pid;ctx->gpr[4]=0x2000C;lv2_syscall(ctx);
    CHECK(!ctx->gpr[3] && vm_read32(0x2000C)==0x12345678);
    ctx->gpr[11]=25;ctx->gpr[3]=UINT32_MAX;ctx->gpr[4]=0x2000C;lv2_syscall(ctx);
    CHECK(u32(ctx->gpr[3])==u32(CELL_ESRCH) && vm_read32(0x2000C)==0x12345678);
    ctx->gpr[11]=25;ctx->gpr[3]=pid;ctx->gpr[4]=0xFFFFFFFC;lv2_syscall(ctx);
    CHECK(u32(ctx->gpr[3])==u32(CELL_EFAULT));
    if(*entry_mode) CHECK(vm_read32(0x09000030)==1);
    func_00010000(ctx);
    CHECK(vm_read32(0x20010)==42);
    ctx->gpr[11]=41;ctx->gpr[3]=77;lv2_syscall(ctx);std::abort();
}
static void process_module_start(ppu_context* ctx) {
    NativeLleExecution execution(0x09000000);
    vm_write32(0x09000030,vm_read32(0x09000030)+1);ctx->gpr[3]=0;
}
static void process_module_export(ppu_context* ctx) {
    NativeLleExecution execution(0x09000000);
    ctx->gpr[3]+=vm_read32(0x09000030)+vm_read32(0x09000034);
}
static const uint8_t process_module_image[128]={9,0,0,0x40,9,0,0,0x70,9,0,0,0x60,9,0,0,0x70};
static const NativeLleFunction process_module_functions[]={{0x09000040,process_module_start},{0x09000060,process_module_export}};
static const NativeLleExport process_module_exports[]={{0xD00DC0DE,0x09000008}};
static const NativeLleModule process_module=[] {
    NativeLleModule m{"ownProcessPrx","ownProcessLib",0x09000000,sizeof process_module_image,process_module_image,
        process_module_functions,2,process_module_exports,1,0x09000000};m.execution_tracked=true;return m;
}();
static void run(unsigned expected) {
    ppu_context ctx{}; ctx.ctr = 0x20000; ctx.thread_id = 1;
    ppu_context* previous = g_active_ctx;
    ps3_indirect_call(&ctx); CHECK(ctx.gpr[3] == expected);
    CHECK(g_active_ctx == previous);
}
static std::atomic<unsigned> state_creations{0}, state_destructions{0};
static void* create_state() { ++state_creations; return new unsigned(0x12345678); }
static void destroy_state(void* state) { ++state_destructions; delete static_cast<unsigned*>(state); }
static void* process_state() {
    return guest_process_runtime_state(GUEST_PROCESS_PPU_STATE,create_state,destroy_state);
}
int main(int argc, char** argv) {
    if(argc==2 && (!std::strcmp(argv[1],"rsx_context_process") || !std::strcmp(argv[1],"rsx_context_pending") ||
        !std::strcmp(argv[1],"rsx_context_nonempty") || !std::strcmp(argv[1],"rsx_context_aot_visit") ||
        !std::strcmp(argv[1],"rsx_context_terminate"))) {
        CHECK(!vm_init());g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        ppu_context c{};c.thread_id=1;
        auto memory=[&](u32 size,bool aux) {
            c.gpr[11]=668;c.gpr[3]=0x31000;c.gpr[4]=0x31010;c.gpr[5]=size;
            c.gpr[6]=aux?0x80000:0;c.gpr[7]=aux?0x300000:0;c.gpr[8]=aux?15:0;c.gpr[9]=aux?8:0;
            lv2_syscall(&c);CHECK(!c.gpr[3]);return vm_read32(0x31000);
        };
        auto context=[&](u32 handle) {
            c.gpr[11]=670;c.gpr[3]=0x31200;c.gpr[4]=0x31210;c.gpr[5]=0x31220;c.gpr[6]=0x31230;
            c.gpr[7]=handle;c.gpr[8]=0x820;lv2_syscall(&c);return u32(c.gpr[3]);
        };
        CHECK(memory(0xF900000,true));
        const auto root_handle=vm_read32(0x31000);CHECK(!context(root_handle));
        const auto root_context=vm_read32(0x31200);
        const auto info=u32(vm_read64(0x31220)),reports=u32(vm_read64(0x31230));
        vm_write32(info+0x10B8+0x40+0x14,0xAABBCCDD);vm_write32(reports+0x20,0x12345678);
        vm_write32(0xC0000000,0xDEADBEEF);
        c.gpr[11]=675;c.gpr[3]=0x31400;c.gpr[4]=0x31410;c.gpr[5]=8;lv2_syscall(&c);CHECK(!c.gpr[3]);
        vm_write32(VM_RSX_DEVICE_BASE+0x30,0);
        u8 control[32]{};control[0]=0x40;CHECK(ppu_process_set_control(control,sizeof control));
        const auto child=guest_process_create();CHECK(child && guest_process_bind(child) && guest_process_map_private(0x30000,0x10000));
        control[0]=0;CHECK(ppu_process_set_control(control,sizeof control));
        c.gpr[11]=512;c.gpr[3]=guest_process_pid();c.gpr[4]=UINT64_MAX;lv2_syscall(&c);CHECK(!c.gpr[3]);
        control[0]=0x40;CHECK(ppu_process_set_control(control,sizeof control));
        c.gpr[11]=512;c.gpr[3]=guest_process_pid();lv2_syscall(&c);CHECK(c.gpr[3]==1);
        CHECK(guest_process_bind(0));c.gpr[11]=512;c.gpr[3]=guest_process_pid();lv2_syscall(&c);CHECK(c.gpr[3]==1);
        CHECK(guest_process_bind(child) && sys_memory_bind_process(0,UINT32_MAX));
        vm_write32(0x31300,0xAABBCCDD);
        c.gpr[11]=500;c.gpr[3]=2;c.gpr[4]=0;c.gpr[5]=0x31300;lv2_syscall(&c);
        CHECK(u32(c.gpr[3])==u32(CELL_EINVAL) && vm_read32(0x31300)==0xAABBCCDD);
        for(u32 number:{501u,502u,503u}) {
            c.gpr[11]=number;c.gpr[3]=0x100;c.gpr[4]=2;c.gpr[5]=0x31300;c.gpr[6]=16;
            lv2_syscall(&c);CHECK(u32(c.gpr[3])==u32(CELL_ENOSYS) && vm_read32(0x31300)==0xAABBCCDD);
        }
        vm_write8(0x31300,2);c.gpr[11]=514;c.gpr[3]=14;c.gpr[4]=0x31300;c.gpr[5]=1;
        lv2_syscall(&c);CHECK(!c.gpr[3] && vm_read32(0x31300)==0x02BBCCDD);
        c.gpr[11]=510;lv2_syscall(&c);CHECK(c.gpr[3]==2);
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        const auto child_handle=memory(0x500000,false);
        vm_write32(0x31200,0xA5A5A5A5);
        CHECK(context(root_handle)==u32(CELL_EINVAL) && vm_read32(0x31200)==0xA5A5A5A5);
        CHECK(!context(child_handle));const auto child_context=vm_read32(0x31200);
        CHECK(child_context && child_context!=root_context && vm_read64(0x31210)==VM_RSX_CONTEXT_BASE &&
            vm_read64(0x31220)==info && vm_read64(0x31230)==reports && vm_read32(info+8)==0x500000 &&
            !vm_read32(info+0x10B8+0x40+0x14) && !vm_read32(reports+0x20));
        const auto child_queue=vm_read32(info+0x12D0);CHECK(child_queue);
        auto attribute=[&](u32 id,u32 packet,u64 first,u64 second,u64 third) {
            c.gpr[11]=674;c.gpr[3]=id;c.gpr[4]=packet;c.gpr[5]=first;
            c.gpr[6]=second;c.gpr[7]=third;c.gpr[8]=0;lv2_syscall(&c);return u32(c.gpr[3]);
        };
        CHECK(attribute(root_context,0x10A,0,0,0x80000000)==u32(CELL_EINVAL) &&
            !vm_read32(info+0x10B8+0x08));
        CHECK(!attribute(child_context,0x10A,0,0,0x80000000) &&
            vm_read32(info+0x10B8+0x08)==0x80000000);
        CHECK(attribute(child_context,0x10A,2,0,1)==u32(-17));
        CHECK(!attribute(child_context,0x101,1,CELL_GCM_DISPLAY_VSYNC,0));
        CHECK(!attribute(child_context,0x104,0,(64ull<<32)|64,(256ull<<32)|0x10000) &&
            cellGcmGetDisplayInfo(0)->offset==0x10000 && cellGcmGetDisplayInfo(0)->width==64);
        CHECK(!attribute(child_context,0x108,1,4,1));
        const u64 epoch=ppu_timebase_now(),period=79800000ull*1001/60000;u64 edge=0;
        CHECK(guest_process_bind(0) && !cellGcmGetDisplayInfo(0)->width &&
            !cellGcmVideoNext(epoch,&edge) && cellGcmVideoNext(epoch+period,&edge));
        cellGcmVideoTick(edge);CHECK(vm_read64(info+0x10B8+0x40+0x30)==1);
        CHECK(guest_process_bind(child) && !vm_read64(info+0x10B8+0x40+0x30) &&
            !attribute(child_context,0x108,1,2,1));
        CHECK(guest_process_bind(0) && cellGcmVideoNext(epoch+2*period,&edge));
        cellGcmVideoTick(edge);CHECK(vm_read64(info+0x10B8+0x40+0x30)==2);
        CHECK(guest_process_bind(child) && vm_read64(info+0x10B8+0x40+0x30)==1 &&
            vm_read64(info+0x10B8+0x40+0x20)==edge);
        vm_write32(reports+0x20,0x87654321);
        if(failures) return 2;
        if(!std::strcmp(argv[1],"rsx_context_terminate")) { cellGcmTerminate();return 99; }
        if(!std::strcmp(argv[1],"rsx_context_aot_visit")) {
            guest_process_execution_enter();cellGcm_check_secondary_fifo();return 99;
        }
        unsigned visited=0;
        sys_rsx_visit_contexts([](void* p) {
            ++*static_cast<unsigned*>(p);
            CHECK(vm_read32(VM_RSX_CONTEXT_BASE+0x200020)==(guest_process_current()?0x87654321:0x12345678));
        },&visited);
        CHECK(visited==2 && guest_process_current()==child);
        std::atomic<unsigned> submissions{0};rsx_backend backend{};backend.userdata=&submissions;
        backend.submit=[](void* p) { ++*static_cast<std::atomic<unsigned>*>(p);return 1; };rsx_set_backend(&backend);
        c.gpr[11]=348;c.gpr[3]=0x100000;c.gpr[4]=0x400;c.gpr[5]=0x31700;lv2_syscall(&c);CHECK(!c.gpr[3]);
        c.gpr[11]=672;c.gpr[3]=child_context;c.gpr[4]=0;c.gpr[5]=vm_read32(0x31700);
        c.gpr[6]=0x100000;c.gpr[7]=0xE000000000000800ull;lv2_syscall(&c);CHECK(!c.gpr[3]);
        if(failures) return 2;
        if(!std::strcmp(argv[1],"rsx_context_nonempty")) { cellGcm_syscall_set_fifo(0x1004,0x1000);return 99; }
        c.gpr[11]=674;c.gpr[3]=child_context;c.gpr[4]=1;c.gpr[5]=c.gpr[6]=0x1000;c.gpr[7]=c.gpr[8]=0;
        lv2_syscall(&c);CHECK(!c.gpr[3] && vm_read32(VM_RSX_CONTEXT_BASE+0x40)==0x1000 &&
            vm_read32(VM_RSX_CONTEXT_BASE+0x44)==0x1000 && !submissions);
        std::thread monitor([&] { CHECK(guest_process_bind(0));for(unsigned i=0;i<1000;++i) cellGcm_check_secondary_fifo(); });
        for(unsigned i=0;i<1000;++i) cellGcm_syscall_set_fifo(0x1000+i*4,0x1000+i*4);
        monitor.join();CHECK(!submissions);
        if(!std::strcmp(argv[1],"rsx_context_pending")) {
            vm_write32(VM_RSX_CONTEXT_BASE+0x40,4);CHECK(guest_process_bind(0));
            cellGcm_check_secondary_fifo();return 99;
        }
        c.gpr[11]=669;c.gpr[3]=child_handle;lv2_syscall(&c);CHECK(u32(c.gpr[3])==u32(CELL_EINVAL));
        CHECK(guest_process_bind(0) && vm_read32(info+8)==0xF900000 && vm_read32(info+0x12D0)!=child_queue &&
            vm_read32(info+0x10B8+0x40+0x14)==0xAABBCCDD && vm_read32(reports+0x20)==0x12345678 &&
            vm_read32(VM_RSX_DEVICE_BASE+0x30)==0 && vm_read32(0xC0000000)==0xDEADBEEF && !guest_process_destroy(child));
        CHECK(!vm_read32(VM_RSX_CONTEXT_BASE+0x40) && !vm_read32(VM_RSX_CONTEXT_BASE+0x44));
        cellGcm_syscall_set_fifo(0,0);CHECK(submissions==1);rsx_set_backend(nullptr);
        vm_shutdown();return failures ? 1 : 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"gcm_state")) {
        CHECK(!vm_init() && !vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE));
        process_inline_write32(0x30000,0x11223344);
        CHECK(process_inline_read32(0x30000)==0x11223344 && process_inline_pointer(0x30000)==vm_base+0x30000);
        CHECK(cellGcm_syscall_bringup_at(0x200000,0xC0000000)==0xC0000000);
        CHECK(cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000));
        cellGcm_syscall_set_sync_mode(1,CELL_GCM_DISPLAY_HSYNC);
        cellGcm_syscall_iomap(0x2000000,0x100000,0x100000);
        rsx_zcull_get(0)->offset=0x12340000;
        const auto child=guest_process_create();CHECK(child && guest_process_bind(child));
        CHECK(guest_process_map_private(0x30000,0x10000) &&
            guest_process_map_private(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE));
        process_inline_write32(0x30000,0x55667788);
        CHECK(process_inline_read32(0x30000)==0x55667788 && process_inline_pointer(0x30000)==guest_process_base()+0x30000);
        CHECK(!cellGcm_syscall_context_bound() && cellGcm_syscall_sync_mode(1)==CELL_GCM_DISPLAY_VSYNC);
        CHECK(cellGcm_syscall_bringup_at(0x500000,0xCF900000)==0xCF900000 && rsx_zcull_get(0)->offset==0x12340000);
        cellGcmTerminate();CHECK(rsx_zcull_get(0)->offset==0x12340000);
        CHECK(cellGcm_syscall_bringup_at(0x500000,0xCF900000)==0xCF900000);
        CHECK(cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000));
        cellGcm_syscall_iomap(0x3000000,0x100000,0x100000);
        CHECK(gcm_io_offset_to_ea(0x100014)==0x3000014 && cellGcm_syscall_sync_mode(1)==CELL_GCM_DISPLAY_VSYNC);
        CHECK(cellGcm_semaphore_address(0x20)==VM_RSX_CONTEXT_BASE+0x200020);
        CHECK(guest_process_bind(0) && process_inline_read32(0x30000)==0x11223344 &&
            cellGcm_syscall_context_bound() && cellGcm_syscall_sync_mode(1)==CELL_GCM_DISPLAY_HSYNC &&
            gcm_io_offset_to_ea(0x100014)==0x2000014);
        std::thread worker([&] {
            CHECK(guest_process_bind(child) && cellGcm_syscall_context_bound() &&
                cellGcm_syscall_sync_mode(1)==CELL_GCM_DISPLAY_VSYNC &&
                gcm_io_offset_to_ea(0x100014)==0x3000014 && process_inline_read32(0x30000)==0x55667788);
            CHECK(guest_process_bind(0));
        });
        worker.join();CHECK(guest_process_destroy(child));
        vm_shutdown();return failures ? 1 : 0;
    }
    if(argc==2 && (!std::strcmp(argv[1],"rsx_memory") || !std::strcmp(argv[1],"rsx_slots") || !std::strcmp(argv[1],"rsx_origin"))) {
        vm_base=guest_process_root_reserve(GUEST_PROCESS_SHARED_BEGIN,GUEST_PROCESS_SHARED_END);
        if(!vm_base || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        ppu_context c{};c.thread_id=1;
        auto allocate=[&](u32 size,bool auxiliary=false) {
            c.gpr[11]=668;c.gpr[3]=0x31000;c.gpr[4]=0x31010;c.gpr[5]=size;
            c.gpr[6]=auxiliary?0x80000:0;c.gpr[7]=auxiliary?0x300000:0;
            c.gpr[8]=auxiliary?15:0;c.gpr[9]=auxiliary?8:0;
            lv2_syscall(&c);return u32(c.gpr[3]);
        };
        auto release=[&](u32 handle) {
            c.gpr[11]=669;c.gpr[3]=handle;lv2_syscall(&c);return u32(c.gpr[3]);
        };
        if(!std::strcmp(argv[1],"rsx_origin")) {
            CHECK(!allocate(0x200000,true));const auto first=vm_read32(0x31000);
            CHECK(!allocate(0x300000) && !release(first) && !allocate(0x400000,true));
            CHECK(vm_read64(0x31010)==0xC0500000);
            c.gpr[11]=670;c.gpr[7]=vm_read32(0x31000);c.gpr[8]=0;
            c.gpr[3]=0x31200;c.gpr[4]=0x31210;c.gpr[5]=0x31220;c.gpr[6]=0x31230;
            lv2_syscall(&c);return 99;
        }
        if(!std::strcmp(argv[1],"rsx_slots")) {
            u32 handles[16]{};
            for(auto& h:handles) { CHECK(!allocate(0x100000));h=vm_read32(0x31000); }
            vm_write32(0x31000,0xDEADBEEF);CHECK(allocate(0x100000)==u32(CELL_ENOMEM) && vm_read32(0x31000)==0xDEADBEEF);
            for(unsigned i=16;i--;) CHECK(!release(handles[i]));
            CHECK(release(handles[0])==u32(CELL_EINVAL));vm_shutdown();return failures ? 1 : 0;
        }
        CHECK(!allocate(0xF900000,true));const auto root_handle=vm_read32(0x31000);
        const auto root_address=u32(vm_read64(0x31010));CHECK(root_address==0xC0000000);
        vm_write32(root_address+0xF8FFFFC,0xCAFEFEED);
        const auto a=guest_process_create(),b=guest_process_create();CHECK(a && b);
        CHECK(guest_process_bind(a) && guest_process_map_private(0x30000,0x10000));
        guest_process_execution_enter();CHECK(!allocate(0x500000));guest_process_execution_leave();
        const auto child_handle=vm_read32(0x31000);const auto child_address=u32(vm_read64(0x31010));
        CHECK(guest_process_current()==a && child_handle!=root_handle && child_address==0xCF900000);
        CHECK(guest_process_range_backed(child_address,0x500000) && !guest_process_range_backed(root_address,4));
        CHECK(!vm_read32(child_address) && !vm_read32(child_address+0x4FFFFC));
        vm_write32(child_address,0x11223344);vm_write32(child_address+0x4FFFFC,0x55667788);
        CHECK(guest_process_bind(0) && !ps3_native_guest_range_backed(child_address,4) &&
            vm_read32(root_address+0xF8FFFFC)==0xCAFEFEED && !guest_process_destroy(a));
#ifdef _WIN32
        MEMORY_BASIC_INFORMATION view{};
        CHECK(VirtualQuery(vm_base+child_address,&view,sizeof view) && view.State!=MEM_COMMIT);
#endif
        CHECK(guest_process_bind(b) && guest_process_map_private(0x30000,0x10000));
        vm_write32(0x31000,0xDEADBEEF);CHECK(allocate(0x100000)==u32(CELL_ENOMEM) &&
            vm_read32(0x31000)==0xDEADBEEF && release(child_handle)==u32(CELL_EINVAL));
        CHECK(guest_process_bind(a) && vm_read32(child_address)==0x11223344 &&
            vm_read32(child_address+0x4FFFFC)==0x55667788 && !release(child_handle) &&
            !guest_process_range_backed(child_address,4));
        CHECK(guest_process_bind(b) && !allocate(0x100000));
        const auto other=vm_read32(0x31000);CHECK(other!=child_handle && vm_read64(0x31010)==child_address && !vm_read32(child_address));
        CHECK(release(child_handle)==u32(CELL_EINVAL));
        CHECK(guest_process_bind(0) && !release(root_handle) && !allocate(0x200000,true));
        const auto replacement=vm_read32(0x31000);CHECK(vm_read64(0x31010)==root_address);
        CHECK(!allocate(0x300000));const auto extra=vm_read32(0x31000);
        CHECK(vm_read64(0x31010)==root_address+0x200000 && !release(replacement) && !allocate(0x400000,true));
        CHECK(vm_read64(0x31010)==root_address+0x500000);
        CHECK(!release(extra) && !release(vm_read32(0x31000)));
        CHECK(guest_process_bind(b) && !release(other) && guest_process_bind(0));
        CHECK(guest_process_destroy(a) && guest_process_destroy(b));
        vm_shutdown();return failures ? 1 : 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"rsx_device")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        vm_write64(0x31000,0xFEEDCAFEBAD0C0DEull);
        ppu_context c{};c.thread_id=1;
        auto map=[&](u64 output,u64 secondary,u64 device) {
            c.gpr[11]=675;c.gpr[3]=output;c.gpr[4]=secondary;c.gpr[5]=device;
            lv2_syscall(&c);return u32(c.gpr[3]);
        };
        CHECK(!map(0x31000,0,8) && vm_read64(0x31000)==VM_RSX_DEVICE_BASE);
        vm_write32(VM_RSX_DEVICE_BASE+0x30,0x12345678);
        vm_write32(VM_RSX_DEVICE_BASE+VM_RSX_DEVICE_SIZE-4,0xC001C0DE);
        const auto a=guest_process_create(),b=guest_process_create();CHECK(a && b);
        CHECK(guest_process_bind(a) && guest_process_map_private(0x30000,0x10000));
        vm_write64(0x31000,0xA5A5A5A5A5A5A5A5ull);vm_write64(0x31010,0xABCDABCDABCDABCDull);
        CHECK(map(0x31000,0x31010,9)==u32(CELL_EINVAL) && vm_read64(0x31000)==0xA5A5A5A5A5A5A5A5ull);
        CHECK(map(0x31000,0xFFFFFFFC,8)==u32(CELL_EFAULT));
        CHECK(!map(0x31000,0x31010,8) && vm_read64(0x31000)==VM_RSX_DEVICE_BASE &&
            vm_read64(0x31010)==0xABCDABCDABCDABCDull);
        CHECK(guest_process_range_backed(VM_RSX_DEVICE_BASE,VM_RSX_DEVICE_SIZE) &&
            !guest_process_range_backed(VM_RSX_DEVICE_BASE,VM_RSX_DEVICE_SIZE+1));
        CHECK(vm_read32(VM_RSX_DEVICE_BASE+0x30)==0x12345678 &&
            vm_read32(VM_RSX_DEVICE_BASE+VM_RSX_DEVICE_SIZE-4)==0xC001C0DE);
        vm_write32(VM_RSX_DEVICE_BASE+0x30,0x87654321);
        CHECK(!map(0x31000,0,8) && vm_read32(VM_RSX_DEVICE_BASE+0x30)==0x87654321);
        CHECK(guest_process_bind(0) && vm_read64(0x31000)==VM_RSX_DEVICE_BASE &&
            vm_read32(VM_RSX_DEVICE_BASE+0x30)==0x87654321);
        CHECK(guest_process_bind(b) && guest_process_map_private(0x30000,0x10000) &&
            guest_process_map_private(VM_RSX_DEVICE_BASE,VM_RSX_DEVICE_SIZE));
        vm_write64(0x31000,0xFEED);vm_write32(VM_RSX_DEVICE_BASE,0xBADF00D);
        CHECK(map(0x31000,0,8)==u32(CELL_ENOMEM) && vm_read64(0x31000)==0xFEED &&
            vm_read32(VM_RSX_DEVICE_BASE)==0xBADF00D);
        CHECK(guest_process_bind(0) && guest_process_destroy(a) && guest_process_destroy(b));
        vm_shutdown();return failures ? 1 : 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"tty")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        const char parent[]="[own-root-tty]\n",child[]="[own-child-tty]\n";
        std::memcpy(vm_base+0x31000,parent,sizeof parent);vm_write32(0x31100,0xFEEDCAFE);
        const auto process=guest_process_create();
        CHECK(process && guest_process_bind(process) && guest_process_map_private(0x30000,0x10000));
        const uint8_t control[32]{};CHECK(ppu_process_set_control(control,sizeof control));
        std::memcpy(guest_process_base()+0x31000,child,sizeof child);vm_write32(0x31100,0xA5A5A5A5);
        ppu_context c{};c.thread_id=1;c.gpr[11]=403;c.gpr[3]=0;c.gpr[4]=0x31000;c.gpr[5]=sizeof child-1;c.gpr[6]=0x31100;
        lv2_syscall(&c);CHECK(!c.gpr[3] && vm_read32(0x31100)==sizeof child-1);
        CHECK(guest_process_bind(0) && vm_read32(0x31100)==0xFEEDCAFE && guest_process_destroy(process));
        vm_shutdown();return failures ? 1 : 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"rwlock")) {
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
        const uint8_t control[32]{};CHECK(ppu_process_set_control(control,sizeof control));
        vm_write32(0x31104,0xFEEDCAFE);vm_write32(0x31000,2);vm_write32(0x31004,0x200);
        const auto a=guest_process_create(),b=guest_process_create();CHECK(a && b);
        ppu_context c{};c.thread_id=1;
        auto call=[&](u32 number,u64 arg,u64 extra=0) {
            c.gpr[11]=number;c.gpr[3]=arg;c.gpr[4]=extra;lv2_syscall(&c);return u32(c.gpr[3]);
        };
        auto create=[&](guest_process_id process,const char* name) {
            CHECK(guest_process_bind(process) && guest_process_map_private(0x30000,0x10000));
            CHECK(ppu_process_set_control(control,sizeof control));
            vm_write32(0x31000,1);vm_write32(0x31004,0x200);vm_write32(0x31104,0xDEADBEEF);
            std::memcpy(guest_process_base()+0x31018,name,8);
            CHECK(call(120,0x31104,0x31000)==0);
            const auto id=vm_read32(0x31104);
            CHECK(id && id<=SYS_RWLOCK_MAX && g_sys_rwlocks[id-1].protocol==1 && !std::memcmp(g_sys_rwlocks[id-1].name,name,8));
            return id;
        };
        const auto first=create(a,"FirstRWL");
        CHECK(call(122,first)==0 && call(121,first)==u32(CELL_EBUSY));
        CHECK(guest_process_bind(0) && vm_read32(0x31104)==0xFEEDCAFE && !guest_process_destroy(a));
        for(u32 op:{121u,122u,123u,124u,125u,127u,148u}) CHECK(call(op,first)==u32(CELL_ESRCH));
        const auto second_id=create(b,"OtherRWL");CHECK(second_id!=first);
        CHECK(call(123,first)==u32(CELL_ESRCH) && call(125,second_id)==0);
        CHECK(guest_process_bind(a) && call(127,second_id)==u32(CELL_ESRCH));
        CHECK(call(124,first)==0 && call(125,first)==0 && call(148,first)==u32(CELL_EDEADLK));
        CHECK(call(127,first)==0 && call(121,first)==0 && call(123,first)==u32(CELL_ESRCH));
        CHECK(guest_process_bind(0) && guest_process_destroy(a) && !guest_process_destroy(b));
        CHECK(guest_process_bind(b) && call(127,second_id)==0 && call(121,second_id)==0);
        CHECK(guest_process_bind(0) && guest_process_destroy(b) && vm_read32(0x31104)==0xFEEDCAFE);
        vm_shutdown();std::printf("RW-lock private handles, BE output, process lifetime and foreign rejection: %u failures\n",failures.load());
        return failures ? 1 : 0;
    }
    if (argc==2 && !std::strcmp(argv[1],"state")) {
        const auto a=guest_process_create(), b=guest_process_create();
        CHECK(a && b);
        std::atomic<bool> start{false};
        void* results[4]{};
        std::thread workers[4];
        for (unsigned i=0;i<4;++i) workers[i]=std::thread([&,i] {
            CHECK(guest_process_bind(a));
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (unsigned n=0;n<10000;++n) {
                auto* state=process_state();
                CHECK(state && *static_cast<unsigned*>(state)==0x12345678);
                if (!n) results[i]=state;
                CHECK(results[i]==state && guest_process_current()==a);
            }
        });
        start.store(true,std::memory_order_release);
        for (auto& worker:workers) worker.join();
        for (auto* state:results) CHECK(state==results[0]);
        CHECK(state_creations==1 && state_destructions==0);
        CHECK(guest_process_bind(b));auto* other=process_state();
        CHECK(other!=results[0] && state_creations==2);
        CHECK(!guest_process_bind(UINT64_MAX) && process_state()==other);
        CHECK(guest_process_bind(a) && process_state()==results[0]);
        guest_process_execution_enter();
        CHECK(!guest_process_bind(b) && process_state()==results[0]);
        CHECK(!guest_process_destroy(a));
        guest_process_execution_leave();
        CHECK(guest_process_bind(0));
        CHECK(guest_process_destroy(a) && state_destructions==1);
        CHECK(guest_process_bind(b) && process_state()==other);
        CHECK(guest_process_bind(0) && guest_process_destroy(b) && state_destructions==2);
        const auto c=guest_process_create();
        CHECK(c && guest_process_bind(c) && process_state() && state_creations==3);
        CHECK(guest_process_bind(0) && guest_process_destroy(c) && state_destructions==3);
        CHECK(!guest_process_runtime_state(GUEST_PROCESS_STATE_COUNT,create_state,destroy_state));
        std::printf("Concurrent process state initialization, switching and retirement: %u failures\n",failures.load());
        return failures ? 1 : 0;
    }
    if(argc==3 && !std::strcmp(argv[1],"root_entry")) {
        vm_base=guest_process_root_reserve(GUEST_PROCESS_SHARED_BEGIN,GUEST_PROCESS_SHARED_END);
        if(!vm_base || ppu_load_elf(argv[2])!=0x20000) return 1;
        lv2_init_syscalls();ppu_register_function(0x10000,root_entry);
        const auto top=ppu_thread_allocate_main_stack(ppu_primary_stack_size());
        CHECK(top && ppu_run(0x20000,top)==0);
        vm_shutdown();return failures ? 1 : 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"root_alias")) {
        if(vm_init()) return 1;
        const auto child=guest_process_create(),shared=guest_shared_create(0x10000);
        CHECK(child && shared && ((uintptr_t)vm_base & 0xFFFFFFFFu)==0);
        CHECK(vm_commit(0x3FFFF000,0x2000)==CELL_OK);
        CHECK(vm_commit(0x40001000,0x1000)==CELL_OK);
        CHECK(vm_commit(0x40000000,0x3000)==CELL_OK);
        vm_base[0x40001000]=0x7B;
        CHECK(vm_commit(0x40001000,0x1000)==CELL_OK && vm_base[0x40001000]==0x7B);
        // A split PPU store must wake a watch on the second 128-byte line
        // even when its first byte is on an unmarked line (a different bitmap byte).
        constexpr uint32_t boundary=0x40000400;
        const ppu_mm mm{vm_base,0x40000000,0x40000000,0,0};
        unsigned wakes=0;
        spu_coh_watch watch{};
        spu_lockline_lock();
        spu_coh_watch_add(&watch,boundary,[](void* p){++*static_cast<unsigned*>(p);},&wakes);
        spu_lockline_unlock();
        CHECK(vm_mm_st_ok(&mm,boundary-4,4));
        vm_write32_mm(&mm,boundary-4,0x12345678);
        CHECK(wakes==0 && vm_read32(boundary-4)==0x12345678);
        vm_write16_mm(&mm,boundary-1,0xABCD);
        CHECK(wakes==1 && vm_read16(boundary-1)==0xABCD);
        vm_write32_mm(&mm,boundary-2,0x01234567);
        CHECK(wakes==2 && vm_read32(boundary-2)==0x01234567);
        vm_write64_mm(&mm,boundary-7,0xAABBCCDDEEFF0011ull);
        CHECK(wakes==3 && vm_read64(boundary-7)==0xAABBCCDDEEFF0011ull);
        spu_lockline_lock();
        spu_coh_watch_remove(&watch);
        spu_lockline_unlock();
        CHECK(vm_commit(0x40003010,24)==CELL_OK);
        vm_base[0x40003010]=0x6C;
        CHECK(vm_commit(0x40003020,24)==CELL_OK && vm_base[0x40003010]==0x6C);
        CHECK(guest_process_bind(child) && guest_process_map_shared(shared,0x50000000,0,0x10000));
        auto* private_bytes=guest_process_base()+0x50000000;
        // One view: nothing can hide a store, so lifted code stores inline.
        const auto checked_store=[](uint32_t address) { return (g_ppu_store_map[address >> 10] >> (address >> 7 & 7)) & 1; };
        CHECK(!checked_store(0x50000000) && !checked_store(0x5000FF80));
        private_bytes[0]=0xA5;private_bytes[0xFFFF]=0xC3;
        CHECK(guest_process_bind(0) && guest_process_map_shared(shared,0x41000000,0,0x10000));
        CHECK(checked_store(0x50000000) && checked_store(0x5000FF80));
        CHECK(checked_store(0x41000000) && checked_store(0x4100FF80) && !checked_store(0x41010000) && !checked_store(0x42000000));
        CHECK(guest_process_map_shared(shared,0x42000000,0,0x10000));
        CHECK(checked_store(0x42000000) && checked_store(0x4200FF80));
        CHECK(vm_base[0x41000000]==0xA5 && vm_base[0x4200FFFF]==0xC3);
        CHECK(!guest_process_map_shared(shared,0x41000000,0,0x10000));
        CHECK(vm_commit(0x41000000,0x10000)==CELL_OK && vm_base[0x41000000]==0xA5);
        CHECK(vm_protect(0x41000000,0x1000,0,0,0)==CELL_OK);
        CHECK(vm_protect(0x41000000,0x1000,1,1,0)==CELL_OK);
        vm_base[0x42000001]=0x9D;
        CHECK(private_bytes[1]==0x9D && vm_base[0x41000001]==0x9D);
        CHECK(guest_shared_close(shared) && !guest_process_map_shared(shared,0x43000000,0,0x10000));
        CHECK(guest_process_unmap(0x41000000,0x10000));
        CHECK(vm_base[0x42000000]==0xA5 && !guest_process_unmap(0x41000000,0x10000));
        vm_shutdown();
        CHECK(private_bytes[1]==0x9D && vm_init()==CELL_OK);
        CHECK(guest_process_bind(child) && guest_process_unmap(0x50000000,0x10000));
        CHECK(guest_process_bind(0) && guest_process_destroy(child));
        uint8_t elf[144]={0x7F,'E','L','F',2,2};
        auto be=[&](unsigned at,uint64_t value,unsigned count) {
            for(unsigned i=0;i<count;++i) elf[at+i]=uint8_t(value>>(8*(count-1-i)));
        };
        be(24,0x22000000,8);be(32,64,8);be(54,56,2);be(56,1,2);
        be(64,1,4);be(72,128,8);be(80,0x22000000,8);be(96,4,8);be(104,0x10000,8);
        be(128,0x12345678,4);
        CHECK(ppu_load_elf_memory(elf,sizeof elf)==0x22000000 && vm_read32(0x22000000)==0x12345678 &&
            vm_read32(0x2200FFFC)==0);
        be(96,8,8);be(104,4,8);
        CHECK(ppu_load_elf_memory(elf,sizeof elf)==0);
        vm_shutdown();
        std::printf("Root VM aliases: %u failures; preserved bytes, protections, overlap rejection, commit boundaries and independent view lifetime\n",failures.load());
        return failures ? 1 : 0;
    }
    if((argc==3 || argc==4) && !std::strcmp(argv[1],"entry")) {
        if(argc==4) entry_mode=argv[3];
        if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
        g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;
        lv2_init_syscalls();g_ps3_sdk_version=0xCAFEBABE;g_ps3_sdk_version_valid=1;
        const auto root_main=ppu_thread_register_main();
        ppu_resv_register(&g_ppu_threads[root_main-1].ctx);
        ppu_thread_scheduler_begin();ppu_scheduler_checkpoint(root_main);
        const guest_process_id children[]={guest_process_create(),guest_process_create()};
        std::thread workers[2];
        for(unsigned i=0;i<2;++i) workers[i]=std::thread([&,i] {
            CHECK(guest_process_bind(children[i]));
            const auto entry=ppu_load_elf(argv[2]);CHECK(entry==0x20000);
            CHECK(ppu_process_set_boot_path("/native/tests/entry"));
            const auto top=ppu_thread_allocate_main_stack(ppu_primary_stack_size());
            CHECK(top && !ppu_thread_allocate_main_stack(0x10000));
            if(*entry_mode) CHECK(ps3_native_lle_load(&process_crt));
            ppu_register_function(0x10000,process_entry);
            CHECK(!ppu_run(entry,top));
            const auto main=ppu_thread_register_main();
            CHECK(main && g_ppu_threads[main-1].state==PPU_THREAD_STATE_FINISHED &&
                g_ppu_threads[main-1].exit_status==77);
            CHECK(ppu_thread_unregister_main(main));
            CHECK(!g_active_ctx && !g_ppu_main_ctx && guest_process_bind(0));
        });
        for(auto& worker:workers) worker.join();
        CHECK(g_ps3_sdk_version==0xCAFEBABE && g_ps3_sdk_version_valid==1);
        const uint32_t zero=0;ppu_write_coherent(0x30000,&zero,sizeof zero);
        CHECK(guest_process_destroy(children[0]) && guest_process_destroy(children[1]));
        ppu_scheduler_finish(root_main);CHECK(ppu_thread_unregister_main(root_main));
        vm_shutdown();std::printf("Concurrent isolated PPU entries: %u failures\n",failures.load());return failures ? 1 : 0;
    }
    const auto a = guest_process_create(), b = guest_process_create();
    CHECK(a && b && a != b);
    if (!a || !b) return 1;
    const auto shared = guest_shared_create(0x20000);
    CHECK(shared);
    CHECK(!guest_process_bind(UINT64_MAX));
    CHECK(guest_process_bind(a));
    if (argc == 2) {
        ppu_context ctx{};
        if (!std::strcmp(argv[1], "hle")) ps3_native_hle_gate(0, &ctx);
        else if (!std::strcmp(argv[1], "lv2")) ps3_native_syscall_gate(&ctx);
        else if (!std::strcmp(argv[1], "prx")) {
            CHECK(ps3_native_lle_load(&process_module));
            ps3_native_lle_dispatch(0xD00DC0DE,&ctx);
        }
        return 1;
    }
    CHECK(!guest_process_destroy(a));
    CHECK((uintptr_t(guest_process_base()) & 0xFFFFFFFFu) == 0);
    CHECK(guest_process_map_private(0x10000, 0x10000));
    CHECK(!guest_process_map_private(0x10000, 0x10000));
    CHECK(!guest_process_map_private(0x10001, 0x10000));
    CHECK(!guest_process_map_private(0xFFFF0000, 0x20000));
    vm_write32(0x10000, 41);
    ppu_register_function(0x20000, first);
    CHECK(ppu_function_count() == 1);
    uint8_t control[32] = {0x40};
    CHECK(ppu_process_set_control(control, sizeof control));
    CHECK(ppu_process_debug_cleanup(1, 0) == 0);
    run(42);
    CHECK(guest_process_map_shared(shared, 0x40000000, 0, 0x10000));
    CHECK(!guest_process_map_shared(shared, 0x40000000, 0, 0x10000));
    CHECK(!guest_process_map_shared(shared, 0x40010000, UINT64_MAX, 0x10000));
    vm_write32(0x40000000, 0x11223344);
    guest_process_execution_enter();
    CHECK(!guest_process_bind(b));
    CHECK(!guest_process_bind(0));
    guest_process_execution_leave();
    CHECK(guest_process_bind(b));
    CHECK(ppu_function_count() == 0);
    control[0] = 0;
    CHECK(ppu_process_set_control(control, sizeof control));
    CHECK(uint32_t(ppu_process_debug_cleanup(1, 0)) == 0x80010002u);
    CHECK(!guest_process_range_backed(0x10000, 4));
    CHECK(guest_process_map_private(0x10000, 0x10000));
    CHECK(vm_read32(0x10000) == 0);
    vm_write32(0x10000, 82);
    ppu_register_function(0x20000, second);
    run(84); // Same PC and registration generation; the indirect cache must distinguish owners.
    CHECK(guest_process_map_shared(shared, 0x50000000, 0, 0x10000));
    CHECK(vm_read32(0x50000000) == 0x11223344);
    CHECK(guest_process_memory_overlaps(a,0x40000000,4,b,0x50000000,4));
    CHECK(!guest_process_memory_overlaps(a,0x40000000,128,b,0x50000080,128));
    CHECK(!guest_process_memory_overlaps(a,0x40000000,128,b,0x48000000,128));
    CHECK(guest_process_map_shared(shared,0x48000000,0,0x10000));
    CHECK(guest_process_memory_overlaps(a,0x40000000,128,b,0x48000000,128));
    CHECK(guest_process_memory_overlaps(b,0x47FFFFFF,2,b,0x50000000,1));
    // Two processes and two addresses show the shared bytes; private ones, gaps and other sections have one view.
    CHECK(!guest_process_range_sole_view(a,0x40000000,4) && !guest_process_range_sole_view(b,0x4800FFFC,4));
    CHECK(guest_process_range_sole_view(b,0x48010000,0x1000) && !guest_process_range_sole_view(b,0x4800FFFC,8));
    CHECK(guest_process_range_sole_view(b,0x47FFFFFC,4) && !guest_process_range_sole_view(b,0x47FFFFFC,8));
    CHECK(guest_process_range_sole_view(b,0x10000,0x1000) && !guest_process_range_sole_view(b,0x48010000,0) &&
        !guest_process_range_sole_view(b,0xFFFFFFFF,2));
    const auto lone=guest_shared_create(0x20000);
    CHECK(lone && guest_process_map_shared(lone,0x48010000,0,0x10000) && guest_process_range_sole_view(b,0x48010000,0x11000));
    CHECK(guest_process_map_shared(lone,0x49000000,0x10000,0x10000) && guest_process_range_sole_view(b,0x48010000,0x11000));
    CHECK(guest_process_unmap(0x49000000,0x10000) && guest_process_map_shared(lone,0x49000000,0,0x10000));
    CHECK(!guest_process_range_sole_view(b,0x48010000,4) && !guest_process_range_sole_view(b,0x49000000,4));
    CHECK(guest_process_unmap(0x49000000,0x10000) && guest_process_range_sole_view(b,0x48010000,4));
    CHECK(guest_process_unmap(0x48010000,0x10000) && guest_shared_close(lone));
    CHECK(guest_process_unmap(0x48000000,0x10000));
    CHECK(!guest_process_memory_overlaps(a,0x40000000,128,b,0x48000000,128));
    CHECK(!guest_process_memory_overlaps(a,0x10000,4,b,0x10000,4));
    CHECK(!guest_process_memory_overlaps(a,0x40000000,4,b,0x10000,4));
    CHECK(!guest_process_memory_overlaps(b,0x10000,4,a,0x40000000,4));
    CHECK(!guest_process_memory_overlaps(a,0x40000000,4,a,0x10000,4));
    CHECK(guest_process_memory_overlaps(a,0x3FFFFFFF,2,a,0x3FFFFFFE,2));
    CHECK(guest_process_memory_overlaps(a,0x3FFFFFFE,2,a,0x3FFFFFFF,2));
    CHECK(!guest_process_memory_overlaps(a,0xFFFFFFFF,2,a,0xFFFFFFFF,2));
    vm_write32(0x50000000, 0x55667788);
    CHECK(guest_shared_close(shared));
    CHECK(!guest_process_map_shared(shared, 0x50010000, 0, 0x10000));
    CHECK(guest_process_bind(a));
    run(42);
    CHECK(ppu_process_debug_cleanup(1, 0) == 0);
    CHECK(vm_read32(0x40000000) == 0x55667788); // Closing the object handle preserves live views.
    std::thread worker_a([&] {
        CHECK(guest_process_bind(a));
        for (unsigned i = 0; i < 1000; ++i) run(42);
        CHECK(vm_read32(0x10000) == 41);
    });
    std::thread worker_b([&] {
        CHECK(guest_process_bind(b));
        for (unsigned i = 0; i < 1000; ++i) run(84);
        CHECK(vm_read32(0x10000) == 82);
    });
    worker_a.join(); worker_b.join();
    for(unsigned index=0;index<2;++index) {
        CHECK(guest_process_bind(index ? b : a));
        CHECK(guest_process_map_private(0xD0000000,0x10000));
        CHECK(ps3_native_lle_load(&process_module));
        CHECK(ps3_native_lle_defer_start("ownProcessLib"));
        ppu_context ctx{};ctx.thread_id=index+1;ctx.gpr[1]=0xD000FF00;ctx.gpr[2]=0x76543210;
        vm_write32(0x09000034,index*10);
        CHECK(ps3_native_lle_start("ownProcessLib",&ctx));
        CHECK(ps3_native_lle_start("ownProcessLib",&ctx) && vm_read32(0x09000030)==1);
        ctx.gpr[3]=40;CHECK(ps3_native_lle_dispatch(0xD00DC0DE,&ctx));
        CHECK(ctx.gpr[3]==41+index*10 && ctx.gpr[1]==0xD000FF00 && ctx.gpr[2]==0x76543210);
        CHECK(!ps3_native_lle_defer_start("ownProcessLib"));
    }
    CHECK(guest_process_bind(a));
    CHECK(vm_read32(0x09000030)==1 && vm_read32(0x09000034)==0);
    CHECK(guest_process_unmap(0x40000000, 0x10000));
    CHECK(!guest_process_range_backed(0x40000000, 4));
    CHECK(!guest_process_memory_overlaps(a,0x40000000,4,b,0x50000000,4));
    CHECK(!guest_process_range_backed(0x1FFFF, 2));
    CHECK(guest_process_map_private(0x40000000, 0x20000)); // Rejoin split placeholders.
    CHECK(vm_read32(0x40000000) == 0);
    CHECK(guest_process_unmap(0x40000000, 0x20000));
    CHECK(!guest_process_range_backed(0x40000000, 4));
    CHECK(!guest_process_range_backed(0xFFFFFFFF, 2));
    CHECK(!guest_process_range_backed(0x10000, 0));
    // Hot span caches must distinguish process bindings and backing replacements.
    const auto cache_shared = guest_shared_create(0x10000), other_shared = guest_shared_create(0x10000);
    CHECK(cache_shared && other_shared);
    CHECK(guest_process_map_shared(cache_shared,0x70000000,0,0x10000));
    CHECK(guest_process_range_backed(0x7000FFFF,1));
    CHECK(!guest_process_range_backed(0x7000FFFF,2));
    CHECK(guest_process_bind(b));
    CHECK(!guest_process_range_backed(0x70000000,4));
    CHECK(guest_process_map_shared(cache_shared,0x71000000,0,0x10000));
    CHECK(guest_process_memory_overlaps(a,0x70000000,128,b,0x71000000,128));
    CHECK(guest_process_bind(a));
    std::atomic<unsigned> cache_phase{0};
    std::thread cache_reader([&] {
        CHECK(guest_process_bind(a));
        CHECK(guest_process_range_backed(0x70000000,128));
        CHECK(guest_process_memory_overlaps(a,0x70000000,128,b,0x71000000,128));
        cache_phase.store(1,std::memory_order_release);
        while(cache_phase.load(std::memory_order_acquire)<2) std::this_thread::yield();
        CHECK(!guest_process_range_backed(0x70000000,128));
        CHECK(!guest_process_memory_overlaps(a,0x70000000,128,b,0x71000000,128));
    });
    while(cache_phase.load(std::memory_order_acquire)<1) std::this_thread::yield();
    CHECK(guest_process_unmap(0x70000000,0x10000));
    cache_phase.store(2,std::memory_order_release); cache_reader.join();
    CHECK(!guest_process_range_backed(0x70000000,4));
    CHECK(!guest_process_memory_overlaps(a,0x70000000,128,b,0x71000000,128));
    CHECK(guest_process_map_private(0x70000000,0x10000));
    CHECK(guest_process_range_backed(0x70000000,128));
    CHECK(!guest_process_memory_overlaps(a,0x70000000,128,b,0x71000000,128));
    CHECK(guest_process_unmap(0x70000000,0x10000));
    CHECK(guest_process_map_shared(other_shared,0x70000000,0,0x10000));
    CHECK(!guest_process_memory_overlaps(a,0x70000000,128,b,0x71000000,128));
    CHECK(guest_process_unmap(0x70000000,0x10000));
    CHECK(guest_process_map_shared(cache_shared,0x70000000,0,0x10000));
    CHECK(guest_process_memory_overlaps(a,0x70000000,128,b,0x71000000,128));
    CHECK(guest_shared_close(cache_shared)); CHECK(guest_shared_close(other_shared));
    CHECK(guest_process_unmap(0x70000000,0x10000));
    CHECK(guest_process_bind(b)); CHECK(guest_process_unmap(0x71000000,0x10000));
    // Reservation keys must not outlive a private gap, alias or backing revision.
    const auto key_shared=guest_shared_create(0x20000);CHECK(key_shared);
    CHECK(guest_process_bind(a));CHECK(guest_process_map_shared(key_shared,0x72000000,0,0x10000));
    CHECK(guest_process_memory_key(b,0x70800000)==0x70800000);
    CHECK(guest_process_bind(b));CHECK(guest_process_map_shared(key_shared,0x70800000,0x10000,0x10000));
    for(unsigned i=0;i<1000;++i) {
        CHECK(guest_process_memory_key(a,0x72000000+i)==0x72000000+i);
        CHECK(guest_process_memory_key(b,0x70800000+i)==0x72010000+i);
        CHECK(guest_process_memory_key(a,0x70800000+i)==0x70800000+i);
        CHECK(guest_process_memory_key(0,0x70800000+i)==0x70800000+i);
    }
    // A private gap and a nonidentity view colliding in the same cache slot.
    for(unsigned i=0;i<8;++i) {
        CHECK(guest_process_memory_key(b,0x70010000+i)==0x70010000+i);
        CHECK(guest_process_memory_key(b,0x70800000+i)==0x72010000+i);
    }
    CHECK(guest_process_memory_key(b,0x7080FFFF)==0x7201FFFF);
    CHECK(guest_process_memory_key(b,0x70810000)==0x70810000);
    std::atomic<unsigned> key_phase{0};
    std::thread key_reader([&] {
        CHECK(guest_process_bind(b));CHECK(guest_process_memory_key(b,0x70800010)==0x72010010);
        key_phase.store(1,std::memory_order_release);
        while(key_phase.load(std::memory_order_acquire)<2) std::this_thread::yield();
        CHECK(guest_process_memory_key(b,0x70800010)==0x72000010);
    });
    while(key_phase.load(std::memory_order_acquire)<1) std::this_thread::yield();
    CHECK(guest_process_unmap(0x70800000,0x10000));CHECK(guest_process_memory_key(b,0x70800010)==0x70800010);
    CHECK(guest_process_map_shared(key_shared,0x70800000,0,0x10000));
    key_phase.store(2,std::memory_order_release);key_reader.join();
    CHECK(guest_shared_close(key_shared));CHECK(guest_process_memory_key(b,0x70800010)==0x72000010);
    CHECK(guest_process_bind(0));
    CHECK(guest_process_destroy(a));
    CHECK(!guest_process_bind(a));
    CHECK(!guest_process_destroy(a));
    CHECK(guest_process_bind(b));
    CHECK(vm_read32(0x50000000) == 0x55667788);
    CHECK(guest_process_bind(0));
    CHECK(guest_process_destroy(b));
    CHECK(!guest_process_destroy(0));
    std::printf("Process VM/AOT/PRX isolation and shared aliases: %u failures\n", failures.load());
    return failures ? 1 : 0;
}
