"""Own SPU calls between independently prepared resident images."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys


def images(root):
    sys.path.insert(0, str(Path(root) / 'external/ps3recomp/tools'))
    from wrap_spu_elf import wrap
    def call(pc, target): return 0x33000000 | ((((target-pc)//4) & 0xFFFF) << 7)
    caller=bytearray(0x48)
    struct.pack_into('>4I',caller,0,0x40800083,call(0x1004,0x2000),0x1C004183,0)
    struct.pack_into('>2I',caller,0x40,0x40800884,0x35000000)
    provider=struct.pack('>5I',0x24004080,call(0x2004,0x1040),0x34004080,0x1C01C183,0x35000000)
    other=bytearray(provider);struct.pack_into('>I',other,12,0x1C020183)
    return {'caller':wrap(bytes(caller),base=0x1000,entry=0x1000),
            'provider':wrap(provider,base=0x2000,entry=0x2000),
            'other':wrap(bytes(other),base=0x2000,entry=0x2000)}


def generate(root,out):
    root,out=Path(root),Path(out);out.mkdir(exist_ok=True)
    blobs=images(root);sha={name:hashlib.sha256(b).hexdigest() for name,b in blobs.items()}
    bindings={'schema_version':1,'calls':[
        {'caller_sha256':sha['caller'],'target':0x2000,'provider_sha256s':[sha['provider']]},
        *({'caller_sha256':sha[n],'target':0x1040,'provider_sha256s':[sha['caller']]} for n in ('provider','other'))]}
    config=out/'calls.json';config.write_text(json.dumps(bindings))
    command=[sys.executable,'-B',str(root/'external/ps3recomp/tools/build_spu_workloads.py'),
        '--lifted',str(out/'aot'),'--out',str(out/'aot/registry.c'),'--register-fn','own_external_register',
        '--constructor','--merge-chunks','--external-calls',str(config),
        '--data-range','spu_'+sha['caller']+'=0x1010:0x1040']
    for name,b in blobs.items():
        p=out/(name+'.elf');p.write_bytes(b);command+=['--input',str(p)]
    result=subprocess.run(command,capture_output=True,text=True)
    if result.returncode:raise RuntimeError(result.stdout+result.stderr)
    report=json.loads((out/'aot/inventory.json').read_text())
    assert report['complete'] and len(report['external_calls'])==3
    meta=''
    for name,b in blobs.items():
        item=next(p for p in report['programs'] if p['sha256']==sha[name])
        source=out/'aot'/item['name']/'spu_recomp.c'
        (out/(name+'.c')).write_text('#include "'+source.as_posix()+'"\n')
        meta+=f'#define OWN_EXTERNAL_{name.upper()}_ID {item["image_id"]}\n'
        from spu_elf import validate_spu_elf
        segment=validate_spu_elf(b)['loads'][0]
        code=b[segment['off']:segment['off']+segment['filesz']]
        meta+=f'static const unsigned char own_external_{name}[]={{'+','.join(str(x) for x in code)+'};\n'
    (out/'meta.h').write_text(meta)
    (out/'registry.c').write_text('#include "'+(out/'aot/registry.c').as_posix()+'"\n')
