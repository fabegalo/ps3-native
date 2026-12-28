"""Own random SPU programs, lifted whole with and without register regions and liveness."""
import contextlib
import io
import json
from pathlib import Path
import random
import struct
import sys

BASE, STACK, DATA, IMAGES, LOST, READS, CALLS = 0x1000, 0x20000, 0x20800, 3, 0xF00, 0xF40, 0xF80
SHARED = (3, 4, 5, 6, 7, 8, 9, *range(16, 30), 74, 78, 79, 80, 84)   # any function reads and writes these


class Program:
    """An assembler with labels, in SPU instruction encodings."""
    def __init__(self):
        self.words, self.labels, self.fixes, self.starts = {}, {}, [], set()
        self.at = 0

    def org(self, address):
        self.at = address

    def emit(self, word):
        self.words[self.at] = word
        self.at += 4

    def label(self, name, start=True):
        self.labels[name] = self.at
        if start:
            self.starts.add(self.at)

    def rr(self, op, rt, ra, rb=0): self.emit(op << 21 | rb << 14 | ra << 7 | rt)
    def ri10(self, op, rt, ra, value): self.emit(op << 24 | (value & 0x3FF) << 14 | ra << 7 | rt)
    def il(self, rt, value): self.emit(0x081 << 23 | (value & 0xFFFF) << 7 | rt)
    def ila(self, rt, target): self.refer(0x21 << 25 | rt, target, True)

    def refer(self, word, target, absolute=False):
        self.fixes.append((self.at, target, absolute))
        self.emit(word)

    def branch(self, op, rt, target): self.refer(op << 23 | rt, target)

    def code(self):
        for address, target, absolute in self.fixes:
            value = self.labels[target]
            self.words[address] |= (value if absolute else (value - address >> 2) & 0xFFFF) << 7
        end = max(self.words) + 4
        return struct.pack(f'>{end // 4}I', *(self.words.get(a, 0) for a in range(0, end, 4)))


def function(p, rng, name, later, kind):
    """Loops, branches, calls by name, by a hand-set link and by pointer, a switch and the SDK's interrupt window.
    A function may read what an earlier one left in any register, and calls only `later` ones."""
    reg = lambda: rng.choice(SHARED)
    depth, blocks = len(later) + 1, rng.randint(2, 6)
    # Loop counters of this function alone: r60 up may be left out, r100 up is kept by the ABI.
    counters = [first + 3 * depth for first in (40, 60, 100)]
    p.label(name)
    p.ri10(0x24, 0, 1, depth)                       # stqd $0
    loops = {}
    for b in range(blocks):
        p.label(f'{name}_{b}')
        if rng.random() < .35:
            loops[b] = rng.choice(counters)
            p.il(loops[b], rng.randint(1, 3))
            p.label(f'{name}_{b}_loop')
        for _ in range(rng.choice((1, 2, 4, 8))):
            shape = rng.randrange(12)
            if shape < 5: p.rr(rng.choice((0x0C0, 0x040, 0x241)), reg(), reg(), reg())
            elif shape < 7: p.ri10(0x1C, reg(), reg(), rng.randint(-99, 99))
            elif shape < 8: p.emit(0x8 << 28 | reg() << 21 | reg() << 14 | reg() << 7 | reg())   # selb
            elif shape < 10: p.ri10(rng.choice((0x34, 0x24)), reg(), 1, 128 + rng.randrange(8))
            elif shape < 11: p.rr(0x00D, reg(), 13)                                              # rdch MachStat
            else: p.rr(0x10D, reg(), 16)                                                         # wrch MFC_LSA
        after = f'{name}_{rng.randint(b + 1, blocks)}'
        shape = rng.randrange(11)
        if shape == 10:
            # ila $54, next; bi $54, as compilers empty the pipeline
            p.ila(54, f'{name}_{b}_flushed')
            p.rr(0x0C0, reg(), reg(), reg())
            p.rr(0x1A8, 0, 54)
            p.label(f'{name}_{b}_flushed')
        elif shape < 3:
            p.branch(rng.choice((0x040, 0x042, 0x044, 0x046)), reg(), after)
        elif shape < 6 and later and rng.random() < .3:
            # ila $0, back; br: a call that is not a branch-and-link
            p.ila(0, f'{name}_{b}_linked')
            p.branch(0x064, 0, rng.choice(later))
            p.label(f'{name}_{b}_linked')
        elif shape < 6 and later:
            p.branch(0x066, 0, rng.choice(later))
        elif shape < 7 and later and kind:
            p.ila(50, rng.choice(later))
            if rng.random() < .6:
                p.ri10(0x04, 50, 50, 0)                 # ori: no longer a constant to the lifter
            p.rr(0x1A9, 0, 50)
            p.label(f'{name}_{b}_back')
        elif shape < 8 and kind > 1:
            p.ila(51, after)
            p.branch(0x042, reg(), f'{name}_{b}_pick')
            p.ila(51, f'{name}_{rng.randint(b + 1, blocks)}')
            p.label(f'{name}_{b}_pick')
            p.rr(0x1A8, 0, 51)
            p.label(f'{name}_{b}_next')
        elif shape < 9:
            # brsl $2, .+4; ai $2, $2, 8; bie or bid $2, or on a condition
            p.branch(0x066, 2, f'{name}_{b}_pc')
            p.label(f'{name}_{b}_pc')
            p.ri10(0x1C, 2, 2, 8)
            enable = rng.choice((0x40000, 0x80000, 0))
            p.emit(rng.choice((0x1A8 << 21, 0x12B << 21 | reg())) | enable | 2 << 7)
            p.label(f'{name}_{b}_next')
        if b in loops:
            p.ri10(0x1C, loops[b], loops[b], -1)
            p.branch(0x042, loops[b], f'{name}_{b}_loop')
            p.label(f'{name}_{b}_done')
    p.label(f'{name}_{blocks}')
    p.ri10(0x34, 0, 1, depth)                       # lqd $0
    if rng.random() < .3:
        p.rr(rng.choice((0x128, 0x129)), reg(), 0)  # biz, binz $0
        p.label(f'{name}_tail')
        p.rr(0x0C0, reg(), reg(), reg())
    if later and kind > 1 and rng.random() < .4:
        p.ila(53, rng.choice(later))
        if rng.random() < .6:
            p.ri10(0x04, 53, 53, 0)
        p.rr(0x1A8, 0, 53)
    elif later and rng.random() < .3:
        p.branch(0x064, 0, rng.choice(later))
    else:
        p.rr(0x1A8, 0, 0)


