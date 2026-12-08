"""Link the native service entry to original PAF and its static CRT offline."""
from pathlib import Path
import argparse
import hashlib
import json
import re
import struct
import sys

from ps3native.catalog import digest
from ps3native.dependency import dependency

VSH_SHA256 = '54f6216dd498da243132377b830fa17c74cbe564ec8b8ebd40c0a2b071a525fa'
CODE, DATA, TOC = 0x800000, 0x810000, 0x6F5558
CRT_MAIN_SLOT, CRT_MAIN_WORD = 0x104B8, 0x480AAC01
# Original VSH 0xCB590..0xCB5CC supplies this block before constructing PAF.
X3_CALLBACKS = (0x6D5FC8, 0x6D5FD0, 0x6D5FF0, 0x66AE18,
                0x6DDCA0, 0x6DDC70, 0x6DDC98, 0)


def image_offset(image, address, size):
    offset = struct.unpack_from('>Q', image, 32)[0]
    for i in range(struct.unpack_from('>H', image, 56)[0]):
        p = struct.unpack_from('>IIQQQQQQ', image, offset + i * 56)
        if p[0] == 1 and p[3] <= address and address + size <= p[3] + p[5] and p[2] + p[5] <= len(image):
            return p[2] + address - p[3]
    raise ValueError('Original UI CRT address is not file-backed')


def bind_crt_main(original, target=CODE):
    """Link the service program to the original static CRT before compilation."""
    entry = struct.unpack_from('>Q', original, 24)[0]
    if struct.unpack_from('>II', original, image_offset(original, entry, 8)) != (0x10230, TOC):
        raise ValueError('Original UI CRT entry changed')
    slot = image_offset(original, CRT_MAIN_SLOT, 4)
    if struct.unpack_from('>I', original, slot)[0] != CRT_MAIN_WORD:
        raise ValueError('Original UI CRT program-main binding changed')
    linked = bytearray(original)
    if target & 3 or not 0 <= target-CRT_MAIN_SLOT < 0x2000000:
        raise ValueError('Service main exceeds the original CRT branch range')
    struct.pack_into('>I', linked, slot, (18 << 26) | ((target - CRT_MAIN_SLOT) & 0x3FFFFFC) | 1)
    return bytes(linked), entry


