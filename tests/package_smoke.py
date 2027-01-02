"""A release package used as a clean installation: outside the source tree, with its own
Python, CMake and Ninja, a private data folder and only owned test inputs (no game,
firmware, decrypted module or other console content).

Verifies the package, checks the version, identification, refusals and the offline update
logic with the packaged CLI, generates the project's own PPU/SPU fixture with the packaged
tools, translates its SPU code ahead of time, configures and compiles the native module
from the packaged sources (the same path a title preparation takes), binds and runs it,
optionally drives the packaged launcher offscreen, and verifies the package again to
prove nothing was written inside it.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
sys.path.insert(0, str(ROOT / 'tests'))
from verify_package import verify  # noqa: E402
from test_catalog import make_pup  # noqa: E402
from test_title import make_sfo  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('--work', type=Path, help='work folder (default: a new temporary folder)')
    parser.add_argument('--launcher', action='store_true', help='also drive the packaged launcher offscreen')
    parser.add_argument('--jobs', type=int, default=os.cpu_count() or 2)
    args = parser.parse_args()
    package = args.package.resolve()
    if package.is_relative_to(ROOT):
        parser.error('use a package installed outside the source tree')
    manifest = verify(package)
    if args.work:
        args.work.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='ps3n-package-', dir=args.work))
    data = work / 'data'
    python = package / 'tools/python/python.exe'
    python = str(python) if python.exists() else sys.executable
    env = dict(os.environ, PS3_NATIVE_DATA_DIR=str(data), PYTHONDONTWRITEBYTECODE='1', PYTHONUTF8='1')
    env['PATH'] = os.pathsep.join([str(package / 'tools/llvm/bin'), str(package / 'tools/cmake/bin'), str(package / 'tools'), env.get('PATH', '')])
    log_path = work / 'log.txt'

    def call(command, timeout=3600, code=0):
        result = subprocess.run([str(c) for c in command], cwd=work, env=env, capture_output=True, text=True, timeout=timeout)
        with log_path.open('a', encoding='utf-8') as log:
            log.write(f'$ {command}\n{result.stdout}{result.stderr}\n')
        if result.returncode != code:
            raise AssertionError(f'{command} exited {result.returncode}, expected {code}: {result.stderr[-3000:]}')
        return result

    def cli(*arguments, **options):
        return call([python, package / 'src/ps3native/cli.py', *arguments], **options)

    assert cli('--version').stdout.strip() == manifest['version']
    cmake = package / 'tools/cmake/bin' / ('cmake.exe' if os.name == 'nt' else 'cmake')
    assert call([cmake, '--version']).stdout.splitlines()[0] == 'cmake version ' + manifest['bundled_tools']['cmake']
    if os.name == 'nt':
        # Ninja calls cmcldeps.exe next to CMake for resource compilation.
        source = work / 'icon-source'
        source.mkdir()
        for asset in ('app-icon.rc', 'app-icon.ico'):
            shutil.copyfile(package / 'launcher/assets' / asset, source / asset)
        (source / 'CMakeLists.txt').write_text(
            'cmake_minimum_required(VERSION 3.25)\nproject(check_icon LANGUAGES CXX RC)\n'
            'add_library(icon OBJECT app-icon.rc)\n', encoding='utf-8')
        call([cmake, '-G', 'Ninja', '-S', source, '-B', work / 'icon-build', '-DCMAKE_CXX_COMPILER=clang-cl',
              '-DCMAKE_BUILD_TYPE=Release'], timeout=120)
        call([cmake, '--build', work / 'icon-build'], timeout=120)
    # Identification and refusals with owned inputs only.
    pup = work / 'PS3UPDAT.PUP'
    pup.write_bytes(make_pup())
    assert json.loads(cli('identify', pup).stdout)['kind'] == 'firmware'
    game = work / 'content/OWN00001/PS3_GAME'
    (game / 'USRDIR').mkdir(parents=True)
    (game / 'PARAM.SFO').write_bytes(make_sfo({'TITLE': 'Own fixture', 'TITLE_ID': 'OWN00001', 'APP_VER': '01.00'}))
    assert json.loads(cli('identify', game.parent).stdout)['status'] == 'unsupported'
    modules = work / 'modules'
    modules.mkdir()
    blocked = json.loads(cli('prepare-title', game.parent, '--modules', modules, '--firmware', pup, code=3).stdout)
    assert not blocked['prepared'] and 'not supported' in blocked['blocker'], blocked
    probe = subprocess.run([python, '-c', 'import sys; sys.path.insert(0, sys.argv[1]); from ps3native.paths import data_dir; '
                            'from pathlib import Path; print(data_dir(Path(sys.argv[2])))', package / 'src', package],
                           env={k: v for k, v in env.items() if k != 'PS3_NATIVE_DATA_DIR'}, capture_output=True, text=True, check=True)
    assert not Path(probe.stdout.strip()).is_relative_to(package), 'a package must keep user data outside itself'
    releases = work / 'releases.json'
    releases.write_text(json.dumps([{'tag_name': 'v9.0.0'}, {'tag_name': 'v9.1.0-preview.1'}]), encoding='utf-8')
    for channel, expected in [('stable', '9.0.0'), ('preview', '9.1.0-preview.1')]:
        answer = json.loads(call([python, package / 'scripts/update.py', '--channel', channel, '--releases-json', releases]).stdout)
        assert answer['latest']['version'] == expected and answer['update_available'], answer

    # The project's own fixture through the packaged toolchain: AOT, native compile, bind, run.
    fixture = work / 'fixture'
    # The embedded Python ignores the script folder (._pth), so put tests/ on the path explicitly.
    call([python, '-c', "import runpy, sys; sys.path.insert(0, sys.argv[1]); sys.argv = sys.argv[1:]; "
          "runpy.run_path(sys.argv[0] + '/generate_fixtures.py', run_name='__main__')", package / 'tests', package, fixture])
    tools = package / 'external/ps3recomp/tools'
    spu = work / 'spu'
    call([python, tools / 'wrap_spu_elf.py', fixture / 'spu.bin', '--base', '0', '--entry', '0', '--out', fixture / 'spu.elf'])
    call([python, tools / 'build_spu_workloads.py', '--input', fixture / 'ppu.elf', '--input', fixture / 'spu.elf',
          '--lifted', spu, '--out', spu / 'spu_workloads.c', '--constructor', '--merge-chunks'])
    build = work / 'build'
    compiler = ['-DCMAKE_C_COMPILER=clang-cl', '-DCMAKE_CXX_COMPILER=clang-cl'] if os.name == 'nt' else \
        ['-DCMAKE_C_COMPILER=clang', '-DCMAKE_CXX_COMPILER=clang++']
    call([cmake, '-S', package, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DPython3_EXECUTABLE={python}',
          *compiler, f'-DPS3_NATIVE_RECOMP_DIR={fixture}', f'-DPS3_NATIVE_SPU_DIR={spu}'])
    if os.name == 'nt':
        cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8')
        for lang in ('C', 'CXX'):
            value = next(line.split('=', 1)[1] for line in cache.splitlines()
                         if line.startswith(f'CMAKE_{lang}_COMPILER:'))
            assert Path(value).samefile(package / 'tools/llvm/bin/clang-cl.exe'), value
    call([cmake, '--build', build, '--target', 'ps3-native-module', '--parallel', args.jobs], timeout=7200)
    cli('prepare', fixture / 'ppu.elf', '--bind-native', '--elf', fixture / 'ppu.elf', '--aot-dir', fixture, '--build-dir', build)
    session = json.loads(cli('run', fixture / 'ppu.elf', '--build-dir', build, timeout=600).stdout)
    assert session.get('diagnostic_only') is True, session

    if args.launcher:
        executable = next(p for p in [package / 'ps3-native.exe', package / 'ps3-native',
                                      package / 'ps3-native.app/Contents/MacOS/ps3-native'] if p.exists())
        gui = dict(env, QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software', PS3_NATIVE_DATA_DIR=str(work / 'launcher'))
        if sys.platform == 'win32':
            gui['QT_QPA_FONTDIR'] = os.path.join(os.environ.get('WINDIR', r'C:\Windows'), 'Fonts')
        call([sys.executable, ROOT / 'launcher/tests/make_fixtures.py', work / 'launcher-test'])
        for imported in (True, False):  # import, then restore the persisted library
            command = [str(executable), '--automate', '--data-dir', str(work / 'launcher'), '--expect-entries', '3', '--expect-ready', '1']
            if imported:
                command += ['--import', str(work / 'launcher-test/content')]
            if not (package / 'tools/python/python.exe').exists():
                command += ['--python', python]
            result = subprocess.run(command, env=gui, capture_output=True, text=True, timeout=300)
            output = result.stdout + result.stderr
            with log_path.open('a', encoding='utf-8') as log:
                log.write(output)
            assert result.returncode == 0 and 'automation: passed' in output and 'automation: FAIL' not in output, output[-3000:]
    verify(package)  # the package folder stayed read-only in use
    print(json.dumps(dict(package=str(package), version=manifest['version'], platform=manifest['platform'],
                          work=str(work), session=session), indent=1))
    shutil.rmtree(build, ignore_errors=True)  # keep the bounded log, not the large build


if __name__ == '__main__':
    main()
