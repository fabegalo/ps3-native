"""Own random SPU control flow, lifted with and without register regions."""
from pathlib import Path
import random
import sys

CODE, CODE_SIZE = 0x10000, 0x400
POOL = 0x20400   # constants of the image, where the random stores also reach


def segment(first, size):
    values = ','.join(str((first + b) * 7 & 255) for b in range(size))
    return [f'static const uint8_t code_{first}_{size}_bytes[] = {{{values}}};',
            f'static const spu_overlay_code_segment code_{first}_{size} = {{{CODE + first}, {size}, code_{first}_{size}_bytes}};']


def body(rng, segments):
    """Lines the lifter emits: loops, branches, entries, observers and exits. Every
    backward branch spends r20, so each function ends."""
    data, addresses = range(10, 18), (3, 4, 5)
    reg = lambda: f'ctx->gpr[{rng.choice(data)}]'
    blocks = rng.randint(2, 9)
    labels = [f'loc_{CODE + 16 * i:08X}' for i in range(blocks)]

    def pure():
        if rng.random() < .35:
            name, operands = rng.choice((('fa', 2), ('fs', 2), ('fm', 2), ('fma', 3), ('fms', 3), ('fnms', 3)))
            return f'{reg()} = spu_{name}({", ".join(reg() for _ in range(operands))});'
        if rng.random() < .25:
            # r7 and r8 mostly hold an insertion control, and sometimes something else.
            control = f'ctx->gpr[{rng.choice((7, 8))}]'
            return rng.choice((f'{control} = spu_ls_read128(ctx, 0x{POOL + 16 * rng.randrange(4):X});',
                               f'{control} = spu_c{rng.choice("bhwd")}d({reg()}, {rng.randint(-64, 63)});',
                               f'{control} = spu_c{rng.choice("bhwd")}x({reg()}, {reg()});',
                               *[f'{reg()} = spu_shufb({reg()}, {reg()}, {control});'] * 5,
                               f'{control} = spu_{rng.choice(("a", "xor"))}({reg()}, {reg()});'))
        kind, address = rng.randrange(10), f'ctx->gpr[{rng.choice(addresses)}]'
        where = f'{address}._u32[0] + {rng.choice((0, 0x10, 0x20, -0x10, 0x18, 0x100)):#x}'
        if rng.random() < .15:
            where = f'{address}._u32[0] + ctx->gpr[6]._u32[0]'
        if kind < 3:
            return f'{reg()} = spu_ls_read128(ctx, {where});'
        if kind < 5:
            return f'spu_ls_write128(ctx, {where}, {reg()});'
        if kind == 5:
            return f'{address} = spu_ai({address}, {rng.choice((16, -16, 32, 4))});'
        return rng.choice((f'{reg()} = spu_a({reg()}, {reg()});', f'{reg()} = spu_xor({reg()}, {reg()});',
                           f'{reg()} = spu_ai({reg()}, {rng.randint(-99, 99)});', f'{reg()} = spu_selb({reg()}, {reg()}, {reg()});',
                           '/* nop */;'))

    lines = []
    for i, label in enumerate(labels):
        if rng.random() < .85:
            lines.append(label + ':')
            interrupt = rng.random() < .4
            if interrupt:
                lines += [f'    ctx->pc = 0x{CODE + 16 * i:X};',
                          '    if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) { g_spu_trampoline_fn = pending; return; }']
            if rng.random() < (.8 if interrupt else .3):
                first, size = 16 * rng.randrange(40), 16 * rng.randint(1, 12)
                segments.add((first, size))
                lines += ['#ifdef PS3_NATIVE_STRICT', f'spu_code_enter_inline(ctx, &code_{first}_{size}, 0);', '#endif']
        if not i:
            # Two controls after an aligned adjustment, then an odd step
            # that invalidates the alignment proof for subsequent controls.
            lines += ['    ctx->gpr[1] = spu_ai(ctx->gpr[1], -304);',
                      '    ctx->gpr[7] = spu_cwd(ctx->gpr[1], 4);',
                      '    ctx->gpr[8] = spu_cwd(ctx->gpr[1], -8);',
                      '    ctx->gpr[10] = spu_ls_read128(ctx, ctx->gpr[3]._u32[0] + 0x10);',
                      '    ctx->gpr[11] = spu_ls_read128(ctx, ctx->gpr[3]._u32[0] + 0x20);',
                      '    ctx->gpr[12] = spu_shufb(ctx->gpr[10], ctx->gpr[11], ctx->gpr[7]);',
                      '    ctx->gpr[13] = spu_shufb(ctx->gpr[11], ctx->gpr[10], ctx->gpr[8]);',
                      '    ctx->gpr[1] = spu_ai(ctx->gpr[1], 5);',
                      '    ctx->gpr[14] = spu_cwd(ctx->gpr[1], 0);']
        lines += ['    ' + pure() for _ in range(rng.choice((0, 1, 2, 3, 5, 9)))]
        if rng.random() < .2:
            lines.append('    observe(ctx);')
        if rng.random() < .15:
            lines.append(f'    if ({reg()}._u32[0] {rng.choice(("==", "!="))} 0) {{ SPU_RET(ctx); }}')
        shape = rng.randrange(6)
        targets = [t for t in labels if t + ':' in lines]
        if shape < 3 and targets:
            lines += ['    ctx->gpr[20] = spu_ai(ctx->gpr[20], -1);', '    ctx->gpr[21] = spu_cgti(ctx->gpr[20], 0);',
                      f'    if (ctx->gpr[21]._u32[0] != 0) goto {rng.choice([rng.choice(targets), targets[-1]])};']
        elif shape < 5:
            lines.append(f'    if ({reg()}._u16[0] {rng.choice(("==", "!="))} 0) goto FORWARD;')
        elif rng.random() < .3:
            lines.append('    goto FORWARD;')
    # A forward branch takes any label after it; without one it goes to the end.
    for i, line in enumerate(lines):
        if 'FORWARD' in line:
            later = [l[:-1] for l in lines[i:] if l.startswith('loc_')] + ['loc_0001FFF0']
            lines[i] = line.replace('FORWARD', rng.choice(later))
    return [*lines, 'loc_0001FFF0:', f'    {reg()} = spu_ai({reg()}, 1);', f'    {reg()} = spu_a({reg()}, {reg()});', '    SPU_RET(ctx);']


