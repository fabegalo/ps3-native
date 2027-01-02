"""Bounded native diagnostic sessions, bound to exact local inputs and binary."""
import json
import os
from pathlib import Path
import subprocess
import sys
import threading
import time
import re
import struct

from ps3native import build_tools
from ps3native.catalog import digest, inventory, linked, verify_prepared_artifacts
from ps3native.dependency import dependency
from ps3native.boot_subset import pointer_table_seeds, select_boot
from ps3native.preparation import spu_artifacts
from ps3native.firmware import firmware_artifacts
from ps3native.paths import data_dir


def _user_environment(state):
    selection = state / 'current-user'
    if not selection.exists() and not selection.is_symlink():
        return {}
    if selection.is_symlink() or not selection.is_file() or selection.stat().st_size != 8:
        raise ValueError('Current user selection must be an eight-digit local ID')
    with selection.open('rb') as stream: user = stream.read(9)
    if len(user) != 8 or not all(48 <= c <= 57 for c in user) or int(user) == 0:
        raise ValueError('Current user selection must be a nonzero eight-digit local ID')
    home = state / 'dev_hdd0' / 'home'
    account = home / user.decode('ascii')
    profile = account / 'localusername'
    if (any(p.is_symlink() for p in (state / 'dev_hdd0', home, account, profile)) or
            not profile.resolve().is_relative_to((state / 'dev_hdd0').resolve())):
        raise ValueError('Local user profile cannot traverse links')
    if not profile.is_file() or not 0 < profile.stat().st_size < 64:
        raise ValueError('Selected local user needs a bounded persisted name')
    with profile.open('rb') as stream: name = stream.read(64)
    if not 0 < len(name) < 64 or b'\0' in name:
        raise ValueError('Invalid local user name')
    name.decode('utf-8')
    return {'PS3_CURRENT_USER_ID': user.decode('ascii')}


def _input_environment(state):
    result = {}
    for name, variable in (('pad-rumble', 'PS3_PAD_RUMBLE'), ('magnetometer', 'PS3_MAGNETOMETER')):
        preference = state / name
        if not preference.exists() and not preference.is_symlink():
            continue
        if preference.is_symlink() or not preference.is_file() or preference.stat().st_size not in (2, 3):
            raise ValueError(f'{name} preference must be on or off')
        with preference.open('rb') as stream: value = stream.read(4)
        if value not in (b'on', b'off'):
            raise ValueError(f'{name} preference must be on or off')
        result[variable] = value.decode('ascii')
    return result


def _boot_path(value):
    if value is not None and (not isinstance(value, str) or not value.startswith('/') or
            len(value.encode('utf-8')) > 1023 or any(c in value for c in ('\0', '\\', ':')) or
            '..' in value.split('/')):
        raise ValueError('Invalid guest boot path')
    return value


def _spawn_attributes(value):
    if value is not None and (not isinstance(value, dict) or set(value) != {'priority', 'flags'} or
            type(value['priority']) is not int or not 0 <= value['priority'] <= 3071 or
            type(value['flags']) is not int or value['flags'] not in range(0, 0x80, 0x10)):
        raise ValueError('Invalid guest spawn attributes')
    return value


