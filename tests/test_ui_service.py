"""Own service-image fixtures; original firmware is never part of these tests."""
from pathlib import Path
import json
import hashlib
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'src'))
from ps3native.ui_service import service_elf, program, frame_program, function_exports, CODE, DATA, TOC, bind_crt_main, image_offset, CRT_MAIN_SLOT, CRT_MAIN_WORD, artifacts, elf_provider_definition
from ps3native.catalog import digest
from ui_fixture import own_image
from ps3native.audio_service import program as audio_program


class UiServiceTests(unittest.TestCase):
    def test_static_exports_require_original_identity_backing_and_descriptor(self):
        image=bytearray(own_image(service_memory=True))
        struct.pack_into('>BB5H4I',image,0x2500,28,0,1,1,1,0,0,0,0x6C0540,0x6C0560,0x6C0568)
        image[0x2540:0x254A]=b'allocator\0'
        struct.pack_into('>III',image,0x2560,0x83B2CC6F,0,0x6C0600)
        struct.pack_into('>II',image,0x2600,0x10010,TOC)
        self.assertEqual(function_exports(image,0x6C0500,'allocator'),{0x10010})
        for offset,value in ((0x2600,0x800000),(0x2600,0x10011),(0x2604,0),(0x2568,0x800000)):
            invalid=bytearray(image);struct.pack_into('>I',invalid,offset,value)
            with self.subTest(offset=offset,value=value),self.assertRaises(ValueError):function_exports(invalid,0x6C0500,'allocator')
        with self.assertRaises(ValueError):function_exports(image,0x6C0500,'stdc')
    def test_frame_uses_original_delta_and_original_begin_run_end(self):
        sys.path.insert(0,str(ROOT/'external/ps3recomp/tools'))
        from ppu_disasm import decode
        words=frame_program();instructions=[decode(w,CODE+0x400+i*4) for i,w in enumerate(words)]
        calls=[]
        for i,w in enumerate(words):
            if w>>26==18:
                offset=w&0x3FFFFFC
                if offset&0x2000000:offset-=0x4000000
                calls.append(CODE+0x400+i*4+offset)
        self.assertEqual(calls,[0x3981D4,0x356F20,0x356F94,0x356EFC])
        self.assertEqual(sum(i.mnemonic=='fmuls' for i in instructions),1)
        self.assertEqual(sum(i.mnemonic=='fmr' for i in instructions),3)
        self.assertLess(len(words)*4,0x400)
    def test_elf_provider_uses_original_exports_ranges_and_source_identity(self):
        original=bytearray(own_image(service_memory=True))
        struct.pack_into('>BB5H4I',original,0x2500,28,0,1,1,0,1,0,0,0x6C0540,0x6C0560,0x6C0568)
        original[0x2540:0x2544]=b'paf\0'
        struct.pack_into('>4I',original,0x2560,0xFACEBEEF,0xFACEBEEF,0x6C0088,0x6C008C)
        text=elf_provider_definition(original,0x6C0500)
        self.assertIn('{"paf",0xFACEBEEFu,0x006C0088u}',text)
        self.assertIn(hashlib.sha256(original).hexdigest(),text)
        self.assertIn('{0x6C0000u,0x100000u}',text)
        for offset,fmt,value in ((0x2500,'B',44),(0x2501,'B',1),(0x2502,'H',2),
                                 (0x250A,'H',1),(0x2508,'H',2),(0x2568,'I',0x800000)):
            invalid=bytearray(original);struct.pack_into('>'+fmt,invalid,offset,value)
            with self.subTest(offset=offset),self.assertRaises(ValueError):elf_provider_definition(invalid,0x6C0500)

    def test_shared_service_preserves_original_loads_tls_and_nonoverlapping_boot(self):
        original=own_image(service_memory=True)
        audio,_=audio_program(['/dev_flash/sys/external/own.sprx'],shared_ui=True)
        linked,entry=bind_crt_main(original,0x820000)
        output=service_elf(linked,program(),entry=entry,service=audio,imports=(0x6C0500,0x6C052C))
        self.assertEqual(struct.unpack_from('>Q',output,24)[0],entry)
        word=struct.unpack_from('>I',output,image_offset(output,CRT_MAIN_SLOT,4))[0]
        self.assertEqual(CRT_MAIN_SLOT+(word&0x3FFFFFC),0x820000)
        headers=[struct.unpack_from('>IIQQQQQQ',output,64+i*56) for i in range(struct.unpack_from('>H',output,56)[0])]
        self.assertEqual([p[3] for p in headers if p[0]==1],[0x10000,0x6C0000,CODE,DATA,0x820000,0x830000])
        for a,size in ((0x820000,0x900),(0x830000,0x400)):
            self.assertEqual(output[image_offset(output,a,size):][:size],audio[image_offset(audio,a,size):][:size])
        param=next(p for p in headers if p[0]==0x60000002)
        self.assertEqual(struct.unpack_from('>II',output,param[2]+24),(0x6C0500,0x6C052C))
        self.assertEqual(output[image_offset(output,0x6C0080,8):][:8],original[0x2080:0x2088])
        for offset,fmt,value in ((64+16,'Q',CODE),(64+56+16,'Q',0x820000),
                                 (64+32,'Q',len(audio)),(54,'H',55)):
            bad=bytearray(audio);struct.pack_into('>'+fmt,bad,offset,value)
            with self.subTest(offset=offset),self.assertRaises(ValueError):service_elf(original,program(),service=bad)
        with self.assertRaises(ValueError):bind_crt_main(original,0x4000000)

    def test_service_preserves_load_bytes_tls_permissions_and_alignment(self):
        original = own_image(); output = service_elf(original, program())
        self.assertEqual(struct.unpack_from('>Q', output, 24)[0], DATA)
        headers = [struct.unpack_from('>IIQQQQQQ', output, 64 + 56 * i)
                   for i in range(struct.unpack_from('>H', output, 56)[0])]
        for index in range(2):
            before = struct.unpack_from('>IIQQQQQQ', original, 64 + 56 * index)
            after = headers[index]
            self.assertEqual(after[3:], before[3:])
            self.assertEqual(after[1], before[1])
            self.assertEqual(output[after[2]:after[2]+after[5]], original[before[2]:before[2]+before[5]])
        for p in headers:
            if p[0] == 1: self.assertEqual((p[2]-p[3]) & (p[7]-1), 0)
        tls = next(p for p in headers if p[0] == 7)
        self.assertEqual(tls[3:], (0x20080, 0x20080, 8, 396, 8))
        self.assertEqual(output[tls[2]:tls[2]+8], original[0x2080:0x2088])
        data = next(p for p in headers if p[0] == 1 and p[3] == DATA)
        self.assertEqual(struct.unpack_from('>II', output, data[2]), (CODE, TOC))
        param = next(p for p in headers if p[0] == 0x60000001)
        self.assertEqual(struct.unpack_from('>5I', output, param[2]), (32,0x13BCC5F6,1,0x12345678,1001))
        self.assertNotEqual(output[:64], original[:64])

    def test_invalid_or_overlapping_images_are_rejected(self):
        for offset, fmt, value in ((16, 'H', 0xFFA4), (18, 'H', 62), (54, 'H', 55),
                                    (80, 'Q', CODE), (96, 'Q', 0x4000), (112, 'Q', 3),
                                    (176+16, 'Q', 0x30000), (56,'H',3), (0x400,'I',16),
                                    (0x404,'I',0), (232+8,'Q',0x3000)):
            data = bytearray(own_image()); struct.pack_into('>'+fmt, data, offset, value)
            with self.subTest(offset=offset), self.assertRaises(ValueError): service_elf(data, program())
        with self.assertRaises(ValueError): service_elf(own_image(), [0] * 1025)

    def test_boot_calls_original_initializers_and_failure_exits_nonzero(self):
        words = program(); calls = []
        for i, word in enumerate(words):
            if word >> 26 == 18:
                displacement = word & 0x3FFFFFC
                if displacement & 0x2000000: displacement -= 0x4000000
                calls.append(CODE + i * 4 + displacement)
        self.assertEqual(calls, [0x5151E4, 0x354C84, 0x5FBE3C, 0x357254])
        self.assertEqual(words[-4:], [0x3860FFFF, 0x39600029, 0x44000002, 0x4E800020])
        self.assertLess(len(words) * 4, 4096)

    def test_static_crt_binding_changes_only_the_verified_main_operand(self):
        original=own_image(service_memory=True);linked,entry=bind_crt_main(original)
        at=image_offset(original,CRT_MAIN_SLOT,4)
        self.assertEqual(linked[:at],original[:at]);self.assertEqual(linked[at+4:],original[at+4:])
        self.assertEqual(struct.unpack_from('>I',original,at)[0],CRT_MAIN_WORD)
        word=struct.unpack_from('>I',linked,at)[0]
        self.assertEqual(CRT_MAIN_SLOT+(word&0x3FFFFFC),CODE)
        output=service_elf(linked,program(),entry=entry)
        self.assertEqual(struct.unpack_from('>Q',output,24)[0],entry)
        bad=bytearray(original);bad[at+3]^=4
        with self.assertRaisesRegex(ValueError,'binding changed'):bind_crt_main(bad)

    def test_service_receipt_rejects_changed_inputs_outputs_pin_and_escape(self):
        with tempfile.TemporaryDirectory() as temporary, patch('ps3native.ui_service.dependency',return_value=(None,{'commit':'own-pin'})):
            root=Path(temporary);directory=root/'prepared';directory.mkdir()
            source=root/'own.elf';source.write_bytes(own_image())
            output=directory/'entry.cpp';output.write_bytes(b'own generated entry')
            receipt=dict(stage='original-ui-service-aot',pin='own-pin',
                inputs={str(source):digest(source)},outputs={output.name:digest(output)})
            def write(): (directory/'receipt.json').write_text(json.dumps(receipt),encoding='utf-8')
            write();self.assertIn(str(output.resolve()),artifacts(root,directory))
            for field,value in (('stage','other'),('pin','changed')):
                before=receipt[field];receipt[field]=value;write()
                with self.assertRaises(ValueError):artifacts(root,directory)
                receipt[field]=before
            write();source.write_bytes(b'changed original')
            with self.assertRaisesRegex(ValueError,'input changed'):artifacts(root,directory)
            source.write_bytes(own_image());output.write_bytes(b'changed generation')
            with self.assertRaisesRegex(ValueError,'output changed'):artifacts(root,directory)
            receipt['outputs']={'../own.elf':digest(source)};write()
            with self.assertRaisesRegex(ValueError,'escaped'):artifacts(root,directory)


if __name__ == '__main__': unittest.main()
