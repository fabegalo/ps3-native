import subprocess
import sys
import os
import hashlib
import stat
from pathlib import Path
import tempfile

sysutil_env={key:value for key,value in os.environ.items() if key!='PS3_SYSUTIL_CAPTURE_PATH'}
for mode,expected in (('audio_count',0),('audio_count_absent',0),('audio_count_secondary',0),('audio_count_invalid',86),('audio_count_failed',86)):
    result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
    if result.returncode!=expected:raise AssertionError(('native audio enumeration',mode,result.returncode,result.stderr[-2000:]))
for mode,expected in (('music_cycle',0),('music_status',0),('music_unknown',86),('music_wrong_bank',86),
                      ('music_status_attribute',86),('music_status_attachment',86),('music_status_unbacked',86)):
    result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
    if result.returncode!=expected:raise AssertionError(('MUSC background policy',mode,result.returncode,result.stderr[-2000:]))
service_exe=Path(sys.argv[1]).with_name('ps3-native-service-test'+('.exe' if os.name=='nt' else ''))
# The trophy crypto/transaction backend is Windows-only; elsewhere the contract
# must stop at its explicit platform boundary (15), never report success.
trophy_result=lambda expected:expected if os.name=='nt' else 15
def native_save_result(result,expected):
    """The native SAVE backend is Windows-only; elsewhere a request either keeps its
    expected result or stops at the explicit platform boundary, never fakes success."""
    if result.returncode==expected:return True
    return os.name!='nt' and result.returncode==86 and b'not implemented on this platform' in result.stderr
for mode,expected in (('netctl_unavailable',0),('netctl_unknown',86),('netctl_wrong_bank',86),('netctl_attribute',86),('netctl_attachment',86)):
    result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
    if result.returncode!=expected:raise AssertionError(('NTCL unavailable provider',mode,result.returncode,result.stderr[-2000:]))
for mode,expected in (('trophy_info',0),('trophy_info_data',0),('trophy_info_unregistered',86),('trophy_info_node',86),('trophy_info_attachment',86)):
    for language in ('pt-br','ja'):
        with tempfile.TemporaryDirectory(prefix='ps3-trophy-info-') as tmp:
            root=Path(tmp);disc=root/'disc';source=disc/'PS3_GAME/TROPDIR/NPWR00001_00/TROPHY.TRP';source.parent.mkdir(parents=True);source.write_bytes(b'Q'*8193)
            env={**sysutil_env,'PS3_VFS_ROOT':str(disc),'PS3_VFS_DISC':'present','PS3_HDD0_ROOT':str(root/'hdd'),'PS3_CURRENT_USER_ID':'00000001','PS3_LANG':language}
            (root/'hdd').mkdir()
            result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
            if result.returncode!=trophy_result(expected):raise AssertionError(('NPTR game info',mode,language,result.returncode,result.stderr[-2000:]))
with tempfile.TemporaryDirectory(prefix='ps3-trophy-flags-') as tmp:
    root=Path(tmp);disc=root/'disc';source=disc/'PS3_GAME/TROPDIR/NPWR00001_00/TROPHY.TRP';source.parent.mkdir(parents=True);source.write_bytes(b'Q'*8193)
    (root/'hdd').mkdir()
    env={**sysutil_env,'PS3_VFS_ROOT':str(disc),'PS3_VFS_DISC':'present','PS3_HDD0_ROOT':str(root/'hdd'),'PS3_CURRENT_USER_ID':'00000001'}
    for mode,expected in (('trophy_state_empty',0),('trophy_state_bits',0),('trophy_state_reload',0),('trophy_state_duplicate',86),('trophy_state_attachment',86)):
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
        if result.returncode!=trophy_result(expected):raise AssertionError(('NPTR unlock-state bit boundaries and reload',mode,result.returncode,result.stderr[-2000:]))
result=subprocess.run([str(service_exe),str(Path(sys.argv[4]).with_name('service.elf')),'failure'],capture_output=True,timeout=10)
if result.returncode!=86 or b'original module start failed' not in result.stderr:
    raise AssertionError(('AOT service initializer failure',result.returncode,result.stderr[-2000:]))
result=subprocess.run([str(service_exe),str(Path(sys.argv[4]).with_name('service.elf')),'unloaded_call'],capture_output=True,timeout=10)
if result.returncode!=86 or b'AOT call to inactive original PRX' not in result.stderr:
    raise AssertionError(('AOT nonresident start revokes code',result.returncode,result.stderr[-2000:]))
result=subprocess.run([sys.argv[1],'process_events','reset'],capture_output=True,timeout=5)
if result.returncode!=86 or b'resetting live process event objects' not in result.stderr:
    raise AssertionError(('live process event reset',result.returncode,result.stderr[-2000:]))
for mode in ('raw_wrap','raw_store_wrap','raw_unmapped'):
    result=subprocess.run([sys.argv[1],'process_threads',mode],capture_output=True,timeout=5)
    if result.returncode!=86 or b'raw PPU memory range' not in result.stderr:
        raise AssertionError(('isolated AOT memory range',mode,result.returncode,result.stderr[-2000:]))
for mode in ('command_connect','command_bad_pid','command_bad_port','command_container','command_malformed','command_no_queue','command_second_bank','command_repeat'):
    result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
    expected=0 if mode=='command_connect' else 86
    if result.returncode!=expected:raise AssertionError(('Sysutil callback connection',mode,result.returncode,result.stderr[-2000:]))
for mode,expected in (('save_owner',0),('save_owner_type1',0),('save_owner_v2',0),('save_owner_type1_v2',0),('save_owner_type2',0),('save_owner_type3',0),('save_owner_type3_v2',0),('save_owner_type4',86),('save_owner_option',86),('save_owner_duplicate',86)):
    result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
    if result.returncode!=expected:raise AssertionError(('SAVE utility lease',mode,result.returncode,result.stderr[-2000:]))
with tempfile.TemporaryDirectory(prefix='ps3-save-') as tmp:
    root=Path(tmp);user=root/'home/00000001';user.mkdir(parents=True)
    saved=user/'savedata/OWN00001';saved.mkdir(parents=True);original=b'own preserved save';(saved/'DATA').write_bytes(original)
    env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
    for mode,expected in (('save_owner_load',0),('save_owner_load_type1',0),('save_owner_load_v2',0),('save_owner_load_type1_v2',0),('save_owner_load_type2',0),('save_owner_load_type3_v2',0),('save_owner_load_type3_bad',86),('save_owner_load_type4',86),('save_owner_load_type1_v2_mismatch',86),('save_owner_load_bad',86),('save_owner_stat',0),('save_owner_stat_type1',0),('save_owner_stat_existing',86),
                          ('save_owner_stat_abort',0),('save_owner_stat_abort_type1',0),('save_owner_stat_abort_type1_nodata',0),('save_owner_stat_abort_type1_nodata_bad',86),('save_owner_stat_abort_type1_nodata_result_bad',86),('save_owner_stat_done',0),('save_owner_stat_done_type1',0),('save_owner_stat_abort_bad',86),
                          ('save_owner_stat_type1_mismatch',86),('save_owner_stat_abort_type1_mismatch',86),('save_owner_stat_done_type1_mismatch',86),
                          ('save_owner_stat_v2',0),('save_owner_stat_type1_v2',0),('save_owner_stat_type1_v2_mismatch',86),
                          ('save_owner_stat_abort_type1_v2',0),('save_owner_stat_done_type1_v2',0)):
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
        if not native_save_result(result,expected):raise AssertionError(('SAVE backend initialization',mode,result.returncode,result.stderr[-2000:]))
        if (saved/'DATA').read_bytes()!=original:raise AssertionError('SAVE preparation changed existing data')
