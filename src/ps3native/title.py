"""Prepare and start a title from its verified profile and the user's decrypted modules.

A profile (profiles/*.json, written by scripts/title_profile.py from a validated local
preparation) names the original SELF, the PUP and every decrypted module by SHA-256, plus
PRX bases, SPU options and where SPU payloads sit inside those modules. The user supplies
decrypted modules in a folder; this project never decrypts, signs or bypasses anything.
Every stage reuses the existing verified preparation APIs and their content-keyed caches.
"""
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
import time

from ps3native.catalog import digest, inventory, linked, sfo
from ps3native.dependency import dependency
from ps3native.firmware import prepare_prx
from ps3native.preparation import prepare, spu_artifacts
from ps3native.prx_identity import attach_self
from ps3native.session import bind, run

PROFILES = Path(__file__).with_name('profiles')
MODULE_LIMIT = 256 * 1024 * 1024


class Blocked(Exception):
    """The user must act (missing profile or modules); carries the JSON result."""
    def __init__(self, result):
        super().__init__(result['blocker'])
        self.result = result


def progress(stage, message, value=None):
    shown = '-' if value is None else f'{value:.3f}'
    print(f'[ps3-native] stage={stage} progress={shown} {message}', file=sys.stderr, flush=True)


def game_root(path):
    """The PS3_GAME-style folder (PARAM.SFO + USRDIR) of a disc or HDD game path."""
    path = Path(path).resolve(strict=True)
    for candidate in (path / 'PS3_GAME', path):
        if (candidate / 'PARAM.SFO').is_file() and (candidate / 'USRDIR').is_dir():
            return candidate
    raise ValueError('Not a PS3 game folder (PS3_GAME/PARAM.SFO and USRDIR expected)')


def profiles():
    for path in sorted(PROFILES.glob('*.json')):
        profile = json.loads(path.read_text(encoding='utf-8'))
        if profile.get('schema') != 1:
            raise ValueError('Unsupported title profile: ' + path.name)
        yield profile


def match(game):
    """(metadata, profile or None); identity is the original SELF's SHA-256, not the title name."""
    metadata = sfo(game / 'PARAM.SFO')
    for profile in profiles():
        if (profile['title_id'], profile['app_version']) != (metadata.get('TITLE_ID'), metadata.get('APP_VER')):
            continue
        self_path = game / profile['original']['self']
        if self_path.is_file() and digest(self_path) == profile['original']['self_sha256']:
            return metadata, profile
    return metadata, None


def spu_parts(data):
    """Split concatenated 32-bit SPU ELF images (a container the SPU pipeline discovers)."""
    parts, offset = [], 0
    while offset < len(data):
        if data[offset:offset + 6] != b'\x7fELF\x01\x02' or len(data) - offset < 52:
            return None
        shoff = int.from_bytes(data[offset + 32:offset + 36], 'big')
        count = int.from_bytes(data[offset + 48:offset + 50], 'big')
        end = offset + shoff + count * 40
        if not offset < end <= len(data):
            return None
        parts.append(data[offset:end])
        offset = end
    return parts


def rebuild(recipe, blobs):
    """Recreate an SPU input from a decrypted original: a slice, a wrapped or framed slice, or parts."""
    if 'literal' in recipe:  # a small project-generated stub, not original bytes (see the profile note)
        if len(recipe['literal']) > 2048:
            raise ValueError('Generated SPU stub exceeds 1 KiB')
        return bytes.fromhex(recipe['literal'])
    if 'concat' in recipe:
        return b''.join(rebuild(part, blobs) for part in recipe['concat'])
    data = blobs.get(recipe['source'])
    if data is None:
        raise KeyError(recipe['source'])
    offset, size = recipe['offset'], recipe['size']
    if not 0 <= offset <= len(data) - size or size <= 0:
        raise ValueError('SPU extraction range is outside its source')
    payload = data[offset:offset + size]
    if 'frame' in recipe:  # the project's own ELF headers around the original payload
        frame, at = bytes.fromhex(recipe['frame']), recipe['at']
        if not 0 <= at <= len(frame) <= 4096:
            raise ValueError('Invalid SPU ELF frame')
        return frame[:at] + payload + frame[at:]
    if 'base' not in recipe:
        return payload
    sdk = Path(__file__).resolve().parents[2] / 'external/ps3recomp/tools'
    sys.path.insert(0, str(sdk))
    from wrap_spu_elf import wrap
    return wrap(payload, base=recipe['base'], entry=recipe['entry'], code_size=recipe['code_size'])


