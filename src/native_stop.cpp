#include <cstdlib>
#include <cstdio>
#include "../external/ps3recomp/runtime/ppu/ppu_context.h"
#ifdef _WIN32
extern "C" __declspec(thread) ppu_context* g_active_ctx;
#else
extern "C" __thread ppu_context* g_active_ctx;
#endif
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
