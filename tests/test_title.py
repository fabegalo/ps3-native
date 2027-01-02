"""Release-path contracts: title profiles, input recipes, user data management and updates."""
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'src'))
sys.path.insert(0, str(ROOT / 'scripts'))
from ps3native import manage, title  # noqa: E402
import update  # noqa: E402
import compute_version  # noqa: E402
import verify_package  # noqa: E402
import bootstrap_qt  # noqa: E402

SHA = re.compile(r'[0-9a-f]{64}')


def make_sfo(fields):
    """A PARAM.SFO with UTF-8 string fields (own fixture, no original bytes)."""
    keys, values, entries = b'', b'', b''
    for name, value in fields.items():
        data = value.encode() + b'\0'
        entries += struct.pack('<HHIII', len(keys), 0x204, len(data), len(data), len(values))
        keys += name.encode() + b'\0'
        values += data
    start = 20 + len(entries)
    return struct.pack('<4s4I', b'\0PSF', 0x101, start, start + len(keys), len(fields)) + entries + keys + values


def spu_elf(body):
    """A minimal big-endian ELF32 whose section table ends the image (as spu_parts measures it)."""
    header = bytearray(52)
    header[:6] = b'\x7fELF\x01\x02'
    struct.pack_into('>I', header, 32, 52 + len(body))
    struct.pack_into('>H', header, 48, 1)
    return bytes(header) + body + bytes(40)


class Profiles(unittest.TestCase):
    def test_profiles_hold_only_identities_and_options(self):
        loaded = list(title.profiles())
        self.assertGreaterEqual(len(loaded), 2)
        for profile in loaded:
            text = json.dumps(profile)
            # No local paths, user names or drive letters leak from the maintainer's machine.
            self.assertNotRegex(text, r'[A-Za-z]:\\\\|/Users/|\\\\Users\\\\|\.local')
            self.assertRegex(profile['original']['self_sha256'], SHA)
            self.assertRegex(profile['firmware']['sha256'], SHA)
            self.assertEqual(sum(m['role'] == 'primary' for m in profile['modules']), 1)
            for module in profile['modules']:
                self.assertRegex(module['sha256'], SHA)
                self.assertRegex(module['name'], r'^[A-Za-z0-9_]+\.prx$')  # the guest name derives from it
                if 'guest' in module:
                    self.assertRegex(module['guest'], r'^/dev_flash/(sys/external|sys/internal|vsh/module)/'
                                     + re.escape(Path(module['name']).stem) + r'\.sprx$')
            for item in profile['spu']['inputs']:
                self.assertRegex(item['sha256'], SHA)
                if 'literal' in json.dumps(item.get('extract', {})):
                    self.assertLessEqual(len(json.dumps(item['extract'])), 2200)


