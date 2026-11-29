import os
import subprocess
import sys

exe, elf = sys.argv[1:]
result = subprocess.run([exe, elf, 'crt'], capture_output=True, timeout=15,
                        env={**os.environ, 'CELLMARK_HOLD': '1', 'YDKJ_NOEXIT': '1'})
if result.returncode != 17 or b'CRT fixture:' not in result.stdout or b'sys_process_exit(code=17)' not in result.stdout:
    raise AssertionError(('process CRT entry/exit', result.returncode, result.stdout[-2000:], result.stderr[-2000:]))
for mode, message in (('crt_return', b'process CRT returned'), ('crt_game_return', b'process CRT returned'),
                      ('crt_descriptor', b'process CRT descriptor changed'),
                      ('crt_export_early', b'export called before module start'),
                      *[(name, b'process CRT handoff') for name in ('crt_repeat', 'crt_thread', 'crt_toc', 'crt_tls', 'crt_stack')]):
    result = subprocess.run([exe, elf, mode], capture_output=True, timeout=15)
    if result.returncode != 86 or message not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stdout[-2000:], result.stderr[-2000:]))