def recipe_sources(recipe):
    if 'literal' in recipe:
        return set()
    if 'concat' in recipe:
        return {s for part in recipe['concat'] for s in recipe_sources(part)}
    return {recipe['source']}


def index_modules(directory, *excluded):
    """SHA-256 -> path of the regular files in the user's decrypted modules folder."""
    directory = Path(directory).resolve(strict=True)
    if any(directory == e or directory.is_relative_to(e) or e.is_relative_to(directory) for e in excluded):
        raise ValueError('The modules folder must be separate from the game and from prepared data')
    found, count = {}, 0
    for parent, dirs, files in os.walk(directory):
        dirs[:] = [d for d in dirs if not linked(Path(parent) / d)]
        for name in files:
            path = Path(parent) / name
            count += 1
            if count > 20000:
                raise ValueError('Modules folder exceeds 20000 files; choose the folder holding the modules')
            if linked(path) or not path.is_file() or not 0 < path.stat().st_size <= MODULE_LIMIT:
                continue
            found.setdefault(digest(path), path)
    return found


def hint(name):
    if name.lower().endswith(('.prx', '.sprx')):
        return f'decrypted firmware module {Path(name).stem}.sprx, saved as a PRX ELF'
    if name.lower().endswith('.elf'):
        return f'decrypted {Path(name).stem} executable, saved as an ELF'
    return 'original file from your console or firmware'


def named(data, sha, source, relative):
    """The verified input under the original name its identity depends on (guest name, SELF path).

    Hard-linked when possible, else copied, so caches never depend on the user's folder or file names.
    """
    relative = PurePosixPath(relative)
    if relative.is_absolute() or '..' in relative.parts or not relative.parts:
        raise ValueError('Invalid original module name in the title profile')
    target = data / 'inputs' / sha / relative
    if target.is_file() and target.stat().st_size == source.stat().st_size and digest(target) == sha:
        return target
    target.parent.mkdir(parents=True, exist_ok=True)
    pending = target.with_name(target.name + '.pending')
    pending.unlink(missing_ok=True)
    try:
        os.link(source, pending)
    except OSError:
        shutil.copyfile(source, pending)
    if digest(pending) != sha:
        pending.unlink()
        raise ValueError(f'{source} changed while it was being prepared')
    os.replace(pending, target)
    return target


def missing_inputs(profile, found, pup_sha):
    have = set(found) | {pup_sha}
    needed = [('ppu', profile['ppu']['name'], profile['ppu']['sha256'])]
    if ui := profile.get('ui_service'):
        needed.extend([('module', ui['name'], ui['sha256']),
                       ('module', 'dev_flash/vsh/module/vsh.self', ui['self_sha256'])])
    for module in profile['modules']:
        needed.append(('module', module['name'], module['sha256']))
        needed.append(('module', module['firmware']['name'], module['firmware']['sha256']))
    for item in (profile.get('spu') or {}).get('inputs', []):
        recipe = item.get('extract')
        if recipe is None:
            needed.append(('spu', item['name'], item['sha256']))
    if profile.get('trophy'):
        needed.append(('module', profile['trophy']['service']['name'], profile['trophy']['service']['sha256']))
    missing, seen = [], set()
    for kind, name, sha in needed:
        if sha not in have and sha not in seen:
            seen.add(sha)
            missing.append(dict(name=name, sha256=sha, kind=kind,
                                hint='the PS3UPDAT.PUP this profile was verified with' if name.upper().endswith('.PUP') else hint(name)))
    return missing


