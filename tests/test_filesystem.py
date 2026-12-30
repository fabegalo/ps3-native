import os
from pathlib import Path
import subprocess
import tempfile
import unittest
import struct
import shutil
import re
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))


class FilesystemTests(unittest.TestCase):
    def assert_free_space(self, reported, before, after):
        # The runner shares its volume with other processes during the guest query.
        low, high = sorted((before, after))
        self.assertGreater(reported, low - 16384)
        self.assertLess(reported, high + 16384)

    def test_lv2_mkdir_preserves_private_permissions_across_processes(self):
        default=Path(__file__).resolve().parents[1]/'build/tests/generated'
        fixture=Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR',default))
        exe=fixture.parent/('ps3-native-contracts.exe' if os.name=='nt' else 'ps3-native-contracts')
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);state=root/'estado ação';state.mkdir();(state/'own.txt').write_bytes(b'keep')
            env={**os.environ,'PS3_HDD0_ROOT':str(state),'PS3_VFS_ROOT':str(root),'PS3_VFS_DISC':'present'}
            for mode in ('fs_mkdir','fs_mkdir_stat'):
                result=subprocess.run([str(exe),mode,str(root)],env=env,capture_output=True,timeout=15)
                self.assertEqual(result.returncode,0,(mode,result.stdout,result.stderr))
            self.assertTrue((state/'ação').is_dir())
            self.assertEqual((state/'own.txt').read_bytes(),b'keep')
            for mode,message in [('fs_mkdir_mode',b'permission mapping'),('fs_mkdir_rights',b'write rights'),
                                 ('fs_mkdir_existing_write',b'write open caller rights')]:
                result=subprocess.run([str(exe),mode,str(root)],env=env,capture_output=True,timeout=15)
                self.assertEqual(result.returncode,86,(mode,result.stderr));self.assertIn(message,result.stderr)
            self.assertFalse((state/'unsupported').exists());self.assertFalse((state/'denied').exists())
            try: (state/'escape').symlink_to(root,target_is_directory=True)
            except OSError: return
            result=subprocess.run([str(exe),'fs_mkdir_escape',str(root)],env=env,capture_output=True,timeout=15)
            self.assertEqual(result.returncode,86,result.stderr)
            self.assertFalse((root/'outside').exists())

    def test_lv2_directory_stream_preserves_unicode_and_handles(self):
        default=Path(__file__).resolve().parents[1]/'build/tests/generated'
        fixture=Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR',default))
        exe=fixture.parent/('ps3-native-contracts.exe' if os.name=='nt' else 'ps3-native-contracts')
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); state=root/'estado ação'; state.mkdir()
            (state/'pasta').mkdir(); (state/'own.txt').write_bytes(b'own fixture')
            (state/'ação.txt').write_bytes(b'Unicode fixture')
            third=root/'flash3'; third.mkdir(); (third/'own.txt').write_bytes(b'other volume')
            env={**os.environ,'PS3_FLASH2_ROOT':str(state),'PS3_FLASH3_ROOT':str(third),'PS3_VFS_ROOT':str(root)}
            result=subprocess.run([str(exe),'fs_dir',str(root)],env=env,capture_output=True,timeout=20)
            self.assertEqual(result.returncode,0,(result.stdout,result.stderr))
            self.assertIn('[directory-entry] 2 ação.txt'.encode(),result.stdout)
            self.assertIn(b'[directory-entry] 1 pasta',result.stdout)
            self.assertIn(b'[directory-entry] 2 own.txt',result.stdout)
            result=subprocess.run([str(exe),'fs_dir_flash3',str(root)],env=env,capture_output=True,timeout=20)
            self.assertEqual(result.returncode,0,(result.stdout,result.stderr))
            self.assertIn(b'[directory-entry] 2 own.txt',result.stdout)
            self.assertNotIn('ação.txt'.encode(),result.stdout)
            for volume in ('flash2','flash3'):
                result=subprocess.run([str(exe),'fs_udf_query',volume],env=env,capture_output=True,timeout=20)
                self.assertEqual(result.returncode,0,(volume,result.stdout,result.stderr))
            result=subprocess.run([str(exe),'fs_dir_mount_device',str(root)],env=env,capture_output=True,timeout=20)
            self.assertEqual(result.returncode,86,(result.stdout,result.stderr))
            self.assertIn(b'audited, configured device binding',result.stderr)
    def test_directory_symlink_cannot_escape_configured_volume(self):
        default=Path(__file__).resolve().parents[1]/'build/tests/generated'
        fixture=Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR',default))
        exe=fixture.parent/('ps3-native-contracts.exe' if os.name=='nt' else 'ps3-native-contracts')
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); state=root/'flash2'; state.mkdir()
            env={**os.environ,'PS3_FLASH2_ROOT':str(state),'PS3_VFS_ROOT':str(root)}
            try: (state/'escape').symlink_to(root,target_is_directory=True)
            except OSError: self.skipTest('Host denies the owned directory symlink fixture')
            result=subprocess.run([str(exe),'fs_dir_escape',str(root)],env=env,capture_output=True,timeout=20)
            self.assertEqual(result.returncode,86,(result.stdout,result.stderr))
            self.assertTrue(b'escaping or unavailable directory mount' in result.stderr or b'path escapes its mount backing' in result.stderr, result.stderr)

    def test_real_read_and_fail_closed_original_protection(self):
        default = Path(__file__).resolve().parents[1] / 'build/tests/generated'
        fixture = Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR', default))
        exe = fixture.parent / ('ps3-native-contracts.exe' if os.name == 'nt' else 'ps3-native-contracts')
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'disc'
            game = root / 'PS3_GAME'
            game.mkdir(parents=True)
            plain = game / 'own.txt'; plain.write_bytes(b'own-fixture\0!')
            protected = game / 'protected.edat'; protected.write_bytes(b'NPD\0' + bytes(256))
            keys, values, entries = bytearray(), bytearray(), bytearray()
            for key, value in (('TITLE', 'Own fixture'), ('TITLE_ID', 'TEST00001'), ('CATEGORY', 'DG')):
                raw = value.encode() + b'\0'
                entries += struct.pack('<HHIII', len(keys), 0x204, len(raw), len(raw), len(values))
                keys += key.encode() + b'\0'; values += raw
            key_offset = 20 + len(entries)
            (game / 'PARAM.SFO').write_bytes(struct.pack('<4s4I', b'\0PSF', 0x101, key_offset, key_offset + len(keys), 3) + entries + keys + values)
            (Path(tmp) / 'outside.txt').write_text('outside original mount')
            snapshot = {p: p.read_bytes() for p in game.iterdir()}
            env = dict(os.environ, PS3_VFS_ROOT=str(root), PS3_HDD0_ROOT=str(Path(tmp) / 'state'),
                       FS_FSTAT_CAP='1', FS_FSTAT_CAP_PATH='own.txt')
            for mode, expected in (('fs', 0), ('fs_syscall', 0), ('fs_relative', 0), ('fs_boot', 0), ('fs_write', 86), ('fs_traversal', 86), ('fs_edat', 86)):
                if mode == 'fs_boot':
                    before_free = shutil.disk_usage(tmp).free // 1024
                result = subprocess.run([str(exe), mode, str(root)], capture_output=True, timeout=20, env=env)
                self.assertEqual(result.returncode, expected, (mode, result.stdout, result.stderr))
                if mode == 'fs_boot':
                    after_free = shutil.disk_usage(tmp).free // 1024
                self.assertEqual(snapshot, {p: p.read_bytes() for p in game.iterdir()})
                if mode == 'fs':
                    self.assertEqual(int(re.search(rb'\[fstat-mtime\] (\d+)', result.stdout)[1]), int(plain.stat().st_mtime))
                if mode == 'fs_boot':
                    reported = int(re.search(rb'\[boot-space-kb\] (\d+)', result.stdout)[1])
                    self.assert_free_space(reported, before_free, after_free)
            self.assertFalse((game / 'protected.edat.dec').exists())
            corrupt = bytearray((game / 'PARAM.SFO').read_bytes())
            struct.pack_into('<I', corrupt, 8, 0xFFFFFFF0)
            (game / 'PARAM.SFO').write_bytes(corrupt)
            result = subprocess.run([str(exe), 'fs_boot_broken', str(root)], capture_output=True, timeout=20, env=env)
            self.assertEqual(result.returncode, 0, (result.stdout, result.stderr))

    def test_game_data_query_preserves_unicode_hdd_and_originals(self):
        default = Path(__file__).resolve().parents[1] / 'build/tests/generated'
        fixture = Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR', default))
        exe = fixture.parent / ('ps3-native-contracts.exe' if os.name == 'nt' else 'ps3-native-contracts')
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            root = base / 'disc'
            game = root / 'PS3_GAME'
            game.mkdir(parents=True)
            hdd = base / ('estado ação ' + 'x' * 80)
            hdd.mkdir()
            env = dict(os.environ, PS3_VFS_ROOT=str(root), PS3_HDD0_ROOT=str(hdd))
            def sfo(category, title='TEST00001'):
                fields = [('CATEGORY', category)] + ([('TITLE_ID', title)] if title is not None else [])
                keys, values, entries = bytearray(), bytearray(), bytearray()
                for key, value in fields:
                    raw = value.encode() + b'\0'
                    entries += struct.pack('<HHIII', len(keys), 0x204, len(raw), len(raw), len(values))
                    keys += key.encode() + b'\0'; values += raw
                key_offset = 20 + len(entries)
                return struct.pack('<4s4I', b'\0PSF', 0x101, key_offset, key_offset + len(keys), len(fields)) + entries + keys + values
            (game / 'PARAM.SFO').write_bytes(sfo('DG'))
            def check(mode, expected=0):
                before = {p.relative_to(base): p.read_bytes() for p in base.rglob('*') if p.is_file()}
                dirs = {p.relative_to(base) for p in base.rglob('*') if p.is_dir()}
                before_free = shutil.disk_usage(hdd).free // 1024
                result = subprocess.run([str(exe), mode, str(root)], capture_output=True, timeout=20, env=env)
                self.assertEqual(result.returncode, expected, (mode, result.stdout, result.stderr))
                after_free = shutil.disk_usage(hdd).free // 1024
                self.assertEqual(before, {p.relative_to(base): p.read_bytes() for p in base.rglob('*') if p.is_file()})
                self.assertEqual(dirs, {p.relative_to(base) for p in base.rglob('*') if p.is_dir()})
                match = re.search(rb'\[data-space-kb\] (\d+)', result.stdout)
                if match:
                    self.assert_free_space(int(match[1]), before_free, after_free)
            check('fs_data_missing')
            check('fs_data_escape')
            check('fs_data_permit')
            data = hdd / 'game/TEST00001'
            data.mkdir(parents=True)
            check('fs_data_missing')  # An empty directory is not installed game data.
            (data / 'PARAM.SFO').write_bytes(sfo('GD'))
            check('fs_data_present')
            check('fs_data_size')
            (data / 'USRDIR').mkdir()
            for mode, expected in (('fs_data_content', 0), ('fs_data_content_foreign', 86), ('fs_data_content_escape', 86)):
                result = subprocess.run([str(exe), mode, str(root)], capture_output=True, timeout=20, env=env)
                self.assertEqual(result.returncode, expected, (mode, result.stdout, result.stderr))
            self.assertEqual((data / 'USRDIR/ação/cache.idx').read_bytes(), b'own-data')
            self.assertFalse((data / 'USRDIR/foreign').exists())
            self.assertFalse((hdd / 'game/TEST00002').exists())
            for title in (None, 'OTHER0001'):
                (data / 'PARAM.SFO').write_bytes(sfo('GD', title))
                check('fs_data_content', 86)
            (data / 'PARAM.SFO').write_bytes(sfo('DG'))
            check('fs_data_broken')
            (data / 'PARAM.SFO').write_bytes(b'\0PSF' + bytes(16))
            check('fs_data_broken')

    def test_installation_recovery_and_atomic_publication(self):
        default = Path(__file__).resolve().parents[1] / 'build/tests/generated'
        fixture = Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR', default))
        exe = fixture.parent / ('ps3-native-contracts.exe' if os.name == 'nt' else 'ps3-native-contracts')
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'disc'
            (root / 'PS3_GAME').mkdir(parents=True)
            hdd = Path(tmp) / 'estado ação'; hdd.mkdir()
            env = dict(os.environ, PS3_VFS_ROOT=str(root), PS3_HDD0_ROOT=str(hdd), PS3_NATIVE_CONTENT_ID='0'*64)
            def run(mode, code=0, override=None):
                r = subprocess.run([str(exe), mode, str(root)], capture_output=True, timeout=20, env=override or env)
                self.assertEqual(r.returncode, code, (r.stdout, r.stderr))
            run('fs_data_install_stage')
            run('fs_data_install_unload', 86)
            stage = hdd / '.native-install/TEST00001-0000000000000000/data'
            self.assertTrue((stage / 'USRDIR').is_dir())
            self.assertFalse((stage / 'PARAM.SFO').exists())
            self.assertFalse((hdd / 'game/TEST00001').exists())
            (stage / 'USRDIR/own.bin').write_bytes(b'original fixture data')
            before = {p.relative_to(hdd): p.read_bytes() for p in hdd.rglob('*') if p.is_file()}
            run('fs_data_install', 86, dict(env, PS3_NATIVE_CONTENT_ID='0'*63+'1'))
            self.assertEqual(before, {p.relative_to(hdd): p.read_bytes() for p in hdd.rglob('*') if p.is_file()})
            run('fs_data_install')
            final = hdd / 'game/TEST00001'
            self.assertEqual((final / 'USRDIR/own.bin').read_bytes(), b'original fixture data')
            self.assertEqual((final / 'USRDIR/ação.bin').read_bytes(), bytes(range(20)) + b'\xEE')
            from ps3native.catalog import sfo
            self.assertEqual(sfo(final / 'PARAM.SFO'),
                             {'CATEGORY':'GD', 'TITLE':'Updated title', 'TITLE_17':'Título local', 'TITLE_ID':'TEST00001', 'VERSION':'01.23'})
            self.assertFalse(stage.exists())
            # A concurrently created target must survive publication unchanged.
            second = Path(tmp) / 'race'; second.mkdir()
            run('fs_data_install_race', 86, dict(env, PS3_HDD0_ROOT=str(second)))
            self.assertTrue((second / 'game/TEST00001').is_dir())
            self.assertTrue((second / '.native-install/TEST00001-0000000000000000/data/PARAM.SFO').is_file())
    def test_installation_rejects_hard_links(self):
        default = Path(__file__).resolve().parents[1] / 'build/tests/generated'
        fixture = Path(os.environ.get('PS3_NATIVE_FIXTURE_DIR', default))
        exe = fixture.parent / ('ps3-native-contracts.exe' if os.name == 'nt' else 'ps3-native-contracts')
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'disc'; (root / 'PS3_GAME').mkdir(parents=True)
            linked = Path(tmp) / 'linked'; linked.mkdir()
            linked_env = dict(os.environ, PS3_VFS_ROOT=str(root), PS3_HDD0_ROOT=str(linked), PS3_NATIVE_CONTENT_ID='0'*64)
            def run(mode, code):
                result = subprocess.run([str(exe), mode, str(root)], capture_output=True, timeout=20, env=linked_env)
                self.assertEqual(result.returncode, code, (result.stdout, result.stderr))
            run('fs_data_install_stage', 0)
            outside = Path(tmp) / 'original.bin'; outside.write_bytes(b'preserved original')
            link = linked / '.native-install/TEST00001-0000000000000000/data/USRDIR/escape.bin'
            try:
                os.link(outside, link)
            except PermissionError:
                self.skipTest('Host denies creation of the owned hard-link fixture')
            run('fs_data_install_escape', 86)
            self.assertEqual(outside.read_bytes(), b'preserved original')
