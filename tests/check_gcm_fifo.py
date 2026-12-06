"""FIFO fetches preserve atomic writes and pending commands across guest waits."""
import os
import subprocess
import sys

for slow in (False, True):
    env = dict(os.environ)
    env.pop('GCM_METHOD_HIST', None)
    if slow:
        env['GCM_METHOD_HIST'] = '1'
    for mode in ('rsx_context_snapshot', 'rsx_context_snapshot_vp', 'rsx_context_acquire_resume', 'rsx_context_acquire_replace', 'rsx_context_prefetch', 'rsx_context_prefetch_remap', 'rsx_context_park', 'rsx_context_park_cycle', 'rsx_context_park_badbranch', 'rsx_context_fifo_pending'):
        result = subprocess.run([sys.argv[1], mode], env=env, capture_output=True, timeout=30)
        reason = (b'FIFO recovery would discard original commands' if mode.endswith('badbranch') else
                  b'RSX context change would discard uncompleted commands' if mode.endswith('fifo_pending') else None)
        expected = 86 if reason else 0
        if result.returncode != expected or (reason and reason not in result.stderr):
            raise AssertionError((slow, mode, result.returncode, result.stderr[-2000:]))
print('Twenty fast/slow FIFO snapshot, shader upload, pending acquire, prefetch, remap, branch and reset controls passed')
