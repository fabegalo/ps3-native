"""Accept absent PRX metadata and reject malformed metadata before the CRT runs."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

exe, source = sys.argv[1:]
original = Path(source).read_bytes()
with tempfile.TemporaryDirectory(prefix='ps3native-prx-') as directory:
    image = Path(directory) / 'process.elf'
    empty = struct.pack('>II6Q', 0x60000002, 0, 0, 0, 0, 0, 0, 0)
    for offset in (0, 0x400):
        data = bytearray(original)
        data[0x3A8:0x3E0] = empty
        struct.pack_into('>Q', data, 0x3B0, offset)
        image.write_bytes(data)
        result = subprocess.run([exe, 'prx_process_empty', str(image)], capture_output=True, timeout=15)
        assert result.returncode == 0, (offset, result.returncode, result.stderr[-2000:])
    # An empty placeholder does not replace or duplicate a real process resident.
    real = original[0x3A8:0x3E0]
    for parameters in (empty + real, real + empty):
        data = bytearray(original) + original[0x300:0x3A8] + parameters
        struct.pack_into('>Q', data, 32, len(original))
        struct.pack_into('>H', data, 56, 5)
        image.write_bytes(data)
        result = subprocess.run([exe, 'prx_process', str(image)], capture_output=True, timeout=15)
        assert result.returncode == 0, (result.returncode, result.stderr[-2000:])
    data = bytearray(original)
    data[0x3A8:0x3E0] = empty
    struct.pack_into('>Q', data, 0x3D0, 1)
    image.write_bytes(data)
    result = subprocess.run([exe, 'prx_process_empty', str(image)], capture_output=True, timeout=15)
    assert result.returncode == 1, (result.returncode, result.stderr[-2000:])
    for offset, value in [(0x400, 0x1000), (0x404, 0),
                          (0x41C, 0x20000), (0x418, 0x30000), (0x41C, 0x40000)]:
        data = bytearray(original)
        struct.pack_into('>I', data, offset, value)
        image.write_bytes(data)
        result = subprocess.run([exe, 'prx_process', str(image)], capture_output=True, timeout=15)
        assert result.returncode == 1, (offset, value, result.returncode, result.stderr[-2000:])
print('Empty PRX placeholders preserve resident state; truncated metadata and invalid import ranges rejected')
