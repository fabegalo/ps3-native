/* Windows ARM64: lifted PPU code computes mulhd/mulhdu with _mul128/_umul128, which MSVC
 * and clang-cl provide for x64 only. These return the same 128-bit product halves from the
 * ARM64 multiply-high intrinsics (smulh/umulh). CMakeLists.txt force-includes this header
 * on Windows ARM64 only, so the generator and its preparation identity stay unchanged. */
#pragma once
#if defined(_MSC_VER) && defined(_M_ARM64)
#include <intrin.h>
static inline __int64 _mul128(__int64 a, __int64 b, __int64* hi)
{
    *hi = __mulh(a, b);
    return (__int64)((unsigned __int64)a * (unsigned __int64)b);
}
static inline unsigned __int64 _umul128(unsigned __int64 a, unsigned __int64 b, unsigned __int64* hi)
{
    *hi = __umulh(a, b);
    return a * b;
}
#endif
