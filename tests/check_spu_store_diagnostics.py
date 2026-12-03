import os
import subprocess
import sys

result = subprocess.run([sys.argv[1], 'store_diagnostics'], capture_output=True, timeout=10,
                        env={**os.environ, 'SPU_WWS_PROBE': '1'})
assert result.returncode == 0, (result.returncode, result.stderr[-2000:])
assert b'codeLS=0x12340' in result.stderr, result.stderr[-2000:]

result = subprocess.run([sys.argv[1], 'ls_loads'], capture_output=True, timeout=10,
                        env={**os.environ, 'SPU_LS_LOWREAD': '1'})
assert result.returncode == 0, (result.returncode, result.stderr[-2000:])
assert b'img=1 read LS 0x000' in result.stderr, result.stderr[-2000:]
