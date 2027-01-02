"""Read-mostly management queries for the launcher: identification, diagnostics and user data.

Everything here works on the user data folder (paths.data_dir) and on original files the
user points at; originals are only read. Saves and trophies are listed from the virtual
console storage the native sessions write (state/dev_hdd0).
"""
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import shutil
import struct
import subprocess
import sys
import time
import zipfile

from ps3native import build_tools
from ps3native.catalog import digest, linked, pup, sfo
from ps3native.dependency import dependency
from ps3native import title

SAVE_LIMIT = 1024 * 1024 * 1024
SAVE_STATE = 1636  # native_savedata.cpp: magic, user, name, CellSaveDataSystemFileParam, SHA-256
SAVE_NAME = r'[A-Z0-9_\-]{1,32}'


def identify(path):
    """Fast identification (PARAM.SFO and the boot SELF only, no full-tree hashing)."""
    path = Path(path)
    record = dict(path=str(path), kind='unknown', status='invalid', reason='', title=None, title_id=None,
                  app_version=None, category=None, firmware_version=None, sha256=None, icon=None, profile=None)
    try:
        if path.is_file():
            with path.open('rb') as stream:
                if stream.read(8) != b'SCEUF\0\0\0':
                    record['reason'] = 'Not a PS3UPDAT.PUP or a PS3 game folder'
                    return record
            info = pup(path)
            record.update(kind='firmware', status='ready', title='PlayStation 3 system software',
                          firmware_version=info['version_text'], sha256=digest(path),
                          reason='Identified by SHA-256 only; the PUP is not decrypted or executed.')
            return record
        game = title.game_root(path)
        metadata, profile = title.match(game)
        icon = game / 'ICON0.PNG'
        record.update(kind='game', path=str(game), title=metadata.get('TITLE'), title_id=metadata.get('TITLE_ID'),
                      app_version=metadata.get('APP_VER'), category=metadata.get('CATEGORY'),
                      icon=str(icon) if icon.is_file() else None)
        if profile:
            record.update(status='ready', profile={k: profile[k] for k in ('id', 'title', 'evidence', 'limitations')})
        else:
            record.update(status='unsupported', reason='No verified preparation profile for this title revision yet.')
    except (OSError, ValueError, KeyError, UnicodeError, struct.error) as error:
        record['reason'] = str(error)
    return record


def _tool(name, environment):
    return shutil.which(name, path=environment.get('PATH'))


def doctor(root, data):
    environment = dict(os.environ)
    tools = root / 'tools'
    if tools.is_dir():
        environment['PATH'] = os.pathsep.join([str(tools / 'cmake/bin'), str(tools), environment.get('PATH', '')])
    if os.name == 'nt':
        from ps3native.llvm import location
        environment['PATH'] = str(location(root) / 'bin') + os.pathsep + environment.get('PATH', '')
    checks = []
    def check(identifier, ok, detail, required=True):
        checks.append(dict(id=identifier, ok=bool(ok), required=required, detail=detail))
    check('python', sys.version_info >= (3, 11), sys.version.split()[0])
    try:
        check('cmake', True, build_tools.cmake(root, prepare=False))
    except (KeyError, OSError, ValueError, subprocess.SubprocessError) as exc:
        check('cmake', False, f'Check the private CMake installation: {exc}')
    ninja = _tool('ninja', environment)
    check('ninja', ninja, ninja or 'Ninja not found')
    compiler = _tool('clang-cl' if os.name == 'nt' else 'clang', environment)
    check('clang', compiler, compiler or ('Pinned clang-cl not found. Repair the application package.'
                                           if os.name == 'nt' else 'clang not found'))
    if os.name == 'nt':
        kits = 'Windows Kits' in environment.get('INCLUDE', '') and 'Windows Kits' in environment.get('LIB', '')
        check('msvc', kits, 'MSVC and Windows SDK environment active' if kits else
              'Run from the launcher, which loads the Visual Studio developer environment')
        d3d12 = Path(os.environ.get('SystemRoot', r'C:\Windows')) / 'System32/d3d12.dll'
        check('d3d12', d3d12.is_file(), str(d3d12) if d3d12.is_file() else 'Direct3D 12 runtime not found')
    else:
        check('host', False, 'Interactive game sessions currently require Windows x64 with Direct3D 12')
    try:
        dependency(root)
        check('ps3recomp', True, json.loads((root / 'deps.lock.json').read_text(encoding='utf-8'))['ps3recomp']['commit'])
    except (OSError, ValueError) as error:
        check('ps3recomp', False, str(error))
    data.mkdir(parents=True, exist_ok=True)
    free = shutil.disk_usage(data).free
    check('disk', free >= 20 * 1024 ** 3, f'{free // 1024 ** 3} GiB free in {data}; a prepared title needs about 5-20 GiB')
    check('architecture', platform.machine().lower() in ('amd64', 'x86_64'), platform.machine(), required=False)
    return dict(checks=checks, ok=all(c['ok'] for c in checks if c['required']))


