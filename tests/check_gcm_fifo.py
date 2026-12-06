"""FIFO fetches preserve atomic writes and pending commands across guest waits."""
import os
import subprocess
import sys

for slow in (False, True):
    env = dict(os.environ)
    env.pop('GCM_METHOD_HIST', None)
    if slow:
        env['GCM_METHOD_HIST'] = '1'
    for mode in ('rsx_context_snapshot', 'rsx_context_snapshot_vp', 'rsx_context_acquire_resume', 'rsx_context_acquire_replace', 'rsx_context_park', 'rsx_context_park_cycle', 'rsx_context_park_badbranch'):
        result = subprocess.run([sys.argv[1], mode], env=env, capture_output=True, timeout=30)
        expected = 86 if mode.endswith('badbranch') else 0
        if result.returncode != expected or (expected == 86 and
                b'FIFO recovery would discard original commands' not in result.stderr):
            raise AssertionError((slow, mode, result.returncode, result.stderr[-2000:]))
print('Fourteen fast/slow FIFO snapshot, shader upload, pending acquire, parking, cycle and invalid-branch controls passed')