def generate(root, out, seed=1, count=80):
    sys.path.insert(0, str(Path(root) / 'external/ps3recomp/tools'))
    from spu_lifter import SPULifter
    rng, source, segments, regions, resumed = random.Random(seed), [], set(), 0, []
    constants = bytes(rng.choice((rng.randrange(32), rng.randrange(256))) for _ in range(64))
    pool = lambda address: constants[address-POOL:address-POOL+16]
    for n in range(count):
        lines = body(rng, segments)
        if n == 0:
            # A single register block, outside any multi-block region.
            # Force an observable store between dependent float groups.
            prefix = ['    ctx->gpr[10] = spu_fm(ctx->gpr[10], ctx->gpr[11]);',
                      '    ctx->gpr[12] = spu_fma(ctx->gpr[10], ctx->gpr[13], ctx->gpr[12]);',
                      '    spu_ls_write128(ctx, ctx->gpr[3]._u32[0], ctx->gpr[12]);',
                      '    ctx->gpr[13] = spu_fs(ctx->gpr[12], ctx->gpr[10]);',
                      '    ctx->gpr[11] = spu_fa(ctx->gpr[13], ctx->gpr[11]);',
                      '    observe(ctx);']
            assert sum('spu_near_met(' in line for line in SPULifter._register_regions(prefix, pool)) == 2
            lines = prefix + lines
        # An interrupted path goes on at its label, as the function the drain loop takes would.
        for i in [i for i, line in enumerate(lines) if ' = pending; ' in line]:
            lines[i] = lines[i].replace('pending', f'resume_{n}_{i}')
            resumed.append((f'resume_{n}_{i}', lines[i-2][:-1], lines))
        kept = SPULifter._register_regions(list(lines), pool)
        regions += sum(line.startswith('goto done') for line in kept)
        for name, text in (('plain', lines), ('kept', kept)):
            source += [f'static void {name}_{n}(spu_context* ctx) {{', *text, '}']
    assert any('spu_cwd_pos(4)' in line for line in source)
    assert not any('spu_cwd_pos(0)' in line for line in source)
    assert regions > count // 2 and all(sum(form in line for line in source) > count // 10 for form in ('spu_shufb_c', '_sz(', '= spu_pool(', '_near('))
    assert sum('goto turn' in line for line in source) > count // 10
    assert len(resumed) > count // 4
    source += [line for name, label, lines in resumed for line in (f'static void {name}(spu_context* ctx) {{', f'    goto {label};', *lines, '}')]
    source[:0] = [f'static void {name}(spu_context* ctx);' for name, _, _ in resumed]
    source[:0] = [line for s in sorted(segments) for line in segment(*s)]
    names = lambda kind: ','.join(f'{kind}_{n}' for n in range(count))
    Path(out).write_text(HARNESS.replace('@CODE@', hex(CODE)).replace('@SIZE@', str(CODE_SIZE))
                         .replace('@POOL@', hex(POOL)).replace('@CONSTANTS@', ','.join(map(str, constants)))
                         .replace('@FUNCTIONS@', '\n'.join(source)).replace('@PLAIN@', names('plain')).replace('@KEPT@', names('kept')))


