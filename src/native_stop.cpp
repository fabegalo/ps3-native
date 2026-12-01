#include <cstdlib>
#include <cstdio>
#include <cstring>
#include "native_scheduler.h"
#include "../external/ps3recomp/runtime/ppu/ppu_context.h"
#ifdef _WIN32
extern "C" __declspec(thread) ppu_context* g_active_ctx;
#else
extern "C" __thread ppu_context* g_active_ctx;
#endif

extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" void ps3_native_diagnostic_pause(const void* supplied,const char* operation,uint64_t value) {
    const char* mode=std::getenv("PS3_THREAD_PAUSE_DIAGNOSTIC");
    if(!mode) return;
    const char* path=std::getenv("PS3_BOOT_PATH");
    const char* sm=std::getenv("PS3_SM_BOOT_DIAGNOSTIC");
    if(std::strcmp(mode,"unimplemented-calls") || !path || std::strcmp(path,"/dev_flash/vsh/module/vsh.self") ||
       !sm || std::strcmp(sm,"reference")) {
        std::fprintf(stderr,"[native-blocked] thread pause diagnostic requires explicit profile, SM and original VSH boot path\n");
        std::fflush(stderr);ps3_native_stop();
    }
    const auto* ctx=supplied ? static_cast<const ppu_context*>(supplied) : g_active_ctx;
    if(!ctx || !ctx->thread_id) {
        std::fprintf(stderr,"[native-blocked] thread pause diagnostic requires a live guest context\n");
        std::fflush(stderr);ps3_native_stop();
    }
    ppu_scheduler_diagnostic_pause(ctx->thread_id,operation,value,ctx->cia,ctx->lr,ctx->gpr+3);
}
#ifdef _WIN32
#include <windows.h>
#endif

extern "C" [[noreturn]] void ps3_native_stop(void) {
    // Fatal diagnostics cannot depend on teardown locks held by guest threads.
    if (const auto* ctx=g_active_ctx) {
        std::fprintf(stderr,"[native-context] tid=%llu cia=%08X lr=%08X sp=%08X r3..r8=%llX,%llX,%llX,%llX,%llX,%llX r30=%llX r31=%llX\n",
            (unsigned long long)ctx->thread_id,(unsigned)ctx->cia,(unsigned)ctx->lr,(unsigned)ctx->gpr[1],
            (unsigned long long)ctx->gpr[3],(unsigned long long)ctx->gpr[4],(unsigned long long)ctx->gpr[5],
            (unsigned long long)ctx->gpr[6],(unsigned long long)ctx->gpr[7],(unsigned long long)ctx->gpr[8],
            (unsigned long long)ctx->gpr[30],(unsigned long long)ctx->gpr[31]);
        std::fflush(stderr);
    }
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 86);
#endif
    std::_Exit(86);
}