def program(exports_header=0, continuation=0, additional_exports=()):
    def d(op, rt, ra, value): return (op << 26) | (rt << 21) | (ra << 16) | (value & 65535)
    words = [0x7C0802A6, d(62, 0, 1, 16), d(62, 1, 1, (-256 & 0xFFFC) | 1)]
    def call(address):
        pc = CODE + len(words) * 4
        words.append((18 << 26) | ((address - pc) & 0x3FFFFFC) | 1)
    def stage(number):
        words.extend([d(15, 9, 0, DATA >> 16), d(14, 0, 0, number), d(36, 0, 9, 0xC0)])
    # The original static CRT initializes its TLS, allocator and constructors.
    stage(3)
    words.append(d(15, 9, 0, DATA >> 16))
    for i, callback in enumerate(X3_CALLBACKS):
        words.extend([d(15, 0, 0, callback >> 16), d(24, 0, 0, callback), d(36, 0, 9, 0x200 + i * 4)])
    words.extend([d(15, 3, 0, DATA >> 16), d(14, 3, 3, 0x200)])
    # Original dependency preparation; 0x515294 additionally starts X3 device managers.
    call(0x5151E4)
    words.append((11 << 26) | (3 << 16))
    init_checks = [len(words)]; words.append(0)
    # The original initializer must install the original allocator descriptors.
    for i, callback in enumerate(X3_CALLBACKS[:3]):
        words.extend([d(15, 9, 0, 0x74), d(32, 9, 9, 0xF458 + i * 4),
                      d(15, 10, 0, callback >> 16), d(24, 10, 10, callback),
                      (31 << 26) | (9 << 16) | (10 << 11)])
        init_checks.append(len(words)); words.append(0)
    words.extend([d(15, 3, 0, DATA >> 16), d(14, 3, 3, 0x100)])
    call(0x354C84)  # Original PAF default parameter constructor.
    # VSH 0xD3A6C uses this compact profile; 0x4377FC requests its actual 5 MiB.
    words.extend([d(15,9,0,DATA>>16),d(15,0,0,0xA),d(36,0,9,0x100),d(36,0,9,0x108),
                  d(15,0,0,0x10),d(36,0,9,0x104),d(14,0,0,2),d(36,0,9,0x10C),
                  d(15,0,0,5),d(36,0,9,0x138)])
    words.append(d(14, 3, 0, 64))
    call(0x5FBE3C)  # The original caller allocates a 64-byte application.
    words.extend([0x7C7E1B78, d(15, 9, 0, DATA >> 16), d(36, 3, 9, 0xC4),
                  (11 << 26) | (3 << 16)])
    no_memory = len(words); words.append(0)
    words.extend([d(15, 4, 0, DATA >> 16), d(14, 4, 4, 0x100)])
    call(0x357254)  # Original PAF application constructor, not VSH main.
    for header in (*additional_exports,exports_header):
        if not header:continue
        words.extend([d(15,3,0,header>>16),d(24,3,3,header),
                      d(14,11,0,486),0x44000002,(11<<26)|(3<<16)])
        init_checks.append(len(words));words.append(0)
    stage(4)
    words.extend([d(15, 9, 0, 0x73), d(32, 9, 9, 0x191C), 0x7C09F000])
    wrong_application = len(words); words.append(0)
    if continuation:call(continuation)
    words.extend([d(14, 3, 0, 0), d(14, 11, 0, 41), 0x44000002])
    failed = len(words)
    words.extend([d(14, 3, 0, -1), d(14, 11, 0, 41), 0x44000002, 0x4E800020])
    for index, condition in [(no_memory, 12), (wrong_application, 4)] + [(i, 4) for i in init_checks]:
        words[index] = (16 << 26) | (condition << 21) | (2 << 16) | ((failed - index) * 4)
    return words


def frame_program():
    """Original VSH D4050 computes milliseconds once for Begin/Run/End."""
    def d(op,rt,ra,v):return op<<26|rt<<21|ra<<16|(v&65535)
    words=[0x7C0802A6,d(62,0,1,16),d(62,1,1,(-128&0xFFFC)|1),d(54,31,1,112)]
    def call(a):words.append(0x48000001|((a-(CODE+0x400+len(words)*4))&0x3FFFFFC))
    call(0x3981D4)
    words += [d(15,9,0,0x67),d(48,0,9,0xACFC), (59<<26)|(31<<21)|(1<<16)|(0<<6)|(25<<1)]
    for address in (0x356F20,0x356F94,0x356EFC):
        words += [d(15,9,0,DATA>>16),d(32,3,9,0xC4),(63<<26)|(1<<21)|(31<<11)|(72<<1)]
        call(address)
    words += [d(50,31,1,112),d(58,0,1,144),d(14,1,1,128),0x7C0803A6,0x4E800020]
    return words


