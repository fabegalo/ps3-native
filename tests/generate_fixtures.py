"""Own instruction fixtures, lifted by the locked upstream tools at build time."""
import json
import hashlib
from pathlib import Path
import struct
import subprocess
import sys

root, out = map(Path, sys.argv[1:])
tools = root / 'external/ps3recomp/tools'
out.mkdir(parents=True, exist_ok=True)
sys.path.insert(0,str(root/'src'))
sys.path.insert(0,str(tools))
from spu_external_fixture import generate as generate_external_calls
generate_external_calls(root,out/'external_calls')
from spu_regions_fixture import generate as generate_regions
generate_regions(root,out/'spu_regions.c')
from spu_liveness_fixture import generate as generate_liveness
generate_liveness(root,out/'liveness')
from ps3native.ui_service import service_elf, program as ui_program, CODE as UI_CODE, lift_crt as ui_lift_crt, crt_entry_bridge
from ui_fixture import own_image as ui_image
from ppu_disasm import decode as ui_decode
from ppu_lifter import PPULifter as UiLifter
ui_words=ui_program();ui_lifter=UiLifter(prefix='ui_boot_')
ui_lifter.lift_function([ui_decode(w,UI_CODE+i*4) for i,w in enumerate(ui_words)],UI_CODE,UI_CODE+len(ui_words)*4)
ui_lifter.header_name='ui_boot.h'
(out/'ui').mkdir(exist_ok=True)
(out/'ui/ui_boot.h').write_text(ui_lifter.emit_header(),encoding='utf-8')
(out/'ui/ui_boot.cpp').write_text(ui_lifter.emit_source(),encoding='utf-8')
ui_crt,ui_linked,ui_entry=ui_lift_crt(ui_image(service_memory=True))
(out/'ui/ui_crt.h').write_text(ui_crt.emit_header(),encoding='utf-8')
(out/'ui/ui_crt.cpp').write_text(ui_crt.emit_source(),encoding='utf-8')
(out/'ui/service.elf').write_bytes(service_elf(ui_linked,ui_words,entry=ui_entry))
code = struct.pack('>5I', 0x3C800002, 0x38600013, 0x38630017, 0x90640010, 0x4E800020)
elf = bytearray(0x300)
elf[:64] = struct.pack('>16sHHIQQQIHHHHHH', b'\x7fELF\x02\x02\x01' + bytes(9),
                      2, 21, 1, 0x20000, 64, 0x200, 0, 64, 56, 3, 64, 3, 0)
for i, (off, addr, size, flags) in enumerate([(0x100, 0x10000, len(code), 5), (0x180, 0x20000, 32, 6)]):
    elf[64+i*56:120+i*56] = struct.pack('>IIQQQQQQ', 1, flags, off, addr, addr, size, size, 16)
elf[0x100:0x100+len(code)] = code
elf[0x180:0x188] = struct.pack('>II', 0x10000, 0x20000)
elf[176:232] = struct.pack('>IIQQQQQQ', 0x60000001, 0, 0x1A0, 0, 0, 32, 32, 4)
elf[0x1A0:0x1C0] = struct.pack('>8I', 32, 0x13BCC5F6, 1, 0x12345678, 1001, 0x100000, 0x100000, 0)
for i, (addr, off, size, flags) in enumerate([(0x10000, 0x100, len(code), 6), (0x20000, 0x180, 8, 3)], 1):
    elf[0x200+i*64:0x240+i*64] = struct.pack('>IIQQQQIIQQ', 0, 1, flags, addr, off, size, 0, 0, 4, 0)
(out / 'ppu.elf').write_bytes(elf)

entry = bytearray(elf) + bytearray(0x100)
struct.pack_into('>Q',entry,32,0x300)
struct.pack_into('>H',entry,56,4)
entry[0x300:0x3A8]=elf[64:232]
struct.pack_into('>IIQQQQQQ',entry,0x3A8,7,4,0x194,0x20014,0x20014,4,8,4)
struct.pack_into('>I',entry,0x194,0x11223344)
(out / 'entry.elf').write_bytes(entry)

