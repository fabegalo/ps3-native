import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from ps3native.catalog import sfo

for mode in ('game_create', 'game_create_size', 'game_create_offset', 'game_create_mode',
             'game_create_duplicate', 'game_create_reserved', 'game_create_wrong_bank', 'game_create_identity',
             'mode', 'owner', 'sfo', 'escape', 'set_mode', 'set_id', 'set_length', 'set_duplicate'):
    with tempfile.TemporaryDirectory(prefix='ps3-game-create-') as directory:
        root = Path(directory)
        env = {key: value for key, value in os.environ.items() if key != 'PS3_SYSUTIL_CAPTURE_PATH'}
        env.update(PS3_HDD0_ROOT=str(root), PS3_NATIVE_CONTENT_ID=hashlib.sha256(b'own-install-fixture').hexdigest())
        probe = mode in ('mode', 'owner', 'sfo', 'escape') or mode.startswith('set_')
        if probe:
            env['OWN_INSTALL_PROBE'] = mode
        result = subprocess.run([sys.argv[1], 'sysutil_service', 'game_create' if probe else mode], capture_output=True, timeout=10, env=env)
        if result.returncode != (0 if mode == 'game_create' else 86):
            raise AssertionError((mode, result.returncode, result.stdout[-1000:], result.stderr[-1000:]))
        if mode == 'game_create':
            target = root / 'game/TEST00001-DATA'
            fields = sfo(target / 'PARAM.SFO')
            if not (target / 'USRDIR').is_dir() or fields != {
                    'CATEGORY': 'GD', 'TITLE': 'Own game data', 'TITLE_ID': 'TEST00001', 'VERSION': '07.91', 'TITLE_02': 'Titre français'}:
                raise AssertionError(fields)
            if b'actual shared installation' not in result.stdout:
                raise AssertionError(result.stdout[-1000:])
            if (target / 'ICON0.PNG').read_bytes() != b'icon':
                raise AssertionError('LV2 write did not reach the shared transaction')
        elif probe:
            reasons = {'mode': b'unreviewed installation open mode', 'owner': b'installation belongs to a different process',
                       'sfo': b'installation SFO is owned by the metadata transaction', 'escape': b'unsupported or escaping filesystem path'}
            reason = b'Sysutil request requires implementation' if mode.startswith('set_') else reasons[mode]
            if reason not in result.stderr or (root / 'game').exists():
                raise AssertionError((mode, result.stderr[-1000:]))
            forbidden = ('PARAM.SFO', 'outside') if mode.startswith('set_') else ('ICON0.PNG', 'PARAM.SFO', 'outside')
            if any(path.name in forbidden for path in root.rglob('*')):
                raise AssertionError((mode, 'Rejected open modified transaction data'))
        elif (root / '.native-install').exists() or (root / 'game').exists():
            raise AssertionError((mode, 'Malformed request modified storage'))
