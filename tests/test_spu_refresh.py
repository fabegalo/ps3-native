"""Bounded SPU cache refresh preserves owned artifacts on validation/write failures."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / 'external/ps3recomp/tools'
sys.path.insert(0, str(TOOLS))
from spu_program_pipeline import publish_refresh
from wrap_spu_elf import wrap
from spu_disasm import disassemble_spu
from spu_lifter import SPULifter


def digest(data):
    return hashlib.sha256(data).hexdigest()


class SpuRefreshTests(unittest.TestCase):
    def test_repeated_image_entries_preserve_all_verified_targets(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            image = root / 'callbacks.elf'
            image.write_bytes(wrap(struct.pack('>16I', 0x35000000, *([0x40200000] * 15)),
                                   base=0x10000, entry=0x10000))
            output = root / 'output'
            command = [sys.executable, str(TOOLS / 'build_spu_workloads.py'), '--input', str(image),
                       '--lifted', str(output), '--out', str(output / 'spu_workloads.c')]
            first = subprocess.run(command, capture_output=True, timeout=30)
            self.assertEqual(first.returncode, 0, first.stderr)
            name = json.loads((output / 'inventory.json').read_text())['programs'][0]['name']
            result = subprocess.run(command + ['--refresh', '--extra-funcs', name + '=0x10010',
                                    '--extra-funcs', name + '=0x10020,0x10010'],
                                    capture_output=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            program = json.loads((output / 'inventory.json').read_text())['programs'][0]
            self.assertTrue({0x10010, 0x10020}.issubset({a for a, b in program['diagnostics']['functions']}))

    def test_refresh_adds_images_without_overwriting_foreign_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest = json.dumps({'outputs': {'sources.cmake': digest(b'old')}, 'programs': []}).encode()
            (root / 'inventory.json').write_bytes(manifest)
            (root / 'sources.cmake').write_bytes(b'old')
            files = {'sources.cmake': b'new', 'inventory.json': b'new manifest', 'spu_new/code.c': b'code'}
            replace = Path.replace
            failed = False

            def fail_manifest(path, destination):
                nonlocal failed
                if Path(destination).name == 'inventory.json' and not failed:
                    failed = True
                    raise OSError('injected failure')
                return replace(path, destination)

            with patch.object(Path, 'replace', fail_manifest):
                with self.assertRaises(OSError):
                    publish_refresh(root, files, digest(manifest))
            self.assertFalse((root / 'spu_new').exists())
            self.assertEqual((root / 'sources.cmake').read_bytes(), b'old')
            self.assertEqual((root / 'inventory.json').read_bytes(), manifest)
            with self.assertRaises(ValueError):
                publish_refresh(root, {**files, '../escaped.c': b'bad'}, digest(manifest))
            hardlink = Path.hardlink_to

            def concurrent_file(path, target):
                path.write_bytes(b'foreign')
                return hardlink(path, target)

            with patch.object(Path, 'hardlink_to', concurrent_file):
                with self.assertRaises(FileExistsError):
                    publish_refresh(root, files, digest(manifest))
            self.assertEqual((root / 'spu_new/code.c').read_bytes(), b'foreign')
            (root / 'spu_new/code.c').unlink()
            (root / 'spu_new').rmdir()
            publish_refresh(root, files, digest(manifest))
            self.assertEqual({p.relative_to(root).as_posix(): p.read_bytes()
                              for p in root.rglob('*') if p.is_file()}, files)

    def test_merged_transfer_requires_a_prepared_chunk_entry(self):
        words = [0x40200000, 0x40200000, 0x40200000, 0x32000100,
                 0x40800004, 0x24000404, 0x102, 0x40200000]
        instructions = disassemble_spu(struct.pack('>8I', *words), 0x10000)
        lifter = SPULifter()
        lifter.original_bounds = {0x10000: 0x10010, 0x10010: 0x10020}
        with self.assertRaisesRegex(ValueError, 'prepared chunk entry'):
            lifter.lift_function(instructions, 0x10000, 0x10020)

    def test_merged_verification_rejects_partial_instruction_bounds(self):
        instructions = disassemble_spu(struct.pack('>8I', *([0x40200000] * 8)), 0x10000)
        lifter = SPULifter()
        lifter.original_bounds = {0x10000: 0x1000F, 0x10010: 0x10020}
        with self.assertRaises(ValueError):
            lifter.lift_function(instructions, 0x10000, 0x10020)

    def test_publication_order_rollback_and_foreign_changes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            before = {'sources.cmake': b'old sources', 'spu_workloads.c': b'old registry'}
            manifest = json.dumps({'outputs': {name: digest(data) for name, data in before.items()},
                                   'programs': []}).encode()
            before['inventory.json'] = manifest
            for name, data in before.items():
                (root / name).write_bytes(data)
            with patch.object(Path, 'replace', side_effect=AssertionError('unchanged artifact rewritten')):
                publish_refresh(root, before, digest(manifest))
            after = {name: b'new ' + data for name, data in before.items()}
            replace = Path.replace
            destinations = []

            def fail_second(path, destination):
                destinations.append(Path(destination).name)
                if len(destinations) == 2:
                    raise OSError('injected publication failure')
                return replace(path, destination)

            with patch.object(Path, 'replace', fail_second):
                with self.assertRaises(OSError):
                    publish_refresh(root, after, digest(manifest))
            self.assertEqual({p.name: p.read_bytes() for p in root.iterdir()}, before)
            (root / 'foreign.txt').write_bytes(b'concurrent work')
            with self.assertRaises(ValueError):
                publish_refresh(root, after, digest(manifest))
            self.assertEqual((root / 'foreign.txt').read_bytes(), b'concurrent work')
            (root / 'foreign.txt').unlink()
            (root / 'sources.cmake').write_bytes(b'changed by another writer')
            with self.assertRaises(ValueError):
                publish_refresh(root, after, digest(manifest))
            self.assertEqual((root / 'sources.cmake').read_bytes(), b'changed by another writer')
            (root / 'sources.cmake').write_bytes(before['sources.cmake'])
            destinations.clear()

            def record(path, destination):
                destinations.append(Path(destination).name)
                return replace(path, destination)

            with patch.object(Path, 'replace', record):
                publish_refresh(root, after, digest(manifest))
            self.assertEqual(destinations[-1], 'inventory.json')
            self.assertEqual({p.name: p.read_bytes() for p in root.iterdir()}, after)

    def test_pipeline_refresh_records_mode_and_preserves_failed_generation(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            image = root / 'own.elf'
            words = [0x40200000, 0x40200000, 0x40200000, 0x32000080,
                     0x40800004, 0x24000404, 0x102, 0x40200000]
            image.write_bytes(wrap(struct.pack('>8I', *words), base=0x10000, entry=0x10000))
            output = root / 'output'
            command = [sys.executable, str(TOOLS / 'build_spu_workloads.py'), '--input', str(image),
                       '--lifted', str(output), '--out', str(output / 'spu_workloads.c')]

            def run(*extra):
                return subprocess.run(command + list(extra), capture_output=True, timeout=30)

            first = run()
            self.assertEqual(first.returncode, 0, first.stderr)
            result = run('--refresh', '--merge-chunks')
            self.assertEqual(result.returncode, 0, result.stderr)
            report = json.loads((output / 'inventory.json').read_text())
            self.assertTrue(report['provenance']['options']['merge_chunks'])
            before = {p.relative_to(output): p.read_bytes() for p in output.rglob('*') if p.is_file()}
            name = report['programs'][0]['name']
            result = run('--refresh', '--code-end', name + '=0x10000')
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual({p.relative_to(output): p.read_bytes() for p in output.rglob('*') if p.is_file()}, before)
            second = root / 'second.elf'
            second.write_bytes(wrap(struct.pack('>8I', *([0x40800005] + words[1:])),
                                    base=0x10000, entry=0x10000))
            result = run('--refresh', '--merge-chunks', '--input', str(second))
            self.assertEqual(result.returncode, 0, result.stderr)
            report = json.loads((output / 'inventory.json').read_text())
            self.assertTrue(report['complete'])
            self.assertEqual(len(report['programs']), 2)
            for path, data in before.items():
                if path.parts[0] == name:
                    self.assertEqual((output / path).read_bytes(), data)


if __name__ == '__main__':
    unittest.main()