HARNESS = r'''/* Generated by tests/spu_regions_fixture.py. */
#if defined(__AVX2__) && defined(__FMA__)
#define SPU_FLOAT_RZ_CODE   /* the form a prepared x86-64-v3 module runs */
#endif
#include "spu_helpers.h"
#include "spu_overlay_residency.h"
#include <stdio.h>
#include <string.h>
uint8_t* vm_base;
extern void spu_begin_image(int);
extern void spu_register_function(uint32_t, void (*)(spu_context*));
extern void spu_overlay_note_get(spu_context*, uint32_t, const uint8_t*, uint32_t);
static uint64_t trace;
static void pending(spu_context* ctx) { (void)ctx; }
static uint32_t state;
static uint32_t next(void) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; }
/* Ordinary singles, now and then a zero, a denormal or the top of the SPU's range. */
static uint32_t single(void)
{
    const uint32_t bits = next(), kind = next() >> 8 & 63;
    if (kind > 7) return (bits & 0x807FFFFFu) | (0x3Cu + (bits >> 23 & 7u)) << 24;
    return kind > 4 ? bits & 0x80000000u : kind == 4 ? bits & 0x807FFFFFu : kind == 3 ? bits | 0x7F000000u : kind == 2 ? bits : 0x7F7FFFFFu - (bits & 1u);
}
/* What a call, a channel or a return can see, and change. */
#if defined(_MSC_VER) && !defined(__clang__)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
static void observe(spu_context* ctx)
{
    for (unsigned i = 0; i < 128u * 4u; ++i) trace = (trace ^ ctx->gpr[i / 4]._u32[i & 3]) * 0x100000001B3ull;
    for (unsigned i = 0; i < 0x1000; ++i) trace = (trace ^ ctx->ls[0x20000 + i]) * 0x100000001B3ull;
    ctx->gpr[10 + (trace & 7)] = spu_splat_u32((uint32_t)(trace >> 7));
    if ((trace >> 40 & 7) == 0) ctx->event_status = 1;
}
@FUNCTIONS@
static void (*const plain[])(spu_context*) = {@PLAIN@};
static void (*const kept[])(spu_context*) = {@KEPT@};
static const uint8_t constants[] = {@CONSTANTS@};
static spu_context contexts[2];
static uint8_t external[2][SPU_LS_SIZE], code_bytes[@SIZE@];
int main(int argc, char** argv)
{
#ifdef SPU_FLOAT_RZ_CODE
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_RZFZ);
#endif
    unsigned runs = 0, taken = 0, interrupted = 0, last_round = argc > 1 ? 400 : 40;
    for (unsigned i = 0; i < sizeof code_bytes; ++i) code_bytes[i] = (uint8_t)(i * 7);
    const spu_overlay_code_segment parts[] = {{@CODE@, sizeof code_bytes, code_bytes}};
    if (!spu_overlay_register_verified_reloc(0xE0000, @CODE@, sizeof code_bytes, 151, parts, 1)) return 91;
    spu_begin_image(151); spu_register_function(@CODE@, pending); spu_begin_image(0);
    for (unsigned f = 0; f < sizeof plain / sizeof *plain; ++f)
        for (unsigned round = 0; round < last_round; ++round) {
            uint64_t traces[2];
            for (unsigned i = 0; i < 2; ++i) {
                spu_context* c = &contexts[i];
                state = f * 7919u + round * 104729u + 1u;
                if (!round) spu_context_init(c, 100 + i);
                c->image_id = 151;
                c->ls = c->ls_store;
                if (round % 8 == 7) c->ls = external[i];
                g_spu_ls_wdiag = round % 8 == 6;
                if (!round || round % 8 == 7) {
                    memcpy(c->ls + @CODE@, code_bytes, sizeof code_bytes);
                    spu_overlay_note_get(c, 0xE0000, c->ls + @CODE@, sizeof code_bytes);
                }
                for (unsigned b = 0; b < 0x4000; ++b) c->ls[0x1E000 + b] = (uint8_t)(next() >> 9);
                for (unsigned r = 0; r < 128; ++r) for (unsigned w = 0; w < 4; ++w) c->gpr[r]._u32[w] = round & 1 ? next() : next() & 3;
                if (round & 2) for (unsigned r = 10; r < 18; ++r) for (unsigned w = 0; w < 4; ++w) c->gpr[r]._u32[w] = single();
                if (round & 2) for (unsigned b = 0; b < 0x1000; b += 4) spu_ls_write32(c, 0x1F800 + b, single());
                memcpy(c->ls + @POOL@, constants, sizeof constants);
                if (round % 8 == 3) c->ls[@POOL@ + (next() & 63)] ^= 1;
                for (unsigned r = 3; r < 6; ++r) c->gpr[r]._u32[0] = 0x20000 + (next() & (round & 2 ? 0x7F0 : 0x7FF));
                if (round % 8 == 5) c->gpr[4]._u32[0] = SPU_LS_SIZE - 0x20;
                c->gpr[1]._u32[0] = 0x38000 + (round & 15);
                c->gpr[6]._u32[0] = next() & 0xF0;
                c->gpr[20] = spu_splat_u32(1 + (next() & 31));
                c->event_status = round % 8 == 4; c->event_mask = 1; c->int_enable = (round >> 2) & 1;
                c->host_depth = 1; c->pc = @CODE@; g_spu_trampoline_fn = 0; trace = f;
                (i ? kept : plain)[f](c);
                if (g_spu_trampoline_fn) {
                    void (*const resumed)(spu_context*) = g_spu_trampoline_fn;
                    g_spu_trampoline_fn = 0; c->int_enable = 0; ++interrupted;
                    resumed(c);
                }
                observe(c);
                traces[i] = trace;
            }
            spu_context* a = &contexts[0]; spu_context* b = &contexts[1];
            if (traces[0] != traces[1] || memcmp(a->gpr, b->gpr, sizeof a->gpr) || memcmp(a->ls, b->ls, SPU_LS_SIZE) || a->pc != b->pc ||
                !a->active_code != !b->active_code ||
                (a->active_code && (a->active_code->lsa != b->active_code->lsa || a->active_code->size != b->active_code->size)) ||
                a->dcache_rewrites != b->dcache_rewrites || a->dcache_residency != b->dcache_residency) {
                fprintf(stderr, "register region differs: function %u round %u\n", f, round);
                return 93;
            }
            ++runs; taken += a->pc != @CODE@;
        }
    if (!taken || !interrupted) return 92;
    printf("%u runs of register regions match instruction-by-instruction AOT\n", runs);
    return 0;
}
'''

if __name__ == '__main__':
    generate(sys.argv[1], sys.argv[2], *map(int, sys.argv[3:]))
