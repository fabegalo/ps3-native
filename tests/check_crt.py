import os
import subprocess
import sys

exe, elf = sys.argv[1:]
result = subprocess.run([exe, elf, 'crt'], capture_output=True, timeout=15,
                        env={**os.environ, 'CELLMARK_HOLD': '1', 'YDKJ_NOEXIT': '1'})
if result.returncode != 17 or b'CRT fixture:' not in result.stdout or b'sys_process_exit(code=17)' not in result.stdout:
    raise AssertionError(('process CRT entry/exit', result.returncode, result.stdout[-2000:], result.stderr[-2000:]))
for mode, message in (('crt_return', b'process CRT returned'), ('crt_game_return', b'process CRT returned'),
                      ('crt_descriptor', b'process CRT descriptor changed'),
                      ('crt_exit_payload', b'LV2 requires audit syscall=22'),
                      ('crt_export_early', b'export called before original library linkage'),
                      *[(name, b'process CRT handoff') for name in ('crt_repeat', 'crt_thread', 'crt_toc', 'crt_tls', 'crt_stack')]):
    result = subprocess.run([exe, elf, mode], capture_output=True, timeout=15)
    if result.returncode != 86 or message not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stdout[-2000:], result.stderr[-2000:]))

result = subprocess.run([exe, elf, 'prx_lifecycle'], capture_output=True, timeout=15)
if result.returncode or b'PRX fixture:' not in result.stdout:
    raise AssertionError(('PRX lifecycle', result.returncode, result.stdout[-2000:], result.stderr[-2000:]))
for mode, message in [('prx_early', b'export called before original library linkage'),
                      ('prx_path', b'not prepared'), ('prx_location', b'unprepared load location'), ('prx_flags', b'load flags/options'),
                      ('prx_repeat_load', b'repeated load/reference'),
                      ('prx_failure', b'original module start failed'),
                      ('prx_thread', b'different starter'), ('prx_descriptor', b'original start descriptor changed'),
                      ('prx_export_table', b'original export table changed'),
                      ('prx_batch_flags', b'batch flags/options'), ('prx_batch_unknown', b'not prepared'),
                      ('prx_batch_early', b'export called before original library linkage')]:
    result = subprocess.run([exe, elf, mode], capture_output=True, timeout=15)
    if result.returncode != 86 or message not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stdout[-2000:], result.stderr[-2000:]))

result = subprocess.run([exe, elf, 'prx_batch_output'], capture_output=True, timeout=15)
if result.returncode or b'PRX batch:' not in result.stdout:
    raise AssertionError(('PRX batch copy-out', result.returncode, result.stdout[-2000:], result.stderr[-2000:]))
result = subprocess.run([exe, elf, 'prx_container'], capture_output=True, timeout=15)
if result.returncode or b'PRX container:' not in result.stdout:
    raise AssertionError(('PRX container', result.returncode, result.stdout[-2000:], result.stderr[-2000:]))
result = subprocess.run([exe, elf, 'prx_container_process'], capture_output=True, timeout=15)
if result.returncode or b'PRX container:' not in result.stdout:
    raise AssertionError(('Isolated PRX container lifecycle', result.returncode, result.stdout[-2000:], result.stderr[-2000:]))
result = subprocess.run([exe, elf, 'prx_container_path'], capture_output=True, timeout=15)
if result.returncode != 86 or b'not prepared' not in result.stderr:
    raise AssertionError(('PRX container location', result.returncode, result.stdout[-2000:], result.stderr[-2000:]))
for mode,message in [('prx_container_thread',b'different stopper'),('prx_container_after_stop',b'before original library linkage'),
                     ('prx_container_unstarted_unload',b'loaded/starting image requires audit'),
                     ('prx_container_repeat_completion',b'no active original stop'),
                     ('prx_container_active',b'inactive original PRX'),('prx_container_after_unload',b'inactive original PRX')]:
    result=subprocess.run([exe,elf,mode],capture_output=True,timeout=15)
    if result.returncode!=86 or message not in result.stderr:
        raise AssertionError((mode,result.returncode,result.stdout[-2000:],result.stderr[-2000:]))
result=subprocess.run([exe,elf,'prx_container_refuse'],capture_output=True,timeout=15)
if result.returncode or b'PRX stop refusal:' not in result.stdout:
    raise AssertionError(('PRX stop refusal',result.returncode,result.stdout[-2000:],result.stderr[-2000:]))
result=subprocess.run([exe,elf,'static_elf_stop_public'],capture_output=True,timeout=15)
if result.returncode!=86 or b'public static data consumer teardown requires audit' not in result.stderr:
    raise AssertionError(('Public static consumer stop',result.returncode,result.stdout[-2000:],result.stderr[-2000:]))
