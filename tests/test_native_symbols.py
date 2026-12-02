import hashlib
import json
from pathlib import Path
import tempfile
import unittest
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from ps3native.native_symbols import firmware_symbols


class NativeSymbolsTests(unittest.TestCase):
    def test_images_at_equal_guest_pcs_keep_distinct_host_symbols(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            headers = []
            for index in range(2):
                directory = root / str(index)
                (directory / 'lift').mkdir(parents=True)
                files = {'lift/ppu_recomp.c': 'void func_09000000(void) {}',
                         'lift/ppu_recomp.h': 'void func_09000000(void);',
                         'bundle.cpp': 'auto entry = func_09000000;'}
                for name, text in files.items():
                    (directory / name).write_text(text, encoding='utf-8')
                receipt = {'key': {'source_sha256': hashlib.sha256(bytes([index])).hexdigest()},
                           'outputs': {name: hashlib.sha256((directory / name).read_bytes()).hexdigest() for name in files}}
                (directory / 'receipt.json').write_text(json.dumps(receipt))
                output = directory / 'symbols.h'
                firmware_symbols(directory, output)
                headers.append(output.read_text())
                timestamp = output.stat().st_mtime_ns
                firmware_symbols(directory, output)
                self.assertEqual(timestamp, output.stat().st_mtime_ns)
                self.assertIn('func_09000000', headers[-1])
                for name, text in files.items():
                    self.assertEqual((directory / name).read_text(), text)
                (directory / 'lift/ppu_recomp.c').write_text('void func_09000004(void) {}')
                with self.assertRaisesRegex(ValueError, 'symbol input changed'):
                    firmware_symbols(directory, output)
            self.assertNotEqual(headers[0], headers[1])


if __name__ == '__main__':
    unittest.main()