def _self_metadata(source, elf):
    """Read original process attributes; structural pairing is not signature verification."""
    with source.open('rb') as stream:
        header = stream.read(112)
        if len(header) != 112 or header[:8] != b'SCE\0\0\0\0\2' or header[10:12] != b'\0\1':
            raise ValueError('Invalid original SELF header')
        limit = struct.unpack_from('>Q', header, 16)[0]
        eh, ph = struct.unpack_from('>QQ', header, 48)
        control, size = struct.unpack_from('>QQ', header, 88)
        if not 112 <= limit <= min(source.stat().st_size, 1024 * 1024):
            raise ValueError('Invalid original SELF header bounds')
        stream.seek(0); data = stream.read(limit)
    def part(offset, length):
        if offset < 112 or offset > limit or length > limit - offset:
            raise ValueError('Invalid original SELF header range')
        return data[offset:offset + length]
    with elf.open('rb') as stream:
        executable = stream.read(64)
        if len(executable) != 64 or executable[:6] != b'\x7fELF\2\2' or part(eh, 64) != executable:
            raise ValueError('Original SELF and ELF headers differ')
        entry_size, count = struct.unpack_from('>HH', executable, 54)
        if entry_size != 56 or not 0 < count <= 128:
            raise ValueError('Invalid original ELF program headers')
        if eh + 64 > ph or ph + count * entry_size > control:
            raise ValueError('Overlapping original SELF headers')
        stream.seek(struct.unpack_from('>Q', executable, 32)[0])
        if part(ph, count * entry_size) != stream.read(count * entry_size):
            raise ValueError('Original SELF and ELF program headers differ')
    records = part(control, size)
    flags = None
    while records:
        if len(records) < 16:
            raise ValueError('Truncated original SELF control header')
        kind, length, following = struct.unpack_from('>IIQ', records)
        if length < 16 or length % 16 or length > len(records) or following != int(length < len(records)):
            raise ValueError('Invalid original SELF control record')
        if kind == 1:
            if length != 48 or flags is not None:
                raise ValueError('Invalid original SELF process control flags')
            flags = records[16:48].hex()
        records = records[length:]
    if flags is None:
        raise ValueError('Original SELF process control flags are missing')
    appinfo = struct.unpack_from('>Q', header, 40)[0]
    identity = part(appinfo, 32)
    if appinfo + 32 > eh:
        raise ValueError('Overlapping original SELF program identity')
    return {'control': flags, 'authority_id': identity[:8].hex()}


def _self_control(source, elf):
    return _self_metadata(source, elf)['control']


def _dev_flash(source):
    if not Path(source).is_dir():
        raise ValueError('dev_flash backing must be a directory')
    content = inventory(source)
    return {'root': content['source'], 'id': content['id']}