def service_elf(original, words, *, entry=None, service=None, imports=(0, 0)):
    """Give the service its own entry/parameters; preserve each original load byte."""
    if (len(original) < 64 or original[:7] != b'\x7fELF\x02\x02\x01' or
            struct.unpack_from('>HH', original, 16) != (2, 21)):
        raise ValueError('Invalid original UI executable')
    offset = struct.unpack_from('>Q', original, 32)[0]
    width, count = struct.unpack_from('>HH', original, 54)
    if width != 56 or count > 128 or offset + width * count > len(original):
        raise ValueError('Invalid original UI program headers')
    headers = [struct.unpack_from('>IIQQQQQQ', original, offset + i * width) for i in range(count)]
    params = [p for p in headers if p[0] == 0x60000001]
    if len(params) != 1 or params[0][5] < 32 or params[0][2] + params[0][5] > len(original):
        raise ValueError('Original UI process metadata is unavailable')
    size, magic, _, sdk = struct.unpack_from('>4I', original, params[0][2])
    if not 32 <= size <= params[0][5] or magic != 0x13BCC5F6:
        raise ValueError('Invalid original UI process metadata')
    loads = [p for p in headers if p[0] == 1 and p[6]]
    tls = [p for p in headers if p[0] == 7]
    ordered = sorted((p[3], p[3] + p[6]) for p in loads)
    if (not loads or len(tls) != 1 or any(a < 0x10000 or b > CODE for a, b in ordered) or
            any(b > c for (_, b), (c, _) in zip(ordered, ordered[1:])) or len(words) * 4 > 0x1000):
        raise ValueError('Original UI image collides with its native entry')
    image = bytearray(0x1000); output = []
    for kind, flags, file, address, physical, size, memory, align in loads:
        if (file + size > len(original) or size > memory or not align or align & (align - 1) or
                align > 0x10000 or (address - file) & (align - 1)):
            raise ValueError('Original UI load exceeds its source')
        alignment = max(align, 0x1000)
        position = ((len(image) - address + alignment - 1) & -alignment) + address
        image.extend(bytes(position - len(image)))
        image.extend(original[file:file + size])
        output.append((kind, flags, position, address, physical, size, memory, align))
    code = (len(image) + 0xFFF) & ~0xFFF
    image.extend(bytes(code + 0x2000 - len(image)))
    struct.pack_into('>' + 'I' * len(words), image, code, *words)
    output.extend([(1, 5, code, CODE, CODE, 0x1000, 0x1000, 0x1000),
                   (1, 6, code + 0x1000, DATA, DATA, 0x1000, 0x1000, 0x1000)])
    if service is not None:
        if (len(service)<64 or service[:7]!=b'\x7fELF\x02\x02\x01' or
                struct.unpack_from('>HH',service,16)!=(2,21)):
            raise ValueError('Invalid shared service ELF')
        first=struct.unpack_from('>Q',service,32)[0]
        width,count=struct.unpack_from('>HH',service,54)
        if width!=56 or not 0<count<=16 or first+width*count>len(service):
            raise ValueError('Invalid shared service headers')
        for i in range(count):
            p=struct.unpack_from('>IIQQQQQQ',service,first+i*width)
            if p[0]!=1:continue
            kind,flags,file,address,physical,size,memory,align=p
            if (flags not in (5,6) or not size or size>memory or memory>0x10000 or
                    file+size>len(service) or address<0x820000 or address+memory>0x840000 or
                    not align or align&(align-1) or align>0x10000 or (address-file)&(align-1) or
                    any(address<q[3]+q[6] and q[3]<address+memory for q in output)):
                raise ValueError('Shared service load collides or exceeds its image')
            alignment=max(align,0x1000)
            position=((len(image)-address+alignment-1)&-alignment)+address
            image.extend(bytes(position-len(image)));image.extend(service[file:file+size])
            output.append((kind,flags,position,address,physical,size,memory,align))
        if len(output)!=len(loads)+4:
            raise ValueError('Shared service requires exactly two load segments')
    t = tls[0]
    backing = next((p for p in output if p[3] <= t[3] and t[3] + t[5] <= p[3] + p[5]), None)
    if not backing or t[5] > t[6]:
        raise ValueError('Original UI TLS is not file-backed')
    output.append((7, t[1], backing[2] + t[3] - backing[3], t[3], t[3], t[5], t[6], t[7]))
    output.extend([(0x60000001, 0, code + 0x1040, DATA + 0x40, DATA + 0x40, 32, 32, 4),
                   (0x60000002, 0, code + 0x1080, DATA + 0x80, DATA + 0x80, 32, 32, 4)])
    struct.pack_into('>16sHHIQQQIHHHHHH', image, 0, b'\x7fELF\x02\x02\x01' + bytes(9),
                     2, 21, 1, DATA if entry is None else entry, 64, 0, 0, 64, 56, len(output), 0, 0, 0)
    for i, header in enumerate(output): struct.pack_into('>IIQQQQQQ', image, 64 + i * 56, *header)
    struct.pack_into('>II', image, code + 0x1000, CODE, TOC)
    # Keep the original static libraries' SDK ABI; priority/stack describe our service.
    struct.pack_into('>8I', image, code + 0x1040, 32, 0x13BCC5F6, 1, sdk, 1001, 0x100000, 0x100000, 0)
    if imports[1]<imports[0]:raise ValueError('Invalid service import range')
    if imports[0]!=imports[1]:image_offset(original,imports[0],imports[1]-imports[0])
    struct.pack_into('>8I', image, code + 0x1080, 32, 0x1B434CEC, 4, 0, 0, 0, *imports)
    return bytes(image)


