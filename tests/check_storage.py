import os
from pathlib import Path
import subprocess
import sys
import tempfile
import re

# Geometry is measured from the backing block device; a tmpfs /tmp has none and
# must stay blocked, so keep the fixture on the build volume.
with tempfile.TemporaryDirectory(prefix='ps3-native-storage-',dir=Path(sys.argv[1]).resolve().parent) as temporary:
    root = Path(temporary).resolve()
    for name in ('HDD-ação', 'cache', 'flash2', 'flash3', 'firmware', 'other'):
        (root / name).mkdir()
        (root / name / 'own').write_bytes(b'owned')
    env = {key: value for key, value in os.environ.items() if not key.startswith('PS3_')}
    env.update(PS3_HDD0_ROOT=str(root / 'HDD-ação'), PS3_HDD1_ROOT=str(root / 'cache'),
               PS3_FLASH2_ROOT=str(root / 'flash2'), PS3_FLASH3_ROOT=str(root / 'flash3'),
               PS3_DEV_FLASH=str(root / 'firmware'), PS3_VFS_ROOT=str(root), PS3_VFS_DISC='none')
    for mode, expected in (('storage_processes',0), ('storage_devices', 0), ('storage_escape', 86), ('storage_info_missing',86), ('storage_list_limit',86)):
        result = subprocess.run([sys.argv[1], mode, str(root)], env=env, capture_output=True, timeout=15)
        if result.returncode != expected:
            raise AssertionError((mode, result.returncode, result.stdout[-1000:], result.stderr[-2000:]))
        reason=b'path escapes its mount backing' if mode=='storage_escape' else b'directory backing has no verified 64-byte block-device metadata'
        if mode=='storage_list_limit': reason=b'device list allocation requires modeled kernel capacity'
        if expected == 86 and reason not in result.stderr:
            raise AssertionError(result.stderr[-2000:])
    raw_env={**env,'PS3_STORAGE_PROFILE':'virtual-fat16-v1','PS3_HDD0_MOUNT':'deferred'}
    for mode,reason in (('storage_raw',None),('storage_raw_data',b'has no representation in the directory-backed volume'),
                        ('storage_raw_command',b'storage device command requires audit'),
                        ('storage_raw_write',b'raw HDD write has no representation')):
        result=subprocess.run([sys.argv[1],mode,str(root)],env=raw_env,capture_output=True,timeout=15)
        if result.returncode!=(86 if reason else 0) or (reason and reason not in result.stderr):
            raise AssertionError((mode,result.returncode,result.stderr[-2000:]))
    for mode in ('hdd0','hdd0_missing','flash','process','process_flash'):
        result=subprocess.run([sys.argv[1],'fs_udf_query',mode],env=env,capture_output=True,timeout=15)
        if result.returncode:raise AssertionError(('Mounted filesystem control',mode,result.returncode,result.stderr[-2000:]))
    readonly_env={**env,'PS3_VFS_ROOT':str(root/'other'),'PS3_VFS_DISC':'present'}
    for mode,expected in (('storage_readonly_open',0),('storage_readonly_unknown',86)):
        result=subprocess.run([sys.argv[1],mode,str(root)],env=readonly_env,capture_output=True,timeout=15)
        if result.returncode!=expected or (expected==86 and b'write open needs verified creation/descriptor binding' not in result.stderr):
            raise AssertionError((mode,result.returncode,result.stderr[-2000:]))
    for name in ('firmware','other'):
        assert {p.relative_to(root/name):p.read_bytes() for p in (root/name).rglob('*') if p.is_file()}=={Path('own'):b'owned'}
    for mode,expected in (('storage_cache_write',0),('storage_cache_foreign',86),
                          ('storage_cache_rmdir_foreign',86),('storage_cache_unlink_foreign',86),
                          ('storage_cache_rmdir_escape',86)):
        result=subprocess.run([sys.argv[1],mode,str(root)],env=env,capture_output=True,timeout=15)
        reason=b'remove path traversal' if mode.endswith('escape') else b'remove caller write rights require audit' if 'rmdir' in mode or 'unlink' in mode else b'mkdir caller write rights require audit'
        if result.returncode!=expected or (expected==86 and reason not in result.stderr):
            raise AssertionError((mode,result.returncode,result.stderr[-2000:]))
        if mode=='storage_cache_write' and sys.platform.startswith('linux'):
            block=Path(f'/sys/dev/block/{os.major(root.stat().st_dev)}:{os.minor(root.stat().st_dev)}')
            queue=block/'queue/logical_block_size'
            if not queue.exists() and (block/'partition').exists():queue=block/'../queue/logical_block_size'
            sector=int(queue.read_text());unit=os.statvfs(root).f_frsize
            measured=re.search(rb'Native geometry sector=(\d+) allocation=(\d+) logical=(\d+)',result.stdout)
            if not measured or tuple(map(int,measured.groups()))!=(sector,unit,sector):
                raise AssertionError(('Geometry differs from the backing block device',sector,unit,result.stdout))
            capacity=re.search(rb'Native capacity bytes=(\d+)',result.stdout)
            if not capacity or int(capacity.group(1))!=os.statvfs(root).f_blocks*unit:
                raise AssertionError(('Capacity differs from the backing filesystem',result.stdout))
        if mode=='storage_cache_write' and os.name=='nt':
            import ctypes
            volume=ctypes.create_unicode_buffer(32768)
            sectors=ctypes.c_ulong();size=ctypes.c_ulong();free=ctypes.c_ulong();total=ctypes.c_ulong()
            api=ctypes.windll.kernel32
            api.GetVolumePathNameW.argtypes=[ctypes.c_wchar_p,ctypes.c_wchar_p,ctypes.c_ulong]
            api.GetDiskFreeSpaceW.argtypes=[ctypes.c_wchar_p]+[ctypes.POINTER(ctypes.c_ulong)]*4
            if not api.GetVolumePathNameW(str(root),volume,len(volume)) or not api.GetDiskFreeSpaceW(volume,
                ctypes.byref(sectors),ctypes.byref(size),ctypes.byref(free),ctypes.byref(total)):
                raise ctypes.WinError()
            measured=re.search(rb'Native geometry sector=(\d+) allocation=(\d+) logical=(\d+)',result.stdout)
            if not measured or tuple(map(int,measured.groups()))!=(size.value,sectors.value*size.value,size.value):
                raise AssertionError(('Geometry differs from actual host volume',result.stdout))
            capacity=re.search(rb'Native capacity bytes=(\d+)',result.stdout)
            if not capacity or int(capacity.group(1))!=total.value*sectors.value*size.value:
                raise AssertionError(('Capacity differs from actual host volume',result.stdout))
    cache=root/'cache/caches/TEST00001_own-cache'
    assert (cache/'own-dir').is_dir() and not (cache/'foreign').exists()
    assert (cache/'own-dir/cache.idx').read_bytes()==b'cache-bytes'
    assert not (cache/'remove-ação').exists()
    assert (root / 'HDD-ação' / 'own').read_bytes() == b'owned'
    assert (root / 'firmware' / 'own').read_bytes() == b'owned'
