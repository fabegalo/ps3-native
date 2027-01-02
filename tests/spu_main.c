#include "spu_recomp.h"
#include "spu_helpers.h"
#include "spu_overlay_residency.h"
#include "spu_coherency.h"
#include "spu_workload.h"
#include "spu_interp.h"
#include "spu_bytes.h"
#include "reloc/bytes.h"
#include "merge/bytes.h"
#include "variants/meta.h"
#include "stores/bytes.h"
#include "vm.h"
#include "win32_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint8_t* vm_base;
/* Full loader supplies the PPU ownership hooks, even in this SPU-only fixture. */
static spu_context ctx;
extern uint64_t ppu_timebase_now(void);
extern void spu_begin_image(int);
extern void spu_register_function(uint32_t, void (*)(spu_context*));
extern void spu_overlay_note_get(spu_context*, uint32_t, const uint8_t*, uint32_t);
extern int spu_run_with_halt(void (*)(spu_context*), spu_context*);
extern void own_reloc_spu_recomp_register(void);
extern void own_reloc_spu_func_00010000(spu_context*);
extern void own_reloc_spu_func_00010020(spu_context*);
extern void own_plain_spu_recomp_register(void);
extern void own_joined_spu_recomp_register(void);
extern void own_joined_spu_func_00010000(spu_context*);
static int continued_after_stop;
extern void own_store_grouped_spu_func_00010000(spu_context*);
extern void own_store_observed_spu_func_00010000(spu_context*);
extern void own_store_grouped_spu_func_00010100(spu_context*);
extern void own_store_observed_spu_func_00010100(spu_context*);
extern void own_store_grouped_spu_func_00010200(spu_context*);
extern void own_store_grouped_spu_func_00010300(spu_context*);
extern void own_store_observed_spu_func_00010300(spu_context*);
static spu_context poll_context;
static DWORD WINAPI poll_ls_reader(LPVOID unused)
{
    (void)unused;
    spu_run_with_halt(own_store_grouped_spu_func_00010200,&poll_context);
    return 0;
}
static int store_poll(void)
{
    const spu_overlay_code_segment code={0x10200,16,own_store_bytes+0x200};
    if(!spu_overlay_register_verified_reloc(0xF0000,0x10200,16,152,&code,1)) return 101;
    spu_begin_image(152);spu_register_function(0x10200,own_store_grouped_spu_func_00010200);spu_begin_image(0);
    spu_context_init(&poll_context,110);poll_context.image_id=152;
    memcpy(poll_context.ls+0x10200,code.bytes,16);
    spu_overlay_note_get(&poll_context,0xF0000,poll_context.ls+0x10200,16);
    if(!spu_lifted_lookup(&poll_context,0x10200)) return 102;
    /* Images are told apart by the whole of their numbers, also by a remembered dispatch. */
    static spu_context numbered;
    void (*const entries[2])(spu_context*)={own_store_grouped_spu_func_00010200,own_store_grouped_spu_func_00010300};
    for(int i=0;i<2;++i) {
        spu_begin_image(0x11000098+i*0x11000000);spu_register_function(0x10200,entries[i]);spu_begin_image(0);
    }
    spu_context_init(&numbered,111);
    for(int i=0;i<6;++i) {
        numbered.image_id=0x11000098+(i&1)*0x11000000;
        if(spu_lifted_lookup(&numbered,0x10200)!=entries[i&1] || !numbered.dcache_id) return 107;
    }
    spu_code_enter(&poll_context,&code,0);
    spu_ls_write32(&poll_context,0x20010,UINT32_MAX);
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    poll_context.pc=0x10200;poll_context.status=SPU_STATUS_RUNNING;
    HANDLE reader=CreateThread(NULL,0,poll_ls_reader,NULL,0,NULL);
    if(!reader) return 103;
    Sleep(20);
    // Synthetic external LS producer; code bytes and dispatch metadata stay untouched.
    ((volatile uint8_t*)poll_context.ls)[0x20003]=1;
    const DWORD result=WaitForSingleObject(reader,1000);
    CloseHandle(reader);
    if(result!=WAIT_OBJECT_0) {fputs("SPU LS poll ignored an asynchronous data update\n",stderr);return 104;}
    if(poll_context.status!=SPU_STATUS_STOPPED_BY_STOP || poll_context.gpr[6]._u32[0]!=1 ||
       spu_ls_read32(&poll_context,0x20010)!=1) return 105;
    puts("SPU managed-LS poll observed an asynchronous data update");return 0;
}
static int store_blocks(int attack,int loop)
{
    static spu_context grouped, observed;
    static uint8_t external[2][SPU_LS_SIZE];
    static uint8_t expected[0x8080];
    memcpy(expected,own_store_bytes,sizeof own_store_bytes);
    for(unsigned i=0;i<128;++i)expected[0x8000+i]=(uint8_t)(i*17+19);
    const spu_overlay_code_segment parts[]={{0x10000,sizeof expected,expected}};
    if(!spu_overlay_register_verified_reloc(0xE0000,0x10000,sizeof expected,151,parts,1)) return 91;
    spu_begin_image(151);spu_register_function(0x10000,own_store_grouped_spu_func_00010000);spu_begin_image(0);
    spu_begin_image(151);spu_register_function(0x10100,own_store_grouped_spu_func_00010100);spu_begin_image(0);
    spu_begin_image(151);spu_register_function(0x10300,own_store_grouped_spu_func_00010300);spu_begin_image(0);
    for(unsigned mode=0;mode<8u;++mode) {
        spu_context* contexts[]={&grouped,&observed};
        for(unsigned i=0;i<2;++i) {
            spu_context* c=contexts[i];spu_context_init(c,i+100);c->image_id=151;
            if(mode==2) {memset(external[i],0,sizeof external[i]);c->ls=external[i];}
            if(mode==7) c->ls=(uint8_t*)c;
            memcpy(c->ls+0x10000,expected,sizeof expected);
            spu_overlay_note_get(c,0xE0000,c->ls+0x10000,sizeof expected);
            const uint32_t entry=loop==2?0x10300:loop?0x10100:0x10000;
            if(!spu_lifted_lookup(c,entry)) return 94;
            const spu_overlay_code_segment active={entry,loop==2?28:loop?OWN_STORE_LOOP_SIZE:OWN_STORE_ENTRY_SIZE,
                                                  own_store_bytes+(loop==2?0x300:loop?0x100:0)};
            spu_code_enter(c,&active,0);spu_ls_write32(c,0x20000,0);
            for(unsigned r=0;r<128;++r)c->gpr[r]=spu_splat_u32(r*13+5);
            c->gpr[3]=spu_splat_u32(attack?0xFFF0:mode==1?SPU_LS_SIZE-64:mode==4?0x20000:mode==7?0x60:0x18000);
            if(loop) {
                for(unsigned b=0;b<256;++b)c->ls[0x20000+b]=(uint8_t)(b*13+5);
                c->gpr[3]=spu_splat_u32(0x20000);
                c->gpr[4]=spu_splat_u32(attack?0x100F0:mode==1?SPU_LS_SIZE-64:
                                       mode==4?0x21000:mode==6?0x20010:mode==7?0x60:0x18000);
                c->gpr[5]=spu_splat_u32(8);
                if(loop==2) {
                    c->gpr[12]=c->gpr[3];c->gpr[82]=attack?spu_splat_u32(0x102F0):c->gpr[4];
                    c->gpr[3]=spu_splat_u32(0);c->gpr[15]=spu_splat_u32(128);
                    for(unsigned lane=1;lane<4;++lane) {
                        c->gpr[3]._u32[lane]=UINT32_MAX-lane;
                        c->gpr[15]._u32[lane]=lane*37;
                    }
                }
            }
            if(mode==3) g_spu_ls_wdiag=1;
            if(mode==5) { /* reclaimed code whose store count wraps, then the residency */
                spu_ls_write32(c,0x18000,0);
                c->dcache_rewrites=UINT32_MAX-3;c->dcache_residency=UINT32_MAX;
            }
            if(loop==2 && mode==4) {
                u128 last=spu_zero();
                if(!spu_ls_copy128_range(c,0x22000,0x20000,128,&last) ||
                   memcmp(c->ls+0x22000,c->ls+0x20000,128) ||
                   memcmp(&last,&(u128){. _u32={spu_ls_read32(c,0x20070),spu_ls_read32(c,0x20074),
                                               spu_ls_read32(c,0x20078),spu_ls_read32(c,0x2007c)}},16)) return 112;
                const u128 before=last;
                const uint32_t invalid[][3]={{0x22000,0x20000,0},{0x22001,0x20000,16},
                    {0x22000,0x20001,16},{0x22000,0x3FFF0,32},{0x3FFF0,0x20000,32},
                    {0x10300,0x20000,16}};
                for(unsigned n=0;n<sizeof invalid/sizeof invalid[0];++n)
                    if(spu_ls_copy128_range(c,invalid[n][0],invalid[n][1],invalid[n][2],&last) ||
                       memcmp(&last,&before,16) || memcmp(c->ls+0x22000,c->ls+0x20000,128)) return 113;
                g_spu_ls_rdiag=1;
                if(spu_ls_copy128_range(c,0x22000,0x20000,128,&last)) return 114;
                g_spu_ls_rdiag=0;
            }
            c->pc=entry;c->status=SPU_STATUS_RUNNING;
            void (*run)(spu_context*)=loop==2?
                (i?own_store_observed_spu_func_00010300:own_store_grouped_spu_func_00010300):loop?
                (i?own_store_observed_spu_func_00010100:own_store_grouped_spu_func_00010100):
                (i?own_store_observed_spu_func_00010000:own_store_grouped_spu_func_00010000);
            spu_run_with_halt(run,c);
            if(c->status!=SPU_STATUS_STOPPED_BY_STOP || c->stop_code!=0x102) return 92;
            if(loop) {
                const uint32_t destination=mode==1?SPU_LS_SIZE-64:mode==4?0x21000:mode==6?0x20010:mode==7?0x60:0x18000;
                if(loop!=2)for(unsigned word=0;word<4;++word)
                    if(c->gpr[3]._u32[word]!=0x20080 || c->gpr[4]._u32[word]!=destination+128 ||
                       c->gpr[5]._u32[word]) return 96;
                if(loop==2 && (c->gpr[3]._u32[0]!=128 || c->gpr[4]._u32[0] || c->gpr[53]._u32[0])) return 111;
                for(unsigned b=0;mode!=7 && b<128;++b)
                    if(c->ls[(destination+b)&SPU_LS_MASK]!=(uint8_t)((mode==6?(b&15):b)*13+5)) return 97;
            }
        }
        if(memcmp(grouped.gpr,observed.gpr,sizeof grouped.gpr) ||
           memcmp(grouped.ls,observed.ls,SPU_LS_SIZE) ||
           grouped.dcache_rewrites!=observed.dcache_rewrites ||
           grouped.dcache_residency!=observed.dcache_residency) return 93;
        if(mode==5 && (grouped.dcache_id || observed.dcache_id)) return 95;
    }
    puts("Grouped SPU stores match observed AOT: registers, LS wrap, external LS, inactive code and diagnostics");
    return 0;
}
static void terminal_leaf(spu_context* context) {
    context->stop_code = 0x102;
    spu_stop(context);
    continued_after_stop = 1;
}
static void terminal_outer(spu_context* context) {
    terminal_leaf(context);
    continued_after_stop = 2;
}
static int verified_copy(const char* mode)
{
    const uint32_t canon=0x10000, source=0xD0000, donor=0x18000, span=0x60;
    const uint32_t copy=!strcmp(mode,"copy_bounds")?0x3FFF0:0x35000;
    const spu_overlay_code_segment parts[]={
        {canon,0x14,own_reloc_bytes},{canon+0x20,0x10,own_reloc_bytes+0x20}};
    if(!spu_overlay_register_verified_reloc(source,canon,span,160,parts,2)) return 120;
    spu_begin_image(160);own_reloc_spu_recomp_register();spu_begin_image(0);
    spu_context_init(&ctx,0);ctx.image_id=123;
    memcpy(ctx.ls+donor,own_reloc_bytes,sizeof own_reloc_bytes);
    spu_overlay_note_get(&ctx,source,ctx.ls+donor,sizeof own_reloc_bytes);
    if(!strcmp(mode,"copy_no_donor")) memset(ctx.resident_code,0,sizeof ctx.resident_code);
    memcpy(ctx.ls+copy,ctx.ls+donor,span<SPU_LS_SIZE-copy?span:SPU_LS_SIZE-copy);
    if(!strcmp(mode,"copy_code")) ctx.ls[copy+0x24]^=1;
    if(!strcmp(mode,"copy_data")) ctx.ls[copy+0x43]=49;
    if(!strcmp(mode,"copy_donor_code")) ctx.ls[donor+0x24]^=1;
    if(!strcmp(mode,"copy_partial")) memset(ctx.ls+copy+0x20,0,span-0x20);
    if(!strcmp(mode,"copy_ambiguous")) {
        if(!spu_overlay_register_verified_reloc(source+0x1000,canon,span,161,parts,2)) return 121;
        spu_begin_image(161);own_reloc_spu_recomp_register();spu_begin_image(0);
        memcpy(ctx.ls+0x20000,ctx.ls+donor,span);
        spu_overlay_note_get(&ctx,source+0x1000,ctx.ls+0x20000,span);
    }
    if(!strcmp(mode,"copy_overlap")) {
        const spu_overlay_code_segment other={copy+0x20,0x10,own_reloc_bytes+0x20};
        if(!spu_overlay_register_verified_region(source+0x2000,copy+0x20,0x10,162,&other,1)) return 127;
        spu_overlay_note_get(&ctx,source+0x2000,ctx.ls+copy+0x20,0x10);
    }
    if(strcmp(mode,"copy") && strcmp(mode,"copy_data")) {
        if(spu_lifted_lookup(&ctx,copy)) return 122;
        puts("Unproven SPU LS copy rejected");return 0;
    }
    if(spu_lifted_lookup(&ctx,copy)!=own_reloc_spu_func_00010000 ||
       ctx.reloc_delta!=(int32_t)copy-(int32_t)canon) return 123;
    ctx.reloc_delta=7;
    if(spu_lifted_lookup(&ctx,copy)!=own_reloc_spu_func_00010000 ||
       ctx.reloc_delta!=(int32_t)copy-(int32_t)canon || spu_lifted_lookup(&ctx,copy+4)) return 124;
    ctx.pc=copy;ctx.status=SPU_STATUS_RUNNING;
    spu_run_with_halt(spu_indirect_branch,&ctx);
    if(ctx.status!=SPU_STATUS_STOPPED_BY_STOP ||
       spu_ls_read32(&ctx,copy+0x50)!=(!strcmp(mode,"copy_data")?51u:43u) ||
       spu_ls_read32(&ctx,donor+0x40)!=41) return 125;
    spu_code_enter(&ctx,&parts[0],(int32_t)copy-(int32_t)canon);
    spu_ls_write32(&ctx,copy+0x20,0);
    if(spu_lifted_lookup(&ctx,copy+0x20) ||
       spu_lifted_lookup(&ctx,donor)!=own_reloc_spu_func_00010000) return 126;
    puts("Verified SPU LS copy executes original AOT and rejects later code changes");return 0;
}
static void whole_entry(spu_context* c) { (void)c; }
static int whole_proved(uint32_t image, unsigned index) {
    return ctx.code_proved[image + index / 8] >> (index & 7) & 1;
}
/* A streamed program compared whole proves every segment it holds at once, also after it is
 * loaded again, until this thread or another one writes over its code. */