# A process resident is registered by LV2 from PT_PRX_PARAM before its CRT runs.
process = bytearray(elf) + bytearray(0x180)
struct.pack_into('>Q', process, 32, 0x300)
struct.pack_into('>H', process, 56, 4)
process[0x300:0x3A8] = elf[64:232]
struct.pack_into('>IIQQQQQQ', process, 0x338, 1, 6, 0x180, 0x20000, 0x20000, 0x80, 0x80, 16)
struct.pack_into('>IIQQQQQQ', process, 0x3A8, 0x60000002, 0, 0x400, 0, 0, 0x40, 0x40, 4)
struct.pack_into('>8I', process, 0x400, 0x40, 0x1B434CEC, 4, 0x12345678, 0, 0, 0x20040, 0x2006C)
process[0x1C0] = 0x2C
struct.pack_into('>HH', process, 0x1C2, 1, 9)
struct.pack_into('>I', process, 0x1D0, 0x20070)
process[0x1F0:0x1F7] = b'ownLib\0'
(out / 'process.elf').write_bytes(process)

def run(tool, *args):
    subprocess.run([sys.executable, str(tools / tool), *map(str, args)], check=True, timeout=60)

run('ppu_loader.py', out / 'ppu.elf', '--output', out)
run('ppu_lifter.py', out / 'ppu.elf', '--functions', out / 'ppu.functions.json',
    '--single-file', '--output', out)

# SPU GET -> LS -> increment word -> PUT -> stop. Channel encodings are ISA words.
words = []
def il(reg, value):
    words.append((0x81 << 23) | ((value & 0xffff) << 7) | reg)
def wrch(channel, reg):
    words.append((0x10d << 21) | (channel << 7) | reg)
for channel, value in [(16, 0x100), (17, 0), (18, 0x20000), (19, 16), (20, 1), (21, 0x40)]:
    # ila supplies the 18-bit EA; other constants fit il.
    if value == 0x20000:
        words.append((0x21 << 25) | (value << 7) | 3)
    else:
        il(3, value)
    wrch(channel, 3)
# lqd r10, 0x100(r9); ai r10,r10,1; stqd r10,0x100(r9).
il(9, 0)
words += [(0x34 << 24) | (0x10 << 14) | (9 << 7) | 10,
          (0x1c << 24) | (1 << 14) | (10 << 7) | 10,
          (0x24 << 24) | (0x10 << 14) | (9 << 7) | 10]
il(3, 0x20)
wrch(21, 3)
words.append(0)
(out / 'spu.bin').write_bytes(struct.pack(f'>{len(words)}I', *words))
(out / 'spu_bytes.h').write_text('static const unsigned char own_spu_bytes[] = {' +
    ','.join(str(b) for b in (out / 'spu.bin').read_bytes()) + '};\n')
run('spu_lifter.py', out / 'spu.bin', '--output', out)
# Upstream emits checkout-relative includes; generated output lives in our build tree.
for name in ('spu_recomp.h', 'spu_recomp.c'):
    path = out / name
    path.write_text(path.read_text().replace('../../runtime/spu/', ''), encoding='utf-8')
artifacts = {name: hashlib.sha256((out / name).read_bytes()).hexdigest() for name in
             ('ppu.elf', 'ppu_recomp.c', 'ppu_recomp.h', 'spu.bin', 'spu_recomp.c', 'spu_recomp.h')}
(out / 'fixture.json').write_text(json.dumps({'provenance': 'ps3-native synthetic',
                                             'ppu_result': 42, 'artifacts': artifacts}), encoding='utf-8')

# Own relocatable job exercises PC-relative loads/stores, a linked call and return.
reloc = out / 'reloc'
reloc.mkdir(exist_ok=True)
reloc_words = [0x3380080A, 0x1C00450A, 0x2380090A, 0x33000280, 0x102,
               0x40200000, 0x40200000, 0x40200000,
               0x3380060B, 0x1C00458B, 0x2380050B, 0x35000000,
               0, 0, 0, 0, 41, 9, 99, 0, 0, 0, 0, 0]
reloc_raw = struct.pack('>24I', *reloc_words)
(reloc / 'code.bin').write_bytes(reloc_raw)
(reloc / 'functions.json').write_text(json.dumps([
    {'start': '0x10000', 'end': '0x10014'}, {'start': '0x10020', 'end': '0x10030'}]))
