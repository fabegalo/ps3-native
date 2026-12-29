"""FIFO fetches preserve atomic writes and pending commands across guest waits."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

for slow in (False, True):
    env = dict(os.environ)
    env.pop('GCM_METHOD_HIST', None)
    if slow:
        env['GCM_METHOD_HIST'] = '1'
    for mode in ('rsx_context_snapshot', 'rsx_context_snapshot_vp', 'rsx_context_acquire_resume', 'rsx_context_acquire_replace', 'rsx_context_acquire_primitive', 'rsx_context_prefetch', 'rsx_context_read_ahead', 'rsx_context_prefetch_remap', 'rsx_context_park', 'rsx_context_park_cycle', 'rsx_context_park_badbranch', 'rsx_context_fifo_pending'):
        result = subprocess.run([sys.argv[1], mode], env=env, capture_output=True, timeout=30)
        reason = (b'FIFO recovery would discard original commands' if mode.endswith('badbranch') else
                  b'RSX context change would discard uncompleted commands' if mode.endswith('fifo_pending') else None)
        expected = 86 if reason else 0
        if result.returncode != expected or (reason and reason not in result.stderr):
            raise AssertionError((slow, mode, result.returncode, result.stderr[-2000:]))
    # Production pumps contexts directly. Both paths must emit one drain
    # per pass, ending twice on ACQUIRE and once on successful completion.
    with tempfile.TemporaryDirectory() as folder:
        for mode in ('rsx_context_acquire_resume', 'rsx_context_acquire_host'):
            trace = Path(folder) / (mode + '.txt')
            traced = dict(env, PS3_FTRACE=f'0:30:{trace}', PS3_FTRACE_MIN_US='0', PS3_FTRACE_CAP='2000')
            subprocess.run([sys.argv[1], mode], env=traced, capture_output=True, timeout=30, check=True)
            header, *events = trace.read_text().splitlines()
            drains = [line.split()[2] for line in events if line.startswith('7 ')]
            waits = [line.split()[2:4] for line in events if line.startswith('5 ')]
            if 'dropped=0' not in header or drains != ['1', '1', '0'] or waits != [['50', '1'], ['50', '2']]:
                raise AssertionError((slow, mode, header, drains, waits))
print('Fast/slow FIFO snapshots, uploads, acquires, prefetch, remap, branch, reset and host timing passed')
