import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory(prefix='ps3-native-fat-') as temporary:
    image = Path(temporary).resolve() / 'flash.fat'
    def run(expected=0):
        result = subprocess.run([sys.argv[1], 'fat_volume', str(image)], capture_output=True, timeout=20)
        assert result.returncode == expected, (result.returncode, result.stderr[-2000:])
    run()
    raw = image.read_bytes()
    word = lambda offset: struct.unpack_from('<H', raw, offset)[0]
    assert len(raw) == 16 * 1024 * 1024 and word(510) == 0xAA55
    assert word(11) == 512 and raw[13] == 4 and word(19) == 32768
    fat_size = word(22) * 512
    assert raw[512:512 + fat_size] == raw[512 + fat_size:512 + 2 * fat_size]
    root = 512 + 2 * fat_size
    data = root + word(17) * 32
    assert raw[root:root + 11] == b'ETC        ' and raw[root + 11] == 0x16
    first = word(root + 26)
    assert first == 2
    def chain(cluster):
        sequence = []
        while cluster < 0xFFF8:
            assert 2 <= cluster < (len(raw) - data) // 2048 + 2 and cluster not in sequence
            sequence.append(cluster)
            cluster = word(512 + 2 * cluster)
        return sequence
    assert len(chain(first)) == 2  # The directory grew when its first cluster filled.
    entries = data + (first - 2) * 2048
    assert raw[entries:entries + 11] == b'.          '
    assert raw[entries + 32:entries + 43] == b'..         '
    assert word(entries + 32 + 26) == 0
    assert raw[entries + 64:entries + 75] == b'BACKUP     '
    assert word(entries + 64 + 26) == 3
    image.with_suffix('.fat.next').write_bytes(raw[:4096])  # A session ended inside a transaction.
    run()  # New process, no directory or permission sidecar.
    assert image.read_bytes() == raw
    assert raw[entries + 96 + 11] == 0x0F
    for offset, replacement in ((11, b'\0\0'), (512 + 4, b'\x02\0'),
                                (entries + 96 + 13, bytes([raw[entries + 96 + 13] ^ 1, raw[entries + 96 + 14]]))):
        damaged = bytearray(raw)
        damaged[offset:offset + 2] = replacement
        if offset == 512 + 4:
            damaged[offset + fat_size:offset + fat_size + 2] = replacement
        image.write_bytes(damaged)
        digest = hashlib.sha256(damaged).digest()
        run(10)
        assert hashlib.sha256(image.read_bytes()).digest() == digest
    assert not image.with_suffix('.fat.next').exists()
    env = {k: v for k, v in os.environ.items() if not k.startswith('PS3_')}
    root = Path(temporary).resolve()
    (root / 'dev_flash2').mkdir()
    env.update(PS3_STORAGE_PROFILE='virtual-fat16-v1', PS3_FLASH2_ROOT=str(root / 'dev_flash2'),
               PS3_FLASH2_VOLUME=str(root / 'dev_flash2.fat'), PS3_VFS_DISC='none')
    result = subprocess.run([sys.argv[1], 'storage_volume'], env=env, capture_output=True, timeout=20)
    assert result.returncode == 0, (result.returncode, result.stdout[-1000:], result.stderr[-2000:])
    assert list((root / 'dev_flash2').iterdir()) == []
    before = (root / 'dev_flash2.fat').read_bytes()
    result = subprocess.run([sys.argv[1], 'storage_volume_fallback'], env=env, capture_output=True, timeout=20)
    assert result.returncode == 86 and b'host directory fallback is forbidden' in result.stderr, result.stderr[-2000:]
    assert (root / 'dev_flash2.fat').read_bytes() == before
