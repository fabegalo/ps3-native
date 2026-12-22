from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'external/ps3recomp/tools'))
from find_spu_functions import (collect_jump_table_targets, collect_module_table_bases,
    collect_pc_relative_callback_targets, collect_relative_constructors, detect_functions)
from spu_disasm import spu_decode


class SpuPicTablesTests(unittest.TestCase):
    def fixture(self):
        ila = lambda r, v: (0x21 << 25) | (v << 7) | r
        branch = lambda op, pc, dest, reg: op | (((dest-pc)//4 & 0xFFFF) << 7) | reg
        words = {
            0x440: ila(2, 0x48), 0x444: branch(0x33000000, 0x444, 0x448, 126),
            0x448: ila(3, 0x220), 0x44C: ila(4, 0x230), 0x450: 0x40800005,
            0x454: 0x081F817E, 0x458: branch(0x33000000, 0x458, 0x560, 6),
            0x45C: ila(80, 0x210), 0x460: 0x181FA850, 0x464: 0x34002807,
            0x468: 0x3B940383, 0x46C: 0x7CFFC182,
            0x470: branch(0x20000000, 0x470, 0x4C0, 2),
            0x4C0: 0x1CFF2850, 0x4C4: 0x181F8183, 0x4C8: 0x35200180,
            0x4CC: 0x34002807, 0x4D0: 0x3B940383, 0x4D4: 0x7CFFC182,
            0x4D8: 0x207FFD02,
            0x500: 0x40800083, 0x504: 0x35000000,
            0x560: 0x08010188, 0x564: 0x181F8204,
            0x568: 0x25000308, 0x56C: 0x24000205, 0x570: 0x35000300,
        }
        # The wrapped executable omits a 0x30-byte header. Table entries
        # remain relative to the original module origin, not the first segment.
        data = struct.pack('>8I', 0, 0, 0, 0xFFFFFFFF, 0x100, 0, 0, 0)
        return words, data

    def targets(self, words, data):
        return collect_relative_constructors(data, [{'type': 1, 'vaddr': 0x600,
            'filesz': len(data), 'off': 0}], 0x430, 0x600,
            {pc: spu_decode(word, pc) for pc, word in words.items()})

    def test_relative_origin_and_preserved_base_across_leaf_helper(self):
        words, data = self.fixture()
        self.assertEqual(self.targets(words, data), {0x500})

    def test_conditional_clear_checks_both_paths_before_the_table(self):
        words, data = self.fixture()
        words[0x458] = 0x21002508  # brnz r8, 0x580
        words[0x580] = 0x24000205  # stqd r5, 0(r4)
        words[0x584] = 0x327FDB00  # br 0x45C
        self.assertEqual(self.targets(words, data), {0x500})
        words[0x580] = 0x4200007E  # ila r126, 0 on the other path
        self.assertEqual(self.targets(words, data), set())

    def test_full_detector_includes_the_relative_callback(self):
        words, data = self.fixture()
        code = bytearray(0x600-0x430)
        for pc, word in words.items():
            struct.pack_into('>I', code, pc-0x430, word)
        raw = bytearray(256) + code + data
        raw[:52] = struct.pack('>16sHHIIIIIHHHHHH', b'\x7fELF\x01\x02\x01'+bytes(9),
            2, 23, 1, 0x440, 52, 0, 0, 52, 32, 2, 0, 0, 0)
        struct.pack_into('>8I', raw, 52, 1, 256, 0x430, 0x430, len(code), len(code), 5, 16)
        struct.pack_into('>8I', raw, 84, 1, 256+len(code), 0x600, 0x600, len(data), len(data), 6, 16)
        functions, _ = detect_functions(raw, verbose=False)
        self.assertIn(0x500, {start for start, end in functions})

    def test_module_table_whose_own_cases_rejoin_the_dispatch(self):
        ila = lambda r, v: (0x21 << 25) | (v << 7) | r
        branch = lambda op, pc, dest, reg: op | (((dest-pc)//4 & 0xFFFF) << 7) | reg
        rr = lambda op, rt, ra, rb: (op << 21) | (rb << 14) | (ra << 7) | rt
        a, sf, lqx, rotqby, shli = 0x0C0, 0x040, 0x1C4, 0x1DC, 0x07B
        base = 0x4C00
        words = [ila(2, 8), branch(0x33000000, base+4, base+8, 126), rr(sf, 126, 2, 126),
                 # The dispatch is also where every case returns to.
                 ila(4, 0x34), rr(shli, 5, 6, 2), rr(a, 7, 4, 126), rr(lqx, 8, 7, 5),
                 rr(a, 9, 5, 7), rr(rotqby, 2, 8, 9), rr(a, 2, 2, 7), 0x35000000 | 2 << 7,
                 0x00200000, 0x00200000,
                 0x0C, 0x14, 0x1C,
                 0x40800015, branch(0x32000000, base+0x44, base+0x0C, 0),
                 0x40800018, branch(0x32000000, base+0x4C, base+0x0C, 0),
                 0x40800027, 0x35000000]
        cases = {base+0x40, base+0x48, base+0x50}
        def scan(words):
            code = struct.pack(f'>{len(words)}I', *words); end = base + len(code)
            insns = [spu_decode(word, base+4*i) for i, word in enumerate(words)]
            found = set(); proved = collect_pc_relative_callback_targets(insns, base, end, found)
            tables = collect_module_table_bases(insns, found)
            return (collect_jump_table_targets(insns, code, base, end, additional_bases=proved),
                    collect_jump_table_targets(insns, code, base, end, additional_bases=proved | tables), tables)
        before, after, tables = scan(words)
        self.assertFalse(cases & before)
        self.assertEqual(tables, {base+0x34})
        self.assertLessEqual(cases, after)
        # The table offset is no longer in the register that meets the base.
        changed = list(words); changed[4] = ila(4, 0)
        self.assertNotIn(base+0x34, scan(changed)[2])

    def test_invalid_proof_or_table_is_rejected(self):
        words, data = self.fixture()
        for pc, replacement in ((0x448, 0x40800002), (0x564, 0x181F827E),
                                (0x568, 0x35000380), (0x570, 0x35000000),
                                (0x458, 0x33000086), (0x458, 0x3300217E),
                                (0x4D8, 0x207FFC82)):
            changed = dict(words); changed[pc] = replacement
            self.assertEqual(self.targets(changed, data), set(), hex(pc))
        for index, value in ((3, 0), (4, 0x101), (4, 0x200), (5, 1)):
            changed = bytearray(data); struct.pack_into('>I', changed, index*4, value)
            self.assertEqual(self.targets(words, changed), set(), (index, value))
        self.assertEqual(self.targets(words, data[:18]), set())


if __name__ == '__main__':
    unittest.main()