def bind(root, original, elf, generation, build, *, boot_path=None, spawn_attributes=None, self_path=None, dev_flash=None):
    boot_path = _boot_path(boot_path)
    spawn_attributes = _spawn_attributes(spawn_attributes)
    self_input = None
    if self_path is not None:
        self_path = Path(self_path).resolve()
        self_input = {'path': str(self_path), 'sha256': digest(self_path), **_self_metadata(self_path, elf)}
        if boot_path is None and original.get('metadata', {}).get('PARAM.SFO', {}).get('CATEGORY') == 'DG':
            source = Path(original['source']).resolve()
            if (source.is_dir() and not self_path.is_relative_to(source)) or (source.is_file() and self_path != source):
                raise ValueError('Original SELF is outside cataloged disc; provide an explicit guest boot path')
            vfs = source.parent if source.name == 'PS3_GAME' or source.is_file() else source
            boot_path = _boot_path('/dev_bdvd/' + self_path.relative_to(vfs).as_posix())
    _, lock = dependency(root)
    exe = build / ('ps3-native-module.exe' if os.name == 'nt' else 'ps3-native-module')
    if not exe.is_file():
        raise ValueError('Native module is not built')
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8')
    configured = re.search(r'^PS3_NATIVE_RECOMP_DIR:PATH=(.*)$', cache, re.M)
    if not configured or Path(configured[1]).resolve() != generation.resolve():
        raise ValueError('Build is configured for a different AOT generation')
    spu = re.search(r'^PS3_NATIVE_SPU_DIR:PATH=(.+)$', cache, re.M)
    spu_files = spu_artifacts(root, Path(spu[1]), elf) if spu else {}
    firmware = re.search(r'^PS3_NATIVE_FIRMWARE_DIR:PATH=(.+)$', cache, re.M)
    firmware_files = firmware_artifacts(root, Path(firmware[1])) if firmware else {}
    extra_firmware = re.search(r'^PS3_NATIVE_EXTRA_FIRMWARE_DIRS:STRING=(.+)$', cache, re.M)
    if extra_firmware:
        for directory in extra_firmware[1].split(';'):
            firmware_files.update(firmware_artifacts(root, Path(directory)))
    audio_service = re.search(r'^PS3_NATIVE_RESOLVED_AUDIO_SERVICE_DIR:INTERNAL=(.+)$', cache, re.M)
    if 'PS3_NATIVE_RESOLVED_AUDIO_SERVICE_DIR:INTERNAL=' not in cache:
        audio_service = re.search(r'^PS3_NATIVE_AUDIO_SERVICE_DIR:PATH=(.+)$', cache, re.M)
    if audio_service:
        firmware_files.update(firmware_artifacts(root, Path(audio_service[1])))
    ui_service = re.search(r'^PS3_NATIVE_UI_SERVICE_AOT:PATH=(.+)$', cache, re.M)
    if ui_service:
        from ps3native.ui_service import artifacts
        ui_files=artifacts(root, build / 'module/ui_boot')
        firmware_files.update(ui_files)
        ui_self=re.search(r'^PS3_NATIVE_UI_SERVICE_SELF:FILEPATH=(.+)$',cache,re.M)
        source=Path(ui_self[1]).resolve() if ui_self else None
        if (source is None or source.parts[-4:]!=('dev_flash','vsh','module','vsh.self') or
                str(source) not in ui_files):
            raise ValueError('Original UI resources require its verified canonical VSH SELF')
        resource_root=source.parents[2]
        if dev_flash is not None and Path(dev_flash).resolve()!=resource_root:
            raise ValueError('Original UI resource root differs from its verified firmware')
        dev_flash=resource_root
    trophy_reference = re.search(r'^PS3_NATIVE_TROPHY_SERVICE_PRX:FILEPATH=(.+)$', cache, re.M)
    if trophy_reference:
        from ps3native.trophy_reference import reference
        reference(trophy_reference[1])
        firmware_files[str(Path(trophy_reference[1]).resolve())] = digest(Path(trophy_reference[1]))
    trophy_package = re.search(r'^PS3_NATIVE_TROPHY_PACKAGE:FILEPATH=(.+)$', cache, re.M)
    if trophy_package:
        from ps3native.trophy_package import package
        if not trophy_reference:
            raise ValueError('Trophy package requires an audited firmware reference')
        verified = package(trophy_package[1], trophy_reference[1])
        firmware_files[str(Path(trophy_package[1]).resolve())] = verified['sha256']
    receipt = {'schema': 2, 'diagnostic_only': True, 'original_id': original['id'],
               'original_source': original['source'], 'elf': str(elf.resolve()), 'elf_sha256': digest(elf),
               'binary': str(exe.resolve()), 'binary_sha256': digest(exe), 'boot_path': boot_path,
               'spawn_attributes': spawn_attributes,
               'self_input': self_input,
               'dev_flash': _dev_flash(dev_flash) if dev_flash is not None else None,
               'upstream': lock, 'cmake_cache_sha256': digest(build / 'CMakeCache.txt'),
               'generation': {**{str(p.resolve()): digest(p) for p in generation.glob('ppu_recomp*.*')}, **spu_files, **firmware_files},
               'guard_sha256': digest(root / 'src/native_guard.cpp'),
               'own_sources': {str(p): digest(root / p) for p in
                               ('src/module_hooks.cpp', 'src/native_stop.cpp', 'src/native_storage.cpp', 'src/native_storage.h', 'src/native_fat.cpp', 'src/native_fat.h', 'src/native_system_manager.cpp', 'src/native_system_manager.h', 'src/native_usb.cpp', 'src/native_usb.h', 'src/native_avmanager.cpp', 'src/native_avmanager.h', 'src/native_net.cpp', 'src/native_net.h', 'src/native_scheduler.cpp', 'src/native_scheduler.h', 'src/native_rsxaudio.cpp', 'src/native_rsxaudio.h', 'src/native_sysutil.cpp', 'src/native_sysutil.h', 'src/native_resources.cpp', 'src/native_resources.h', 'src/native_trophy.cpp', 'src/native_trophy.h', 'src/ps3native/trophy_reference.py', 'src/ps3native/trophy_package.py', 'src/native_config.cpp', 'src/native_input.cpp', 'src/native_gpu_memory.cpp', 'src/native_lle.cpp', 'src/native_lle.h', 'src/native_elf_provider.h', 'src/native_service.cpp', 'src/native_service.h', 'src/native_ui.cpp', 'src/native_ui.h', 'src/ps3native/ui_service.py', 'src/ps3native/audio_service.py', 'src/ps3native/native_symbols.py', 'src/ps3native/firmware.py', 'src/ps3native/prx_identity.py', 'src/ps3native/session.py', 'cmake/NativeModule.cmake', 'cmake/WindowsCompiler.cmake', 'CMakeLists.txt', 'src/msvc_arm64_intrinsics.h', 'src/ps3native/codegen.py')}}
    if re.search(r'^PS3_NATIVE_JOB_REPLAY:BOOL=(?:ON|TRUE|YES|1)$', cache, re.M | re.I):
        receipt['own_sources']['src/native_spu_replay.inc'] = digest(root / 'src/native_spu_replay.inc')
    target = build / 'module/receipt.json'
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_suffix('.pending')
    temporary.write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    os.replace(temporary, target)
    return receipt


