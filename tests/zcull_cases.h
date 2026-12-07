/* Own probe sequence. Unknown counter payloads are observations, never oracles. */
#ifndef PS3_NATIVE_ZCULL_CASES_H
#define PS3_NATIVE_ZCULL_CASES_H
#include "zcull_scene.h"
#include <stdio.h>
typedef int (*probe_read_fn)(const char*, uint32_t, uint32_t);
typedef int (*probe_bind_fn)(uint32_t, uint32_t, uint32_t);
typedef int (*probe_unbind_fn)(uint32_t);
static void probe_draw(probe_word_fn emit) {
    emit(0x1808, 8); emit(0x1814, 3u << 24); emit(0x1808, 0);
}
static int probe_snapshot(probe_read_fn read, const char* name, uint32_t expected_zpass) {
    for (uint32_t type = 1; type <= 5; ++type)
        if (!read(name, type, expected_zpass)) return 0;
    return 1;
}
/* Same depth identity, distinct metadata: isolate each candidate, then reverse
 * binding order. UINT32_MAX means observation only, including ZPASS here. */
static int zcull_priority_cases(probe_word_fn emit, probe_read_fn read,
    probe_bind_fn bind, probe_unbind_fn unbind, uint32_t base) {
    static const char* names[4]={"identity_only_0","identity_only_4",
        "identity_0_then_4","identity_4_then_0"};
    emit(0x1D84,3);emit(0x1804,1);emit(0x17CC,1);
    for(unsigned stage=0;stage<4;++stage) {
        for(unsigned index=0;index<8;++index) if(!unbind(index)) return 0;
        if(stage!=1 && stage!=3 && !bind(0,base+0x100000,0)) return 0;
        if(stage!=0 && !bind(4,base+0x100000,0x5000)) return 0;
        if(stage==3 && !bind(0,base+0x100000,0)) return 0;
        for(unsigned view=0;view<2;++view) {
            // Ascension aliases AA0 1280x768 with AA4 640x384. These scaled
            // views retain the 2:1 dimensions and equal sample-storage extent.
            emit(0x208,view?0x4148:0x148);emit(0x20C,512);emit(0x22C,512);
            emit(0x1D8C,0xFFFFFF5A);emit(0x1D94,3);
            for(unsigned draw=0;draw<2;++draw) {
                char name[64];snprintf(name,sizeof name,"%s_aa%u_%s",names[stage],view?4:0,draw?"hidden":"visible");
                emit(0x17C8,1);emit(0x17C8,2);probe_draw(emit);
                if(!probe_snapshot(read,name,UINT32_MAX)) return 0;
            }
        }
    }
    return 1;
}
static int zcull_probe_cases(probe_word_fn emit, probe_read_fn read, probe_bind_fn bind, uint32_t base) {
    emit(0x1D8C, 0xFFFFFF07); emit(0x1D94, 3);
    if (!bind(0, base + 0x100000, 0)) return 0;
    emit(0x1D94, 3);
    emit(0x1D84, 3); emit(0x1804, 1); emit(0x17CC, 1);
    emit(0x17C8, 1); emit(0x17C8, 2);
    if (!probe_snapshot(read, "reset", 0)) return 0;
    probe_draw(emit);
    if (!probe_snapshot(read, "visible", 4096)) return 0;
    emit(0x17C8, 1); probe_draw(emit);
    if (!probe_snapshot(read, "hidden", 0)) return 0;
    emit(0x17C8, 1); emit(0x17C8, 2);
    if (!probe_snapshot(read, "reset_after_geometry", 0)) return 0;
    emit(0x1804, 0); emit(0x1D94, 3); probe_draw(emit);
    if (!probe_snapshot(read, "stats_disabled", 4096)) return 0;
    emit(0x17C8, 1); emit(0x1804, 1); emit(0x1D94, 3); probe_draw(emit);
    emit(0x1804, 0);
    if (!probe_snapshot(read, "enabled_then_disabled", 4096)) return 0;
    emit(0x1804, 1);
    if (!bind(1, base + 0x110000, 4096)) return 0;
    emit(0x214, base + 0x110000); emit(0x1D94, 3); emit(0x17C8, 1); probe_draw(emit);
    if (!probe_snapshot(read, "surface_swap", 4096)) return 0;
    emit(0x214, base + 0x100000); emit(0x17C8, 1); probe_draw(emit);
    if (!probe_snapshot(read, "surface_restore", 0)) return 0;
    static const char* regions[8] = {"region_0","region_1","region_2","region_3",
                                     "region_4","region_5","region_6","region_7"};
    for (uint32_t index = 0; index < 8; ++index) {
        const uint32_t offset = base + 0x100000 + index * 0x10000;
        if (!bind(index, offset, index * 4096)) return 0;
        emit(0x214, offset); emit(0x1D94, 3); emit(0x17C8, 1); probe_draw(emit);
        if (!probe_snapshot(read, regions[index], 4096)) return 0;
    }
    emit(0x17C8, 1); emit(0x17C8, 2);
    return probe_snapshot(read, "final_reset", 0);
}
/* Logical depth results are checked; NV47 tag/counter payloads remain observations. */
static int zcull_partial_cases(probe_word_fn emit, probe_read_fn read, probe_bind_fn bind, uint32_t base) {
    static const uint32_t edges[]={64,32,16,32};
    if(!bind(0,base+0x100000,0) || !bind(1,base+0x110000,0)) return 0;
    emit(0x210,base+0x180000);emit(0x1D84,3);emit(0x1804,1);emit(0x17CC,1);
    for(unsigned stage=0;stage<4;++stage) {
        const uint32_t edge=edges[stage];char name[64];
        emit(0x214,base+(stage&1?0x110000:0x100000));
        emit(0x8C0,edge<<16);emit(0x8C4,edge<<16);
        emit(0x1D8C,0xFFFFFF00|(stage&1?0x6B:0x5A));emit(0x1D94,3);
        for(unsigned draw=0;draw<2;++draw) {
            emit(0x17C8,1);probe_draw(emit);
            snprintf(name,sizeof name,"partial_alias_%u_%s",stage,draw?"hidden":"visible");
            if(!probe_snapshot(read,name,draw?0:edge*edge)) return 0;
        }
    }
    return 1;
}
#endif
