"""Every specialized entry checks bytes nobody proved since the last write and rejects invalid metadata."""
import subprocess
import sys

for mode in ('first', 'middle', 'last', 'reentry', 'negative', 'bounds', 'null', 'empty'):
    result = subprocess.run([sys.argv[1], 'inline_guard_' + mode],
                            capture_output=True, timeout=10)
    assert result.returncode == 86, (mode, result.returncode, result.stderr[-2000:])
    assert b'SPU compiled code changed' in result.stderr, (mode, result.stderr[-2000:])
    if mode in ('first', 'middle', 'last', 'reentry'):
        offset = {'first': 0, 'middle': 8, 'last': 15, 'reentry': 15}[mode]
        assert f'first=0x{offset:X} '.encode() in result.stderr, result.stderr[-2000:]

for mode in ('store_blocks_code','store_loops_code','store_ranges_code'):
    result=subprocess.run([sys.argv[1],mode],capture_output=True,timeout=10)
    assert result.returncode==86 and b'SPU compiled code changed' in result.stderr,(mode,result.returncode,result.stderr[-2000:])

result=subprocess.run([sys.argv[1],'target_diagnostic'],capture_output=True,timeout=10)
assert result.returncode==86 and b'unprepared SPU target=0x3FFF0' in result.stderr,(result.returncode,result.stderr[-2000:])
code=[line for line in result.stderr.splitlines() if line.startswith(b'[spu-target-code]')]
assert code==[b'[spu-target-code] '+b' '.join(f'{0xD0000000+word:08X}'.encode() for word in range(16))],code