def runtime_mismatch(root, receipt, lock):
    """Why a bound module no longer matches the installed runtime, or None.

    Reads only the receipt and the project's own small sources, so the launcher can ask it
    for every prepared title; run() still verifies every artifact before starting.
    """
    if receipt.get('schema') != 2:
        return 'Native receipt is outdated; prepare the module again'
    if receipt.get('upstream') != lock:
        return 'Prepared with another runtime revision; prepare the module again'
    sources = {str(root / 'src/native_guard.cpp'): receipt.get('guard_sha256'),
               **{str(root / p): expected for p, expected in receipt.get('own_sources', {}).items()}}
    for path, expected in sources.items():
        if not Path(path).is_file() or digest(Path(path)) != expected:
            return 'Prepared with another runtime revision; prepare the module again'
    return None


def _drain(stream, log):
    for block in iter(lambda: stream.read1(65536), b''):
        if log.tell() + len(block) > 1024 * 1024:
            log.seek(0)
            log.truncate()
        log.write(block)
        log.flush()


def run(root, original, build, seconds=20, *, enter_button=None, experimental_sm_boot=False, experimental_memory_boot=False, experimental_product_mode=False, experimental_pause_threads=False, virtual_storage=False, usb_devices='none', bluetooth_devices='none', product_mode=None, appliance_profile=None, virtual_flash=False, interactive=False, vsync=True, audio_buffer_ms=None):
    # Host presentation only: guest-visible state, timing and output stay unchanged.
    if type(interactive) is not bool or type(vsync) is not bool or (audio_buffer_ms is not None and
            (type(audio_buffer_ms) is not int or not 10 <= audio_buffer_ms <= 500)):
        raise ValueError('Interactive, VSync and a 10-500 ms audio buffer must be explicit')
    # The original VSH is the one diagnostic boot a player can keep open, always on its separate state.
    vsh = experimental_sm_boot is True and experimental_memory_boot is True and virtual_storage is True
    if interactive and (experimental_sm_boot or virtual_storage) and (
            not vsh or experimental_pause_threads or experimental_product_mode):
        raise ValueError('Interactive sessions use the normal virtual console state, except the complete VSH boot')
    if type(virtual_flash) is not bool or (virtual_flash and virtual_storage):
        raise ValueError('Virtual flash must be explicit and cannot be combined with separate virtual storage')
    if product_mode is not None and product_mode != 'factory-inactive':
        raise ValueError('Virtual product mode must be explicitly factory-inactive')
    if appliance_profile is not None and appliance_profile != 'cex-br-13-6':
        raise ValueError('Virtual appliance profile must be explicitly cex-br-13-6')
    if product_mode is not None and experimental_product_mode:
        raise ValueError('Virtual and experimental product modes cannot be combined')
    if type(virtual_storage) is not bool:
        raise ValueError('Virtual storage must be an explicit boolean')
    if usb_devices != 'none':
        raise ValueError('USB forwarding is not implemented; supported device routing is none')
    if bluetooth_devices != 'none':
        raise ValueError('Bluetooth forwarding is not implemented; supported device routing is none')
    if type(experimental_pause_threads) is not bool or (experimental_pause_threads and
            (not experimental_sm_boot or not 0 < seconds <= 20)):
        raise ValueError('Experimental thread pause requires explicit System Manager diagnostics and at most 20 seconds')
    if type(experimental_product_mode) is not bool or (experimental_product_mode and
            (not experimental_sm_boot or not 0 < seconds <= 20)):
        raise ValueError('Experimental product mode requires explicit System Manager diagnostics and at most 20 seconds')
    # The original VSH needs longer than the probe sessions to finish its media database and plugins.
    if type(experimental_memory_boot) is not bool or (experimental_memory_boot and
            (not experimental_sm_boot or not 0 < seconds <= 600)):
        raise ValueError('Experimental memory boot requires explicit System Manager diagnostics and at most 600 seconds')
    if type(experimental_sm_boot) is not bool:
        raise ValueError('Experimental System Manager boot must be an explicit boolean')
    if enter_button is not None and enter_button not in ('cross', 'circle'):
        raise ValueError('Enter button must be cross or circle')
    _, lock = dependency(root)
    receipt = json.loads((build / 'module/receipt.json').read_text(encoding='utf-8'))
    if receipt.get('schema') == 2 and receipt['original_id'] != original['id']:
        raise ValueError('Native session does not match this input revision/runtime')
    mismatch = runtime_mismatch(root, receipt, lock)
    if mismatch:
        raise ValueError(mismatch)
    checks = {receipt['elf']: receipt['elf_sha256'], receipt['binary']: receipt['binary_sha256'],
              str(build / 'CMakeCache.txt'): receipt['cmake_cache_sha256'],
              str(root / 'src/native_guard.cpp'): receipt['guard_sha256'], **receipt['generation'],
              **{str(root / p): expected for p, expected in receipt['own_sources'].items()}}
    verify_prepared_artifacts(checks)
    self_input = receipt.get('self_input')
    if self_input is not None and (digest(Path(self_input['path'])) != self_input['sha256'] or
            _self_metadata(Path(self_input['path']), Path(receipt['elf'])) !=
            {key: self_input.get(key) for key in ('control', 'authority_id')}):
        raise ValueError('Original SELF process attributes changed')
    boot_path = _boot_path(receipt.get('boot_path'))
    flash = receipt.get('dev_flash')
    if flash is not None and _dev_flash(flash['root']) != flash:
        raise ValueError('Bound dev_flash contents changed; bind the session again')
    if experimental_sm_boot and boot_path != '/dev_flash/vsh/module/vsh.self':
        raise ValueError('Experimental System Manager boot is restricted to the bound VSH boot path')
    data = data_dir(root)
    state = data / ('state-thread-pause-diagnostic' if experimental_pause_threads else
                    'state-product-mode-diagnostic' if experimental_product_mode else
                    'state-memory-diagnostic' if experimental_memory_boot else
                    'state-sm-diagnostic' if experimental_sm_boot else 'state')
    if virtual_storage:
        state = data / ('state-virtual-storage-diagnostic' if experimental_sm_boot else 'state-virtual-storage')
    if virtual_flash:
        for name in ('dev_flash2', 'dev_flash3'):
            directory = state / name
            try:
                alias = linked(directory)
            except FileNotFoundError:
                alias = False
            if alias or (directory.exists() and (not directory.is_dir() or
                    any(linked(p) or not p.is_dir() for p in directory.rglob('*')))):
                raise ValueError('Virtual flash cannot hide existing directory-backed files or links')
    state.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    # Diagnostic overrides in the upstream must not silently change guest behavior.
    env = {k: v for k, v in env.items() if not k.upper().startswith(('YDKJ_', 'PPU_', 'SPU_', 'SPURS_', 'PS3_', 'PAD_', 'D3D12_', 'LBP_', 'GH3_', 'FS_', 'RSX_', 'GCM_', 'PSNR_', 'A2O_', 'SYS_HEAP_', 'TTY_'))}
    # Redirected logs otherwise enable per-event tracing on every guest thread.
    # Keep the diagnostic size limit available for failures and session evidence.
    env['PS3_VERBOSE'] = '0'
    if enter_button is not None: env['PS3_ENTER_BUTTON'] = enter_button
    if not vsync: env['D3D12_VSYNC'] = '0'
    if audio_buffer_ms is not None: env['PS3_AUDIO_BUF_MS'] = str(audio_buffer_ms)
    # Declared virtual HDMI sink answered by the HLE AV Manager; no host EDID is forwarded.
    env['PS3_AV_DISPLAY'] = 'hdmi-720p-stereo'
    env['PS3_USB_DEVICES'] = usb_devices
    env['PS3_BLUETOOTH_DEVICES'] = bluetooth_devices
    if product_mode is not None: env['PS3_PRODUCT_MODE'] = product_mode
    if appliance_profile is not None: env['PS3_APPLIANCE_PROFILE'] = appliance_profile
    if experimental_sm_boot: env['PS3_SM_BOOT_DIAGNOSTIC'] = 'reference'
    if experimental_memory_boot: env['PS3_MEMORY_BOOT_DIAGNOSTIC'] = 'reference'
    if experimental_product_mode: env['PS3_PRODUCT_MODE_DIAGNOSTIC'] = 'reference-ff'
    if experimental_pause_threads: env['PS3_THREAD_PAUSE_DIAGNOSTIC'] = 'unimplemented-calls'
    if boot_path is not None: env['PS3_BOOT_PATH'] = boot_path
    if self_input is not None:
        env['PS3_BOOT_CONTROL'] = self_input['control']
        env['PS3_BOOT_AUTHORITY'] = self_input['authority_id']
    spawn = _spawn_attributes(receipt.get('spawn_attributes'))
    if spawn is not None:
        env['PS3_BOOT_PRIORITY'] = str(spawn['priority'])
        env['PS3_BOOT_SPAWN_FLAGS'] = str(spawn['flags'])
    source = Path(original['source'])
    vfs = source.parent if source.name == 'PS3_GAME' or source.is_file() else source
    env.update(PS3_VFS_ROOT=str(vfs), PS3_HDD0_ROOT=str(state / 'dev_hdd0'),
               PS3_NATIVE_CONTENT_ID=original['id'],
               PS3_HDD1_ROOT=str(state / 'dev_hdd1'), PS3_FLASH2_ROOT=str(state / 'dev_flash2'),
               PS3_FLASH3_ROOT=str(state / 'dev_flash3'), PS3_STDIO_UNBUFFERED='1')
    env.update(_user_environment(state))
    env.update(_input_environment(state))
    if virtual_storage or virtual_flash:
        env.update(PS3_STORAGE_PROFILE='virtual-fat16-v1', PS3_FLASH2_VOLUME=str(state / 'dev_flash2.fat'),
                   PS3_FLASH3_VOLUME=str(state / 'dev_flash3.fat'))
    # The original VSH checks the raw HDD volume and mounts it itself.
    if virtual_storage and experimental_sm_boot: env['PS3_HDD0_MOUNT'] = 'deferred'
    metadata = original.get('metadata', {}).get('PARAM.SFO', {})
    env['PS3_VFS_DISC'] = 'present' if metadata.get('CATEGORY') == 'DG' else 'none'
    if boot_path and boot_path.startswith('/dev_flash/') and self_input:
        relative = Path(*boot_path.split('/')[2:])
        source_self = Path(self_input['path'])
        if tuple(source_self.parts[-len(relative.parts):]) == relative.parts:
            env['PS3_DEV_FLASH'] = str(source_self.parents[len(relative.parts) - 1])
    if flash is not None:
        if 'PS3_DEV_FLASH' in env and Path(env['PS3_DEV_FLASH']).resolve() != Path(flash['root']).resolve():
            raise ValueError('Bound dev_flash does not contain the original system boot path')
        env['PS3_DEV_FLASH'] = flash['root']
    if isinstance(metadata.get('TITLE'), str): env['PS3_TITLE'] = metadata['TITLE']
    (state / 'dev_hdd0').mkdir(exist_ok=True)
    (state / 'dev_hdd1').mkdir(exist_ok=True)
    (state / 'dev_flash2').mkdir(exist_ok=True)
    (state / 'dev_flash3').mkdir(exist_ok=True)
    logs = data / 'session'
    logs.mkdir(parents=True, exist_ok=True)
    capture = logs / 'sysutil-request.bin'
    if capture.is_symlink() or capture.resolve().parent != logs.resolve():
        raise ValueError('Sysutil diagnostic capture escaped the session directory')
    capture.write_bytes(b'')
    env['PS3_SYSUTIL_CAPTURE_PATH'] = str(capture.resolve())
    shaders = data / 'shaders-d3d12.bin'
    if shaders.is_symlink() or shaders.resolve().parent != data.resolve():
        raise ValueError('Compiled shader cache escaped the data directory')
    # Compiled guest shaders, a cache the runtime rebuilds when it is missing or damaged.
    env['RSX_SHADER_PACK'] = str(shaders.resolve())
    start = time.monotonic()
    reason = None
    with (logs / 'stdout.log').open('wb') as out, (logs / 'stderr.log').open('wb') as err:
        if interactive:
            # The player owns the lifetime; logs wrap at 1 MiB each instead of stopping the game.
            process = subprocess.Popen([receipt['binary'], receipt['elf']], cwd=state, env=env,
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            drains = [threading.Thread(target=_drain, args=pair) for pair in ((process.stdout, out), (process.stderr, err))]
            for thread in drains: thread.start()
            print('[ps3-native] stage=running progress=- Native session running', file=sys.stderr, flush=True)
            code = process.wait()
            for thread in drains: thread.join()
        else:
            process = subprocess.Popen([receipt['binary'], receipt['elf']], cwd=state, env=env, stdout=out, stderr=err)
        while not interactive and process.poll() is None:
            if time.monotonic() - start >= seconds:
                reason = 'duration limit'
            elif out.tell() + err.tell() >= 1024 * 1024:
                reason = '1 MiB log limit'
            if reason:
                process.kill()
                break
            time.sleep(0.05)
        if not interactive:
            code = process.wait()
    paused = []
    if experimental_pause_threads:
        # CIA is the context's reported value; AOT does not update it at every instruction.
        with (logs / 'stderr.log').open('rb') as diagnostic:
            for match in re.finditer(rb'\[native-paused\] tid=(\d+) operation=([\w-]+) value=([0-9A-F]+) cia=([0-9A-F]+) lr=([0-9A-F]+) args=([0-9A-F,]+)\r?\n', diagnostic.read(1024 * 1024)):
                tid, operation, value, cia, lr, args = (item.decode('ascii') for item in match.groups())
                paused.append(dict(thread=int(tid), operation=operation, value=value,
                                   reported_cia=cia, lr=lr, arguments=args.split(',')))
    return {'exit': code, 'stop': reason, 'seconds': round(time.monotonic() - start, 3),
            'stdout': str(logs / 'stdout.log'), 'stderr': str(logs / 'stderr.log'),
            'diagnostic_only': not interactive or vsh, 'interactive': interactive, 'gameplay_verified': False,
            'experimental_sm_boot': experimental_sm_boot,
            'experimental_product_mode': experimental_product_mode,
            'virtual_product_mode': product_mode,
            'virtual_appliance_profile': appliance_profile,
            'experimental_pause_threads': experimental_pause_threads,
            'storage_profile': 'virtual-fat16-v1' if virtual_storage or virtual_flash else 'host-directories',
            'virtual_flash': virtual_flash,
            'paused_threads': paused,
            'experimental_memory_boot': experimental_memory_boot, 'usb_devices': usb_devices, 'virtual_display': 'hdmi-720p-stereo',
            'bluetooth_devices': bluetooth_devices}


def build_native(root, original, elf, generation, build, *, dev_flash=None):
    sdk, lock = dependency(root)
    generation = generation.resolve()
    receipt = json.loads((generation / 'receipt.json').read_text(encoding='utf-8'))
    if receipt['key']['input_sha256'] != digest(elf):
        raise ValueError('AOT generation belongs to another ELF revision')
    key = receipt['key']
    commit = key.get('upstream_commit') or key.get('upstream', {}).get('commit')
    if commit != lock['commit'] or key['guards_sha256'] != digest(root / 'src/ps3native/codegen.py'):
        raise ValueError('AOT generation requires the locked lifter and current strict adapter')
    for name, expected in receipt['outputs'].items():
        if Path(name).name != name or digest(generation / name) != expected:
            raise ValueError('AOT output changed; regenerate before native preparation')
    import sys
    sys.path.insert(0, str(sdk / 'tools'))
    from elf_parser import ELFFile
    image = ELFFile(str(elf)); image.load()
    from elf_parser import vaddr_to_offset
    import struct
    entry_offset = vaddr_to_offset(image.program_headers, image.elf_header.e_entry)
    entry = struct.unpack_from('>I', image.raw_data, entry_offset)[0]
    seeds = set(pointer_table_seeds(image))
    priority = []
    previous = generation / 'boot/selection.json'
    limit = 1024
    if previous.exists():
        selected = json.loads(previous.read_text(encoding='utf-8'))
        if selected['entry'] != entry:
            raise ValueError('Existing startup slice belongs to another entry')
        seeds.update(selected['selected'])
        limit = len(seeds) + 256
        session_receipt = build / 'module/receipt.json'
        if session_receipt.exists() and json.loads(session_receipt.read_text(encoding='utf-8'))['original_id'] == original['id']:
            log = data_dir(root) / 'session/stderr.log'
            if log.exists():
                priority = [int(a, 16) for a in re.findall(r'\[native-blocked\].*PPU target=0x([0-9A-Fa-f]+)', log.read_text(encoding='utf-8', errors='replace'))]
        if not priority:
            limit = len(seeds)
    output = select_boot(generation, entry, limit, seeds=sorted(seeds), pages=priority)
    cmake = build_tools.cmake(root)
    subprocess.run([cmake, '-S', str(root), '-B', str(build), f'-DPS3_NATIVE_RECOMP_DIR={output}'], check=True, timeout=120)
    subprocess.run([cmake, '--build', str(build), '--target', 'ps3-native-module', '--parallel', '4'], check=True, timeout=1200)
    return bind(root, original, elf, output, build, dev_flash=dev_flash)
