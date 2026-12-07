import subprocess
import sys
import os

for mode, reason in (('inline_constants_object', b'unaudited RSX image object'),
                     ('clear_bound_textures_fetch', b'compressed texture alias needs verified conversion'),
                     ('view_guest_offset', b'guest local colour address exceeds RSX memory space'),
                     ('mrt_unknown', b'MRT draw requires original per-target masks and blend enables'),
                     ('mrt_main_unmapped', b'main colour draw format, mapping or pitch unsupported'),
                     ('mrt_main_pitch', b'main colour draw format, mapping or pitch unsupported'),
                     ('mrt_main_readonly', b'main colour draw format, mapping or pitch unsupported'),
                     ('mrt_main_partial_clear', b'partial color clear requires shader clear'),
                     ('mrt_main_zero_mask', b'masked interior main colour needs a non-consuming attachment'),
                     ('zcull_alias_reset_stale', b'overlapping ZCULL use needs verified invalidation'),
                     ('zcull_alias_reset_depth_stencil_missing', b'overlapping ZCULL use needs verified invalidation'),
                     ('msaa_clear_extent', b'compressed depth format, pitch or extent unsupported'),
                     ('msaa_clear_export', b'multisample depth texture needs verified sample export'),
                     ('surface_dma_main', b'main colour clear format, mapping or GPU operation unsupported'),
                     ('surface_dma_draw', b'main colour draw format, mapping or pitch unsupported'),
                     ('surface_dma_unbound', b'active RSX colour surface DMA needs verified backing'),
                     ('surface_dma_depth', b'active RSX depth surface DMA needs verified backing'),
                     ('main_clear_unmapped', b'main colour clear format, mapping or GPU operation unsupported'),
                     ('main_clear_pitch', b'main colour clear format, mapping or GPU operation unsupported'),
                     ('main_clear_offset', b'main colour clear format, mapping or GPU operation unsupported'),
                     ('main_clear_format', b'main colour clear format, mapping or GPU operation unsupported'),
                     ('main_clear_multisample', b'main colour clear format, mapping or GPU operation unsupported'),
                     ('main_clear_partial_channels', b'main colour clear format, mapping or GPU operation unsupported'),
                     ('main_clear_tiled', b'main colour clear format, mapping or GPU operation unsupported'),
                     ('zcull_msaa_draw', b'multisample rasterization needs a verified sample layout'),
                     ('zcull_msaa_clear', b'clear surface origin or multisampling requires audit'),
                     ('zcull_msaa_dirty', b'backend cannot apply ZCULL region'),
                     ('zcull_msaa_unknown', b'multisample rasterization needs a verified sample layout'),
                     ('zcull_views_ambiguous', b'ambiguous ZCULL depth views require verified region priority'),
                     ('color_tile_cpu', b'compressed RSX memory access'),
                     ('color_download_scaled',b'compressed colour transfer format, sampling or destination unsupported'),
                     ('color_download_no_backend',b'compressed colour transfer requires a valid initialized GPU source'),
                     ('color_download_uninitialized',b'compressed colour needs full guest initialization'),
                     ('color_download_initial_nonzero',b'compressed colour transfer requires a valid initialized GPU source'),
                     ('color_download_initial_rebind',b'compressed colour transfer requires a valid initialized GPU source'),
                     ('color_download_initial_alias',b'compressed colour transfer requires a valid initialized GPU source'),
                     ('color_download_unmapped',b'compressed colour transfer requires a valid initialized GPU source'),
                     ('color_tile_draw', b'multisample rasterization needs a verified sample layout'),
                     ('color_tile_pitch', b'compressed colour draw, format or alias'),
                     ('color_tile_uninitialized', b'compressed colour needs full guest initialization'),
                     ('color_tile_single_uninitialized', b'compressed colour needs full guest initialization'),
                     ('color_tile_dirty_unbind', b'compressed RSX tiles need validated ownership transition'),
                     ('inline_constants_unbound', b'RSX image method before an audited object binding'),
                     ('inline_constants_format', b'unaudited RSX inline color format'),
                     ('inline_constants_reinit', b'RSX image method before an audited object binding'),
                     ('inline_constants_reinit_format', b'unaudited RSX inline color format'),
                     ('depth_bounds_no_depth', b'enabled depth bounds needs verified D3D12 implementation'),
                     ('zcull_alias_pending', b'overlapping ZCULL use needs verified invalidation'),
                     ('zcull_alias_live', b'overlapping ZCULL use needs verified invalidation'),
                     ('zcull_alias_partial_corner', b'overlapping ZCULL use needs verified invalidation'),
                     ('zcull_alias_partial_texture', b'depth texture conversion requires initialized source planes'),
                     ('zcull_alias_depth_texture_stencil', b'depth texture conversion requires initialized source planes'),
                     ('zcull_alias_dirty', b'backend cannot apply ZCULL region'),
                     ('compressed_cpu_read', b'compressed RSX memory access'),
                     ('compressed_cpu_write', b'compressed RSX memory access'),
                     ('compressed_copy', b'compressed RSX memory access'),
                     ('compressed_alias', b'compressed tile alias'),
                     ('compressed_pitch', b'compressed depth format'),
                     ('compressed_uninitialized', b'needs guest depth/stencil initialization'),
                     ('compressed_dirty_unbind', b'compressed RSX tiles need validated ownership transition'),
                     ('zcull_uninitialized', b'needs guest depth/stencil initialization'),
                     ('zcull_format', b'does not cover the depth surface format or extent'),
                     ('report_unmapped', b'RSX report unsupported or invalid'),
                     ('report_misaligned', b'RSX report unsupported or invalid'),
                     ('conditional_unmapped', b'invalid conditional render'),
                     ('conditional_mode', b'invalid conditional render')):
    result = subprocess.run([sys.argv[1], mode], capture_output=True, timeout=20)
    if result.returncode != 86 or reason not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stderr[-2000:]))
