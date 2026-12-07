import os
from pathlib import Path
import subprocess
import sys
import tempfile

for suffix, expected in (('_recreate3', 0), ('_bad', 86), ('_recreate3_indicator', 86), ('_recreate3_indicator_default', 86)):
    with tempfile.TemporaryDirectory(prefix='ps3-save-recreate-') as temporary:
        root = Path(temporary)
        (root / 'home/00000001').mkdir(parents=True)
        env = {key: value for key, value in os.environ.items() if key != 'PS3_SYSUTIL_CAPTURE_PATH'}
        env.update(PS3_HDD0_ROOT=str(root), PS3_CURRENT_USER_ID='00000001')
        result = subprocess.run([sys.argv[1], 'sysutil_service', 'save_owner_stat_open' + suffix],
                                env=env, capture_output=True, timeout=10)
        assert result.returncode == expected, (suffix, result.returncode, result.stderr[-1800:])
        pending = root / '.native-savedata/00000001/.pending-OWN00002'
        if not expected:
            state = (pending / 'state.bin').read_bytes()
            assert len(state) == 1636 and state[:8] == b'PS3NSAV1'
            assert int.from_bytes(state[8:12], 'big') == 1 and state[52:61] == b'Own Save\0'
        else:
            reason = b'original UI service is not prepared' if '_indicator' in suffix else b'Sysutil request requires implementation'
            assert reason in result.stderr and not pending.exists(), (suffix, result.stderr[-1800:])
        assert not (root / '.native-savedata/00000001/OWN00002').exists()
print('SAVE recreate3: real new-save staging, invalid mode rejection and original indicator required before any write')