for suffix,expected in (('',0),('_done',0),('_done_mismatch',86),('_duplicate',86),('_range',86),('_user',86),('_legacy',86),
                        ('_native',0),('_native_zero',0),('_native_multiple',86)):
    if suffix.startswith('_native') and os.name!='nt':continue
    with tempfile.TemporaryDirectory(prefix='ps3-save-list-') as tmp:
        root=Path(tmp);saved=root/'home/00000001/savedata'/('LIST00001' if suffix=='_legacy' else 'OTHER00001')
        saved.mkdir(parents=True);(saved/'DATA').write_bytes(b'preserve list candidate')
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
        result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_load_type3_list'+suffix],capture_output=True,timeout=5,env=env)
        if result.returncode!=expected:raise AssertionError(('SAVE directory listing',suffix,result.returncode,result.stderr[-2000:]))
        if (saved/'DATA').read_bytes()!=b'preserve list candidate':raise AssertionError('SAVE listing changed existing data')
if os.name=='nt':
    import hashlib
    with tempfile.TemporaryDirectory(prefix='ps3-save-native-') as tmp:
        root=Path(tmp);(root/'home/00000001').mkdir(parents=True)
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
        for mode,expected in (('save_owner_stat_open_bad',86),('save_owner_stat_open',0),('save_owner_stat_open',86)):
            result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
            if result.returncode!=expected:raise AssertionError(('SAVE native staging',mode,result.returncode,result.stderr[-2000:]))
        pending=root/'.native-savedata/00000001/.pending-OWN00002/state.bin'
        state=pending.read_bytes()
        if len(state)!=1636 or state[:8]!=b'PS3NSAV1' or state[8:20]!=bytes.fromhex('000000010000061000000001') or state[20:29]!=b'OWN00002\0':
            raise AssertionError('Native SAVE identity/length mismatch')
        if state[52:61]!=b'Own Save\0' or state[180:193]!=b'Own Progress\0' or hashlib.sha256(state[:1604]).digest()!=state[1604:]:
            raise AssertionError('Native SAVE caller metadata changed')
        if (pending.parent.parent/'OWN00002').exists() or (root/'home/00000001/savedata/OWN00002').exists():
            raise AssertionError('Open prematurely published a save')
    for mode,expected,length in (('save_owner_stat_open_write',0,51),('save_owner_stat_open_write_progress',0,51),('save_owner_stat_open_write_full',0,0x7C00+17),('save_owner_stat_open_write_zero',0,0),
                                 ('save_owner_stat_open_write_short',86,27),('save_owner_stat_open_write_extra',86,17)):
        with tempfile.TemporaryDirectory(prefix='ps3-save-stream-') as tmp:
            root=Path(tmp)/'save ação';(root/'home/00000001').mkdir(parents=True)
            env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
            result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
            if result.returncode!=expected:raise AssertionError(('SAVE binary stream',mode,result.returncode,result.stderr[-2000:]))
            data=root/'.native-savedata/00000001/.pending-OWN00002/data/file-DATA.BIN'
            payload=b'SAVE'+bytes((i^0xA5)&255 for i in range(4,length)) if length else b''
            if data.read_bytes()!=(bytes(2)+payload if length else b''):raise AssertionError(('SAVE stored bytes',mode))
            if (data.parent.parent.parent/'OWN00002').exists():raise AssertionError('Unfinished write published a save')
    with tempfile.TemporaryDirectory(prefix='ps3-save-ui-pending-') as tmp:
        root=Path(tmp);(root/'home/00000001').mkdir(parents=True)
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
        result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_open_indicator_pending'],capture_output=True,timeout=5,env=env)
        if result.returncode!=0:raise AssertionError(('Pending original UI retry',result.returncode,result.stderr[-1800:]))
        if not (root/'.native-savedata/00000001/.pending-OWN00002').is_dir():
            raise AssertionError('SAVE was not opened after the required UI became ready')
    for suffix in ('', '_missing_pointer', '_badsize', '_badmode', '_custom', '_overlap'):
        with tempfile.TemporaryDirectory(prefix='ps3-save-ui-') as tmp:
            root=Path(tmp);(root/'home/00000001').mkdir(parents=True)
            env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
            result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_open_indicator'+suffix],capture_output=True,timeout=5,env=env)
            reason=b'Sysutil request requires implementation' if suffix else b'original UI service is not prepared'
            if result.returncode!=86 or reason not in result.stderr:
                raise AssertionError(('Original SAVE indicator must not succeed without presentation',suffix,result.returncode,result.stderr[-1800:]))
            if (root/'.native-savedata/00000001/.pending-OWN00002').exists() or (root/'home/00000001/savedata/OWN00002').exists():
                raise AssertionError('SAVE opened before the required original indicator was available')
    for suffix,expected in (('_confirm',0),('_errdialog',0),('_errdialog_bad',86),('_badoption',86),('_v2_confirm',0),('_v2_badoption',86)):
        with tempfile.TemporaryDirectory(prefix='ps3-save-option-') as tmp:
            root=Path(tmp);(root/'home/00000001').mkdir(parents=True)
            env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
            result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_open_write_commit'+suffix],capture_output=True,timeout=5,env=env)
            pending=root/'.native-savedata/00000001/.pending-OWN00002';published=pending.parent/'OWN00002'
            if result.returncode!=expected or (expected and (not (pending/'data/file-DATA.BIN').is_file() or published.exists())) or (not expected and not published.is_dir()):
                raise AssertionError(('SAVE completion option',suffix,result.returncode,result.stderr[-2000:]))
    with tempfile.TemporaryDirectory(prefix='ps3-save-commit-') as tmp:
        root=Path(tmp);(root/'home/00000001').mkdir(parents=True)
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
        result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_open_write_commit'],capture_output=True,timeout=5,env=env)
        if result.returncode:raise AssertionError(('SAVE durable commit',result.returncode,result.stderr[-2000:]))
        target=root/'.native-savedata/00000001/OWN00002';data=(target/'data/file-DATA.BIN').read_bytes();manifest=(target/'files.bin').read_bytes()
        if len(manifest)!=104 or manifest[:12]!=b'PS3NFIL1\0\0\0\1' or manifest[12:21]!=b'DATA.BIN\0' or manifest[28:40]!=bytes.fromhex('000000010000000000000035'):
            raise AssertionError('Native SAVE manifest fields differ')
        if manifest[40:72]!=hashlib.sha256(data).digest() or manifest[72:]!=hashlib.sha256(manifest[:72]).digest():raise AssertionError('Native SAVE file integrity differs')
        if (target.parent/'.pending-OWN00002').exists() or (root/'home/00000001/savedata/OWN00002').exists():raise AssertionError('Native SAVE publication touched wrong paths')
        result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_native'],capture_output=True,timeout=5,env=env)
        if result.returncode:raise AssertionError(('Native SAVE metadata reload',result.returncode,result.stderr[-2000:]))
        state=(target/'state.bin').read_bytes()
        for suffix,expected in (('',0),('_recreate',0),('_recreate_progress',0),('_recreate_bad',86),
                                ('_trophy',0),('_recreate_trophy',0),('_recreate_trophy_unknown',86),('_recreate_bad_trophy',86)):
            for kind in ('type1','type3_v2'):
                result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_native_'+kind+'_read'+suffix],capture_output=True,timeout=5,env=env)
                if result.returncode!=expected:raise AssertionError(('Native SAVE read stream',kind,suffix,result.returncode,result.stderr[-2000:]))
                if (target/'data/file-DATA.BIN').read_bytes()!=data or (target/'files.bin').read_bytes()!=manifest or (target/'state.bin').read_bytes()!=state:
                    raise AssertionError('Read-only SAVE open changed stored data')
        for filename,offset in (('state.bin',8),('files.bin',28),('data/file-DATA.BIN',3)):
            path=target/filename;original=path.read_bytes();altered=bytearray(original);altered[offset]^=1;path.write_bytes(altered)
            result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_native'],capture_output=True,timeout=5,env=env)
            if result.returncode!=86 or path.read_bytes()!=altered:raise AssertionError(('Native SAVE corruption preservation',filename,result.returncode))
            path.write_bytes(original)
        result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_native_open_indicator_pending'],capture_output=True,timeout=5,env=env)
        if result.returncode:raise AssertionError(('SAVE update with original indicator',result.returncode,result.stderr[-1800:]))
        staged=target.parent/'.pending-OWN00002'/'data/file-DATA.BIN'
        if staged.samefile(target/'data/file-DATA.BIN') or staged.read_bytes()!=data or (target/'state.bin').read_bytes()!=state:
            raise AssertionError('SAVE update must stage independent bytes and preserve the published generation')
        (root/'home/00000002').mkdir()
        result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat'],capture_output=True,timeout=5,env={**env,'PS3_CURRENT_USER_ID':'00000002'})
        if result.returncode or (target/'data/file-DATA.BIN').read_bytes()!=data:raise AssertionError('Native SAVE local user isolation failed')
    for mode,expected in (('save_owner_stat_open_write_secure',0),('save_owner_stat_open_write_secure_zero',0),
                          ('save_owner_stat_open_write_secure_commit',0),('save_owner_stat_open_write_secure_badkey',86),
                          ('save_owner_stat_open_write_secure_short',86),('save_owner_stat_open_write_secure_extra',86)):
        with tempfile.TemporaryDirectory(prefix='ps3-save-secure-') as tmp:
            root=Path(tmp);(root/'home/00000001').mkdir(parents=True)
            env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
            result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
            if result.returncode!=expected:raise AssertionError(('SAVE secure native stream',mode,result.returncode,result.stderr[-2000:]))
            base=root/'.native-savedata/00000001';target=base/('OWN00002' if '_commit' in mode else '.pending-OWN00002')
            record=target/'data/secure-DATA.BIN'
            if '_short' in mode or '_extra' in mode:
                if record.exists() or (target/'data/secure-DATA.BIN.writing').read_bytes():raise AssertionError('Failed secure receive persisted plaintext')
                continue
            container=record.read_bytes()
            if container[:8]!=b'PS3NSC01' or len(container)!=(56 if '_zero' in mode else 109):raise AssertionError('Secure native container differs')
            if '_badkey' in mode and (root/'native-cipher-control.bin').read_bytes()!=container:raise AssertionError('Wrong ID changed the secure record')
            if '_commit' in mode:
                manifest=(target/'files.bin').read_bytes()
                if manifest[28:40]!=bytes.fromhex('000000000000000000000035') or manifest[40:72]!=hashlib.sha256(container).digest():raise AssertionError('Secure native logical size differs')
                result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_native_secure'],capture_output=True,timeout=5,env=env)
                if result.returncode:raise AssertionError(('Secure native metadata reload',result.returncode,result.stderr[-2000:]))
                result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_native_type1_read_secure'],capture_output=True,timeout=5,env=env)
                if result.returncode:raise AssertionError(('Secure native authenticated read',result.returncode,result.stderr[-2000:]))
                result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_native_type1_read_secure_recreate_trophy'],capture_output=True,timeout=5,env=env)
                if result.returncode or record.read_bytes()!=container:
                    raise AssertionError(('Trophy flag preserves authenticated secure reads',result.returncode,result.stderr[-2000:]))
                result=subprocess.run([sys.argv[1],'sysutil_service','save_owner_stat_native_type3_v2_read_secure_recreate_trophy'],capture_output=True,timeout=5,env=env)
                if result.returncode or record.read_bytes()!=container:
                    raise AssertionError(('List-auto authenticated secure read',result.returncode,result.stderr[-2000:]))
    with tempfile.TemporaryDirectory(prefix='ps3-save-read-chunks-') as tmp:
        root=Path(tmp);(root/'home/00000001').mkdir(parents=True)
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
        for mode in ('save_owner_stat_open_write_full_commit','save_owner_stat_native_type1_read_full'):
            result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
            if result.returncode:raise AssertionError(('Native SAVE multichunk read ownership',mode,result.returncode,result.stderr[-2000:]))
    for mode,expected in (('trophy',0),('trophy_handle',0),('trophy_destroy',0),('trophy_destroy_context',0),('trophy_term',0),('trophy_term_busy',86),('trophy_bad_signature',0),('trophy_missing',86),('trophy_overlap',86),('trophy_options',86)):
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
        if result.returncode!=expected:raise AssertionError(('trophy IPC',mode,result.returncode,result.stderr[-2000:]))
    with tempfile.TemporaryDirectory(prefix='ps3-trophy-') as tmp:
        root=Path(tmp);disc=root/'disco ação';hdd=root/'hdd';hdd.mkdir()
        source=disc/'PS3_GAME/TROPDIR/NPWR00001_00/TROPHY.TRP';source.parent.mkdir(parents=True)
        env={**sysutil_env,'PS3_VFS_ROOT':str(disc),'PS3_VFS_DISC':'present','PS3_HDD0_ROOT':str(hdd),'PS3_CURRENT_USER_ID':'00000001'}
        for mode,expected in (('trophy_space',0),('trophy_status',0),('trophy_status_options',0),('trophy_status_options_invalid',86),('trophy_space_changed',86),('trophy_space_unprepared',86),('trophy_space_existing',86)):
            source.write_bytes(b'Q'*8193 if mode!='trophy_space_changed' else b'Q'*8192+b'R')
            if mode=='trophy_space_existing':(hdd/'home/00000001/trophy').mkdir(parents=True)
            result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
            if result.returncode!=expected:raise AssertionError(('trophy required space',mode,result.returncode,result.stderr[-2000:]))
    with tempfile.TemporaryDirectory(prefix='ps3-trophy-install-') as tmp:
        root=Path(tmp);disc=root/'disco ação';hdd=root/'hdd';hdd.mkdir()
        source=disc/'PS3_GAME/TROPDIR/NPWR00001_00/TROPHY.TRP';source.parent.mkdir(parents=True);source.write_bytes(b'Q'*8193)
        env={**sysutil_env,'PS3_VFS_ROOT':str(disc),'PS3_VFS_DISC':'present','PS3_HDD0_ROOT':str(hdd),'PS3_CURRENT_USER_ID':'00000001'}
        state=hdd/'.native-trophies/00000001/NPWR00001_00/state.bin'
        for reload in (False,True):
            result=subprocess.run([sys.argv[1],'sysutil_service','trophy_install_options' if reload else 'trophy_install'],capture_output=True,timeout=5,
                                  env={**env,**({'OWN_TROPHY_RELOAD':'1'} if reload else {})})
            if result.returncode:raise AssertionError(('trophy install/reload',reload,result.returncode,result.stderr[-2000:]))
            original=state.read_bytes()
            if len(original)!=80 or original[:8]!=b'PS3NTRP1' or any(original[64:]):raise AssertionError('New database has unexpected unlocks')
            if (state.parent/'resources.trp').read_bytes()!=source.read_bytes():raise AssertionError('Installed assets differ from source')
            if (hdd/'home/00000001/trophy').exists():raise AssertionError('HLE installation wrote a protected VSH database')
        result=subprocess.run([sys.argv[1],'sysutil_service','trophy_install_options_invalid'],capture_output=True,timeout=5,env=env)
        if result.returncode!=86 or state.read_bytes()!=original:raise AssertionError('Unknown trophy install options changed progress')
        result=subprocess.run([sys.argv[1],'sysutil_service','trophy_install_options'],capture_output=True,timeout=5,
                              env={**env,'PS3_CURRENT_USER_ID':'00000002'})
        other=hdd/'.native-trophies/00000002/NPWR00001_00/state.bin'
        if result.returncode or other.read_bytes()[20:24]!=bytes.fromhex('00000002') or state.read_bytes()!=original:
            raise AssertionError(('Trophy user isolation',result.returncode))
        for offset in (0,8,20,24,56,60,64):
            corrupt=bytearray(original);corrupt[offset]^=1;state.write_bytes(corrupt)
            result=subprocess.run([sys.argv[1],'sysutil_service','trophy_install'],capture_output=True,timeout=5,env=env)
            if result.returncode!=86 or state.read_bytes()!=corrupt:raise AssertionError(('trophy corruption preservation',offset,result.returncode))
        state.write_bytes(original)
        assets=state.parent/'resources.trp';assets.write_bytes(b'R'*8193)
        result=subprocess.run([sys.argv[1],'sysutil_service','trophy_install'],capture_output=True,timeout=5,env=env)
        if result.returncode!=86 or assets.read_bytes()!=b'R'*8193:raise AssertionError('Corrupt trophy assets were accepted/overwritten')
    for mode,expected in (('trophy_unlock',0),('trophy_unlock_duplicate_field',86),('trophy_unlock_field_type',86),('trophy_unlock_attachment',86)):
        with tempfile.TemporaryDirectory(prefix='ps3-trophy-unlock-wire-') as tmp:
            root=Path(tmp);disc=root/'disco ação';hdd=root/'hdd';hdd.mkdir()
            source=disc/'PS3_GAME/TROPDIR/NPWR00001_00/TROPHY.TRP';source.parent.mkdir(parents=True);source.write_bytes(b'Q'*8193)
            env={**sysutil_env,'PS3_VFS_ROOT':str(disc),'PS3_VFS_DISC':'present','PS3_HDD0_ROOT':str(hdd),'PS3_CURRENT_USER_ID':'00000001'}
            result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
            if result.returncode!=expected:raise AssertionError(('Trophy unlock wire',mode,result.returncode,result.stderr[-2000:]))
            if expected==86:
                state=(hdd/'.native-trophies/00000001/NPWR00001_00/state.bin').read_bytes()
                if len(state)!=88 or state[:8]!=b'PS3NTRP1' or any(state[64:]):
                    raise AssertionError(('Malformed trophy request changed progress',mode))
            else:
                state=hdd/'.native-trophies/00000001/NPWR00001_00/state.bin';before=state.read_bytes()
                result=subprocess.run([sys.argv[1],'sysutil_service','trophy_unlock_again'],capture_output=True,timeout=5,env=env)
                if result.returncode or state.read_bytes()!=before:
                    raise AssertionError(('Trophy duplicate wire/reload changed progress',result.returncode,result.stderr[-2000:]))
                pending=state.with_name('state.pending');pending.write_bytes(b'owned interrupted trophy transaction')
                result=subprocess.run([sys.argv[1],'trophy_unlock_direct','second'],capture_output=True,timeout=5,env=env)
                if result.returncode!=86 or state.read_bytes()!=before or pending.read_bytes()!=b'owned interrupted trophy transaction':
                    raise AssertionError(('Trophy pending state was overwritten',result.returncode,result.stderr[-2000:]))
                pending.unlink()
                os.chmod(state,stat.S_IREAD)
                try:
                    result=subprocess.run([sys.argv[1],'trophy_unlock_direct','second'],capture_output=True,timeout=5,env=env)
                    if result.returncode!=86 or state.read_bytes()!=before or not pending.is_file():
                        raise AssertionError(('Trophy failed publication lost state',result.returncode,result.stderr[-2000:]))
                finally:os.chmod(state,stat.S_IREAD|stat.S_IWRITE)
                pending.unlink()
                for offset in (20,64,len(before)-1,60):
                    corrupt=bytearray(before);corrupt[offset]^=1
                    if offset==60:
                        corrupt[60:64]=bytes(4);corrupt[-32:]=hashlib.sha256(corrupt[:-32]).digest()
                    state.write_bytes(corrupt)
                    result=subprocess.run([sys.argv[1],'trophy_unlock_direct','reload'],capture_output=True,timeout=5,env=env)
                    if result.returncode!=86 or state.read_bytes()!=corrupt:
                        raise AssertionError(('Trophy invalid native V2 state was accepted/overwritten',offset,result.returncode))
                state.write_bytes(before)
                result=subprocess.run([sys.argv[1],'trophy_unlock_direct','user'],capture_output=True,timeout=5,env=env)
                if result.returncode!=86 or state.read_bytes()!=before:
                    raise AssertionError(('Trophy unlock crossed its registered user',result.returncode,result.stderr[-2000:]))
