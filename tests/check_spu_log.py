import subprocess
import sys

for mode in ('enable', 'initial', 'reenable'):
    result = subprocess.run([sys.argv[1], 'spu_group_log', mode], capture_output=True, timeout=5)
    if result.returncode != 86 or b'enabled SPU group logging requires the original scheduler trace producer' not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-1000:]))