# Negative control: a filesystem without a backing block device (tmpfs) has no
# logical sector, so geometry must stay blocked instead of inventing one.
shm=Path('/dev/shm')
if sys.platform.startswith('linux') and shm.is_dir() and os.access(shm,os.W_OK) and \
        not Path(f'/sys/dev/block/{os.major(shm.stat().st_dev)}:{os.minor(shm.stat().st_dev)}').exists():
    with tempfile.TemporaryDirectory(prefix='ps3-native-storage-tmpfs-',dir=shm) as temporary:
        root=Path(temporary)
        for name in ('HDD-ação','cache','flash2','flash3','firmware','other'):(root/name).mkdir();(root/name/'own').write_bytes(b'owned')
        env={key:value for key,value in os.environ.items() if not key.startswith('PS3_')}
        env.update(PS3_HDD0_ROOT=str(root/'HDD-ação'),PS3_HDD1_ROOT=str(root/'cache'),PS3_FLASH2_ROOT=str(root/'flash2'),
                   PS3_FLASH3_ROOT=str(root/'flash3'),PS3_DEV_FLASH=str(root/'firmware'),PS3_VFS_ROOT=str(root),PS3_VFS_DISC='none')
        result=subprocess.run([sys.argv[1],'storage_processes',str(root)],env=env,capture_output=True,timeout=15)
        if result.returncode!=86 or b'host logical sector size is unavailable' not in result.stderr:
            raise AssertionError(('tmpfs geometry was not blocked',result.returncode,result.stderr[-2000:]))