for language,expected in (('en',(1,1,1,1)),('ja',(0,0,0,0)),('pl',(16,1,16,16)),
                          ('pt-br',(17,7,7,17)),('en-gb',(18,1,1,18)),('tr',(19,1,1,18))):
    for parameter,value in zip(('111','2101','2102','2103'),expected):
        env={**sysutil_env,'PS3_LANG':language,'OWN_EXPECT_LANGUAGE':str(value)}
        result=subprocess.run([sys.argv[1],'sysutil_service','lang_'+parameter],capture_output=True,timeout=5,env=env)
        if result.returncode:
            raise AssertionError(('original language SDK mapping',language,parameter,value,result.returncode,result.stderr[-2000:]))
result=subprocess.run([sys.argv[1],'sysutil_service','lang_2104'],capture_output=True,timeout=5,env=sysutil_env)
if result.returncode!=86:raise AssertionError(('unknown language parameter',result.returncode,result.stderr[-2000:]))

for mode,variable in (('rumble','PS3_PAD_RUMBLE'),('magnetometer','PS3_MAGNETOMETER')):
    for preference in ('on','off',None,'invalid'):
        env={key:value for key,value in sysutil_env.items() if key!=variable}
        if preference is not None: env[variable]=preference
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
        if result.returncode!=(0 if preference in ('on','off') else 86):
            raise AssertionError(('input preference',mode,preference,result.returncode,result.stderr[-2000:]))

