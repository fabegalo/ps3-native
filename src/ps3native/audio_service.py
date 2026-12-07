"""Build the supervisor's own AOT bootstrap for the original audio service."""
import json
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from ps3native.firmware import firmware_artifacts
from ps3native.prx_identity import identity
from ps3native.session import _self_metadata


def resolve_service(root, explicit, modules):
    """Resolve the audited cellAudio dependency from the shared preparation pool."""
    modules = [Path(p).resolve() for p in modules if p]
    receipts = [json.loads((p / 'receipt.json').read_text(encoding='utf-8')) for p in modules]
    if any(r.get('library') == '_cellAudio' for r in receipts):
        if explicit:
            raise ValueError('Original audio must have one owner: service or original VSH')
        return ''
    clients = [(p, r) for p, r in zip(modules, receipts) if r.get('library') == 'cellAudio']
    if not clients and not explicit:
        return ''
    # Original client/provider ABI audited together; this is firmware metadata,
    # independent of the game, its title ID and the location of its files.
    client_hash = '1e9a8281acd1b5b75af21139a07775c5e01091452d1a8629f62ccea5129f7d70'
    provider_hash = '5ba5d0a05c98b5a000933705d2edd8c3b3dc5fec38a88c1fe11f907986a1e653'
    for path, receipt in clients:
        firmware_artifacts(root, path)
        if receipt.get('key', {}).get('source_sha256') != client_hash:
            raise ValueError('Original audio client revision needs a verified service dependency')
    candidates = [Path(explicit).resolve()] if explicit else sorted({
        receipt.parent for module, _ in clients for receipt in module.parent.glob('*/receipt.json')})
    compatible = []
    for path in candidates:
        receipt = json.loads((path / 'receipt.json').read_text(encoding='utf-8'))
        if receipt.get('library') != '_cellAudio':
            if explicit:
                raise ValueError('Expected the original system audio provider')
            continue
        key = receipt.get('key', {})
        if clients and any(key.get('upstream_commit') != r['key'].get('upstream_commit') for _, r in clients):
            if explicit:
                raise ValueError('Original audio service runtime revision differs from its client')
            continue
        if key.get('source_sha256') != provider_hash or dma_contract(receipt) == (0, 0):
            raise ValueError('Original audio provider revision needs a verified service dependency')
        firmware_artifacts(root, path)
        compatible.append(path)
    if not compatible:
        raise ValueError('Original cellAudio requires a prepared sys_audio service in the shared firmware cache')
    return str(compatible[0])


def dma_contract(receipt):
    # Retail 4.93: original formatter 0x9264 -> 0x90A8 -> 0xBAF0.
    # firmware_artifacts verifies the receipt's inputs and every output first.
    key = receipt.get('key', {})
    if (key.get('source_sha256') == '5ba5d0a05c98b5a000933705d2edd8c3b3dc5fec38a88c1fe11f907986a1e653'
            and receipt.get('outputs', {}).get('relocated/sys_audio_image.bin') ==
            '8825bdf0f19ea163d19024693bb621be77a3955a62ffdb59ad7c54f6bfa370eb'):
        return 0xB0704, 0xB0A2C
    return 0, 0


def generate_mapped(root, audio, symbol, output):
    """Describe an original provider already loaded by VSH; no service bootstrap."""
    root, audio, output = map(Path, (root, audio, output))
    if not re.fullmatch(r'[A-Za-z_][A-Za-z_0-9]*', symbol):
        raise ValueError('Invalid original audio module symbol')
    firmware_artifacts(root, audio)
    receipt = json.loads((audio / 'receipt.json').read_text(encoding='utf-8'))
    if receipt['library'] != '_cellAudio':
        raise ValueError('Expected the original system audio provider')
    dma = dma_contract(receipt)
    source = '\n'.join([
        '#include "native_service.h"',
        f'extern "C" const NativeLleModule* {symbol}(void);',
        'extern "C" const NativeAudioServiceDefinition* ps3_native_audio_format_definition(void) {',
        'static const NativeAudioServiceDefinition definition{nullptr,0,nullptr,' + symbol +
        '(),{},0,{' + ','.join(f'0x{offset:X}u' for offset in dma) + '}};',
        'return &definition;', '}', ''])
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text(encoding='utf-8') != source:
        output.write_text(source, encoding='utf-8', newline='\n')


