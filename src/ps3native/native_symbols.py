"""Give verified original AOT images distinct host symbols without changing guest PCs."""
import hashlib
import json
from pathlib import Path
import re
import sys


def firmware_symbols(directory, output):
    directory, output = Path(directory), Path(output)
    receipt = json.loads((directory / 'receipt.json').read_text(encoding='utf-8'))
    source = receipt['key']['source_sha256']
    if not re.fullmatch('[0-9a-f]{64}', source):
        raise ValueError('Invalid original image identity')
    names = set()
    for name in ('lift/ppu_recomp.c', 'lift/ppu_recomp.h', 'bundle.cpp'):
        data = (directory / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != receipt['outputs'][name]:
            raise ValueError('Original AOT symbol input changed')
        names.update(re.findall(r'\bfunc_[0-9A-Fa-f_]+\b', data.decode('utf-8')))
    if not names:
        raise ValueError('Original AOT has no prepared functions')
    text = '#pragma once\n' + ''.join(f'#define {name} prx_{source}_{name}\n' for name in sorted(names))
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text(encoding='utf-8') != text:
        output.write_text(text, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    firmware_symbols(*sys.argv[1:])