for mode in ('video','failed','pending','state','state_error','audio_state','audio_state_absent','audio_state_index','device','device_request_wrap','device_reply_wrap','configure','gamma','game','game_error','game_busy','game_close','game_close_unopened','np_cycle','np_unregister','np_status','basic_cycle','basic_empty'):
    result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
    if result.returncode:
        raise AssertionError(('offline Sysutil video reply',mode,result.returncode,result.stderr[-2000:]))
    if mode=='np_cycle' and any(message not in result.stderr for message in
                               (b'NP manager subscription 0 -> 1',b'NP manager subscription 1 -> 1',b'NP manager subscription 1 -> 0')):
        raise AssertionError(('NP manager subscription lifetime',result.stderr[-2000:]))
    if mode=='basic_cycle' and any(message not in result.stderr for message in
                                (b'registered=1 active=1 status=0x00000000',b'registered=1 active=0 status=0x8002A6A2',b'registered=2 active=1 status=0x00000000')):
        raise AssertionError(('NP Basic context lifetime',result.stderr[-2000:]))

for mode in ('configure_mode','configure_option','configure_wait','gamma_nonidentity','gamma_bad_output','wrong_verb','game_malformed','np_unknown','np_subject_malformed','basic_malformed','basic_overlap','basic_legacy','basic_full'):
    result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
    if result.returncode!=86 or b'[native-blocked]' not in result.stderr or b'video query completed' in result.stderr:
        raise AssertionError(('offline Sysutil unsupported configuration',mode,result.returncode,result.stderr[-2000:]))

