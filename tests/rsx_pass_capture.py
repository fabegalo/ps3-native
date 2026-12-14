"""Check the actual copies from two submissions before their scanout."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def read_capture(path):
    planes = {}
    with path.open('rb') as stream:
        surface = None
        stage = 'pass'
        while line := stream.readline(4096):
            fields = line.decode('ascii').split()
            if fields[0] == 'linear':
                stage = fields[1]
            elif fields[0] == 'surface':
                surface = (stage, int(fields[1]), int(fields[3]))
                stage = 'pass'
            elif fields[0] == 'copy':
                if not surface or surface in planes:
                    raise ValueError('Ambiguous surface')
                planes[surface] = tuple(map(int, fields[1:]))
                surface = None
            elif fields[0] == 'end':
                if fields[-1] != '0':
                    raise ValueError('Incomplete capture')
                data = stream.read()
                if len(data) != int(fields[3]):
                    raise ValueError('Truncated planes')
                return planes, data
    raise ValueError('Missing scanout')


def probe(executable):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'passes.bin'
        env = dict(os.environ, PS3_NATIVE_PASS_FILE=str(path), PS3_NATIVE_PASS_RANGE='1:1')
        env.pop('RSX_CAP_TRIGGER', None)
        subprocess.run([executable, 'pass_capture'], env=env, check=True, timeout=60)
        planes, data = read_capture(path)
        for plane, (width, inside, outside) in enumerate([
                (4, 0xffffffff, 0), (4, 0x800000, 0xffffff), (1, 0x5a, 0x5a)]):
            start, size, pitch, fmt = planes['pass', 1, plane]
            for x, y, expected in [(8, 40, inside), (55, 7, inside), (40, 40, outside)]:
                offset = start + y * pitch + x * width
                value = int.from_bytes(data[offset:offset + width], 'little')
                if plane == 1:
                    value &= 0xffffff
                if offset + width > start + size or value != expected:
                    raise ValueError((plane, fmt, x, y, value, expected))
        before, _, pitch, _ = planes['pass', 1, 0]
        after, _, scan_pitch, _ = planes['scanout', 1, 0]
        for row in range(64):
            a, b = before + row * pitch, after + row * scan_pitch
            if data[a:a + 256] != data[b:b + 256]:
                raise ValueError(f'Scanout changed row {row}')


if __name__ == '__main__':
    probe(sys.argv[1])