def state(data):
    return data / 'state'


def users(data):
    home = state(data) / 'dev_hdd0/home'
    result = []
    for account in sorted(home.glob('[0-9]' * 8)) if home.is_dir() else []:
        name = account / 'localusername'
        if account.is_dir() and not linked(account) and name.is_file() and not linked(name) and 0 < name.stat().st_size < 64:
            result.append(dict(id=account.name, name=name.read_bytes().decode('utf-8', 'replace')))
    return result


def create_user(data, name):
    """A local user exactly as the sessions read it (home/<id>/localusername, current-user)."""
    encoded = name.encode('utf-8')
    if not 0 < len(encoded) < 64 or '\0' in name or name != name.strip():
        raise ValueError('A user name needs 1-63 UTF-8 bytes without surrounding spaces')
    taken = {u['id'] for u in users(data)}
    identifier = next(f'{n:08d}' for n in range(1, 100000000) if f'{n:08d}' not in taken)
    account = state(data) / 'dev_hdd0/home' / identifier
    account.mkdir(parents=True, exist_ok=False)
    (account / 'localusername').write_bytes(encoded)
    selection = state(data) / 'current-user'
    if not selection.exists():
        selection.write_bytes(identifier.encode('ascii'))
    return dict(id=identifier, name=name)


def settings(data):
    base = state(data)
    def read(name, allowed):
        path = base / name
        value = path.read_bytes().decode('ascii', 'replace') if path.is_file() and not linked(path) and path.stat().st_size < 16 else None
        return value if value in allowed else None
    return dict(user=read('current-user', {u['id'] for u in users(data)}),
                appliance_profile=read('appliance-profile', {'cex-br-13-6'}),
                pad_rumble=read('pad-rumble', {'on', 'off'}), magnetometer=read('magnetometer', {'on', 'off'}))


def set_setting(data, key, value):
    files = {'pad_rumble': 'pad-rumble', 'magnetometer': 'magnetometer', 'user': 'current-user',
             'appliance_profile': 'appliance-profile'}
    if key not in files:
        raise ValueError('Unknown setting: ' + key)
    if key == 'user' and value not in {u['id'] for u in users(data)}:
        raise ValueError('Unknown local user')
    if key == 'appliance_profile' and value not in ('cex-br-13-6', 'off'):
        raise ValueError('Offline appliance profile must be cex-br-13-6 or off')
    if key not in ('user', 'appliance_profile') and value not in ('on', 'off'):
        raise ValueError(key + ' must be on or off')
    path = state(data) / files[key]
    if linked(path) if path.exists() else False:
        raise ValueError('Setting files cannot be links')
    path.parent.mkdir(parents=True, exist_ok=True)
    pending = path.with_name(path.name + '.pending')
    pending.write_bytes(value.encode('ascii'))
    os.replace(pending, path)
    return settings(data)