with tempfile.TemporaryDirectory(prefix='ps3native-user-') as directory:
    root=Path(directory)/'sessão'
    profile=root/'home/00000001/localusername';profile.parent.mkdir(parents=True)
    for mode in ('username','username_missing','username_invalid','username_long','username_unknown'):
        profile.write_bytes(b'x'*64 if mode=='username_long' else 'Jogador 🐦'.encode('utf-8'))
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root)}
        env.pop('PS3_CURRENT_USER_ID',None)
        if mode!='username_missing':env['PS3_CURRENT_USER_ID']='../home1' if mode=='username_invalid' else '00000001'
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
        expected=0 if mode in ('username','username_missing') else 86
        if result.returncode!=expected:
            raise AssertionError(('persisted Sysutil user name',mode,result.returncode,result.stderr[-2000:]))
    second=root/'home/00000002/localusername';second.parent.mkdir();second.write_bytes(b'Outro')
    for mode in ('user_list','user_list_none','user_list_missing','user_list_unknown'):
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root)};env.pop('PS3_CURRENT_USER_ID',None)
        if mode!='user_list_none':env['PS3_CURRENT_USER_ID']='00000003' if mode=='user_list_missing' else '00000001'
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
        if result.returncode!=(86 if mode=='user_list_unknown' else 0):
            raise AssertionError(('original Sysutil user list',mode,result.returncode,result.stderr[-2000:]))
    if profile.read_bytes()!='Jogador 🐦'.encode('utf-8') or second.read_bytes()!=b'Outro' or (root/'home/00000003').exists():
        raise AssertionError('Sysutil user queries changed persistent accounts')
    cache=profile.parent/'np_cache.dat'
    for mode in ('np_cached_missing','np_cached_invalid','np_cached_unknown_user','np_cached_valid'):
        if mode!='np_cached_missing': cache.write_bytes(b'x'*(248 if mode=='np_cached_valid' else 3))
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root),'PS3_CURRENT_USER_ID':'00000001'}
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
        if result.returncode!=(86 if mode=='np_cached_valid' else 0):
            raise AssertionError(('original NP cached info',mode,result.returncode,result.stderr[-2000:]))
    if cache.read_bytes()!=b'x'*248:raise AssertionError('NP cache query changed its backing')
    for mode in ('game_string','game_string_unknown','game_string_mode','game_string_overlap'):
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=sysutil_env)
        if result.returncode!=(0 if mode=='game_string' else 86):
            raise AssertionError(('original Sysutil game string',mode,result.returncode,result.stderr[-2000:]))
    for mode in ('game_data','game_data_busy','game_data_escape','game_data_malformed'):
        env={**sysutil_env,'PS3_HDD0_ROOT':str(root)}
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
        if result.returncode!=(86 if mode=='game_data_malformed' else 0):
            raise AssertionError(('original Sysutil game data',mode,result.returncode,result.stderr[-2000:]))
    if (root/'game/TEST00001').exists():raise AssertionError('A missing game-data query installed content')

with tempfile.TemporaryDirectory(prefix='ps3native-cache-') as directory:
    root=Path(directory);env={**sysutil_env,'PS3_HDD1_ROOT':str(root)}
    for mode in ('cache_mount','cache_relay','cache_overlap','cache_reserved','cache_escape','cache_wrong_bank'):
        result=subprocess.run([sys.argv[1],'sysutil_service',mode],capture_output=True,timeout=5,env=env)
        if result.returncode!=(0 if mode in ('cache_mount','cache_relay') else 86):
            raise AssertionError(('original GDAT cache mount',mode,result.returncode,result.stderr[-2000:]))
        if mode=='cache_mount':
            (root/'caches/TEST00001_own-cache/keep.txt').write_bytes(b'preserve-existing-cache')
    if sorted(p.relative_to(root).as_posix() for p in root.rglob('*'))!=['caches','caches/TEST00001_own-cache','caches/TEST00001_own-cache/keep.txt']:
        raise AssertionError('Cache operation escaped or changed its backing tree')
    if (root/'caches/TEST00001_own-cache/keep.txt').read_bytes()!=b'preserve-existing-cache':
        raise AssertionError('Cache mount destroyed existing data')

result=subprocess.run([sys.argv[1],'sysutil_service','bad_payload'],capture_output=True,timeout=5,env=sysutil_env)
if result.returncode!=86 or b'Sysutil request requires implementation' not in result.stderr or b'video query completed' in result.stderr:
    raise AssertionError(('offline Sysutil payload bounds',result.returncode,result.stderr[-2000:]))

with tempfile.TemporaryDirectory(prefix='ps3native-sysutil-') as directory:
    capture=Path(directory)/'request.bin'
    result=subprocess.run([sys.argv[1],'sysutil_service','request'],capture_output=True,timeout=5,
                          env={**sysutil_env,'PS3_SYSUTIL_CAPTURE_PATH':str(capture)})
    if (result.returncode!=86 or b'Sysutil request requires implementation bank=0 bytes=4 end=2' not in result.stderr
            or capture.read_bytes()!=bytes.fromhex('DEADBEEF')):
        raise AssertionError(('offline Sysutil unknown request',result.returncode,result.stderr[-2000:]))

pause_env={**os.environ,'PS3_THREAD_PAUSE_DIAGNOSTIC':'unimplemented-calls',
           'PS3_SM_BOOT_DIAGNOSTIC':'reference','PS3_BOOT_PATH':'/dev_flash/vsh/module/vsh.self'}
result=subprocess.run([sys.argv[1],'thread_exit_syscall_unowned'],capture_output=True,timeout=5)
if result.returncode!=86 or b'thread exit has no owned host-thread continuation' not in result.stderr:
    raise AssertionError(('unowned LV2 thread exit',result.returncode,result.stderr[-1000:]))
for mode,overrides,message in [
        ('entry',{'PS3_THREAD_PAUSE_DIAGNOSTIC':'invalid'},b'requires explicit profile'),
        ('entry',{'PS3_BOOT_PATH':'/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN'},b'requires explicit profile'),
        ('entry',{'PS3_SM_BOOT_DIAGNOSTIC':''},b'requires explicit profile'),
        ('entry',{},b'requires the active root scheduler'),
        ('conditional',{},b'LV2 requires audit syscall=22')]:
    result=subprocess.run([sys.argv[1],'diagnostic_pause',mode],env={**pause_env,**overrides},capture_output=True,timeout=5)
    if result.returncode!=86 or message not in result.stderr or b'[native-paused]' in result.stderr:
        raise AssertionError(('diagnostic pause boundary',mode,result.returncode,result.stderr[-1000:]))

for mode in ('product_mode_unbound','product_mode_secondary_unbound'):
    result=subprocess.run([sys.argv[1],mode],capture_output=True,timeout=5)
    if result.returncode!=86 or b'product mode requires verified LV1 repository ss/param/product/mode' not in result.stderr:
        raise AssertionError(('unbound product mode',mode,result.returncode,result.stderr[-1000:]))
for mode,overrides,message in [
        ('product_mode_virtual_reset',{'PS3_PRODUCT_MODE':'factory-inactive'},b'product mode requires verified LV1 repository'),
        ('product_mode_virtual',{'PS3_PRODUCT_MODE':'factory-active'},b'single explicit factory-inactive virtual policy'),
        ('product_mode_virtual',{'PS3_PRODUCT_MODE':'factory-inactive','PS3_PRODUCT_MODE_DIAGNOSTIC':'reference-ff'},b'single explicit factory-inactive virtual policy')]:
    result=subprocess.run([sys.argv[1],mode],env={**os.environ,**overrides},capture_output=True,timeout=5)
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError(('virtual product-mode boundary',mode,overrides,result.returncode,result.stderr[-1000:]))
for mode,message in [('product_mode_masked',b'syscall whitelist profile requires audit number=873'),
                     ('product_mode_attributes',b'original SELF control attributes')]:
    result=subprocess.run([sys.argv[1],mode],capture_output=True,timeout=5)
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError((mode,result.returncode,result.stderr[-1000:]))
for profile,path,sm in [('invalid','/dev_flash/vsh/module/vsh.self','reference'),
                        ('reference-ff','/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN','reference'),
                        ('reference-ff','/dev_flash/vsh/module/vsh.self','')]:
    env={**os.environ,'PS3_PRODUCT_MODE_DIAGNOSTIC':profile,'PS3_SM_BOOT_DIAGNOSTIC':sm,'PS3_BOOT_PATH':path}
    result=subprocess.run([sys.argv[1],'product_mode_experimental'],capture_output=True,timeout=5,env=env)
    if result.returncode!=86 or b'product mode diagnostic requires explicit reference-ff, SM profile and original VSH boot path' not in result.stderr:
        raise AssertionError(('product mode diagnostic boundary',result.returncode,result.stderr[-1000:]))

result=subprocess.run([sys.argv[1],'bluetooth_profile'],capture_output=True,timeout=5,
                      env={**os.environ,'PS3_BLUETOOTH_DEVICES':'unverified-forwarding'})