def lift_crt(original, target=CODE):
    from ppu_disasm import decode
    from ppu_lifter import PPULifter
    linked, entry = bind_crt_main(original,target)
    crt = PPULifter(prefix='ui_crt_')
    for start, end in ((0x10230, 0x1027C), (0x10338, 0x1050C)):
        offset = image_offset(linked, start, end-start)
        instructions = [decode(word[0], start + i * 4) for i, word in enumerate(struct.iter_unpack('>I', linked[offset:offset+end-start]))]
        crt.lift_function(instructions, start, end)
    crt.header_name = 'ui_crt.h'
    return crt, linked, entry


def crt_entry_bridge(original):
    """The static CRT consumes loader TLS registers clobbered by the PRX CRT."""
    image = service_elf(original, program())
    headers = [struct.unpack_from('>IIQQQQQQ', image, 64 + i * 56)
               for i in range(struct.unpack_from('>H', image, 56)[0])]
    tls = next(p for p in headers if p[0] == 7)
    return ('void ui_process_entry(ppu_context* ctx) {\n'
            'ctx->gpr[7]=ctx->thread_id;\n' +
            ''.join(f'ctx->gpr[{reg}]=0x{value:X}u;\n'
                    for reg, value in zip((8, 9, 10), (tls[3], tls[5], tls[6]))) +
            'ui_crt_func_00010230(ctx);\n}\n')


def elf_provider_definition(original, header):
    entry=image_offset(original,header,28)
    size,reserved,version,attributes,functions,variables,tls=struct.unpack_from('>BB5H',original,entry)
    if size!=28 or reserved or version!=1 or attributes!=1 or tls or not 0<variables<=4096 or functions+variables>4096:
        raise ValueError('Unsupported original ELF export table')
    name,nids,values=struct.unpack_from('>III',original,entry+16)
    text=image_offset(original,name,4)
    if original[text:text+4]!=b'paf\0':raise ValueError('Original PAF library name changed')
    ni=image_offset(original,nids,(functions+variables)*4)
    va=image_offset(original,values,(functions+variables)*4)
    symbols=[struct.unpack_from('>I',original,ni+i*4)+struct.unpack_from('>I',original,va+i*4)
             for i in range(functions,functions+variables)]
    first=struct.unpack_from('>Q',original,32)[0]
    loads=[struct.unpack_from('>IIQQQQQQ',original,first+i*56)
           for i in range(struct.unpack_from('>H',original,56)[0])]
    ranges=[(p[3],p[6]) for p in loads if p[0]==1 and p[6]]
    if len({n for n,a in symbols})!=len(symbols) or any(not any(b<=a<b+s for b,s in ranges) for n,a in symbols):
        raise ValueError('Original ELF variable export escapes or duplicates its image')
    return ('static const NativeLleDataExport elf_variables[]={\n'+
        ''.join(f'{{"paf",0x{nid:08X}u,0x{address:08X}u}},\n' for nid,address in symbols)+'};\n'+
        'static const NativeLleRange elf_ranges[]={'+','.join(f'{{0x{a:X}u,0x{s:X}u}}' for a,s in ranges)+'};\n'+
        'static const NativeLleElfProvider elf_provider{"'+hashlib.sha256(original).hexdigest()+'",elf_variables,'+
        str(len(symbols))+',elf_ranges,'+str(len(ranges))+'};\n')