def program(paths):
    def d(op, rt, ra, value): return (op << 26) | (rt << 21) | (ra << 16) | (value & 0xFFFF)
    def ld(rt, offset): return d(58, rt, 1, offset & 0xFFFC)
    def store(rt, offset): return d(62, rt, 1, offset & 0xFFFC)
    def compare(reg, value=0, wide=False): return (11 << 26) | (int(wide) << 21) | (reg << 16) | (value & 0xFFFF)

    main = [0x7C0802A6, store(0, 16), d(62, 1, 1, (-256 & 0xFFFC) | 1)]
    errors = []
    for index in range(len(paths)):
        main += [d(15, 3, 0, 2), d(24, 3, 3, 0x100 + index * 0x80)]
        pc = 0x10000 + len(main) * 4
        main += [(18 << 26) | ((0x10100 - pc) & 0x3FFFFFC) | 1, compare(3)]
        errors.append(len(main)); main.append(0)
    leave = len(main)
    main += [ld(0, 272), d(14, 1, 1, 256), 0x7C0803A6, d(14, 11, 0, 41), 0x44000002, 0x4E800020]
    for index in errors:
        main[index] = (16 << 26) | (4 << 21) | (2 << 16) | ((leave - index) * 4)

    helper = [0x7C0802A6, store(0, 16), d(62, 1, 1, (-256 & 0xFFFC) | 1), store(30, 240),
              d(14, 4, 0, 0), d(14, 5, 0, 0), d(14, 11, 0, 480), 0x44000002, compare(3)]
    load_error = len(helper); helper.append(0)
    helper += [d(14, 30, 3, 0), d(14, 0, 0, 0x28), store(0, 0x60),
               d(14, 0, 0, 1), store(0, 0x68), d(14, 4, 0, 0), d(14, 5, 1, 0x60),
               d(14, 11, 0, 481), 0x44000002, compare(3)]
    start_error = len(helper); helper.append(0)
    helper += [ld(12, 0x70), compare(12, -1, True)]
    absent = len(helper); helper.append(0)
    helper += [store(2, 40), d(32, 2, 12, 4), d(32, 12, 12, 0), 0x7D8903A6,
               d(14, 3, 0, 0), d(14, 4, 0, 0), 0x4E800421, ld(2, 40)]
    finished = len(helper); helper.append(0)
    no_start = len(helper); helper += [d(14, 3, 0, 0)]
    complete = len(helper)
    helper += [store(3, 0x78), d(14, 0, 0, 2), store(0, 0x68), d(14, 3, 30, 0),
               d(14, 4, 0, 0), d(14, 5, 1, 0x60), d(14, 11, 0, 481), 0x44000002]
    end = len(helper)
    helper += [ld(30, 240), ld(0, 272), d(14, 1, 1, 256), 0x7C0803A6, 0x4E800020]
    helper[load_error] = (16 << 26) | (12 << 21) | ((end - load_error) * 4)
    helper[start_error] = (16 << 26) | (4 << 21) | (2 << 16) | ((end - start_error) * 4)
    helper[absent] = (16 << 26) | (12 << 21) | (2 << 16) | ((no_start - absent) * 4)
    helper[finished] = (18 << 26) | ((complete - finished) * 4)
    if len(main) > 64 or len(helper) > 64 or len(paths) > 2:
        raise ValueError('Native service bootstrap exceeds its prepared layout')
    image = bytearray(0x2300)
    image[:64] = struct.pack('>16sHHIQQQIHHHHHH', b'\x7fELF\x02\x02\x01' + bytes(9),
                             2, 21, 1, 0x20000, 64, 0, 0, 64, 56, 4, 0, 0, 0)
    headers = [(1, 5, 0x1000, 0x10000, 0x220, 16), (1, 6, 0x2000, 0x20000, 0x300, 16),
               (0x60000001, 0, 0x2040, 0, 32, 4), (0x60000002, 0, 0x2080, 0, 32, 4)]
    for index, (kind, flags, offset, address, size, alignment) in enumerate(headers):
        struct.pack_into('>IIQQQQQQ', image, 64 + index * 56, kind, flags, offset, address, address, size, size, alignment)
    for base, words in ((0x10000, main), (0x10100, helper)):
        struct.pack_into('>' + 'I' * len(words), image, 0x1000 + base - 0x10000, *words)
    # Declared native HLE callbacks, distinct from every original PRX export.
    for index in range(7):
        struct.pack_into('>I', image, 0x1200 + index * 4, 0x4E800020)
        struct.pack_into('>II', image, 0x2200 + index * 8, 0x10200 + index * 4, 0x20000)
    struct.pack_into('>II', image, 0x2000, 0x10000, 0x20000)
    # This is our LV2-only program, without an SDK; these are its declared parameters.
    struct.pack_into('>8I', image, 0x2040, 32, 0x13BCC5F6, 1, 0, 1001, 0x100000, 0x100000, 0)
    struct.pack_into('>8I', image, 0x2080, 32, 0x1B434CEC, 4, 0, 0, 0, 0, 0)
    for index, path in enumerate(paths):
        encoded = path.encode('ascii') + b'\0'
        if len(encoded) > 0x80:
            raise ValueError('Original service path exceeds its owned bootstrap slot')
        image[0x2100 + index * 0x80:0x2100 + index * 0x80 + len(encoded)] = encoded
    return bytes(image), ((0x10000, main), (0x10100, helper))


