from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'external/ps3recomp/tools'))
from find_spu_functions import detect_functions, collect_function_pointer_tables, collect_computed_branch_targets, collect_pc_relative_callback_targets, collect_jump_table_targets
from spu_disasm import disassemble_spu
from wrap_spu_elf import wrap


class SpuFunctionTables(unittest.TestCase):
    def test_padded_callback_from_single_pointer(self):
        def entries(prior=0x35000000, exit_op=0x35000000, load=0x42000000, target=0x120, entry=0x40800003):
            # bi lr, alignment padding, then a body that forms its own exit address.
            code = struct.pack('>13I', prior, *([0x40200000] * 7), entry,
                               load | (0x130 << 7) | 4, 0x40200000, 0x35000200, exit_op)
            insns = {i.addr: i for i in disassemble_spu(code, 0x100)}
            data = struct.pack('>III', 0xffffffff, target, 0x3f800000)
            return collect_function_pointer_tables(data, [dict(type=1, off=0, filesz=len(data), vaddr=0x200)],
                                                   0x100, 0x134, insns)

        self.assertEqual(entries(), {0x120})
        self.assertFalse(entries(prior=0x40200000))
        self.assertFalse(entries(exit_op=0x35000200))
        self.assertFalse(entries(target=0x124))
        self.assertFalse(entries(entry=0))
        self.assertFalse(entries(load=0x40800000))

    def large_jump_table(self, invalid_at=None):
        base,table=0x4000,0x4080
        code=bytearray(struct.pack('>I',0x40200000)*256)
        for i in range(99):
            target=0x4320 if i==98 else 0x4300+(i%2)*16
            struct.pack_into('>I',code,table-base+i*4,target-table)
        struct.pack_into('>I',code,table-base+99*4,1)
        if invalid_at is not None:
            struct.pack_into('>I',code,table-base+invalid_at*4,1)
        return collect_jump_table_targets(disassemble_spu(code,base),code,base,base+len(code),additional_bases=(table,))

    def test_large_jump_table_prepares_entries_beyond_32(self):
        self.assertTrue({0x4300,0x4310,0x4320}.issubset(self.large_jump_table()))

    def test_large_jump_table_stops_at_invalid_entry(self):
        self.assertNotIn(0x4320,self.large_jump_table(invalid_at=40))

    def callback_diamond(self, base=0x4000, arm=0x40200000, loop=False, call_root=False):
        words = [0] * 40
        code = {0:0x42004007, 4:0x4200060C, 8:0x330000FE,
                12:0x40200000, 16:0x081F867E,
                20:0x2100038A, 24:0x40200000, 28:0x32000480,
                48:arm, 52:0x32000180,
                64:0x18000000 | (126<<14) | (7<<7) | 6,
                68:0x35000000, 128:0x40200000, 132:0x35000000}
        if loop:
            code[64]=0x207FFE0A
            code[68]=0x18000000 | (126<<14) | (7<<7) | 6
            code[72]=0x35000000
        if call_root:
            code[144]=0x33000000 | (((64-144)//4 & 0xFFFF)<<7)
            code[148]=0x35000000
        for offset,word in code.items():words[offset//4]=word
        instructions=disassemble_spu(struct.pack('>40I',*words),base)
        return collect_pc_relative_callback_targets(instructions,base,base+len(words)*4)

    def test_callback_base_survives_reconverging_branches_and_loop(self):
        for base in (0x4000,0x9000):
            for loop in (False,True):
                self.assertIn(base+0x80,self.callback_diamond(base=base,loop=loop))

    def test_callback_join_rejects_a_clobbered_base_or_conflicting_literal(self):
        for arm in (0x4080007E,0x42004207):
            for loop in (False,True):
                self.assertFalse({0x4080,0x4084} & self.callback_diamond(arm=arm,loop=loop))

    def test_callback_callee_entry_cannot_inherit_an_unrelated_base(self):
        self.assertNotIn(0x4080,self.callback_diamond(call_root=True))

    def pc_relative_callback(self, base=0x4000, changes=None):
        code = bytearray(struct.pack('>I', 0x40200000) * 80)
        # Capture PC, subtract the link's module offset, then pass a callback.
        words = {0x00: 0x42004007, 0x04: 0x4200060C, 0x08: 0x330000FE,
                 0x0C: 0x24004080, 0x10: 0x081F867E, 0x14: 0x3400808A,
                 0x18: 0x181F8386, 0x1C: 0x33000100, 0x20: 0x35000000,
                 0x80: 0x4080270F, 0x84: 0x35000000}
        words.update(changes or {})
        for offset, word in words.items():
            struct.pack_into('>I', code, offset, word)
        functions, _ = detect_functions(wrap(code, base=base, entry=base), verbose=False)
        return {a for a, b in functions}

    def test_pc_relative_callback_is_prepared_at_each_load_address(self):
        for base in (0x4000, 0x9000):
            self.assertIn(base + 0x80, self.pc_relative_callback(base))
            self.assertIn(base + 0x80, self.pc_relative_callback(base, {0x14:0x32000080}))

    def test_callback_origin_can_precede_the_executable_fragment(self):
        # A streamed body omits its module header; the original PC probe still
        # computes that header's origin, rather than the first executable byte.
        for origin in (0, 0x4000, 0x9000):
            code=bytearray(struct.pack('>I',0x40200000)*64)
            words={0x00:0x42005807,0x04:0x42001e0c,0x08:0x330000fe,
                   0x0c:0x24004080,0x10:0x081f867e,0x14:0x3400808a,
                   0x18:0x181f8386,0x1c:0x33000100,0x20:0x35000000,
                   0x80:0x4080270f,0x84:0x35000000}
            for offset,word in words.items():struct.pack_into('>I',code,offset,word)
            def starts():
                functions,_=detect_functions(wrap(code,base=origin+0x30,entry=origin+0x30),verbose=False)
                return {a for a,b in functions}
            self.assertIn(origin+0xb0,starts())
            # Nonzero origins require the PC proof; origin zero also has an absolute literal.
            struct.pack_into('>I',code,0x08,0x4080007e)
            if origin:
                self.assertNotIn(origin+0xb0,starts())

    def pc_relative_table(self, base=0x4000, table=(0x40, 0x50, 1)):
        code = bytearray(struct.pack('>I', 0x40200000) * 128)
        words = {0x00: 0x42004007, 0x04: 0x4200060C, 0x08: 0x330000FE,
                     0x0C: 0x24004080, 0x10: 0x081F867E, 0x14: 0x2100058A,
                     0x18: 0x181F8386, 0x1C: 0x0F608189, 0x20: 0x1802430A,
                     0x24: 0x3882430B, 0x28: 0x3B82858C, 0x2C: 0x1801860D,
                     0x30: 0x35000680, 0x40: 0x35000000,
                     0xC0: 0x40801503, 0xC4: 0x35000000,
                     0xD0: 0x40801603, 0xD4: 0x35000000}
        for offset, word in words.items():
            struct.pack_into('>I', code, offset, word)
        for i, word in enumerate(table):
            struct.pack_into('>I', code, 0x80 + 4 * i, word)
        functions, _ = detect_functions(wrap(code, base=base, entry=base), verbose=False)
        return {a for a, b in functions}

    def test_pc_relative_table_keeps_its_conditional_fallthrough_proof(self):
        for base in (0x4000, 0x9000):
            self.assertTrue({base + 0xC0, base + 0xD0}.issubset(self.pc_relative_table(base)))

    def test_pc_relative_table_rejects_single_and_unaligned_entries(self):
        for table in ((0x41, 0x50, 1), (0x40, 1, 1), (0x40, 0x51, 1)):
            self.assertFalse({0x40C0, 0x40D0} & self.pc_relative_table(table=table))

    def test_pc_relative_callback_rejects_unproved_or_clobbered_bases(self):
        for changes in ({0x04: 0x4200080C}, {0x08: 0x3300017E},
                        {0x0C: 0x4080007E}, {0x14: 0x40800007},
                        {0x14: 0x35000500}, {0x00: 0x42004087}):
            self.assertNotIn(0x4080, self.pc_relative_callback(changes=changes))

    def callback_after_call(self, base_reg=126, link_reg=0, changes=None):
        code = bytearray(struct.pack('>I', 0x40200000) * 80)
        words = {0x00: 0x42004007, 0x04: 0x4200060C, 0x08: 0x33000080 | base_reg,
                 0x0C: 0x24004080, 0x10: 0x08000000 | (base_reg << 14) | (12 << 7) | base_reg,
                 0x14: 0x33000082, 0x18: 0x1C020102, 0x1C: 0x35080100,
                 0x20: 0x35200180 | link_reg, 0x24: 0x42004007,
                 0x28: 0x18000000 | (base_reg << 14) | (7 << 7) | 6,
                 0x2C: 0x35000000, 0x80: 0x40801503, 0x84: 0x35000000}
        words.update(changes or {})
        for offset, word in words.items():
            struct.pack_into('>I', code, offset, word)
        functions, _ = detect_functions(wrap(code, base=0x4000, entry=0x4000), verbose=False)
        return {a for a, b in functions}

    def test_callback_keeps_nonvolatile_base_across_interrupt_window_and_abi_call(self):
        for reg in (80, 126):
            self.assertIn(0x4080, self.callback_after_call(base_reg=reg))

    def test_callback_drops_volatile_bases_nonstandard_calls_and_changed_resume(self):
        for options in ({'base_reg': 79}, {'link_reg': 5},
                        {'changes': {0x18: 0x1C030102}}, {'changes': {0x24: 0x4080007E}}):
            self.assertNotIn(0x4080, self.callback_after_call(**options))

    def test_local_pc_probe_seeds_conditional_indirect_resume(self):
        for branch in (0x25480110,0x25000110,0x25200110,0x25600110):
            instructions=disassemble_spu(struct.pack('>3I',0x33000082,0x1C020102,branch),0x100)
            self.assertIn(0x10C,collect_computed_branch_targets(instructions))

    def test_pc_probe_rejects_other_calls_registers_and_unaligned_targets(self):
        for words in ((0x33000102,0x1C020102,0x25480110),(0x33000082,0x1C020182,0x25480110),
                      (0x33000082,0x1C024102,0x25480110),(0x33000082,0x00200000,0x1C020102,0x25480110)):
            self.assertNotIn(0x10C,collect_computed_branch_targets(disassemble_spu(struct.pack('>'+str(len(words))+'I',*words),0x100)))

    def relative_constructors(self, table=(0xFFFFFFFF, 0xC0, 0xD0, 0), changes=None):
        code=bytearray(0x200)
        words={0x40:0x42002402,0x44:0x330000FE,0x48:0x081F817E,
               0x80:0x4200DC50,0x84:0x181FA850,0x88:0x34002807,0x8C:0x3B940383,
               0x90:0x7CFFC182,0x94:0x20000D82,0xC0:0x40801503,0xC4:0x35000000,
               0xD0:0x40801603,0xD4:0x35000000,0x100:0x1CFF2850,0x104:0x181F8183,
               0x108:0x35200180,0x10C:0x34002807,0x110:0x3B940383,0x114:0x7CFFC182,0x118:0x207FFD02}
        # The base must reach the table load along executable code: zero words
        # decode as `stop 0`, which ends the proof before the ila at 0x80.
        words.update({offset:0x40200000 for offset in range(0x4C,0x80,4)})
        words.update(changes or {})
        for offset,value in words.items():struct.pack_into('>I',code,offset,value)
        for i,value in enumerate(table):struct.pack_into('>I',code,0x1B0+4*i,value)
        functions,_=detect_functions(wrap(code,base=0x4000,entry=0x4040),verbose=False)
        return {a for a,b in functions}

    def test_relative_constructor_list_uses_the_proved_load_base(self):
        self.assertTrue({0x40C0,0x40D0}.issubset(self.relative_constructors()))

    def test_relative_constructor_near_matches_do_not_seed(self):
        for changes in ({0x40:0x42002602},{0x50:0x4080007E},{0x104:0x181F8103},
                        {0x108:0x35000180},{0x118:0x207FFC82},{0x60:0}):
            self.assertFalse({0x40C0,0x40D0}&self.relative_constructors(changes=changes))
        for table in ((0,0xC0,0xD0,0),(0xFFFFFFFF,0xC1,0xD0,0),
                      (0xFFFFFFFF,0xC0,0x40000,0),(0xFFFFFFFF,0xC0,0xD0,1)):
            self.assertFalse({0x40C0,0x40D0}&self.relative_constructors(table=table))

    def scheduled_pair(self, branch=0x32000780):
        code = bytearray(0x100)
        for offset in range(0x20, 0x3C, 4):
            struct.pack_into('>I', code, offset, 0x40800083)
        for offset, word in ((0x3C, 0x24004080), (0x40, 0x35000000),
                             (0x80, 0x1C050183), (0x84, branch),
                             (0xC0, 0x24FFC0D0), (0xC4, 0x35000000)):
            struct.pack_into('>I', code, offset, word)
        table = struct.pack('>2I', 0x120, 0x180)
        instructions = {i.addr: i for i in disassemble_spu(bytes(code), 0x100)}
        return collect_function_pointer_tables(table, [dict(type=1, off=0, filesz=8, vaddr=0x300)],
                                               0x100, 0x200, instructions)

    def test_scheduled_frame_and_direct_tail_thunk(self):
        self.assertEqual(self.scheduled_pair(), {0x120, 0x180})

    def test_tail_proof_rejects_calls_conditions_loops_and_outside_text(self):
        for branch in (0x33000780, 0x21000783, 0x327FFF80, 0x32001380):
            self.assertEqual(self.scheduled_pair(branch), set())

    def starts(self, table, second_frame=True, leading_return=False, second_save=0x24FF40D2):
        code = bytearray(0x60)
        # Entry returns; two otherwise unreachable functions preserve callee saves.
        for offset, word in ((0, 0x35000000), (0x20, 0x24FF80D1), (0x24, 0x35000000),
                             (0x30, 0x4080000F), (0x34, second_save if second_frame else 0x40800003),
                             (0x38, 0x35000000), (0x40, 0x40800003), (0x44, 0x35000000)):
            struct.pack_into('>I', code, offset, word)
        if leading_return:
            for offset, word in ((0x20, 0x35000000), (0x24, 0x24FF80D1), (0x28, 0x35000000)):
                struct.pack_into('>I', code, offset, word)
        data = struct.pack('>' + 'I' * len(table), *table)
        blob = bytearray(0x100) + code + data
        blob[:52] = struct.pack('>16sHHIIIIIHHHHHH', b'\x7fELF\x01\x02\x01' + bytes(9),
                               2, 23, 1, 0x100, 52, 0, 0, 52, 32, 2, 0, 0, 0)
        struct.pack_into('>8I', blob, 52, 1, 0x100, 0x100, 0x100, len(code), len(code), 5, 16)
        struct.pack_into('>8I', blob, 84, 1, 0x160, 0x200, 0x200, len(data), len(data), 6, 16)
        functions, _ = detect_functions(blob, verbose=False)
        return {start for start, _ in functions}

    def test_pair_with_independent_abi_frames(self):
        self.assertTrue({0x120, 0x130}.issubset(self.starts([0, 0x120, 0x130, 1])))

    def test_pair_without_both_frames_is_not_inferred(self):
        self.assertFalse({0x120, 0x130} & self.starts([0, 0x120, 0x130, 1], second_frame=False))

    def test_repeated_pointer_and_single_pointer_are_not_pairs(self):
        for table in ([0, 0x120, 0x120, 0], [0, 0x120, 0, 0], [0x120, 0x40000, 0, 0]):
            self.assertNotIn(0x120, self.starts(table))

    def test_frame_proof_cannot_cross_a_return(self):
        self.assertFalse({0x120, 0x130} & self.starts([0, 0x120, 0x130, 1], leading_return=True))

    def test_link_save_uses_the_abi_slot(self):
        self.assertTrue({0x120, 0x130}.issubset(self.starts([0x120, 0x130, 0], second_save=0x24004080)))

    def test_unrelated_stack_and_register_stores_are_not_proofs(self):
        for word in (0x24FF40D2 ^ (3 << 7), 0x24FF4002, 0x240040D2, 0x24000080):
            self.assertFalse({0x120, 0x130} & self.starts([0x120, 0x130, 0], second_save=word))

    def test_long_table_and_explicit_constructor_keep_their_contract(self):
        self.assertTrue({0x120, 0x130, 0x140}.issubset(self.starts([0x120, 0x130, 0x140, 0])))
        self.assertIn(0x120, self.starts([0xFFFFFFFF, 0x120, 0, 0]))


if __name__ == '__main__':
    unittest.main()
