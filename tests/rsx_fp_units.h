/* Own structured-flow fixtures; include after rsx_test_programs.h. */
static void fixture_fp_ife(u8* code,u32 otherwise,u32 end)
{
    memset(code,0,16);
    rsx_test_fp_put_word(code,0x42000000u);
    rsx_test_fp_put_word(code+4,0x001C0000u);
    rsx_test_fp_put_word(code+8,0x80000000u|otherwise/4);
    rsx_test_fp_put_word(code+12,end/4);
}
static void fixture_fp_fetch(u8* code,u32 unit)
{
    rsx_test_fp_tex_r0_tc0(code,unit);
    rsx_test_fp_put_word(code,rsx_fp_read_word(code)&~1u);
}
static int fixture_fp_units(const char* name,const u8* code,u32 bytes,u32 expected)
{
    const u32 actual=rsx_fp_texture_units(code,bytes);
    if(actual==expected) return 0;
    fprintf(stderr,"FP usage %s actual=%04X expected=%04X\n",name,actual,expected);return 1;
}
static int fp_flow_units_probe(void)
{
    u8 code[1024]={0};
    fixture_fp_ife(code,32,48);fixture_fp_fetch(code+16,2);fixture_fp_fetch(code+32,3);
    rsx_test_fp_put_word(code+48,1);
    if(fixture_fp_units("both arms",code,64,12)) return 1;
    fixture_fp_ife(code,48,48);memset(code+32,0,16);
    if(fixture_fp_units("no else",code,64,4)) return 2;
    for(u32 op=0;op<=5;++op) if(op!=2) {
        rsx_test_fp_put_word(code,0x40000000u|op<<24);
        if(fixture_fp_units("unverified transfer",code,64,0xFFFF)) return 3;
    }
    memset(code,0,sizeof code);fixture_fp_ife(code,48,64);
    rsx_test_fp_mov_r0_col0(code+16,RSX_TEST_FP_SWZ_IDENT);
    rsx_test_fp_put_word(code+16,rsx_fp_read_word(code+16)&~1u);
    rsx_test_fp_put_word(code+20,0x001C0002u);
    rsx_test_fp_tex_r0_tc0(code+32,15); /* Inline data resembling a fetch/end. */
    fixture_fp_fetch(code+48,3);rsx_test_fp_put_word(code+64,1);
    if(fixture_fp_units("exclude inline data",code,80,8)) return 4;
    fixture_fp_ife(code,32,64);
    if(fixture_fp_units("target inside constant",code,80,0xFFFF)) return 5;
    fixture_fp_ife(code,36,64);
    if(fixture_fp_units("unaligned target",code,80,0xFFFF)) return 6;
    fixture_fp_ife(code,48,80);
    if(fixture_fp_units("target past program",code,80,0xFFFF)) return 7;
    fixture_fp_ife(code,16,16);
    if(fixture_fp_units("backward end",code,80,0xFFFF)) return 8;
    fixture_fp_ife(code,48,64);rsx_test_fp_put_word(code+8,0xC0000000u);
    if(fixture_fp_units("overflowing target",code,80,0xFFFF)) return 9;
    fixture_fp_ife(code,48,64);
    if(fixture_fp_units("truncated program",code,79,0xFFFF)) return 10;
    rsx_test_fp_put_word(code+16,rsx_fp_read_word(code+16)|1u);
    if(fixture_fp_units("end inside conditional",code,80,0xFFFF)) return 11;
    memset(code,0,sizeof code);fixture_fp_ife(code,96,112);fixture_fp_ife(code+16,64,80);
    fixture_fp_fetch(code+32,4);fixture_fp_fetch(code+64,6);fixture_fp_fetch(code+80,7);
    fixture_fp_fetch(code+96,8);rsx_test_fp_put_word(code+112,1);
    if(fixture_fp_units("nested arms",code,128,0x1D0)) return 12;
    fixture_fp_ife(code+16,64,112);
    if(fixture_fp_units("crossing else boundary",code,128,0xFFFF)) return 13;
    for(u32 depth=32;depth<=33;++depth) {
        memset(code,0,sizeof code);
        for(u32 i=0;i<depth;++i) fixture_fp_ife(code+i*16,(depth+1)*16,(depth+1)*16);
        fixture_fp_fetch(code+depth*16,0);rsx_test_fp_put_word(code+(depth+1)*16,1);
        if(fixture_fp_units("nesting limit",code,(depth+2)*16,depth==32?1:0xFFFF)) return 14;
    }
    puts("FP usage unions verified IFE arms, excludes constants and preserves conservative unknown-flow/bounds rejection");return 0;
}
