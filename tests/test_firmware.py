from pathlib import Path
import json
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'src'))
from ps3native.firmware import validate_prx, prepare_prx, firmware_artifacts, data_interfaces
from ps3native.prx_identity import identity, attach_self
from lle_fixture import own_prx, own_prx_data_export, own_prx_data_import, own_prx_function_import


class FirmwareTests(unittest.TestCase):
    def test_original_self_location_can_be_added_to_existing_verified_aot(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp);source=d/'own.prx';data=own_prx();source.write_bytes(data)
            out=prepare_prx(ROOT,source,d/'cache',0x09000000,'ownSynthetic')
            paired=d/'dev_flash/vsh/module/own.sprx';paired.parent.mkdir(parents=True)
            count=struct.unpack_from('>H',data,56)[0];ph=struct.unpack_from('>Q',data,32)[0]
            control=(224+count*56+15)&~15;image=bytearray(control+48)
            image[:8]=b'SCE\0\0\0\0\2';image[10:12]=b'\0\1'
            struct.pack_into('>Q',image,16,len(image));struct.pack_into('>Q',image,40,112)
            struct.pack_into('>QQ',image,48,160,224);struct.pack_into('>QQ',image,88,control,48)
            image[160:224]=data[:64];image[224:224+count*56]=data[ph:ph+count*56]
            struct.pack_into('>IIQ',image,control,1,48,0)
            paired.write_bytes(image)
            before=(out/'receipt.json').read_bytes();bad=bytearray(image);bad[160+24]^=4;paired.write_bytes(bad)
            with self.assertRaisesRegex(ValueError,'headers differ'):attach_self(ROOT,out,paired)
            self.assertEqual((out/'receipt.json').read_bytes(),before)
            paired.write_bytes(image)
            self.assertEqual(attach_self(ROOT,out,paired)['guest_path'],'/dev_flash/vsh/module/own.sprx')
            bound=(out/'receipt.json').read_bytes();attach_self(ROOT,out,paired)
            self.assertEqual((out/'receipt.json').read_bytes(),bound)
            self.assertIn(str(paired.resolve()),firmware_artifacts(ROOT,out))

    def test_function_address_references_use_the_existing_import_dispatch(self):
        sys.path.insert(0,str(ROOT/'external/ps3recomp/tools'))
        from lift_prx import Prx
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp);source=d/'own.prx';original=own_prx_function_import(function_refs=True)
            source.write_bytes(original)
            base=0x09008000
            out=prepare_prx(ROOT,source,d/'cache',base,'ownSynthetic')
            image=(out/'relocated/own_image.bin').read_bytes()
            hi,lo=struct.unpack_from('>II',image,0x80)
            pointer=(((hi&65535)<<16)+struct.unpack('>h',struct.pack('>H',lo&65535))[0])&0xFFFFFFFF
            self.assertEqual(pointer,base+0x200)
            self.assertEqual(struct.unpack_from('>II',image,0x200),(base+0xA0,base+0x8180))
            code=(out/'lift/ppu_recomp.c').read_text()
            self.assertIn('ps3_native_prx_import("ownImport", 1u, 0xCAFEBABEu, ctx);',code)
            self.assertEqual(source.read_bytes(),original)
            for offset,value in ((0x2B0,57),(0x2B8,1),(0x180,0x38600000),
                                 (0x434,0x82),(0x2C8,1)):
                bad=bytearray(original);struct.pack_into('>I',bad,offset,value);source.write_bytes(bad)
                with self.assertRaises(SystemExit):Prx(str(source)).build_image(base)

    def test_original_function_import_preserves_namespace_and_version(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp); source=d/'own.prx'; source.write_bytes(own_prx_function_import())
            out=prepare_prx(ROOT,source,d/'cache',0x09000000,'ownSynthetic')
            text=(out/'lift/ppu_recomp.c').read_text()
            self.assertIn('ps3_native_prx_import("ownImport", 1u, 0xCAFEBABEu, ctx);',text)
            self.assertNotIn('ps3_hle_call(0xCAFEBABEu, ctx);',text)

    def test_original_identity_binds_location_and_region_backing(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp); source=d/'own.prx'; source.write_bytes(own_prx())
            out=prepare_prx(ROOT,source,d/'cache',0x09000000,'ownSynthetic')
            value=identity(out)
            self.assertEqual((value['guest_path'],value['memory_bytes']),('/dev_flash/sys/external/own.sprx',0x20000))
            receipt=json.loads((out/'receipt.json').read_text())
            original=d/'dev_flash/sys/internal/own.sprx'
            receipt['inputs'][str(original)]='identity-test-only'
            (out/'receipt.json').write_text(json.dumps(receipt))
            self.assertEqual(identity(out)['guest_path'],'/dev_flash/sys/internal/own.sprx')
            vsh=d/'dev_flash/vsh/module/own.sprx'
            receipt['inputs'][str(vsh)]=receipt['inputs'].pop(str(original))
            (out/'receipt.json').write_text(json.dumps(receipt))
            self.assertEqual(identity(out)['guest_path'],'/dev_flash/vsh/module/own.sprx')
            receipt['inputs'][str(original)]=receipt['inputs'].pop(str(vsh))
            (out/'receipt.json').write_text(json.dumps(receipt))
            data=bytearray(source.read_bytes()); struct.pack_into('>I',data,124,5); source.write_bytes(data)
            self.assertEqual(identity(out)['memory_bytes'],0x10000)
            struct.pack_into('>I',data,124,0x400007); source.write_bytes(data)
            self.assertEqual(identity(out)['memory_bytes'],0x20000)
            struct.pack_into('>I',data,124,5); source.write_bytes(data)
            struct.pack_into('>Q',data,168,3); source.write_bytes(data)
            self.assertEqual(identity(out)['memory_bytes'],0)
            receipt['inputs'][str(d/'arbitrary/own.sprx')]=receipt['inputs'].pop(str(original))
            (out/'receipt.json').write_text(json.dumps(receipt))
            with self.assertRaisesRegex(ValueError,'location'):identity(out)

    def test_ds_relocation_preserves_instruction_and_rejects_misalignment(self):
        sys.path.insert(0, str(ROOT / 'external/ps3recomp/tools'))
        from lift_prx import Prx
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'ds.prx'
            for instruction in (0xE8C20000, 0xE8C20001, 0xE8C20002, 0xF8C20001):
                data = bytearray(own_prx()); data.extend(bytes(24))
                struct.pack_into('>Q', data, 208, 0xA8)
                struct.pack_into('>I', data, 0x188, instruction)
                struct.pack_into('>QHBBIQ', data, 0x390, 0x8A, 0, 255, 0, 57, 0xF234)
                source.write_bytes(data); validate_prx(source, 0x09000000)
                image, _ = Prx(str(source)).build_image(0x09000000)
                self.assertEqual(struct.unpack_from('>I', image, 0x88)[0], instruction | 0xF234)
                self.assertEqual(image[0x84:0x88], data[0x184:0x188])
            for target, addend, instruction in ((0x89, 0xF234, 0xE8C20000),
                                                (0x8A, 0xF235, 0xE8C20000),
                                                (0x8A, 0xF234, 0x38600000),
                                                (0xFE, 0xF234, 0)):
                struct.pack_into('>I', data, 0x188, instruction)
                struct.pack_into('>QHBBIQ', data, 0x390, target, 0, 255, 0, 57, addend)
                source.write_bytes(data)
                with self.assertRaisesRegex(ValueError, 'ADDR16_LO_DS'): validate_prx(source, 0x09000000)
                with self.assertRaises(SystemExit): Prx(str(source)).build_image(0x09000000)

    def test_original_variable_interfaces_are_not_function_descriptors(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp); source = base / 'variables.prx'
            source.write_bytes(own_prx_data_export())
            output = prepare_prx(ROOT, source, base / 'cache', 0x09000000, 'ownAlias')
            receipt = json.loads((output / 'receipt.json').read_text())
            self.assertEqual((receipt['exports'], receipt['data_exports']), (0, 1))
            self.assertIn('"ownAlias", 0xD00DBEEFu, 0x09000180u', (output / 'bundle.cpp').read_text())
            source.write_bytes(own_prx_data_import())
            output = prepare_prx(ROOT, source, base / 'cache', 0x09000000, 'ownSynthetic')
            self.assertEqual(json.loads((output / 'receipt.json').read_text())['data_imports'], 1)
            self.assertIn('"ownAlias", 0xD00DBEEFu, 0x090001E0u', (output / 'bundle.cpp').read_text())
            sys.path.insert(0, str(ROOT / 'external/ps3recomp/tools'))
            from lift_prx import Prx
            source.write_bytes(own_prx_data_import()); original, _ = Prx(str(source)).build_image(0x09000000)
            for attributes, error in ((0x2009, None), (0x2001, 'static provider'), (0x4009, 'optional')):
                image = bytearray(original); struct.pack_into('>H', image, 0x120, attributes)  # import entry at 0x0900011C
                if error is None:
                    self.assertEqual(len(data_interfaces(source, validate_prx(source, 0x09000000), image, 0x09000000)[1]), 1)
                else:
                    with self.assertRaisesRegex(ValueError, error): data_interfaces(source, validate_prx(source, 0x09000000), image, 0x09000000)
            for offset, value in ((0x2B0, 4), (0x2B8, 4), (0x224, 0x10001), (0x220, 0x10000), (0x224, 0x10010000)):
                malformed = bytearray(own_prx_data_import()); struct.pack_into('>I', malformed, offset, value)
                source.write_bytes(malformed); prx = Prx(str(source)); image, _ = prx.build_image(0x09000000)
                with self.assertRaises(ValueError): data_interfaces(source, validate_prx(source, 0x09000000), image, 0x09000000)
    def test_multiple_original_libraries_share_one_prepared_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp); source = base / 'multiple.prx'
            source.write_bytes(own_prx(additional_library=True))
            for invalid in ('ownAlias', ['ownSynthetic'], ['missing'], [None], [[]]):
                with self.assertRaises(ValueError):
                    prepare_prx(ROOT, source, base / 'cache', 0x09000000, 'ownSynthetic', additional_libraries=invalid)
            output = prepare_prx(ROOT, source, base / 'cache', 0x09000000, 'ownSynthetic', additional_libraries=['ownAlias'])
            receipt = json.loads((output / 'receipt.json').read_text())
            self.assertEqual(receipt['key']['additional_libraries'], ['ownAlias'])
            self.assertEqual(receipt['exports'], 2)
            bundle = (output / 'bundle.cpp').read_text()
            self.assertIn('"ownAlias"', bundle)
            self.assertIn('0xD00DBEEFu, 0x09000170u', bundle)
            self.assertIn('0xD00DFEEDu, 0x09000170u', bundle)
            self.assertEqual(bundle.count('static const uint8_t image[]'), 1)
            self.assertIn(str(source.resolve()), firmware_artifacts(ROOT, output))
    def test_explicit_original_module_start_preparation(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp); source = base / 'start.prx'
            source.write_bytes(own_prx(module_start=True))
            with self.assertRaisesRegex(ValueError, 'module-start'):
                prepare_prx(ROOT, source, base / 'cache', 0x09000000, 'ownSynthetic')
            output = prepare_prx(ROOT, source, base / 'cache', 0x09000000, 'ownSynthetic', module_start=True)
            self.assertTrue(json.loads((output / 'receipt.json').read_text())['key']['module_start'])
            self.assertIn('0x09000198u', (output / 'bundle.cpp').read_text())
    def test_prx_bounds_and_relocations_reject_malformed_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'own.prx'
            source.write_bytes(b'SCE\0own-encrypted')
            with self.assertRaisesRegex(ValueError, 'decrypted'):
                validate_prx(source, 0x08000000)
            source.write_bytes(own_prx())
            self.assertEqual(len(validate_prx(source, 0x08000000)), 2)
            with self.assertRaisesRegex(ValueError, 'image arena'):
                validate_prx(source, 0x0D000000)
            for offset, value in ((0x30B, 255), (0x30F, 44)):
                data = bytearray(own_prx())
                data[offset] = value
                source.write_bytes(data)
                with self.assertRaisesRegex(ValueError, 'relocation'):
                    validate_prx(source, 0x08000000)
            data = bytearray(own_prx())
            # Elf64_Rela addends are signed: a symbol may precede its segment, never address zero.
            for addend, valid in ((-0x8C8, True), (-0x08000000, True), (-0x10000000, False), (0x100000000, False)):
                struct.pack_into('>q', data, 0x310, addend)
                source.write_bytes(data)
                if valid:
                    self.assertEqual(len(validate_prx(source, 0x08000000)), 2)
                    continue
                with self.assertRaisesRegex(ValueError, 'relocation value'):
                    validate_prx(source, 0x08000000)
            source.write_bytes(own_prx()[:-1])
            with self.assertRaisesRegex(ValueError, 'file bounds'):
                validate_prx(source, 0x08000000)

    def test_real_prx_pipeline_preserves_original_and_binds_cached_outputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            source = base / 'own.prx'
            original = own_prx()
            source.write_bytes(original)
            output = prepare_prx(ROOT, source, base / 'cache', 0x08000000, 'ownSynthetic')
            self.assertEqual(source.read_bytes(), original)
            code = output / 'lift/ppu_recomp.c'
            stamp = code.stat().st_mtime_ns
            self.assertEqual(prepare_prx(ROOT, source, base / 'cache', 0x08000000, 'ownSynthetic'), output)
            self.assertEqual(code.stat().st_mtime_ns, stamp)
            self.assertIn(str(source.resolve()), firmware_artifacts(ROOT, output))
            old_code = code.read_bytes()
            code.write_text('tampered')
            with self.assertRaisesRegex(ValueError, 'artifact changed'):
                firmware_artifacts(ROOT, output)
            code.write_bytes(old_code)
            source.write_bytes(b'changed input')
            with self.assertRaisesRegex(ValueError, 'input revision changed'):
                firmware_artifacts(ROOT, output)
            source.write_bytes(original)
            receipt = output / 'receipt.json'
            metadata = json.loads(receipt.read_text())
            metadata['outputs']['../escape'] = '0' * 64
            receipt.write_text(json.dumps(metadata))
            with self.assertRaisesRegex(ValueError, 'escaped'):
                firmware_artifacts(ROOT, output)
