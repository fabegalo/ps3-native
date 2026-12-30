#include "spu_helpers.h"

#if SPU_X86 || !defined(SPU_SCALAR_INT)
#error "The scalar SPU contract must exercise the integer fallback"
#endif

int main(void) {
    u128 a = spu_zero(), b = spu_zero();
    a._u32[0] = 0xffffffffu;
    b._u32[0] = 0x01020304u;
    b._u32[3] = 0xffffffffu;
    const u128 sums = spu_sumb(a, b);
    if (sums._u32[0] != 0x000a03fcu || sums._u32[1] || sums._u32[2] ||
        sums._u32[3] != 0x03fc0000u || spu_orx(sums)._u32[0] != 0x03fe03fcu)
        return 1;
    for (unsigned bits = 0; bits < 65536; ++bits) {
        a._u32[0] = bits;
        if (spu_gb(spu_fsm(a))._u32[0] != (bits & 15) ||
            spu_gbh(spu_fsmh(a))._u32[0] != (bits & 255) ||
            spu_gbb(spu_fsmb(a))._u32[0] != bits)
            return 2;
    }
    return 0;
}
