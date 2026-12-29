"""Private Windows Clang for the launcher, runtime and offline title builder."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import shutil
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]


def pin(root):
    return json.loads((root / 'deps.lock.json').read_bytes())['llvm']


def host():
    return 'windows-arm64' if platform.machine().upper() in ('ARM64', 'AARCH64') else 'windows-x64'


def location(root):
    if (root / 'package-manifest.json').is_file() or (root / 'tools/llvm').is_dir():
        return root / 'tools/llvm'
    return root / '.local/toolchains' / ('llvm-' + pin(root)['version'] + '-' + host())


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def inventory(folder, lock, target):
    version = lock['version']
    spec = lock['hosts'][target]
    tools = {name: sha(folder / 'bin' / name) for name in lock['tools']}
    if spec.get('tools', tools) != tools:
        raise ValueError('LLVM tools do not match the Windows release')
    includes = folder / 'lib/clang' / version.split('.')[0] / 'include'
    if not (includes / 'stddef.h').is_file():
        raise ValueError('LLVM built-in headers missing')
    return dict(version=version, target=target, archive=spec['sha256'], tools=tools)


def verify(folder, lock, target):
    receipt = json.loads((folder / 'receipt.json').read_bytes())
    if inventory(folder, lock, target) != receipt:
        raise ValueError('LLVM installation differs from its verified receipt')


def extract(spec, tools, stage):
    archive = stage.parent / 'llvm.tar.xz'
    with urllib.request.urlopen(spec['url'], timeout=120) as src, archive.open('xb') as dst:
        shutil.copyfileobj(src, dst, 1024 * 1024)
    if sha(archive) != spec['sha256']:
        raise ValueError('LLVM archive SHA-256 mismatch')
    with tarfile.open(archive, 'r:xz') as source:
        # Resolve hard links within the verified tar; never create links in the package.
        for member in source.getmembers():
            path = PurePosixPath(member.name)
            if path.is_absolute() or '..' in path.parts or '\\' in member.name or ':' in member.name:
                raise ValueError('Unsafe LLVM archive path')
            relative = PurePosixPath(*path.parts[1:])
            if not (relative.parts[:2] == ('lib', 'clang') or
                    (relative.parent == PurePosixPath('bin') and relative.name in tools)):
                continue
            if member.isdir():
                continue
            output = stage / relative
            output.parent.mkdir(parents=True, exist_ok=True)
            with source.extractfile(member) as src, output.open('xb') as dst:
                shutil.copyfileobj(src, dst, 1024 * 1024)


def install(root, existing=None):
    lock, target, folder = pin(root), host(), location(root)
    if folder.exists() or folder == root / 'tools/llvm':
        verify(folder, lock, target)
        return folder
    folder.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder.parent) as temp:
        stage = Path(temp) / 'llvm'
        spec = lock['hosts'][target]
        if existing:
            if not spec.get('tools'):
                raise ValueError('Use the verified archive on this architecture')
            (stage / 'bin').mkdir(parents=True)
            for name in lock['tools']:
                shutil.copyfile(existing / 'bin' / name, stage / 'bin' / name)
            shutil.copytree(existing / 'lib/clang', stage / 'lib/clang')
        else:
            extract(spec, lock['tools'], stage)
        (stage / 'receipt.json').write_text(json.dumps(inventory(stage, lock, target), sort_keys=True), encoding='ascii')
        try:
            stage.rename(folder)
        except FileExistsError:
            verify(folder, lock, target)
    return folder


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--from', dest='existing', type=Path, help='reuse an exact local release for development')
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('Windows only')
    print((install(ROOT, args.existing) / 'bin').as_posix())
