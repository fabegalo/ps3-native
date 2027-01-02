"""Verify a staged or extracted release package against its package-manifest.json.

Checks the exact file set and SHA-256 of every file, confined links, executable
architectures, the version, the exported ps3recomp tree, and that no PS3 game, firmware,
decrypted module, save, trophy, cache or generated translation is present (by name and
by magic number). Python bytecode caches are ignored.
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import struct
import sys

MACHINES = {'windows-x64': ('pe', 0x8664), 'windows-arm64': ('pe', 0xaa64),
            'linux-x64': ('elf', 62), 'linux-arm64': ('elf', 183),
            'macos-x64': ('macho', 0x01000007), 'macos-arm64': ('macho', 0x0100000c)}
# Cartridge, disc, firmware and save formats, and folders that only hold local user data.
# '.md' is also Markdown: such a file is refused when it holds binary data (a cartridge dump).
# PS3 games, firmware, decrypted modules, saves, trophies and local data never ship.
FORBIDDEN_SUFFIXES = {'.self', '.sprx', '.prx', '.elf', '.pup', '.pkg', '.iso', '.sfo', '.trp', '.rap', '.edat',
                      '.sdat', '.bin', '.dat', '.bak', '.log'}
FORBIDDEN_PARTS = {'.local', 'content', 'firmware', '.git', 'aot', 'state', 'catalog', 'dev_hdd0', 'dev_hdd1',
                   'dev_flash', 'dev_flash2', 'dev_flash3', 'savedata', 'trophy', 'prepared', 'builds'}
# Magic numbers of PS3 SELF/SPRX, PUP, PKG, PARAM.SFO and big-endian (PPU/SPU) ELF images.
FORBIDDEN_MAGIC = (b'SCE\0', b'SCEUF', b'\x7fPKG', b'\0PSF', b'\x7fELF\x01\x02', b'\x7fELF\x02\x02')
REQUIRED = ['VERSION', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'README.md', 'README.pt-BR.md', 'CMakeLists.txt',
            'deps.lock.json', 'src/ps3native/cli.py', 'scripts/update.py', 'scripts/setup-build-tools.ps1', 'external/ps3recomp/LICENSE',
            'external/ps3recomp/third_party/at3_standalone/COPYING.LGPLv2.1', 'external/ps3recomp-source.json']


def verify_ps3recomp_export(root, commit):
    """The exported ps3recomp tree holds exactly the pinned, patched files, byte for byte."""
    import sys
    sys.path.insert(0, str(root / 'src'))
    from ps3native.dependency import packaged
    lock = json.loads((root / 'deps.lock.json').read_text(encoding='utf-8'))['ps3recomp']
    if lock['commit'] != commit:
        raise ValueError('ps3recomp revision mismatch')
    packaged(root / 'external/ps3recomp', lock, root / 'external/ps3recomp-source.json')


def check_binary(path, name, target):
    kind, machine = MACHINES[target]
    with path.open('rb') as stream:
        header = stream.read(64)
        if header[:2] == b'MZ' and len(header) == 64:
            stream.seek(struct.unpack_from('<I', header, 60)[0])
            pe = stream.read(6)
            if kind != 'pe' or pe[:4] != b'PE\0\0' or struct.unpack_from('<H', pe, 4)[0] != machine:
                raise ValueError('Windows binary for another architecture: ' + name)
        elif header[:4] == b'\x7fELF':
            if kind != 'elf' or struct.unpack_from('<H', header, 18)[0] != machine:
                raise ValueError('ELF binary for another platform: ' + name)
        elif header[:4] == b'\xcf\xfa\xed\xfe':
            if kind != 'macho' or struct.unpack_from('<I', header, 4)[0] != machine:
                raise ValueError('Mach-O binary for another platform: ' + name)
        elif header[:4] == b'\xca\xfe\xba\xbe' and kind == 'macho':
            count = struct.unpack_from('>I', header, 4)[0]
            stream.seek(8)
            entries = stream.read(min(count, 16) * 20)
            if machine not in {struct.unpack_from('>I', entries, i * 20)[0] for i in range(len(entries) // 20)}:
                raise ValueError('Universal Mach-O without this platform: ' + name)
        elif kind == 'pe' and path.suffix.lower() in {'.exe', '.dll', '.pyd'}:
            raise ValueError('Invalid Windows binary: ' + name)


def verify_qt(root, manifest):
    version = json.loads((root / 'scripts/qt.lock.json').read_bytes())['version']
    if manifest.get('qt_version') != version:
        raise ValueError('Qt version differs from the lock')
    pins = json.loads((root / 'deps.lock.json').read_bytes())['release_tools']['qt_sources']
    licenses = root / 'licenses/Qt'
    sources = (licenses / 'SOURCES.txt').read_text(encoding='utf-8')
    for module, entry in pins.items():
        if (not entry['url'].endswith(f'/{module}-everywhere-src-{version}.tar.xz')
                or f"{entry['url']}\n  sha256 {entry['sha256']}" not in sources
                or not (licenses / module / 'LGPL-3.0-only.txt').is_file()
                or not (licenses / module / 'ATTRIBUTIONS.txt').is_file()):
            raise ValueError('missing or mismatched Qt source notice or license: ' + module)


def verify(root):
    root = Path(root).resolve()
    manifest = json.loads((root / 'package-manifest.json').read_text(encoding='utf-8'))
    if manifest.get('format') != 1 or manifest.get('platform') not in MACHINES:
        raise ValueError('unsupported package format or platform')
    if (root / 'VERSION').read_text(encoding='utf-8').strip() != manifest['version']:
        raise ValueError('VERSION differs from the package manifest')
    links = manifest.get('links', {})
    expected = set(manifest['files']) | set(links)
    actual = {p.relative_to(root).as_posix() for p in root.rglob('*')
              if (p.is_file() or p.is_symlink()) and '__pycache__' not in p.relative_to(root).parts}
    actual.discard('package-manifest.json')
    if actual != expected:
        raise ValueError('package files differ from the manifest: ' + ', '.join(sorted(actual ^ expected)[:10]))
    for name in REQUIRED:
        if name not in expected:
            raise ValueError('required package file missing: ' + name)
    for name in sorted(expected):
        relative = PurePosixPath(name)
        path = root / name
        if relative.is_absolute() or '..' in relative.parts or not path.resolve().is_relative_to(root):
            raise ValueError('unsafe package path: ' + name)
        lowered = {part.lower() for part in relative.parts}
        # The ps3recomp export is pinned upstream source, checked file by file below.
        upstream = relative.parts[:2] == ('external', 'ps3recomp')
        if not upstream and (relative.suffix.lower() in FORBIDDEN_SUFFIXES or lowered & FORBIDDEN_PARTS):
            raise ValueError('user content or local data in the package: ' + name)
        if name not in links:
            with path.open('rb') as stream:
                if stream.read(8).startswith(FORBIDDEN_MAGIC):
                    raise ValueError('PS3 game, firmware or module data in the package: ' + name)
        if relative.suffix.lower() == '.md' and not path.is_symlink() and b'\0' in path.read_bytes()[:65536]:
            raise ValueError('user content or local data in the package: ' + name)
        if name in links:
            if Path(links[name]).is_absolute() or not path.is_symlink() or str(path.readlink()) != links[name]:
                raise ValueError('package link missing or changed: ' + name)
            continue
        with path.open('rb') as stream:
            if hashlib.file_digest(stream, 'sha256').hexdigest() != manifest['files'][name]:
                raise ValueError('package file changed: ' + name)
        check_binary(path, name, manifest['platform'])
    verify_qt(root, manifest)
    verify_ps3recomp_export(root, manifest['ps3recomp_commit'])
    from ps3native import build_tools
    target = manifest['platform']
    version = build_tools.pin(root, target)['version']
    required = {*('tools/cmake/' + path for path in build_tools.cmake_binaries(target).values()),
                f'tools/cmake/share/{build_tools.module_dir(version)}/Modules/CMake.cmake',
                'src/ps3native/build_tools.py', 'licenses/CMake/LICENSE.rst',
                'licenses/CMake/cmcppdap/NOTICE', 'licenses/CMake/cmrapidhash/LICENSE'}
    if manifest['bundled_tools'].get('cmake') != version or not required <= set(manifest['files']):
        raise ValueError('Missing CMake binary, modules, notices or wrong version')
    if target.startswith('windows-'):
        from ps3native import llvm
        lock = llvm.pin(root)
        if 'licenses/LLVM.txt' not in expected or manifest['bundled_tools'].get('llvm') != lock['version']:
            raise ValueError('Missing LLVM license or wrong compiler version')
        llvm.verify(root / 'tools/llvm', lock, manifest['platform'])
    return manifest


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    try:
        result = verify(parser.parse_args().package)
    except (OSError, ValueError, KeyError) as error:
        print('verify-package: ' + str(error), file=sys.stderr)
        sys.exit(1)
    print(f"verified {len(result['files'])} files: ps3-native {result['version']} ({result['platform']})")
