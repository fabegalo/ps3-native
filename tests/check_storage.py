import os
from pathlib import Path
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory(prefix='ps3-native-storage-') as temporary:
    root = Path(temporary).resolve()
    for name in ('HDD-ação', 'cache', 'flash2', 'flash3', 'firmware', 'other'):
        (root / name).mkdir()
        (root / name / 'own').write_bytes(b'owned')
    env = {key: value for key, value in os.environ.items() if not key.startswith('PS3_')}
    env.update(PS3_HDD0_ROOT=str(root / 'HDD-ação'), PS3_HDD1_ROOT=str(root / 'cache'),
               PS3_FLASH2_ROOT=str(root / 'flash2'), PS3_FLASH3_ROOT=str(root / 'flash3'),
               PS3_DEV_FLASH=str(root / 'firmware'), PS3_VFS_ROOT=str(root), PS3_VFS_DISC='none')
    for mode, expected in (('storage_devices', 0), ('storage_escape', 86), ('storage_info_missing',86), ('storage_list_limit',86)):
        result = subprocess.run([sys.argv[1], mode, str(root)], env=env, capture_output=True, timeout=15)
        if result.returncode != expected:
            raise AssertionError((mode, result.returncode, result.stdout[-1000:], result.stderr[-2000:]))
        reason=b'path escapes its mount backing' if mode=='storage_escape' else b'directory backing has no verified 64-byte block-device metadata'
        if mode=='storage_list_limit': reason=b'device list allocation requires modeled kernel capacity'
        if expected == 86 and reason not in result.stderr:
            raise AssertionError(result.stderr[-2000:])
    for mode,expected in (('storage_cache_write',0),('storage_cache_foreign',86)):
        result=subprocess.run([sys.argv[1],mode,str(root)],env=env,capture_output=True,timeout=15)
        if result.returncode!=expected or (expected==86 and b'mkdir caller write rights require audit' not in result.stderr):
            raise AssertionError((mode,result.returncode,result.stderr[-2000:]))
    cache=root/'cache/caches/TEST00001_own-cache'
    assert (cache/'own-dir').is_dir() and not (cache/'foreign').exists()
    assert (cache/'own-dir/cache.idx').read_bytes()==b'cache-bytes'
    assert (root / 'HDD-ação' / 'own').read_bytes() == b'owned'
    assert (root / 'firmware' / 'own').read_bytes() == b'owned'
