from pathlib import Path
import sys
import tempfile
import unittest
from types import SimpleNamespace
import struct

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from ps3native.codegen import guard_sources
from ps3native.boot_subset import pointer_table_seeds, select_boot


class CodegenTests(unittest.TestCase):
    def test_spu_store_loop_proof_has_no_other_entry(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from spu_lifter import SPULifter
        label='loc_00010100:'
        body=['ctx->gpr[6] = spu_ls_read128(ctx, ctx->gpr[3]._u32[0]);',
              'spu_ls_write128(ctx, ctx->gpr[4]._u32[0], ctx->gpr[6]);',
              'ctx->gpr[5] = spu_ai(ctx->gpr[5], -1);']
        branch='if (ctx->gpr[5]._u32[0] != 0) goto loc_00010100;'
        grouped=SPULifter._data_store_blocks([label,*body,branch])
        self.assertLess(next(i for i,l in enumerate(grouped) if 'spu_ls_store_block stores' in l),
                        grouped.index('store_loc_00010100:'))
        self.assertEqual(sum('spu_ls_write128_block_try' in line for line in grouped),1)
        self.assertIn('if (ctx->ls == ctx->ls_store && !g_spu_ls_rdiag && !g_spu_ls_wdiag) {',grouped)
        special=SPULifter._data_store_blocks([label,'ctx->gpr[0] = spu_ai(ctx->gpr[0], 1);',
                                            'ctx->gpr[1] = spu_ai(ctx->gpr[1], 16);',*body,branch])
        self.assertNotIn('_spu_r0','\n'.join(special))
        self.assertNotIn('_spu_r1 ','\n'.join(special))
        for outside in ('goto loc_00010100;', 'if (ctx->gpr[7]._u32[0] == 0) goto loc_00010100;'):
            self.assertNotIn('spu_ls_write128_block','\n'.join(SPULifter._data_store_blocks([label,*body,branch,outside])))

    def test_spu_store_proofs_stop_at_observable_boundaries(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from spu_lifter import SPULifter
        block=['ctx->gpr[4] = spu_ai(ctx->gpr[4], 1);',
               'spu_ls_write128(ctx, ctx->gpr[3]._u32[0], ctx->gpr[4]);']*4
        for boundary in ('loc_00010000:', 'ctx->gpr[7] = spu_rdch(ctx, 0);',
                         'spu_wrch(ctx, 21, ctx->gpr[4]);', 'spu_trace_pc(ctx, 0x10000);'):
            result=SPULifter._data_store_blocks(block+[boundary]+block)
            self.assertEqual(sum('spu_ls_stores_proved(' in line for line in result),2)
            middle=result.index(boundary)
            self.assertEqual([line.strip() for line in result[middle-2:middle]],['}','}'])
            self.assertEqual(result[middle+1].strip(),'{')

    def test_spu_register_block_publishes_every_written_register(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from spu_lifter import SPULifter
        block=['ctx->gpr[4] = spu_ls_read128(ctx, ctx->gpr[3]._u32[0]);',
               '/* branch hint (ignored) */;',
               'ctx->gpr[5] = spu_a(ctx->gpr[4], ctx->gpr[6]);',
               'spu_ls_write128(ctx, ctx->gpr[3]._u32[0], ctx->gpr[5]);',
               'ctx->gpr[3] = spu_ai(ctx->gpr[3], 16);']
        result=[line.strip() for line in SPULifter._data_store_blocks(block)]
        split=result.index('} else {')
        fast,plain=result[:split],result[split+1:-2]
        self.assertEqual(plain,block)
        self.assertIn('u128 _r3 = spu_reg_get(ctx, 3), _r6 = spu_reg_get(ctx, 6);',fast)
        self.assertIn('u128 _r4, _r5;',fast)
        self.assertEqual(fast[-3:],[f'spu_reg_put(ctx, {r}, _r{r});' for r in (4,5,3)])
        self.assertFalse([line for line in fast[3:-3] if 'ctx->gpr' in line and not line.startswith('u128 ')])
        # One operation gains nothing: keep its plain form.
        self.assertEqual(SPULifter._data_store_blocks(block[4:]),block[4:])

    def test_spu_register_block_checks_floats_before_observation(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from spu_lifter import SPULifter
        block=['ctx->gpr[4] = spu_fm(ctx->gpr[4], ctx->gpr[6]);',
               'ctx->gpr[5] = spu_fa(ctx->gpr[4], ctx->gpr[5]);',
               'spu_ls_write128(ctx, ctx->gpr[3]._u32[0], ctx->gpr[5]);',
               'ctx->gpr[5] = spu_fs(ctx->gpr[4], ctx->gpr[5]);',
               'ctx->gpr[4] = spu_fm(ctx->gpr[5], ctx->gpr[4]);']
        code=[line.strip() for line in SPULifter._register_block(block)]
        split=code.index('} else {')
        self.assertEqual(code[split+1:split+1+len(block)],block)
        fast=code[:split]
        guards=[i for i,line in enumerate(fast) if 'spu_near_met(' in line]
        self.assertEqual(len(guards),2)
        store=next(i for i,line in enumerate(fast) if 'spu_ls_store128_bytes(' in line)
        self.assertLess(guards[0],store)
        self.assertLess(store,guards[1])
        self.assertTrue(all(i>guards[1] for i,line in enumerate(fast) if 'spu_reg_put(' in line))

    def test_spu_register_block_proves_an_address_once(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from spu_lifter import SPULifter
        store='spu_ls_write128(ctx, {}, ctx->gpr[9]);'.format
        ranges,accesses=SPULifter._block_ranges([
            store('ctx->gpr[1]._u32[0] + -0x10'),
            'ctx->gpr[1] = spu_ai(ctx->gpr[1], -160);',
            'ctx->gpr[4] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 0x20);',
            store('ctx->gpr[1]._u32[0] + 0x30'),
            'ctx->gpr[7] = spu_il(64);',
            store('ctx->gpr[1]._u32[0] + ctx->gpr[7]._u32[0]'),
            store('ctx->gpr[4]._u32[0] + 0x10'),        # a loaded base has no known address
            store('ctx->gpr[1]._u32[0] + 0x18'),        # half a quadword away: rounds on its own
            'ctx->gpr[8] = spu_ls_read128(ctx, 0x9C40);'])
        self.assertEqual(ranges,[('ctx->gpr[1]._u32[0] + (-128)',128,16,112),
                                 ('ctx->gpr[1]._u32[0] + (-136)',16,0,0)])
        self.assertEqual(accesses,{0:(0,112),2:(0,0),3:(0,16),5:(0,32),7:(1,0)})

    def test_spu_call_keeps_its_code_unless_the_return_entry_verifies(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from spu_lifter import SPULifter
        from spu_disasm import disassemble_spu
        code=bytes.fromhex('33020000'+'40800083'+'35000000')
        for bounds,kept in ({},True),({0x1000:0x1004,0x1004:0x100C},False):
            lifter=SPULifter(); lifter.original_bounds=bounds
            body='\n'.join(lifter.lift_function(disassemble_spu(code,0x1000),0x1000,0x100C).body_lines)
            self.assertEqual('SPU_CODE_RESTORE(ctx)' in body,kept)
            self.assertEqual('SPU_CODE_SAVE(ctx)' in body,kept)
            self.assertEqual(body.count('spu_code_enter_inline('),1 if kept else 2)

    def test_spu_functions_share_the_descriptor_of_a_chunk(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from spu_lifter import SPULifter
        from spu_disasm import disassemble_spu
        code=disassemble_spu(bytes.fromhex('40800083'+'40800184'+'35000000'),0x1000)
        lifter=SPULifter(); lifter.original_bounds={0x1000:0x1004,0x1004:0x100C}
        lifter.functions=[lifter.lift_function(code,start,0x100C) for start in (0x1000,0x1004)]
        source=lifter.emit_source('spu_recomp.h')
        self.assertEqual(source.count('static const spu_overlay_code_segment '),2)
        self.assertIn('code_01004_8_bytes[] = {0x40,0x80,0x01,0x84,0x35,0x00,0x00,0x00}',source)
        self.assertEqual(source.count('spu_code_enter_listed(ctx, &code_01004_8, &code_first, 2, code_01004_8_at);'),2)
        self.assertEqual(source.count('spu_code_enter_listed(ctx, &code_01000_4, &code_first, 2, code_01000_4_at);'),1)

    def test_spu_single_constructor_and_destructor_tables(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from find_spu_functions import detect_functions
        code=bytearray(64)
        for offset,value in ((0,0x35000000),(32,0x40800383),(36,0x35000000),
                             (48,0x40800483),(52,0x35000000)):
            struct.pack_into('>I',code,offset,value)
        def image(table):
            raw=bytearray(256)+code+struct.pack('>6I',*table)
            raw[:52]=struct.pack('>16sHHIIIIIHHHHHH',b'\x7fELF\x01\x02\x01'+bytes(9),
                2,23,1,0x100,52,0,0,52,32,2,0,0,0)
            struct.pack_into('>8I',raw,52,1,256,0x100,0x100,64,64,5,16)
            struct.pack_into('>8I',raw,84,1,320,0x200,0x200,24,24,6,16)
            return raw
        def starts(table):
            functions,_=detect_functions(image(table),verbose=False)
            return {start for start,end in functions}
        self.assertTrue({0x100,0x120,0x130}.issubset(starts([0xFFFFFFFF,0x120,0,0xFFFFFFFF,0x130,0])))
        self.assertNotIn(0x120,starts([0,0x120,0,0xFFFFFFFF,0x130,0]))
        self.assertNotIn(0x120,starts([0xFFFFFFFF,0x120,1,0xFFFFFFFF,0x130,0]))
        self.assertNotIn(0x120,starts([0xFFFFFFFF,0x121,0,0xFFFFFFFF,0x130,0]))

    def test_scheduler_checkpoints_cover_entry_and_backward_branch(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'external/ps3recomp/tools'))
        from ppu_lifter import PPULifter
        from ppu_disasm import decode
        words=[0x38630001,0x48000004,0x3863FFFF,0x4082FFFC,0x4E800020]
        lifter=PPULifter()
        function=lifter.lift_function([decode(w,0x1000+i*4) for i,w in enumerate(words)],0x1000,0x1014)
        lifter.functions=[function]
        text=lifter.emit_source()
        self.assertIn('void func_00001000(ppu_context* ctx) {\n    PPU_SCHEDULE(ctx);',text)
        self.assertIn('loc_00001008:\n    PPU_SCHEDULE(ctx);',text)
        self.assertIn('goto loc_00001008',text)
    def test_inline_jump_table_constant_base_and_clobber(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'external/ps3recomp/tools'))
        from ppu_lifter import discover_jump_tables, PPULifter
        from ppu_disasm import decode
        # Own synthetic signed-offset table, including a negative addi low half.
        for low_op, upper, low, table in [(14, 0x21, 0xF000, 0x20F000), (24, 0x20, 0xF000, 0x20F000)]:
            words = [0x2B9F0001, (15 << 26) | (9 << 21) | upper,
                     (low_op << 26) | (9 << 21) | (9 << 16) | low,
                     (21 << 26) | (31 << 21) | (2 << 11) | (29 << 1),
                     (31 << 26) | (9 << 16) | (23 << 1), 0x7C0007B4,
                     (31 << 26) | (9 << 11) | (266 << 1), 0x7C0903A6, 0x4E800420,
                     0x3860000B, 0x4E800020, 0x38600016, 0x4E800020]
            insns = [decode(w, 0x1000 + i*4) for i,w in enumerate(words)]
            memory = {table: (0x1024-table)&0xFFFFFFFF, table+4: (0x102C-table)&0xFFFFFFFF}
            cases = discover_jump_tables(insns, memory.get, None, 0x1000, 0x2000, [0x1000])
            self.assertEqual(cases, {0x1020: [0x1024, 0x102C]})
            lifter = PPULifter(); lifter.jump_tables = cases
            body = '\n'.join(lifter.lift_function(insns, 0x1000, 0x1034).body_lines)
            self.assertIn('goto loc_00001024', body)
            self.assertIn('goto loc_0000102C', body)
            changed = words[:2] + [0x39200000] + words[2:]
            clobbered = [decode(w, 0x1000+i*4) for i,w in enumerate(changed)]
            self.assertEqual(discover_jump_tables(clobbered, memory.get, None, 0x1000, 0x2000, [0x1000]), {})

    def test_ppu_reachability_keeps_calls_and_excludes_data_after_returns(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'external/ps3recomp/tools'))
        from ppu_lifter import PPULifter
        from ppu_disasm import decode
        words = [0x48001001, 0x4E800020, 0x48003001, 0x38800063]
        insns = [decode(word, 0x1000 + i * 4) for i, word in enumerate(words)]
        lifter = PPULifter(); body = lifter.lift_function(insns, 0x1000, 0x1010)
        self.assertIn(0x2000, lifter.call_targets)
        self.assertNotIn(0x4008, lifter.call_targets)
        self.assertNotIn('gpr[4]', '\n'.join(body.body_lines))
        # An independently prepared interior entry remains executable.
        tail = lifter.lift_function(insns, 0x100C, 0x1010)
        self.assertIn('gpr[4]', '\n'.join(tail.body_lines))

    def test_ppu_reachability_preserves_both_conditional_paths_and_indirect_cases(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'external/ps3recomp/tools'))
        from ppu_lifter import PPULifter
        from ppu_disasm import decode
        def lift(words, cases=None):
            lifter = PPULifter(); lifter.jump_tables = cases or {}
            instructions = [decode(word, 0x1000 + i * 4) for i, word in enumerate(words)]
            return '\n'.join(lifter.lift_function(instructions, 0x1000, 0x1000 + len(words) * 4).body_lines)
        body = lift([0x4182000C, 0x38600001, 0x48000008, 0x38800002, 0x4E800020, 0x38A00003])
        self.assertIn('gpr[3]', body); self.assertIn('gpr[4]', body); self.assertNotIn('gpr[5]', body)
        conditional_return = lift([0x4D820020, 0x38600001, 0x4E800020])
        self.assertIn('gpr[3]', conditional_return)
        indirect_call = lift([0x4E800421, 0x38600001, 0x4E800020])
        self.assertIn('gpr[3]', indirect_call)
        indirect_tail = lift([0x4E800420, 0x38800063, 0x38600001, 0x4E800020], {0x1000: [0x1008]})
        self.assertIn('gpr[3]', indirect_tail); self.assertNotIn('gpr[4]', indirect_tail)

    def test_stripped_pointer_tables_add_preparation_seeds_only(self):
        data = struct.pack('>4I', 0x10000, 0x2000, 0x20000, 0x2000)
        opds = SimpleNamespace(sh_addr=0x1000, sh_offset=0, sh_size=16, sh_flags=2, sh_type=1)
        table = SimpleNamespace(sh_addr=0x3000, sh_offset=16, sh_size=12, sh_flags=2, sh_type=1)
        image = SimpleNamespace(elf_header=SimpleNamespace(e_entry=0x1000), raw_data=data,
                                section_headers=[opds, table])
        image.get_section_data = lambda i: data if i == 0 else struct.pack('>3I', 0x1000, 0x1008, 0)
        self.assertEqual(pointer_table_seeds(image), [0x10000, 0x20000])
        image.get_section_data = lambda i: data if i == 0 else struct.pack('>3I', 0x1000, 0x1008, 0xDEADBEEF)
        self.assertEqual(pointer_table_seeds(image), [])

    def test_unsupported_lowering_cannot_become_success(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'ppu_recomp.c'
            path.write_text('/* TODO: op31_x1 */;\nif (flag) return; /* bc -> non-code 0x0 */\n/* bl -> non-code 0x0 */;\n/* trap: tw 0, r0, r0 — ignored */;', encoding='utf-8')
            counts = guard_sources(tmp)
            self.assertEqual(counts[path.name], 4)
            text = path.read_text(encoding='utf-8')
            self.assertEqual(text.count('ps3_native_stop();'), 4)
            self.assertIn('if (flag) {', text)
            self.assertEqual(guard_sources(tmp)[path.name], 0)
            path.write_text('fprintf(stderr, "[native-blocked] old guard"); fflush(stderr); exit(86);', encoding='utf-8')
            self.assertEqual(guard_sources(tmp)[path.name], 1)
            self.assertIn('ps3_native_stop();', path.read_text(encoding='utf-8'))

    def test_subset_selects_entry_and_seeds_without_skipping_missing_calls(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            (directory / 'ppu_recomp.h').write_text('// own test ABI')
            (directory / 'ppu_recomp_000.cpp').write_text('''// own generated-code shape
void func_00010000(ppu_context* ctx) {
    func_00010010(ctx);
}
void func_00010010(ppu_context* ctx) {
    func_00010020(ctx);
}
void func_00010020(ppu_context* ctx) {
    return;
}
''')
            output = select_boot(directory, 0x10000, limit=2, seeds=[0x10020])
            result = (output / 'ppu_recomp_boot_table.cpp').read_text()
            self.assertIn('ppu_unlifted_stub(0x00010010, ctx)', result)
            self.assertIn('function_table_count = 2', result)
            header_time = (output / 'ppu_recomp.h').stat().st_mtime_ns
            table_time = (output / 'ppu_recomp_boot_table.cpp').stat().st_mtime_ns
            select_boot(directory, 0x10000, limit=2, seeds=[0x10020])
            self.assertEqual((output / 'ppu_recomp.h').stat().st_mtime_ns, header_time)
            self.assertEqual((output / 'ppu_recomp_boot_table.cpp').stat().st_mtime_ns, table_time)
            select_boot(directory, 0x10000, limit=2, pages=[0x10010])
            self.assertIn('function_table_count = 3', (output / 'ppu_recomp_boot_table.cpp').read_text())
