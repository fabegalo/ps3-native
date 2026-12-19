#include "spu_channel_word.h"
#include "spu_recomp.h"

// On Windows ARM64, C returns u128 in registers but C++ passes a hidden
// result pointer because u128 has constructors. Extract the channel word
// on the same side of the ABI as the generated SPU code.
uint32_t spu_channel_word(spu_context* ctx, uint32_t channel)
{
    return spu_rdch(ctx, channel)._u32[0];
}
