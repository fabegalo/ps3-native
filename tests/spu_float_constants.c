/* Float operations on operands the compiler knows must give what the host gives for the same
 * operands at run time, in the mode lifted code runs in: rounded toward zero, denormals as
 * zero, no -0. Operands known one at a time as well as together. */
#include "spu_helpers.h"
#include <stdio.h>

static inline __attribute__((always_inline)) u128 all(uint32_t v)
{
    u128 r;
    for (int i = 0; i < 4; i++) r._u32[i] = v;
    return r;
}

static volatile uint32_t hide;
static long bad, cases;

static void same(u128 got, u128 want, const char* what, uint32_t a, uint32_t b, uint32_t c)
{
    ++cases;
    for (int i = 0; i < 4; i++) if (got._u32[i] != want._u32[i]) {
        if (bad++ < 20) fprintf(stderr, "%s(%08X, %08X, %08X) = %08X, want %08X\n", what, a, b, c, got._u32[i], want._u32[i]);
        return;
    }
}

/* Each operation with any of its operands hidden, against all of them hidden. */
#define EACH(op, a, b, c, CALL) do { \
        const uint32_t h = hide; u128 want; spu_near n = spu_near_none(); \
        { const u128 x = all((a) ^ h), y = all((b) ^ h), z = all((c) ^ h); want = CALL; (void)z; } \
        { const u128 x = all(a), y = all(b), z = all(c); same(CALL, want, op, a, b, c); (void)z; } \
        { const u128 x = all((a) ^ h), y = all(b), z = all(c); same(CALL, want, op " a", a, b, c); (void)z; } \
        { const u128 x = all(a), y = all((b) ^ h), z = all(c); same(CALL, want, op " b", a, b, c); (void)z; } \
        { const u128 x = all(a), y = all(b), z = all((c) ^ h); same(CALL, want, op " c", a, b, c); (void)z; } \
        (void)n; \
    } while (0)
#define CASE(a, b, c) do { \
        EACH("fa", a, b, c, spu_fa(x, y)); EACH("fs", a, b, c, spu_fs(x, y)); EACH("fm", a, b, c, spu_fm(x, y)); \
        EACH("fma", a, b, c, spu_fma(x, y, z)); EACH("fms", a, b, c, spu_fms(x, y, z)); EACH("fnms", a, b, c, spu_fnms(x, y, z)); \
        EACH("fa near", a, b, c, spu_fa_near(x, y, 0, &n)); EACH("fs near", a, b, c, spu_fs_near(x, y, 0, &n)); \
        EACH("fm near", a, b, c, spu_fm_near(x, y, 0, &n)); EACH("fma near", a, b, c, spu_fma_near(x, y, z, 0, &n)); \
        EACH("fms near", a, b, c, spu_fms_near(x, y, z, 0, &n)); EACH("fnms near", a, b, c, spu_fnms_near(x, y, z, 0, &n)); \
        EACH("fm near sz", a, b, c, spu_fm_near(x, y, 1, &n)); EACH("fa near sz", a, b, c, spu_fa_near(x, y, 1, &n)); \
    } while (0)

static __attribute__((noinline)) void sums(void)
{
    CASE(0x3DCCCCCDu, 0x3E4CCCCDu, 0u);              /* rounds up to nearest */
    CASE(0x3FC00000u, 0x3F8CCCCDu, 0x33800001u);
    CASE(0x3F800000u, 0xBF800000u, 0x3F800000u);     /* cancels */
    CASE(0x3F800000u, 0x3F800000u, 0xBF800000u);
}
static __attribute__((noinline)) void denormals(void)
{
    CASE(1u, 0u, 0u);
    CASE(1u, 0x3F800000u, 0u);
    CASE(0x007FFFFFu, 0x3F800000u, 0x00000003u);
    CASE(0x3F800000u, 0x3F800000u, 0x80000001u);
    CASE(0x00800000u, 0x3F000000u, 0u);              /* the product becomes one */
}
static __attribute__((noinline)) void zeros(void)
{
    CASE(0x80000000u, 0x80000000u, 0x80000000u);
    CASE(0x80000000u, 0x3F800000u, 0u);
    CASE(0u, 0xBF800000u, 0x80000000u);
    CASE(0x80000000u, 0u, 0x80000000u);
}

int main(void)
{
    u128 probe = all(0x3F800001u ^ hide), one = all(0x3F800000u);
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_RZFZ);
    sums(); denormals(); zeros();
    /* The mode itself: an operation on nothing but constants. */
    same(spu_fa(one, all(0x33FFFFFFu)), all(0x3F800000u), "toward zero", 0, 0, 0);
    spu_near n = spu_near_none();
    same(spu_fa_near(all(1u), all(0u), 0, &n), all(0u), "denormal", 1, 0, 0);
    same(spu_fm(probe, one), probe, "identity", 0, 0, 0);
    if (bad) { fprintf(stderr, "%ld of %ld float cases differ\n", bad, cases); return 1; }
    printf("%ld float cases on known operands match\n", cases);
    return 0;
}