def spu_command(sdk, inputs, directory, options, scratch):
    command = [sys.executable, str(sdk / 'tools/build_spu_workloads.py'), '--lifted', str(directory),
               '--out', str(directory / 'spu_workloads.c'), '--execution-domain', options['execution_domain'],
               '--register-fn', options['register_fn']]
    for path in inputs:
        command += ['--input', str(path)]
    for flag in ('constructor', 'allow_partial', 'merge_chunks'):
        if options.get(flag):
            command.append('--' + flag.replace('_', '-'))
    for name in ('extra_funcs', 'code_end', 'data_range', 'reloc_image', 'return_entries'):
        for value in options.get(name) or []:
            command += ['--' + name.replace('_', '-'), value]
    for name in ('handled', 'image_ids', 'code_variants', 'external_calls'):
        if options.get(name):
            file = scratch / (name + '.json')
            file.write_text(json.dumps(options[name]), encoding='utf-8')
            command += ['--' + name.replace('_', '-'), str(file)]
    return command


def spu_stage(root, profile, sources, data):
    spu = profile.get('spu')
    if not spu:
        return None
    sdk, lock = dependency(root)
    tools = {n: digest(sdk / 'tools' / n) for n in ('spu_program_pipeline.py', 'build_spu_workloads.py', 'spu_elf.py',
                                                    'find_spu_functions.py', 'spu_disasm.py', 'spu_lifter.py')}
    key = hashlib.sha256(json.dumps(dict(spu=spu, tools=tools, upstream=lock['commit'],
                                         adapter=digest(Path(__file__))), sort_keys=True).encode()).hexdigest()
    directory = data / 'spu' / key
    if (directory / 'inventory.json').is_file():
        try:
            spu_artifacts(root, directory, sources[profile['ppu']['sha256']])
            return directory
        except ValueError:
            pass  # incomplete or changed: the upstream pipeline republishes it atomically
    inputs_dir = data / 'spu-inputs'
    inputs_dir.mkdir(parents=True, exist_ok=True)
    inputs = []
    for item in spu['inputs']:
        target = inputs_dir / (item['sha256'] + '.elf') if item.get('extract') else sources[item['sha256']]
        if item.get('extract') and not (target.is_file() and digest(target) == item['sha256']):
            content = rebuild(item['extract'], {sha: sources[sha].read_bytes() for sha in recipe_sources(item['extract'])})
            if hashlib.sha256(content).hexdigest() != item['sha256']:
                raise ValueError(f'SPU input {item["name"]} does not match its verified identity')
            pending = target.with_suffix('.pending')
            pending.write_bytes(content)
            os.replace(pending, target)
        inputs.append(target)
    scratch = data / 'spu' / (key + '.options')
    scratch.mkdir(parents=True, exist_ok=True)
    try:
        log = directory.with_suffix('.log')
        with log.open('wb') as output:
            command = spu_command(sdk, inputs, directory, spu['options'], scratch)
            # Large inventories exceed Windows' CreateProcess limit. Preserve argv and script imports.
            payload = None
            if os.name == 'nt' and len(subprocess.list2cmdline(command).encode('utf-16-le')) >= 65534:
                payload = json.dumps(command[1:]).encode('ascii')
                command = [sys.executable, '-c', 'import json,os,runpy,sys; sys.argv=json.load(sys.stdin.buffer); '
                           'sys.path[0]=os.path.dirname(sys.argv[0]); runpy.run_path(sys.argv[0],run_name="__main__")']
            result = subprocess.run(command, input=payload, cwd=scratch, stdout=output,
                                    stderr=subprocess.STDOUT, timeout=7200)
        if result.returncode:
            raise ValueError('SPU AOT generation failed; see ' + str(log))
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    spu_artifacts(root, directory, sources[profile['ppu']['sha256']])
    return directory