def image(rng, kind, count):
    p, entries = Program(), []
    p.org(0)
    p.label('vector')
    p.branch(0x064, 0, 'handler')
    p.org(0x100)
    p.label('handler')
    # Uses r20 and puts it back, whether or not anyone still reads it.
    p.ri10(0x24, 20, 1, 126)
    p.rr(0x00D, 20, 0)                              # rdch RdEventStat
    p.rr(0x10D, 20, 2)                              # wrch WrEventAck
    p.ri10(0x34, 20, 1, 125)
    p.ri10(0x1C, 20, 20, 1)
    p.ri10(0x24, 20, 1, 125)
    p.ri10(0x34, 20, 1, 126)
    p.ri10(0x24, 1, 1, 126)
    p.emit(0x1AA << 21 | (0x40000 if kind == 1 else 0))   # irete or iret
    # The image does not hold these addresses, so nothing tells who may miss what they leave out:
    # r41, and r40 after the call.
    p.org(LOST)
    p.label('lost')
    for r in (40, 41, 42):
        p.ri10(0x1C, r, 3, r)
    p.branch(0x042, 3, 'left')
    p.rr(0x0C0, 3, 40, 41)
    p.label('left')
    p.rr(0x0C0, 3, 3, 42)
    p.ri10(0x1C, 3, 3, 1)
    p.rr(0x1A8, 0, 0)
    p.org(READS)
    p.label('reads')
    p.rr(0x0C0, 3, 41, 3)
    p.rr(0x1A8, 0, 0)
    p.org(CALLS)
    p.label('calls')
    p.ri10(0x24, 0, 1, 1)
    p.rr(0x1A9, 0, 4)
    p.label('called')
    p.rr(0x0C0, 3, 40, 3)
    p.ri10(0x34, 0, 1, 1)
    p.rr(0x1A8, 0, 0)
    p.org(BASE)
    for n in range(count):
        size = rng.randint(1, 5)
        names = [f'p{n}_f{i}' for i in range(size)]
        p.label(f'p{n}')
        entries.append(p.at)
        p.branch(0x066, 0, names[0])
        p.label(f'p{n}_end')
        p.emit(0x101)
        p.branch(0x064, 0, f'p{n}_end')
        for i, name in enumerate(names):
            function(p, rng, name, names[i + 1:], kind)
    return p, entries


