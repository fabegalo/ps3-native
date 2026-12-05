import os
from pathlib import Path
import subprocess
import sys
import tempfile

modes = ['cache_clear', 'cache_clear_unmounted', 'cache_clear_wrong_bank', 'cache_clear_node',
         'cache_clear_payload', 'cache_clear_foreign', 'cache_clear_link']
if os.name == 'nt':
    modes.append('cache_clear_open')
for mode in modes:
    with tempfile.TemporaryDirectory(prefix='ps3-cache-clear-') as directory:
        root = Path(directory)
        (root / 'outside').write_bytes(b'outside-cache')
        other = root / 'unrelated'
        other.mkdir(parents=True)
        (other / 'keep').write_bytes(b'other-cache')
        env = {key: value for key, value in os.environ.items() if key != 'PS3_SYSUTIL_CAPTURE_PATH'}
        env['PS3_HDD1_ROOT'] = str(root)
        result = subprocess.run([sys.argv[1], 'sysutil_service', mode], capture_output=True, timeout=10, env=env)
        if result.returncode != (0 if mode == 'cache_clear' else 86):
            raise AssertionError((mode, result.returncode, result.stdout[-1000:], result.stderr[-1500:]))
        selected = root / 'caches/TEST00001_own-cache'
        if mode == 'cache_clear':
            if not selected.is_dir() or list(selected.iterdir()) or b'actual clear' not in result.stdout:
                raise AssertionError((mode, result.stdout))
        elif mode != 'cache_clear_unmounted':
            if (selected / 'first').read_bytes() != b'cache-one' or (selected / 'nested/second').read_bytes() != b'cache-two':
                raise AssertionError((mode, 'Rejected clear changed cache contents'))
        if (root / 'outside').read_bytes() != b'outside-cache' or (other / 'keep').read_bytes() != b'other-cache':
            raise AssertionError((mode, 'Clear changed a different backing'))
