"""Management CLI. Unsupported execution returns 3; malformed inputs return 2."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from ps3native.catalog import digest, inventory
from ps3native.preparation import dependency, prepare
from ps3native.session import bind, build_native, run

ROOT = Path(__file__).resolve().parents[2]


def atomic_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, name = tempfile.mkstemp(prefix='.pending-', dir=path.parent)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8') as stream:
            json.dump(value, stream, ensure_ascii=False, indent=2)
            stream.write('\n')
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(name, path)
    finally:
        Path(name).unlink(missing_ok=True)


def main(argv=None):
    parser = argparse.ArgumentParser(prog='ps3-native', description='PS3 AOT content manager; original XMB support is pending.')
    parser.add_argument('--catalog', type=Path, default=ROOT / '.local/catalog')
    sub = parser.add_subparsers(dest='command', required=True)
    for command in ('inspect', 'import', 'prepare', 'run'):
        p = sub.add_parser(command)
        p.add_argument('source', nargs='?', type=Path)
        if command == 'run':
            p.add_argument('--enter-button', choices=['cross', 'circle'], help='Explicit confirmation-button preference')
            p.add_argument('--product-mode', choices=['factory-inactive'], help='Declare factory service mode inactive in the virtual session; not a physical PS3 measurement')
            p.add_argument('--appliance-profile', choices=['cex-br-13-6'], help='Declare an offline virtual PS Code class; does not provide unique identity or authentication')
            p.add_argument('--experimental-sm-boot', action='store_true', help='VSH-only diagnostic with unverified System Manager reference values and separate local state')
            p.add_argument('--experimental-memory-boot', action='store_true', help='Explicit VSH-only 240 MiB reference quota; requires experimental SM boot')
            p.add_argument('--experimental-product-mode', action='store_true', help='VSH-only diagnostic with unverified product-mode byte 0xFF, separate state and a 20-second limit; requires experimental SM boot')
            p.add_argument('--experimental-pause-threads', action='store_true', help='VSH-only diagnostic: suspend threads at unimplemented service entries without returning results; separate state, at most 20 seconds, requires experimental SM boot')
            p.add_argument('--virtual-storage', action='store_true', help='Explicit virtual hardware: persistent FAT16 images for writable flash, separate from original state')
            p.add_argument('--virtual-flash', action='store_true', help='Use writable flash FAT16 images while retaining the current users, HDD and saves')
        if command in ('prepare', 'run'):
            p.add_argument('--fixture', choices=['ppu', 'spu'])
            p.add_argument('--build-dir', type=Path, default=ROOT / 'build')
        if command == 'prepare':
            p.add_argument('--cache', type=Path, default=ROOT / '.local/prepared')
            p.add_argument('--elf', type=Path)
            p.add_argument('--aot-dir', type=Path)
            p.add_argument('--bind-native', action='store_true')
            p.add_argument('--build-native', action='store_true')
            p.add_argument('--dev-flash', type=Path, help='Bind an extracted original firmware directory by content hash, read-only')
    sub.add_parser('system')
    args = parser.parse_args(argv)
    try:
        if getattr(args, 'dev_flash', None) is not None and not (args.bind_native or args.build_native):
            raise ValueError('--dev-flash requires --bind-native or --build-native')
        if args.command == 'system':
            print(json.dumps({'runnable': False, 'blocker': 'Original VSH/XMB loading, PRX dependency binding and system/game lifecycle are not implemented.'}))
            return 3
        if getattr(args, 'fixture', None):
            if getattr(args, 'virtual_flash', False):
                raise ValueError('Virtual flash requires a bound original session')
            if getattr(args, 'product_mode', None) is not None:
                raise ValueError('Virtual product mode requires a bound original session')
            if getattr(args, 'appliance_profile', None) is not None:
                raise ValueError('Virtual appliance profile requires a bound original session')
            if any(getattr(args, name, False) for name in ('experimental_sm_boot', 'experimental_memory_boot', 'experimental_product_mode', 'experimental_pause_threads', 'virtual_storage')):
                raise ValueError('Experimental System Manager boot requires a bound original VSH')
            if args.source:
                raise ValueError('Fixture mode does not accept user content')
            build = args.build_dir.resolve()
            if args.command == 'prepare':
                # CMake owns compiler/tool/input dependencies and incremental invalidation.
                return subprocess.run(['cmake', '--build', str(build), '--config', 'Release',
                                       '--target', f'ps3-native-{args.fixture}'], check=False).returncode
            dependency(ROOT)
            receipt = json.loads((build / 'tests/generated/fixture.json').read_text(encoding='utf-8'))
            for name, expected in receipt['artifacts'].items():
                if Path(name).name != name or digest(build / 'tests/generated' / name) != expected:
                    raise ValueError('Fixture artifacts changed; rebuild before running')
            exe = build / 'tests' / f'ps3-native-{args.fixture}'
            if os.name == 'nt':
                exe = exe.with_suffix('.exe')
            if not exe.is_file():
                raise ValueError('Fixture is not built; run prepare --fixture first')
            command = [str(exe)]
            if args.fixture == 'ppu':
                command.append(str(build / 'tests/generated/ppu.elf'))
            return subprocess.run(command, timeout=30, check=False).returncode
        if args.source is None:
            raise ValueError('A content path or explicit --fixture is required')
        # Reject output within originals before writing catalog files.
        source = args.source.resolve(strict=True)
        if args.command == 'import' and (source == args.catalog.resolve() or source in args.catalog.resolve().parents):
            raise ValueError('Catalog must be outside the original content')
        result = inventory(args.source)
        if args.command == 'import':
            atomic_json(args.catalog / (result['id'] + '.json'), result)
        elif args.command == 'prepare':
            if args.bind_native or args.build_native:
                if not args.elf or not args.aot_dir:
                    raise ValueError('--bind-native requires --elf and --aot-dir')
                operation = build_native if args.build_native else bind
                result = operation(ROOT, result, args.elf, args.aot_dir, args.build_dir.resolve(), dev_flash=args.dev_flash)
                print(json.dumps(result, ensure_ascii=True, indent=2))
                return 0
            result = prepare(ROOT, result, args.cache)
            print(json.dumps(result, ensure_ascii=True, indent=2))
            return 3 if not result['runnable'] else 0
        elif args.command == 'run':
            receipt_path = args.build_dir / 'module/receipt.json'
            if receipt_path.is_file() and json.loads(receipt_path.read_text(encoding='utf-8'))['original_id'] == result['id']:
                result = run(ROOT, result, args.build_dir.resolve(), enter_button=args.enter_button,
                             experimental_sm_boot=args.experimental_sm_boot,
                             experimental_memory_boot=args.experimental_memory_boot,
                             experimental_product_mode=args.experimental_product_mode, product_mode=args.product_mode,
                             appliance_profile=args.appliance_profile,
                             experimental_pause_threads=args.experimental_pause_threads, virtual_storage=args.virtual_storage,
                             virtual_flash=args.virtual_flash)
                print(json.dumps(result, ensure_ascii=True, indent=2))
                return result['exit'] if not result['stop'] else 3
            result['blocker'] = 'No hash-bound native module prepared for this input revision.'
            print(json.dumps(result, ensure_ascii=True, indent=2))
            return 3
        print(json.dumps(result, ensure_ascii=True, indent=2))
        return 0
    except (OSError, ValueError, KeyError, UnicodeError, struct.error, subprocess.SubprocessError) as exc:
        print(f'ps3-native: {exc}', file=sys.stderr)
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