static int whole_program(const char* mode)
{
    enum { base = 0x12000, size = 0x80, source = 0xA0000, other_base = 0x14000 };
    static uint8_t bytes[size], changed[size];
    for (unsigned i = 0; i < size; ++i) changed[i] = bytes[i] = (uint8_t)(i * 7 + 1);
    changed[0x44] ^= 1;
    /* Two adjacent parts and a gap: a lifted segment may span the first two, none of the gap. */
    const spu_overlay_code_segment parts[] = {{base, 0x20, bytes}, {base + 0x20, 0x30, bytes + 0x20}, {base + 0x60, 0x20, bytes + 0x60}};
    const spu_overlay_code_segment listed[] = {{base, 8, bytes}, {base + 0x18, 0x10, bytes + 0x18},
        {base + 0x40, 0x10, bytes + 0x40}, {base + 0x58, 0x10, bytes + 0x58}, {base + 0x70, 0x10, bytes + 0x70}};
    const spu_overlay_code_segment other = {other_base, 0x10, bytes}, loader = {0x15000, 0x10, bytes};
    static uint32_t image = SPU_CODE_PROVED_BYTES;
    if (!spu_overlay_register_verified_region(source, base, size, 171, parts, 3) ||
        !spu_overlay_register_verified_region(source + 0x1000, other_base, 0x10, 172, &other, 1)) return 101;
    spu_begin_image(171); spu_register_function(base, whole_entry); spu_begin_image(0);
    spu_context_init(&ctx, 0); ctx.image_id = 123;
#define WHOLE_LOAD(from) (spu_code_get(&ctx, base, from, size), spu_overlay_note_get(&ctx, source, ctx.ls + base, size), \
                          spu_lifted_lookup(&ctx, base) == whole_entry)
    if (!WHOLE_LOAD(bytes)) return 102;
    for (unsigned i = 0; i < 5; ++i) spu_code_enter_listed(&ctx, &listed[i], &image, 5, i);
    if (image >= SPU_CODE_PROVED_BYTES || ctx.code_proved[image] != 0x1F) return 103;
    /* Another program in its place, then the same one again: one entry proves what it holds. */
    memcpy(ctx.ls + 0x15000, bytes, 0x10); spu_code_enter_inline(&ctx, &loader, 0);
    memset(ctx.ls + base, 0, size); spu_code_write_check(&ctx, base, size);
    if (ctx.code_proved[image]) return 104;
    if (!WHOLE_LOAD(bytes)) return 105;
    spu_code_enter_listed(&ctx, &listed[1], &image, 5, 1);
    if (ctx.active_code != &listed[1] || ctx.active_code_delta || ctx.code_proved[image] != 0x17 ||
        ctx.code_known[SPU_CODE_KNOWN_SLOT(base + 0x18)]) return 106;
    /* The segment that reaches into the gap is always compared for itself. */
    spu_code_enter_listed(&ctx, &listed[3], &image, 5, 3);
    if (!whole_proved(image, 3) || ctx.code_known[SPU_CODE_KNOWN_SLOT(base + 0x58)] != &listed[3]) return 107;
    /* A new resident program ends the run. Its own comparison is found again. */
    memcpy(ctx.ls + other_base, bytes, 0x10);
    spu_overlay_note_get(&ctx, source + 0x1000, ctx.ls + other_base, 0x10);
    if (ctx.code_proved[image] || ctx.code_run_count) return 108;
    spu_code_enter_listed(&ctx, &listed[3], &image, 5, 3);
    spu_code_enter_listed(&ctx, &listed[0], &image, 5, 0);
    if (ctx.code_proved[image] != 0x1F) return 109;
    /* Stores beside the code leave the run, a store with the same bytes too. Only the comparison
     * of the segment in the same quadword goes. */
    spu_ls_write32(&ctx, base + 0x50, 5); spu_ls_write32(&ctx, base + 0x44, spu_ls_read32(&ctx, base + 0x44));
    if (ctx.code_proved[image] != 0x17) return 110;
    /* A write over code that is not running ends it, and only changed segments are refused. */
    if (!strcmp(mode, "whole_load")) { if (WHOLE_LOAD(changed)) return 111; }
    else if (!strcmp(mode, "whole_foreign")) { ctx.ls[base + 0x44] ^= 1; spu_code_known_forget(&ctx); }
    else spu_ls_write32(&ctx, base + 0x44, 0);
    if (ctx.code_proved[image]) return 112;
    spu_code_enter_listed(&ctx, &listed[0], &image, 5, 0);
    if (ctx.code_proved[image] != 1) return 113;
    if (strcmp(mode, "whole")) { spu_code_enter_listed(&ctx, &listed[2], &image, 5, 2); return 114; }
    /* A complete load proves it again, also one that follows a write from another thread. */
    spu_code_known_forget(&ctx);
    if (!WHOLE_LOAD(bytes)) return 115;
    spu_code_enter_listed(&ctx, &listed[4], &image, 5, 4);
    if (ctx.code_proved[image] != 0x17) return 116;
#undef WHOLE_LOAD
    puts("Whole program comparison proves its segments until its code changes");
    return 0;
}
/* A job binary unpacked to guest heap memory: only its bytes identify it, and
 * the job module enters it at whatever base it was placed. */
