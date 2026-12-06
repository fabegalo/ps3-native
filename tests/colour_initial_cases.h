/* BSD-3-Clause. Observation order only; no initial-pixel oracle. */
#ifndef PS3_NATIVE_COLOUR_INITIAL_CASES_H
#define PS3_NATIVE_COLOUR_INITIAL_CASES_H
typedef int (*colour_initial_observer)(unsigned seed, unsigned compression, unsigned cleared);
static int colour_initial_cases(colour_initial_observer observe) {
    for (unsigned seed = 0; seed < 2; ++seed)
        for (unsigned compression = 0; compression <= 7; compression += 7)
            for (unsigned cleared = 0; cleared < 2; ++cleared)
                if (!observe(seed, compression, cleared)) return 0;
    return 1;
}
#endif