def lift(tools, code, functions, prefix, out, plain):
    sys.path.insert(0, str(tools))
    import spu_lifter
    saved = spu_lifter.SPULifter._register_regions, spu_lifter.register_liveness, spu_lifter.direct_constant_branches
    argv = sys.argv
    sys.argv = ['spu_lifter.py', str(code), '--base', '0', '--functions', str(functions), '--symbol-prefix', prefix,
                '--return-entries', '--merge-chunks', '--output', str(out)]
    if plain:
        spu_lifter.SPULifter._register_regions = staticmethod(lambda lines, *_: lines)
        spu_lifter.register_liveness = lambda *_: None
        spu_lifter.direct_constant_branches = lambda insns, _: insns
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            assert not spu_lifter.main()
    finally:
        spu_lifter.SPULifter._register_regions = staticmethod(saved[0])
        spu_lifter.register_liveness, spu_lifter.direct_constant_branches = saved[1:]
        sys.argv = argv
    for name in ('spu_recomp.h', 'spu_recomp.c'):
        path = out / name
        path.write_text(path.read_text(encoding='utf-8').replace('../../runtime/spu/', ''), encoding='utf-8')
    return (out / 'spu_recomp.c').read_text(encoding='utf-8')


def generate(root, out, seed=1, count=24):
    out, rng, tables = Path(out), random.Random(seed), []
    for n in range(IMAGES):
        p, entries = image(rng, n, count)
        code, where = p.code(), out / str(n)
        where.mkdir(parents=True, exist_ok=True)
        (where / 'code.bin').write_bytes(code)
        # As find_spu_functions does, a chunk starts at every branch target.
        gaps = {a for a in p.words if a + 4 not in p.words}
        starts = sorted(p.starts)
        ends = [min([a + 4 for a in gaps if a >= s] + [e]) for s, e in zip(starts, [*starts[1:], len(code)])]
        (where / 'functions.json').write_text(json.dumps([{'start': hex(s), 'end': hex(e)} for s, e in zip(starts, ends) if e > s]))
        texts = []
        for kind in ('plain', 'kept'):
            (where / kind).mkdir(exist_ok=True)
            texts.append(lift(Path(root) / 'external/ps3recomp/tools', where / 'code.bin', where / 'functions.json',
                              f'live{n}_{kind}_', where / kind, kind == 'plain'))
        assert 'spu_regs_left' not in texts[0] and texts[1].count('spu_regs_left(ctx, ') > count and 'SPU_REGS_ENTER(ctx, ' in texts[1]
        tables.append(f'static const uint8_t code_{n}[] = {{{",".join(map(str, code))}}};\n'
                      f'static const uint32_t entries_{n}[] = {{{",".join(map(hex, entries))}}};\n'
                      f'void live{n}_plain_spu_recomp_register(void); void live{n}_kept_spu_recomp_register(void);\n')
    rows = ','.join(f'{{code_{n}, sizeof code_{n}, entries_{n}, sizeof entries_{n} / 4, '
                    f'{{live{n}_plain_spu_recomp_register, live{n}_kept_spu_recomp_register}}}}' for n in range(IMAGES))
    (out / 'main.c').write_text(HARNESS.replace('@TABLES@', ''.join(tables)).replace('@ROWS@', rows)
                                .replace('@STACK@', hex(STACK)).replace('@DATA@', hex(DATA)).replace('@LOST@', hex(LOST))
                                .replace('@READS@', hex(READS)).replace('@CALLS@', hex(CALLS)), encoding='utf-8')