def compile_module(root, build, values, jobs):
    environment = dict(os.environ)
    tools = root / 'tools'
    if tools.is_dir():  # packages carry CMake and Ninja
        environment['PATH'] = os.pathsep.join([str(tools / 'cmake/bin'), str(tools), environment.get('PATH', '')])
    cmake = shutil.which('cmake', path=environment['PATH'])
    if not cmake:
        raise ValueError('CMake was not found; run diagnostics')
    configure = [cmake, '-S', str(root), '-B', str(build), '-DCMAKE_BUILD_TYPE=Release',
                 f'-DPython3_EXECUTABLE={sys.executable}', *[f'-D{k}={v}' for k, v in values.items()]]
    cache = build / 'CMakeCache.txt'
    if os.name == 'nt':
        from ps3native.llvm import install
        compiler = install(root) / 'bin/clang-cl.exe'
        environment['PATH'] = str(compiler.parent) + os.pathsep + environment['PATH']
        if cache.is_file():
            entries = dict(line.split('=', 1) for line in cache.read_text(encoding='utf-8').splitlines()
                           if line.startswith(('CMAKE_C_COMPILER:', 'CMAKE_CXX_COMPILER:')) and '=' in line)
            if len(entries) != 2 or any(Path(file) != compiler for file in entries.values()):
                configure.append('--fresh')
        configure += ['-G', 'Ninja']
    elif not cache.exists():
        configure += ['-G', 'Ninja', '-DCMAKE_C_COMPILER=clang', '-DCMAKE_CXX_COMPILER=clang++']
    progress('configure', 'Configuring the native module')
    build.mkdir(parents=True, exist_ok=True)
    with (build / 'configure.log').open('wb') as log:
        if subprocess.run(configure, stdout=log, stderr=subprocess.STDOUT, env=environment, timeout=1800).returncode:
            raise ValueError('Configuring the native module failed; see ' + str(build / 'configure.log'))
    progress('compile', 'Compiling the native module', 0.0)
    process = subprocess.Popen([cmake, '--build', str(build), '--target', 'ps3-native-module', '--parallel', str(jobs)],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=environment)
    with (build / 'compile.log').open('wb') as log:
        for line in process.stdout:
            log.write(line)
            step = re.match(rb'\[(\d+)/(\d+)\]', line)
            if step:
                progress('compile', 'Compiling the native module', int(step[1]) / int(step[2]))
    if process.wait():
        raise ValueError('Compiling the native module failed; see ' + str(build / 'compile.log'))


def titles_dir(data):
    return data / 'titles'


def prepare_ui(root, ui, found, data):
    from ps3native.ui_service import VSH_SHA256
    source = found[ui['self_sha256']].resolve()
    if (source.parts[-4:] != ('dev_flash', 'vsh', 'module', 'vsh.self') or
            digest(source) != ui['self_sha256'] or ui['sha256'] != VSH_SHA256):
        raise ValueError('Original UI needs the verified dev_flash/vsh/module/vsh.self and matching VSH ELF')
    elf = named(data, VSH_SHA256, found[VSH_SHA256], ui['name'])
    generation = prepare(root, inventory(elf), data / 'prepared')
    if 'cache_path' not in generation:
        raise ValueError(generation['blocker'])
    return dict(PS3_NATIVE_UI_SERVICE_ELF=str(elf), PS3_NATIVE_UI_SERVICE_SELF=str(source),
                PS3_NATIVE_UI_SERVICE_AOT=str(generation['cache_path']))


