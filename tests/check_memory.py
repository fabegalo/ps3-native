"""Process memory must reject missing ownership and unsupported reset/policy."""
import subprocess
import sys
import os

for mode, message in [('memory_hierarchy_unbound', b'no original parent-container binding'),
                      ('memory_hierarchy_reset', b'child process cannot reset'),
                      ('memory_hierarchy_live_reset', b'reset has live reservations'),
                      ('memory_hierarchy_resource_policy', b'resource-limit privilege policy requires audit'),
                      ('memory_hierarchy_foreign_shared', b'cross-process shared-memory mapping requires verified references'),
                      ('memory_hierarchy_mapped_release', b'release requires verified unmap')]:
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or message not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[1], 'memory_hierarchy'], capture_output=True, timeout=15,
                        env={**os.environ, 'PS3_BOOT_PATH':'/dev_flash/vsh/module/vsh.self'})
if result.returncode != 86 or b'original system boot memory quota is unavailable' not in result.stderr:
    raise AssertionError(('unverified system quota',result.returncode,result.stderr[-2000:]))