def lift_bootstrap(root, functions):
    sys.path.insert(0, str(root / 'external/ps3recomp/tools'))
    from ppu_disasm import decode
    from ppu_lifter import PPULifter
    lifter = PPULifter(prefix='audio_boot_')
    for base, words in functions:
        lifter.lift_function([decode(word, base + index * 4) for index, word in enumerate(words)], base, base + len(words) * 4)
    lifter.header_name = 'audio_boot_recomp.h'
    return lifter, {'audio_boot_recomp.h': lifter.emit_header(), 'audio_boot_recomp.cpp': lifter.emit_source()}


def generate(root, audio, io, output):
    root, audio, io, output = map(Path, (root, audio, io, output))
    firmware_artifacts(root, audio)
    firmware_artifacts(root, io)
    receipt = json.loads((audio / 'receipt.json').read_text(encoding='utf-8'))
    if receipt['library'] != '_cellAudio':
        raise ValueError('Expected the original system audio provider')
    selves = [Path(path) for path in receipt['inputs'] if Path(path).suffix == '.sprx']
    images = [Path(path) for path in receipt['inputs'] if Path(path).suffix == '.prx']
    if len(selves) != 1 or len(images) != 1:
        raise ValueError('Audio service needs its verified original SELF metadata')
    metadata = _self_metadata(selves[0], images[0])
    dma = dma_contract(receipt)
    elf, functions = program([identity(io)['guest_path'], identity(audio)['guest_path']])
    lifter, sources = lift_bootstrap(root, functions)
    output.mkdir(parents=True, exist_ok=True)
    source = ['#include "audio_boot_recomp.h"', '#include "native_service.h"',
              'extern "C" void ppu_register_function(uint64_t,void(*)(ppu_context*));',
              'extern "C" const NativeLleModule* ps3_native_audio_firmware_definition(void);',
              'static void register_boot() {']
    source.extend(f'ppu_register_function(0x{function.start_addr:08X}u,{function.name});' for function in lifter.functions)
    source += ['}', 'static const uint8_t elf[] = {']
    source.extend(','.join(str(byte) for byte in elf[index:index + 32]) + ',' for index in range(0, len(elf), 32))
    source += ['};', 'extern "C" const NativeAudioServiceDefinition* ps3_native_audio_service_definition(void) {',
               'static const NativeAudioServiceDefinition definition{elf,sizeof elf,register_boot,ps3_native_audio_firmware_definition(),{' +
               ','.join(str(byte) for byte in bytes.fromhex(metadata['control'])) + '},0x' + metadata['authority_id'] +
               'ULL,{' + ','.join(f'0x{offset:X}u' for offset in dma) + '},0x20200u,0x202F0u};',
               'return &definition;', '}']
    sources['audio_definition.cpp'] = '\n'.join(source) + '\n'
    for name, text in sources.items():
        path = output / name
        if not path.exists() or path.read_text(encoding='utf-8') != text:
            path.write_text(text, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    if sys.argv[1:2] == ['--resolve']:
        print(resolve_service(Path(sys.argv[2]), sys.argv[3], sys.argv[4:]))
    elif sys.argv[1:2] == ['--mapped']:
        generate_mapped(*sys.argv[2:])
    else:
        generate(*sys.argv[1:])