def _size(path):
    return sum(p.stat().st_size for p in Path(path).rglob('*') if p.is_file() and not p.is_symlink()) if Path(path).exists() else 0


def _save_state(data, user, directory):
    """Title fields of a native save (dev_hdd0/.native-savedata/<user>/<dir>/state.bin), checked as the runtime does."""
    raw = Path(data).read_bytes() if not isinstance(data, bytes) else data
    if (len(raw) != SAVE_STATE or raw[:8] != b'PS3NSAV1' or raw[8:20] != struct.pack('>III', int(user), 1552, 1) or
            raw[20:52].split(b'\0', 1)[0] != directory.encode('ascii') or hashlib.sha256(raw[:1604]).digest() != raw[1604:]):
        raise ValueError('Not a native save of this user and folder')
    text = lambda at, size: raw[52 + at:52 + at + size].split(b'\0', 1)[0].decode('utf-8', 'replace')
    return dict(title=text(0, 128), subtitle=text(128, 128), detail=text(256, 1024))


def saves(data):
    result = []
    for user in users(data):
        parent = state(data) / 'dev_hdd0/.native-savedata' / user['id']
        for directory in sorted(parent.iterdir()) if parent.is_dir() else []:
            if not directory.is_dir() or linked(directory) or not re.fullmatch(SAVE_NAME, directory.name):
                continue
            try:
                meta = _save_state(directory / 'state.bin', user['id'], directory.name)
            except (OSError, ValueError):
                continue
            result.append(dict(user=user['id'], directory=directory.name, **meta, bytes=_size(directory),
                               modified=int(max(p.stat().st_mtime for p in directory.rglob('*')) * 1000), path=str(directory)))
    return dict(users=users(data), saves=result)


def _save_dir(data, user, directory):
    if not re.fullmatch(r'[0-9]{8}', user) or not re.fullmatch(SAVE_NAME, directory):
        raise ValueError('Invalid user or save directory name')
    return state(data) / 'dev_hdd0/.native-savedata' / user / directory


def export_save(data, user, directory, archive):
    source = _save_dir(data, user, directory)
    if linked(source) or not (source / 'state.bin').is_file():
        raise ValueError('Save not found')
    _save_state(source / 'state.bin', user, directory)
    archive = Path(archive)
    pending = archive.with_name(archive.name + '.pending')
    with zipfile.ZipFile(pending, 'w', zipfile.ZIP_DEFLATED) as output:
        for path in sorted(source.rglob('*')):
            if path.is_symlink():
                raise ValueError('Saves cannot contain links')
            if path.is_file():
                output.write(path, directory + '/' + path.relative_to(source).as_posix())
    os.replace(pending, archive)
    return dict(exported=str(archive), directory=directory)


def import_save(data, user, archive):
    """Restore an exported save; an existing save of that name is kept under save-backups."""
    with zipfile.ZipFile(archive) as files:
        members = [m for m in files.infolist() if not m.is_dir()]
        names = {PurePosixPath(m.filename).parts[0] for m in members}
        if len(names) != 1 or sum(m.file_size for m in members) > SAVE_LIMIT:
            raise ValueError('The archive must hold one save folder of at most 1 GiB')
        directory = names.pop()
        target = _save_dir(data, user, directory)
        for member in members:
            relative = PurePosixPath(member.filename)
            if relative.is_absolute() or '..' in relative.parts or (member.external_attr >> 28) == 0xA:
                raise ValueError('Unsafe save archive member: ' + member.filename)
        if directory + '/state.bin' not in {m.filename for m in members}:
            raise ValueError('The archive does not contain a ps3-native save (state.bin)')
        # The runtime binds a save to its local user; restoring one into another user would be refused at boot.
        _save_state(files.read(directory + '/state.bin'), user, directory)
        staging = target.with_name('.' + directory + '.pending')
        if staging.exists():
            shutil.rmtree(staging)
        for member in members:
            out = staging / PurePosixPath(member.filename).relative_to(directory)
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(files.read(member))
    backup = None
    if target.exists():
        backup = state(data) / 'save-backups' / user / f'{directory}-{time.strftime("%Y%m%d-%H%M%S")}'
        backup.parent.mkdir(parents=True, exist_ok=True)
        os.replace(target, backup)
    os.replace(staging, target)
    return dict(imported=directory, user=user, backup=str(backup) if backup else None)


