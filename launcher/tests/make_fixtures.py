"""Synthetic launcher test content: two PS3-shaped game folders (PARAM.SFO and an
empty USRDIR) and a PS3UPDAT.PUP container holding only a version entry. None of it
is console software, firmware or key material; it only exercises identification."""
import json
import locale
import shutil
import struct
import sys
from pathlib import Path


def param_sfo(values):
    """A little-endian PSF 0x101 with UTF-8 string entries (format 0x204), keys sorted."""
    keys, data, entries = b'', b'', []
    for key in sorted(values):
        raw = values[key].encode('utf-8') + b'\0'
        size = (len(raw) + 3) & ~3
        entries.append(struct.pack('<HHIII', len(keys), 0x204, len(raw), size, len(data)))
        keys += key.encode('ascii') + b'\0'
        data += raw.ljust(size, b'\0')
    keys = keys.ljust((len(keys) + 3) & ~3, b'\0')
    key_start = 20 + 16 * len(entries)
    return struct.pack('<4s4I', b'\0PSF', 0x101, key_start, key_start + len(keys), len(entries)) + b''.join(entries) + keys + data


def pup(version):
    """SCEUF container: one entry (id 0x100, the version text) after a 64-byte table row."""
    body = version.encode('ascii')
    header_size = 48 + 64
    header = b'SCEUF\0\0\0' + struct.pack('>5Q', 1, 1, 1, header_size, len(body))
    entry = struct.pack('>3Q8x', 0x100, header_size, len(body))
    return (header + entry).ljust(header_size, b'\0') + body


def game(folder, title, title_id, category):
    (folder / 'USRDIR').mkdir(parents=True)
    (folder / 'PARAM.SFO').write_bytes(param_sfo({'TITLE': title, 'TITLE_ID': title_id, 'APP_VER': '01.00',
                                                  'CATEGORY': category, 'PS3_SYSTEM_VER': '01.0000'}))


# A saved language other than the system's shows whether the window applies it at start.
def settings(root):
    language = 'en' if (locale.getlocale()[0] or '').lower().startswith(('pt', 'portuguese')) else 'pt-BR'
    (root / 'data').mkdir(parents=True)
    (root / 'data/settings.json').write_text(json.dumps({'schema': 1, 'language': language}), encoding='utf-8')


if __name__ == '__main__':
    root = Path(sys.argv[1])
    shutil.rmtree(root, ignore_errors=True)
    settings(root)
    content = root / 'content'
    game(content / 'games' / 'Launcher Test Disc' / 'PS3_GAME', 'Launcher Test Disc', 'NPXX00001', 'DG')
    game(content / 'games' / 'hdd' / 'NPXX00002', 'Launcher Test HDD Game', 'NPXX00002', 'HG')
    (content / 'firmware').mkdir(parents=True)
    (content / 'firmware' / 'PS3UPDAT.PUP').write_bytes(pup('0.00'))
    (content / 'notes.txt').write_text('ignored by folder scans\n')
    print('fixtures:', content)