class Recipes(unittest.TestCase):
    def test_rebuild_slice_frame_concat_literal(self):
        blobs = {'a': bytes(range(64))}
        self.assertEqual(title.rebuild({'source': 'a', 'offset': 4, 'size': 4}, blobs), bytes([4, 5, 6, 7]))
        framed = title.rebuild({'source': 'a', 'offset': 0, 'size': 2, 'frame': 'aabbcc', 'at': 1}, blobs)
        self.assertEqual(framed, b'\xaa\x00\x01\xbb\xcc')
        joined = title.rebuild({'concat': [{'literal': 'ff'}, {'source': 'a', 'offset': 63, 'size': 1}]}, blobs)
        self.assertEqual(joined, b'\xff\x3f')
        self.assertEqual(title.recipe_sources({'concat': [{'literal': '00'}, {'source': 'a', 'offset': 0, 'size': 1}]}), {'a'})

    def test_rebuild_refuses_bad_ranges_and_large_literals(self):
        blobs = {'a': bytes(8)}
        for recipe in ({'source': 'a', 'offset': 6, 'size': 4}, {'source': 'a', 'offset': 0, 'size': 0},
                       {'source': 'a', 'offset': 0, 'size': 1, 'frame': '00' * 5000, 'at': 0},
                       {'literal': '00' * 1025}):
            with self.assertRaises(ValueError):
                title.rebuild(recipe, blobs)
        with self.assertRaises(KeyError):
            title.rebuild({'source': 'missing', 'offset': 0, 'size': 1}, blobs)

    def test_spu_parts_splits_concatenated_images(self):
        first, second = spu_elf(b'one!'), spu_elf(b'second!!')
        self.assertEqual(title.spu_parts(first + second), [first, second])
        self.assertIsNone(title.spu_parts(first + b'tail'))

    def test_named_inputs_take_the_profile_name_and_verify_content(self):
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            source = directory / '1234-user-name.prx'
            source.write_bytes(b'module')
            sha = hashlib.sha256(b'module').hexdigest()
            target = title.named(directory / 'data', sha, source, 'libown.prx')
            self.assertEqual((target.name, target.read_bytes()), ('libown.prx', b'module'))
            self.assertEqual(title.named(directory / 'data', sha, source, 'libown.prx'), target)
            guest = title.named(directory / 'data', sha, source, 'dev_flash/sys/internal/own.sprx')
            self.assertEqual(guest.parts[-4:], ('dev_flash', 'sys', 'internal', 'own.sprx'))
            for bad in ('../escape.prx', '/absolute.prx'):
                with self.assertRaises(ValueError):
                    title.named(directory / 'data', sha, source, bad)
            with self.assertRaises(ValueError):
                title.named(directory / 'data', '0' * 64, source, 'other.prx')

    def test_profile_options_keep_only_profile_programs(self):
        sys.path.insert(0, str(ROOT / 'scripts'))
        from title_profile import keep_programs
        a, b, gone = 'a' * 64, 'b' * 64, 'c' * 64
        options = keep_programs(dict(
            extra_funcs=[f'spu_{a}=0x10', f'spu_{gone}=0x20'], handled={gone: 'x'},
            code_variants=dict(schema_version=1, variants=[dict(owner_sha256=a, variant_sha256=b),
                                                           dict(owner_sha256=gone, variant_sha256=b)]),
            external_calls=dict(schema_version=1, calls=[dict(caller_sha256=a, target=16, provider_sha256s=[b, gone]),
                                                         dict(caller_sha256=gone, target=16, provider_sha256s=[a])])),
            {f'spu_{a}', f'spu_{b}'})
        self.assertEqual(options['extra_funcs'], [f'spu_{a}=0x10'])
        self.assertEqual(options['handled'], {})
        self.assertEqual(options['code_variants']['variants'], [dict(owner_sha256=a, variant_sha256=b)])
        self.assertEqual(options['external_calls']['calls'], [dict(caller_sha256=a, target=16, provider_sha256s=[b])])
        with self.assertRaisesRegex(ValueError, 'Missing SPU code variant'):
            keep_programs(dict(code_variants=options['code_variants']), {f'spu_{a}'})
        with self.assertRaisesRegex(ValueError, 'Missing SPU call provider'):
            keep_programs(dict(external_calls=options['external_calls']), {f'spu_{a}'})

    def test_play_requires_chosen_console_preferences(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as directory, \
                mock.patch.object(title, 'prepared', return_value=({'build': directory}, {})), \
                mock.patch.object(title, 'run', return_value={'exit': 0}) as run:
            data = Path(directory)
            with self.assertRaises(title.Blocked) as blocked:
                title.play(ROOT, data, data)
            self.assertEqual([m['name'] for m in blocked.exception.result['missing']], ['pad_rumble', 'magnetometer'])
            run.assert_not_called()
            manage.set_setting(data, 'pad_rumble', 'on')
            manage.set_setting(data, 'magnetometer', 'off')
            with self.assertRaises(title.Blocked) as blocked:
                title.play(ROOT, data, data)
            self.assertEqual([m['name'] for m in blocked.exception.result['missing']], ['user'])
            run.assert_not_called()
            manage.create_user(data, 'Player')
            self.assertEqual(title.play(ROOT, data, data), {'exit': 0})

    def test_original_ui_session_needs_explicit_offline_configuration(self):
        from unittest import mock
        profile = next(p for p in title.profiles() if p.get('ui_service'))
        ui = profile['ui_service']
        missing = title.missing_inputs(profile, {}, profile['firmware']['sha256'])
        self.assertTrue({ui['sha256'], ui['self_sha256']} <= {m['sha256'] for m in missing})
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(title, 'run') as run:
            data = Path(directory)
            record = dict(build=directory, profile=profile['id'])
            manage.set_setting(data, 'pad_rumble', 'on')
            manage.set_setting(data, 'magnetometer', 'off')
            manage.create_user(data, 'Player')
            with mock.patch.object(title, 'prepared', return_value=(record, {})):
                with self.assertRaises(title.Blocked):
                    title.play(ROOT, data, data)
                run.assert_not_called()
                with self.assertRaises(ValueError):
                    manage.set_setting(data, 'appliance_profile', 'unknown')
                manage.set_setting(data, 'appliance_profile', 'cex-br-13-6')
                title.play(ROOT, data, data)
                run.assert_called_once_with(ROOT, {}, data, interactive=True, appliance_profile='cex-br-13-6',
                                            virtual_flash=True, product_mode='factory-inactive')
                manage.set_setting(data, 'appliance_profile', 'off')
                with self.assertRaises(title.Blocked):
                    title.play(ROOT, data, data)

    def test_missing_inputs_name_each_module_once(self):
        profile = {'ppu': {'name': 'EBOOT.elf', 'sha256': 'p' * 64},
                   'modules': [{'name': 'liba.prx', 'sha256': 'a' * 64, 'firmware': {'name': 'PS3UPDAT.PUP', 'sha256': 'u' * 64}},
                               {'name': 'libb.prx', 'sha256': 'b' * 64, 'firmware': {'name': 'PS3UPDAT.PUP', 'sha256': 'u' * 64}}],
                   'spu': {'inputs': []}}
        missing = title.missing_inputs(profile, {'a' * 64: Path('a')}, 'u' * 64)
        self.assertEqual([m['name'] for m in missing], ['EBOOT.elf', 'libb.prx'])
        self.assertIn('decrypted', missing[1]['hint'])

    def test_match_requires_the_original_self_hash(self):
        profile = next(title.profiles())
        with tempfile.TemporaryDirectory() as directory:
            game = Path(directory) / 'PS3_GAME'
            (game / 'USRDIR').mkdir(parents=True)
            (game / 'PARAM.SFO').write_bytes(make_sfo({'TITLE_ID': profile['title_id'], 'APP_VER': profile['app_version']}))
            (game / profile['original']['self']).parent.mkdir(parents=True, exist_ok=True)
            (game / profile['original']['self']).write_bytes(b'not the original')
            self.assertEqual(title.game_root(Path(directory)), game.resolve())
            metadata, matched = title.match(game)
            self.assertEqual(metadata['TITLE_ID'], profile['title_id'])
            self.assertIsNone(matched)
            self.assertEqual(manage.identify(Path(directory))['status'], 'unsupported')


class UserData(unittest.TestCase):
    def test_users_settings_saves_and_trophies(self):
        with tempfile.TemporaryDirectory() as directory:
            data = Path(directory)
            user = manage.create_user(data, 'Player')
            self.assertEqual(user['id'], '00000001')
            self.assertEqual(manage.settings(data)['user'], '00000001')
            self.assertEqual(manage.create_user(data, 'Second')['id'], '00000002')
            self.assertEqual(manage.settings(data)['user'], '00000001')  # the selection is kept
            self.assertEqual(manage.set_setting(data, 'pad_rumble', 'off')['pad_rumble'], 'off')
            for key, value in (('pad_rumble', 'maybe'), ('user', '00000099'), ('unknown', 'on')):
                with self.assertRaises(ValueError):
                    manage.set_setting(data, key, value)
            with self.assertRaises(ValueError):
                manage.create_user(data, ' padded ')

            def native_state(user, name, title_text):
                raw = bytearray(1636)
                raw[:20] = b'PS3NSAV1' + struct.pack('>III', user, 1552, 1)
                raw[20:20 + len(name)] = name.encode()
                raw[52:52 + len(title_text)] = title_text.encode()
                raw[1604:] = hashlib.sha256(raw[:1604]).digest()
                return bytes(raw)

            save = data / 'state/dev_hdd0/.native-savedata/00000001/TEST00001-SAVE'
            (save / 'data').mkdir(parents=True)
            (save / 'state.bin').write_bytes(native_state(1, 'TEST00001-SAVE', 'Own save'))
            (save / 'data/file-DATA.BIN').write_bytes(b'progress-1')
            listed = manage.saves(data)['saves']
            self.assertEqual([(s['directory'], s['title']) for s in listed], [('TEST00001-SAVE', 'Own save')])
            archive = data / 'save.zip'
            manage.export_save(data, '00000001', 'TEST00001-SAVE', archive)
            (save / 'data/file-DATA.BIN').write_bytes(b'progress-2')
            restored = manage.import_save(data, '00000001', archive)
            self.assertEqual((save / 'data/file-DATA.BIN').read_bytes(), b'progress-1')
            self.assertEqual((Path(restored['backup']) / 'data/file-DATA.BIN').read_bytes(), b'progress-2')
            with self.assertRaisesRegex(ValueError, 'this user'):
                manage.import_save(data, '00000002', archive)

            for members in ({'../evil/state.bin': b''}, {'A/state.bin': b'', 'B/state.bin': b''}, {'A/DATA.BIN': b''},
                            {'A/state.bin': native_state(1, 'B', 'x')}, {'A/state.bin': native_state(1, 'A', 'x')[:-1] + b'!'}):
                bad = data / 'bad.zip'
                with zipfile.ZipFile(bad, 'w') as output:
                    for name, body in members.items():
                        output.writestr(name, body)
                with self.assertRaises(ValueError):
                    manage.import_save(data, '00000001', bad)

            trophy = data / 'state/dev_hdd0/.native-trophies/00000001/NPWR99999_00'
            trophy.mkdir(parents=True)
            body = bytearray(64 + 8 * 3)
            body[:8], body[8:17] = b'PS3NTRP2', b'NPWR99999'
            struct.pack_into('>I', body, 56, 3)
            struct.pack_into('>Q', body, 72, 1)
            (trophy / 'state.bin').write_bytes(body)
            self.assertEqual([(s['np_comm_id'], s['unlocked'], s['total']) for s in manage.trophies(data)['sets']],
                             [('NPWR99999', 1, 3)])

    def test_prepared_titles_report_builds_from_another_runtime(self):
        from ps3native.catalog import digest
        from ps3native.dependency import dependency
        _, lock = dependency(ROOT)
        sources = ('src/ps3native/session.py', 'src/ps3native/codegen.py')
        with tempfile.TemporaryDirectory() as directory:
            data = Path(directory)
            (data / 'titles').mkdir()
            for name in ('current', 'upstream', 'source', 'incomplete'):
                build = data / 'builds' / name
                (build / 'module').mkdir(parents=True)
                (data / 'titles' / (name + '.json')).write_text(json.dumps(dict(
                    original_id=name, title_id=name.upper(), title=name, profile='p', game=str(data / name),
                    prepared_at=1, build=str(build))), encoding='utf-8')
                if name == 'incomplete':
                    continue
                receipt = dict(schema=2, upstream=lock, guard_sha256=digest(ROOT / 'src/native_guard.cpp'),
                               own_sources={p: digest(ROOT / p) for p in sources})
                if name == 'upstream':
                    receipt['upstream'] = {**lock, 'commit': '0' * 40}
                if name == 'source':
                    receipt['own_sources']['src/ps3native/session.py'] = '0' * 64
                (build / 'module/receipt.json').write_text(json.dumps(receipt), encoding='utf-8')
            listed = {t['original_id']: t for t in manage.prepared_titles(ROOT, data)['titles']}
            self.assertEqual({n: (t['complete'], t['valid'], bool(t['stale'])) for n, t in listed.items()},
                             {'current': (True, True, False), 'upstream': (True, False, True),
                              'source': (True, False, True), 'incomplete': (False, False, False)})
            self.assertIn('prepare the module again', listed['upstream']['stale'])

    def test_clear_touches_only_rebuildable_areas(self):
        with tempfile.TemporaryDirectory() as directory:
            data = Path(directory)
            for part in ('builds/x', 'session/y', 'state/dev_hdd0', 'catalog'):
                (data / part).mkdir(parents=True)
            manage.clear(data, 'preparations')
            self.assertFalse((data / 'builds').exists())
            self.assertTrue((data / 'state/dev_hdd0').is_dir() and (data / 'catalog').is_dir())
            for area in ('console', 'library', 'everything'):
                with self.assertRaises(ValueError):
                    manage.clear(data, area)


class Release(unittest.TestCase):
    def test_computed_version_follows_x360_rules_from_the_baseline(self):
        def expect_error(function, text):
            with self.assertRaises(ValueError) as caught:
                function()
            self.assertIn(text, str(caught.exception))
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)

            def git(*args):
                return subprocess.run(['git', '-C', str(repo), '-c', 'user.name=test', '-c', 'user.email=test@example.invalid',
                                       '-c', 'commit.gpgsign=false', *args], check=True, capture_output=True, text=True).stdout.strip()

            def commit(message, expected, baseline=None):
                git('commit', '-q', '--allow-empty', '-m', message)
                version = compute_version.compute(repo, baseline=baseline)
                assert version == expected, f'after {message.splitlines()[0]!r}: expected {expected}, got {version}'

            git('init', '-q')
            for message, expected in [
                    ('chore: initial layout', '0.0.0'), ('feat(core): first feature', '0.1.0'), ('fix: repair', '0.1.1'),
                    ('perf(launch): faster', '0.1.2'), ('docs: notes', '0.1.2'), ('Update readme', '0.1.2'),
                    ('fix:missing space is not conventional', '0.1.2'), ('Feat: wrong case is not conventional', '0.1.2'),
                    ('feat: second feature', '0.2.0'), ('fix(ui): after feature', '0.2.1'),
                    ('feat(api)!: breaking while major is zero', '0.3.0'),
                    ('refactor: footer breaking\n\nBREAKING CHANGE: changed contract', '0.4.0'),
                    ('chore: stabilize\n\nRelease-As: 1.0.0', '1.0.0'), ('fix: after stable', '1.0.1'),
                    ('feat!: breaking after stable', '2.0.0'), ('test: footer mention\n\nmentions BREAKING CHANGE: inline only', '2.0.0')]:
                commit(message, expected)
            git('checkout', '-q', '-b', 'side')
            commit('feat: on side branch', '2.1.0')
            git('checkout', '-q', '-')
            commit('fix: on main', '2.0.1')
            git('merge', '-q', '--no-ff', 'side', '-m', "Merge branch 'side'")
            assert compute_version.compute(repo, baseline=None) in ('2.1.1', '2.1.0'), 'a merge replays both parents once'
            # A release published before the computation is the baseline: its commit keeps that version.
            baseline = (git('rev-parse', 'HEAD'), (0, 1, 0))
            assert compute_version.compute(repo, baseline=baseline) == '0.1.0'
            commit('fix: after the published release', '0.1.1', baseline)
            commit('feat: next feature', '0.2.0', baseline)
            expect_error(lambda: compute_version.compute(repo, 'HEAD~3', baseline), 'does not descend from the baseline')
            git('commit', '-q', '--allow-empty', '-m', 'chore: go back\n\nRelease-As: 0.1.5')
            expect_error(lambda: compute_version.compute(repo, baseline=baseline), 'does not advance')
            # A checkout builds the computed version marked -dev (0.0.0-dev without this project's history,
            # as x360-native does); CI and packages build the VERSION they wrote.
            assert compute_version.current(repo) == '0.0.0-dev'
            (repo / 'VERSION').write_text('9.9.9-ci.1\n', encoding='utf-8')
            assert compute_version.current(repo) == '9.9.9-ci.1'

    def test_published_release_is_the_baseline(self):
        published, version = compute_version.BASELINE
        tag = subprocess.run(['git', '-C', str(ROOT), 'rev-parse', '--verify', '-q', 'v0.1.0-preview.1^{commit}'],
                             capture_output=True, text=True)
        self.assertEqual((tag.stdout.strip(), version), (published, (0, 1, 0)), 'the baseline must be the published v0.1.0-preview.1')
        self.assertEqual(compute_version.compute(ROOT, published), '0.1.0')
        self.assertRegex(compute_version.compute(ROOT), r'^0\.[1-9][0-9]*\.[0-9]+$')
        # Every consumer computes the version or reads the VERSION that CI or a package wrote.
        tracked = subprocess.run(['git', '-C', str(ROOT), 'ls-files', 'VERSION'], capture_output=True, text=True, check=True)
        self.assertEqual(tracked.stdout, '', 'VERSION is written by CI and packages, never tracked')
        self.assertIn('scripts/compute_version.py" --current', (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8'))
        self.assertIn('compute_version.current()', (ROOT / 'scripts/package.py').read_text(encoding='utf-8'))

    def test_packages_keep_user_data_outside_themselves(self):
        import os
        from unittest import mock
        from ps3native.paths import data_dir
        # Restoring the process environment can drop empty Git config values on Windows.
        with tempfile.TemporaryDirectory() as directory, mock.patch('os.environ', dict(os.environ)):
            os.environ.pop('PS3_NATIVE_DATA_DIR', None)
            root = Path(directory)
            self.assertEqual(data_dir(root), root / '.local')
            (root / 'package-manifest.json').write_text('{}', encoding='utf-8')
            self.assertFalse(data_dir(root).is_relative_to(root))
            self.assertEqual(data_dir(root).name, 'ps3-native')
            os.environ['PS3_NATIVE_DATA_DIR'] = str(root / 'chosen')
            self.assertEqual(data_dir(root), root / 'chosen')

    def test_update_channels_nest(self):
        releases = [{'tag_name': 'v0.1.0'}, {'tag_name': 'v0.2.0-beta.1'}, {'tag_name': 'v0.2.0-preview.3'},
                    {'tag_name': 'v0.3.0', 'draft': True}, {'tag_name': 'nonsense'}]
        expected = {'stable': '0.1.0', 'beta': '0.2.0-beta.1', 'alpha': '0.2.0-beta.1', 'preview': '0.2.0-beta.1'}
        for wanted, version in expected.items():
            latest, newer = update.newest(releases, '0.1.0-preview.1', wanted)
            self.assertEqual(latest['version'], version, wanted)
            self.assertTrue(newer)
        self.assertEqual(update.newest(releases, '0.2.0', 'beta')[1], False)
        self.assertLess(update.parse('0.1.0-preview.9'), update.parse('0.1.0-alpha.1'))
        # Development and CI builds precede every release of their version and follow preview.
        self.assertLess(update.parse('0.2.0-ci.7'), update.parse('0.2.0-preview.1'))
        self.assertLess(update.parse('0.2.0-dev'), update.parse('0.2.0'))
        self.assertIsNone(update.parse('1.0.0-dev.1'))
        self.assertEqual(update.channel('0.2.0-dev'), 'preview')
        self.assertEqual(update.channel('0.2.0-ci.7'), 'preview')

    def test_launcher_qt_kits_and_sources(self):
        lock = json.loads((ROOT / 'scripts/qt.lock.json').read_bytes())
        pins = json.loads((ROOT / 'deps.lock.json').read_bytes())['release_tools']['qt_sources']
        self.assertEqual(set(pins), {'qtbase', 'qtdeclarative', 'qtsvg', 'qtimageformats'})
        self.assertEqual(set(lock['kits']), {'windows-x64', 'windows-arm64', 'linux-x64', 'linux-arm64', 'macos'})
        for target, kit in lock['kits'].items():
            self.assertEqual(set(kit), set(pins) | ({'icu'} if target.startswith('linux-') else set()))
            for entry in kit.values():
                self.assertGreater(entry['size'], 0)
                self.assertTrue(SHA.fullmatch(entry['sha256']))
                self.assertTrue(entry['url'].startswith('https://download.qt.io/'))
        for module, entry in pins.items():
            self.assertTrue(entry['url'].endswith(f"/{module}-everywhere-src-{lock['version']}.tar.xz"))
            self.assertTrue(SHA.fullmatch(entry['sha256']))
        with self.assertRaisesRegex(ValueError, 'Qt version differs'):
            verify_package.verify_qt(ROOT, {'qt_version': '0.0.0'})

    def test_qt_cache_rejects_corruption(self):
        with tempfile.TemporaryDirectory() as folder:
            kit = Path(folder) / 'qt.7z'
            entry = dict(url='https://download.qt.io/qt.7z', size=3, sha256=hashlib.sha256(b'abc').hexdigest())
            kit.write_bytes(b'abc')
            self.assertEqual(bootstrap_qt.archive(entry, kit.parent, offline=True), kit)
            kit.write_bytes(b'abd')
            with self.assertRaisesRegex(SystemExit, 'SHA-256 mismatch'):
                bootstrap_qt.archive(entry, kit.parent, offline=True)

    def test_package_policy_refuses_console_content(self):
        for suffix in ('.self', '.sprx', '.prx', '.elf', '.pup', '.sfo', '.trp', '.pkg'):
            self.assertIn(suffix, verify_package.FORBIDDEN_SUFFIXES)
        for part in ('dev_hdd0', 'dev_flash', 'savedata', 'state', 'firmware'):
            self.assertIn(part, verify_package.FORBIDDEN_PARTS)
        for magic in (b'SCE\0', b'SCEUF', b'\0PSF', b'\x7fELF\x01\x02', b'\x7fELF\x02\x02'):
            self.assertTrue(any(magic.startswith(m) for m in verify_package.FORBIDDEN_MAGIC))


if __name__ == '__main__':
    unittest.main()
