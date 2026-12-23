/* Own GPU fixture: an ordered, clipped local colour copy must retain pixels. */
static int color_local_probe(const char* mode)
{
    extern int cellGcm_syscall_tile(u32,u32,u32,u32,u32,u32,u32,u32,int);
    if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
       !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 240;
    const int clipped=!strcmp(mode,"clip"),same=!strcmp(mode,"same"),initial=!strcmp(mode,"initial");
    const int overlap=!strcmp(mode,"overlap"),bounds=!strcmp(mode,"bounds");
    const int interior=!strcmp(mode,"interior"),pending=!strcmp(mode,"pending");
    const int square=!strcmp(mode,"existing_msaa4");
    const int existing=strstr(mode,"existing")!=NULL || interior,counts=!strcmp(mode,"reports"),wrong=!strcmp(mode,"wrong_oracle");
    const u32 source=!strcmp(mode,"zero")?0:0x100000;
    const u32 destination=same || overlap?source:!strcmp(mode,"untiled_destination")?0x180000:source+0x10000;
    const u32 io=0x80000,ea=cellGcmResolveIO(io),pitch=512,main_pitch=320;
    memset(vm_base+ea-16,0xA5,main_pitch*64+32);
    if(strstr(mode,"unknown_source")) local_word(source+0xFFFC,1);
    if(strstr(mode,"unknown_destination") || !strcmp(mode,"existing_nonzero")) local_word(destination+0xFFFC,1);
    if(cellGcm_syscall_tile(2,0,source,0x20000,pitch,7,16,0,1)) return 241;
    method(NV4097_SET_CONTEXT_DMA_COLOR_A,CELL_GCM_CONTEXT_DMA_MEMORY_FRAME_BUFFER);
    method(NV4097_SET_SURFACE_COLOR_TARGET,1);method(NV4097_SET_SURFACE_FORMAT,0x108);
    if(square) {
        method(NV4097_SET_SURFACE_FORMAT,0x4108);
        method(NV4097_SET_ANTI_ALIASING_CONTROL,0xFFFF0001);
    }
    method(NV4097_SET_SURFACE_PITCH_A,pitch);
    method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,64u<<16);method(NV4097_SET_SURFACE_CLIP_VERTICAL,64u<<16);
    method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
    if(existing) {
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,destination);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF2468AC);method(NV4097_CLEAR_SURFACE,0xF0);
    }
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,source);
    /* Binding the FIFO completes prior work: a draw left in the batch, as the
     * walker leaves it, has to come after. */
    if(pending) cellGcm_syscall_set_fifo(0,0);
    if(!initial && !strstr(mode,"unknown_source")) {
        method(NV4097_SET_COLOR_CLEAR_VALUE,0x7FDCBA98);method(NV4097_CLEAR_SURFACE,0xF0);
        const u32 edge=square?8:16;
        method(NV4097_SET_SCISSOR_HORIZONTAL,edge<<16|edge);method(NV4097_SET_SCISSOR_VERTICAL,edge<<16|edge);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF123456);method(NV4097_CLEAR_SURFACE,0xF0);
    }
    if(pending) {
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);method(NV4097_SET_STENCIL_TEST_ENABLE,0);
        method(NV4097_SET_COLOR_MASK,0);draw();method(NV4097_SET_COLOR_MASK,0x01010101);
        if(!draws_into_local(source)) return 249;
    }
    u64 first_stamp=0,last_stamp=0;u32 first_count=0,last_count=0;
    if(counts) {
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);method(NV4097_SET_STENCIL_TEST_ENABLE,0);
        method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
        probe_emit(0x17C8,1);probe_emit(0x17CC,1);
        method(NV4097_SET_COLOR_MASK,0);draw();method(NV4097_SET_COLOR_MASK,0x01010101);
        if(!report(&first_stamp,&first_count) || !first_stamp || !first_count) return 242;
    }
    UINT before=0,after=0;
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 243;
    const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
    if(!strcmp(mode,"no_backend")) s_d3d12_backend.copy_color_to_local=NULL;
    fifo_emit((3u<<13)|0x184,0xFEED0000);fifo_emit((3u<<13)|0x300,0xA);
    fifo_emit((3u<<13)|0x304,(!strcmp(mode,"pitch")?pitch/2:pitch)<<16);fifo_emit((3u<<13)|0x30C,destination+(interior?32u*4:0));
    fifo_emit((6u<<13)|0x184,0xFEED0000);fifo_emit((6u<<13)|0x198,0x313371C3);
    fifo_emit((6u<<13)|0x300,3);fifo_emit((6u<<13)|0x304,3);
    fifo_emit((6u<<13)|0x308,clipped?(12u<<16|12u):0);
    fifo_emit((6u<<13)|0x30C,clipped?(24u<<16|24u):(64u<<16|(bounds?256u:64u)));
    fifo_emit((6u<<13)|0x310,8u<<16|(bounds?120u:overlap?9u:interior?0u:8u));fifo_emit((6u<<13)|0x314,32u<<16|32u);
    fifo_emit((6u<<13)|0x318,0x100000);fifo_emit((6u<<13)|0x31C,0x100000);
    fifo_emit((6u<<13)|0x400,32u<<16|33u);fifo_emit((6u<<13)|0x404,0x20000|pitch);
    fifo_emit((6u<<13)|0x408,source+8*pitch+8*4);fifo_emit((6u<<13)|0x40C,0);
    if(pending) word(cellGcm_control_guest_addr(),fifo_size);else cellGcm_syscall_set_fifo(fifo_size,0);
    cellGcm_rsx_process_fifo();
    if(!strcmp(mode,"cpu_read")) return *(volatile u32*)(vm_base+0xC0000000u+destination);
    if(counts && (!report(&last_stamp,&last_count) || last_stamp<first_stamp || last_count!=first_count)) return 244;
    if(!strcmp(mode,"retained") || initial) {
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,source+(initial?8*pitch:0));
        method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,(initial?128u:64u)<<16);
        method(NV4097_SET_SURFACE_CLIP_VERTICAL,(initial?32u:64u)<<16);
        method(NV4097_SET_SCISSOR_HORIZONTAL,(initial?128u:64u)<<16);
        method(NV4097_SET_SCISSOR_VERTICAL,(initial?32u:64u)<<16);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF00FF00);method(NV4097_CLEAR_SURFACE,0xF0);
    }
    const u32 copied_height=initial?40u:64u;
    if(!s_d3d12_backend.copy_color_to_main(NULL,destination,pitch,io,main_pitch,64,copied_height)) return 245;
    const u32 left=interior?32:clipped?12:8,top=clipped?12:8,right=interior?64:clipped?36:40,bottom=clipped?36:40;
    for(u32 y=0;y<64;++y) for(u32 x=0;x<main_pitch/4;++x) {
        const int copied=x>=left && x<right && y>=top && y<bottom;
        const u32 source_x=interior?x-24:x;
        const u32 pattern=initial?0:((source_x>=16 && source_x<32 && y>=16 && y<32)?0xFF123456:0x7FDCBA98);
        u32 expected=x>=64 || y>=copied_height?0xA5A5A5A5:(same || copied)?pattern:existing?0xFF2468AC:0;
        if(wrong && x==20 && y==20) expected^=1;
        const u32 actual=guest_word(ea+y*main_pitch+x*4);
        if(actual!=expected) {
            fprintf(stderr,"local colour copy %s at %u,%u actual=%08X expected=%08X\n",mode,x,y,actual,expected);
            return wrong?1:246;
        }
    }
    for(u32 i=0;i<16;++i) if(vm_base[ea-16+i]!=0xA5 || vm_base[ea+main_pitch*64+i]!=0xA5) return 247;
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || after!=before ||
       s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<fence) return 248;
    puts("Local colour copy retained GPU pixels, clipping, destination contents, reports and presentation order");
    rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
}