if result.returncode!=86 or b'Bluetooth device routing must be explicitly configured' not in result.stderr:
    raise AssertionError((result.returncode,result.stderr[-1000:]))

for mode,message in [('stale-start',b'notification queue was destroyed or replaced'),
                     ('stale-queue',b'notification queue was destroyed or replaced'),
                     ('mixer',b'HLE mixing cannot run concurrently'),
                     ('raw-unimported',b'access to an unimported device mapping'),
                     ('raw-revoked',b'access to an unimported device mapping'),
                     ('unimported',b'access to an unimported device mapping'),
                     ('revoked',b'access to an unimported device mapping')]:
    result=subprocess.run([sys.argv[1],'rsxaudio',mode],capture_output=True,timeout=15)
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError((mode,result.returncode,result.stderr[-2000:]))

result=subprocess.run([sys.argv[1],'spu_admission','excess'],capture_output=True,timeout=15)
if result.returncode!=86 or b'SPU execution admission requires context switching resident=5 requested=2 limit=6' not in result.stderr:
    raise AssertionError(('SPU excess execution admission',result.returncode,result.stderr[-2000:]))

for mode,message in [('probe',b'host audio device metadata probe failed'),
                     ('secondary',b'secondary audio device metadata requires its original protocol')]:
    result=subprocess.run([sys.argv[1],'audio_device_info',mode],capture_output=True,timeout=15)
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError(('audio device info',mode,result.returncode,result.stderr[-2000:]))

for mode in ['surround','downmixer','option','wait','probe']:
    result=subprocess.run([sys.argv[1],'audio_configure',mode],capture_output=True,timeout=15)
    message=b'host audio configuration probe failed' if mode=='probe' else b'audio configuration requires implementation'
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError(('native audio configuration',mode,result.returncode,result.stderr[-2000:]))

for mode in ['mutation','ambiguous']:
    result=subprocess.run([sys.argv[1],'spu_system_group',mode],capture_output=True,timeout=15)
    if result.returncode!=86 or b'SPU initial image lacks exact AOT binding' not in result.stderr:
        raise AssertionError((mode,result.returncode,result.stderr[-2000:]))

for mode,message in [('foreign',b'crossed host workers'),('unregistered',b'inactive thread identity'),
                     ('process',b'crossed process ownership')]:
    result=subprocess.run([sys.argv[1],'scheduler',mode],capture_output=True,timeout=15)
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError((mode,result.returncode,result.stderr[-2000:]))

for mode,env,message in [('permission',{'PS3_USB_DEVICES':'none'},b'whitelist profile'),
                         ('routing',{'PS3_USB_DEVICES':'physical'},b'device routing')]:
    result=subprocess.run([sys.argv[1],'usb_empty',mode],env={**os.environ,**env},capture_output=True,timeout=15)
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError((mode,result.returncode,result.stderr[-2000:]))

result=subprocess.run([sys.argv[1],'thread_staged','live_priority'],capture_output=True,timeout=15)
if result.returncode!=86 or b'live thread priority requires scheduler propagation' not in result.stderr:
    raise AssertionError(('live priority',result.returncode,result.stderr[-2000:]))

for mode,message in [('prx_registration_namespace',b'HLE requires audit'),
                     ('prx_registration_version',b'cannot satisfy import/version'),
                     ('prx_registration_descriptor',b'original export descriptor changed'),
                     ('prx_registration_frame',b'valid caller frame')]:
    result=subprocess.run([sys.argv[1],mode],capture_output=True,timeout=15)
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError((mode,result.returncode,result.stderr[-2000:]))

for profile, path in [('invalid', '/dev_flash/vsh/module/vsh.self'), ('reference', '/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN')]:
    env = {**os.environ, 'PS3_SM_BOOT_DIAGNOSTIC': profile, 'PS3_BOOT_PATH': path}
    result = subprocess.run([sys.argv[1], 'sm_params', 'experimental'], env=env, capture_output=True, timeout=15)
    if result.returncode != 86 or b'explicit reference profile and VSH boot path' not in result.stderr:
        raise AssertionError(('experimental SM boundary', result.returncode, result.stderr[-2000:]))

for mode, message in (('semaphore_post_identity', b'semaphore waiter has no guest identity'),
                      ('semaphore_post_priority', b'semaphore waiter has no guest priority')):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or message not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))

for mode in ('rsx_context_vblank_head', 'rsx_context_vblank_secondary', 'rsx_context_vblank_fixed', 'rsx_context_vblank_reserved'):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'RSX VBlank source requires verified clock' not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))

for mode in ('gpu_protected_read', 'gpu_protected_write'):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'compressed RSX memory access' not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))

for mode in ('mfc_protected_get', 'mfc_protected_put'):
    result = subprocess.run([sys.argv[2], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'compressed RSX memory access' not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))

result = subprocess.run([sys.argv[1], 'input_query_unverified'], capture_output=True, timeout=15)
if result.returncode != 86 or b'input manager query requires audit' not in result.stderr:
    raise AssertionError(('unsupported input query', result.returncode, result.stderr[-2000:]))

result = subprocess.run([sys.argv[1], 'input_wrapper_normal'], capture_output=True, timeout=15,
                        env={**os.environ,'PS3_USB_DEVICES':'none','PS3_BLUETOOTH_DEVICES':'none'})
if result.returncode:raise AssertionError(('normal input wrapper initialization',result.returncode,result.stderr[-2000:]))
result = subprocess.run([sys.argv[1], 'input_wrapper_routes'], capture_output=True, timeout=15,
                        env={**os.environ,'PS3_USB_DEVICES':'physical','PS3_BLUETOOTH_DEVICES':'none'})
if result.returncode!=86 or b'Move enumeration needs explicit USB/Bluetooth routing' not in result.stderr:
    raise AssertionError(('Move routing',result.returncode,result.stderr[-2000:]))
result = subprocess.run([sys.argv[1], 'input_wrapper_unverified'], capture_output=True, timeout=15)
if result.returncode != 86 or b'gamepad wrapper command requires audit' not in result.stderr:
    raise AssertionError(('unsupported input wrapper command', result.returncode, result.stderr[-2000:]))

for mode in ('process_io_unbound', 'process_io_other'):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'[native-blocked]' not in result.stderr:
        raise AssertionError(('process privilege without verified metadata', mode, result.returncode, result.stderr[-2000:]))

for mode in ('config_producer_unverified', 'config_filter_unverified', 'config_mode_unverified'):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'config listener requires verified' not in result.stderr:
        raise AssertionError(('config unknown producer/filter/mode', mode, result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[1], 'config_bt_audio_routed'], capture_output=True, timeout=15,
                        env={**os.environ,'PS3_USB_DEVICES':'physical','PS3_BLUETOOTH_DEVICES':'none'})
if result.returncode != 86 or b'config listener requires verified' not in result.stderr:
    raise AssertionError(('USB audio listener with a device route', result.returncode, result.stderr[-2000:]))

for mode, message in (('net_infoctl_missing', b'notification pair names a missing object'),
                      ('net_infoctl_unaudited', b'control command requires audit command=0x64'),
                      ('net_eurus_link', b'Eurus link state notification requires audit'),
                      ('av_manager_ytrap', b'Y-trap filter setting requires audit'),
                      ('av_manager_mute', b'AV MULTI audio mute state requires audit'),
                      ('net_socket_send', b'socket call requires audit command=0x2C5'),
                      ('net_loopback_traffic', b'loopback traffic requires audit command=0x7F000001'),
                      ('net_ethernet_address', b'Ethernet request requires audit command=0x8040691A'),
                      ('net_ethernet_control', b'Ethernet control requires audit command=0x80010000'),
                      ('time_rtc_eeprom', b'syscon EEPROM offset 0x48C06 requires audit')):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or message not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))

