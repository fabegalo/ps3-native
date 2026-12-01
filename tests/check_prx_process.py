"""Reject malformed process PRX metadata before the original CRT can use it."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

exe, source = sys.argv[1:]
original = Path(source).read_bytes()
with tempfile.TemporaryDirectory(prefix='ps3native-prx-') as directory:
    image = Path(directory) / 'process.elf'
    for offset, value in [(0x400, 0x1000), (0x404, 0),
                          (0x41C, 0x20000), (0x418, 0x30000), (0x41C, 0x40000)]:
        data = bytearray(original)
        struct.pack_into('>I', data, offset, value)
        image.write_bytes(data)
        result = subprocess.run([exe, 'prx_process', str(image)], capture_output=True, timeout=15)
        assert result.returncode == 1, (offset, value, result.returncode, result.stderr[-2000:])
print('Process PRX bounds: declared length, magic, reversed and unbacked import ranges rejected')
