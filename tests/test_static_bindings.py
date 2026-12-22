"""Own ELF/PRX fixtures for offline instruction bindings; no firmware bytes."""
from pathlib import Path
import hashlib
import json
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'src'))
sys.path.insert(0, str(ROOT / 'external/ps3recomp/tools'))
from ps3native.static_bindings import providers, bind_reference
from ps3native.firmware import prepare_prx, firmware_artifacts, validate_prx, data_interfaces
from lift_prx import Prx
from lle_fixture import own_prx_data_import


def own_provider():
    data = bytearray(0x200)
    data[:16] = b'\x7fELF\x02\x02\x01' + bytes(9)
    struct.pack_into('>HHIQQQIHHHHHH', data, 16, 2, 21, 1, 0, 64, 0, 0, 64, 56, 1, 64, 0, 0)
    struct.pack_into('>IIQQQQQQ', data, 64, 1, 6, 0x100, 0x09200000, 0, 0x100, 0x9000, 0x100)
    data[0x100] = 28
    struct.pack_into('>4H', data, 0x104, 1, 0, 1, 0)
    struct.pack_into('>3I', data, 0x110, 0x09200040, 0x09200060, 0x09200064)
    data[0x140:0x149] = b'ownAlias\0'
    struct.pack_into('>II', data, 0x160, 0xD00DBEEF, 0x09208000)
    return bytes(data)


def own_consumer():
    data = bytearray(own_prx_data_import())
    data.extend(bytes(24))
    struct.pack_into('>Q', data, 208, 288)
    struct.pack_into('>H', data, 0x220, 1)  # mandatory variable import
    struct.pack_into('>3I', data, 0x180, 0x3C600000, 0x38630000, 0x4E800020)
    struct.pack_into('>6I', data, 0x2B0, 6, 0x82, 8, 4, 0x86, 8)
    struct.pack_into('>3I', data, 0x2C8, 0, 0, 0)
    struct.pack_into('>QHBBIQ', data, 0x300 + 10 * 24, 0xB4, 0, 0, 1, 1, 0x82)
    struct.pack_into('>QHBBIQ', data, 0x300 + 11 * 24, 0xC0, 0, 0, 1, 1, 0x86)
    return bytes(data)