def function_exports(original,header,library):
    at=image_offset(original,header,28)
    size,reserved,version,attributes,functions,variables,tls=struct.unpack_from('>BB5H',original,at)
    if size!=28 or reserved or version!=1 or attributes!=1 or tls or not 0<functions or functions+variables>4096:
        raise ValueError('Unsupported original static library export table')
    name,nids,values=struct.unpack_from('>III',original,at+16)
    text=image_offset(original,name,len(library)+1)
    if original[text:text+len(library)+1]!=library.encode('ascii')+b'\0':
        raise ValueError('Original static library identity changed')
    image_offset(original,nids,(functions+variables)*4)
    pointers=image_offset(original,values,(functions+variables)*4);result=set()
    for i in range(functions):
        opd=struct.unpack_from('>I',original,pointers+i*4)[0]
        code,toc=struct.unpack_from('>II',original,image_offset(original,opd,8))
        if code&3 or toc!=TOC:raise ValueError('Original static export descriptor changed')
        image_offset(original,code,4);result.add(code)
    return result


def artifacts(root, directory):
    directory = Path(directory).resolve()
    receipt_path = directory / 'receipt.json'
    receipt = json.loads(receipt_path.read_text(encoding='utf-8'))
    _, lock = dependency(Path(root))
    if receipt['stage'] != 'original-ui-service-aot' or receipt['pin'] != lock['commit']:
        raise ValueError('Original UI service preparation changed')
    result = {str(receipt_path): digest(receipt_path)}
    for name, expected in receipt['inputs'].items():
        if digest(Path(name)) != expected: raise ValueError('Original UI service input changed')
        result[name] = expected
    for name, expected in receipt['outputs'].items():
        path = (directory / name).resolve()
        if not path.is_relative_to(directory) or digest(path) != expected:
            raise ValueError('Original UI service output changed or escaped')
        result[str(path)] = expected
    return result


