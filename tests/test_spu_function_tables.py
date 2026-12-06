from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'external/ps3recomp/tools'))
from find_spu_functions import detect_functions


class SpuFunctionTables(unittest.TestCase):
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
