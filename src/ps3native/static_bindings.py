"""Resolve fixed original ELF or prepared PRX data exports before PRX AOT generation."""
from pathlib import Path
import hashlib
import re
import struct


def providers(specifications):
    symbols, records, inputs = {}, [], {}
    if not isinstance(specifications, (tuple, list)) or len(specifications) > 32:
        raise ValueError('Static providers must be a bounded sequence')
    for specification in specifications:
        if not isinstance(specification, dict) or set(specification) not in ({'source', 'exports'}, {'source', 'exports', 'prepared'}):
            raise ValueError('Static provider needs its original ELF and export table')
        path = Path(specification['source']).resolve()
        data = path.read_bytes()
        prepared = 'prepared' in specification
        # A prepared original PRX provides from its relocated image at the base
        # its own preparation fixed; its identity stays the original PRX bytes.
        if (len(data) < 64 or data[:7] != b'\x7fELF\x02\x02\x01' or
                struct.unpack_from('>HH', data, 16) != ((0xFFA4 if prepared else 2), 21)):
            raise ValueError('Static data provider must be an original PPC64 executable ELF or prepared PRX')
        base, image = 0, None
        if prepared:
            import json
            directory = Path(specification['prepared']).resolve()
            receipt = json.loads((directory / 'receipt.json').read_text())
            key = receipt.get('key', {})
            name = f'relocated/{path.stem}_image.bin'
            image_path = directory / name
            image = image_path.read_bytes()
            if (receipt.get('stage') != 'original-prx-aot-generated' or
                    key.get('source_sha256') != hashlib.sha256(data).hexdigest() or
                    receipt.get('outputs', {}).get(name) != hashlib.sha256(image).hexdigest() or
                    type(key.get('base')) is not int):
                raise ValueError('Static PRX provider must match its verified preparation')
            base = key['base']
            inputs[str(image_path)] = hashlib.sha256(image).hexdigest()
        offset = struct.unpack_from('>Q', data, 32)[0]
        width, count = struct.unpack_from('>HH', data, 54)
        if width != 56 or not 0 < count <= 128 or offset + width * count > len(data):
            raise ValueError('Invalid static provider program headers')
        loads = []
        for i in range(count):
            kind, flags, file, address, _, size, memory, _ = struct.unpack_from('>IIQQQQQQ', data, offset + i * width)
            if kind != 1:
                continue
            address += base
            if size > memory or file + size > len(data) or address + memory > 0x100000000:
                raise ValueError('Static provider segment exceeds its file or address space')
            if image is not None:
                if address - base + memory > len(image):
                    raise ValueError('Static provider segment exceeds its prepared image')
                file = address - base
            loads.append((file, address, size, memory, flags))
        ordered = sorted((a, a + m) for _, a, _, m, _ in loads if m)
        if not ordered or any(b > c for (_, b), (c, _) in zip(ordered, ordered[1:])):
            raise ValueError('Invalid or overlapping static provider segments')
        source_bytes = data if image is None else image

        def read(address, length):
            for file, start, size, _, _ in loads:
                if start <= address and address + length <= start + size:
                    return source_bytes[file + address - start:file + address - start + length]
            raise ValueError('Static provider metadata is not file-backed')

        def word(address):
            return struct.unpack('>I', read(address, 4))[0]

        table = specification['exports']
        if type(table) is not int or table < 0 or table & 3:
            raise ValueError('Invalid static provider export table address')
        header = read(table, 28)
        attributes, functions, variables, tls = struct.unpack_from('>4H', header, 4)
        if header[0] != 28 or attributes not in (1, 9) or tls or not 0 < variables <= 4096 or functions > 4096:
            raise ValueError('Unsupported static provider export header')
        name_address, nids, targets = struct.unpack_from('>3I', header, 16)
        name = bytearray()
        for i in range(256):
            value = read(name_address + i, 1)[0]
            if not value:
                break
            name.append(value)
        else:
            raise ValueError('Unterminated static provider library name')
        library = name.decode('ascii')
        if not re.fullmatch(r'[A-Za-z_][A-Za-z_0-9]*', library):
            raise ValueError('Invalid static provider library name')
        read(nids, 4 * (functions + variables))
        read(targets, 4 * (functions + variables))
        digest = hashlib.sha256(data).hexdigest()
        inputs[str(path)] = digest
        mapped = [(address, address + memory) for _, address, _, memory, _ in loads if memory]
        bound, seen = 0, set()
        for i in range(functions, functions + variables):
            nid, address = word(nids + 4 * i), word(targets + 4 * i)
            if (library, nid) in symbols or nid in seen:
                raise ValueError('Duplicate static data export')
            seen.add(nid)
            # A value outside the loaded image (VSH mms_db 0xFA607CF3 = 0x974)
            # is no data address: it stays unbound, so a reference to it fails.
            # Constants may live in the read-only segment (x3_mdimp4 0xDE464C86).
            if any(a <= address < b for a, b in mapped):
                symbols[library, nid] = dict(address=address, sha256=digest, mapped=mapped)
                bound += 1
        if not bound:
            raise ValueError('Static provider has no mapped data export')
        record = dict(source=str(path), sha256=digest, exports=table, library=library)
        if prepared:
            record['prepared'] = str(Path(specification['prepared']).resolve())
        records.append(record)
    return symbols, records, inputs


def bind_reference(image, base, text, library, nid, kind, slot, addend, provider):
    word = kind == 1
    if not isinstance(image, bytearray) or kind not in (1, 4, 6) or not 0 <= addend <= 0x7fffffff:
        raise ValueError('Unsupported static data instruction fixup')
    if word:
        # ADDR32 is a pointer in the consumer's data, never part of its code.
        if slot & 3 or slot < base or slot - base + 4 > len(image) or slot < text[1] and slot + 4 > text[0]:
            raise ValueError('Unsupported static data word fixup')
    elif ((slot & 3) != 2 or slot - base < 2 or slot - base + 2 > len(image) or
            not text[0] <= slot - 2 or slot + 2 > text[1]):
        raise ValueError('Unsupported static data instruction fixup')
    value = provider['address'] + addend
    if value > 0xffffffff or not any(a <= value < b for a, b in provider['mapped']):
        raise ValueError('Static data reference exceeds its original provider')
    if word:
        struct.pack_into('>I', image, slot - base, value)
        return library, nid, provider['address'], provider['sha256'], slot, kind, addend, value
    instruction = struct.unpack_from('>I', image, slot - base - 2)[0]
    opcode = instruction >> 26
    if (kind == 6 and opcode != 15) or (kind == 4 and opcode != 14 and not 32 <= opcode <= 55):
        raise ValueError('Static data fixup does not match its compiled instruction')
    immediate = ((value + 0x8000) >> 16 if kind == 6 else value) & 0xffff
    struct.pack_into('>H', image, slot - base, immediate)
    return library, nid, provider['address'], provider['sha256'], slot, kind, addend, immediate