def generate(root, original, generation, output, self_source, audio_boot=None):
    root, original, generation, output, self_source = map(lambda p: Path(p).resolve(), (root, original, generation, output, self_source))
    _, lock = dependency(root)
    if digest(original) != VSH_SHA256:
        raise ValueError('Original PAF initialization has not been audited for this firmware revision')
    from ps3native.session import _self_metadata
    metadata = _self_metadata(self_source, original)
    receipt_path = generation / 'receipt.json'; receipt = json.loads(receipt_path.read_text())
    if (receipt['key']['input_sha256'] != VSH_SHA256 or receipt['key']['upstream']['commit'] != lock['commit'] or
            receipt['key']['guards_sha256'] != digest(root / 'src/ps3native/codegen.py')):
        raise ValueError('Original UI needs the current verified PPU AOT generation')
    inputs = {str(original): VSH_SHA256, str(receipt_path): digest(receipt_path), str(Path(__file__).resolve()): digest(Path(__file__))}
    inputs[str(self_source)] = digest(self_source)
    metadata_reader = root / 'src/ps3native/session.py'
    inputs[str(metadata_reader)] = digest(metadata_reader)
    for name in ('ppu_lifter.py', 'ppu_disasm.py'):
        tool = root / 'external/ps3recomp/tools' / name
        inputs[str(tool)] = digest(tool)
    names = set(); sources = []; tables = []
    for name, expected in receipt['outputs'].items():
        source = generation / name
        if Path(name).name != name or digest(source) != expected: raise ValueError('Original UI AOT output changed')
        inputs[str(source)] = expected
        if re.fullmatch(r'ppu_recomp_\d+\.cpp', name):
            sources.append(str(source))
            text = source.read_text(encoding='utf-8')
            names.update(re.findall(r'^void (func_[0-9A-F]{8})\(ppu_context\* ctx\) \{', text, re.M))
            if re.search(r'const\s+func_entry\s+function_table\[\]\s*=', text): tables.append(str(source))
    if len(tables) != 1 or not names or any(f'func_{a:08X}' not in names for a in (0x10230, 0x10338, 0x5FBE60, 0x10200, 0x5151E4, 0xCA630, 0xCA654, 0xCA9D8, 0x354C84, 0x5FBE3C, 0x357254)):
        raise ValueError('Original UI initializer is missing from AOT')
    sys.path.insert(0, str(root / 'external/ps3recomp/tools'))
    from ppu_disasm import decode
    from ppu_lifter import PPULifter
    original_bytes=original.read_bytes();service=None;imports=(0,0);target=CODE
    if audio_boot:
        audio_boot=Path(audio_boot).resolve();service=audio_boot.read_bytes();inputs[str(audio_boot)]=digest(audio_boot)
        target=0x820000
        # This original VSH internal import record belongs to its single sys_audio provider.
        record=original_bytes[image_offset(original_bytes,0x642354,44):][:44]
        if (record[:8]!=bytes.fromhex('2c00000100090018') or
                struct.unpack_from('>III',record,16)!=(0x641994,0x641C58,0x6D57B0) or
                original_bytes[image_offset(original_bytes,0x641994,11):][:11]!=b'_cellAudio\0'):
            raise ValueError('Original PAF audio imports changed')
        imports=(0x642354,0x642380)
    crt, linked, entry = lift_crt(original_bytes,target)
    static_exports=(0x641DF4,0x641E10)
    for header,library in zip(static_exports,('stdc','allocator')):
        if any(f'func_{a:08X}' not in names for a in function_exports(original_bytes,header,library)):
            raise ValueError('Original static library export is missing from AOT')
    words = program(0x641EB8,CODE+0x800,static_exports); lifter = PPULifter(prefix='ui_boot_')
    lifter.lift_function([decode(word, CODE + i * 4) for i, word in enumerate(words)], CODE, CODE + len(words) * 4)
    frame=frame_program()
    lifter.lift_function([decode(word,CODE+0x400+i*4) for i,word in enumerate(frame)],CODE+0x400,CODE+0x400+len(frame)*4)
    lifter.header_name = 'ui_boot.h'
    output.mkdir(parents=True, exist_ok=True)
    files = {'ui_boot.h': lifter.emit_header(), 'ui_boot.cpp': lifter.emit_source(),
             'ui_crt.h': crt.emit_header(), 'ui_crt.cpp': crt.emit_source(),
             'symbols.h': '#pragma once\n' + ''.join(f'#define {name} paf_{name}\n' for name in sorted(names))}
    elf = service_elf(linked, words, entry=entry,service=service,imports=imports)
    operations=(0x1344A0,0x134284,0x35A678,0xC0944,0xC128C,0x36561C,0x36555C,0x3583A0,CODE+0x400,0x3655A0)
    if any(f'func_{a:08X}' not in names for a in (*operations[:8],operations[9],0x3981D4,0x356F20,0x356F94,0x356EFC)):
        raise ValueError('Original view/frame operation is missing from AOT')
    elf=bytearray(elf)
    struct.pack_into('>'+'I'*len(frame),elf,image_offset(elf,CODE+0x400,len(frame)*4),*frame)
    struct.pack_into('>III',elf,image_offset(elf,CODE+0x800,12),0x4E800020,0x4E800020,0x4E800020)
    for i,a in enumerate((*operations,CODE+0x804,CODE+0x808)):
        struct.pack_into('>II',elf,image_offset(elf,DATA+0x800+i*8,8),a,TOC)
    definition = ['#include "native_ui.h"', '#include "' + (generation / 'ppu_recomp.h').as_posix() + '"',
                  'void ui_boot_func_00800000(ppu_context*);',
                  'void ui_boot_func_00800400(ppu_context*);',
                  'void ui_crt_func_00010230(ppu_context*);void ui_crt_func_00010338(ppu_context*);',
                  crt_entry_bridge(original_bytes),
                  elf_provider_definition(original_bytes,0x641EB8),
                  'static const NativeLleFunction functions[] = {']
    definition.extend(f'{{0x{name[5:]}u,' + ('ui_process_entry' if name=='func_00010230' else
        ('ui_crt_' if name=='func_00010338' else '')+name) + '},' for name in sorted(names))
    definition += [f'{{0x{CODE:08X}u,ui_boot_func_00800000}},',
                  '{0x800400u,ui_boot_func_00800400},{0x800800u,ps3_native_ui_run},{0x800804u,ps3_native_ui_view_loaded},{0x800808u,ps3_native_ui_view_unloaded},',
                  '};', 'static const uint8_t elf[] = {']
    definition.extend(','.join(str(b) for b in elf[i:i + 64]) + ',' for i in range(0, len(elf), 64))
    definition += ['};',
                   'static const NativeUiPresentation presentation{0x810300u,{'+','.join(f'0x{DATA+0x800+i*8:X}u' for i in range(10))+'},'+
                   '{0x6739B0u,0x673B18u,0x673CB0u,0x673C78u},0x810850u,0x810858u,0x6D7160u};',
                   'extern "C" const NativeUiServiceDefinition* ps3_native_ui_service_definition() {',
                   'static const NativeUiServiceDefinition definition{elf,sizeof elf,functions,sizeof(functions)/sizeof(functions[0]),0x8100C0u,{' +
                   ','.join(str(b) for b in bytes.fromhex(metadata['control'])) + '},0x' + metadata['authority_id'] + 'ULL,&elf_provider,&presentation};',
                   'return &definition;', '}', '']
    definition.extend(f'void ui_boot_func_{address:08X}(ppu_context* ctx) {{ '+
                      ('ps3_native_ui_run(ctx);' if address==CODE+0x800 else f'func_{address:08X}(ctx);')+' }'
                      for address in sorted(lifter.call_targets))
    for address in sorted(crt.call_targets - {0x10230, 0x10338}):
        if address != target and f'func_{address:08X}' not in names:
            raise ValueError('Original UI CRT dependency has no verified AOT body')
        symbol = f'audio_boot_func_{target:08X}' if service is not None and address==target else 'ui_boot_func_00800000' if address == CODE else f'func_{address:08X}'
        if address==target and service is not None:definition.append(f'void {symbol}(ppu_context*);')
        definition.append(f'void ui_crt_func_{address:08X}(ppu_context* ctx) {{ {symbol}(ctx); }}')
    files['definition.cpp'] = '\n'.join(definition)
    for name, text in files.items():
        path = output / name
        if not path.exists() or path.read_text(encoding='utf-8') != text:
            path.write_text(text, encoding='utf-8', newline='\n')
    provenance = dict(stage='original-ui-service-aot', pin=lock['commit'], inputs=inputs,
                      outputs={name: digest(output / name) for name in files}, sources=sorted(sources),
                      functions=len(names), table_source=tables[0], original_ui_rendered=False,
                      crt_main_binding=dict(address=CRT_MAIN_SLOT, before=CRT_MAIN_WORD, target=target),
                      paf_parameters=dict(original_caller=0xD3A6C,mode=2,local_memory_bytes=5*1024*1024),
                      original_dependencies=dict(initializer=0x5151E4,original_combined_entry=0x515294,caller=0xCB5CC,
                                                 callbacks=X3_CALLBACKS,allocator_table=0x73F458))
    (output / 'receipt.json').write_text(json.dumps(provenance, indent=2) + '\n', encoding='utf-8')
    return provenance


if __name__ == '__main__':
    p = argparse.ArgumentParser(); p.add_argument('root'); p.add_argument('original'); p.add_argument('generation'); p.add_argument('output');p.add_argument('self_source')
    p.add_argument('--audio-boot')
    args = p.parse_args()
    generate(args.root, args.original, args.generation, args.output, args.self_source,args.audio_boot)
