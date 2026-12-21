import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
import subprocess

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from ps3native.catalog import inventory
from ps3native.preparation import prepare, spu_artifacts

ROOT = Path(__file__).resolve().parents[1]


class PreparationTests(unittest.TestCase):
    def test_spu_inventory_binds_real_generator_outputs_and_input_revision(self):
        tools = ROOT / 'external/ps3recomp/tools'
        sys.path.insert(0, str(tools))
        from wrap_spu_elf import wrap
        fixture_dir = Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR', ROOT / 'build/tests/generated'))
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            source = base / 'own-spu.elf'
            source.write_bytes(wrap((fixture_dir / 'spu.bin').read_bytes(), base=0, entry=0))
            output = base / 'generated'
            result = subprocess.run([sys.executable, str(tools / 'build_spu_workloads.py'), '--input', str(source),
                            '--lifted', str(output), '--out', str(output / 'spu_workloads.c'),
                            '--constructor', '--merge-chunks'], timeout=15, capture_output=True)
            self.assertEqual(result.returncode, 0, (result.stdout + result.stderr)[-2000:])
            artifacts = spu_artifacts(ROOT, output, source)
            with self.assertRaisesRegex(ValueError, 'execution domain'):
                spu_artifacts(ROOT, output, source, execution_domain='isolated')
            report = json.loads((output / 'inventory.json').read_text())
            program = report['programs'][0]
            generated = output / program['name'] / 'spu_recomp.c'
            original_code = generated.read_bytes()
            self.assertIn(str(generated.resolve()), artifacts)
            report['complete'] = False
            report['programs'].append({'status': 'unsupported', 'reason': 'own negative control'})
            (output / 'inventory.json').write_text(json.dumps(report))
            with self.assertRaisesRegex(ValueError, 'not explicitly prepared'):
                spu_artifacts(ROOT, output)
            report['provenance']['options']['allow_partial'] = True
            (output / 'inventory.json').write_text(json.dumps(report))
            self.assertIn(str(generated.resolve()), spu_artifacts(ROOT, output, source))
            report['programs'].append({'status': 'handled', 'reason': 'own loader-relocated copy'})
            (output / 'inventory.json').write_text(json.dumps(report))
            self.assertIn(str(generated.resolve()), spu_artifacts(ROOT, output, source))
            report['programs'][-1]['outputs'] = {program['name'] + '/spu_recomp.c': '0' * 64}
            (output / 'inventory.json').write_text(json.dumps(report))
            with self.assertRaisesRegex(ValueError, 'Handled SPU program'):
                spu_artifacts(ROOT, output, source)
            report['programs'].pop()
            (output / 'inventory.json').write_text(json.dumps(report))
            source.write_bytes(b'changed revision')
            with self.assertRaisesRegex(ValueError, 'another ELF revision'):
                spu_artifacts(ROOT, output, source)
            generated.write_text('tampered')
            with self.assertRaisesRegex(ValueError, 'artifact changed'):
                spu_artifacts(ROOT, output)
            generated.write_bytes(original_code)
            program['outputs'][program['name'] + '/../../escape'] = '0' * 64
            (output / 'inventory.json').write_text(json.dumps(report))
            with self.assertRaisesRegex(ValueError, 'artifact changed|escaped'):
                spu_artifacts(ROOT, output)

    def test_handled_spu_program_owns_no_runtime_key(self):
        tools = ROOT / 'external/ps3recomp/tools'
        sys.path.insert(0, str(tools))
        from wrap_spu_elf import wrap
        fixture_dir = Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR', ROOT / 'build/tests/generated'))
        code = (fixture_dir / 'spu.bin').read_bytes()
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            original, moved = base / 'original.elf', base / 'moved.elf'
            original.write_bytes(wrap(code, base=0, entry=0))
            moved.write_bytes(wrap(code, base=0x100, entry=0x100))  # same text, another load address
            handled = base / 'handled.json'
            handled.write_text(json.dumps({hashlib.sha256(original.read_bytes()).hexdigest(): 'loader copy'}))

            def generate(name, *extra):
                output = base / name
                result = subprocess.run([sys.executable, str(tools / 'build_spu_workloads.py'), '--input', str(original),
                                         '--input', str(moved), '--lifted', str(output),
                                         '--out', str(output / 'spu_workloads.c'), *extra], timeout=30, capture_output=True)
                report = json.loads((output / 'inventory.json').read_text())
                return result.returncode, {p['sha256']: p for p in report['programs']}, output

            rc, programs, _ = generate('ambiguous')
            self.assertNotEqual(rc, 0)
            self.assertTrue(all('collision' in p['reason'] for p in programs.values()))
            rc, programs, output = generate('handled', '--handled', str(handled))
            self.assertEqual(rc, 0)
            statuses = {p['entry']: p['status'] for p in programs.values()}
            self.assertEqual(statuses, {0: 'handled', 0x100: 'registered'})
            spu_artifacts(ROOT, output, moved)

    def test_isolated_spu_preparation_has_no_gameos_workload_binding(self):
        tools = ROOT / 'external/ps3recomp/tools'
        sys.path.insert(0, str(tools))
        from wrap_spu_elf import wrap
        import struct
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            legacy = subprocess.run([sys.executable, str(tools / 'build_spu_workloads.py'), '--images', str(base),
                                     '--lifted', str(base / 'legacy'), '--out', str(base / 'legacy.c'),
                                     '--execution-domain', 'isolated'], capture_output=True, timeout=15)
            self.assertNotEqual(legacy.returncode, 0)
            self.assertIn(b'isolated execution requires --input', legacy.stderr)
            source = base / 'own-isolated.elf'
            source.write_bytes(wrap(struct.pack('>3I', 0x101, 0x40800483, 0), base=0x200, entry=0x200))
            output = base / 'generated'
            result = subprocess.run([sys.executable, str(tools / 'build_spu_workloads.py'), '--input', str(source),
                                     '--lifted', str(output), '--out', str(output / 'spu_workloads.c'),
                                     '--execution-domain', 'isolated'], capture_output=True, timeout=15)
            self.assertEqual(result.returncode, 0, (result.stdout + result.stderr)[-2000:])
            spu_artifacts(ROOT, output, source, execution_domain='isolated')
            with self.assertRaisesRegex(ValueError, 'execution domain'):
                spu_artifacts(ROOT, output, source)
            registration = (output / 'spu_workloads.c').read_text()
            self.assertIn('spu_begin_isolated_image(', registration)
            self.assertNotIn('    spu_workload_register_img(', registration)
            report = json.loads((output / 'inventory.json').read_text())
            report['programs'][0]['diagnostics']['execution_domain'] = 'gameos'
            (output / 'inventory.json').write_text(json.dumps(report))
            with self.assertRaisesRegex(ValueError, 'execution domain'):
                spu_artifacts(ROOT, output, execution_domain='isolated')
            name = report['programs'][0]['name']
            result = subprocess.run([sys.executable, str(tools / 'build_spu_workloads.py'), '--input', str(source),
                                     '--lifted', str(output), '--out', str(output / 'spu_workloads.c'),
                                     '--execution-domain', 'isolated', '--data-range', name + '=0x204:0x208'], capture_output=True, timeout=15)
            self.assertEqual(result.returncode, 0, (result.stdout + result.stderr)[-2000:])
            spu_artifacts(ROOT, output, execution_domain='isolated')
            program = json.loads((output / 'inventory.json').read_text())['programs'][0]
            self.assertEqual(program['executable_ranges'], [[0x200,0x204],[0x208,0x20C]])
            self.assertTrue(all(not start <= 0x204 < end for start, end in program['diagnostics']['functions']))
            self.assertEqual((output / name / 'image.elf').read_bytes(), source.read_bytes())

    def test_spu_data_ranges_reject_invalid_metadata(self):
        sys.path.insert(0, str(ROOT / 'external/ps3recomp/tools'))
        from spu_program_pipeline import exclude_data_ranges
        for ranges in ([(4,8),(4,12)], [(1,8)], [(4,4)], [(0,4)], [(12,20)]):
            with self.assertRaises(ValueError):
                exclude_data_ranges([(0,16)], ranges, 0)

    def test_real_lifter_cache_reuse_invalidation_and_tampering(self):
        fixture_dir = Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR', ROOT / 'build/tests/generated'))
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            source = base / 'original.elf'
            original = (fixture_dir / 'ppu.elf').read_bytes()
            source.write_bytes(original)
            cache = base / 'cache'
            first = prepare(ROOT, inventory(source), cache)
            self.assertEqual(first['stage'], 'ppu-aot-generated')
            self.assertFalse(first['runnable'])
            self.assertFalse(first['cache_hit'])
            second = prepare(ROOT, inventory(source), cache)
            self.assertTrue(second['cache_hit'])
            self.assertEqual(source.read_bytes(), original)
            changed = bytearray(original)
            changed[0x107] = 20  # li r3,20 instead of 19: a distinct revision.
            source.write_bytes(changed)
            third = prepare(ROOT, inventory(source), cache)
            self.assertNotEqual(first['cache_path'], third['cache_path'])
            self.assertNotEqual(first['outputs']['ppu_recomp.c'], third['outputs']['ppu_recomp.c'])
            source.write_bytes(original)
            (Path(first['cache_path']) / 'ppu_recomp.c').write_text('tampered')
            with self.assertRaisesRegex(ValueError, 'Cached output changed'):
                prepare(ROOT, inventory(source), cache)
            self.assertTrue(Path(third['cache_path']).is_dir())

    def test_encrypted_content_never_reaches_lifter(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'EBOOT.BIN'
            source.write_bytes(b'SCE\0own-encrypted-fixture')
            result = prepare(ROOT, inventory(source), Path(tmp) / 'cache')
            self.assertEqual(result['stage'], 'blocked')
            self.assertFalse(result['runnable'])
            self.assertFalse((Path(tmp) / 'cache').exists())
