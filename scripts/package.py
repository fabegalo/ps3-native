"""Stage a release package from a Release build; never publishes anything.

The package holds the Qt launcher, the ps3n CLI front end, the CLI and its offline
AOT/preparation sources, verified title profiles, the pinned and patched ps3recomp tree
(exported with a SHA-256 manifest, including its LGPL-2.1 ATRAC3plus sources so the
locally linked module can always be rebuilt) and, on Windows, the pinned Python, CMake,
Ninja and LLVM plus the Microsoft C++ runtime. Games, firmware, decrypted modules, keys,
saves, caches and generated translations are never included: every native module is
generated and linked on the user's computer from the user's own files.
"""
import argparse
import configparser
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from verify_package import verify  # noqa: E402
import compute_version  # noqa: E402

PLATFORMS = [f'{system}-{arch}' for system in ('windows', 'linux', 'macos') for arch in ('x64', 'arm64')]
# Platforms whose packaged sessions ran with original software on real hardware (docs/evidence.md).
EXECUTION_VALIDATED = {'windows-x64'}
# Platforms whose native sessions have a graphics/host backend validated with original games.
INTERACTIVE_HOSTS = {'windows-x64'}
SOURCES = ['CMakeLists.txt', 'deps.lock.json', 'LICENSE', 'README.md', 'README.pt-BR.md',
           'THIRD_PARTY_NOTICES.md']
# tests/ is configured by CMakeLists.txt (own synthetic fixtures only); launcher/ sources allow relinking Qt.
SOURCE_DIRS = ['src', 'scripts', 'docs', 'cmake', 'patches', 'tests', 'launcher']


