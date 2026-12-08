"""Validate cross-image coverage while retaining the existing AOT dispatcher."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from spu_external_fixture import generate, images

ROOT=Path(__file__).resolve().parents[1]


class ExternalCalls(unittest.TestCase):
    def test_declared_calls_and_providers_are_prepared_and_fail_closed(self):
        with tempfile.TemporaryDirectory(prefix='own-spu-external-') as temporary:
            out=Path(temporary);generate(ROOT,out)
            config=out/'calls.json';original=json.loads(config.read_text())
            report=json.loads((out/'aot/inventory.json').read_text())
            self.assertTrue(report['complete'])
            self.assertEqual(report['external_calls'],original['calls'])
            registry=(out/'aot/registry.c').read_text()
            caller_source=next(p for p in report['programs'] if p['sha256']==hashlib.sha256(images(ROOT)['caller']).hexdigest())
            source=(out/'aot'/caller_source['name']/'spu_recomp.c').read_text()
            self.assertIn('ctx->pc = 0x2000u;',source)
            self.assertIn('g_spu_trampoline_fn = spu_indirect_branch;',source)
            self.assertNotIn('spu_interp_run(',registry)
            command=[sys.executable,'-B',str(ROOT/'external/ps3recomp/tools/build_spu_workloads.py'),
                '--lifted',str(out/'aot'),'--out',str(out/'aot/registry.c'),
                '--allow-partial','--external-calls',str(config)]
            for name in images(ROOT):command+=['--input',str(out/(name+'.elf'))]
            caller=hashlib.sha256(images(ROOT)['caller']).hexdigest()
            for change in ('absent_provider','self_provider','unaligned','local_override','unused_call'):
                data=json.loads(json.dumps(original));call=data['calls'][0]
                if change=='absent_provider':call['provider_sha256s']=['f'*64]
                elif change=='self_provider':call['provider_sha256s']=[caller]
                elif change=='unaligned':call['target']+=1
                elif change=='local_override':call['target']=0x1000
                else:call['target']=0x2008
                config.write_text(json.dumps(data))
                with self.subTest(change=change):
                    result=subprocess.run(command,capture_output=True,text=True,timeout=15)
                    self.assertNotEqual(result.returncode,0,result.stdout+result.stderr)
                    self.assertFalse((out/'aot/sources.cmake').exists())


if __name__=='__main__':unittest.main()
