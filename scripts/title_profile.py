"""Write a title preparation profile from a validated local preparation (maintainer tool).

A profile holds only identities and options: SHA-256 of the original SELF and of the
decrypted modules the user supplies, PRX bases/libraries, the PUP identity, SPU options
and the offsets at which SPU payloads sit inside those decrypted modules. It contains no
game or firmware bytes and no generated code. src/ps3native/title.py replays it.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'src'))
from ps3native.title import rebuild, recipe_sources, spu_parts  # noqa: E402


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def cmake_values(path):
    text = Path(path).read_text(encoding='utf-8')
    return {k: v for k, v in re.findall(r'^(PS3_NATIVE_[A-Z_]+):[A-Z]+=(.*)$', text, re.M)}


def spu_payload(data):
    """(payload, base, entry, code size) of a single-segment wrapped SPU ELF, or None."""
    if data[:6] != b'\x7fELF\x01\x02' or struct.unpack_from('>H', data, 18)[0] != 23:
        return None
    entry, phoff, shoff = struct.unpack_from('>III', data, 24)
    count = struct.unpack_from('>H', data, 44)[0]
    loads = [struct.unpack_from('>8I', data, phoff + i * 32) for i in range(count)]
    loads = [p for p in loads if p[0] == 1 and p[4]]
    if len(loads) != 1 or shoff + 80 > len(data):
        return None
    _, offset, vaddr, _, size, *_ = loads[0]
    return data[offset:offset + size], vaddr, entry, struct.unpack_from('>10I', data, shoff + 40)[5]


def derive_one(data, originals):
    for source, blob in originals.items():
        offset = blob.find(data)
        if offset >= 0:
            return dict(source=source, offset=offset, size=len(data))
    found = spu_payload(data)
    if not found or len(found[0]) < 64:
        return None
    payload, base, entry, code = found
    for source, blob in originals.items():
        offset = blob.find(payload)
        while offset >= 0:
            recipe = dict(source=source, offset=offset, size=len(payload), base=base, entry=entry, code_size=code)
            if rebuild(recipe, originals) == data:
                return recipe
            offset = blob.find(payload, offset + 1)
    return framed(data, originals)


def framed(data, originals):
    """The largest loaded segment found in an original, inside this file's own headers."""
    if data[:6] != b'\x7fELF\x01\x02':
        return None
    phoff = struct.unpack_from('>I', data, 28)[0]
    loads = [struct.unpack_from('>8I', data, phoff + i * 32) for i in range(struct.unpack_from('>H', data, 44)[0])]
    loads = sorted((p for p in loads if p[0] == 1 and p[4] >= 64), key=lambda p: -p[4])
    if not loads:
        return None
    at, size = loads[0][1], loads[0][4]
    frame = data[:at] + data[at + size:]
    if len(frame) > 4096:
        return None
    for source, blob in originals.items():
        offset = blob.find(data[at:at + size])
        if offset >= 0:
            return dict(source=source, offset=offset, size=size, at=at, frame=frame.hex())
    return None


def derive(path, originals, generated=False):
    """How title.py rebuilds this SPU input from decrypted originals, verified byte for byte."""
    data = Path(path).read_bytes()
    recipe = derive_one(data, originals)
    parts = None if recipe else spu_parts(data)
    if parts and len(parts) > 1:
        pieces = [derive_one(part, originals) for part in parts]
        recipe = dict(concat=pieces) if all(pieces) else None
    if recipe is None and len(data) <= 1024 and generated:
        recipe = dict(literal=data.hex())  # project-generated stub (e.g. register save/restore), listed by --generated
    if recipe and rebuild(recipe, originals) != data:
        raise ValueError('SPU recipe does not reproduce ' + str(path))
    return recipe


def keep_programs(options, kept):
    """Drop options that name SPU programs outside the profile (their sources were excluded)."""
    keep = {name.removeprefix('spu_') for name in kept}
    for name in ('extra_funcs', 'code_end', 'data_range', 'reloc_image'):
        options[name] = [v for v in options.get(name) or [] if v.split('=', 1)[0] in kept]
    for name in ('handled', 'image_ids'):
        if options.get(name):
            options[name] = {k: v for k, v in options[name].items() if k in keep}
    if options.get('code_variants'):
        variants = [v for v in options['code_variants']['variants'] if v['owner_sha256'] in keep]
        for variant in variants:
            if variant['variant_sha256'] not in keep:
                raise ValueError('Missing SPU code variant for retained owner ' + variant['owner_sha256']
                                 + ': ' + variant['variant_sha256'])
        options['code_variants'] = dict(options['code_variants'], variants=variants) if variants else None
    if options.get('external_calls'):
        calls = [dict(c, provider_sha256s=[s for s in c['provider_sha256s'] if s in keep])
                 for c in options['external_calls']['calls'] if c['caller_sha256'] in keep]
        for call in calls:
            if not call['provider_sha256s']:
                raise ValueError('Missing SPU call provider for retained caller ' + call['caller_sha256'])
        options['external_calls'] = dict(options['external_calls'], calls=calls) if calls else None
    return options


