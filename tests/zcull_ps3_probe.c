/* BSD-3-Clause. Standalone PSL1GHT probe; no game/firmware/SDK-derived code.
 * Build only with the user's existing open PSL1GHT installation.
 * --zcull-priority captures isolated/dual AA0/AA4 bindings at one depth
 * address in both orders. It assigns no golden counter values or priority.
 * --colour-initial records NV3089 local-to-main pixels for CPU zero/pattern
 * seeds with compression 0/7; only the subsequent GPU-clear control has an oracle.
 * The host protocol test validates the sequence, not NV47 behavior. */
/* --zcull-partial uses the shared 64/32/16/32 scissor sequence. Compare its
 * JSONL with compare_zcull_probe.py --partial-alias; missing hardware is not a pass. */
#include <rsx/rsx.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "zcull_cases.h"
#include "colour_initial_cases.h"

static gcmContextData* context;
static volatile unsigned char* local;
static uint32_t base_offset, serial;
static volatile unsigned char* colour_copy;
static uint32_t colour_copy_offset;
static void emit(uint32_t method, uint32_t value) {
    if (context->current + 2 > context->end) {
        fprintf(stderr, "probe command capacity exceeded\n"); exit(2);
    }
    *context->current++ = (1u << 18) | method;
    *context->current++ = value;
}
static void store(uint32_t offset, uint32_t value) {
    if (offset < base_offset || (uint64_t)offset + 4 > (uint64_t)base_offset + 0x200000) exit(2);
    volatile unsigned char* p = local + offset - base_offset;
    for (unsigned i = 0; i < 4; ++i) p[i] = (unsigned char)(value >> (24 - 8 * i));
}
static int complete(void) {
    volatile uint32_t* label = gcmGetLabelAddress(64);
    const uint32_t expected = ++serial;
    *label = 0;
    __sync_synchronize();
    rsxSetWriteBackendLabel(context, 64, expected);
    rsxFlushBuffer(context);
    for (unsigned tries = 0; tries < 5000; ++tries) {
        __sync_synchronize();
        if (*label == expected) return 1;
        usleep(1000);
    }
    fprintf(stderr, "probe timeout; no result inferred\n"); return 0;
}
static int bind_region(uint32_t index, uint32_t offset, uint32_t start) {
    if (!complete()) return 0;
    const int result = gcmBindZcull(index, offset, 64, 64, start, GCM_ZCULL_Z24S8,
        0, GCM_ZCULL_LESS, GCM_ZCULL_LONES, GCM_SCULL_SFUNC_GREATER, 128, 255);
    if (result) { fprintf(stderr, "probe bind failed: %d\n", result); return 0; }
    return 1;
}
static int read_report(const char* name, uint32_t type, uint32_t expected) {
    /* Index 100 gives the exact GET_REPORT offset 0x640 used by God of War. */
    rsxSetReport(context, type, 100);
    if (!complete()) return 0;
    volatile gcmReportData* report = gcmGetReportDataAddress(100);
    if (!report) return 0;
    __sync_synchronize();
    const uint64_t timer = report->timer;
    const uint32_t value = report->value, padding = report->zero;
    char oracle[16];
    if(expected==UINT32_MAX) strcpy(oracle,"null");else snprintf(oracle,sizeof oracle,"%u",expected);
    printf("{\"backend\":\"ps3\",\"case\":\"%s\",\"type\":%u,\"available\":true,"
           "\"timestamp\":\"%016llx\",\"value\":\"%08x\",\"padding\":\"%08x\",\"zpass_expected\":%s}\n",
           name, type, (unsigned long long)timer, value, padding, oracle);
    fflush(stdout);
    /* A transport failure invalidates the probe; unknown types have no golden value. */
    return padding == 0 && (type != 1 || expected==UINT32_MAX || value == expected);
}
static int priority_bind(uint32_t index,uint32_t offset,uint32_t start) {
    if(!complete()) return 0;
    const int status=gcmBindZcull(index,offset,index==4?64:128,index==4?64:128,start,GCM_ZCULL_Z24S8,
        index==4?4:0,GCM_ZCULL_LESS,GCM_ZCULL_LONES,GCM_SCULL_SFUNC_GREATER,128,255);
    if(status) fprintf(stderr,"priority probe bind failed: %d\n",status);
    return status==0;
}
static int priority_unbind(uint32_t index) {
    if(!complete()) return 0;
    const int status=gcmUnbindZcull(index);
    if(status) fprintf(stderr,"priority probe unbind failed: %d\n",status);
    return status==0;
}
static int priority_probe(void) {
    zcull_probe_scene(emit,store,base_offset);emit(0x1A8,0x66626660);
    puts("{\"probe\":\"ps3-native-zcull-identity-v1\",\"backend\":\"ps3\",\"widths\":[128,64],\"heights\":[128,64],\"aa_formats\":[0,4],\"stencil_ref\":128,\"cull_starts\":[0,20480],\"regions\":[0,4],\"same_depth_offset\":true}");
    if(!zcull_priority_cases(emit,read_report,priority_bind,priority_unbind,base_offset)) return 0;
    puts("{\"probe_complete\":true,\"region_priority_verified\":false}");return 1;
}
static int tile_capture(unsigned kind, const char* name, uint32_t mode, uint32_t aa, uint32_t offset) {
    if (offset > 0x200000 - 0x10000) return 0;
    if (!complete()) return 0;
    volatile unsigned char* depth = local + offset;
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < 0x10000; ++i) hash = (hash ^ depth[i]) * 16777619u;
    printf("{\"probe\":\"ps3-native-tile%u-v1\",\"backend\":\"ps3\",\"case\":\"%s\","
           "\"comp\":%u,\"aa\":%u,\"pitch\":512,\"width\":64,\"height\":64,\"bytes\":65536,"
           "\"fnv1a32\":\"%08x\",\"first_4096_bytes\":\"", kind, name, mode, aa, hash);
    for (unsigned i = 0; i < 4096; ++i) printf("%02x", depth[i]);
    puts("\"}"); fflush(stdout); return 1;
}
static int tile_depth_probe(unsigned compression) {
    // Observe the same depth/stencil operations with compression off and mode 9/10.
    // Raw CPU bytes are evidence; no NV40 layout is assumed to be an NV47 oracle.
    for (unsigned mode = 0; mode <= compression; mode += compression) {
        if (!complete()) return 0;
        for (unsigned i = 0; i < 0x10000; ++i) local[0x100000 + i] = (unsigned char)(i * 37u + 19u);
        __sync_synchronize();
        if (gcmSetTileInfo(2, 0, base_offset + 0x100000, 0x10000, 512, mode, 0, 0) || gcmBindTile(2)) return 0;
        zcull_probe_scene(emit, store, base_offset);
        emit(0x22C, 512); emit(0x1D8C, 0xF123455A); emit(0x1D94, 3);
        if (!tile_capture(compression, "clear", mode, 0, 0x100000)) return 0;
        probe_draw(emit);
        if (!tile_capture(compression, "draw", mode, 0, 0x100000) || gcmUnbindTile(2)) return 0;
    }
    puts("{\"probe_complete\":true,\"compression_semantics_verified\":false}");
    return 1;
}
static int tile7_probe(void) {
    // Observe C32_2X1 without treating the RPCS3 linear path as a hardware oracle.
    for (unsigned aa = 0; aa <= 3; aa += 3) for (unsigned mode = 0; mode <= 7; mode += 7) {
        if (!complete()) return 0;
        for (unsigned i = 0; i < 0x10000; ++i) local[i] = (unsigned char)(i * 37u + 19u);
        __sync_synchronize();
        if (gcmSetTileInfo(2, 0, base_offset, 0x10000, 512, mode, 0, 0) || gcmBindTile(2)) return 0;
        if (!tile_capture(7, "seed", mode, aa, 0)) return 0;
        zcull_probe_scene(emit, store, base_offset);
        emit(0x208, 0x148 | (aa << 12)); emit(0x20C, 512); emit(0x22C, 512);
        rsxSetAntialiasingControl(context, aa != 0, 0, 0, 0xFFFF);
        emit(0x1D90, 0x12345678); emit(0x1D8C, 0xFFFFFF5A); emit(0x1D94, 0xF3);
        if (!tile_capture(7, "clear", mode, aa, 0)) return 0;
        probe_draw(emit);
        if (!tile_capture(7, "draw", mode, aa, 0) || gcmUnbindTile(2)) return 0;
    }
    puts("{\"probe_complete\":true,\"compression_semantics_verified\":false}");
    return 1;
}
static uint32_t load_local_word(uint32_t offset) {
    if (offset > 0x200000 - 4) exit(2);
    volatile const unsigned char* p = local + offset;
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static int colour_initial_observe(unsigned seed, unsigned compression, unsigned cleared) {
    if (!complete()) return 0;
    if (!cleared) {
        for (unsigned i = 0; i < 0x10000; ++i) local[i] = seed ? (unsigned char)(i * 37u + 19u) : 0;
        __sync_synchronize();
        if (gcmSetTileInfo(2, 0, base_offset, 0x10000, 512, compression, 0, 0) || gcmBindTile(2)) return 0;
    } else {
        zcull_probe_scene(emit, store, base_offset);
        emit(0x20C, 512); emit(0x1D90, 0x12345678); emit(0x1D94, 0xF0);
    }
    for (unsigned i = 0; i < 64 * 320; ++i) colour_copy[i] = 0xA5;
    __sync_synchronize();
    rsxSetTransferImage(context, GCM_TRANSFER_LOCAL_TO_MAIN, colour_copy_offset, 320, 0, 0,
        base_offset, 512, 0, 0, 64, 64, 4);
    rsxSetWaitForIdle(context);
    if (!complete()) return 0;
    __sync_synchronize();
    uint32_t hash = 2166136261u;
    for (unsigned y = 0; y < 64; ++y) {
        for (unsigned x = 0; x < 320; ++x) {
            const unsigned char value = colour_copy[y * 320 + x];
            if (x >= 256 && value != 0xA5) { fputs("colour copy changed padding\n", stderr); return 0; }
            if (x < 256) {
                if (cleared && value != (unsigned char)(0x12345678u >> (24 - 8 * (x & 3)))) {
                    fputs("colour copy failed the GPU-clear control\n", stderr); return 0;
                }
                hash = (hash ^ value) * 16777619u;
            }
        }
    }
    printf("{\"probe\":\"ps3-native-colour-initial-v1\",\"backend\":\"ps3\",\"seed\":%u,\"comp\":%u,"
        "\"cleared\":%u,\"width\":64,\"height\":64,\"source_pitch\":512,\"destination_pitch\":320,"
        "\"fnv1a32\":\"%08x\",\"argb_bytes\":\"", seed, compression, cleared, hash);
    for (unsigned y = 0; y < 64; ++y) for (unsigned x = 0; x < 256; ++x) printf("%02x", colour_copy[y * 320 + x]);
    puts("\"}"); fflush(stdout);
    return !cleared || gcmUnbindTile(2) == 0;
}
static int colour_initial_probe(void* io) {
    colour_copy = (volatile unsigned char*)io + 0x80000;
    if (rsxAddressToOffset((const void*)colour_copy, &colour_copy_offset) || !colour_initial_cases(colour_initial_observe)) return 0;
    puts("{\"probe_complete\":true,\"initial_colour_semantics_verified\":false}");
    return 1;
}
static int aa2_probe(void) {
    /* Sweep an edge through one pixel in 1/16-pixel steps, on both axes.
     * Observe both raw colour/depth sample words; infer no sample positions.
     * No compression is bound, so a compressed-memory decoder is unnecessary. */
    for (unsigned axis = 0; axis < 2; ++axis) for (unsigned step = 0; step <= 16; ++step) {
        if (!complete()) return 0;
        zcull_probe_scene(emit, store, base_offset);
        emit(0x208, 0x3148); emit(0x20C, 512); emit(0x22C, 512);
        rsxSetAntialiasingControl(context, 1, 0, 0, 0xFFFF);
        /* The 64-pixel viewport maps NDC [-1,1] to [0,64]. */
        const float edge = (axis ? -1.0f : 1.0f) * (float)step / 512.0f;
        uint32_t bits; memcpy(&bits, &edge, 4);
        store(base_offset + 0x20000 + (axis ? 2 : 1) * 32 + axis * 4, bits);
        store(base_offset + 0x20000 + (axis ? 3 : 2) * 32 + axis * 4, bits);
        __sync_synchronize(); emit(0x1714, 0); /* INVALIDATE_VERTEX_CACHE_FILE */
        emit(0x1D90, 0xFF000000); emit(0x1D8C, 0xFFFFFF5A); emit(0x1D94, 0xF3);
        probe_draw(emit);
        if (!complete()) return 0;
        const uint32_t at = 32 * 512 + 32 * 8;
        printf("{\"probe\":\"ps3-native-aa2-edge-v1\",\"backend\":\"ps3\",\"aa\":3,"
               "\"samples\":2,\"pitch\":512,\"axis\":%u,\"step_16ths\":%u,\"pixel\":[32,32],"
               "\"colour_words\":[\"%08x\",\"%08x\"],\"depth_stencil_words\":[\"%08x\",\"%08x\"]}\n",
               axis, step, load_local_word(at), load_local_word(at + 4),
               load_local_word(0x100000 + at), load_local_word(0x100000 + at + 4));
        fflush(stdout);
    }
    puts("{\"probe_complete\":true,\"sample_positions_verified\":false}");
    return 1;
}
static int overlap_probe(void) {
    zcull_probe_scene(emit,store,base_offset);
    emit(0x1A8,0x66626660);
    if(!bind_region(0,base_offset+0x100000,0) || !bind_region(1,base_offset+0x110000,0)) return 0;
    emit(0x1D84,3);emit(0x1804,1);emit(0x17CC,1);
    for(unsigned stage=0;stage<4;++stage) {
        const unsigned n=stage&1;
        emit(0x214,base_offset+(n?0x110000:0x100000));
        emit(0x1D8C,0xFFFFFF00|(n?0x6B:0x5A));emit(0x1D94,3);
        emit(0x17C8,1);probe_draw(emit);
        if(!read_report("overlap_full_clear_visible",1,4096)) return 0;
        emit(0x17C8,1);probe_draw(emit);
        if(!read_report("overlap_full_clear_hidden",1,0)) return 0;
        if(stage) printf("{\"probe\":\"ps3-native-zcull-overlap-v1\",\"backend\":\"ps3\","
            "\"stage\":%u,\"other_depth_stencil_word\":\"%08x\"}\n",stage,
            load_local_word((n?0x100000:0x110000)+32*256+32*4));
    }
    puts("{\"probe_complete\":true,\"stale_cull_history_restore_verified\":false}");
    return 1;
}
static int partial_probe(void) {
    zcull_probe_scene(emit,store,base_offset);emit(0x1A8,0x66626660);
    puts("{\"probe\":\"ps3-native-zcull-partial-v1\",\"backend\":\"ps3\",\"surface\":[64,64],\"scissors\":[64,32,16,32]}");
    if(!zcull_partial_cases(emit,read_report,bind_region,base_offset)) return 0;
    puts("{\"probe_complete\":true,\"counter_semantics_verified\":false}");return 1;
}
int main(int argc, char** argv) {
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--tile9") && strcmp(argv[1], "--tile10") && strcmp(argv[1], "--tile7") && strcmp(argv[1], "--colour-initial") && strcmp(argv[1], "--aa2") && strcmp(argv[1], "--zcull-overlap") && strcmp(argv[1], "--zcull-priority") && strcmp(argv[1], "--zcull-partial"))) return 1;
    void* io = memalign(0x100000, 0x100000);
    if (!io || rsxInit(&context, 0x10000, 0x100000, io)) return 1;
    local = rsxMemalign(0x10000, 0x200000);
    if (!local || rsxAddressToOffset((const void*)local, &base_offset)) return 1;
    if (argc == 2 && !strcmp(argv[1], "--colour-initial")) return colour_initial_probe(io) ? 0 : 2;
    if (argc == 2 && !strcmp(argv[1], "--aa2")) return aa2_probe() ? 0 : 2;
    if (argc == 2 && !strcmp(argv[1], "--zcull-overlap")) return overlap_probe() ? 0 : 2;
    if (argc == 2 && !strcmp(argv[1], "--zcull-partial")) return partial_probe() ? 0 : 2;
    if (argc == 2 && !strcmp(argv[1], "--zcull-priority")) return priority_probe() ? 0 : 2;
    if (argc == 2) return (!strcmp(argv[1], "--tile7") ? tile7_probe() : tile_depth_probe(!strcmp(argv[1],"--tile10")?10:9)) ? 0 : 2;
    printf("{\"probe\":\"ps3-native-zcull-v1\",\"backend\":\"ps3\",\"local_base\":%u,"
           "\"width\":64,\"height\":64,\"samples\":1}\n", base_offset);
    zcull_probe_scene(emit, store, base_offset);
    __sync_synchronize();
    emit(0x1A8, 0x66626660);
    if (!zcull_probe_cases(emit, read_report, bind_region, base_offset)) return 2;
    printf("{\"probe_complete\":true,\"counter_semantics_verified\":false}\n");
    return 0;
}
