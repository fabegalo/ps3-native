import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from ps3native import llvm


class LLVMTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.tools = self.root / 'source'
        driver = self.tools / 'bin/clang-cl.exe'
        driver.parent.mkdir(parents=True)
        driver.write_bytes(b'driver')
        self.header = self.tools / 'lib/clang/23/include/stddef.h'
        self.header.parent.mkdir(parents=True)
        self.header.write_bytes(b'header')
        spec = dict(sha256='archive', tools={'clang-cl.exe': llvm.sha(driver)})
        lock = dict(version='23.1.7', tools=['clang-cl.exe'], hosts={llvm.host(): spec})
        (self.root / 'deps.lock.json').write_text(json.dumps(dict(llvm=lock)))

    def test_reject_wrong_tool_before_install(self):
        (self.tools / 'bin/clang-cl.exe').write_bytes(b'other')
        with self.assertRaises(ValueError):
            llvm.install(self.root, self.tools)
        self.assertFalse(llvm.location(self.root).exists())

    def test_missing_header_and_architecture(self):
        folder = llvm.install(self.root, self.tools)
        self.assertEqual(folder, llvm.install(self.root))
        receipt = folder / 'receipt.json'
        actual = json.loads(receipt.read_bytes())
        actual['target'] = 'other'
        receipt.write_text(json.dumps(actual))
        with self.assertRaises(ValueError):
            llvm.install(self.root)
        (folder / self.header.relative_to(self.tools)).unlink()
        with self.assertRaises(ValueError):
            llvm.install(self.root)

    def test_installed_package_offline(self):
        folder = llvm.install(self.root, self.tools)
        (self.root / 'tools').mkdir()
        folder.rename(self.root / 'tools/llvm')
        (self.root / 'package-manifest.json').write_text('{}')
        with patch.object(llvm.urllib.request, 'urlopen', side_effect=AssertionError):
            self.assertEqual(llvm.install(self.root), self.root / 'tools/llvm')
            (self.root / 'tools/llvm/bin/clang-cl.exe').write_bytes(b'wrong')
            with self.assertRaises(ValueError):
                llvm.install(self.root)
