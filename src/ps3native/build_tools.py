"""Supply PS3 builds and installed AOT with the same verified Kitware CMake."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[2]


def host():
    system = {'win32': 'windows', 'linux': 'linux', 'darwin': 'macos'}.get(sys.platform)
    machine = platform.machine().lower()
    if not system or machine not in ('amd64', 'x86_64', 'arm64', 'aarch64'):
        raise ValueError(f'Unsupported CMake host: {sys.platform} {machine}')
    return system + ('-arm64' if machine in ('arm64', 'aarch64') else '-x64')


def pin(root, target):
    return json.loads((root / 'deps.lock.json').read_bytes())['release_tools'][target]['cmake']


def sha(path):
    with open(path, 'rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def cached(entry, cache):
    """Download to a private folder and publish only complete verified files."""
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / entry.get('filename', entry['url'].rsplit('/', 1)[1])
    if not path.exists():
        with tempfile.TemporaryDirectory(dir=cache) as temp:
            pending = Path(temp) / path.name
            with urllib.request.urlopen(entry['url'], timeout=120) as source, pending.open('wb') as output:
                shutil.copyfileobj(source, output, 1024 * 1024)
            if sha(pending) != entry['sha256']:
                raise ValueError('download hash mismatch: ' + entry['url'])
            pending.replace(path)
    if sha(path) != entry['sha256']:
        raise ValueError('cached archive hash mismatch: ' + str(path))
    return path


def module_dir(version):
    return 'cmake-' + version.rsplit('.', 1)[0]


def executable(target, name='cmake'):
    return 'bin/' + name + ('.exe' if target.startswith('windows-') else '')


def cmake_binaries(target, development=False):
    names = ['cmake']
    if target.startswith('windows-'):
        # Ninja invokes this sibling of cmake.exe to track RC dependencies.
        names.append('cmcldeps')
    if development:
        names.append('ctest')
    return {name: executable(target, name) for name in names}


def stage_cmake(root, target, output, cache, *, development=False):
    """Keep modules, templates and notices. Only source builds need CTest."""
    spec = pin(root, target)
    archive = cached(spec, cache)
    prefix = archive.name.removesuffix('.zip').removesuffix('.tar.gz')
    if target.startswith('macos-'):
        prefix += '/CMake.app/Contents'
    tools = output / 'tools/cmake'
    bins = cmake_binaries(target, development).values()
    share = module_dir(spec['version'])

    def write(name, stream):
        path = PurePosixPath(name)
        if '..' in path.parts or path.is_absolute() or '\\' in name:
            raise ValueError('Unsafe CMake archive path: ' + name)
        if not path.is_relative_to(prefix):
            return
        rel = path.relative_to(prefix)
        if rel.as_posix() in bins or (rel.parts[:2] == ('share', share) and rel.parts[2:3] != ('Help',)):
            dest = tools / rel
        elif (rel.parts[:2] == ('doc', 'cmake') and 'html' not in rel.parts
              and rel.name.lower().startswith(('copying', 'copyright', 'license', 'notice'))):
            dest = output / 'licenses/CMake' / rel.relative_to('doc/cmake')
        else:
            return
        if os.name == 'nt':  # The temporary extraction root can exceed MAX_PATH.
            absolute = str(dest.resolve())
            if not absolute.startswith('\\\\?\\'):
                if absolute.startswith('\\\\'):
                    absolute = 'UNC' + absolute[1:]
                dest = Path('\\\\?\\' + absolute)
        dest.parent.mkdir(parents=True, exist_ok=True)
        with stream() as src, dest.open('xb') as dst:
            shutil.copyfileobj(src, dst)
        if rel.as_posix() in bins and os.name != 'nt':
            dest.chmod(0o755)

    if archive.suffix == '.zip':
        with zipfile.ZipFile(archive) as bundle:
            for item in bundle.infolist():
                if not item.is_dir():
                    write(item.filename, lambda: bundle.open(item))
    else:
        with tarfile.open(archive, 'r:gz') as bundle:
            for item in bundle:
                if item.isfile():
                    write(item.name, lambda: bundle.extractfile(item))
    for name in [*bins, f'share/{share}/Modules/CMake.cmake']:
        if not (tools / name).is_file():
            raise ValueError('Missing CMake component: ' + name)
    return spec['version']


def cmake(root, *, cache=None, prepare=True):
    """Return the verified private executable. Never fall back to the host PATH."""
    target = host()
    spec = pin(root, target)
    manifest = root / 'package-manifest.json'
    installed = manifest.is_file()
    binaries = {key: Path('tools/cmake') / path
                for key, path in cmake_binaries(target, development=not installed).items()}
    if installed:
        folder = root
        files = json.loads(manifest.read_bytes())['files']
        expected = {key: files.get(path.as_posix()) for key, path in binaries.items()}
    else:
        # Existing Windows caches predate cmcldeps. Stage the complete kit separately.
        suffix = '-rc' if target.startswith('windows-') else ''
        folder = root / '.local/toolchains' / f"cmake-{spec['version']}-{target}{suffix}"
        if prepare and not folder.exists():
            folder.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=folder.parent) as tmp:
                stage = Path(tmp) / 'stage'
                stage_cmake(root, target, stage, cache or root / '.local/release-cache', development=True)
                receipt = {key: sha(stage / path) for key, path in binaries.items()}
                receipt['archive'] = spec['sha256']
                (stage / 'receipt.json').write_text(json.dumps(receipt), encoding='utf-8')
                try:
                    stage.rename(folder)
                except OSError:
                    if not folder.is_dir():
                        raise
        receipt = json.loads((folder / 'receipt.json').read_bytes())
        if receipt['archive'] != spec['sha256']:
            raise ValueError('Invalid CMake cache at ' + str(folder))
        expected = receipt
    binary = folder / binaries['cmake']
    module = folder / 'tools/cmake/share' / module_dir(spec['version']) / 'Modules/CMake.cmake'
    if any(not (folder / path).is_file() or sha(folder / path) != expected.get(key)
           for key, path in binaries.items()) or not module.is_file():
        raise ValueError('Invalid CMake installation at ' + str(folder))
    version = subprocess.check_output([binary, '--version'], timeout=15, text=True).splitlines()[0]
    if version != 'cmake version ' + spec['version']:
        raise ValueError('Unexpected CMake version at ' + str(binary))
    return str(binary)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cache', type=Path)
    parser.add_argument('--github-path', action='store_true')
    args = parser.parse_args()
    directory = Path(cmake(ROOT, cache=args.cache)).parent
    if args.github_path:
        with open(os.environ['GITHUB_PATH'], 'a', encoding='utf-8') as stream:
            print(directory, file=stream)
    print(directory)