static int content_reloc(void)
{
    const uint32_t canon=0x10000, size=sizeof own_reloc_bytes;
    const spu_overlay_code_segment parts[]={
        {canon,0x14,own_reloc_bytes},{canon+0x20,0x10,own_reloc_bytes+0x20}};
    const uint64_t fingerprint=spu_workload_fingerprint(own_reloc_bytes,size);
    if(spu_overlay_register_content_reloc(163,0,size,fingerprint,parts,2) ||
       !spu_overlay_register_content_reloc(163,canon,size,fingerprint,parts,2)) return 130;
    spu_begin_image(163);own_reloc_spu_recomp_register();spu_begin_image(0);
    spu_context_init(&ctx,0);ctx.image_id=123;
    for(uint32_t base=0x4C00,source=0xD0000;base<=0x35000;base+=0x30400,source+=0x1000) {
        spu_overlay_note_get(&ctx,source,ctx.ls+base,size);
        if(spu_lifted_lookup(&ctx,base)) return 131;
        memcpy(ctx.ls+base,own_reloc_bytes,size);
        spu_overlay_note_get(&ctx,source,ctx.ls+base,size);
        if(spu_lifted_lookup(&ctx,base+0x20)) return 132;
        ctx.ls[base+size-1]^=1;
        if(spu_lifted_lookup(&ctx,base)) return 133;
        ctx.ls[base+size-1]^=1;
        if(spu_lifted_lookup(&ctx,base)!=own_reloc_spu_func_00010000 ||
           ctx.reloc_delta!=(int32_t)base-(int32_t)canon) return 134;
        ctx.pc=base;ctx.status=SPU_STATUS_RUNNING;
        spu_run_with_halt(spu_indirect_branch,&ctx);
        if(ctx.status!=SPU_STATUS_STOPPED_BY_STOP) return 135;
        /* Another program streamed over it takes the span back. */
        memset(ctx.ls+base,0,size);spu_overlay_note_get(&ctx,source+0x800,ctx.ls+base,size);
        if(spu_lifted_lookup(&ctx,base)) return 136;
    }
    puts("SPU job bound by its whole payload at two bases, rejected when any byte differs");return 0;
}
static int verified_overlap(void)
{
    const uint32_t canon = 0x10000, old_base = 0x18000, new_base = old_base + 0x100;
    const uint32_t old_source = 0xA0000, new_source = 0xB0000;
    const uint8_t disposable[] = {0x40, 0x80, 0x03, 0x83};
    const spu_overlay_code_segment old_parts[] = {
        {canon, 0x14, own_reloc_bytes}, {canon + 0x20, 0x10, own_reloc_bytes + 0x20},
        {canon + 0x100, 0x14, own_reloc_bytes}, {canon + 0x200, 4, disposable},
        {canon + 0x280, 4, disposable}};
    const spu_overlay_code_segment new_parts[] = {
        {canon, 0x14, own_reloc_bytes}, {canon + 0x20, 0x10, own_reloc_bytes + 0x20}};
    if (!spu_overlay_register_verified_reloc(old_source, canon, 0x300, 140, old_parts, 5) ||
        !spu_overlay_register_verified_reloc(new_source, canon, 0x60, 141, new_parts, 2)) return 60;
    spu_begin_image(140); own_reloc_spu_recomp_register();
    spu_register_function(canon + 0x100, terminal_leaf);
    spu_register_function(canon + 0x280, terminal_leaf);
    spu_begin_image(141); own_reloc_spu_recomp_register(); spu_begin_image(0);
    spu_context_init(&ctx, 0); ctx.image_id = 123;
    memcpy(ctx.ls + old_base, own_reloc_bytes, sizeof own_reloc_bytes);
    memcpy(ctx.ls + old_base + 0x100, own_reloc_bytes, 0x14);
    memcpy(ctx.ls + old_base + 0x200, disposable, 4);
    memcpy(ctx.ls + old_base + 0x280, disposable, 4);
    spu_overlay_note_get(&ctx, old_source, ctx.ls + old_base, 0x284);
    if (spu_lifted_lookup(&ctx, old_base) != own_reloc_spu_func_00010000) return 61;
    spu_code_enter(&ctx, &old_parts[0], (int32_t)old_base - (int32_t)canon);
    spu_ls_write32(&ctx, old_base + 0x200, 0);
    const uint32_t data_generation=ctx.dcache_residency;
    spu_ls_write32(&ctx,old_base+0x80,0x12345678);
    spu_ls_write32(&ctx,old_base+0x84,0x87654321);
    if(ctx.dcache_residency!=data_generation || spu_ls_read32(&ctx,old_base+0x80)!=0x12345678 ||
        spu_ls_read32(&ctx,old_base+0x84)!=0x87654321) return 90;
    if (spu_lifted_lookup(&ctx, new_base) != terminal_leaf) return 62;
    /* An older initial-payload alias is valid too, but cannot bypass the new owner. */
    const spu_overlay_code_segment initial_alias = {new_base, 0x14, own_reloc_bytes};
    if (!spu_overlay_register_initial_image(142, &initial_alias, 1) ||
        !spu_overlay_register_initial_payload(142, new_base, 0x14,
            spu_workload_fingerprint(own_reloc_bytes, 0x14))) return 73;
    spu_begin_image(142); spu_register_function(new_base, terminal_leaf); spu_begin_image(0);
    ctx.active_code = NULL;
    /* The newer incomplete load must block a still-valid older target. */
    memcpy(ctx.ls + new_base, own_reloc_bytes, 8);
    spu_overlay_note_get(&ctx, new_source, ctx.ls + new_base, 8);
    if (ctx.resident_code[0].image_id != 141 || spu_lifted_lookup(&ctx, new_base)) return 63;
    if (spu_lifted_lookup(&ctx, old_base) != own_reloc_spu_func_00010000) return 64;
    memcpy(ctx.ls + new_base + 8, own_reloc_bytes + 8, sizeof own_reloc_bytes - 8);
    spu_overlay_note_get(&ctx, new_source + 8, ctx.ls + new_base + 8, sizeof own_reloc_bytes - 8);
    if (spu_lifted_lookup(&ctx, new_base) != own_reloc_spu_func_00010000) return 65;
    if (spu_lifted_lookup(&ctx, old_base) != own_reloc_spu_func_00010000) return 66;
    ctx.pc = old_base; ctx.status = SPU_STATUS_RUNNING;
    spu_run_with_halt(spu_indirect_branch, &ctx);
    if (spu_ls_read32(&ctx, old_base + 0x50) != 43) return 67;
    /* Old-image data DMA into the newer literal cannot reclaim code priority. */
    ctx.active_code = NULL;
    spu_ls_write32(&ctx, new_base + 0x40, 50);
    spu_overlay_note_get(&ctx, old_source + 0x140, ctx.ls + new_base + 0x40, 4);
    if (ctx.resident_code[0].image_id != 141 ||
        spu_lifted_lookup(&ctx, new_base) != own_reloc_spu_func_00010000) return 68;
    ctx.pc = new_base; ctx.status = SPU_STATUS_RUNNING;
    spu_run_with_halt(spu_indirect_branch, &ctx);
    if (spu_ls_read32(&ctx, new_base + 0x50) != 52) return 69;
    /* Leave an earlier hole, then reload the exact existing copy: no duplicate. */
    ctx.active_code = NULL;
    memcpy(ctx.ls + 0x24000, own_reloc_bytes, sizeof own_reloc_bytes);
    spu_overlay_note_get(&ctx, new_source, ctx.ls + 0x24000, sizeof own_reloc_bytes);
    memset(ctx.ls + 0x24000, 0, 4);
    spu_overlay_note_get(&ctx, 0xC0000, ctx.ls + 0x24000, 4);
    memcpy(ctx.ls + new_base, own_reloc_bytes, sizeof own_reloc_bytes);
    spu_overlay_note_get(&ctx, new_source, ctx.ls + new_base, sizeof own_reloc_bytes);
    unsigned copies = 0;
    for (unsigned slot = 0; slot < SPU_RESIDENT_CODE_CAPACITY; ++slot)
        copies += ctx.resident_code[slot].image_id == 141 && ctx.resident_code[slot].lsa == new_base;
    if (copies != 1 || ctx.resident_code[0].image_id != 141 || ctx.resident_code[0].lsa != new_base) return 70;
    /* A shorter owner at the same base must retain the older untouched tail. */
    memcpy(ctx.ls + old_base, own_reloc_bytes, sizeof own_reloc_bytes);
    spu_overlay_note_get(&ctx, new_source, ctx.ls + old_base, sizeof own_reloc_bytes);
    if (ctx.resident_code[0].image_id != 141 || ctx.resident_code[0].lsa != old_base ||
        spu_lifted_lookup(&ctx, old_base + 0x100) != own_reloc_spu_func_00010000) return 71;
    /* Beyond both newer short spans, the older prepared tail remains authoritative. */
    if (spu_lifted_lookup(&ctx, old_base + 0x280) != terminal_leaf) return 72;
    /* Fixed-address verified sources obey the same no-initial-fallback rule. */
    const uint32_t fixed_base = 0x28000, fixed_source = 0xD0000;
    const spu_overlay_code_segment fixed_parts[] = {
        {fixed_base, 0x14, own_reloc_bytes}, {fixed_base + 0x20, 0x10, own_reloc_bytes + 0x20}};
    const spu_overlay_code_segment fixed_alias = {fixed_base, 0x14, own_reloc_bytes};
    if (!spu_overlay_register_verified_region(fixed_source, fixed_base, 0x60, 143, fixed_parts, 2) ||
        !spu_overlay_register_initial_image(144, &fixed_alias, 1) ||
        !spu_overlay_register_initial_payload(144, fixed_base, 0x14,
            spu_workload_fingerprint(own_reloc_bytes, 0x14))) return 74;
    spu_begin_image(143); spu_register_function(fixed_base, terminal_outer);
    spu_begin_image(144); spu_register_function(fixed_base, terminal_leaf); spu_begin_image(0);
    ctx.active_code = NULL;
    memcpy(ctx.ls + fixed_base, own_reloc_bytes, 0x14);
    spu_overlay_note_get(&ctx, fixed_source, ctx.ls + fixed_base, 8);
    if (ctx.resident_code[0].image_id != 143 || spu_lifted_lookup(&ctx, fixed_base)) return 75;
    memcpy(ctx.ls + fixed_base + 0x14, own_reloc_bytes + 0x14, sizeof own_reloc_bytes - 0x14);
    spu_overlay_note_get(&ctx, fixed_source + 0x14, ctx.ls + fixed_base + 0x14, sizeof own_reloc_bytes - 0x14);
    if (spu_lifted_lookup(&ctx, fixed_base) != terminal_outer) return 76;
    puts("Verified SPU overlap: newest pending/complete load wins, old code survives, data DMA preserves priority, exact reload is unique");
    return 0;
}
#ifdef PS3_NATIVE_JOB_REPLAY
extern int ps3_job_replay(const char *);
static int change_byte;
static void replay_leaf(spu_context *c) {
    spu_wrch(c, SPU_WrEventMask, spu_make_preferred_u32(SPU_EVENT_LR));
    spu_wrch(c, MFC_LSA, spu_make_preferred_u32(0x2000));
    spu_wrch(c, MFC_EAL, spu_make_preferred_u32(0x10000));
    spu_wrch(c, MFC_Size, spu_make_preferred_u32(128));
    spu_wrch(c, MFC_Cmd, spu_make_preferred_u32(MFC_GET_CMD));
    c->ls[0x2007] ^= 1 + change_byte;
    spu_wrch(c, MFC_EAL, spu_make_preferred_u32(0x11000));
    spu_wrch(c, MFC_Cmd, spu_make_preferred_u32(MFC_PUT_CMD));
    c->gpr[3] = spu_make_preferred_u32(c->ls[0x2007]);
    spu_wrch(c, MFC_Cmd, spu_make_preferred_u32(MFC_GETLLAR_CMD));
    c->ls[0x2008] = 77;
    spu_wrch(c, MFC_Cmd, spu_make_preferred_u32(MFC_PUTLLC_CMD));
    c->gpr[4] = spu_rdch(c, MFC_RdAtomicStat);
    c->ls[0x2009] = 88;
    spu_wrch(c, MFC_Cmd, spu_make_preferred_u32(MFC_PUTLLUC_CMD));
    spu_ls_write32(c, 0x3000, 16);
    spu_ls_write32(c, 0x3004, 0x11000);
    spu_wrch(c, MFC_EAL, spu_make_preferred_u32(0x3000));
    spu_wrch(c, MFC_Size, spu_make_preferred_u32(8));
    spu_wrch(c, MFC_Cmd, spu_make_preferred_u32(MFC_GETL_CMD));
    c->pc = c->gpr[0]._u32[0];
}
#endif
extern void own_plain_spu_func_00010020(spu_context*);
extern void own_plain_spu_func_00010024(spu_context*);
extern int yz_lockstep_enabled(void);
static int computed_tail(void)
{
    spu_begin_image(164); own_plain_spu_recomp_register();
    spu_begin_image(165); spu_register_function(0x10024, terminal_leaf);
    spu_begin_image(0);
    spu_context_init(&ctx, 0);
    ctx.image_id = 164;
    memcpy(ctx.ls + 0x10000, own_merge_bytes, sizeof own_merge_bytes);
    ctx.steps = 1; ctx.host_depth = 1; ctx.drain_ret_pc = 0x200;
    ctx.gpr[0] = spu_make_preferred_u32(0x200);
    ctx.gpr[2] = spu_make_preferred_u32(0x10024);
    spu_direct_init(); spu_depth_guard_check(&ctx);
    const char* cache = getenv("SPU_DISPATCH_CACHE");
    const int direct = g_spu_direct > 0 && !yz_lockstep_enabled() && g_spu_drain_quick_depth > 1 &&
        (!cache || (strcmp(cache, "0") && strcmp(cache, "off") && strcmp(cache, "shadow")));
    for (int n = 0; n < 6; ++n) {
        ctx.pc = 0x10020;
        ctx.drain_ret_pc = n == 2 ? 0x10024 : 0x200;
        ctx.int_enable = n == 3;
        ctx.event_mask = ctx.event_status = 1;
        if (n == 4) ctx.image_id = 165;
        if (n == 1 && spu_lifted_lookup(&ctx, 0x10024) != own_plain_spu_func_00010024) return 151;
        if (n == 5 && spu_lifted_lookup(&ctx, 0x10024) != terminal_leaf) return 152;
        g_spu_trampoline_fn = NULL;
        ctx.gpr[7] = spu_make_preferred_u32(0);
        own_plain_spu_func_00010020(&ctx);
#if defined(SPU_DIRECT_TAILCALLS) && !defined(PS3_NATIVE_JOB_REPLAY)
        if (n == 1 && direct) {
            if (g_spu_trampoline_fn || ctx.pc != 0x200 || ctx.gpr[7]._u32[0] != 1) return 153;
            continue;
        }
#endif
        if (g_spu_trampoline_fn != spu_indirect_branch || ctx.pc != 0x10024 || ctx.gpr[7]._u32[0]) return 154 + n;
    }
    return 0;
}
static int overlay_sources(void) {
    /* Distinct EAs in the same hash bucket. The shared EA has two
     * fixed placements, then a duplicate of the first. */
    const uint32_t shared = 0x100000, other = 0x105030;
    const uint32_t a = 0x10000, b = 0x14000;
    const spu_overlay_code_segment first = {a, 16, own_reloc_bytes};
    const spu_overlay_code_segment second = {b, 16, own_reloc_bytes};
    if (!spu_overlay_register_verified_region(other, a, 16, 110, &first, 1) ||
        !spu_overlay_register_verified_region(shared, a, 16, 111, &first, 1) ||
        !spu_overlay_register_verified_region(shared, b, 16, 112, &second, 1) ||
        !spu_overlay_register_verified_region(shared, a, 16, 113, &first, 1)) return 1;
    spu_context_init(&ctx, 0);
    memcpy(ctx.ls+a, own_reloc_bytes, 16);
    memcpy(ctx.ls+b, own_reloc_bytes, 16);
    spu_overlay_note_get(&ctx, shared, ctx.ls+a, 16);
    if (ctx.resident_code[0].image_id != 111) return 2;
    spu_overlay_note_get(&ctx, shared, ctx.ls+b, 16);
    if (ctx.resident_code[0].image_id != 112) return 3;
    spu_overlay_note_get(&ctx, other, ctx.ls+a, 16);
    if (ctx.resident_code[0].image_id != 110) return 4;
    ctx.ls[b] ^= 1;
    spu_overlay_note_get(&ctx, shared+16, ctx.ls+b, 16);
    if (ctx.resident_code[0].image_id != 110) return 5;
    for (unsigned i = 0; i < SPU_RESIDENT_CODE_CAPACITY; ++i)
        if (ctx.resident_code[i].image_id == 112) return 6;
    return 0;
}
int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "overlay_sources")) return overlay_sources();
    if (argc == 2 && !strcmp(argv[1], "computed_tail")) return computed_tail();
#ifdef PS3_NATIVE_JOB_REPLAY
    if (argc == 3 && !strncmp(argv[1], "job_", 4)) {
        spu_begin_image(157); spu_register_function(0x800, replay_leaf); spu_begin_image(0);
        change_byte = !strcmp(argv[1], "job_changed");
        if (strcmp(argv[1], "job_record")) return ps3_job_replay(argv[2]);
        vm_base = calloc(1, 0x20000);
        if (!vm_base) return 2;
        vm_base[0x10007] = 42;
        for (unsigned call = 0; call < 6; ++call) {
            spu_context_init(&ctx, 0);
            ctx.image_id = 157; ctx.pc = 0x800; ctx.drain_ret_pc = 0x400;
            ctx.gpr[0] = spu_make_preferred_u32(ctx.drain_ret_pc);
            spu_indirect_branch(&ctx);
            spu_drain_call(&ctx, 0x400);
        }
        return vm_base[0x11007] != 43 || vm_base[0x11008] != 77 ||
            vm_base[0x11009] != 88 || ctx.gpr[4]._u32[0] != 0;
    }