print('GPU/FIFO: rejected uninitialized/incompatible depth, invalid report addresses and conditional modes')

for mode,reason in [('compressed_cpu_read',b'compressed RSX memory access'),
                    ('compressed_cpu_write',b'compressed RSX memory access'),
                    ('compressed_copy',b'compressed RSX memory access'),
                    ('compressed_alias',b'compressed tile alias'),
                    ('compressed_pitch',b'compressed depth format'),
                    ('compressed_aa',b'compressed depth format, pitch or extent unsupported'),
                    ('compressed_uninitialized',b'needs guest depth/stencil initialization'),
                    ('compressed_dirty_unbind',b'compressed RSX tiles need validated ownership transition')]:
    result=subprocess.run([sys.argv[1],mode,'10'],capture_output=True,timeout=20)
    if result.returncode!=86 or reason not in result.stderr:
        raise AssertionError(('mode10',mode,result.returncode,result.stderr[-2000:]))
print('Mode 10: physical bytes/aliases, incompatible geometry, missing initialization and dirty export remain blocked')

experimental={**os.environ,'PS3_MSAA_DIAGNOSTIC':'d3d12-standard-2x'}
for mode,reason in [('msaa_clear_export',b'multisample depth texture needs verified sample export'),
                    ('zcull_msaa_draw',b'multisample rasterization needs a verified sample layout')]:
    result=subprocess.run([sys.argv[1],mode],env=experimental,capture_output=True,timeout=20)
    if result.returncode!=86 or reason not in result.stderr:
        raise AssertionError(('native-msaa-diagnostic',mode,result.returncode,result.stderr[-2000:]))
result=subprocess.run([sys.argv[1],'probe'],env=experimental,capture_output=True,timeout=20)
if result.returncode or b'"type":2,"available":false' not in result.stdout:
    raise AssertionError(('native-msaa-diagnostic reports',result.returncode,result.stderr[-2000:]))
print('Native MSAA diagnostics retain unknown sample-export, AA-control and ZCULL_STATS guards')
experimental['PS3_MSAA_EXPORT_DIAGNOSTIC']='rpcs3-index-order'
for mode,reason in [('msaa_export_no_source',b'compressed texture has no native two-sample source'),
                    ('msaa_export_depth_feedback',b'native sample depth feedback needs verified ordering'),
                    ('msaa_export_stencil_uninitialized',b'native sample export source, initialization or view mismatch'),
                    ('msaa_export_feedback',b'native sample colour feedback needs verified ordering')]:
    result=subprocess.run([sys.argv[1],mode],env=experimental,capture_output=True,timeout=20)
    if result.returncode!=86 or reason not in result.stderr:
        raise AssertionError(('native-sample-export guard',mode,result.returncode,result.stderr[-2000:]))
result=subprocess.run([sys.argv[1],'probe'],env=experimental,capture_output=True,timeout=20)
if result.returncode or any(('"type":%d,"available":false'%kind).encode() not in result.stdout for kind in range(2,6)):
    raise AssertionError(('native-sample-export reports',result.returncode,result.stderr[-2000:]))
print('Expanded native sample diagnostics keep ZCULL_STATS 2..5 unavailable')
