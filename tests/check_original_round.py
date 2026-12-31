"""Original SPURS observation never creates tasks or fabricates GPU reports."""
import os
import subprocess
import sys

for slow in (False, True):
    env = dict(os.environ)
    for name in ('GCM_REPORT_SPU_HOLD_MS', 'GCM_ROUND_RING', 'GCM_ROUND_TASKSET', 'GCM_METHOD_HIST'):
        env.pop(name, None)
    if slow:
        env['GCM_METHOD_HIST'] = '1'
    for mode, reason, config in (
        ('spurs_original_round', None, {}),
        ('spurs_original_round_scope', None, {'GCM_ROUND_TASKSET': '33000'}),
        ('spurs_original_round', b'invalid original SPURS taskset selection', {'GCM_ROUND_TASKSET': '33001'}),
        ('spurs_original_round', b'invalid original SPURS taskset selection', {'GCM_ROUND_TASKSET': '100033000'}),
        ('spurs_original_round', b'invalid original SPURS taskset selection', {'GCM_ROUND_TASKSET': '33000junk'}),
        ('spurs_original_round', b'selected original SPURS taskset is not registered in this process', {'GCM_ROUND_TASKSET': '35000'}),
        ('spurs_original_round_identity', b'original SPURS taskset identity changed', {}),
        ('rsx_context_report_round', None, {}),
        ('rsx_context_report_round_scope', None, {'GCM_ROUND_TASKSET': '33000'}),
        ('rsx_context_report_round_expired', b'original SPURS report hold expired', {}),
        ('rsx_context_report_consumer', None, {'GCM_RECDBG': '1'}),
        ('rsx_context_report_bystander', None, {}),
        ('rsx_context_report_consumer_getb', None, {}),
        ('rsx_context_report_consumer_getf', None, {}),
        ('rsx_context_report_consumer_getl', None, {}),
        ('rsx_context_report_consumer_getl_collision', None, {}),
        ('rsx_context_report_consumer_getl_collision_reread', None, {}),
        ('rsx_context_report_consumer_staggered', None, {}),
        ('rsx_context_report_consumer_staggered_early', None, {}),
        ('rsx_context_report_consumer_staggered_early_renewed', None, {}),
        ('rsx_context_report_consumer_workload', None, {}),
        ('rsx_context_report_consumer_workload_switch', None, {}),
        ('rsx_context_report_consumer_workload_switch_reread', None, {}),
        ('rsx_context_report_consumer_workload_switch_other_owner', None, {}),
        ('rsx_context_report_consumer_stale', None, {}),
        ('rsx_context_report_consumer_failed', None, {}),
        ('rsx_context_report_consumer_recreated', None, {}),
        ('rsx_context_report_consumer_expired', None, {'GCM_RECDBG': '1'}),
        ('rsx_context_report_publication', None, {'GCM_REPORT_SPU_HOLD_MS': '0'}),
        ('rsx_context_report_publication', None, {'GCM_REPORT_SPU_HOLD_MS': '1', 'GCM_ROUND_RING': 'FFFFFFF0,1'}),
        ('rsx_context_report_publication', b'invalid original SPURS report coordination configuration',
         {'GCM_REPORT_SPU_HOLD_MS': '-1'}),
        ('rsx_context_report_publication', b'invalid original SPURS report coordination configuration',
         {'GCM_REPORT_SPU_HOLD_MS': '1', 'GCM_ROUND_RING': 'FFFFFFFFFFFFFFF0,1'}),
        ('rsx_context_report_publication', b'invalid original SPURS report coordination configuration',
         {'GCM_REPORT_SPU_HOLD_MS': '1', 'GCM_ROUND_RING': 'FFFFFFF0,2'}),
    ):
        result = subprocess.run([sys.argv[1], mode], env=env | config, capture_output=True, timeout=25)
        if result.returncode != (86 if reason else 0) or (reason and reason not in result.stderr):
            raise AssertionError((slow, mode, config, result.returncode, result.stderr[-3000:]))
        if mode in ('rsx_context_report_consumer', 'rsx_context_report_consumer_expired'):
            events = [line for line in result.stderr.splitlines() if line.startswith(b'[report-yield]')]
            pending = b'1' if mode.endswith('_expired') else b'0'
            if (len(events) != 1 or b'seq=1 ' not in events[0] or
                    b'[report-resume] seq=1 set=00033000 pending=' + pending not in result.stderr):
                raise AssertionError(result.stderr[-3000:])
print('Fast/slow original taskset, report consumption, selected scope, resume, identity, timeout and configuration controls passed')