HARNESS = r'''/* Generated by tests/spu_liveness_fixture.py. */
#include "spu_context.h"
#include "spu_overlay_residency.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint8_t* vm_base;
extern void spu_begin_image(int);
extern void spu_register_function(uint32_t, void (*)(spu_context*));
extern int spu_run_with_halt(void (*)(spu_context*), spu_context*);
@TABLES@
static const struct { const uint8_t* code; uint32_t size; const uint32_t* entries; unsigned count; void (*add[2])(void); } images[] = {@ROWS@};
static spu_context contexts[2];
static uint32_t state = 1;
static uint32_t next(void) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; }
/* Leaves r40 out, as code its image did not know it calls, or as code of another image. */
#define FOREIGN 0x3F000u
static char another_image;
static int another;
static void foreign(spu_context* ctx)
{
    if (another) spu_regs_enter(ctx, &another_image, 0);
    spu_regs_left(ctx, 0, 1ull << (40 - 16));
    SPU_RET(ctx);
}
static void run(spu_context* c, unsigned n, unsigned kind, uint32_t entry)
{
    c->image_id = 140 + (int)(n * 2 + kind);
    memcpy(c->ls, images[n].code, images[n].size);
    if (!spu_overlay_bind_initial_image(c)) exit(77);
    c->pc = entry; c->status = SPU_STATUS_RUNNING; c->regs_lost = c->regs_lost_irq = 0; c->host_depth = 0; c->int_enable = 0;
    spu_run_with_halt(spu_indirect_branch, c);
}
int main(int argc, char** argv)
{
    static spu_overlay_code_segment parts[sizeof images / sizeof *images];
    for (unsigned n = 0; n < sizeof images / sizeof *images; ++n) {
        const spu_overlay_code_segment part = {0, images[n].size, images[n].code};
        memcpy(&parts[n], &part, sizeof part);
        for (unsigned kind = 0; kind < 2; ++kind) {
            spu_begin_image(140 + (int)(n * 2 + kind));
            images[n].add[kind]();
            spu_register_function(FOREIGN, foreign);
            spu_begin_image(0);
            if (!spu_overlay_register_initial_image(140 + (int)(n * 2 + kind), &parts[n], 1)) return 76;
        }
    }
    if (argc > 1 && strncmp(argv[1], "rounds", 6)) {
        /* <entry|return>[_plain]: a register given up is read from outside its image's calls.
         * other: another image gave it up, and to this one it never held anything. */
        const unsigned kind = !strstr(argv[1], "plain");
        spu_context* c = &contexts[0];
        spu_context_init(c, 0);
        c->image_id = 140 + (int)kind;
        memcpy(c->ls, images[0].code, images[0].size);
        if (!spu_overlay_bind_initial_image(c)) return 77;
        c->gpr[1]._u32[0] = @STACK@; c->host_depth = 1; c->status = SPU_STATUS_RUNNING;
        if (!strncmp(argv[1], "entry", 5)) {
            /* Until a load and a store settle the diagnostics, code runs in the form that writes everything back. */
            spu_ls_write128(c, @DATA@, spu_ls_read128(c, @DATA@));
            c->pc = @LOST@; spu_indirect_branch(c);
            if (kind && !(c->regs_lost >> (41 - 16) & 1)) return 81;
            c->pc = @READS@; spu_indirect_branch(c);
        } else {
            another = !strcmp(argv[1], "other");
            c->gpr[4]._u32[0] = kind ? FOREIGN : @LOST@;
            c->pc = @CALLS@; spu_indirect_branch(c);
        }
        puts("passed");
        return 0;
    }
    unsigned runs = 0, lost = 0, interrupts = 0;
    const unsigned rounds = argc > 1 ? 400 : 24;
    for (unsigned n = 0; n < sizeof images / sizeof *images; ++n)
        for (unsigned e = 0; e < images[n].count; ++e)
            for (unsigned round = 0; round < rounds; ++round) {
                const uint32_t seed = next();
                for (unsigned i = 0; i < 2; ++i) {
                    spu_context* c = &contexts[i];
                    state = seed | 1u;
                    spu_context_init(c, i);
                    for (unsigned r = 0; r < 128; ++r) for (unsigned w = 0; w < 4; ++w) c->gpr[r]._u32[w] = round & 1 ? next() : next() & 1;
                    for (unsigned b = 0; b < 0x100; ++b) c->ls[@DATA@ + b] = (uint8_t)(next() >> 9);
                    c->gpr[1]._u32[0] = @STACK@;
                    c->event_mask = 1; c->event_status = round >> 1 & 1;
                    run(c, n, i, images[n].entries[e]);
                }
                spu_context *a = &contexts[0], *b = &contexts[1];
                unsigned differs = memcmp(a->ls, b->ls, SPU_LS_SIZE) || a->pc != b->pc || a->status != b->status || a->stop_code != b->stop_code ||
                    a->mfc_lsa != b->mfc_lsa || a->int_enable != b->int_enable || a->event_status != b->event_status || a->regs_lost;
                for (unsigned r = 0; r < 128; ++r) {
                    if (r >= 16 && r < 80 && b->regs_lost >> (r - 16) & 1) { ++lost; continue; }
                    if (memcmp(&a->gpr[r], &b->gpr[r], 16)) differs = 1000 + r;
                }
                if (a->stop_code != 0x101 || differs) {
                    fprintf(stderr, "register liveness differs (%u): image %u program 0x%X round %u stop 0x%X/0x%X pc 0x%X/0x%X\n", differs, n,
                        images[n].entries[e], round, a->stop_code, b->stop_code, a->pc, b->pc);
                    return 93;
                }
                ++runs; interrupts += a->ls[@STACK@ + 125 * 16 + 3] != 0;
            }
    if (!lost || !interrupts) return 92;
    printf("%u runs of whole programs match instruction-by-instruction AOT, %u registers left out, %u interrupted\n", runs, lost, interrupts);
    return 0;
}
'''

if __name__ == '__main__':
    generate(sys.argv[1], sys.argv[2], *map(int, sys.argv[3:]))