(reloc / 'bytes.h').write_text('static const unsigned char own_reloc_bytes[] = {' +
    ','.join(str(b) for b in reloc_raw) + '};\n')
run('spu_lifter.py', reloc / 'code.bin', '--base', '0x10000', '--functions', reloc / 'functions.json',
    '--symbol-prefix', 'own_reloc_', '--reloc', '--output', reloc)
for name in ('spu_recomp.h', 'spu_recomp.c'):
    path = reloc / name
    path.write_text(path.read_text().replace('../../runtime/spu/', ''), encoding='utf-8')

# A later chunk may reclaim a completed chunk's code as LS data.
merge = out / 'merge'
merge.mkdir(exist_ok=True)
merge_words = [0x40200000, 0x40200000, 0x40200000, 0x32000080,
               0x40800004, 0x24000404, 0x102, 0x40200000]
# Two independent entries for a computed tail transfer: bi r2 and ai r7,r7,1; bi r0.
merge_words += [0x35000100, 0x1C004387, 0x35000000]
merge_raw = struct.pack('>11I', *merge_words)
(merge / 'code.bin').write_bytes(merge_raw)
(merge / 'functions.json').write_text(json.dumps([
    {'start': '0x10000', 'end': '0x10010'}, {'start': '0x10010', 'end': '0x10020'},
    {'start': '0x10020', 'end': '0x10024'}, {'start': '0x10024', 'end': '0x1002C'}]))
(merge / 'bytes.h').write_text('static const unsigned char own_merge_bytes[] = {' +
    ','.join(str(b) for b in merge_raw) + '};\n')
for kind in ('plain', 'joined'):
    destination = merge / kind
    destination.mkdir(exist_ok=True)
    run('spu_lifter.py', merge / 'code.bin', '--base', '0x10000', '--functions', merge / 'functions.json',
        '--symbol-prefix', f'own_{kind}_', '--output', destination,
        *(['--merge-chunks'] if kind == 'joined' else []))
    for name in ('spu_recomp.h', 'spu_recomp.c'):
        path = destination / name
        path.write_text(path.read_text().replace('../../runtime/spu/', ''), encoding='utf-8')

# Compare grouped data stores with instruction-by-instruction observed AOT.
stores = out / 'stores'
stores.mkdir(exist_ok=True)
store_words=[]
for i in range(8):
    store_words += [(0x1c << 24) | ((i+1) << 14) | (4 << 7) | (10+i),
                    (0x24 << 24) | (i << 14) | (3 << 7) | (10+i),
                    (0x34 << 24) | (i << 14) | (3 << 7) | (20+i)]
store_words.append(0x102)
store_raw=struct.pack(f'>{len(store_words)}I',*store_words)
entry_size=len(store_raw)
# Copy eight quadwords with forward-overlap and wrapping LS semantics.
loop_words=[(0x34<<24)|(3<<7)|6,(0x24<<24)|(4<<7)|6,
            (0x1c<<24)|(16<<14)|(3<<7)|3,(0x1c<<24)|(16<<14)|(4<<7)|4,
            (0x1c<<24)|(0x3ff<<14)|(5<<7)|5,(0x21<<24)|(0xfffb<<7)|5,0x102]
loop_raw=struct.pack('>7I',*loop_words)
store_raw+=bytes(0x100-len(store_raw))+loop_raw
poll_words=[(0x61<<23)|(0x8000<<7)|6,(0x41<<23)|(0x8004<<7)|6,
            (0x40<<23)|(0xfffe<<7)|6,0x102]
poll_raw=struct.pack('>4I',*poll_words)
store_raw+=bytes(0x200-len(store_raw))+poll_raw
range_words=[(0x1c4<<21)|(12<<14)|(3<<7)|54,(0x144<<21)|(82<<14)|(3<<7)|54,
             (0x1c<<24)|(16<<14)|(3<<7)|3,(0x08<<24)|(15<<14)|(3<<7)|4,
             (0x5c<<24)|(15<<14)|(4<<7)|53,(0x21<<24)|(0xfffb<<7)|53,0x102]
