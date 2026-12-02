"""Process memory must reject missing ownership and unsupported reset/policy."""
import subprocess
import sys
import os

for mode, message in [('memory_hierarchy_unbound', b'no original parent-container binding'),
                      ('memory_hierarchy_reset', b'child process cannot reset'),
                      ('memory_hierarchy_live_reset', b'reset has live reservations'),
                      ('memory_hierarchy_resource_policy', b'resource-limit privilege policy requires audit'),
                      ('memory_hierarchy_mapped_release', b'release requires verified unmap')]:
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or message not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
result=subprocess.run([sys.argv[1],'memory_hierarchy_foreign_shared'],capture_output=True,timeout=15)
if result.returncode or b'Unimported shared memory IDs rejected before mapping' not in result.stdout:
    raise AssertionError(('unimported shared memory',result.returncode,result.stderr[-2000:]))
result = subprocess.run([sys.argv[1], 'memory_hierarchy'], capture_output=True, timeout=15,
                        env={**os.environ, 'PS3_BOOT_PATH':'/dev_flash/vsh/module/vsh.self'})
if result.returncode != 86 or b'original system boot memory quota is unavailable' not in result.stderr:
    raise AssertionError(('unverified system quota',result.returncode,result.stderr[-2000:]))
profile={**os.environ,'PS3_BOOT_PATH':'/dev_flash/vsh/module/vsh.self',
         'PS3_SM_BOOT_DIAGNOSTIC':'reference','PS3_MEMORY_BOOT_DIAGNOSTIC':'reference'}
result=subprocess.run([sys.argv[1],'memory_hierarchy'],capture_output=True,timeout=15,env=profile)
if result.returncode or b'unverified reference value, diagnostic only' not in result.stderr:
    raise AssertionError(('experimental quota',result.returncode,result.stderr[-2000:]))
for change in [{'PS3_BOOT_PATH':'/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN'},
               {'PS3_SM_BOOT_DIAGNOSTIC':''},{'PS3_MEMORY_BOOT_DIAGNOSTIC':'invalid'}]:
    result=subprocess.run([sys.argv[1],'memory_hierarchy'],capture_output=True,timeout=15,env={**profile,**change})
    if result.returncode!=86 or b'memory diagnostic requires' not in result.stderr:
        raise AssertionError(('invalid memory profile',change,result.returncode,result.stderr[-2000:]))
