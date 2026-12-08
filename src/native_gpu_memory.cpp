#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include "../external/ps3recomp/runtime/platform/win32_compat.h"
#include "../external/ps3recomp/runtime/platform/win32_backtrace.h" // RtlCaptureStackBackTrace / module lookup on POSIX
#include "../external/ps3recomp/runtime/memory/vm.h"

extern "C" [[noreturn]] void ps3_native_stop(void);
namespace {
// Derived VM protection attributes; the RSX tile table owns region identity.
std::atomic<uint64_t> protected_ranges[15]{};
std::atomic<uint32_t> protected_mask{};
std::once_flag install;
void fault_stack(EXCEPTION_POINTERS* ep) {
    void* frames[20]{};
    const auto count=RtlCaptureStackBackTrace(0,20,frames,nullptr);
#if defined(_M_X64) || defined(__x86_64__)
    std::fprintf(stderr,"[gpu-memory-fault] instruction=%p thread=%lu\n",reinterpret_cast<void*>(ep->ContextRecord->Rip),(unsigned long)GetCurrentThreadId());
#elif defined(_M_ARM64) || defined(__aarch64__)
    std::fprintf(stderr,"[gpu-memory-fault] instruction=%p thread=%lu\n",reinterpret_cast<void*>(ep->ContextRecord->Pc),(unsigned long)GetCurrentThreadId());
#endif
    for(unsigned n=0;n<count;++n) {
        HMODULE module=nullptr;char name[32768]{};
        if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<const char*>(frames[n]),&module)) {
            const auto length=GetModuleFileNameA(module,name,sizeof name);
            if(!length || length>=sizeof name) continue;
            const char* leaf=name;for(const char* p=name;*p;++p) if(*p=='\\' || *p=='/') leaf=p+1;
            std::fprintf(stderr,"[gpu-memory-stack] %u %s+0x%llX\n",n,leaf,
                (unsigned long long)(reinterpret_cast<uintptr_t>(frames[n])-reinterpret_cast<uintptr_t>(module)));
        }
    }
}
LONG WINAPI compressed_fault(EXCEPTION_POINTERS* ep) {
    const auto* er = ep->ExceptionRecord;
    if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er->NumberParameters < 2 || !vm_base)
        return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t host = er->ExceptionInformation[1], base = (uintptr_t)vm_base;
    if (host < base || host - base > UINT32_MAX) return EXCEPTION_CONTINUE_SEARCH;
    const uint32_t address = uint32_t(host - base);
    for (unsigned i = 0; i < 15; ++i) {
        const uint64_t range = protected_ranges[i].load(std::memory_order_acquire);
        if (range && address >= uint32_t(range >> 32) && address < uint32_t(range)) {
            std::fprintf(stderr, "[native-blocked] compressed RSX memory access needs verified conversion tile=%u address=0x%08X access=%llu\n",
                i, address, (unsigned long long)er->ExceptionInformation[0]);
            fault_stack(ep);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
}
extern "C" void ps3_native_gpu_access(uint64_t address, uint64_t size) {
    if (!size || address >= 0xD0000000ull || (address < 0xC0000000ull && size <= 0xC0000000ull - address) ||
        !protected_mask.load(std::memory_order_acquire)) return;
    for (unsigned i = 0; i < 15; ++i) {
        const uint64_t range = protected_ranges[i].load(std::memory_order_acquire);
        if (range && address < uint32_t(range) && uint32_t(range >> 32) < address + size) {
            std::fprintf(stderr, "[native-blocked] compressed RSX memory access needs verified conversion tile=%u address=0x%08X size=%llu\n",
                i, (unsigned)address, (unsigned long long)size);
            std::fflush(stderr); ps3_native_stop();
        }
    }
}
extern "C" int ps3_native_gpu_protect(uint32_t index, uint32_t address, uint32_t size) {
    if (index >= 15 || (size && (address < 0xC0000000u || uint64_t(address) + size > 0xD0000000ull ||
        (address & 0xFFFF) || (size & 0xFFFF)))) return 0;
    std::call_once(install, [] {
        if (!AddVectoredExceptionHandler(1, compressed_fault)) {
            std::fprintf(stderr, "[native-blocked] compressed memory fault guard unavailable\n");
            std::fflush(stderr); ps3_native_stop();
        }
    });
    const uint64_t next = size ? (uint64_t(address) << 32) | (address + size) : 0;
    const uint64_t prior = protected_ranges[index].load(std::memory_order_acquire);
    if (prior == next) return 1;
    if (prior && next) return 0; // Moving a region requires an explicit unbind.
    if (prior) {
        const uint32_t start = uint32_t(prior >> 32);
        if (vm_protect(start, uint32_t(prior) - start, 1, 1, 0)) return 0;
        protected_ranges[index].store(0, std::memory_order_release);
        protected_mask.fetch_and(~(1u << index), std::memory_order_release);
    } else if (next) {
        for (unsigned i = 0; i < 15; ++i) {
            const uint64_t other = protected_ranges[i].load(std::memory_order_acquire);
            if (other && address < uint32_t(other) && uint32_t(other >> 32) < address + size) return 0;
        }
        protected_ranges[index].store(next, std::memory_order_release);
        protected_mask.fetch_or(1u << index, std::memory_order_release);
        if (vm_protect(address, size, 0, 0, 0)) {
            protected_ranges[index].store(0, std::memory_order_release);
            protected_mask.fetch_and(~(1u << index), std::memory_order_release); return 0;
        }
    }
    return 1;
}