def trophies(data):
    """Local offline trophy sets written by the native trophy service (never PSN)."""
    sets = []
    root = state(data) / 'dev_hdd0/.native-trophies'
    names = {}
    for profile in title.profiles():
        if profile.get('trophy'):
            names[PurePosixPath(profile['trophy']['package']).parent.name] = profile['title']
    for user_dir in sorted(root.iterdir()) if root.is_dir() else []:
        for directory in sorted(user_dir.iterdir()) if user_dir.is_dir() else []:
            body = directory / 'state.bin'
            if linked(directory) or not body.is_file() or body.stat().st_size > 1024 * 1024:
                continue
            raw = body.read_bytes()
            if raw[:8] not in (b'PS3NTRP1', b'PS3NTRP2') or len(raw) < 64:
                continue
            total = struct.unpack_from('>I', raw, 56)[0]
            if len(raw) < 64 + 8 * total:
                continue
            unlocked = sum(raw[64 + 8 * i:72 + 8 * i] != bytes(8) for i in range(total))
            identity = raw[8:20].decode('ascii', 'replace').rstrip('\0')
            sets.append(dict(user=user_dir.name, np_comm_id=identity, title=names.get(identity, identity),
                             unlocked=unlocked, total=total, path=str(directory)))
    return dict(sets=sets)


AREAS = {'preparations': ['prepared', 'inputs', 'firmware-aot', 'spu', 'spu-inputs', 'builds', 'titles'],
         'logs': ['session'], 'library': ['catalog'], 'console': ['state']}


def storage(data):
    return dict(root=str(data), areas=[dict(id=key, path=str(data), parts=parts, bytes=sum(_size(data / p) for p in parts),
                                            clearable=key in ('preparations', 'logs')) for key, parts in AREAS.items()])


def clear(data, area):
    """Delete only regenerable data (AOT preparations, builds, session logs); never saves or originals."""
    if area not in ('preparations', 'logs'):
        raise ValueError('Only preparations and logs can be cleared')
    data = data.resolve()
    for part in AREAS[area]:
        if not os.path.lexists(data / part):
            continue
        target = (data / part).resolve()
        if target.parent != data or linked(data / part):
            raise ValueError('Refusing to clear an unexpected path: ' + str(target))
        shutil.rmtree(target)
    return storage(data)


def prepared_titles(root, data):
    """Prepared titles; `stale` names why a complete build no longer matches this installed runtime."""
    from ps3native.session import runtime_mismatch
    _, lock = dependency(root)
    result = []
    for path in sorted(title.titles_dir(data).glob('*.json')):
        record = json.loads(path.read_text(encoding='utf-8'))
        build = Path(record['build'])
        receipt = build / 'module/receipt.json'
        complete = receipt.is_file()
        stale = None
        if complete:
            try:
                stale = runtime_mismatch(root, json.loads(receipt.read_text(encoding='utf-8')), lock)
            except (OSError, ValueError, AttributeError, TypeError):
                stale = 'Native receipt is outdated; prepare the module again'
        result.append(dict(original_id=record['original_id'], title_id=record['title_id'], title=record['title'],
                           profile=record['profile'], game=record['game'], prepared_at=record['prepared_at'] * 1000,
                           build=str(build), bytes=_size(build), complete=complete, stale=stale,
                           valid=complete and stale is None))
    return dict(titles=result)
