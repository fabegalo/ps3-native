import subprocess
import sys

for mode, reason in (
    ('uninitialized', b'compressed colour needs full guest initialization'),
    ('partial_clear', b'compressed colour needs full guest initialization'),
    ('overlap', b'overlapping compressed colour outputs need verified ordering'),
    ('msaa4_overlap', b'overlapping compressed colour outputs need verified ordering'),
    ('cpu_read', b'compressed RSX memory access'),
    ('upload_guard', b'compressed texture CPU upload needs retained GPU view'),
    ('upload_guard_cross', b'compressed texture CPU upload needs retained GPU view'),
    ('texture_initial_unknown', b'compressed texture alias needs verified conversion'),
    ('texture_initial_cpu', b'compressed RSX memory access'),
    *((f'texture_unused{kind}', b'compressed texture alias needs verified conversion')
      for kind in ('_read', '_unknown_read', '_bad_flow', '_alpha')),
    ('depth_overlap', b'compressed colour overlaps active depth/stencil'),
    ('zero_alias', b'compressed colour needs full guest initialization'),
    ('zero_feedback', b'compressed texture alias needs verified conversion'),
    *((f'texture_{kind}', b'compressed texture alias needs verified conversion')
      for kind in ('feedback', 'alias', 'format', 'pitch', 'extent', 'border', 'mips', 'remap')),
):
    result = subprocess.run([sys.argv[1], 'mrt_compressed_' + mode],
                            capture_output=True, timeout=15)
    assert result.returncode == 86 and reason in result.stderr, (
        mode, result.returncode, result.stdout[-500:], result.stderr[-1500:])
print('Compressed MRT rejects uninitialized targets, incomplete clears, overlapping outputs, physical CPU reads/uploads and unsupported texture views')
