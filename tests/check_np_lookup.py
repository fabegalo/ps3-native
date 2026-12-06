import subprocess
import sys

for mode in ('lookup_lifecycle', 'lookup_unknown', 'lookup_attribute', 'lookup_attachment', 'lookup_wrong_bank'):
    result = subprocess.run([sys.argv[1], 'sysutil_service', mode], capture_output=True, timeout=10)
    expected = 0 if mode == 'lookup_lifecycle' else 86
    assert result.returncode == expected, (mode, result.returncode, result.stderr[-2000:])
    if expected:
        assert b'Sysutil request requires implementation' in result.stderr, result.stderr[-2000:]
    else:
        assert b'NPLU offline service lifecycle' in result.stdout, result.stdout[-1000:]