def sha(path):
    with open(path, 'rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def git(*args, cwd=ROOT, binary=False):
    return subprocess.check_output(['git', *args], cwd=cwd, text=not binary)


def copy(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)


def cached(entry, cache):
    """A pinned archive from the cache, downloaded once and always SHA-256 verified."""
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / entry.get('filename', entry['url'].rsplit('/', 1)[1])
    if not path.exists():
        pending = path.with_suffix(path.suffix + '.pending')
        with urllib.request.urlopen(entry['url'], timeout=120) as source, pending.open('wb') as output:
            shutil.copyfileobj(source, output, 1024 * 1024)
        if sha(pending) != entry['sha256']:
            pending.unlink()
            raise ValueError('download hash mismatch: ' + entry['url'])
        pending.replace(path)
    if sha(path) != entry['sha256']:
        raise ValueError('cached archive hash mismatch: ' + str(path))
    return path


def safe_member(name, prefix=''):
    relative = PurePosixPath(name)
    if relative.is_absolute() or '..' in relative.parts:
        raise ValueError('unsafe archive member: ' + name)
    return relative.relative_to(prefix) if prefix else relative


def export_ps3recomp(output):
    """The pinned tree with its hash-locked patches applied, plus a SHA-256 manifest for dependency.py."""
    sys.path.insert(0, str(ROOT / 'src'))
    from ps3native.dependency import dependency
    sdk, lock = dependency(ROOT)
    # Files the locked patches create are untracked in the submodule; nothing else may be.
    created = set()
    for patch in lock['patches']:
        lines = (ROOT / patch['path']).read_text(encoding='utf-8', errors='replace').splitlines()
        created |= {b[6:] for a, b in zip(lines, lines[1:]) if a == '--- /dev/null' and b.startswith('+++ b/')}
    others = set(git('ls-files', '--others', '--exclude-standard', cwd=sdk).splitlines())
    if others - created:
        raise ValueError('ps3recomp has files outside its pin and patches: ' + ', '.join(sorted(others - created)[:5]))
    files = {}
    for name in sorted(set(git('ls-files', cwd=sdk).splitlines()) | others):
        source = sdk / name
        if source.is_symlink() or not source.is_file():
            raise ValueError('ps3recomp export contains a link or submodule: ' + name)
        copy(source, output / 'external/ps3recomp' / safe_member(name))
        files[name] = sha(source)
    manifest = dict(commit=lock['commit'], patches=lock['patches'], files=dict(sorted(files.items())))
    (output / 'external/ps3recomp-source.json').write_text(json.dumps(manifest, indent=1) + '\n', encoding='utf-8', newline='\n')


def project_sources(output):
    tracked = set(git('ls-files', '--cached', '--others', '--exclude-standard', '--', *SOURCES, *SOURCE_DIRS).splitlines())
    for name in sorted(tracked):
        copy(ROOT / name, output / name)


# x64 exception-handling runtime that the ARM64 Python and CRT folders also carry for emulated
# code; no ARM64 binary loads it and the package verifier rejects foreign binaries.
X64_ONLY = {'vcruntime140_1.dll'}


def windows_runtime(output, architecture, cache):
    """Pinned Python/CMake/Ninja under tools/, and the Microsoft C++ runtime next to the launcher."""
    pins = json.loads((ROOT / 'deps.lock.json').read_text())['release_tools']['windows-' + architecture]
    tools, licenses = output / 'tools', output / 'licenses'
    sys.path.insert(0, str(ROOT / "src"))
    from ps3native import llvm
    target = 'windows-' + architecture
    compiler = llvm.install(ROOT)
    llvm.verify(compiler, llvm.pin(ROOT), target)
    shutil.copytree(compiler, tools / 'llvm')
    copy(ROOT / 'licenses/LLVM.txt', licenses / 'LLVM.txt')
    with zipfile.ZipFile(cached(pins['python'], cache)) as archive:
        for item in archive.infolist():
            safe_member(item.filename)
        archive.extractall(tools / 'python')
    if architecture == 'arm64':
        (tools / 'python/vcruntime140_1.dll').unlink(missing_ok=True)  # see X64_ONLY
    # The embeddable Python ignores the script's folder; let it import the CLI's modules.
    pth = next((tools / 'python').glob('python3*._pth'))
    # The embeddable Python ignores script folders; the CLI and upstream tools import their neighbours.
    pth.write_text(pth.read_text(encoding='utf-8').rstrip('\n') + '\n../../src\n../../external/ps3recomp/tools\n../../scripts\n',
                   encoding='utf-8')
    copy(tools / 'python/LICENSE.txt', licenses / 'Python/LICENSE.txt')
    with zipfile.ZipFile(cached(pins['cmake'], cache)) as archive:
        for item in archive.infolist():
            relative = PurePosixPath(*safe_member(item.filename).parts[1:])
            if item.is_dir() or not relative.parts:
                continue
            # cmake.exe and its modules; the HTML/manual documentation is not needed to build.
            if relative.as_posix() == 'bin/cmake.exe' or (relative.parts[:2] == ('share', 'cmake-3.31') and relative.parts[2:3] != ('Help',)):
                target = tools / 'cmake' / relative
            elif relative.parts[0] == 'doc' and 'html' not in relative.parts and relative.name.lower().startswith(('copying', 'copyright', 'license')):
                target = licenses / 'CMake' / PurePosixPath(*relative.parts[2:])
            else:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(archive.read(item))
    with zipfile.ZipFile(cached(pins['ninja'], cache)) as archive:
        (tools / 'ninja.exe').write_bytes(archive.read('ninja.exe'))
    # The official Windows zip omits COPYING from ninja-build/ninja v1.13.2.
    copy(ROOT / 'licenses/Ninja.txt', licenses / 'Ninja/LICENSE.txt')
    vswhere = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')) / 'Microsoft Visual Studio/Installer/vswhere.exe'
    install = Path(subprocess.check_output([str(vswhere), '-latest', '-products', '*', '-property', 'installationPath'],
                                           text=True).splitlines()[0].strip())
    crts = sorted((install / 'VC/Redist/MSVC').glob('*/' + architecture + '/Microsoft.VC*.CRT'))
    if not crts:
        raise ValueError('Microsoft C++ redistributable runtime not found')
    for dll in crts[-1].glob('*.dll'):
        if architecture != 'arm64' or dll.name not in X64_ONLY:
            copy(dll, output / dll.name)
    installs = subprocess.check_output([str(vswhere), '-products', '*', '-property', 'installationPath'], text=True).splitlines()
    redist = sorted(r for path in installs for r in Path(path).glob('Licenses/*/Redist.txt'))
    if redist:
        copy(redist[0], licenses / 'Microsoft/Redist.txt')
    return dict(llvm=llvm.pin(ROOT)['version'], **{name: pins[name]['version'] for name in ('python', 'cmake', 'ninja')})


def qt_licenses(output, cache):
    pins = json.loads((ROOT / 'deps.lock.json').read_text())['release_tools']['qt_sources']
    lines = ['Qt 6.8.3 is used under the LGPL-3.0 (dynamically linked, replaceable).',
             'Complete corresponding sources (SHA-256 verified when this package was built):', '']
    for module, entry in pins.items():
        attributions = []
        with tarfile.open(cached(entry, cache)) as archive:
            for member in archive:
                relative = PurePosixPath(*safe_member(member.name).parts[1:])
                if member.isfile() and len(relative.parts) == 2 and relative.parts[0] == 'LICENSES':
                    target = output / 'licenses/Qt' / module / relative.parts[1]
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(archive.extractfile(member).read())
                elif member.isfile() and relative.name == 'qt_attribution.json':
                    # Copyright lines of the third-party code inside Qt, which its licenses require.
                    attributions.append(f'== {relative} ==\n' + archive.extractfile(member).read().decode('utf-8'))
        (output / 'licenses/Qt' / module).mkdir(parents=True, exist_ok=True)
        (output / 'licenses/Qt' / module / 'ATTRIBUTIONS.txt').write_text(
            '\n'.join(sorted(attributions)), encoding='utf-8', newline='\n')
        lines.append(f"{entry['url']}\n  sha256 {entry['sha256']}")
    (output / 'licenses/Qt/SOURCES.txt').write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')


def deploy_qt(launcher, cli_build, output, cache_values, target):
    qt = Path(cache_values['Qt6_DIR']).parents[2]
    if target.startswith('windows-'):
        copy(launcher / 'ps3-native.exe', output / 'ps3-native.exe')
        copy(cli_build / 'ps3n.exe', output / 'ps3n.exe')
        host = Path(cache_values.get('QT_HOST_PATH') or qt)
        arguments = []
        with tempfile.TemporaryDirectory() as directory:
            if cache_values.get('QT_HOST_PATH'):
                # Cross-compiled Qt (ARM64): ask the x64 host tool about the target prefix.
                conf = configparser.ConfigParser()
                conf.optionxform = str
                conf.read(qt / 'bin/target_qt.conf')
                if not conf.has_section('Paths'):
                    conf.add_section('Paths')
                conf['Paths']['Prefix'] = qt.as_posix()
                conf['Paths']['HostPrefix'] = host.as_posix()
                with (Path(directory) / 'target_qt.conf').open('w', encoding='utf-8') as stream:
                    conf.write(stream, space_around_delimiters=False)
                wrapper = Path(directory) / 'qtpaths.cmd'
                wrapper.write_text(f'@echo off\n"{host / "bin/qtpaths.exe"}" -qtconf "{Path(directory) / "target_qt.conf"}" %*\n')
                arguments = ['--qtpaths', str(wrapper)]
            subprocess.run([str(host / 'bin/windeployqt.exe'), *arguments, '--release', '--no-translations',
                            '--no-system-d3d-compiler', '--no-system-dxc-compiler', '--no-opengl-sw', '--no-compiler-runtime',
                            '--include-plugins', 'qoffscreen', '--qmldir', str(ROOT / 'launcher/qml'),
                            '--dir', str(output), str(output / 'ps3-native.exe')], check=True, stdout=subprocess.DEVNULL)
    elif target.startswith('macos-'):
        copy(cli_build / 'ps3n', output / 'ps3n')
        app = output / 'ps3-native.app'
        shutil.copytree(launcher / 'ps3-native.app', app, symlinks=True)
        subprocess.run([str(qt / 'bin/macdeployqt'), str(app), '-qmldir=' + str(ROOT / 'launcher/qml'), '-codesign=-'], check=True)
        offscreen = qt / 'plugins/platforms/libqoffscreen.dylib'
        if offscreen.is_file():
            copy(offscreen, app / 'Contents/PlugIns/platforms/libqoffscreen.dylib')
            subprocess.run(['codesign', '--force', '--deep', '--sign', '-', str(app)], check=True)
    else:
        # shortcut: the Linux candidate links the build's Qt instead of bundling it; it is not published.
        copy(launcher / 'ps3-native', output / 'ps3-native')
        copy(cli_build / 'ps3n', output / 'ps3n')
    found = re.findall(r'set\(PACKAGE_VERSION "([^"]+)"\)', ''.join(
        p.read_text(encoding='utf-8') for p in Path(cache_values['Qt6_DIR']).glob('Qt6ConfigVersion*.cmake')))
    return found[0] if found else ''


def archive(output, destination):
    destination = destination.resolve()
    checksum = destination.with_name(destination.name + '.sha256')
    if destination.exists() or checksum.exists():
        raise ValueError('archive already exists; keep the previous candidate')
    top = destination.name.removesuffix('.zip').removesuffix('.tar.gz')
    pending = destination.with_name(destination.name + '.pending')
    try:
        if destination.name.endswith('.tar.gz'):
            with tarfile.open(pending, 'w:gz') as files:
                files.add(output, arcname=top)
        else:
            with zipfile.ZipFile(pending, 'x', zipfile.ZIP_DEFLATED, compresslevel=6) as files:
                for path in sorted(output.rglob('*')):
                    if path.is_symlink():
                        item = zipfile.ZipInfo(top + '/' + path.relative_to(output).as_posix())
                        item.create_system = 3
                        item.external_attr = (0o120777) << 16
                        files.writestr(item, os.readlink(path))
                    elif path.is_file():
                        files.write(path, top + '/' + path.relative_to(output).as_posix())
            with zipfile.ZipFile(pending) as files:
                if files.testzip() is not None:
                    raise ValueError('ZIP verification failed')
        pending.replace(destination)
        checksum.write_text(sha(destination) + '  ' + destination.name + '\n', encoding='ascii', newline='\n')
    finally:
        pending.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True, help='Release build with ps3n')
    parser.add_argument('--launcher-build', type=Path, help='build with the launcher (default: <build>/launcher)')
    parser.add_argument('--output', type=Path, required=True, help='new package directory')
    parser.add_argument('--platform', choices=PLATFORMS)
    parser.add_argument('--archive', type=Path, help='also write this .zip/.tar.gz and its .sha256')
    parser.add_argument('--cache', type=Path, default=ROOT / '.local/release-cache', help='pinned download cache')
    args = parser.parse_args()
    host = {'Windows': 'windows', 'Linux': 'linux', 'Darwin': 'macos'}[platform.system()]
    target = args.platform or host + '-' + ('arm64' if platform.machine().lower() in {'arm64', 'aarch64'} else 'x64')
    if not target.startswith(host + '-'):
        parser.error('packages are built on their own operating system')
    build, output = args.build.resolve(), args.output.resolve()
    launcher = (args.launcher_build or build / 'launcher').resolve()
    values = dict(re.findall(r'^([A-Za-z_0-9]+):[^=]*=(.*)$', (build / 'CMakeCache.txt').read_text(encoding='utf-8'), re.M))
    # The launcher is built inside the root build (<build>/launcher) or standalone (its own cache).
    qt_cache = launcher / 'CMakeCache.txt' if (launcher / 'CMakeCache.txt').is_file() else launcher.parent / 'CMakeCache.txt'
    qt_values = dict(re.findall(r'^([A-Za-z_0-9]+):[^=]*=(.*)$', qt_cache.read_text(encoding='utf-8'), re.M))
    if values.get('CMAKE_BUILD_TYPE') != 'Release':
        parser.error('a Release build is required')
    if output.is_relative_to(ROOT) and not output.is_relative_to(ROOT / '.local'):
        parser.error('stage the package outside the source tree (or under .local)')
    version = compute_version.current()  # CI wrote VERSION
    output.mkdir(parents=True, exist_ok=False)
    project_sources(output)
    (output / 'VERSION').write_text(version + '\n', encoding='utf-8', newline='\n')
    export_ps3recomp(output)
    qt_version = deploy_qt(launcher, build, output, qt_values, target)
    tools = windows_runtime(output, target.split('-')[1], args.cache) if host == 'windows' else {}
    qt_licenses(output, args.cache)
    files = {p.relative_to(output).as_posix(): sha(p) for p in sorted(output.rglob('*')) if p.is_file() and not p.is_symlink()}
    manifest = dict(format=1, name='ps3-native', version=version, platform=target,
                    source_commit=git('rev-parse', 'HEAD').strip(),
                    source_dirty=bool(git('status', '--porcelain', '--', *SOURCES, *SOURCE_DIRS).strip()),
                    ps3recomp_commit=json.loads((ROOT / 'deps.lock.json').read_text())['ps3recomp']['commit'],
                    profiles=sorted(p.stem for p in (ROOT / 'src/ps3native/profiles').glob('*.json')),
                    qt_version=qt_version, bundled_tools=tools,
                    interactive_host=target in INTERACTIVE_HOSTS, execution_validated=target in EXECUTION_VALIDATED,
                    files=files,
                    links={p.relative_to(output).as_posix(): os.readlink(p) for p in sorted(output.rglob('*')) if p.is_symlink()})
    (output / 'package-manifest.json').write_text(json.dumps(manifest, indent=1) + '\n', encoding='utf-8', newline='\n')
    verify(output)
    if args.archive:
        archive(output, args.archive)
    print(json.dumps(dict(package=str(output), version=version, platform=target, files=len(files),
                          bytes=sum(p.stat().st_size for p in output.rglob('*') if p.is_file()))))


if __name__ == '__main__':
    main()
