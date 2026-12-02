"""Unported guest-process services must stop before touching root state."""
import subprocess
import sys

for mode, boundary in [('hle', b'isolated process HLE'), ('lv2', b'isolated process LV2/SPU/RSX'),
                       ('prx', b'PRX export called before original library linkage')]:
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=10)
    if result.returncode != 86 or boundary not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-1000:]))
result=subprocess.run([sys.argv[1],'entry',sys.argv[2],'crt_bad_tls'],capture_output=True,timeout=10)
if result.returncode!=86 or b'invalid or repeated process CRT handoff' not in result.stderr:
    raise AssertionError(('isolated CRT TLS handoff',result.returncode,result.stderr[-2000:]))
print('Unported isolated-process services and unstarted PRX exports rejected')
