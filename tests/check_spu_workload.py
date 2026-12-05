import subprocess
import sys

result = subprocess.run([sys.argv[1], 'spu_system_workload', 'victims'], capture_output=True, timeout=10)
assert result.returncode == 0, (result.returncode, result.stdout[-1500:], result.stderr[-2500:])
for mapping in (b'guest=0x20 contexts=0x1', b'guest=0x1 contexts=0x20', b'guest=0x0 contexts=0x0'):
    assert mapping in result.stderr, result.stderr[-2500:]