def firmware_entry(directory, role):
    receipt = json.loads((Path(directory) / 'receipt.json').read_text(encoding='utf-8'))
    key = receipt['key']
    if receipt.get('stage') != 'original-prx-aot-generated':
        raise ValueError('expected an original PRX preparation: ' + str(directory))
    source = next(Path(p) for p in receipt['inputs'] if receipt['inputs'][p] == key['source_sha256'])
    selves = [Path(p) for p in receipt['inputs'] if Path(p).suffix == '.sprx']
    firmware = key['firmware_sha256']
    if not firmware and key.get('module_only') and len(selves) == 1:
        firmware = receipt['inputs'][str(selves[0])]
    provenance = next(Path(p) for p in receipt['inputs'] if receipt['inputs'][p] == firmware)
    entry = dict(name=source.name, sha256=key['source_sha256'], library=key['library'], base=key['base'],
                 module_start=key['module_start'], additional_libraries=key.get('additional_libraries', []),
                 role=role, firmware=dict(name=provenance.name, sha256=firmware))
    if key.get('module_only'):
        entry['module_only'] = True
    if key.get('static_providers'):
        entry['providers'] = [dict(sha256=p['sha256'], exports=p['exports']) for p in key['static_providers']]
    # An attached original SELF (prx_identity.attach_self) fixes the module's guest location.
    if selves:
        if len(selves) != 1 or receipt['inputs'][str(selves[0])] != firmware:
            raise ValueError('attached SELF must be the module firmware provenance: ' + str(directory))
        entry['guest'] = '/' + '/'.join(selves[0].parts[-4:])
    return entry, source


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--catalog', type=Path, required=True, help='catalog record of the original title')
    parser.add_argument('--cmake', type=Path, required=True, help='CMakeCache.txt or profile.json of the validated build')
    parser.add_argument('--elf', type=Path, required=True, help='decrypted PPU executable that was prepared')
    parser.add_argument('--self', dest='self_path', required=True, help='original SELF, relative to PS3_GAME')
    parser.add_argument('--spawn-priority', type=int)
    parser.add_argument('--spawn-flags', type=int)
    parser.add_argument('--original', type=Path, action='append', default=[], help='other decrypted original module')
    parser.add_argument('--content', type=Path, action='append', default=[], help='original game file holding SPU programs')
    parser.add_argument('--exclude-spu-source', type=Path, action='append', default=[],
                        help='decrypted executable of another title whose SPU programs are left out')
    parser.add_argument('--generated', type=Path, action='append', default=[],
                        help='small SPU stub generated by the project (not original bytes), kept verbatim')
    parser.add_argument('--evidence', required=True)
    parser.add_argument('--limitations', required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    original = json.loads(args.catalog.read_text(encoding='utf-8'))
    sfo = original['metadata']['PARAM.SFO']
    files = {f['path']: f['sha256'] for f in original['files']}
    values = json.loads(args.cmake.read_text(encoding='utf-8')) if args.cmake.suffix == '.json' else cmake_values(args.cmake)
    generation = json.loads((Path(values['PS3_NATIVE_RECOMP_DIR']) / 'receipt.json').read_text(encoding='utf-8'))
    if generation['key']['input_sha256'] != sha(args.elf):
        raise ValueError('the PPU generation belongs to another ELF')
    modules, sources = [], {sha(args.elf): args.elf}
    roles = [(values['PS3_NATIVE_FIRMWARE_DIR'], 'primary')] + [(d, 'extra') for d in values.get('PS3_NATIVE_EXTRA_FIRMWARE_DIRS', '').split(';') if d]
    audio = values.get('PS3_NATIVE_AUDIO_SERVICE_DIR') or values.get('PS3_NATIVE_RESOLVED_AUDIO_SERVICE_DIR')
    if audio:
        roles.append((audio, 'audio-service'))
    for directory, role in roles:
        entry, source = firmware_entry(directory, role)
        modules.append(entry)
        sources[entry['sha256']] = source
    pups = {m['firmware']['sha256'] for m in modules if m['firmware']['name'].upper().endswith('.PUP')}
    if len(pups) != 1:
        raise ValueError('the PRX preparations must name one PUP')
    for path in args.original:
        sources.setdefault(sha(path), path)
    # Relocated PRX images are regenerated by the firmware stage; SPU kernels are cut from them.
    images = {sha(p): p for d, _ in roles for p in (Path(d) / 'relocated').glob('*_image.bin')}
    excluded = {sha(p) for p in args.exclude_spu_source}
    for path in args.content:
        relative = path.resolve().relative_to(Path(original['source']).resolve()).as_posix()
        sources.setdefault(files[relative], path)
    blobs = {digest: path.read_bytes() for digest, path in {**sources, **images}.items()}
    blobs.update({sha(path): path.read_bytes() for path in args.exclude_spu_source})
    spu = None
    if values.get('PS3_NATIVE_SPU_DIR'):
        inventory = json.loads((Path(values['PS3_NATIVE_SPU_DIR']) / 'inventory.json').read_text(encoding='utf-8'))
        inputs, dropped = [], set()
        for item in inventory['inputs']:
            if item['sha256'] in excluded:
                dropped.add(item['path'])
                continue
            if item['sha256'] in sources:
                inputs.append(dict(name=Path(item['path']).name, sha256=item['sha256']))
                continue
            recipe = derive(item['path'], blobs, Path(item['path']).resolve() in {g.resolve() for g in args.generated})
            if recipe and recipe_sources(recipe) & excluded:
                dropped.add(item['path'])
                continue
            inputs.append(dict(name=Path(item['path']).name, sha256=item['sha256'], extract=recipe))
        kept = {p['name'] for p in inventory['programs']
                if any(o['path'] not in dropped for o in p.get('occurrences', [])) or not p.get('occurrences')}
        options = keep_programs(dict(inventory['provenance']['options']), kept)
        spu = dict(inputs=inputs, options=options, programs=len(kept))
    trophy = None
    if values.get('PS3_NATIVE_TROPHY_SERVICE_PRX'):
        service = Path(values['PS3_NATIVE_TROPHY_SERVICE_PRX'])
        package = Path(values['PS3_NATIVE_TROPHY_PACKAGE']).resolve().relative_to(Path(original['source']).resolve()).as_posix()
        trophy = dict(service=dict(name=service.name, sha256=sha(service)), package=package, package_sha256=files[package])
    spawn = None
    if args.spawn_priority is not None:
        spawn = dict(priority=args.spawn_priority, flags=args.spawn_flags)
    profile = dict(schema=1, id=f"{sfo['TITLE_ID']}-{sfo['APP_VER']}-{Path(args.self_path).stem}",
                   title=sfo['TITLE'], title_id=sfo['TITLE_ID'], app_version=sfo['APP_VER'],
                   evidence=args.evidence, limitations=args.limitations,
                   original=dict(self=args.self_path, self_sha256=files[args.self_path],
                                 param_sfo_sha256=files['PARAM.SFO']),
                   boot_path='/dev_bdvd/PS3_GAME/' + args.self_path, spawn_attributes=spawn,
                   firmware=dict(sha256=next(iter(pups))),
                   ppu=dict(name=args.elf.name, sha256=generation['key']['input_sha256']),
                   modules=modules, spu=spu, trophy=trophy)
    if values.get('PS3_NATIVE_UI_SERVICE_AOT'):
        elf = Path(values['PS3_NATIVE_UI_SERVICE_ELF'])
        profile['ui_service'] = dict(name=elf.name, sha256=sha(elf),
                                     self_sha256=sha(values['PS3_NATIVE_UI_SERVICE_SELF']))
    for module in modules:
        for provider in module.get('providers', []):
            if provider['sha256'] != profile.get('ui_service', {}).get('sha256'):
                raise ValueError('Static provider is outside the verified UI service')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(profile, indent=1, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
    unresolved = [i['name'] for i in (spu or {}).get('inputs', []) if 'extract' in i and not i['extract']]
    print(json.dumps(dict(profile=str(args.output), modules=len(modules), spu_inputs=len((spu or {}).get('inputs', [])),
                          unresolved_spu_inputs=unresolved)))


if __name__ == '__main__':
    main()
