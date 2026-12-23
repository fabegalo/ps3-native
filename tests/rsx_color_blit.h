/* Own GPU fixture for data computed on the GPU: a CPU-written float table is
 * sampled into an untiled local float target, copied by NV3089 as 32-bit
 * pixels and read back by the CPU as big-endian components. */
static int color_blit_probe(const char* mode)
{
    if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
       !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 240;
    const int half=!strcmp(mode,"half"),main_memory=!strcmp(mode,"main"),wrong=!strcmp(mode,"wrong_oracle");
    const int rewritten=!strcmp(mode,"rewritten"),wide=!strcmp(mode,"wide");
    const u32 width=half?32:128,height=half?32:1,words=half?2:4;
    /* A target wider than 2048 without depth, read back at its right edge. */
    const u32 surface=wide?2560:width,skip=surface-width,step=surface/width;
    const u32 row=width*words*4,pitch=half?512:2048,target_pitch=wide?surface*16:pitch;
    const u32 table=0x140000,target=0x150000,io=0x80000,destination=main_memory?io:0x160000;
    const u32 ea=main_memory?cellGcmResolveIO(io):0xC0000000u+destination;
    zcull_probe_scene(method,local_word,0);
    for(u32 i=0;i<width*height*words;++i) {
        const float value=(float)i*0.375f-7.0f;u32 bits;memcpy(&bits,&value,4);
        local_word(table+i*4,half?0x38003C00u+(i&0x3FF)*0x10001u:bits);
    }
    for(u32 i=0;i<target_pitch*height;i+=4) local_word(target+i,0x5A5A5A5A);
    memset(vm_base+ea-16,0xA5,pitch*height+32);
    static const u32 uv[4][2]={{0,0},{0x3F800000,0},{0x3F800000,0x3F800000},{0,0x3F800000}};
    for(u32 i=0;i<4;++i) {local_word(0x20010+i*32,uv[i][0]);local_word(0x20014+i*32,uv[i][1]);}
    u8 vp[32];rsx_test_vp_mov_out(vp,0,RSX_TEST_VP_SWZ_IDENT,0,0);
    rsx_test_vp_mov_out(vp+16,3,RSX_TEST_VP_SWZ_IDENT,7,1);
    method(NV4097_SET_TRANSFORM_PROGRAM_LOAD,0);
    for(u32 i=0;i<sizeof vp;i+=4)
        method(NV4097_SET_TRANSFORM_PROGRAM+i,(u32)vp[i]|(u32)vp[i+1]<<8|(u32)vp[i+2]<<16|(u32)vp[i+3]<<24);
    rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
    method(NV4097_SET_DEPTH_TEST_ENABLE,0);
    method(NV4097_SET_SURFACE_FORMAT,half?0x14B:0x14C);method(NV4097_SET_SURFACE_PITCH_A,target_pitch);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,target);
    method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,surface<<16);method(NV4097_SET_SURFACE_CLIP_VERTICAL,height<<16);
    method(NV4097_SET_SCISSOR_HORIZONTAL,surface<<16);method(NV4097_SET_SCISSOR_VERTICAL,height<<16);
    method(0xA00,surface<<16);method(0xA04,height<<16);
    scalar(0xA20,(float)surface/2);scalar(0xA24,(float)height/2);
    scalar(0xA30,(float)surface/2);scalar(0xA34,-(float)height/2);
    method(NV4097_SET_TEXTURE_OFFSET,table);method(NV4097_SET_TEXTURE_FORMAT,half?0x0001BA29:0x0001BB29);
    method(NV4097_SET_TEXTURE_IMAGE_RECT,width<<16|height);method(NV4097_SET_TEXTURE_CONTROL3,1u<<20|row);
    method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
    method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);method(NV4097_SET_TEXTURE_FILTER,0x01010000);
    /* Binding the FIFO completes prior work; the draw has to come after it. */
    cellGcm_syscall_set_fifo(0,0);
    UINT before=0,after=0;
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 241;
    draw();
    if(rewritten) {
        /* A CPU write after the draw is the newer content: the copy keeps it. */
        if(!d3d12_submit(NULL)) return 242;
        for(u32 i=0;i<row*height;i+=4) local_word(target+i,0x11223344u+i);
    }
    if(!strcmp(mode,"no_backend")) {s_d3d12_backend.read_local_color=NULL;s_d3d12_backend.queue_local_copy=NULL;}
    const u32 pixels=half?64:512;
    fifo_emit((3u<<13)|0x184,main_memory?0xFEED0001:0xFEED0000);fifo_emit((3u<<13)|0x188,main_memory?0xFEED0001:0xFEED0000);
    fifo_emit((3u<<13)|0x300,0xA);
    fifo_emit((3u<<13)|0x304,pitch<<16|pitch);fifo_emit((3u<<13)|0x30C,destination);
    fifo_emit((6u<<13)|0x184,0xFEED0000);fifo_emit((6u<<13)|0x198,0x313371C3);
    fifo_emit((6u<<13)|0x300,3);fifo_emit((6u<<13)|0x304,3);
    fifo_emit((6u<<13)|0x308,0);fifo_emit((6u<<13)|0x30C,height<<16|pixels);
    fifo_emit((6u<<13)|0x310,0);fifo_emit((6u<<13)|0x314,height<<16|pixels);
    fifo_emit((6u<<13)|0x318,0x100000);fifo_emit((6u<<13)|0x31C,0x100000);
    fifo_emit((6u<<13)|0x400,height<<16|pixels);fifo_emit((6u<<13)|0x404,0x20000|target_pitch);
    fifo_emit((6u<<13)|0x408,target+skip*16);fifo_emit((6u<<13)|0x40C,0);
    /* A label behind the copy: whoever sees it may read the copied bytes. */
    const int label=!strcmp(mode,"label");
    if(label) {
        fifo_emit(0x1A4,0x66606660);fifo_emit(0x1D6C,0x90);
        fifo_emit(0x1D74,7);
    }
    word(cellGcm_control_guest_addr(),fifo_size);cellGcm_rsx_process_fifo();
    /* GET only tracks reading; the copy itself completes with its batch. */
    const int blocking=main_memory || rewritten || !strcmp(mode,"no_backend");
    if(s_local_copy.queued==blocking || (blocking && rsx_local_copies)) return 246;
    if(rsx_local_copies) {
        const u32 slot=previous_slot();
        if(s_d3d.batches[slot].release[0].kind!=QUEUED_COPY || (label &&
           (s_d3d.batches[slot].releases!=2 || s_d3d.batches[slot].release[1].kind!=QUEUED_RELEASE))) return 247;
        /* Neighbouring bytes are not part of the copy. */
        rsx_observe_local(destination-16,16);rsx_observe_local(destination+pitch*height,16);
        if(!rsx_local_copies) return 248;
    }
    if(!strcmp(mode,"texture")) {
        method(NV4097_SET_TEXTURE_OFFSET,destination);rsx_observe_primitive(&state,0);
    } else if(!strcmp(mode,"vertex")) {
        method(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET,destination);rsx_observe_vertices(&state,1,2);
    } else if(!strcmp(mode,"surface")) {
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,destination);rsx_observe_primitive(&state,1);
    } else s_d3d12_backend.finish_releases(&s_d3d,0,0,0);
    if(rsx_local_copies) return 249;
    for(u32 y=0;y<height;++y) for(u32 x=0;x<pitch;x+=4) {
        u32 expected=x>=row?0xA5A5A5A5u:rewritten?0x11223344u+y*pitch+x:
            guest_word(0xC0000000u+table+y*row+(skip+x/(words*4))/step*(words*4)+x%(words*4));
        if(wrong && x==36) expected^=1;
        const u32 actual=guest_word(ea+y*pitch+x);
        if(actual!=expected) {
            fprintf(stderr,"drawn local copy %s at %u,%u actual=%08X expected=%08X\n",mode,x,y,actual,expected);
            return wrong?1:243;
        }
    }
    for(u32 i=0;i<16;++i) if(vm_base[ea-16+i]!=0xA5 || vm_base[ea+pitch*height+i]!=0xA5) return 244;
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || after!=before) return 245;
    puts("Drawn local float target: exact big-endian components reach the 2D copy, CPU rewrites stay authoritative, padding kept, no presentation");
    rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
}