class StaticBindingTests(unittest.TestCase):
    def test_lifecycle_only_plugin_keeps_its_original_module_identity(self):
        from lle_fixture import own_prx
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp); source = d / 'plugin.prx'
            data = bytearray(own_prx(module_start=True))
            struct.pack_into('>I', data, 0x144, 0x11C)
            source.write_bytes(data)
            out = prepare_prx(ROOT, source, d / 'cache', 0x09000000, 'ownSynthetic',
                              module_start=True, module_only=True)
            receipt = json.loads((out / 'receipt.json').read_text())
            self.assertEqual(receipt['exports'], 0)
            self.assertIn('"ownSynthetic", "ownSynthetic"', (out / 'bundle.cpp').read_text())
            firmware_artifacts(ROOT, out)
            with self.assertRaisesRegex(ValueError, 'identity'):
                prepare_prx(ROOT, source, d / 'cache', 0x09000000, 'inventedName',
                            module_start=True, module_only=True)

    def test_fixed_provider_exports_writable_bss_and_hashes_original(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'provider.elf'
            original = own_provider(); source.write_bytes(original)
            spec = dict(source=str(source), exports=0x09200000)
            symbols, records, inputs = providers([spec])
            self.assertEqual(symbols['ownAlias', 0xD00DBEEF]['address'], 0x09208000)
            self.assertEqual(inputs[str(source.resolve())], hashlib.sha256(original).hexdigest())
            self.assertEqual(records[0]['library'], 'ownAlias')
            for offset, width, value in ((16, 'H', 0xFFA4), (96, 'Q', 0x101), (0x164, 'I', 0x09209000),
                                          (0x110, 'I', 0x09209000), (0x10A, 'H', 1)):
                bad = bytearray(original); struct.pack_into('>' + width, bad, offset, value)
                source.write_bytes(bad)
                with self.subTest(offset=offset), self.assertRaises(ValueError): providers([spec])
            constant = bytearray(original); struct.pack_into('>I', constant, 68, 4)  # read-only segment
            source.write_bytes(constant); symbols, _, _ = providers([spec])
            self.assertEqual(symbols['ownAlias', 0xD00DBEEF]['mapped'], [(0x09200000, 0x09209000)])
            source.write_bytes(original)
            with self.assertRaisesRegex(ValueError, 'Duplicate'): providers([spec, spec])
            two = bytearray(original); struct.pack_into('>4H', two, 0x104, 1, 0, 2, 0)
            struct.pack_into('>II', two, 0x160, 0xD00DBEEF, 0xD00DBEF0)
            struct.pack_into('>II', two, 0x180, 0x09208000, 0x974)
            struct.pack_into('>2I', two, 0x114, 0x09200060, 0x09200080)
            source.write_bytes(two); symbols, _, _ = providers([spec])
            self.assertEqual(list(symbols), [('ownAlias', 0xD00DBEEF)])  # 0x974 stays unbound
            struct.pack_into('>I', two, 0x164, 0xD00DBEEF); source.write_bytes(two)
            with self.assertRaisesRegex(ValueError, 'Duplicate'): providers([spec])
            source.write_bytes(original)

    def test_prepared_prx_provider_uses_its_verified_relocated_image(self):
        from ps3native.prx_identity import own_sources
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp); source = d / 'provider.prx'; prepared = d / 'prepared'
            (prepared / 'relocated').mkdir(parents=True)
            elf = bytearray(own_provider()[:0x100])
            struct.pack_into('>H', elf, 16, 0xFFA4)
            struct.pack_into('>IIQQQQQQ', elf, 64, 1, 6, 0, 0, 0, 0x100, 0x9000, 0x100)
            source.write_bytes(elf)
            image = bytearray(0x9000); image[:0x100] = own_provider()[0x100:]
            image_path = prepared / 'relocated/provider_image.bin'; image_path.write_bytes(image)
            def receipt(source_sha=None, image_sha=None):
                (prepared / 'receipt.json').write_text(json.dumps({
                    'stage': 'original-prx-aot-generated',
                    'key': {'source_sha256': source_sha or hashlib.sha256(elf).hexdigest(), 'base': 0x09200000},
                    'outputs': {'relocated/provider_image.bin': image_sha or hashlib.sha256(image).hexdigest()}}))
            receipt()
            spec = dict(source=str(source), exports=0x09200000, prepared=str(prepared))
            symbols, records, inputs = providers([spec])
            self.assertEqual(symbols['ownAlias', 0xD00DBEEF]['address'], 0x09208000)
            self.assertEqual(symbols['ownAlias', 0xD00DBEEF]['sha256'], hashlib.sha256(elf).hexdigest())
            self.assertEqual(records[0]['prepared'], str(prepared.resolve()))
            self.assertEqual(inputs[str(image_path.resolve())], hashlib.sha256(image).hexdigest())
            for bad in (dict(source_sha='0' * 64), dict(image_sha='0' * 64)):
                receipt(**bad)
                with self.subTest(**bad), self.assertRaisesRegex(ValueError, 'verified preparation'): providers([spec])
            receipt()
            with self.assertRaisesRegex(ValueError, 'executable ELF'):
                providers([dict(source=str(source), exports=0x09200000)])
            image_path.write_bytes(image[:0x8000]); receipt(image_sha=hashlib.sha256(image[:0x8000]).hexdigest())
            with self.assertRaisesRegex(ValueError, 'prepared image'): providers([spec])
            own = {'key': {'source_sha256': 'a' * 64}, 'inputs': {'own.prx': 'a' * 64, 'provider.prx': 'b' * 64}}
            self.assertEqual(own_sources(own), [Path('own.prx')])

    def test_instruction_binding_and_negative_controls(self):
        provider = dict(address=0x09208000, sha256='a' * 64, mapped=[(0x09200000, 0x09209000)])
        for kind, instruction, immediate in ((6, 0x3C600000, 0x921), (4, 0x38630000, 0x8008),
                                              (4, 0x80630000, 0x8008)):
            image = bytearray(struct.pack('>I', instruction))
            result = bind_reference(image, 0x09000000, (0x09000000, 0x09000004),
                                    'ownAlias', 1, kind, 0x09000002, 8, provider)
            self.assertEqual(struct.unpack('>I', image)[0], instruction | immediate)
            self.assertEqual(result[-1], immediate)
        image = bytearray(12)
        result = bind_reference(image, 0x09000000, (0x09000000, 0x09000004), 'ownAlias', 1, 1, 0x09000008, 8, provider)
        self.assertEqual((bytes(image), result[-1]), (struct.pack('>3I', 0, 0, 0x09208008), 0x09208008))
        # A data word may not lie in code, be unaligned, leave the image or its provider.
        for slot, addend in ((0x09000000, 0), (0x09000006, 0), (0x0900000C, 0), (0x08FFFFFC, 0), (0x09000008, 0x1000)):
            image = bytearray(12)
            with self.subTest(slot=slot, addend=addend), self.assertRaises(ValueError):
                bind_reference(image, 0x09000000, (0x09000000, 0x09000004), 'ownAlias', 1, 1, slot, addend, provider)
            self.assertEqual(image, bytearray(12))
        for kind, slot, addend, instruction in ((1, 0x09000002, 0, 0x3C600000),
                                               (6, 0x09000000, 0, 0x3C600000),
                                               (6, 0x09000006, 0, 0x3C600000),
                                               (6, 0x09000002, -1, 0x3C600000),
                                               (6, 0x09000002, 0x1000, 0x3C600000),
                                               (6, 0x09000002, 0, 0x38630000),
                                               (4, 0x09000002, 0, 0x60630000)):
            image = bytearray(struct.pack('>I', instruction))
            with self.subTest(kind=kind, slot=slot, addend=addend), self.assertRaises(ValueError):
                bind_reference(image, 0x09000000, (0x09000000, 0x09000004),
                               'ownAlias', 1, kind, slot, addend, provider)

    def test_pipeline_patches_before_lifting_and_preserves_provenance(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp); source = d / 'consumer.prx'; provider = d / 'provider.elf'
            original = own_consumer(); source.write_bytes(original); provider.write_bytes(own_provider())
            spec = dict(source=str(provider), exports=0x09200000)
            base = 0x09000000
            image, _ = Prx(str(source)).build_image(base)
            with self.assertRaisesRegex(ValueError, 'verified static provider'):
                data_interfaces(source, validate_prx(source, base), image, base)
            out = prepare_prx(ROOT, source, d / 'cache', base, 'ownSynthetic', static_providers=[spec])
            self.assertEqual(source.read_bytes(), original)
            image = (out / 'relocated/consumer_image.bin').read_bytes()
            self.assertEqual(struct.unpack_from('>2I', image, 0x80), (0x3C600921, 0x38638008))
            path = out / 'receipt.json'; receipt = json.loads(path.read_text())
            self.assertEqual(receipt['static_data_imports'], 2)
            binder = next(name for name in receipt['inputs'] if name.endswith('static_bindings.py'))
            for revision, accepted in (('919ce5b3a56712b6614aec8acf89266e06a4320fb77ddb1507206a1fc3b40881', True), ('b' * 64, False)):
                old = json.loads(json.dumps(receipt))
                old['key']['static_bindings_sha256'] = old['inputs'][binder] = revision
                path.write_text(json.dumps(old))
                with self.subTest(revision=revision):
                    if accepted: firmware_artifacts(ROOT, out)
                    else:
                        with self.assertRaisesRegex(ValueError, 'binding preparation changed'): firmware_artifacts(ROOT, out)
            path.write_text(json.dumps(receipt)); firmware_artifacts(ROOT, out)
            self.assertIn('NativeLleStaticDataImport static_refs', (out / 'bundle.cpp').read_text())
            self.assertIn(str(provider.resolve()), firmware_artifacts(ROOT, out))
            provider.write_bytes(b'changed original')
            with self.assertRaisesRegex(ValueError, 'input revision changed'): firmware_artifacts(ROOT, out)

    def test_only_the_known_source_compatible_adapter_is_accepted(self):
        from lle_fixture import own_prx
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp); source = d / 'own.prx'; source.write_bytes(own_prx())
            out = prepare_prx(ROOT, source, d / 'cache', 0x09000000, 'ownSynthetic')
            path = out / 'receipt.json'; receipt = json.loads(path.read_text())
            receipt['key']['adapter_sha256'] = '54a5b37bffe586ee47ff3d8d05de421a202495c8bd737c07ce1c6c559b34e2ff'
            path.write_text(json.dumps(receipt)); firmware_artifacts(ROOT, out)
            receipt['key']['module_only'] = True; path.write_text(json.dumps(receipt))
            with self.assertRaisesRegex(ValueError, 'adapter changed'): firmware_artifacts(ROOT, out)
            receipt['key'].pop('module_only')
            receipt['key']['adapter_sha256'] = 'dbd9bd07f682394a56c8d46eb94651b3fc7d9c6421a95680811b6d8626f80ea1'
            path.write_text(json.dumps(receipt)); firmware_artifacts(ROOT, out)
            receipt['static_data_imports'] = 1; path.write_text(json.dumps(receipt))
            with self.assertRaisesRegex(ValueError, 'adapter changed'): firmware_artifacts(ROOT, out)
            receipt.pop('static_data_imports'); receipt['key']['adapter_sha256'] = 'b' * 64
            path.write_text(json.dumps(receipt))
            with self.assertRaisesRegex(ValueError, 'adapter changed'): firmware_artifacts(ROOT, out)


if __name__ == '__main__':
    unittest.main()
