from pathlib import Path
import sys
import tempfile
import unittest
import struct
import io
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from ps3native.session import bind, run, _self_control, _user_environment


def own_self():
    elf = bytearray(120)
    elf[:6] = b'\x7fELF\2\2'
    struct.pack_into('>Q', elf, 32, 64)
    struct.pack_into('>HH', elf, 54, 56, 1)
    image = bytearray(336)
    image[:8] = b'SCE\0\0\0\0\2'; image[10:12] = b'\0\1'
    struct.pack_into('>Q', image, 16, len(image))
    struct.pack_into('>Q', image, 40, 112)
    struct.pack_into('>QIIQQ', image, 112, 0x1122334455667788, 0, 4, 0, 0)
    struct.pack_into('>QQ', image, 48, 160, 224)
    struct.pack_into('>QQ', image, 88, 288, 48)
    image[160:224] = elf[:64]; image[224:280] = elf[64:]
    struct.pack_into('>IIQ', image, 288, 1, 48, 0)
    image[304] = 0x40
    return bytes(elf), image


class SessionTests(unittest.TestCase):
    def test_receipt_checks_cross_batches_and_keep_first_failure_in_order(self):
        from ps3native.catalog import digest, verify_prepared_artifacts

        with tempfile.TemporaryDirectory() as tmp:
            files = [Path(tmp) / f'unit-{i}' for i in range(130)]
            for i, path in enumerate(files):
                path.write_bytes(bytes([i]))
            checks = {str(path): digest(path) for path in files}
            verify_prepared_artifacts(checks)
            files[-1].write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError, 'artifact changed: .*unit-129$'):
                verify_prepared_artifacts(checks)
            files[64].write_bytes(b'changed')
            files[65].unlink()
            with self.assertRaisesRegex(ValueError, 'artifact changed: .*unit-64$'):
                verify_prepared_artifacts(checks)
            files[64].write_bytes(bytes([64]))
            with self.assertRaises(FileNotFoundError):
                verify_prepared_artifacts(checks)

    def test_mapped_audio_reuses_verified_dma_without_a_service_bootstrap(self):
        import json
        from ps3native.audio_service import generate_mapped
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            receipt = {'library': '_cellAudio',
                       'key': {'source_sha256': '5ba5d0a05c98b5a000933705d2edd8c3b3dc5fec38a88c1fe11f907986a1e653'},
                       'outputs': {'relocated/sys_audio_image.bin': '8825bdf0f19ea163d19024693bb621be77a3955a62ffdb59ad7c54f6bfa370eb'}}
            (root / 'receipt.json').write_text(json.dumps(receipt))
            output = root / 'format.cpp'
            with patch('ps3native.audio_service.firmware_artifacts') as verify:
                generate_mapped(root, root, 'own_audio', output)
                verify.assert_called_once_with(root, root)
                source = output.read_text()
                self.assertIn('nullptr,0,nullptr,own_audio()', source)
                self.assertIn('0xB0704u,0xB0A2Cu', source)
                with self.assertRaisesRegex(ValueError, 'symbol'):
                    generate_mapped(root, root, 'own_audio();', output)
                receipt['library'] = 'other_library'
                (root / 'receipt.json').write_text(json.dumps(receipt))
                with self.assertRaisesRegex(ValueError, 'provider'):
                    generate_mapped(root, root, 'own_audio', output)
                verify.side_effect = ValueError('tampered original')
                with self.assertRaisesRegex(ValueError, 'tampered'):
                    generate_mapped(root, root, 'own_audio', output)
                self.assertEqual(output.read_text(), source)

    def test_audio_dma_contract_requires_both_audited_image_hashes(self):
        from ps3native.audio_service import dma_contract
        receipt = {
            'key': {'source_sha256': '5ba5d0a05c98b5a000933705d2edd8c3b3dc5fec38a88c1fe11f907986a1e653'},
            'outputs': {'relocated/sys_audio_image.bin': '8825bdf0f19ea163d19024693bb621be77a3955a62ffdb59ad7c54f6bfa370eb'},
        }
        self.assertEqual(dma_contract(receipt), (0xB0704, 0xB0A2C))
        receipt['key']['source_sha256'] = '0' * 64
        self.assertEqual(dma_contract(receipt), (0, 0))
        receipt['key']['source_sha256'] = '5ba5d0a05c98b5a000933705d2edd8c3b3dc5fec38a88c1fe11f907986a1e653'
        receipt['outputs']['relocated/sys_audio_image.bin'] = '0' * 64
        self.assertEqual(dma_contract(receipt), (0, 0))
        # The image name follows the input file name; only its bytes are audited.
        receipt['outputs'] = {'relocated/own-name_image.bin': '8825bdf0f19ea163d19024693bb621be77a3955a62ffdb59ad7c54f6bfa370eb'}
        self.assertEqual(dma_contract(receipt), (0xB0704, 0xB0A2C))
        receipt['outputs'] = {'lift/sys_audio_image.bin': '8825bdf0f19ea163d19024693bb621be77a3955a62ffdb59ad7c54f6bfa370eb'}
        self.assertEqual(dma_contract(receipt), (0, 0))
        self.assertEqual(dma_contract({}), (0, 0))

    def test_original_audio_dependency_is_shared_and_verified(self):
        import json
        from ps3native.audio_service import resolve_service
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            client = root / 'pool/client'; provider = root / 'pool/provider'
            client.mkdir(parents=True); provider.mkdir()
            client_receipt = {'library':'cellAudio', 'key': {
                'source_sha256':'1e9a8281acd1b5b75af21139a07775c5e01091452d1a8629f62ccea5129f7d70',
                'upstream_commit':'own-pin'}}
            provider_receipt = {'library':'_cellAudio', 'key': {
                'source_sha256':'5ba5d0a05c98b5a000933705d2edd8c3b3dc5fec38a88c1fe11f907986a1e653',
                'upstream_commit':'own-pin'}, 'outputs': {
                'relocated/sys_audio_image.bin':'8825bdf0f19ea163d19024693bb621be77a3955a62ffdb59ad7c54f6bfa370eb'}}
            def save():
                (client/'receipt.json').write_text(json.dumps(client_receipt))
                (provider/'receipt.json').write_text(json.dumps(provider_receipt))
            save()
            with patch('ps3native.audio_service.firmware_artifacts') as verify:
                self.assertEqual(resolve_service(root, '', []), '')
                verify.assert_not_called()
                self.assertEqual(resolve_service(root, '', [client]), str(provider.resolve()))
                self.assertEqual(verify.call_args_list[-2].args, (root,client.resolve()))
                self.assertEqual(verify.call_args_list[-1].args, (root,provider.resolve()))
                self.assertEqual(resolve_service(root, '', [client,provider]), '')
                with self.assertRaisesRegex(ValueError, 'one owner'):
                    resolve_service(root, str(provider), [client,provider])
                self.assertEqual(resolve_service(root, str(provider), [client]), str(provider.resolve()))
                provider_receipt['key']['upstream_commit'] = 'other-pin'; save()
                with self.assertRaisesRegex(ValueError, 'prepared sys_audio'):
                    resolve_service(root, '', [client])
                with self.assertRaisesRegex(ValueError, 'runtime revision'):
                    resolve_service(root, str(provider), [client])
                provider_receipt['key']['upstream_commit'] = 'own-pin'; save()
                verify.side_effect = ValueError('tampered original')
                with self.assertRaisesRegex(ValueError, 'tampered original'):
                    resolve_service(root, '', [client])
                verify.side_effect = None
                client_receipt['key']['source_sha256'] = '0'*64; save()
                with self.assertRaisesRegex(ValueError, 'client revision'):
                    resolve_service(root, '', [client])
                self.assertEqual(json.loads((client/'receipt.json').read_text()),client_receipt)
                self.assertEqual(json.loads((provider/'receipt.json').read_text()),provider_receipt)

    def test_input_preference_requires_bounded_persisted_value(self):
        from ps3native.session import _input_environment
        with tempfile.TemporaryDirectory() as tmp:
            state = Path(tmp)
            self.assertEqual(_input_environment(state), {})
            for name, variable in (('pad-rumble','PS3_PAD_RUMBLE'), ('magnetometer','PS3_MAGNETOMETER')):
                preference = state / name
                for value in (b'on', b'off'):
                    preference.write_bytes(value)
                    self.assertEqual(_input_environment(state), {variable: value.decode('ascii')})
                    self.assertEqual(preference.read_bytes(), value)
                for value in (b'', b'1', b'on\n', b'off\0', b'unknown'):
                    preference.write_bytes(value)
                    with self.assertRaises(ValueError): _input_environment(state)
                preference.unlink()

    def test_persisted_local_user_selection(self):
        with tempfile.TemporaryDirectory() as tmp:
            state = Path(tmp) / 'sessão'; state.mkdir()
            self.assertEqual(_user_environment(state), {})
            selected = state / 'current-user'
            name = state / 'dev_hdd0/home/00000001/localusername'
            name.parent.mkdir(parents=True)
            original = 'Jogador 🐦'.encode('utf-8'); name.write_bytes(original)
            selected.write_bytes(b'00000001')
            self.assertEqual(_user_environment(state), {'PS3_CURRENT_USER_ID': '00000001'})
            self.assertEqual(name.read_bytes(), original)
            for bad in (b'00000000', b'../home1', b'0000001', b'00000001\n'):
                selected.write_bytes(bad)
                with self.assertRaises(ValueError): _user_environment(state)
            selected.write_bytes(b'00000001')
            for bad in (b'', b'a'*64, b'name\0suffix', b'\xff'):
                name.write_bytes(bad)
                with self.assertRaises((ValueError, UnicodeError)): _user_environment(state)

    def test_product_mode_diagnostic_rejects_fixture(self):
        from ps3native.cli import main
        with patch('sys.stderr',new_callable=io.StringIO) as error:
            self.assertEqual(main(['run','--fixture','ppu','--experimental-product-mode']),2)
            self.assertIn('bound original VSH',error.getvalue())

    def test_thread_pause_diagnostic_rejects_fixture(self):
        from ps3native.cli import main
        with patch('sys.stderr',new_callable=io.StringIO) as error:
            self.assertEqual(main(['run','--fixture','ppu','--experimental-pause-threads']),2)
            self.assertIn('bound original VSH',error.getvalue())

    def test_original_self_control_ranges_and_pairing(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, elf = Path(tmp) / 'own.self', Path(tmp) / 'own.elf'
            executable, image = own_self(); elf.write_bytes(executable); source.write_bytes(image)
            self.assertEqual(_self_control(source, elf), '40' + '00' * 31)
            for offset, data in ((16, struct.pack('>Q', 1024 * 1024 + 1)),
                                 (88, struct.pack('>Q', 300)), (296, struct.pack('>Q', 1)),
                                 (292, struct.pack('>I', 0)), (288, struct.pack('>I', 2)),
                                 (160, b'X'), (224, b'X'), (40, struct.pack('>Q', 144))):
                bad = image.copy(); bad[offset:offset + len(data)] = data; source.write_bytes(bad)
                with self.assertRaises(ValueError): _self_control(source, elf)
            duplicate = image + image[288:336]
            struct.pack_into('>Q', duplicate, 16, len(duplicate))
            struct.pack_into('>Q', duplicate, 96, 96)
            struct.pack_into('>Q', duplicate, 296, 1)
            source.write_bytes(duplicate)
            with self.assertRaisesRegex(ValueError, 'process control flags'): _self_control(source, elf)

    def test_unaudited_trophy_reference_does_not_generate_material(self):
        from ps3native.trophy_reference import generate
        with tempfile.TemporaryDirectory() as tmp:
            source=Path(tmp)/'np_trophy_util.prx';output=Path(tmp)/'reference.cpp'
            source.write_bytes(b'own invalid reference')
            with self.assertRaisesRegex(ValueError,'revision has not been audited'):
                generate(source,output)
            self.assertFalse(output.exists())

    def test_changed_binary_or_input_is_rejected_before_process_launch(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            generation, build = root / 'aot', root / 'build'
            generation.mkdir(); build.mkdir()
            for name in ('src/native_guard.cpp', 'src/module_hooks.cpp', 'src/native_stop.cpp', 'src/native_storage.cpp', 'src/native_storage.h', 'src/native_fat.cpp', 'src/native_fat.h', 'src/native_system_manager.cpp', 'src/native_system_manager.h', 'src/native_usb.cpp', 'src/native_usb.h', 'src/native_avmanager.cpp', 'src/native_avmanager.h', 'src/native_net.cpp', 'src/native_net.h', 'src/native_scheduler.cpp', 'src/native_scheduler.h', 'src/native_rsxaudio.cpp', 'src/native_rsxaudio.h', 'src/native_sysutil.cpp', 'src/native_sysutil.h', 'src/native_resources.cpp', 'src/native_resources.h', 'src/native_trophy.cpp', 'src/native_trophy.h', 'src/ps3native/trophy_reference.py', 'src/ps3native/trophy_package.py', 'src/native_config.cpp', 'src/native_input.cpp', 'src/native_gpu_memory.cpp', 'src/native_lle.cpp', 'src/native_lle.h', 'src/native_elf_provider.h', 'src/native_service.cpp', 'src/native_service.h', 'src/native_ui.cpp', 'src/native_ui.h', 'src/ps3native/ui_service.py', 'src/ps3native/audio_service.py', 'src/ps3native/native_symbols.py', 'src/ps3native/firmware.py', 'src/ps3native/prx_identity.py', 'src/ps3native/session.py', 'cmake/NativeModule.cmake', 'cmake/WindowsCompiler.cmake', 'CMakeLists.txt', 'src/msvc_arm64_intrinsics.h', 'src/ps3native/codegen.py'):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('own contract input')
            elf = root / 'input.elf'; elf.write_bytes(b'own input')
            (generation / 'ppu_recomp.c').write_text('// own generated code')
            (build / 'CMakeCache.txt').write_text(f'PS3_NATIVE_RECOMP_DIR:PATH={generation}\n')
            import os
            exe = build / ('ps3-native-module.exe' if os.name == 'nt' else 'ps3-native-module')
            exe.write_bytes(b'not executed by this test')
            original = {'id': 'own-input', 'source': str(elf)}
            audio_input=root/'own-audio-input';audio_input.write_bytes(b'own prepared audio')
            with (build/'CMakeCache.txt').open('a') as cache:
                cache.write(f'PS3_NATIVE_AUDIO_SERVICE_DIR:PATH={root / "audio-cache"}\n')
            from ps3native.catalog import digest
            with patch('ps3native.session.firmware_artifacts', return_value={str(audio_input):digest(audio_input)}) as firmware, patch('ps3native.session.dependency', return_value=(None, {'commit': 'own-pin'})), patch('ps3native.session.subprocess.Popen') as launch:
                receipt=bind(root, original, elf, generation, build)
                firmware.assert_called_once_with(root,root/'audio-cache')
                self.assertIn(str(audio_input),receipt['generation'])
                self.assertIn('src/native_service.cpp',receipt['own_sources'])
                self.assertIn('src/native_resources.cpp',receipt['own_sources'])
                self.assertIn('cmake/WindowsCompiler.cmake', receipt['own_sources'])
                cache = build/'CMakeCache.txt'
                legacy_cache = cache.read_text()
                replay = 'src/native_spu_replay.inc'
                self.assertNotIn(replay, receipt['own_sources'])
                (root/replay).write_text('// local SPU recorder')
                cache.write_text(legacy_cache+'PS3_NATIVE_JOB_REPLAY:BOOL=ON\n')
                self.assertEqual(bind(root, original, elf, generation, build)['own_sources'][replay],
                                 digest(root/replay))
                firmware.reset_mock()
                cache.write_text(legacy_cache+'PS3_NATIVE_RESOLVED_AUDIO_SERVICE_DIR:INTERNAL=\n')
                receipt=bind(root, original, elf, generation, build)
                firmware.assert_not_called()
                self.assertNotIn(str(audio_input),receipt['generation'])
                cache.write_text(legacy_cache+f'PS3_NATIVE_RESOLVED_AUDIO_SERVICE_DIR:INTERNAL={root / "resolved-audio"}\n')
                receipt=bind(root, original, elf, generation, build)
                firmware.assert_called_once_with(root,root/'resolved-audio')
                self.assertIn(str(audio_input),receipt['generation'])
                with self.assertRaisesRegex(ValueError, 'does not match'):
                    run(root, {**original, 'id': 'different-input'}, build)
                launch.return_value.poll.return_value = 0
                launch.return_value.wait.return_value = 0
                # Replacing the mapping leaves empty Windows process variables intact.
                with patch('os.environ', {**os.environ, 'PS3_MSAA_EXPORT_DIAGNOSTIC':'rpcs3-index-order', 'PS3_MSAA_DIAGNOSTIC':'d3d12-standard-2x', 'PS3_PRODUCT_MODE':'factory-inactive', 'PS3_APPLIANCE_PROFILE':'untrusted-class', 'PS3_STORAGE_PROFILE':'virtual-fat16-v1', 'PS3_FLASH2_VOLUME':'untrusted-image', 'PS3_FLASH3_VOLUME':'untrusted-image', 'PS3_THREAD_PAUSE_DIAGNOSTIC':'unimplemented-calls', 'PS3_PRODUCT_MODE_DIAGNOSTIC':'reference-ff', 'PS3_MEMORY_BOOT_DIAGNOSTIC': 'reference', 'PS3_SM_BOOT_DIAGNOSTIC': 'reference', 'PS3_ENTER_BUTTON': 'invalid', 'SPU_FALLBACK': '1', 'PAD_SCRIPT': 'own-untrusted-input', 'D3D12_VSYNC': '0', 'PS3_BOOT_PATH': '/untrusted', 'PS3_BOOT_CONTROL': 'ff' * 32}):
                    for button in (None, 'cross', 'circle'):
                        run(root, original, build, enter_button=button)
                        env = launch.call_args.kwargs['env']
                        self.assertEqual(env.get('PS3_ENTER_BUTTON'), button)
                        self.assertEqual(env['PS3_VERBOSE'], '0')
                        self.assertEqual(env['PS3_USB_DEVICES'],'none')
                        self.assertEqual(env['PS3_BLUETOOTH_DEVICES'],'none')
                        self.assertEqual(env['PS3_VFS_DISC'],'none')
                        self.assertNotIn('PS3_DEV_FLASH',env)
                        self.assertNotIn('SPU_FALLBACK', env)
                        self.assertNotIn('PAD_SCRIPT', env)
                        self.assertNotIn('D3D12_VSYNC', env)
                        self.assertNotIn('PS3_BOOT_PATH', env)
                        self.assertNotIn('PS3_BOOT_CONTROL', env)
                        self.assertNotIn('PS3_SM_BOOT_DIAGNOSTIC', env)
                        self.assertNotIn('PS3_MSAA_DIAGNOSTIC',env)
                        self.assertNotIn('PS3_MEMORY_BOOT_DIAGNOSTIC', env)
                        self.assertNotIn('PS3_PRODUCT_MODE_DIAGNOSTIC',env)
                        self.assertNotIn('PS3_PRODUCT_MODE',env)
                        self.assertNotIn('PS3_APPLIANCE_PROFILE',env)
                        self.assertNotIn('PS3_THREAD_PAUSE_DIAGNOSTIC',env)
                        self.assertNotIn('PS3_STORAGE_PROFILE',env)
                        self.assertNotIn('PS3_FLASH2_VOLUME',env)
                        self.assertNotIn('PS3_FLASH3_VOLUME',env)
                for invalid in ('factory-active', '', True, 255):
                    with self.assertRaisesRegex(ValueError,'Virtual product mode'):
                        run(root,original,build,product_mode=invalid)
                with self.assertRaisesRegex(ValueError,'cannot be combined'):
                    run(root,original,build,product_mode='factory-inactive',experimental_product_mode=True)
                result=run(root,original,build,product_mode='factory-inactive',seconds=60)
                self.assertEqual(result['virtual_product_mode'],'factory-inactive')
                self.assertFalse(result['experimental_product_mode'])
                self.assertEqual(launch.call_args.kwargs['env']['PS3_PRODUCT_MODE'],'factory-inactive')
                self.assertEqual(launch.call_args.kwargs['cwd'],root/'.local/state')
                for invalid in ('retail', '', True, 255):
                    with self.assertRaisesRegex(ValueError,'Virtual appliance profile'):
                        run(root,original,build,appliance_profile=invalid)
                result=run(root,original,build,appliance_profile='cex-br-13-6')
                self.assertEqual(result['virtual_appliance_profile'],'cex-br-13-6')
                self.assertEqual(launch.call_args.kwargs['env']['PS3_APPLIANCE_PROFILE'],'cex-br-13-6')
                self.assertEqual(launch.call_args.kwargs['cwd'],root/'.local/state')
                state=root/'.local/state'
                saved=state/'dev_hdd0/own-save';saved.write_bytes(b'keep')
                # Two-sample RSX surfaces run in the normal profile; no MSAA switch or state remains.
                result=run(root,original,build,seconds=600)
                self.assertNotIn('experimental_msaa',result)
                self.assertFalse(any(k.startswith('PS3_MSAA') for k in launch.call_args.kwargs['env']))
                self.assertEqual(launch.call_args.kwargs['cwd'],root/'.local/state')
                self.assertTrue((state/'dev_hdd0/own-save').exists())
                self.assertEqual(saved.read_bytes(),b'keep')
                result=run(root,original,build,virtual_flash=True)
                self.assertTrue(result['virtual_flash'])
                self.assertEqual(result['storage_profile'],'virtual-fat16-v1')
                env=launch.call_args.kwargs['env']
                self.assertEqual(env['PS3_HDD0_ROOT'],str(state/'dev_hdd0'))
                self.assertEqual(env['PS3_FLASH2_VOLUME'],str(state/'dev_flash2.fat'))
                self.assertEqual(launch.call_args.kwargs['cwd'],state)
                self.assertEqual(saved.read_bytes(),b'keep')
                old=state/'dev_flash2/own-registry';old.write_bytes(b'preserve')
                with self.assertRaisesRegex(ValueError,'cannot hide'):
                    run(root,original,build,virtual_flash=True)
                self.assertEqual(old.read_bytes(),b'preserve');old.unlink()
                for invalid in ('yes',1,None):
                    with self.assertRaisesRegex(ValueError,'Virtual flash'):
                        run(root,original,build,virtual_flash=invalid)
                with self.assertRaisesRegex(ValueError,'cannot be combined'):
                    run(root,original,build,virtual_flash=True,virtual_storage=True)
                flash=root/'firmware-ação';flash.mkdir();resource=flash/'own-resource';resource.write_bytes(b'original')
                receipt=bind(root,original,elf,generation,build,dev_flash=flash)
                self.assertEqual(receipt['dev_flash']['root'],str(flash.resolve()))
                run(root,original,build)
                self.assertEqual(launch.call_args.kwargs['env']['PS3_DEV_FLASH'],str(flash.resolve()))
                self.assertEqual(resource.read_bytes(),b'original')
                resource.write_bytes(b'changed');launch.reset_mock()
                with self.assertRaisesRegex(ValueError,'dev_flash contents changed'):run(root,original,build)
                launch.assert_not_called();resource.write_bytes(b'original')
                added=flash/'added';added.write_bytes(b'new')
                with self.assertRaisesRegex(ValueError,'dev_flash contents changed'):run(root,original,build)
                launch.assert_not_called();added.unlink()
                before_cache=cache.read_text()
                ui_self=root/'dev_flash/vsh/module/vsh.self';ui_self.parent.mkdir(parents=True);ui_self.write_bytes(b'own original SELF')
                cache.write_text(before_cache+f'PS3_NATIVE_UI_SERVICE_AOT:PATH={root / "ui-aot"}\nPS3_NATIVE_UI_SERVICE_SELF:FILEPATH={ui_self}\n')
                with patch('ps3native.ui_service.artifacts',return_value={str(ui_self.resolve()):digest(ui_self)}) as ui_files:
                    receipt=bind(root,original,elf,generation,build)
                    self.assertEqual(receipt['dev_flash']['root'],str((root/'dev_flash').resolve()))
                    run(root,original,build)
                    self.assertEqual(launch.call_args.kwargs['env']['PS3_DEV_FLASH'],str((root/'dev_flash').resolve()))
                    with self.assertRaisesRegex(ValueError,'resource root differs'):bind(root,original,elf,generation,build,dev_flash=flash)
                    ui_files.return_value={}
                    with self.assertRaisesRegex(ValueError,'verified canonical VSH'):bind(root,original,elf,generation,build)
                cache.write_text(before_cache)
                bind(root,original,elf,generation,build)
                with self.assertRaisesRegex(ValueError, 'restricted'):
                    run(root, original, build, experimental_sm_boot=True)
                with self.assertRaisesRegex(ValueError,'USB forwarding'):
                    run(root, original, build, usb_devices='physical')
                with self.assertRaisesRegex(ValueError,'Bluetooth forwarding'):
                    run(root, original, build, bluetooth_devices='physical')
                for invalid in ('relative', '/dev_flash/../file', '/dev_flash\\file', '/x\0y', '/' + 'x' * 1024):
                    with self.assertRaisesRegex(ValueError, 'boot path'):
                        bind(root, original, elf, generation, build, boot_path=invalid)
                bind(root, original, elf, generation, build, boot_path='/dev_flash/vsh/module/vsh.self')
                run(root, original, build)
                self.assertEqual(launch.call_args.kwargs['env']['PS3_BOOT_PATH'], '/dev_flash/vsh/module/vsh.self')
                result = run(root, original, build, experimental_sm_boot=True)
                self.assertTrue(result['experimental_sm_boot'])
                self.assertEqual(launch.call_args.kwargs['env']['PS3_SM_BOOT_DIAGNOSTIC'], 'reference')
                self.assertEqual(launch.call_args.kwargs['cwd'], root / '.local/state-sm-diagnostic')
                for options in ({}, {'experimental_sm_boot': True, 'seconds': 601},
                                {'experimental_sm_boot': True, 'seconds': 0}):
                    with self.assertRaisesRegex(ValueError, 'Experimental memory'):
                        run(root, original, build, experimental_memory_boot=True, **options)
                for invalid in (1, 'reference', None):
                    with self.assertRaisesRegex(ValueError, 'Experimental memory'):
                        run(root, original, build, experimental_sm_boot=True, experimental_memory_boot=invalid)
                result = run(root, original, build, experimental_sm_boot=True, experimental_memory_boot=True)
                self.assertTrue(result['experimental_memory_boot'])
                self.assertEqual(launch.call_args.kwargs['env']['PS3_MEMORY_BOOT_DIAGNOSTIC'], 'reference')
                self.assertEqual(launch.call_args.kwargs['cwd'], root / '.local/state-memory-diagnostic')
                for options in ({}, {'experimental_sm_boot':True,'seconds':21},
                                {'experimental_sm_boot':True,'seconds':0}):
                    with self.assertRaisesRegex(ValueError,'Experimental product mode'):
                        run(root,original,build,experimental_product_mode=True,**options)
                for invalid in (1,'reference-ff',None):
                    with self.assertRaisesRegex(ValueError,'Experimental product mode'):
                        run(root,original,build,experimental_sm_boot=True,experimental_product_mode=invalid)
                result=run(root,original,build,experimental_sm_boot=True,experimental_memory_boot=True,experimental_product_mode=True)
                self.assertTrue(result['experimental_product_mode'])
                self.assertEqual(launch.call_args.kwargs['env']['PS3_PRODUCT_MODE_DIAGNOSTIC'],'reference-ff')
                self.assertEqual(launch.call_args.kwargs['cwd'],root/'.local/state-product-mode-diagnostic')
                for options in ({}, {'experimental_sm_boot':True,'seconds':21},
                                {'experimental_sm_boot':True,'seconds':0}):
                    with self.assertRaisesRegex(ValueError,'Experimental thread pause'):
                        run(root,original,build,experimental_pause_threads=True,**options)
                for invalid in (1,'unimplemented-calls',None):
                    with self.assertRaisesRegex(ValueError,'Experimental thread pause'):
                        run(root,original,build,experimental_sm_boot=True,experimental_pause_threads=invalid)
                def paused_process(*args,**kwargs):
                    kwargs['stderr'].write(b'[native-paused] tid=25 operation=storage-info value=100000000000001 cia=006E72F0 lr=0050F124 args=1,2,3,4,5,6\n')
                    return launch.return_value
                launch.side_effect=paused_process
                result=run(root,original,build,experimental_sm_boot=True,experimental_product_mode=True,experimental_pause_threads=True)
                launch.side_effect=None
                self.assertTrue(result['experimental_pause_threads'])
                self.assertEqual(launch.call_args.kwargs['env']['PS3_THREAD_PAUSE_DIAGNOSTIC'],'unimplemented-calls')
                self.assertEqual(launch.call_args.kwargs['cwd'],root/'.local/state-thread-pause-diagnostic')
                self.assertEqual(result['paused_threads'],[dict(thread=25,operation='storage-info',value='100000000000001',reported_cia='006E72F0',lr='0050F124',arguments=['1','2','3','4','5','6'])])
                result=run(root,original,build,experimental_sm_boot=True,virtual_storage=True)
                self.assertEqual(result['storage_profile'],'virtual-fat16-v1')
                self.assertEqual(launch.call_args.kwargs['cwd'],root/'.local/state-virtual-storage-diagnostic')
                self.assertEqual(launch.call_args.kwargs['env']['PS3_FLASH2_VOLUME'],str(root/'.local/state-virtual-storage-diagnostic/dev_flash2.fat'))
                # The original VSH mounts its HDD itself; it is also the one diagnostic boot a player may keep open.
                self.assertEqual(launch.call_args.kwargs['env']['PS3_HDD0_MOUNT'],'deferred')
                complete=dict(experimental_sm_boot=True,experimental_memory_boot=True,virtual_storage=True)
                for options in ({**complete,'experimental_memory_boot':False},{**complete,'virtual_storage':False},
                                {'virtual_storage':True},{**complete,'experimental_pause_threads':True},
                                {**complete,'experimental_product_mode':True}):
                    with self.assertRaisesRegex(ValueError,'Interactive sessions'):
                        run(root,original,build,interactive=True,**options)
                launch.return_value.stdout.read1.return_value=launch.return_value.stderr.read1.return_value=b''
                result=run(root,original,build,interactive=True,**complete)
                self.assertTrue(result['interactive'] and result['diagnostic_only'])
                self.assertIsNone(result['stop'])
                self.assertEqual(launch.call_args.kwargs['cwd'],root/'.local/state-virtual-storage-diagnostic')
                run(root,original,build,virtual_storage=True)
                self.assertNotIn('PS3_HDD0_MOUNT',launch.call_args.kwargs['env'])
                for invalid in (1,'virtual-fat16-v1',None):
                    with self.assertRaisesRegex(ValueError,'Virtual storage'):
                        run(root,original,build,virtual_storage=invalid)
                for invalid in (1, 'reference', None):
                    with self.assertRaisesRegex(ValueError, 'explicit boolean'):
                        run(root, original, build, experimental_sm_boot=invalid)
                result = run(root, original, build)
                self.assertFalse(result['experimental_sm_boot'])
                self.assertFalse(result['experimental_memory_boot'])
                self.assertFalse(result['experimental_product_mode'])
                self.assertFalse(result['experimental_pause_threads'])
                self.assertEqual(result['storage_profile'],'host-directories')
                self.assertNotIn('PS3_STORAGE_PROFILE',launch.call_args.kwargs['env'])
                self.assertNotIn('PS3_FLASH2_VOLUME',launch.call_args.kwargs['env'])
                self.assertEqual(result['paused_threads'],[])
                self.assertNotIn('PS3_THREAD_PAUSE_DIAGNOSTIC',launch.call_args.kwargs['env'])
                self.assertNotIn('PS3_PRODUCT_MODE_DIAGNOSTIC',launch.call_args.kwargs['env'])
                self.assertNotIn('PS3_MEMORY_BOOT_DIAGNOSTIC', launch.call_args.kwargs['env'])
                self.assertNotIn('PS3_SM_BOOT_DIAGNOSTIC', launch.call_args.kwargs['env'])
                self.assertEqual(launch.call_args.kwargs['cwd'], root / '.local/state')
                for invalid in ({'priority': True, 'flags': 16}, {'priority': 3072, 'flags': 16},
                                {'priority': 1001, 'flags': 17}, {'priority': 1001}, []):
                    with self.assertRaisesRegex(ValueError, 'spawn attributes'):
                        bind(root, original, elf, generation, build, spawn_attributes=invalid)
                bind(root, original, elf, generation, build, spawn_attributes={'priority': 1001, 'flags': 16})
                run(root, original, build)
                self.assertEqual(launch.call_args.kwargs['env']['PS3_BOOT_PRIORITY'], '1001')
                self.assertEqual(launch.call_args.kwargs['env']['PS3_BOOT_SPAWN_FLAGS'], '16')
                executable, self_image = own_self(); elf.write_bytes(executable)
                self_path = root / 'own.self'; self_path.write_bytes(self_image)
                bind(root, original, elf, generation, build, self_path=self_path)
                run(root, original, build)
                self.assertEqual(launch.call_args.kwargs['env']['PS3_BOOT_CONTROL'], '40' + '00' * 31)
                self.assertEqual(launch.call_args.kwargs['env']['PS3_BOOT_AUTHORITY'], '1122334455667788')
                disc_root=root/'disc/PS3_GAME';disc_self=disc_root/'USRDIR/EBOOT.BIN'
                disc_self.parent.mkdir(parents=True);disc_self.write_bytes(self_image)
                disc={**original,'source':str(disc_root),'metadata':{'PARAM.SFO':{'CATEGORY':'DG'}}}
                receipt=bind(root,disc,elf,generation,build,self_path=disc_self)
                self.assertEqual(receipt['boot_path'],'/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN')
                run(root,disc,build)
                self.assertEqual(launch.call_args.kwargs['env']['PS3_BOOT_PATH'],receipt['boot_path'])
                with self.assertRaisesRegex(ValueError,'outside cataloged disc'):
                    bind(root,disc,elf,generation,build,self_path=self_path)
                firmware = root / 'own-flash'
                vsh = firmware / 'vsh/module/vsh.self'
                vsh.parent.mkdir(parents=True); vsh.write_bytes(self_image)
                bind(root, original, elf, generation, build, self_path=vsh, boot_path='/dev_flash/vsh/module/vsh.self')
                run(root, original, build)
                self.assertEqual(Path(launch.call_args.kwargs['env']['PS3_DEV_FLASH']),firmware.resolve())
                disc = {**original,'metadata':{'PARAM.SFO':{'CATEGORY':'DG'}}}
                run(root, disc, build)
                self.assertEqual(launch.call_args.kwargs['env']['PS3_VFS_DISC'],'present')
                bind(root, original, elf, generation, build, self_path=self_path)
                self_image[-1] ^= 1; self_path.write_bytes(self_image)
                launch.reset_mock()
                with self.assertRaisesRegex(ValueError, 'SELF process attributes changed'):
                    run(root, original, build)
                launch.assert_not_called()
                self_image[-1] ^= 1; self_path.write_bytes(self_image)
                launch.reset_mock()
                with self.assertRaisesRegex(ValueError, 'cross or circle'):
                    run(root, original, build, enter_button='invalid')
                for name in ('src/native_storage.cpp', 'src/native_storage.h', 'src/native_fat.cpp', 'src/native_fat.h', 'src/native_system_manager.cpp', 'src/native_system_manager.h', 'src/native_usb.cpp', 'src/native_usb.h', 'src/native_avmanager.cpp', 'src/native_avmanager.h', 'src/native_net.cpp', 'src/native_net.h', 'src/native_scheduler.cpp', 'src/native_scheduler.h', 'src/native_rsxaudio.cpp', 'src/native_rsxaudio.h', 'src/native_input.cpp', 'src/native_config.cpp'):
                    source = root / name; before = source.read_bytes()
                    source.write_bytes(before + b'changed storage contract')
                    with self.assertRaisesRegex(ValueError, 'another runtime revision'):
                        run(root, original, build)
                    source.write_bytes(before)
                cache_path=build/'CMakeCache.txt'
                reference=root/'own-trophy.prx';reference.write_bytes(b'own reference material')
                cache_path.write_text(cache_path.read_text()+f'PS3_NATIVE_TROPHY_SERVICE_PRX:FILEPATH={reference}\n')
                with patch('ps3native.trophy_reference.reference'):
                    receipt=bind(root,original,elf,generation,build)
                self.assertIn(str(reference.resolve()),receipt['generation'])
                reference.write_bytes(b'changed reference material')
                with self.assertRaisesRegex(ValueError,'artifact changed'):
                    run(root,original,build)
                reference.write_bytes(b'own reference material')
                package_source=root/'own.trp';package_source.write_bytes(b'own signed resource')
                cache_path.write_text(cache_path.read_text()+f'PS3_NATIVE_TROPHY_PACKAGE:FILEPATH={package_source}\n')
                from ps3native.catalog import digest
                with patch('ps3native.trophy_reference.reference'),patch('ps3native.trophy_package.package',return_value={'sha256':digest(package_source)}):
                    receipt=bind(root,original,elf,generation,build)
                self.assertIn(str(package_source.resolve()),receipt['generation'])
                package_source.write_bytes(b'changed package')
                with self.assertRaisesRegex(ValueError,'artifact changed'):run(root,original,build)
                package_source.write_bytes(b'own signed resource')
                exe.write_bytes(b'changed binary')
                with self.assertRaisesRegex(ValueError, 'artifact changed'):
                    run(root, original, build)
                launch.assert_not_called()