#endif
    if(argc>1 && !strncmp(argv[1],"copy",4)) return verified_copy(argv[1]);
    if(argc>1 && !strcmp(argv[1],"content_reloc")) return content_reloc();
    if(argc>1 && !strncmp(argv[1],"whole",5)) return whole_program(argv[1]);
    if(argc>1 && !strcmp(argv[1],"target_diagnostic")) {
        spu_context_init(&ctx,112);ctx.pc=SPU_LS_SIZE-16;
        for(unsigned word=0;word<16;++word)
            spu_ls_write32(&ctx,(ctx.pc+word*4)&SPU_LS_MASK,0xD0000000u+word);
        spu_indirect_branch(&ctx);return 118;
    }
    if(argc>1 && !strcmp(argv[1],"reservation_poll")) {
        vm_base=(uint8_t*)calloc(0x20000,1);
        if(!vm_base) return 108;
        spu_context_init(&ctx,111);
        ctx.resv_ea=0x10000;ctx.resv_valid=1;ctx.event_mask=SPU_EVENT_LR;
        memset(ctx.resv_line,0,sizeof ctx.resv_line);
        if(spu_rchcnt(&ctx,0) || !ctx.resv_valid || ctx.event_status) return 109;
        vm_base[0x10000]=1;
        if(!spu_rchcnt(&ctx,0) || ctx.resv_valid || !(ctx.event_status&SPU_EVENT_LR)) return 110;
        // A successful command consumes the reservation. A second attempt
        // must fail without changing memory, with or without flow tracing.
        extern volatile unsigned g_spu_putllc_count;
        const unsigned attempts = g_spu_putllc_count;
        spu_wrch(&ctx,MFC_LSA,spu_make_preferred_u32(0x2000));
        spu_wrch(&ctx,MFC_EAL,spu_make_preferred_u32(0x10000));
        spu_wrch(&ctx,MFC_Size,spu_make_preferred_u32(128));
        spu_wrch(&ctx,MFC_Cmd,spu_make_preferred_u32(MFC_GETLLAR_CMD));
        if (!ctx.resv_valid || ctx.ls[0x2000]!=1 || spu_rdch(&ctx,MFC_RdAtomicStat)._u32[0]!=4) return 111;
        const unsigned long skipped = g_spu_coh_live_skips;
        ctx.ls[0x2000]=2;
        spu_wrch(&ctx,MFC_Cmd,spu_make_preferred_u32(MFC_PUTLLC_CMD));
        if (ctx.coh_live_counted || g_spu_coh_live_skips-skipped != (unsigned long)spu_coh_live_enabled()) return 155;
        if (ctx.resv_valid || vm_base[0x10000]!=2 || spu_rdch(&ctx,MFC_RdAtomicStat)._u32[0]) return 112;
        ctx.ls[0x2000]=3;
        spu_wrch(&ctx,MFC_Cmd,spu_make_preferred_u32(MFC_PUTLLC_CMD));
        if (vm_base[0x10000]!=2 || spu_rdch(&ctx,MFC_RdAtomicStat)._u32[0]!=1) return 113;
        if (g_spu_putllc_count-attempts != (getenv("SPURS_PM_FLOW") ? 2u : 0u)) return 114;
        // A second holder on this line must still lose its reservation.
        static spu_context peer;
        spu_context_init(&peer,112);
        spu_wrch(&peer,MFC_LSA,spu_make_preferred_u32(0x2000));
        spu_wrch(&peer,MFC_EAL,spu_make_preferred_u32(0x10000));
        spu_wrch(&peer,MFC_Size,spu_make_preferred_u32(128));
        spu_wrch(&peer,MFC_Cmd,spu_make_preferred_u32(MFC_GETLLAR_CMD));
        spu_wrch(&ctx,MFC_Cmd,spu_make_preferred_u32(MFC_GETLLAR_CMD));
        if (spu_rdch(&peer,MFC_RdAtomicStat)._u32[0]!=4 || spu_rdch(&ctx,MFC_RdAtomicStat)._u32[0]!=4 ||
            !peer.resv_valid || !ctx.resv_valid || peer.event_status&SPU_EVENT_LR) return 156;
        ctx.ls[0x2000]=4;
        spu_wrch(&ctx,MFC_Cmd,spu_make_preferred_u32(MFC_PUTLLC_CMD));
        if (spu_rdch(&ctx,MFC_RdAtomicStat)._u32[0] || peer.resv_valid ||
            !(peer.event_status&SPU_EVENT_LR)) return 157;
        spu_wrch(&peer,MFC_Cmd,spu_make_preferred_u32(MFC_PUTLLC_CMD));
        if (spu_rdch(&peer,MFC_RdAtomicStat)._u32[0]!=1 || vm_base[0x10000]!=4 ||
            peer.coh_live_counted) return 158;
        spu_coh_unregister(&peer);
        spu_coh_unregister(&ctx);
        free(vm_base);vm_base=NULL;
        puts("SPU reservation poll detects an unannounced changed line and ignores unchanged bytes");return 0;
    }
    if(argc>1 && !strcmp(argv[1],"store_poll")) return store_poll();
    if(argc>1 && !strncmp(argv[1],"store_blocks",12)) return store_blocks(!strcmp(argv[1],"store_blocks_code"),0);
    if(argc>1 && !strncmp(argv[1],"store_loops",11)) return store_blocks(!strcmp(argv[1],"store_loops_code"),1);
    if(argc>1 && !strncmp(argv[1],"store_ranges",12)) return store_blocks(!strcmp(argv[1],"store_ranges_code"),2);
    if (argc > 1 && !strncmp(argv[1], "inline_guard", 12)) {
        static const uint8_t bytes[16]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
        static const spu_overlay_code_segment code={0x10000,16,bytes};
        static const spu_overlay_code_segment edge={SPU_LS_SIZE-16,16,bytes};
        static const spu_overlay_code_segment empty={0x10000,0,bytes};
        spu_context_init(&ctx,0);
        memcpy(ctx.ls+0x12000,bytes,sizeof bytes);
        if(!strcmp(argv[1],"inline_guard_first")) ctx.ls[0x12000]^=1;
        if(!strcmp(argv[1],"inline_guard_middle")) ctx.ls[0x12008]^=1;
        if(!strcmp(argv[1],"inline_guard_last")) ctx.ls[0x1200F]^=1;
        if(!strcmp(argv[1],"inline_guard_negative")) spu_code_enter_inline(&ctx,&code,INT32_MIN);
        if(!strcmp(argv[1],"inline_guard_bounds")) spu_code_enter_inline(&ctx,&edge,1);
        if(!strcmp(argv[1],"inline_guard_null")) spu_code_enter_inline(&ctx,NULL,0);
        if(!strcmp(argv[1],"inline_guard_empty")) spu_code_enter_inline(&ctx,&empty,0);
        spu_code_enter_inline(&ctx,&code,0x2000);
        if(ctx.active_code!=&code || ctx.active_code_delta!=0x2000 ||
            ctx.active_code->lsa+ctx.active_code_delta!=0x12000) return 84;
        if(!strcmp(argv[1],"inline_guard_reentry")) {
            /* Kept while other code runs, compared again once a reported write meets it. */
            memcpy(ctx.ls+SPU_LS_SIZE-16,bytes,sizeof bytes);
            spu_code_enter_inline(&ctx,&edge,0);
            if(ctx.code_known[SPU_CODE_KNOWN_SLOT(0x12000)]!=&code) return 87;
            spu_ls_write32(&ctx,0x1200C,0x0C0D0E0E);
            spu_code_enter_inline(&ctx,&code,0x2000);
            return 85;
        }
        memcpy(ctx.ls+SPU_LS_SIZE-16,bytes,sizeof bytes);
        spu_code_enter_inline(&ctx,&edge,0);
        if(ctx.active_code!=&edge || ctx.active_code_delta) return 85;
        puts("Inline SPU entry preserves exact bytes, relocation, bounds and active-code metadata");
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "ls_loads")) {
        static uint8_t external[SPU_LS_SIZE + 1];
        spu_context_init(&ctx,0);
        for (unsigned view=0;view<3;++view) {
            ctx.ls=view ? external+(view-1) : ctx.ls_store;
            ctx.image_id=1+(int)view;
            for (uint32_t i=0;i<SPU_LS_SIZE;++i) ctx.ls[i]=(uint8_t)(i*37u+(i>>8));
            for (uint32_t i=0;i<SPU_LS_SIZE;++i) {
                const uint32_t raw=i | ((i&1u) ? 0xFFF00000u : 0u);
                const uint32_t address=raw & SPU_LS_MASK & ~15u;
                const u128 actual=spu_ls_read128(&ctx,raw);
                for (unsigned word=0;word<4;++word) {
                    const uint8_t* p=ctx.ls+address+word*4;
                    const uint32_t expected=(uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
                    if(actual._u32[word]!=expected) return 81;
                }
            }
        }
        puts("SPU LS loads preserve managed/external/unaligned views, wrap, alignment and endian order");
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "unsupported")) {
        spu_unsupported(0x100, "own-negative-control");
        return 1;
    }
    if (argc > 1 && !strcmp(argv[1], "shuffle")) {
        for (int pos=-256;pos<256;++pos) {
            u128 actual=spu_cbd_pos(pos), expected=spu_cbd_pos_ref(pos);
            if (memcmp(&actual,&expected,sizeof actual)) return 71;
            actual=spu_chd_pos(pos);expected=spu_chd_pos_ref(pos);
            if(memcmp(&actual,&expected,sizeof actual)) return 87;
            actual=spu_cwd_pos(pos);expected=spu_cwd_pos_ref(pos);
            if(memcmp(&actual,&expected,sizeof actual)) return 88;
            actual=spu_cdd_pos(pos);expected=spu_cdd_pos_ref(pos);
            if(memcmp(&actual,&expected,sizeof actual)) return 89;
        }
        for (unsigned bits=0;bits<32;++bits) {
            const int pos=(int)(UINT32_C(1)<<bits);
            u128 actual=spu_cbd_pos(pos), expected=spu_cbd_pos_ref(pos);
            if (memcmp(&actual,&expected,sizeof actual)) return 72;
        }
        uint32_t random = 0xB174CAFE;
        for (unsigned iteration = 0; iteration < 200256; ++iteration) {
            u128 a, b, control;
            for (unsigned byte = 0; byte < 16; ++byte) {
                random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                a._u8[byte] = (uint8_t)random; b._u8[byte] = (uint8_t)(random >> 8);
                control._u8[byte] = iteration < 256 ? (uint8_t)iteration : (uint8_t)(random >> 16);
            }
            u128 actual = spu_shufb(a,b,control), expected = spu_shufb_ref(a,b,control);
            if (memcmp(&actual,&expected,sizeof actual)) {
                fprintf(stderr,"SPU shuffle differs at case %u\n",iteration); return 1;
            }
            for(unsigned byte=0;byte<16;++byte) control._u8[byte]&=0x7F;
            actual=spu_shufb(a,b,control);expected=spu_shufb_ref(a,b,control);
            if(memcmp(&actual,&expected,sizeof actual)) return 73;
        }
        for (unsigned pair=0;pair<65536;++pair) {
            u128 a,b,control;
            for (unsigned byte=0;byte<16;++byte) {
                a._u8[byte]=(uint8_t)(byte*13+5);b._u8[byte]=(uint8_t)(byte*7+83);
                control._u8[byte]=(uint8_t)(pair >> ((byte&1)*8));
            }
            u128 actual=spu_shufb(a,b,control),expected=spu_shufb_ref(a,b,control);
            if(memcmp(&actual,&expected,sizeof actual)) {
                fprintf(stderr,"SPU shuffle adjacent selectors differ at 0x%04X\n",pair);return 1;
            }
        }
        puts("SPU shuffle: 256 selectors, 65536 adjacent pairs and ordinary/mixed random vectors match scalar semantics");
        return 0;
    }
    if (vm_init() != 0) return 1;
    if (argc > 1 && !strcmp(argv[1], "mfc_status")) {
        static spu_context other;
        spu_context_init(&ctx, 0);
        spu_context_init(&other, 1);
        ctx.atomic_stat = 4;
        ctx.list_stall_stat = 0x80000021;
        other.list_stall_stat = 0x04;
        // Parameter writes latch only the preferred word in this SPU. The
        // queue and completion status must remain untouched until a command.
        spu_wrch(&ctx, MFC_LSA, spu_make_preferred_u32(0x120));
        spu_wrch(&ctx, MFC_EAH, spu_make_preferred_u32(3));
        spu_wrch(&ctx, MFC_EAL, spu_make_preferred_u32(0xABCDEFF0));
        spu_wrch(&ctx, MFC_Size, spu_make_preferred_u32(16));
        spu_wrch(&ctx, MFC_TagID, spu_make_preferred_u32(0x65));
        if (ctx.mfc_lsa != 0x120 || ctx.mfc_eah != 3 || ctx.mfc_eal != 0xABCDEFF0 ||
            ctx.mfc_size != 16 || ctx.mfc_tag != 5 || ctx.atomic_stat != 4 ||
            other.mfc_lsa || other.mfc_eah || other.mfc_eal || other.mfc_size || other.mfc_tag) return 3;
        spu_wrch(&ctx, MFC_WrTagMask, spu_splat_u32(0x82));
        if (spu_rdch(&ctx, MFC_RdAtomicStat)._u32[0] != 4 ||
            spu_rdch(&ctx, MFC_RdTagMask)._u32[0] != 0x82 ||
            spu_rdch(&ctx, MFC_RdTagStat)._u32[0] != 0 ||
            spu_rdch(&ctx, MFC_RdListStallStat)._u32[0] != 0x80000021 ||
            spu_rdch(&ctx, MFC_RdListStallStat)._u32[0] != 0 ||
            spu_rdch(&other, MFC_RdListStallStat)._u32[0] != 0x04) return 1;
        // First engine operation must still publish completion on this context.
        spu_wrch(&ctx, MFC_WrTagUpdate, spu_splat_u32(2));
        if (spu_rdch(&ctx, MFC_RdTagStat)._u32[0] != 0x82 ||
            spu_rdch(&other, MFC_RdTagStat)._u32[0] != 0) return 2;
        spu_mfc_release(&ctx);
        spu_mfc_release(&other);
        vm_shutdown();
        return 0;
    }
    if (argc > 1 && !strncmp(argv[1], "merged_", 7)) {
        static spu_context plain, joined;
        const spu_overlay_code_segment parts[] = {
            {0x10000, 16, own_merge_bytes}, {0x10010, 16, own_merge_bytes + 16}};
        for (unsigned which=0;which<2;++which) {
            spu_context* current=which ? &joined : &plain;
            const int image=127+(int)which;
            spu_begin_image(image);
            if (which) own_joined_spu_recomp_register(); else own_plain_spu_recomp_register();
            spu_begin_image(0);
            if (!spu_overlay_register_initial_image(image,parts,2)) return 76;
            spu_context_init(current,which);
            current->image_id=image;
            memcpy(current->ls+0x10000,own_merge_bytes,sizeof own_merge_bytes);
            if (!spu_overlay_bind_initial_image(current)) return 77;
            const int future=which && !strcmp(argv[1],"merged_future_mutation");
            uint32_t destination=which && !strcmp(argv[1],"merged_active_mutation") ? 0x10010 : 0x10000;
            if (future) destination=0x20000;
            current->gpr[8]=spu_splat_u32(destination);
            if (future) current->ls[0x10013]^=1;
            current->pc=0x10000; current->status=SPU_STATUS_RUNNING;
            spu_run_with_halt(future ? own_joined_spu_func_00010000 : spu_indirect_branch,current);
            if (current->status!=SPU_STATUS_STOPPED_BY_STOP || current->stop_code!=0x102) return 78;
        }
        if (strcmp(argv[1],"merged_contract")) return 79;
        if (memcmp(plain.ls,joined.ls,SPU_LS_SIZE) || memcmp(plain.gpr,joined.gpr,sizeof plain.gpr) ||
            plain.pc!=joined.pc || memcmp(joined.ls+0x10000,(uint8_t[16]){0},16)) return 80;
        puts("SPU joined chunks preserve registers, LS, stop PC and reclaimed code boundaries");
        vm_shutdown(); return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "store_diagnostics")) {
        spu_context_init(&ctx,0); ctx.image_id=2; ctx.policy_mode=1;
        u128 value; value._u32[0]=0x12340; value._u32[1]=0x55667788;
        value._u32[2]=0x99AABBCC; value._u32[3]=0xDDEEFF00;
        spu_ls_write128(&ctx,0x1320,value);
        const uint8_t expected[]={0,1,0x23,0x40,0x55,0x66,0x77,0x88,0x99,0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0};
        if (memcmp(ctx.ls+0x1320,expected,sizeof expected)) return 70;
        vm_shutdown(); return 0;
    }
    if (argc > 1 && (!strcmp(argv[1], "mfc_protected_get") || !strcmp(argv[1], "mfc_protected_put"))) {
        extern int ps3_native_gpu_protect(uint32_t, uint32_t, uint32_t);
        if (vm_commit(0xC0100000, 0x10000) || !ps3_native_gpu_protect(2, 0xC0100000, 0x10000)) return 1;
        spu_context_init(&ctx, 0);
        spu_wrch(&ctx, MFC_LSA, spu_splat_u32(0x8000));
        spu_wrch(&ctx, MFC_EAH, spu_splat_u32(0));
        spu_wrch(&ctx, MFC_EAL, spu_splat_u32(0xC0100000));
        spu_wrch(&ctx, MFC_Size, spu_splat_u32(16));
        spu_wrch(&ctx, MFC_TagID, spu_splat_u32(1));
        spu_wrch(&ctx, MFC_Cmd, spu_splat_u32(!strcmp(argv[1], "mfc_protected_get") ? 64 : 32));
        return 2;
    }
    if (argc > 1 && !strncmp(argv[1], "verified_reloc", 14)) {
        const uint32_t canon = 0x10000, source = 0x40000;
        const spu_overlay_code_segment segments[] = {
            {canon, 0x14, own_reloc_bytes}, {canon + 0x20, 0x10, own_reloc_bytes + 0x20}};
        const spu_overlay_code_segment alternate[] = {
            segments[1], segments[0], {canon + 4, 8, own_reloc_bytes + 4}};
        const int overlapping = strstr(argv[1], "overlap") != NULL;
        const int unsorted = strstr(argv[1], "unsorted") != NULL;
        const spu_overlay_code_segment* registration = overlapping || unsorted ? alternate : segments;
        const unsigned registration_count = overlapping ? 3 : 2;
        const spu_overlay_code_segment outside = {canon + 0x58, 0x10, own_reloc_bytes};
        if (spu_overlay_register_verified_reloc(source, 0, 0x60, 126, segments, 2) ||
            spu_overlay_register_verified_reloc(source, canon, 0x60, 126, &outside, 1) ||
            spu_overlay_register_verified_reloc(source, 0x3FFF0, 0x60, 126, segments, 2) ||
            !spu_overlay_register_verified_reloc(source, canon, 0x60, 126, registration, registration_count)) return 40;
        spu_begin_image(126); own_reloc_spu_recomp_register(); spu_begin_image(0);
        spu_context_init(&ctx, 0); ctx.image_id = 123;
        (void)spu_lifted_lookup(&ctx, 0x3FFF0);
        spu_code_write_check(&ctx, 0x3FFF0, 16); /* Prime empty residency before subsequent DMA/code mutation. */
        const uint32_t placements[] = {0x23400, 0x6000, 0x30000, 0x8000, 0xA000, 0xC000, 0xE060};
        const unsigned placement_count = sizeof placements / sizeof placements[0];
        for (unsigned cycle = 0; cycle < placement_count; ++cycle) {
            const uint32_t place = placements[cycle];
            const int32_t delta = (int32_t)place - (int32_t)canon;
            ctx.active_code = NULL;
            memcpy(ctx.ls + place, own_reloc_bytes, 8);
            spu_overlay_note_get(&ctx, source, ctx.ls + place, 8);
            if (spu_lifted_lookup(&ctx, place)) return 41;
            memcpy(ctx.ls + place + 8, own_reloc_bytes + 8, sizeof own_reloc_bytes - 8);
            spu_overlay_note_get(&ctx, source + 8, ctx.ls + place + 8, sizeof own_reloc_bytes - 8);
            if (spu_lifted_lookup(&ctx, place) != own_reloc_spu_func_00010000 || ctx.reloc_delta != delta) return 42;
            spu_ls_write32(&ctx, place - 4, 0x11223344);
            spu_ls_write32(&ctx, place + 0x30, 0x11223344);
            spu_ls_write32(&ctx, place + 0x60, 0x55667788);
            spu_ls_write32(&ctx, place + 0x100, 0xAABBCCDD);
            if (spu_lifted_lookup(&ctx, place) != own_reloc_spu_func_00010000) return 59;
            if (cycle + 1 == placement_count && strstr(argv[1], "boundary_mutation")) {
                ctx.ls[place] ^= 1;
                spu_code_write_check(&ctx, place - 4, 8); return 60;
            }
            if (cycle + 1 == placement_count && !strcmp(argv[1], "verified_reloc_gap_mutation")) {
                ctx.ls[place + 0x23] ^= 1;
                spu_code_write_check(&ctx, place + 0x14, 0x10); return 61;
            }
            if (cycle + 1 == placement_count && !strcmp(argv[1], "verified_reloc_end_mutation")) {
                ctx.ls[place + 0x2F] ^= 1;
                spu_code_write_check(&ctx, place + 0x2F, 2); return 62;
            }
            ctx.reloc_delta = 7;
            if (spu_lifted_lookup(&ctx, place) != own_reloc_spu_func_00010000 || ctx.reloc_delta != delta) return 43;
            for (unsigned previous = 0; previous < cycle; ++previous)
                if (spu_lifted_lookup(&ctx, placements[previous]) != own_reloc_spu_func_00010000 ||
                    ctx.reloc_delta != (int32_t)placements[previous] - (int32_t)canon) return 44;
            /* A changed prepared instruction rejects the whole pending load. */
            ctx.ls[place + 0x24] ^= 1;
            spu_overlay_note_get(&ctx, source + 0x24, ctx.ls + place + 0x24, 4);
            if (spu_lifted_lookup(&ctx, place)) return 45;
            ctx.ls[place + 0x24] ^= 1;
            spu_overlay_note_get(&ctx, source + 0x24, ctx.ls + place + 0x24, 4);
            if (spu_lifted_lookup(&ctx, place) != own_reloc_spu_func_00010000) return 46;
            /* Literal state is guest data: changing it must affect the real LQR. */
            spu_ls_write32(&ctx, place + 0x40, 50 + cycle);
            spu_overlay_note_get(&ctx, 0x70000, ctx.ls + place + 0x40, 16);
            if (spu_lifted_lookup(&ctx, place) != own_reloc_spu_func_00010000) return 47;
            if (cycle + 1 == placement_count && !strcmp(argv[1], "verified_reloc_active_mutation")) {
                spu_code_enter(&ctx, &segments[0], delta);
                spu_ls_write32(&ctx, place, 0); return 48;
            }
            ctx.pc = place; ctx.status = SPU_STATUS_RUNNING;
            spu_run_with_halt(spu_indirect_branch, &ctx);
            if (ctx.status != SPU_STATUS_STOPPED_BY_STOP ||
                spu_ls_read32(&ctx, place + 0x50) != 52 + cycle ||
                ctx.gpr[11]._u32[0] != 52 + cycle) return 49;
            /* Reclaiming inactive code preserves only unchanged prepared targets. */
            spu_code_enter(&ctx, &segments[0], delta);
            const uint32_t previous_cache_id = ctx.dcache_id;
            const int wrap = cycle + 1 == placement_count && !strcmp(argv[1], "verified_reloc_wrap");
            if (wrap) ctx.dcache_residency = UINT32_MAX;
            spu_ls_write32(&ctx, place + 0x20, 0);
            if (wrap && ctx.dcache_id) return 63;
            if (spu_lifted_lookup(&ctx, place + 0x20) ||
                spu_lifted_lookup(&ctx, place) != own_reloc_spu_func_00010000) return 50;
            if (wrap && previous_cache_id && (!ctx.dcache_id || ctx.dcache_id == previous_cache_id)) return 64;
            if (cycle + 1 == placement_count && !strcmp(argv[1], "verified_reloc_reclaimed_active_mutation")) {
                spu_ls_write32(&ctx, place, 0); return 68;
            }
            /* Repeated writes and data gaps cannot resurrect a reclaimed target. */
            spu_ls_write32(&ctx, place + 0x40, 75 + cycle);
            spu_ls_write32(&ctx, place + 0x20, 0);
            if (spu_lifted_lookup(&ctx, place + 0x20) ||
                spu_lifted_lookup(&ctx, place) != own_reloc_spu_func_00010000) return 65;
            spu_ls_write32(&ctx, place + 0x20, 0x3380060B);
            if (spu_lifted_lookup(&ctx, place + 0x20) != own_reloc_spu_func_00010020) return 51;
            /* A restored target may be cached, then must be revoked again. */
            spu_ls_write32(&ctx, place + 0x20, 0);
            if (spu_lifted_lookup(&ctx, place + 0x20)) return 66;
            spu_ls_write32(&ctx, place + 0x20, 0x3380060B);
            if (spu_lifted_lookup(&ctx, place + 0x20) != own_reloc_spu_func_00010020) return 67;
            if (cycle + 1 == placement_count && !strcmp(argv[1], "verified_reloc_switch_active_mutation")) {
                spu_ls_write32(&ctx, place + 0x40, 99);
                /* Reclaimed code is written before and after a segment there runs. */
                spu_code_write_check(&ctx, place + 0x20, 4);
                spu_code_enter(&ctx, &segments[1], delta);
                spu_ls_write32(&ctx, place + 0x20, 0);
                return 74;
            }
        }
        unsigned residents = 0;
        for (unsigned slot = 0; slot < SPU_RESIDENT_CODE_CAPACITY; ++slot)
            residents += ctx.resident_code[slot].image_id == 126;
        if (residents != placement_count) return 52;
        /* Independent image identities also coexist with those six copies. */
        for (unsigned image = 0; image < 5; ++image) {
            const uint32_t address = 0x1000 + image * 0x200;
            const uint32_t image_source = 0x50000 + image * 0x1000;
            if (!spu_overlay_register_verified_reloc(image_source, canon, 0x60, 127 + image, segments, 2)) return 55;
            spu_begin_image(127 + image); own_reloc_spu_recomp_register(); spu_begin_image(0);
            ctx.active_code = NULL;
            memcpy(ctx.ls + address, own_reloc_bytes, sizeof own_reloc_bytes);
            spu_overlay_note_get(&ctx, image_source, ctx.ls + address, sizeof own_reloc_bytes);
            if (spu_lifted_lookup(&ctx, address) != own_reloc_spu_func_00010000) return 56;
        }
        unsigned distinct_images = 0;
        for (unsigned slot = 0; slot < SPU_RESIDENT_CODE_CAPACITY; ++slot)
            distinct_images += ctx.resident_code[slot].image_id >= 127 && ctx.resident_code[slot].image_id < 132;
        if (distinct_images != 5) return 57;
        /* An overlapping unrelated DMA revokes only the copy it really changes. */
        ctx.active_code = NULL;
        memset(ctx.ls + placements[0] + 0x20, 0, 4);
        spu_overlay_note_get(&ctx, 0x90000, ctx.ls + placements[0] + 0x20, 4);
        if (spu_lifted_lookup(&ctx, placements[0])) return 53;
        for (unsigned copy = 1; copy < placement_count; ++copy)
            if (spu_lifted_lookup(&ctx, placements[copy]) != own_reloc_spu_func_00010000) return 54;
        for (unsigned image = 0; image < 5; ++image)
            if (spu_lifted_lookup(&ctx, 0x1000 + image * 0x200) != own_reloc_spu_func_00010000) return 58;
        /* Fill all slots, then let unrelated DMA reclaim every copy but
         * the oldest. The high mask bit alone must still bound a cached
         * data gap and revoke the next instruction when overwritten. */
        const uint32_t base = 0x20000;
        spu_context_init(&ctx, 0); ctx.image_id = 123;
        for (unsigned i = 0; i < SPU_RESIDENT_CODE_CAPACITY; ++i) {
            const uint32_t address = base + i * 0x100;
            memcpy(ctx.ls + address, own_reloc_bytes, sizeof own_reloc_bytes);
            spu_overlay_note_get(&ctx, source, ctx.ls + address, sizeof own_reloc_bytes);
        }
        if (ctx.resident_code[SPU_RESIDENT_CODE_CAPACITY - 1].lsa != base ||
            spu_lifted_lookup(&ctx, base + 0x20) != own_reloc_spu_func_00010020) return 78;
        spu_code_write_check(&ctx, base + 0x14, 4);
        const uint32_t span = (SPU_RESIDENT_CODE_CAPACITY - 1) * 0x100;
        memset(ctx.ls + base + 0x100, 0, span);
        spu_overlay_note_get(&ctx, 0x90000, ctx.ls + base + 0x100, span);
        for (unsigned i = 0; i + 1 < SPU_RESIDENT_CODE_CAPACITY; ++i)
            if (ctx.resident_code[i].image_id) return 79;
        if (spu_lifted_lookup(&ctx, base + 0x20) != own_reloc_spu_func_00010020) return 80;
        spu_code_enter(&ctx, &segments[0], (int32_t)base - (int32_t)canon);
        spu_ls_write32(&ctx, base + 0x14, 0);
        if (!spu_code_write_needs_check(&ctx, base + 0x20, 4)) return 81;
        spu_ls_write32(&ctx, base + 0x20, 0);
        if (spu_lifted_lookup(&ctx, base + 0x20) ||
            spu_lifted_lookup(&ctx, base) != own_reloc_spu_func_00010000) return 82;
        const int overlap = verified_overlap();
        if (overlap) return overlap;
        vm_shutdown(); puts("Verified relocatable SPU AOT: eleven coexisting regions/six image identities, split DMA, linked calls, literals and overlap/tamper rejection");
        return 0;
    }
    if (argc > 1 && !strncmp(argv[1], "variant", 7)) {
        spu_context_init(&ctx, 0); ctx.image_id = OWN_VARIANT_OWNER_ID;
        memcpy(ctx.ls + 0x100, own_variant_owner, sizeof own_variant_owner);
        if (!spu_overlay_bind_initial_image(&ctx)) return 24;
        for (unsigned cycle = 0; cycle < 3; ++cycle) {
            memcpy(ctx.ls + OWN_VARIANT_ENTRY, cycle == 1 ? own_variant_second : own_variant_first, sizeof own_variant_first);
            ctx.pc = 0x100; ctx.status = SPU_STATUS_RUNNING;
            ctx.gpr[3] = spu_splat_u32(0xDEADBEEF);
            if (cycle == 2 && !strcmp(argv[1], "variant_mutation")) ctx.ls[OWN_VARIANT_ENTRY + 2] ^= 1;
            if (cycle == 2 && !strcmp(argv[1], "variant_unowned")) {
                ctx.image_id = 123; ctx.initial_code_index = 0; ctx.pc = OWN_VARIANT_ENTRY;
            }
            if (cycle == 2 && !strcmp(argv[1], "variant_unbound")) {
                ctx.initial_code_index = 0;
            }
            spu_run_with_halt(spu_indirect_branch, &ctx);
            if (ctx.gpr[3]._u32[0] != (cycle == 1 ? 9u : 7u) || ctx.status != SPU_STATUS_STOPPED_BY_STOP) return 25;
        }
        puts("SPU AOT variants: original lifted caller, warm-cache swaps and native results verified");
        ctx.pc = 0x104; ctx.status = SPU_STATUS_RUNNING;
        spu_run_with_halt(spu_indirect_branch, &ctx);
        if (ctx.status != SPU_STATUS_STOPPED_BY_STOP || ctx.gpr[3]._u32[0] != 7u) return 26;
        vm_shutdown(); return 0;
    }
    const uint8_t input[16] = {0,0,0,41, 0,0,0,9, 0,0,0,99, 0,0,0,0};
    const uint8_t expected[16] = {0,0,0,42, 0,0,0,10, 0,0,0,100, 0,0,0,1};
    memcpy(vm_base + 0x20000, input, 16);
    if (argc > 1 && !strcmp(argv[1], "segmented_reload")) {
        const uint8_t disposable[] = {0x40,0x80,0x03,0x83};
        spu_overlay_code_segment parts[34] = {{0, sizeof own_spu_bytes, own_spu_bytes}};
        spu_context_init(&ctx, 0); ctx.image_id = 123;
        memcpy(ctx.ls, own_spu_bytes, sizeof own_spu_bytes);
        for (unsigned i = 1; i < 34; ++i) {
            const uint32_t address = 0x300 + (i - 1) * 8;
            parts[i] = (spu_overlay_code_segment){address, sizeof disposable, disposable};
            memcpy(ctx.ls + address, disposable, sizeof disposable);
        }
        if (!spu_overlay_register_initial_image(125, parts, 34) ||
            !spu_overlay_register_initial_payload(125, 0, 0x404, spu_workload_fingerprint(ctx.ls, 0x404))) return 30;
        spu_begin_image(125); spu_recomp_register();
        spu_register_function(0x400, terminal_leaf); spu_begin_image(0);
        spu_overlay_note_get(&ctx, 0x30000, ctx.ls, 0x404);
        /* Both code segments match, but a split payload is not ready until
         * the data between them matches as well. */
        ctx.ls[0x3ff] ^= 1;
        if (spu_lifted_lookup(&ctx, 0)) return 36;
        ctx.ls[0x3ff] ^= 1;
        if (spu_lifted_lookup(&ctx, 0) != spu_func_00000000 ||
            spu_lifted_lookup(&ctx, 0x400) != terminal_leaf) return 31;
        spu_code_enter(&ctx, &parts[0], 0);
        /* A store in an interior data gap must not open either neighbour. */
        spu_ls_write32(&ctx, 0x344, 73);
        if (!spu_code_write_needs_check(&ctx, 0x340, 4) ||
            !spu_code_write_needs_check(&ctx, 0x348, 4)) return 37;
        spu_ls_write32(&ctx, 0x400, 0);
        if (spu_lifted_lookup(&ctx, 0x400)) return 32;
        if (spu_lifted_lookup(&ctx, 0) != spu_func_00000000) {
            fputs("unchanged SPU code was rejected after reclaiming another segment\n", stderr); return 33;
        }
        ctx.status = SPU_STATUS_RUNNING;
        spu_run_with_halt(spu_func_00000000, &ctx);
        if (memcmp(vm_base + 0x20000, expected, sizeof expected) || ctx.status != SPU_STATUS_STOPPED_BY_STOP) return 34;
        /* An unrelated DMA source still revokes the previous code owner. */
        spu_overlay_note_get(&ctx, 0x90000, ctx.ls + 0x400, 4);
        if (spu_lifted_lookup(&ctx, 0)) return 35;
        vm_shutdown(); puts("SPU segment reclamation: unchanged lifted DMA/arithmetic executes, changed target and unrelated replacement reject");
        return 0;
    }
    if (argc > 1) vm_base[0x20003] = 40; /* Deliberate input fault for the negative control. */
    spu_context_init(&ctx, 0);
    if (argc > 1 && !strcmp(argv[1], "stop_unowned")) {
        ctx.stop_code = 0x102;
        spu_stop(&ctx); return 23;
    }
    if (argc > 1 && !strcmp(argv[1], "spurs_service_unprepared")) {
        ctx.image_id = 123;
        ctx.pc = SPURS_TASKSET_PM_SYSCALL_LS;
        spu_ls_write32(&ctx, 0x27C4, SPURS_TASKSET_PM_SYSCALL_LS);
        spu_indirect_branch(&ctx); return 21;
    }
    const uint32_t before = (uint32_t)ppu_timebase_now();
    spu_thread_decrementer_init(&ctx, 2);
    const uint32_t after = (uint32_t)ppu_timebase_now();
    if (!ctx.dec_base_ticks || (uint32_t)(~ctx.decrementer - before) > (uint32_t)(after - before) ||
        ~ctx.decrementer != (uint32_t)ctx.dec_base_ticks) return 6;
    const uint32_t synced = ~spu_rdch(&ctx, SPU_RdDec)._u32[0];
    if (synced - after > (uint32_t)ppu_timebase_now() - after) return 8;
    spu_wrch(&ctx, SPU_WrDec, spu_make_preferred_u32(42));
    const uint64_t stamp = ctx.dec_base_ticks;
    if (ctx.decrementer != 42 || !stamp) return 9;
    /* Advance the elapsed interval past a wrap, without waiting 54 seconds. */
    ctx.dec_base_ticks -= (UINT64_C(1) << 32) + 1234;
    const uint32_t elapsed_before = (uint32_t)(ppu_timebase_now() - stamp);
    const uint32_t elapsed = 42u - spu_rdch(&ctx, SPU_RdDec)._u32[0] - 1234u;
    if (elapsed - elapsed_before > (uint32_t)(ppu_timebase_now() - stamp) - elapsed_before) return 10;
    spu_thread_decrementer_init(&ctx, 0);
    if (ctx.decrementer || !ctx.dec_base_ticks) return 7;
    const uint8_t own_code[4] = {0x40, 0x80, 0x03, 0x83};
    const spu_overlay_code_segment segment = {0x3000, 4, own_code};
    if (!spu_overlay_register_initial_image(123, &segment, 1)) return 2;
    if (!spu_overlay_register_initial_image(123, &segment, 1)) return 8;
    const uint8_t changed_code[4] = {0x40, 0x80, 0x03, 0x84};
    const spu_overlay_code_segment changed_segment = {0x3000, 4, changed_code};
    if (spu_overlay_register_initial_image(123, &changed_segment, 1)) return 9;
    ctx.image_id = 123;
    if (spu_overlay_bind_initial_image(&ctx)) return 3;
    memcpy(ctx.ls + 0x3000, own_code, 4);
    if (!spu_overlay_bind_initial_image(&ctx)) return 4;
    /* Before any overlay is loaded the initial image already covers its
     * quadword. A failed rebind must not leave stale coverage behind. */
    if (ctx.code_initial_map[0x3000 >> 10] != 1) return 141;
    ctx.ls[0x3003] ^= 1;
    if (spu_overlay_bind_initial_image(&ctx) || ctx.code_initial_map[0x3000 >> 10]) return 142;
    ctx.ls[0x3003] ^= 1;
    if (!spu_overlay_bind_initial_image(&ctx)) return 143;
    spu_code_enter(&ctx, &segment, 0);
    if (argc > 1 && !strcmp(argv[1], "code_entry_mutation")) {
        ctx.ls[0x3003] ^= 1;
        spu_code_enter(&ctx, &segment, 0);
        return 73;
    }
    /* A segment is compared once; a reported write that meets it ends its proof alone. */
    const uint8_t other_code[4] = {0, 0, 0, 0};
    const spu_overlay_code_segment other = {0x5000, 4, other_code};
    spu_code_enter_inline(&ctx, &segment, 0);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x3000)] != &segment) return 90;
    spu_code_enter_inline(&ctx, &other, 0);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5000)] != &other) return 91;
    for (unsigned twice = 0; twice < 2; ++twice)
        for (uint32_t beside = 0x2FF0; beside <= 0x5010; beside += beside == 0x2FF0 || beside == 0x4FF0 ? 0x20 : 0x1FE0)
            spu_ls_write32(&ctx, beside, beside);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x3000)] != &segment ||
        ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5000)] != &other) return 98;
    /* Later stores skip the report everywhere but at both kept segments. */
    (void)spu_lifted_lookup(&ctx, 0x3000); /* only a dispatched context proves quadwords */
    spu_ls_write32(&ctx, 0x4000, 1);
    if (!spu_ls_stores_proved(&ctx, 0x3010, 0x1FF0) || spu_ls_stores_proved(&ctx, 0x3010, 0x2000) ||
        spu_ls_stores_proved(&ctx, 0x3000, 16) || !spu_ls_stores_proved(&ctx, 0x5010, SPU_LS_SIZE - 0x5010) ||
        spu_ls_stores_proved(&ctx, 0x5010, SPU_LS_SIZE - 0x5000) || spu_ls_stores_proved(&ctx, SPU_LS_SIZE - 16, 32) ||
        spu_code_write_needs_check(&ctx, 0x4FFC, 4) || !spu_code_write_needs_check(&ctx, 0x4FFC, 8)) return 101;
    spu_ls_write32(&ctx, 0x3000, argc > 1 && !strcmp(argv[1], "code_known_mutation") ? 0 : 0x40800383);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x3000)] || ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5000)] != &other) return 99;
    /* The written quadword is the owner's and stays checked, like the other segment's. */
    spu_ls_write32(&ctx, 0x4000, 2);
    if (spu_ls_stores_proved(&ctx, 0x3000, 16) || spu_ls_stores_proved(&ctx, 0x5000, 16) ||
        !spu_ls_stores_proved(&ctx, 0x4000, 0x1000)) return 102;
    /* A quadword written with its own value keeps the comparison of its code. */
    u128 quadword = spu_ls_read128(&ctx, 0x5000);
    if (argc > 1 && !strcmp(argv[1], "code_store_mutation")) quadword._u32[0] ^= 1;
    spu_ls_write128(&ctx, 0x5000, quadword);
    if (argc > 1 && !strcmp(argv[1], "code_store_mutation")) return 112;
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5000)] != &other) return 113;
    /* Code that starts to run where stores were free closes its quadwords, and they open
     * again once it was written over and the kept comparison dropped. */
    const uint8_t late_code[4] = {0, 0, 0, 0};
    const spu_overlay_code_segment late = {0x6000, 4, late_code};
    if (!spu_ls_stores_proved(&ctx, 0x6000, 16)) return 114;
    spu_code_enter_inline(&ctx, &late, 0);
    if (spu_ls_stores_proved(&ctx, 0x6000, 16) || !spu_ls_stores_proved(&ctx, 0x6010, 16)) return 115;
    /* The window is the longest open run: here from behind the late segment to the end. */
    if (ctx.code_window_low != 0x6010 || ctx.code_window_size != SPU_LS_SIZE - 0x6010) return 117;
    spu_code_enter_inline(&ctx, &other, 0);
    for (uint32_t turn = 1; turn < 3; ++turn) spu_ls_write32(&ctx, 0x6000, turn);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x6000)] || !spu_ls_stores_proved(&ctx, 0x6000, 16) ||
        spu_ls_read32(&ctx, 0x6000) != 2) return 116;
    if (ctx.code_window_low != 0x5010 || ctx.code_window_size != SPU_LS_SIZE - 0x5010) return 118;
    /* A short probe sees the closed bit just behind the second run.
     * Keep advancing, including when the winning run straddles two words. */
    {
        static spu_context fragmented;
        fragmented.ls = fragmented.ls_store;
        fragmented.active_code = &other;
        fragmented.dcache_id = 1;
        memset(fragmented.code_initial_map, 0xFF, sizeof fragmented.code_initial_map);
        fragmented.code_initial_map[0] = ~(UINT64_C(0xF) | (UINT64_C(0x1FF) << 5) | (UINT64_C(0xFF) << 56));
        fragmented.code_initial_map[1] = ~UINT64_C(0xF);
        spu_code_write_check(&fragmented, 0, 16);
        if (fragmented.code_window_low != 56 * 16 || fragmented.code_window_size != 12 * 16) return 129;
    }
    /* Relocated code is compared once at each address: a write there ends only that one. */
    const spu_overlay_code_segment moving = {0x7000, 4, late_code};
    spu_code_enter_inline(&ctx, &moving, 0x1000);
    spu_code_enter_inline(&ctx, &moving, 0x2000);
    spu_code_enter_inline(&ctx, &other, 0);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x7000)] || ctx.code_known_delta[SPU_CODE_KNOWN_SLOT(0x8000)] != 0x1000 ||
        ctx.code_known[SPU_CODE_KNOWN_SLOT(0x8000)] != &moving || ctx.code_known[SPU_CODE_KNOWN_SLOT(0x9000)] != &moving ||
        spu_ls_stores_proved(&ctx, 0x8000, 16) || spu_ls_stores_proved(&ctx, 0x9000, 16) ||
        !spu_ls_stores_proved(&ctx, 0x7000, 16)) return 119;
    spu_ls_write32(&ctx, 0x8000, 1);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x8000)] || ctx.code_known[SPU_CODE_KNOWN_SLOT(0x9000)] != &moving) return 120;
    if (argc > 1 && !strcmp(argv[1], "code_moved_mutation")) { spu_code_enter_inline(&ctx, &moving, 0x1000); return 121; }
    spu_ls_write32(&ctx, 0x8000, 0); spu_ls_write32(&ctx, 0x9000, 1); spu_ls_write32(&ctx, 0x9000, 0);
    /* However code and stores alternate, the window stays inside the open quadwords, and it grows
     * back once the code is gone. */
    static uint8_t blank[0x900];
    static spu_overlay_code_segment places[4000];
    for (uint32_t turn = 0, seed = 1; turn < 4000; ++turn) {
        seed = seed * 1103515245u + 12345u;
        const uint32_t at = 0x8000 + (seed >> 8 & 0x1FFF0u), size = 4u + (seed >> 26) * 32u;
        spu_overlay_code_segment* place = &places[turn];
        if (seed >> 30 & 1u) {
            memset(ctx.ls + at, 0, size); spu_code_write_check(&ctx, at, size);
        } else {
            *place = (spu_overlay_code_segment){at, size, blank};
            memset(ctx.ls + at, 0, size); spu_code_write_check(&ctx, at, size);
            spu_code_enter_inline(&ctx, place, 0);
            spu_code_enter_inline(&ctx, &other, 0);
        }
        if ((turn & 127u) == 127u) {
            /* Compare a full rebuild across fragmented and contiguous code with
             * an independent scan of every quadword, including the last. */
            ctx.code_owner_valid = 0;
            ctx.code_window_size = 0;
            memset(ctx.code_open_map, 0, sizeof ctx.code_open_map);
            spu_code_write_check(&ctx, 0x4000, 16);
            uint32_t best = 0, run = 0, low = 0;
            for (uint32_t q = 0; q < SPU_LS_SIZE; q += 16) {
                run = spu_code_quads_open(&ctx, q, 1) ? run + 16 : 0;
                if (run > best) { best = run; low = q + 16 - run; }
            }
            if (best != ctx.code_window_size || (best && low != ctx.code_window_low)) return 128;
        }
        for (uint32_t quad = ctx.code_window_low; quad < ctx.code_window_low + ctx.code_window_size; quad += 16)
            if (!spu_code_quads_open(&ctx, quad, 1)) return 125;
        if (ctx.code_window_low + ctx.code_window_size > SPU_LS_SIZE || ctx.code_window_size & 15u) return 126;
    }
    memset(ctx.ls + 0x8000, 0, 0x21000);
    for (uint32_t turn = 0; turn < 2; ++turn) spu_code_write_check(&ctx, 0x8000, 0x21000);
    if (ctx.code_window_low > 0x8000 || ctx.code_window_low + ctx.code_window_size < 0x29000) return 127;
    spu_code_enter_inline(&ctx, &segment, 0);
    if (argc > 1 && !strcmp(argv[1], "code_known_mutation")) return 100;
    /* The bit an image's code asks for says the same as the slot: it falls to a write that meets
     * the segment and to another segment kept at its address, alone. */
    {
        static const uint8_t blank_code[8];
        static uint32_t image = SPU_CODE_PROVED_BYTES, second = SPU_CODE_PROVED_BYTES, large = SPU_CODE_PROVED_BYTES;
        const spu_overlay_code_segment listed[2] = {{0x5400, 8, blank_code}, {0x5410, 8, blank_code}}, twin = {0x5400, 4, blank_code};
        for (unsigned twice = 0; twice < 2; ++twice)
            for (unsigned i = 0; i < 2; ++i) {
                spu_code_enter_listed(&ctx, &listed[i], &image, 10, i + 8);
                if (ctx.active_code != &listed[i] || ctx.active_code_delta) return 128;
            }
        if (image >= SPU_CODE_PROVED_BYTES || ctx.code_proved[image + 1] != 3 || ctx.code_proved[image]) return 129;
        spu_code_enter_listed(&ctx, &segment, &second, 1, 0);
        if (second != image + 2 || ctx.code_proved[second] != 1) return 130;
        spu_ls_write32(&ctx, 0x5404, 1);
        if (ctx.code_proved[image + 1] != 2 || ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5400)]) return 131;
        if (argc > 1 && !strcmp(argv[1], "code_listed_mutation")) { spu_code_enter_listed(&ctx, &listed[0], &image, 10, 8); return 132; }
        const uint32_t limit = SPU_CODE_PROVED_IMAGE * 8u;
        if (argc > 1 && !strcmp(argv[1], "code_oversize_mutation")) {
            spu_code_enter_listed(&ctx, &listed[0], &large, limit + 1, limit);
            return 152;
        }
        spu_ls_write32(&ctx, 0x5404, 0);
        spu_code_enter_listed(&ctx, &listed[0], &image, 10, 8);
        if (ctx.code_proved[image + 1] != 3) return 133;
        spu_code_enter_inline(&ctx, &twin, 0);
        if (ctx.code_proved[image + 1] != 2) return 134;
        /* An image too large for the run it may take, and one that finds none left, ask by address. */
        spu_code_enter_listed(&ctx, &listed[0], &large, SPU_CODE_PROVED_IMAGE * 8 + 1, 3);
        if (large != SPU_CODE_PROVED_BYTES || ctx.active_code != &listed[0]) return 135;
        spu_code_enter_listed(&ctx, &listed[1], &large, limit + 1, limit);
        if (large != SPU_CODE_PROVED_BYTES || ctx.active_code != &listed[1] || ctx.active_code_delta) return 153;
        for (unsigned i = 0; i < SPU_CODE_PROVED_BYTES / SPU_CODE_PROVED_IMAGE; ++i) {
            large = SPU_CODE_PROVED_BYTES;
            spu_code_enter_listed(&ctx, &listed[0], &large, limit, limit - 1);
            if (!i && (large == SPU_CODE_PROVED_BYTES || !(ctx.code_proved[large + SPU_CODE_PROVED_IMAGE - 1] & 0x80))) return 154;
        }
        if (large != SPU_CODE_PROVED_BYTES || ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5400)] != &listed[0]) return 136;
        for (unsigned i = 0; i < SPU_CODE_PROVED_IMAGE; ++i) if (ctx.code_proved[SPU_CODE_PROVED_BYTES + i]) return 137;
        spu_code_known_forget(&ctx);
        for (unsigned i = 0; i < SPU_CODE_PROVED_BYTES; ++i) if (ctx.code_proved[i]) return 138;
        spu_code_enter_listed(&ctx, &segment, &second, 1, 0);
    }
    /* A dropped comparison takes the marks of its other quadwords along, but not those a
     * kept neighbour still needs. */
    static const uint8_t stub_code[0x48];
    const spu_overlay_code_segment stub = {0x5800, sizeof stub_code, stub_code}, beside_stub = {0x5848, 8, stub_code};
    spu_code_enter_inline(&ctx, &stub, 0);
    spu_code_enter_inline(&ctx, &beside_stub, 0);
    spu_code_enter_inline(&ctx, &segment, 0);
    if ((ctx.code_known_map[0x5800 >> 10] & 0x1F) != 0x1F) return 103;
    spu_ls_write32(&ctx, 0x5810, 1);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5800)] || ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5848)] != &beside_stub ||
        (ctx.code_known_map[0x5800 >> 10] & 0x1F) != 0x10) return 104;
    spu_ls_write32(&ctx, 0x5810, 0);
    /* Four shared slots across an unfolded map word boundary. Drop the
     * middle comparison, retaining both edges and an unrelated bank. */
    {
        static spu_context spans;
        spans.ls = spans.ls_store;
        const spu_overlay_code_segment left = {0x7FDC, 12, stub_code};
        const spu_overlay_code_segment middle = {0x7FE0, 0x48, stub_code};
        const spu_overlay_code_segment right = {0x8024, 12, stub_code};
        const spu_overlay_code_segment alias = {0x18000, 16, stub_code};
        spu_code_known_note(&spans, &left, 0);
        spu_code_known_note(&spans, &middle, 0);
        spu_code_known_note(&spans, &right, 0);
        spu_code_known_note(&spans, &alias, 0);
        spu_code_write_check(&spans, 0x8004, 4);
        if (spans.code_known[SPU_CODE_KNOWN_SLOT(0x7FE0)] ||
            spans.code_known[SPU_CODE_KNOWN_SLOT(0x18000)] != &alias ||
            spans.code_known_map[0x7C00 >> 10] != (UINT64_C(3) << 61) ||
            spans.code_known_map[0x8000 >> 10] != 4) return 146;
        spu_code_known_note(&spans, &middle, 0);
        spu_code_write_check(&spans, 0x8010, 32);
        if (spans.code_known[SPU_CODE_KNOWN_SLOT(0x7FE0)] ||
            spans.code_known[SPU_CODE_KNOWN_SLOT(0x8024)] ||
            spans.code_known_map[0x7C00 >> 10] != (UINT64_C(3) << 61) ||
            spans.code_known_map[0x8000 >> 10]) return 147;
    }
    /* A copy as long as the whole slot window still ends only the comparisons it meets. */
    memset(ctx.ls + 0x10000, 0, 0x10000);
    spu_code_write_check(&ctx, 0x10000, 0x10000);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5848)] != &beside_stub ||
        ctx.code_known[SPU_CODE_KNOWN_SLOT(0x3000)] != &segment) return 105;
    const spu_overlay_code_segment high_stub = {0x10040, 64, stub_code};
    spu_code_enter_inline(&ctx, &high_stub, 0);
    spu_code_enter_inline(&ctx, &segment, 0);
    /* A GET ends only the comparisons in the KiBs whose bytes it changes. */
    static uint8_t job[0x1000];
    const spu_overlay_code_segment last_stub = {0x10BFC, 8, stub_code};
    spu_code_enter_inline(&ctx, &last_stub, 0);
    spu_code_enter_inline(&ctx, &segment, 0);
    /* Both unaligned edges are open. A closed interior word must still revoke
     * its own comparison, without touching either neighbouring segment. */
    const spu_overlay_code_segment inner_stub = {0x10400, 4, stub_code};
    spu_code_enter_inline(&ctx, &inner_stub, 0);
    spu_code_enter_inline(&ctx, &segment, 0);
    job[0x400] = 1;
    spu_code_get(&ctx, 0x10081, job + 0x81, 0xBEF - 0x81);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x10400)] || ctx.ls[0x10400] != 1) return 193;
    job[0x400] = 0;
    spu_code_get(&ctx, 0x10000, job, sizeof job);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x10040)] != &high_stub ||
        ctx.code_known[SPU_CODE_KNOWN_SLOT(0x10BFC)] != &last_stub) return 107;
    job[0x400] = 1; job[0xC03] = argc > 1 && !strcmp(argv[1], "code_get_mutation");
    spu_code_get(&ctx, 0x10000, job, sizeof job);
    if (memcmp(ctx.ls + 0x10000, job, sizeof job) || ctx.code_known[SPU_CODE_KNOWN_SLOT(0x10040)] != &high_stub) return 108;
    if (argc > 1 && !strcmp(argv[1], "code_get_mutation")) {
        if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x10BFC)]) return 109;
        spu_code_enter_inline(&ctx, &last_stub, 0);
        return 110;
    }
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x10BFC)] != &last_stub) return 111;
    /* Both an unaligned vector and its short tail may invalidate a proof.
     * Changing the source just beyond the transfer must not invalidate it. */
    const uint32_t kept = SPU_CODE_KNOWN_SLOT(0x10040);
    job[0x40] = 1;
    spu_code_get(&ctx, 0x10003, job + 3, 61);
    if (ctx.code_known[kept] != &high_stub || ctx.ls[0x10040]) return 144;
    spu_code_get(&ctx, 0x10003, job + 3, 62);
    if (ctx.code_known[kept] || ctx.ls[0x10040] != 1) return 145;
    job[0x40] = 0;
    spu_code_get(&ctx, 0x10040, job + 0x40, 1);
    spu_code_enter_inline(&ctx, &high_stub, 0);
    spu_code_enter_inline(&ctx, &segment, 0);
    job[0x41] = 0x80;
    spu_code_get(&ctx, 0x1003F, job + 0x3F, 33);
    if (ctx.code_known[kept] || ctx.ls[0x10041] != 0x80) return 146;
    job[0x41] = 0;
    spu_code_get(&ctx, 0x10041, job + 0x41, 1);
    spu_code_enter_inline(&ctx, &high_stub, 0);
    spu_code_enter_inline(&ctx, &segment, 0);
    spu_code_write_check(&ctx, 0x10000, 0x10000);
    if (ctx.code_known[SPU_CODE_KNOWN_SLOT(0x10040)] || ctx.code_known_map[0x10040 >> 10] ||
        ctx.code_known[SPU_CODE_KNOWN_SLOT(0x5848)] != &beside_stub) return 106;
    if (argc > 1 && !strcmp(argv[1], "code_mutation")) {
        spu_ls_write32(&ctx, 0x3000, 0);
        return 5;
    }
    spu_ls_write32(&ctx, 0x3000, 0x40800383);
    spu_ls_write32(&ctx, 0x3010, 0xDEADBEEF);
    const spu_overlay_code_segment streamed = {0, sizeof own_spu_bytes, own_spu_bytes};
    if (!spu_overlay_register_initial_image(124, &streamed, 1)) return 10;
    const uint64_t streamed_fingerprint = spu_workload_fingerprint(own_spu_bytes, sizeof own_spu_bytes);
    if (!spu_overlay_register_initial_payload(124, 0, sizeof own_spu_bytes, streamed_fingerprint) ||
        spu_overlay_register_initial_payload(124, 0, sizeof own_spu_bytes, streamed_fingerprint ^ 1)) return 17;
    spu_begin_image(124); spu_recomp_register(); spu_begin_image(0);
    spu_workload_register_img(spu_workload_fingerprint(own_spu_bytes, sizeof own_spu_bytes), spu_func_00000000, 124, "own streamed image");
    static spu_context split;
    spu_context_init(&split, 1); split.image_id = 123;
    /* Neither an unrelated page nor a different address on a registered
     * page may acquire residency from identical bytes. */
    for (uint32_t dst=0x2FF0;dst<=0x3010;dst+=0x20) {
        memcpy(split.ls+dst,own_spu_bytes,sizeof own_spu_bytes);
        spu_overlay_note_get(&split,0x20000,split.ls+dst,sizeof own_spu_bytes);
        if (split.resident_code[0].image_id) return 21;
    }
    const size_t half = sizeof own_spu_bytes / 2;
    memcpy(split.ls, own_spu_bytes, half);
    spu_overlay_note_get(&split, 0x20000, split.ls, (uint32_t)half);
    if (spu_lifted_lookup(&split, 0)) return 18;
    memcpy(split.ls + half, own_spu_bytes + half, sizeof own_spu_bytes - half);
    split.ls[sizeof own_spu_bytes - 1] ^= 1;
    spu_overlay_note_get(&split, 0x20000 + (uint32_t)half, split.ls + half, (uint32_t)(sizeof own_spu_bytes - half));
    if (spu_lifted_lookup(&split, 0)) return 19;
    split.ls[sizeof own_spu_bytes - 1] ^= 1;
    if (spu_lifted_lookup(&split, 0) != spu_func_00000000) return 20;
    memcpy(ctx.ls, own_spu_bytes, sizeof own_spu_bytes);
    ctx.ls[4] ^= 1;
    spu_overlay_note_get(&ctx, 0x20000, ctx.ls, sizeof own_spu_bytes);
    if (spu_lifted_lookup(&ctx, 0)) return 11;
    ctx.ls[4] ^= 1;
    spu_overlay_note_get(&ctx, 0x20000, ctx.ls, sizeof own_spu_bytes);
    if (ctx.resident_code[0].image_id!=124) return 22;
    if (spu_lifted_lookup(&ctx, 0) != spu_func_00000000) return 12;
    if (argc > 1 && !strcmp(argv[1], "overlay_mutation")) {
        ctx.image_id = 124;
        spu_code_enter(&ctx, &streamed, 0);
        spu_ls_write32(&ctx, 0, 0); return 13;
    }
    if (argc > 1 && !strcmp(argv[1], "overlay_stale_return")) {
        spu_code_enter(&ctx, &streamed, 0);
        SPU_CODE_SAVE(&ctx);
        spu_code_enter(&ctx, &segment, 0);
        spu_ls_write32(&ctx, 0, 0);
        SPU_CODE_RESTORE(&ctx); return 15;
    }
    spu_ls_write32(&ctx, 0, 0);
    if (spu_lifted_lookup(&ctx, 0)) return 14;
    memcpy(ctx.ls, own_spu_bytes, sizeof own_spu_bytes);
    spu_overlay_note_get(&ctx, 0x20000, ctx.ls, sizeof own_spu_bytes);
    if (spu_lifted_lookup(&ctx, 0) != spu_func_00000000) return 16;
    spu_recomp_register();
    spu_run_with_halt(spu_func_00000000, &ctx);
    int ok = !memcmp(ctx.ls + 0x100, expected, 16) &&
             !memcmp(vm_base + 0x20000, expected, 16) &&
             ctx.status == SPU_STATUS_STOPPED_BY_STOP;
    ctx.status = SPU_STATUS_RUNNING;
    const int halted = spu_run_with_halt(terminal_outer, &ctx);
    if (!halted || continued_after_stop || ctx.status != SPU_STATUS_STOPPED_BY_STOP || ctx.stop_code != 0x102) {
        fprintf(stderr, "terminal stop resumed host callers: halted=%d continued=%d\n", halted, continued_after_stop);
        return 22;
    }
    /* Dense overlays may straddle two map words, end at the last LS byte,
     * or start between quadwords. Check the merged map against byte ranges. */
    const uint32_t origin = 0x14000, ea = 0xAB0000, span = 0x810;
    const spu_overlay_code_segment pieces[] = {
        {origin + 0x80C, 4, blank}, {origin + 12, 12, blank},
        {origin + 0x3FC, 8, blank}, {origin + 4, 12, blank}};
    if (!spu_overlay_register_verified_reloc(ea, origin, span, 190, pieces, 4)) return 150;
    const uint32_t bases[] = {0x9000, 0x9010, 0x93F0, 0x93F4, SPU_LS_SIZE - span};
    for (unsigned k = 0; k < sizeof bases / sizeof bases[0]; ++k) {
        const uint32_t base = bases[k];
        spu_context_init(&ctx, 0); ctx.image_id = 123;
        (void)spu_lifted_lookup(&ctx, 0x3FFF0);
        memcpy(ctx.ls + segment.lsa, own_code, sizeof own_code);
        spu_code_enter(&ctx, &segment, 0);
        spu_overlay_note_get(&ctx, ea, ctx.ls + base, span);
        spu_code_write_check(&ctx, 0x4000, 16);
        uint64_t reference[SPU_LS_SIZE / 1024] = {0};
        for (unsigned j = 0; j < 4; ++j)
            for (unsigned offset = 0; offset < pieces[j].size; ++offset) {
                uint32_t a = base + pieces[j].lsa - origin + offset;
                reference[a >> 10] |= UINT64_C(1) << ((a >> 4) & 63);
            }
        if (!ctx.code_owner_valid || memcmp(ctx.code_owner_map, reference, sizeof reference)) return 151;
    }
    printf("SPU AOT: real MFC GET + arithmetic + PUT, all 16 bytes %s\n", ok ? "verified" : "FAILED");
    vm_shutdown();
    return !ok;
}
