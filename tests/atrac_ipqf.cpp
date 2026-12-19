#include <cmath>
#include <cstdio>
#include "atrac3plus.h"

int main()
{
    FFTContext transform{};
    if (ff_mdct_init(&transform, 5, 1, 32.0 / 32768.0) < 0) return 1;
    float input[ATRAC3P_FRAME_SAMPLES]{}, first[ATRAC3P_FRAME_SAMPLES], delayed[ATRAC3P_FRAME_SAMPLES];
    Atrac3pIPQFChannelCtx history{};
    input[0] = 1.0f;
    ff_atrac3p_ipqf(&transform, &history, input, first);

    // A one-sample delay in a subband must shift the PCM by one full bank.
    history = {};
    input[0] = 0.0f;
    input[1] = 1.0f;
    ff_atrac3p_ipqf(&transform, &history, input, delayed);
    ff_mdct_end(&transform);

    bool signal = false;
    for (int i = 0; i < ATRAC3P_FRAME_SAMPLES; ++i) {
        const float expected = i < ATRAC3P_SUBBANDS ? 0.0f : first[i - ATRAC3P_SUBBANDS];
        if (!std::isfinite(first[i]) || delayed[i] != expected) {
            std::fprintf(stderr, "ATRAC3+ filter delay mismatch at PCM sample %d\n", i);
            return 2;
        }
        signal |= delayed[i] != 0.0f;
    }
    return signal ? 0 : 3;
}
