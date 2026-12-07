import subprocess
import sys

for mode in ('bad_opd', 'bad_code', 'unsupported', 'cross_process', 'oom',
             'overlap', 'release_unknown', 'retired', 'no_reservation', 'not_empty'):
    result = subprocess.run([sys.argv[1], 'sysutil_resources', mode],
                            capture_output=True, timeout=10)
    assert result.returncode == 86 and b'[native-blocked] Sysutil resources:' in result.stderr, (
        mode, result.returncode, result.stdout[-500:], result.stderr[-1000:])
print('Ten resource negative controls reject unknown operations, invalid targets, stale ownership, live allocations and insufficient real quota')
