import subprocess
import sys

for mode in ('copy', 'small', 'small_alignment', 'small_offset', 'small_size', 'readonly', 'truncated', 'outside', 'alignment', 'ls_end',
             'ea_end', 'size', 'zero', 'list', 'atomic', 'domain', 'channel', 'read', 'count'):
    result = subprocess.run([sys.argv[1], 'isolated_dma', mode], capture_output=True, timeout=8)
    if mode in ('copy', 'small'):
        assert result.returncode == 0 and b'GET/PUT' in result.stdout, (mode, result.returncode, result.stderr)
    else:
        reason = b'isolated SPU channel' if mode in ('channel', 'read', 'count') else b'isolated SPU DMA:'
        assert result.returncode == 86 and reason in result.stderr, (mode, result.returncode, result.stderr)
