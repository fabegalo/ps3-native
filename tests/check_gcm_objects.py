import os
import subprocess
import sys

for slow in (False, True):
    env = {key: value for key, value in os.environ.items()
           if key not in ('GCM_SUBCH1_2D', 'GCM_METHOD_HIST')}
    if slow:
        env['GCM_METHOD_HIST'] = '1'
    for suffix, expected in (('', 0), ('_unbound', 0), ('_launch', 86), ('_rebind', 86)):
        result = subprocess.run([sys.argv[1], 'rsx_context_m2mf' + suffix],
                                env=env, capture_output=True, timeout=10)
        if result.returncode != expected or (expected == 86 and
                b'NV0039 operation needs verified transfer semantics' not in result.stderr):
            raise AssertionError((slow, suffix, result.returncode, result.stderr[-2000:]))
print('Eight fast/slow FIFO object-routing and unsupported-operation controls passed')
