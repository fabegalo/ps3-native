import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def sfo(fields):
    keys, values, entries = bytearray(), bytearray(), bytearray()
    for name, value in fields.items():
        data = value.encode('utf-8') + b'\0'
        entries += struct.pack('<HHIII', len(keys), 0x204, len(data), len(data), len(values))
        keys += name.encode('ascii') + b'\0'
        values += data
    key_offset = 20 + len(entries)
    return struct.pack('<4s4I', b'\0PSF', 0x101, key_offset, key_offset + len(keys), len(fields)) + entries + keys + values


with tempfile.TemporaryDirectory(prefix='ps3-game-metadata-') as directory:
    root = Path(directory)
    source = root / 'metadata.SFO'
    fields = {'TITLE_ID': 'TEST00001', 'VERSION': '07.91', 'PS3_SYSTEM_VER': '04.3100', 'APP_VER': '02.37'}
    source.write_bytes(sfo(fields))
    before = source.read_bytes()
    env = {key: value for key, value in os.environ.items()
           if key != 'PS3_SYSUTIL_CAPTURE_PATH' and not key.startswith('OWN_GAME_METADATA_')}

    def check(id, expected=None, reload=None, rejected=False):
        options = {**env, 'OWN_GAME_METADATA_SOURCE': str(source), 'OWN_GAME_METADATA_ID': str(id),
                   'OWN_EXPECT_GAME_STRING': expected or ''}
        if reload is not None:
            options['OWN_GAME_METADATA_RELOAD'] = str(reload)
        result = subprocess.run([sys.argv[1], 'sysutil_service', 'game_string_metadata'],
                                capture_output=True, timeout=10, env=options)
        if result.returncode != (86 if rejected else 0):
            raise AssertionError((id, result.returncode, result.stdout[-1000:], result.stderr[-1000:]))
        message = b'GAME string requires valid PARAM.SFO state' if rejected else b'verified shared PARAM.SFO string'
        if message not in result.stderr + result.stdout:
            raise AssertionError((id, result.stdout[-1000:], result.stderr[-1000:]))

    for id, key in ((100, 'TITLE_ID'), (101, 'VERSION'), (105, 'PS3_SYSTEM_VER'), (106, 'APP_VER')):
        check(id, fields[key])
    for name, data in (('missing', sfo({'TITLE_ID': 'TEST00001'})),
                       ('truncated', before[:-1]), ('oversized', sfo({'APP_VER': '2' * 16})),
                       ('empty', sfo({'APP_VER': ''}))):
        alternate = root / (name + '.SFO')
        alternate.write_bytes(data)
        check(106, reload=alternate, rejected=True)
    if source.read_bytes() != before:
        raise AssertionError('Metadata query modified its source')
    for category, boot, bad_node, expected in (
            ('DG', '/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN', False, 0),
            ('HG', '/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN', False, 86),
            ('GP', '/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN', False, 86),
            (None, '/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN', False, 86),
            ('DG', '/dev_hdd0/game/TEST00001/USRDIR/EBOOT.BIN', False, 86),
            ('DG', None, False, 86), ('DG', '/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN', True, 86)):
        source.write_bytes(sfo({**fields, **({'CATEGORY': category} if category else {})}))
        snapshot = source.read_bytes()
        options = {key: value for key, value in env.items() if key not in ('PS3_BOOT_PATH', 'OWN_PATCH_BAD_NODE')}
        options['OWN_GAME_METADATA_SOURCE'] = str(source)
        if boot is not None:
            options['PS3_BOOT_PATH'] = boot
        if bad_node:
            options['OWN_PATCH_BAD_NODE'] = '1'
        result = subprocess.run([sys.argv[1], 'sysutil_service', 'game_patch'], capture_output=True, timeout=10, env=options)
        if result.returncode != expected or source.read_bytes() != snapshot:
            raise AssertionError(('patchCheck', category, boot, result.returncode, result.stderr[-1000:]))
        message = b'Sysutil request requires implementation' if bad_node else b'patch check requires a verified plain-disc launch'
        if expected == 86 and message not in result.stderr:
            raise AssertionError(result.stderr[-1000:])
        if not expected and b'verified plain disc returns NOTPATCH' not in result.stdout:
            raise AssertionError(result.stdout[-1000:])

for mode in ('game_string', 'game_string_unknown', 'game_string_mode', 'game_string_overlap'):
    result = subprocess.run([sys.argv[1], 'sysutil_service', mode], capture_output=True, timeout=10, env=env)
    if result.returncode != (0 if mode == 'game_string' else 86):
        raise AssertionError((mode, result.returncode, result.stderr[-1000:]))