range_raw=struct.pack('>7I',*range_words)
store_raw+=bytes(0x300-len(store_raw))+range_raw
(stores/'code.bin').write_bytes(store_raw)
(stores/'functions.json').write_text(json.dumps([{'start':'0x10000','end':hex(0x10000+entry_size)},
                                                {'start':'0x10100','end':hex(0x10100+len(loop_raw))},
                                                {'start':'0x10200','end':hex(0x10200+len(poll_raw))},
                                                {'start':'0x10300','end':hex(0x10300+len(range_raw))}]))
(stores/'bytes.h').write_text(f'#define OWN_STORE_ENTRY_SIZE {entry_size}\n#define OWN_STORE_LOOP_SIZE {len(loop_raw)}\n'+
                            'static const unsigned char own_store_bytes[] = {'+
                            ','.join(str(b) for b in store_raw)+'};\n')
for kind in ('grouped','observed'):
    destination=stores/kind;destination.mkdir(exist_ok=True)
    run('spu_lifter.py',stores/'code.bin','--base','0x10000','--functions',stores/'functions.json',
        '--symbol-prefix',f'own_store_{kind}_','--output',destination,
        *(['--trace'] if kind=='observed' else []))
    for name in ('spu_recomp.h','spu_recomp.c'):
        p=destination/name;p.write_text(p.read_text().replace('../../runtime/spu/',''),encoding='utf-8')
assert 'spu_ls_stores_proved(' in (stores/'grouped/spu_recomp.c').read_text()
assert 'goto loc_00010100;' in (stores/'grouped/spu_recomp.c').read_text()
assert 'spu_ls_copy128_range(ctx,' in (stores/'grouped/spu_recomp.c').read_text()
assert 'spu_ls_stores_proved(' not in (stores/'observed/spu_recomp.c').read_text()

# Independent LV2 thread: wait for a mailbox word, publish it as the exit status.
thread_words = [(0x00d << 21) | (29 << 7) | 7, (0x10d << 21) | (28 << 7) | 7, 0x102, 0x40200000]
thread = out / 'thread'
thread.mkdir(exist_ok=True)
(thread / 'code.bin').write_bytes(struct.pack('>4I', *thread_words))
run('spu_lifter.py', thread / 'code.bin', '--base', '0x100', '--symbol-prefix', 'thread_', '--output', thread)
for name in ('spu_recomp.h', 'spu_recomp.c'):
    path = thread / name
    path.write_text(path.read_text().replace('../../runtime/spu/', ''), encoding='utf-8')

sys.path.insert(0, str(root / 'src'))
sys.path.insert(0, str(tools))
from wrap_spu_elf import wrap
isolated = out / 'isolated'
isolated.mkdir(exist_ok=True)
(isolated / 'image.elf').write_bytes(wrap(struct.pack('>3I', 0x101, 0x40800483, 0), base=0x200, entry=0x200))
run('spu_lifter.py', '--auto-functions', isolated / 'image.elf', '--execution-domain', 'isolated',
    '--symbol-prefix', 'own_iso_', '--extra-funcs', '0x208', '--output', isolated)
for name in ('spu_recomp.h', 'spu_recomp.c'):
    path = isolated / name
    path.write_text(path.read_text(encoding='utf-8').replace('../../runtime/spu/', ''), encoding='utf-8')
from lle_fixture import own_prx
from ps3native.firmware import prepare_prx
prx = out / 'own.prx'
prx.write_bytes(own_prx(module_start=True))
prepared = prepare_prx(root, prx, out / 'lle-cache', 0x08000000, 'ownSynthetic', module_start=True)
(out / 'lle_bridge.cpp').write_text('#include "' + (prepared / 'bundle.cpp').as_posix() + '"\n')
(out / 'lle_recomp.cpp').write_text('#include "' + (prepared / 'lift/ppu_recomp.c').as_posix() + '"\n')