result = subprocess.run([sys.argv[1], 'config_pad_unverified'], capture_output=True, timeout=15)
if result.returncode != 86 or b'USB pad descriptor bytes 14-21 need measured HID interface data' not in result.stderr:
    raise AssertionError(('pad manager descriptor without HID data', result.returncode, result.stderr[-2000:]))

for mode in ('config_once_match',):
    result=subprocess.run([sys.argv[1],mode],capture_output=True,timeout=5)
    if result.returncode!=86 or b'matching one-shot listener requires lifecycle audit' not in result.stderr:
        raise AssertionError((mode,result.returncode,result.stderr[-1000:]))

for mode in ('access_unbound', 'access_elevated', 'access_delegated', 'access_command', 'authority_normalize'):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'[native-blocked]' not in result.stderr:
        raise AssertionError(('access-control unimplemented grants are never denied or fabricated', mode,
                              result.returncode, result.stderr[-2000:]))

for mode in ('music_missing_export', 'resc_missing_export', 'userinfo_missing_export',
             'search_missing_export', 'np_missing_export', 'avc2_missing_export',
             'pamf_missing_export', 'sail_missing_export', 'fiber_missing_export', 'gem_missing_export',
             'camera_missing_export'):
    result = subprocess.run([sys.argv[3], sys.argv[4], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'owner has no prepared export' not in result.stderr:
        raise AssertionError(('original client ownership', mode, result.returncode, result.stderr[-2000:]))

result = subprocess.run([sys.argv[3], sys.argv[4], 'lv2dbg_missing_export'], capture_output=True, timeout=15)
if result.returncode != 86 or b'original LV2DBG owner has no prepared export' not in result.stderr:
    raise AssertionError(('LV2DBG ownership', result.returncode, result.stderr[-2000:]))

with tempfile.TemporaryDirectory() as tmp:
    bootflag = Path(tmp) / 'data' / 'bootflag.dat'
    bootflag.parent.mkdir()
    for data, expected in ((None, 1), (b'', 0), (b'\x10', 0), (b'\0\x10', 1),
                           (b'\x10\0' + b'\xff' * 6, 0), (b'\0\x90' + b'\0' * 6, 1)):
        if data is not None:
            bootflag.write_bytes(data)
        result = subprocess.run([sys.argv[1], 'lv2dbg_selector'], capture_output=True, timeout=15,
                                env=dict(os.environ, PS3_HDD0_ROOT=tmp))
        if result.returncode or f'[lv2dbg-cex] {expected}'.encode() not in result.stdout:
            raise AssertionError(('LV2DBG original selection and ABI preservation', data, result.returncode,
                                  result.stdout, result.stderr[-2000:]))

for mode in ('atrac_missing_export', 'adec_missing_export'):
    result = subprocess.run([sys.argv[3], sys.argv[4], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'original ATRAC/ADEC owner has no prepared export' not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))

for mode in ('http_missing_export', 'ssl_missing_export'):
    result = subprocess.run([sys.argv[3], sys.argv[4], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'original HTTP/SSL owner has no prepared export' not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))

for mode in ('pending', 'reset'):
    result = subprocess.run([sys.argv[1], 'sm_params', mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'System Manager service 11 boot message is unavailable' not in result.stderr:
        raise AssertionError(('missing System Manager message', mode, result.returncode, result.stderr[-2000:]))

result = subprocess.run([sys.argv[1], 'process_debug_unbound'], capture_output=True, timeout=15)
if result.returncode != 86 or b'requires original SELF control attributes' not in result.stderr:
    raise AssertionError(('unbound process control', result.returncode, result.stderr[-2000:]))

for mode, expected in (('opcode', b'filesystem control requires audit'),
                       ('process_opcode', b'isolated process LV2/SPU/RSX'),
                       ('mount', b'filesystem control C0000006 mount requires audit')):
    result = subprocess.run([sys.argv[1], 'fs_udf_query', mode], capture_output=True, timeout=15)
    if result.returncode != 86 or expected not in result.stderr:
        raise AssertionError(('filesystem control', mode, result.returncode, result.stderr[-2000:]))

for mode in ('memory_page_unknown', 'hle', 'ppu', 'indirect', 'indirect_null', 'ppu_null_read', 'storage_budget', 'syscall', 'unaudited_syscall', 'mapper_named_pointer', 'rsx_memory_query', 'rsx_memory_attributes', 'rsx_context_flags', 'rsx_context_multiple', 'rsx_context_iomap_flags', 'rsx_context_iomap_overlap', 'rsx_context_iounmap_backend', 'rsx_context_iounmap_main', 'rsx_context_attribute', 'rsx_context_fifo_pending', 'rsx_context_device_attribute', 'rsx_context_sync_mode', 'rsx_context_tile_compressed', 'rsx_context_zcull_backend', 'rsx_context_zcull_overlap', 'rsx_context_semaphore_backend', 'rsx_context_semaphore_dma', 'rsx_context_device_release', 'rsx_context_reference_backend', 'rsx_context_queue_backend', 'rsx_context_queue_metadata', 'rsx_context_scanout_backend', 'strncmp_invalid', 'video_clock_reverse', 'video_clock_edge', 'audio_probe', 'audio_option', 'mutex_shared', 'mutex_adaptive', 'mutex_queue_inherit', 'rw_no_thread', 'tty_channel', 'language_other', 'spu', 'fs_not_ready',
             'spu_indirect', 'spu_missing', 'spu_missing_async', 'spu_missing_job', 'sysutil_no_dispatcher',
             'provider_not_registered', 'gcm_unaudited', 'gcm_debug_level', 'tile_compressed', 'io_unbacked',
             'callback_missing', 'callback_ct_missing', 'thread_flags', 'thread_exit_unowned', 'raw_spu_unreviewed',
             'audited_not_registered', 'once_invalid', 'spurs_missing_policy', 'spurs_poll',
             'memory_unbacked', 'memory_overlap', 'string_unterminated', 'spu_image_protected', 'sdk_missing', 'gcm_timestamp_index', 'gcm_prepared_multiple', 'gcm_prepared_backend_missing', 'rtc_calendar_invalid'):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'[native-blocked]' not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
    if mode == 'strncmp_invalid' and b'invalid or unbounded string comparison' not in result.stderr:
        raise AssertionError((mode, 'comparison guard was not reached', result.stderr[-2000:]))
payload = bytes(i % 251 for i in range(0x4011))
for mode in ('tty', 'tty_spu'):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=15)
    if result.returncode or result.stdout.count(payload) != 1:
        raise AssertionError((mode, 'TTY actual bytes/count, binary data, invalid pointers', result.returncode, len(result.stdout)))
for code, expected in (('pt-br', 17), ('en-gb', 18), ('zh-t', 10), ('ja', 0), ('19', 19)):
    result = subprocess.run([sys.argv[1], 'language'], capture_output=True, timeout=15,
                            env=dict(os.environ, PS3_LANG=code))
    if result.returncode or f'[language-value] {expected}'.encode() not in result.stdout:
        raise AssertionError(('system language', code, result.returncode, result.stdout, result.stderr))
result = subprocess.run([sys.argv[1], 'language'], capture_output=True, timeout=15,
                        env=dict(os.environ, PS3_LANG='unsupported'))
if result.returncode != 86 or b'[native-blocked]' not in result.stderr:
    raise AssertionError(('unmapped system language', result.returncode, result.stderr))
result = subprocess.run([sys.argv[2], 'unsupported'], capture_output=True, timeout=15)
for button, expected in (('cross', 1), ('circle', 0), ('invalid', None), (None, None)):
    environment = dict(os.environ)
    environment.pop('PS3_ENTER_BUTTON', None)
    if button is not None: environment['PS3_ENTER_BUTTON'] = button
    preference = subprocess.run([sys.argv[1], 'enter_button'], capture_output=True, timeout=15, env=environment)
    if expected is None:
        if preference.returncode != 86 or b'enter button requires' not in preference.stderr:
            raise AssertionError(('missing/invalid enter preference', button, preference.returncode, preference.stderr))
    elif preference.returncode or f'[language-value] {expected}'.encode() not in preference.stdout:
        raise AssertionError(('enter preference', button, preference.returncode, preference.stdout, preference.stderr))
    ipc=subprocess.run([sys.argv[1],'sysutil_service','confirm_button'],capture_output=True,timeout=5,env=environment)
    if ipc.returncode!=(86 if expected is None else 0):
        raise AssertionError(('enter preference IPC',button,ipc.returncode,ipc.stderr[-2000:]))
if result.returncode != 86 or b'[native-blocked] unsupported SPU instruction' not in result.stderr:
    raise AssertionError(('SPU unsupported instruction', result.returncode, result.stderr[-2000:]))
print('Verified HLE, direct/indirect PPU, LV2 and SPU interpreter/instruction fail-closed paths')
result = subprocess.run([sys.argv[5], 'device_missing'], capture_output=True, timeout=15)
if result.returncode != 86 or b'audio output cannot consume a complete block' not in result.stderr:
    raise AssertionError(('missing audio device', result.returncode, result.stderr[-2000:]))
for mode, expected in (('variant_mutation', b'SPU AOT variant mismatch'), ('variant_unowned', b'unprepared SPU target='),
                       ('variant_unbound', b'SPU AOT variant owner is not bound')):
    result = subprocess.run([sys.argv[2], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or expected not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'code_mutation'], capture_output=True, timeout=15)
if result.returncode != 86 or b'[native-blocked] SPU compiled code changed' not in result.stderr:
    raise AssertionError(('SPU compiled code mutation', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'code_entry_mutation'], capture_output=True, timeout=15)
if (result.returncode != 86 or b'SPU compiled code changed' not in result.stderr or
        b'first=0x3 expected=0x83 actual=0x82' not in result.stderr):
    raise AssertionError(('SPU entry byte comparison and mismatch diagnostic', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'code_known_mutation'], capture_output=True, timeout=15)
if (result.returncode != 86 or b'SPU compiled code changed' not in result.stderr or
        b'first=0x0 expected=0x40 actual=0x00' not in result.stderr):
    raise AssertionError(('SPU kept comparison after a reported write', result.returncode, result.stderr[-2000:]))
for mode in ('code_listed_mutation', 'code_oversize_mutation'):
    result = subprocess.run([sys.argv[2], mode], capture_output=True, timeout=15)
    if (result.returncode != 86 or b'SPU compiled code changed' not in result.stderr or
            b'first=0x7 expected=0x00 actual=0x01' not in result.stderr):
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
for mode in ('whole_write', 'whole_load', 'whole_foreign'):
    result = subprocess.run([sys.argv[2], mode], capture_output=True, timeout=15)
    if (result.returncode != 86 or b'canonical=0x12040' not in result.stderr or
            b'SPU compiled code changed' not in result.stderr):
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'code_moved_mutation'], capture_output=True, timeout=15)
if (result.returncode != 86 or b'canonical=0x07000 delta=4096' not in result.stderr or
        b'SPU compiled code changed' not in result.stderr):
    raise AssertionError(('relocated SPU kept comparison after a write', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'code_get_mutation'], capture_output=True, timeout=15)
if (result.returncode != 86 or b'SPU compiled code changed' not in result.stderr or
        b'first=0x7 expected=0x00 actual=0x01' not in result.stderr):
    raise AssertionError(('SPU kept comparison after a changed GET', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'code_store_mutation'], capture_output=True, timeout=15)
if result.returncode != 86 or b'SPU compiled code changed' not in result.stderr:
    raise AssertionError(('SPU quadword store over running code', result.returncode, result.stderr[-2000:]))
for mode in ('merged_active_mutation', 'merged_future_mutation'):
    result = subprocess.run([sys.argv[2], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'SPU compiled code changed' not in result.stderr:
        raise AssertionError(('merged SPU chunk byte verification', mode, result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'verified_reloc_reclaimed_active_mutation'], capture_output=True, timeout=15)
if result.returncode != 86 or b'SPU compiled code changed' not in result.stderr:
    raise AssertionError(('reclaimed SPU owner bypassed active-code protection', result.returncode, result.stderr[-1000:]))
result = subprocess.run([sys.argv[2], 'verified_reloc_switch_active_mutation'], capture_output=True, timeout=15)
if result.returncode != 86 or b'SPU compiled code changed' not in result.stderr:
    raise AssertionError(('SPU active function change reused an obsolete writable range', result.returncode, result.stderr[-1000:]))
result = subprocess.run([sys.argv[2], 'verified_reloc_active_mutation'], capture_output=True, timeout=15)
if result.returncode != 86 or b'[native-blocked] SPU compiled code changed' not in result.stderr:
    raise AssertionError(('relocated SPU active code mutation', result.returncode, result.stderr[-2000:]))
for mode in ('verified_reloc_boundary_mutation', 'verified_reloc_unsorted_boundary_mutation',
             'verified_reloc_overlap_boundary_mutation', 'verified_reloc_gap_mutation', 'verified_reloc_end_mutation'):
    result = subprocess.run([sys.argv[2], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'[native-blocked] SPU compiled code changed' not in result.stderr:
        raise AssertionError(('relocated SPU code interval mutation', mode, result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'overlay_mutation'], capture_output=True, timeout=15)
if result.returncode != 86 or b'[native-blocked] SPU compiled code changed' not in result.stderr:
    raise AssertionError(('SPU streamed code mutation', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'overlay_stale_return'], capture_output=True, timeout=15)
if result.returncode != 86 or b'[native-blocked] SPU compiled code changed' not in result.stderr:
    raise AssertionError(('SPU return to retired code', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'spurs_service_unprepared'], capture_output=True, timeout=15)
if result.returncode != 86 or b'[native-blocked] unprepared SPU target=' not in result.stderr:
    raise AssertionError(('SPURS original service ownership', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[2], 'stop_unowned'], capture_output=True, timeout=15)
if result.returncode != 86 or b'[native-blocked] SPU halt without owned execution engine' not in result.stderr:
    raise AssertionError(('SPU stop execution ownership', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[3], sys.argv[4], 'changed_export'], capture_output=True, timeout=15)
if result.returncode != 86 or b'[native-blocked] original PRX export descriptor changed' not in result.stderr:
    raise AssertionError(('PRX export mutation', result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[3], sys.argv[4], 'not_started'], capture_output=True, timeout=15)
if result.returncode != 86 or b'export called before original library linkage' not in result.stderr:
    raise AssertionError(('PRX module-start order', result.returncode, result.stderr[-2000:]))
for mode, expected in (('changed_start', b'start descriptor changed'), ('bad_start_abi', b'start violated PPU ABI')):
    result = subprocess.run([sys.argv[3], sys.argv[4], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or expected not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
result = subprocess.run([sys.argv[3], sys.argv[4], 'missing_export'], capture_output=True, timeout=15)
if result.returncode != 86 or b'[native-blocked] original cellSpurs owner has no prepared export' not in result.stderr:
    raise AssertionError(('PRX ownership fallback', result.returncode, result.stderr[-2000:]))
for mode in ('gcm_missing_export', 'gcm_missing_private'):
    result = subprocess.run([sys.argv[3], sys.argv[4], mode], capture_output=True, timeout=15)
    if result.returncode != 86 or b'original GCM owner has no prepared export' not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
if sys.platform == 'win32':
    for mode in ('pressure', 'sensors', 'actuator', 'state_error', 'state_denied'):
        result = subprocess.run([str(Path(sys.argv[1]).with_name('ps3-native-pad.exe')), mode], capture_output=True, timeout=15)
        expected = b'actuator request did not reach the host device' if mode == 'actuator' else b'controller data mode is not backed by measured host fields'
        if mode in ('state_error', 'state_denied'):
            expected = b'XInput state query failed port=0 status=0x' + (b'800401F0' if mode == 'state_error' else b'00000005')
        if result.returncode != 86 or expected not in result.stderr:
            raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
