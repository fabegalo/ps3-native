#pragma once
// x86-64-v3 (AVX2, FMA, BMI, MOVBE, F16C, LZCNT) as the processor and the
// operating system offer it. Shared by the CMake probe and the module's start.
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif
static inline int ps3_native_host_has_x64_v3(void) {
    unsigned a[4], b[4], c[4];
#ifdef _MSC_VER
    __cpuid((int*)c, 0x80000000);
    if (c[0] < 0x80000001u) return 0;
    __cpuid((int*)a, 0);
    if (a[0] < 7) return 0;
    __cpuidex((int*)a, 1, 0); __cpuidex((int*)b, 7, 0); __cpuidex((int*)c, 0x80000001, 0);
#else
    if (__get_cpuid_max(0, 0) < 7 || __get_cpuid_max(0x80000000u, 0) < 0x80000001u) return 0;
    __cpuid_count(1, 0, a[0], a[1], a[2], a[3]);
    __cpuid_count(7, 0, b[0], b[1], b[2], b[3]);
    __cpuid_count(0x80000001u, 0, c[0], c[1], c[2], c[3]);
#endif
    // FMA 12, SSE4.2 20, MOVBE 22, POPCNT 23, OSXSAVE 27, AVX 28, F16C 29; BMI1 3, AVX2 5, BMI2 8; LZCNT 5.
    const unsigned first = 1u<<12 | 1u<<20 | 1u<<22 | 1u<<23 | 1u<<27 | 1u<<28 | 1u<<29;
    const unsigned second = 1u<<3 | 1u<<5 | 1u<<8;
    if ((a[2] & first) != first || (b[1] & second) != second || !(c[2] & 1u<<5)) return 0;
#ifdef _MSC_VER
    __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(a[0]), "=d"(a[3]) : "c"(0));
#else
    __asm__ volatile("xgetbv" : "=a"(a[0]), "=d"(a[3]) : "c"(0));
#endif
    return (a[0] & 6u) == 6u;  // the system preserves the XMM and YMM state
}
