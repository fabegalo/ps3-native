/* Own calibration sequence; sample positions and physical-word order are observations. */
#ifndef PS3_NATIVE_AA_PROBE_CASES_H
#define PS3_NATIVE_AA_PROBE_CASES_H
#include "zcull_cases.h"

typedef int (*aa_probe_observe_fn)(unsigned, unsigned, unsigned);
static int aa_probe_cases(probe_word_fn emit,probe_word_fn store,aa_probe_observe_fn observe,
    unsigned samples,uint32_t base)
{
    if(samples!=2 && samples!=4) return 0;
    for(unsigned axis=0;axis<2;++axis) for(unsigned step=0;step<=16;++step) {
        zcull_probe_scene(emit,store,base);
        emit(0x208,samples==2?0x3148:0x4148);emit(0x20C,512);emit(0x22C,512);
        emit(0x1D7C,0xFFFF0001);
        const float edge=(axis?-1.0f:1.0f)*(float)step/512.0f;
        uint32_t bits;memcpy(&bits,&edge,4);
        store(base+0x20000+(axis?2:1)*32+axis*4,bits);
        store(base+0x20000+(axis?3:2)*32+axis*4,bits);
        emit(0x1714,0);emit(0x1D90,0xFF000000);emit(0x1D8C,0xFFFFFF5A);emit(0x1D94,0xF3);
        probe_draw(emit);
        if(!observe(axis,step,samples)) return 0;
    }
    return 1;
}
#endif
