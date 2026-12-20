"""Read a bounded D3D12 post-VS capture and check the viewport probe."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def draws(path):
    with path.open('rb') as stream:
        magic, skip, count, stride = struct.unpack('<4I', stream.read(16))
        if magic != 0x31565350 or not 1 <= count <= 2048 or stride != 8448:
            raise ValueError('Invalid post-VS header')
        vertices = 0
        for ordinal in range(skip, skip + count):
            frame, draw, epoch, vs, fp, target, indexed, n, written = struct.unpack('<9I', stream.read(36))
            vertices += n
            if not n or vertices > 262144 or written != n // 3 * 48:
                raise ValueError(f'Incomplete stream output at draw {ordinal}')
            constants = stream.read(stride)
            data = stream.read(written // 16 * 276)
            if len(constants) != stride or len(data) != written // 16 * 276:
                raise ValueError(f'Truncated draw {ordinal}')
            yield (ordinal, frame, draw, epoch, vs, fp, target, indexed), constants, data
        if stream.read(1):
            raise ValueError('Unexpected trailing data')


def viewport_probe(executable, mode, selected=None):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'probe.bin'
        env = dict(os.environ, PS3_NATIVE_POST_VS=str(path), PS3_NATIVE_POST_RANGE='0:2')
        if selected:
            env['PS3_NATIVE_POST_RANGE'] += f':{selected}'
        env.pop('RSX_CAP_TRIGGER', None)
        subprocess.run([executable, mode], env=env, check=True, timeout=60)
        if selected and selected != 6:
            # No draw matched. A short stream must never be mistaken for a
            # completed capture, and filtering must not affect viewport output.
            if path.stat().st_size != 16:
                raise ValueError('Unexpected vertices in filtered capture')
            return
        records = list(draws(path))
        if len(records) != 2:
            raise ValueError('Expected two viewport draws')
        for (key, _, data), (cx, cy, sx) in zip(records, [(24, 48, 16), (56, 8, 8)]):
            corners = set()
            for slot, vertex, clip in struct.iter_unpack('<I256s16s', data):
                x, y, z, w = struct.unpack_from('<4f', vertex)
                corners.add((x, y))
                expected = ((cx + x * sx) / 32 - 1, 1 - (cy - y * 8) / 32, 0.5, 1)
                if (z, w) != (0, 1) or struct.unpack('<4f', clip) != expected:
                    raise ValueError((key, slot, struct.unpack('<4f', clip), expected))
            if len(data) != 6 * 276 or corners != {(-1, 1), (1, 1), (1, -1), (-1, -1)}:
                raise ValueError('Missing quad vertices')


if __name__ == '__main__':
    for mode in ('viewport_transform', 'viewport_split'):
        viewport_probe(sys.argv[1], mode)
    viewport_probe(sys.argv[1], 'viewport_split', 6)
    viewport_probe(sys.argv[1], 'viewport_split', 3)
