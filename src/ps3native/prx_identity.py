"""Derive load identity and audited backing geometry from verified PRX inputs."""
import json
from pathlib import Path
import re
import struct


def own_sources(receipt):
    """The prepared PRX itself: prepared PRX static providers are inputs too."""
    return [Path(p) for p, h in receipt['inputs'].items()
            if Path(p).suffix == '.prx' and h == receipt['key']['source_sha256']]


def attach_self(root, directory, source):
    """Add verified original location metadata without regenerating identical AOT."""
    from ps3native.firmware import firmware_artifacts
    from ps3native.catalog import digest
    from ps3native.session import _self_metadata
    directory,source=Path(directory).resolve(),Path(source).resolve()
    firmware_artifacts(Path(root),directory)
    path=directory/'receipt.json';before=path.read_bytes();receipt=json.loads(before)
    originals=own_sources(receipt)
    if (len(originals)!=1 or source.name!=originals[0].stem+'.sprx' or
        source.parts[-4:-1] not in (('dev_flash','sys','external'),('dev_flash','sys','internal'),('dev_flash','vsh','module'))):
        raise ValueError('Original SELF location does not match its PRX')
    existing=[p for p in receipt['inputs'] if Path(p).suffix=='.sprx']
    if existing and existing!=[str(source)]:raise ValueError('Original PRX already has another SELF identity')
    _self_metadata(source,originals[0])
    sha=digest(source)
    if receipt['inputs'].get(str(source))!=sha:
        receipt['inputs'][str(source)]=sha
        if path.read_bytes()!=before:raise ValueError('Original PRX receipt changed during identity binding')
        temporary=path.with_suffix('.identity.tmp')
        if temporary.exists():raise ValueError('Another original identity update is pending')
        try:
            temporary.write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf-8')
            temporary.replace(path)
        finally:
            if temporary.exists():temporary.unlink()
    firmware_artifacts(Path(root),directory)
    return identity(directory)


def identity(directory):
    directory = Path(directory)
    receipt = json.loads((directory / 'receipt.json').read_text(encoding='utf-8'))
    sources = own_sources(receipt)
    if len(sources) != 1 or not re.fullmatch(r'[A-Za-z0-9_]+', sources[0].stem):
        raise ValueError('Invalid original PRX identity')
    source = sources[0]; filename = source.stem + '.sprx'
    guest_path = '/dev_flash/sys/external/' + filename
    selves = [Path(p) for p in receipt['inputs'] if Path(p).suffix == '.sprx']
    if selves:
        if len(selves) != 1 or selves[0].name != filename or selves[0].parts[-4:-1] not in (
                ('dev_flash', 'sys', 'external'), ('dev_flash', 'sys', 'internal'), ('dev_flash', 'vsh', 'module')):
            raise ValueError('Original PRX location is not verified')
        guest_path = '/' + '/'.join(selves[0].parts[-4:])
    data = source.read_bytes()
    phoff = struct.unpack_from('>Q', data, 32)[0]
    headers = [struct.unpack_from('>IIQQQQQQ', data, phoff + i*56)
               for i in range(struct.unpack_from('>H', data, 56)[0])]
    info = next(p[4] for p in headers if p[0] == 1)
    first, last = struct.unpack_from('>II', data, info + 0x24)
    imports = struct.unpack_from('>II', data, info + 0x2C)
    exports = json.loads(next((directory / 'relocated').glob('*_exports.json')).read_text(encoding='utf-8'))
    # Retail 4.93 0x85374 groups by type/flags and packs memsz at p_align;
    # 0x869EC/0x7FE80 allocate each region in 64 KiB pages. 0x85374 compares
    # flags only to group, so original RWX text (7, 0x400007) charges alike.
    # Other PH types, alignment/page modes and compressed layouts require
    # their own audit.
    groups = {}; supported = True
    for kind, flags, offset, va, physical, filesz, memsz, align in headers:
        if kind == 0x700000A4:
            continue
        if kind != 1 or flags not in (5, 6, 7, 0x400005, 0x400007, 0x600006) or not align or align & (align-1) or align > 0x10000:
            supported = False; break
        if filesz > memsz:
            raise ValueError('Invalid PRX segment size')
        size, maximum = groups.get((kind, flags), (0, 0))
        groups[kind, flags] = ((size + align-1) & -align) + memsz, max(maximum, align)
    charge = sum((max(size, alignment) + 0xFFFF) & ~0xFFFF for size, alignment in groups.values()) if supported else 0
    if charge > 0xFFFFFFFF:
        raise ValueError('Original PRX backing exceeds the address space')
    base = receipt['key']['base']
    return {'filename': filename, 'guest_path': guest_path, 'memory_bytes': charge,
            'stop_opd': int(exports['exports'].get('!syslib',{}).get('0xAB779874','0'),16),
            'attributes': struct.unpack_from('>H',data,info)[0],
            'supported': set(exports['exports'].get('!syslib', {})) <= {'0xBC9A0086', '0xAB779874', '0x3AB9A95E'},
            'begin': base + first, 'end': base + last,
            'import_begin': base + imports[0], 'import_end': base + imports[1]}