def prepare_title(root, game, modules, pup, data, jobs=None):
    game = game_root(game)
    metadata, profile = match(game)
    if profile is None:
        raise Blocked(dict(prepared=False, title_id=metadata.get('TITLE_ID'), app_version=metadata.get('APP_VER'),
                           blocker='No verified preparation profile for this title revision; it is not supported yet.',
                           missing=[]))
    progress('verify-original', 'Verifying the original game files')
    original = inventory(game)
    catalog = data / 'catalog'
    catalog.mkdir(parents=True, exist_ok=True)
    (catalog / (original['id'] + '.json')).write_text(json.dumps(original, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    progress('index-modules', 'Identifying the decrypted modules')
    pup = Path(pup).resolve(strict=True)
    pup_sha = digest(pup)
    if pup_sha != profile['firmware']['sha256']:
        raise Blocked(dict(prepared=False, profile=profile['id'], blocker='This profile was verified with another PS3UPDAT.PUP.',
                           missing=[dict(name='PS3UPDAT.PUP', sha256=profile['firmware']['sha256'], kind='firmware',
                                         hint='the PS3UPDAT.PUP this profile was verified with')]))
    found = index_modules(modules, game, data.resolve())
    missing = missing_inputs(profile, found, pup_sha)
    if missing:
        raise Blocked(dict(prepared=False, profile=profile['id'], missing=missing,
                           blocker='Provide these original modules, decrypted on your own console, in the modules folder.'))
    found[pup_sha] = pup
    progress('ppu-aot', 'Translating PPU code ahead of time')
    elf = named(data, profile['ppu']['sha256'], found[profile['ppu']['sha256']], profile['ppu']['name'])
    generation = Path(prepare(root, inventory(elf), data / 'prepared')['cache_path'])
    values = {'PS3_NATIVE_RECOMP_DIR': str(generation)}
    ui = profile.get('ui_service')
    if ui:
        progress('ui-aot', 'Preparing the original VSH/PAF service')
        values.update(prepare_ui(root, ui, found, data))
    firmware, extra = None, []
    for index, module in enumerate(profile['modules']):
        progress('firmware-aot', f'Translating firmware module {module["library"]}', index / len(profile['modules']))
        provenance = module['firmware']
        identity = named(data, provenance['sha256'], found[provenance['sha256']],
                         module.get('guest', provenance['name']).lstrip('/'))
        providers = []
        for provider in module.get('providers', []):
            if not ui or provider['sha256'] != ui['sha256']:
                raise ValueError('Static provider is outside the verified UI service')
            providers.append(dict(source=values['PS3_NATIVE_UI_SERVICE_ELF'], exports=provider['exports']))
        directory = prepare_prx(root, named(data, module['sha256'], found[module['sha256']], module['name']),
                                data / 'firmware-aot', module['base'], module['library'], identity,
                                module['module_start'], module['additional_libraries'],
                                static_providers=providers, module_only=module.get('module_only', False))
        if module.get('guest'):
            attach_self(root, directory, identity)
        for image in (directory / 'relocated').glob('*_image.bin'):
            found.setdefault(digest(image), image)
        if module['role'] == 'primary':
            firmware = directory
        elif module['role'] == 'audio-service':
            values['PS3_NATIVE_AUDIO_SERVICE_DIR'] = str(directory)
        else:
            extra.append(str(directory))
    values['PS3_NATIVE_FIRMWARE_DIR'] = str(firmware)
    values['PS3_NATIVE_EXTRA_FIRMWARE_DIRS'] = ';'.join(extra)
    progress('spu-aot', 'Translating SPU programs ahead of time')
    spu = spu_stage(root, profile, found, data)
    values['PS3_NATIVE_SPU_DIR'] = str(spu) if spu else ''
    if profile.get('trophy'):
        package = game / profile['trophy']['package']
        if digest(package) != profile['trophy']['package_sha256']:
            raise ValueError('Original trophy package changed')
        service = profile['trophy']['service']
        values['PS3_NATIVE_TROPHY_SERVICE_PRX'] = str(named(data, service['sha256'], found[service['sha256']], service['name']))
        values['PS3_NATIVE_TROPHY_PACKAGE'] = str(package)
    build = data / 'builds' / profile['id']
    compile_module(root, build, values, jobs or max(1, (os.cpu_count() or 2) - 1))
    progress('bind', 'Binding the native module to the original files')
    bind(root, original, elf, generation, build, boot_path=profile['boot_path'],
         spawn_attributes=profile['spawn_attributes'], self_path=game / profile['original']['self'])
    record = dict(schema=1, profile=profile['id'], title=metadata.get('TITLE'), title_id=profile['title_id'],
                  original_id=original['id'], game=str(game), build=str(build), prepared_at=int(time.time()),
                  stat=fingerprint(original))
    titles = titles_dir(data)
    titles.mkdir(parents=True, exist_ok=True)
    pending = titles / (original['id'] + '.pending')
    pending.write_text(json.dumps(record, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    os.replace(pending, titles / (original['id'] + '.json'))
    progress('done', 'Prepared', 1.0)
    return dict(prepared=True, **{k: v for k, v in record.items() if k != 'stat'})  # stat stays in the record file


def fingerprint(original):
    """Size and modification time of every original file, to skip rehashing unchanged games at start."""
    source = Path(original['source'])
    return {f['path']: [f['size'], (source / f['path']).stat().st_mtime_ns] for f in original['files']}


def prepared(data, game):
    """The prepared record and original inventory of a game, re-hashing only if any file changed."""
    game = game_root(game)
    for path in sorted(titles_dir(data).glob('*.json')):
        record = json.loads(path.read_text(encoding='utf-8'))
        if Path(record['game']) != game:
            continue
        original = json.loads((data / 'catalog' / (record['original_id'] + '.json')).read_text(encoding='utf-8'))
        current = {}
        for parent, _, files in os.walk(game):
            for name in files:
                file = Path(parent) / name
                current[file.relative_to(game).as_posix()] = [file.stat().st_size, file.stat().st_mtime_ns]
        if current != record['stat']:
            # shortcut: size+mtime gates the full re-hash; the session still verifies ELF, SELF and module hashes.
            original = inventory(game)
            if original['id'] != record['original_id']:
                raise ValueError('The original game files changed since preparation; prepare again')
        return record, original
    return None, None


def play(root, game, data, **options):
    record, original = prepared(data, game)
    if record is None:
        raise Blocked(dict(blocker='This game is not prepared yet.', missing=[]))
    profile = next((p for p in profiles() if p['id'] == record.get('profile')), None)
    if profile and profile.get('ui_service'):
        from ps3native.manage import settings
        options['appliance_profile'] = options.get('appliance_profile') or settings(data)['appliance_profile']
        if not options.get('appliance_profile'):
            raise Blocked(dict(blocker='The original PAF service requires an explicit offline appliance profile. '
                                       'Enable Offline console profile in Settings or use settings set appliance_profile cex-br-13-6.', missing=[]))
        options.update(virtual_flash=True, product_mode='factory-inactive')
    # The runtime never invents console preferences; a new console state must choose them first.
    unset = [name for name, file in (('pad_rumble', 'pad-rumble'), ('magnetometer', 'magnetometer'))
             if not (data / 'state' / file).is_file()]
    if unset:
        raise Blocked(dict(blocker='Choose the controller vibration and magnetometer settings (on or off) in Controls '
                                   'before the first session.', missing=[dict(kind='setting', name=n) for n in unset]))
    # Saves and trophies belong to a selected local user; the runtime never invents one.
    from ps3native.manage import settings as console_settings
    if not console_settings(data)['user']:
        raise Blocked(dict(blocker='Create a local user in Saves before the first session.',
                           missing=[dict(kind='setting', name='user')]))
    progress('starting', 'Starting the native session')
    return run(root, original, Path(record['build']), interactive=True, **options)
