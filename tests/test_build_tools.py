"""Private CMake staging and offline selection."""
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'src'))
from ps3native import build_tools as tools  # noqa: E402


class CMakeToolsTests(unittest.TestCase):
    def test_lock_and_corrupt_archive(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory)
            for system in ('windows', 'linux', 'macos'):
                for arch in ('x64', 'arm64'):
                    spec = tools.pin(ROOT, f'{system}-{arch}')
                    self.assertEqual(spec['version'], '4.5.2')
                    self.assertRegex(spec['sha256'], r'^[0-9a-f]{64}$')
                    self.assertTrue(spec['url'].startswith('https://github.com/Kitware/CMake/releases/download/v4.5.2/'))
                    (cache / spec['url'].rsplit('/', 1)[1]).write_bytes(b'incomplete')
                    with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                        tools.cached(spec, cache)

    def test_staged_modules_and_notices(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            archive = root / 'kit.zip'
            with zipfile.ZipFile(archive, 'w') as files:
                for name in ('bin/cmake.exe', 'bin/ctest.exe', 'bin/cmcldeps.exe', 'share/cmake-4.5/Modules/CMake.cmake',
                             'share/cmake-4.5/Help/index.rst', 'doc/cmake/LICENSE.rst', 'doc/cmake/cmcppdap/NOTICE'):
                    files.writestr('kit/' + name, 'example')
            spec = dict(version='4.5.2', sha256=tools.sha(archive), url='https://example.invalid/kit.zip')
            with patch.object(tools, 'pin', return_value=spec):
                tools.stage_cmake(root, 'windows-x64', root, root)
            self.assertTrue((root / 'tools/cmake/share/cmake-4.5/Modules/CMake.cmake').is_file())
            self.assertTrue((root / 'licenses/CMake/cmcppdap/NOTICE').is_file())
            self.assertTrue((root / 'tools/cmake/bin/cmcldeps.exe').is_file())
            self.assertFalse((root / 'tools/cmake/bin/ctest.exe').exists())
            self.assertFalse((root / 'tools/cmake/share/cmake-4.5/Help').exists())

    def test_windows_resources_require_helper_in_both_kits(self):
        for arch in ('x64', 'arm64'):
            for development in (False, True):
                bins = tools.cmake_binaries('windows-' + arch, development)
                self.assertEqual(bins['cmcldeps'], 'bin/cmcldeps.exe')
                self.assertEqual('ctest' in bins, development)
            for system in ('linux', 'macos'):
                self.assertNotIn('cmcldeps', tools.cmake_binaries(system + '-' + arch))

    def test_installed_tool_fails_closed(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            shutil.copyfile(ROOT / 'deps.lock.json', root / 'deps.lock.json')
            exe = root / 'tools/cmake' / tools.executable(tools.host())
            exe.parent.mkdir(parents=True)
            exe.write_bytes(b'modified')
            manifest = dict(files={exe.relative_to(root).as_posix(): '0' * 64})
            (root / 'package-manifest.json').write_text(json.dumps(manifest), encoding='utf-8')
            with patch.object(tools.subprocess, 'check_output') as run, patch.object(tools, 'cached') as download:
                with self.assertRaisesRegex(ValueError, 'Invalid CMake'):
                    tools.cmake(root)
                run.assert_not_called()
                download.assert_not_called()