# A real lifted call into two offline variants sharing one local-store address.
sys.path.insert(0, str(tools))
from wrap_spu_elf import wrap
variants = out / 'variants'
variants.mkdir(exist_ok=True)
target = 0x3FEC0
owner_bytes = struct.pack('>II', 0x33000000 | ((((target - 0x100) // 4) & 0xFFFF) << 7), 0)
payloads = {'owner': owner_bytes, 'first': struct.pack('>II', 0x40800383, 0x35000000),
            'second': struct.pack('>II', 0x40800483, 0x35000000)}
images = {name: wrap(data, base=0x100 if name == 'owner' else target) for name, data in payloads.items()}
hashes = {name: hashlib.sha256(data).hexdigest() for name, data in images.items()}
for name, data in images.items(): (variants / (name + '.elf')).write_bytes(data)
bindings = variants / 'bindings.json'
bindings.write_text(json.dumps({'schema_version':1, 'variants':[
    {'owner_sha256':hashes['owner'], 'variant_sha256':hashes[name]} for name in ('first','second')]}))
run('build_spu_workloads.py', '--input', variants / 'owner.elf', '--input', variants / 'first.elf',
    '--input', variants / 'second.elf', '--code-variants', bindings, '--lifted', variants / 'aot',
    '--out', variants / 'aot/registry.c', '--register-fn', 'own_variants_register', '--constructor')
report = json.loads((variants / 'aot/inventory.json').read_text())
assert report['complete'] and len(report['programs']) == 3 and len(report['code_variants']) == 2
for name in images:
    path = variants / 'aot' / ('spu_' + hashes[name]) / 'spu_recomp.c'
    (variants / (name + '.c')).write_text('#include "' + path.as_posix() + '"\n')
(variants / 'registry.c').write_text('#include "' + (variants / 'aot/registry.c').as_posix() + '"\n')
owner_id = next(p['image_id'] for p in report['programs'] if p['sha256'] == hashes['owner'])
meta = f'#define OWN_VARIANT_OWNER_ID {owner_id}\n#define OWN_VARIANT_ENTRY {target}\n'
for name, data in payloads.items():
    meta += f'static const unsigned char own_variant_{name}[] = {{' + ','.join(str(x) for x in data) + '};\n'
(variants / 'meta.h').write_text(meta)

# Own PPU setjmp/longjmp-shaped instructions; no proprietary code or ABI substitution.
from ppu_disasm import decode
from ppu_lifter import PPULifter
from ps3native.audio_service import program, lift_bootstrap
service_image, service_functions=program(['/dev_flash/sys/external/own.sprx'])
(out/'service.elf').write_bytes(service_image)
_, service_sources=lift_bootstrap(root,service_functions)
(out/'service').mkdir(exist_ok=True)
for name,text in service_sources.items():
    (out/'service'/name).write_text(text,encoding='utf-8')

shared_image,shared_functions=program(['/dev_flash/sys/external/own.sprx'],shared_ui=True)
shared=out/'system_service';shared.mkdir(exist_ok=True)
_,shared_sources=lift_bootstrap(root,shared_functions)
for name,text in shared_sources.items():(shared/name).write_text(text,encoding='utf-8')
shared_crt,shared_linked,shared_entry=ui_lift_crt(ui_image(service_memory=True),0x820000)
(shared/'ui_crt.h').write_text(shared_crt.emit_header(),encoding='utf-8')
(shared/'ui_crt.cpp').write_text(shared_crt.emit_source()+crt_entry_bridge(ui_image(service_memory=True)),encoding='utf-8')
(shared/'service.elf').write_bytes(service_elf(shared_linked,ui_words,entry=shared_entry,service=shared_image))
def addi(rt, ra, value): return (14 << 26) | (rt << 21) | (ra << 16) | (value & 0xffff)
def ld(rt, ra, offset): return (58 << 26) | (rt << 21) | (ra << 16) | (offset & 0xfffc)
def std(rs, ra, offset): return (62 << 26) | (rs << 21) | (ra << 16) | (offset & 0xfffc)
def stdu(offset): return std(1, 1, offset) | 1
def bl(pc, target): return (18 << 26) | ((target - pc) & 0x3fffffc) | 1
def cmpwi(reg): return (11 << 26) | (reg << 16)
def bc(pc, target, equal): return (16 << 26) | ((12 if equal else 4) << 21) | (2 << 16) | ((target - pc) & 0xfffc)
own_nl = PPULifter(prefix='own_nl_')
top = [0x7c0802a6, stdu(-128), std(0,1,144), std(31,1,112), addi(31,3,0),
       bl(0x30014,0x30100), cmpwi(3), bc(0x3001c,0x30038,False), cmpwi(4), bc(0x30024,0x30038,True),
       addi(3,31,0), bl(0x3002c,0x30200), addi(3,0,99), 0x60000000,
       ld(31,1,112), ld(0,1,144), addi(1,1,128), 0x7c0803a6, 0x4e800020]
save = [std(1,3,0), std(2,3,8), std(14,3,16), 0x7c0802a6, std(0,3,24), addi(3,0,0), 0x4e800020]
middle = [0x7c0802a6, stdu(-128), std(0,1,144), addi(14,0,123), bl(0x30210,0x30400),
          addi(3,0,99), ld(0,1,144), addi(1,1,128), 0x7c0803a6, 0x4e800020]
restore = [ld(1,3,0), ld(2,3,8), ld(14,3,16), ld(0,3,24), 0x7c0803a6, addi(3,0,1), 0x4e800020]
deep = [0x7c0802a6, stdu(-128), std(0,1,144), addi(12,0,0x30300 & 0xffff),
        (15 << 26) | (12 << 21) | (12 << 16) | 3, (15 << 26) | (2 << 21) | 0x2345, 0x7d8903a6, 0x4e800421,
        addi(3,0,99), ld(0,1,144), addi(1,1,128), 0x7c0803a6, 0x4e800020]
lr_call = [0x7c0802a6, stdu(-128), std(0,1,144), addi(12,0,0x100),
           (15 << 26) | (12 << 21) | (12 << 16) | 3, 0x7d8803a6, 0x4e800021,
           ld(0,1,144), addi(1,1,128), 0x7c0803a6, 0x4e800020]
for base, words in [(0x30000,top),(0x30100,save),(0x30200,middle),(0x30300,restore),(0x30400,deep),(0x30500,lr_call)]:
    own_nl.lift_function([decode(w,base+i*4) for i,w in enumerate(words)],base,base+len(words)*4)
with (out / 'nonlocal_recomp.h').open('w') as header:
    header.write('#pragma once\n#include "ppu_recomp.h"\n#ifdef __cplusplus\nextern "C" {\n#endif\n')
    for f in own_nl.functions: header.write(f'void {f.name}(ppu_context*);\n')
    header.write('#ifdef __cplusplus\n}\n#endif\n')
own_nl.header_name = 'nonlocal_recomp.h'
(out / 'nonlocal_recomp.cpp').write_text(own_nl.emit_source())

# Memory instructions execute at the same guest PCs in independently bound processes.
own_memory=PPULifter(prefix='own_memory_')
for base,xo,vector in [(0x31000,519,True),(0x31010,551,True),
                       (0x31020,647,True),(0x31030,679,True),
                       (0x31040,103,True),(0x31050,231,True),(0x31060,1014,False)]:
    word=(31<<26)|((2 if vector else 0)<<21)|(3<<11)|(xo<<1)
    own_memory.lift_function([decode(word,base),decode(0x4E800020,base+4)],base,base+8)
for base,word in ((0x31070,(32<<26)|(4<<21)|(3<<16)),(0x31080,(36<<26)|(4<<21)|(3<<16))):
    own_memory.lift_function([decode(word,base),decode(0x4E800020,base+4)],base,base+8)
# Single-precision loads and stores, with and without base register update.
for base,load,store in ((0x31090,48,52),(0x310A0,49,53),(0x310B0,535,663),(0x310C0,567,695)):
    def transfer(op,ra):
        address = (op<<26)|4 if op<64 else (31<<26)|(5<<11)|(op<<1)
        return address|(1<<21)|(ra<<16)
    words=[transfer(load,3),transfer(store,4),0x4E800020]
    own_memory.lift_function([decode(w,base+i*4) for i,w in enumerate(words)],base,base+12)
with (out/'memory_recomp.h').open('w') as header:
    header.write('#pragma once\n#include "ppu_recomp.h"\nextern "C" {\n')
    for function in own_memory.functions: header.write(f'void {function.name}(ppu_context*);\n')
    header.write('}\n')
own_memory.header_name='memory_recomp.h'
(out/'memory_recomp.cpp').write_text(own_memory.emit_source())
