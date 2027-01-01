/* Own depth/stencil storage regression: two non-nested guest clear rectangles. */
static int depth_storage_pixel(u32 width,u32 height,u32 x,u32 y,u8 rgba[4])
{
    wait_for_gpu();const u32 frame=s_d3d.frame_index;
    if(FAILED(s_d3d.cmd_allocators[frame]->lpVtbl->Reset(s_d3d.cmd_allocators[frame])) ||
       FAILED(s_d3d.cmd_list->lpVtbl->Reset(s_d3d.cmd_list,s_d3d.cmd_allocators[frame],NULL))) return 0;
    const int depth=off_ds_find(0x100000),view=off_ds_view_get(depth,width,height);
    if(depth<0 || view<0) return 0;
    const u32 key=s_d3d.off_rt[view].off;
    if(off_ds_view_get(depth,width,height)!=view) return 0;
    ds_convert(depth,view);
    if(FAILED(s_d3d.cmd_list->lpVtbl->Close(s_d3d.cmd_list))) return 0;
    ID3D12CommandList* lists[]={(ID3D12CommandList*)s_d3d.cmd_list};
    queue_execute(lists[0]);wait_for_gpu();
    return texture_pixel_at(key,x,y,rgba);
}
static int depth_storage_probe(const char* mode)
{
    const u32 first=0x123456,second=0xABCDEF,first_stencil=0x5A,second_stencil=0xC3;
    const u32 mask=strstr(mode,"stencil")?2:strstr(mode,"depth_only")?1:3;
    UINT before=0,after=0;u64 timestamp;u32 count;u8 pixel[4];
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before)) ||
       vm_commit(0xC0100000,0x840000) || vm_commit(0xC0A00000,0x400000) ||
       cellGcmSetTile(2,0,0x100000,0x840000,6144,9,0,0)) return 2;
    if(strstr(mode,"zcull")) {
        method(NV4097_SET_ZCULL_EN,3);
        CellGcmZcullInfo a={0x100000,576,704,0,2,0,0,1,5,128,255,1};
        CellGcmZcullInfo b={0x980000,64,64,0,2,0,0,1,5,128,255,1};
        if(vm_commit(0xC0980000,0x10000) || rsx_zcull_set(0,&a,0x10000000) ||
           rsx_zcull_set(1,&b,0x10000000)) return 15;
        method(NV4097_SET_SURFACE_ZETA_OFFSET,0x980000);
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF00);method(NV4097_CLEAR_SURFACE,3);
        if(!report(&timestamp,&count)) return 16;
        method(NV4097_SET_SURFACE_ZETA_OFFSET,0x100000);
    }
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0xA00000);
    method(NV4097_SET_SURFACE_PITCH_Z,6144);
    method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,372u<<16);
    method(NV4097_SET_SURFACE_CLIP_VERTICAL,668u<<16);
    method(NV4097_SET_SCISSOR_HORIZONTAL,372u<<16);
    method(NV4097_SET_SCISSOR_VERTICAL,668u<<16);
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,first<<8|first_stencil);
    method(NV4097_CLEAR_SURFACE,3);
    if(!report(&timestamp,&count) || count) return 3;
    const int slot=off_ds_find(0x100000);if(slot<0) return 4;
    ID3D12Resource* storage=s_d3d.off_ds[slot].res;
    if (!strcmp(mode,"depth_storage_texture")) {
        u8 vp[32];
        rsx_test_vp_mov_out(vp,0,RSX_TEST_VP_SWZ_IDENT,0,0);
        rsx_test_vp_mov_out(vp+16,3,RSX_TEST_VP_SWZ_IDENT,7,1);
        method(NV4097_SET_TRANSFORM_PROGRAM_LOAD,0);
        for(u32 i=0;i<32;i+=4)
            method(NV4097_SET_TRANSFORM_PROGRAM+i,(u32)vp[i]|(u32)vp[i+1]<<8|
                   (u32)vp[i+2]<<16|(u32)vp[i+3]<<24);
        rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,64u<<16);
        method(NV4097_SET_SURFACE_CLIP_VERTICAL,64u<<16);
        method(NV4097_SET_TEXTURE_OFFSET,0x100000);
        method(NV4097_SET_TEXTURE_FORMAT,0x0001A529);
        method(NV4097_SET_TEXTURE_IMAGE_RECT,64u<<16|64u);
        method(NV4097_SET_TEXTURE_CONTROL3,1u<<20|6144);
        method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);
        method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
        method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);
        method(NV4097_SET_TEXTURE_FILTER,0x01010000);
        const u8 expected[][4]={{0x34,0x56,0x5a,0x12},{0xcd,0xef,0xc3,0xab}};
        for (u32 i=0;i<2;++i) {
            if (i) {
                method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,second<<8|second_stencil);
                method(NV4097_CLEAR_SURFACE,3);
            }
            draw();
            if(!report(&timestamp,&count) || !texture_pixel(0xA00000,pixel) ||
               memcmp(pixel,expected[i],4)) return 22+i;
        }
        /* Same D24S8 generation, first as normalized depth, then as a
         * shadow map. Change only the comparison and finally the filter. */
        for(u32 v=0;v<4;++v) for(u32 c=0;c<3;++c) local_word(0x20010+32*v+4*c,0x3F000000);
        method(NV4097_SET_TEXTURE_FORMAT,0x0001B029);
        const u8 values[]={171,0,255,255};
        for(u32 i=0;i<4;++i) {
            const u32 func=i==0?0:i==1?1:4;
            method(NV4097_SET_TEXTURE_ADDRESS,0x30303u|(func<<28));
            if(i==3) method(NV4097_SET_TEXTURE_FILTER,0x02020000);
            draw();
            if(!report(&timestamp,&count) || !texture_pixel(0xA00000,pixel)) return 24;
            for(u32 c=0;c<4;++c) if(pixel[c]!=values[i]) {
                fprintf(stderr,"D24 phase %u component %u got %u expected %u\n",i,c,pixel[c],values[i]);
                return 25;
            }
        }
        /* More distinct shadow extents than the entire colour heap.
         * Only the derived views may turn over, never their Z24S8 source. */
        method(NV4097_SET_TEXTURE_ADDRESS,0x30303u);
        for(u32 i=0;i<MAX_OFF_RTS+2;++i) {
            method(NV4097_SET_TEXTURE_IMAGE_RECT,(65u+i)<<16|64u);
            draw();
            if(!report(&timestamp,&count) || s_d3d.off_ds[slot].res!=storage) return 26;
            if(!(i%32) || i==MAX_OFF_RTS+1) {
                if(!texture_pixel(0xA00000,pixel)) return 27;
                /* u=0.5 crosses the 64-wide second clear at width 129. */
                const u32 z=65u+i<129?second:first;
                const u8 wanted=(u8)(((u64)z*255+0x7fffff)/0xffffff);
                for(u32 c=0;c<4;++c) if(pixel[c]!=wanted) {
                    fprintf(stderr,"shadow width %u component %u got %u expected %u\n",65+i,c,pixel[c],wanted);
                    return 28;
                }
            }
        }
        /* One batch at a time was in flight: those extents shared a few blocks
         * of memory. A view placed on a used block shows only its own source. */
        if(!s_view_heaps_made || s_view_heaps_made>2*FRAME_COUNT) {
            fprintf(stderr,"conversion view heaps=%u\n",s_view_heaps_made);
            return 31;
        }
        for(u32 i=0;i<8;++i) {
            const u32 width=i&1?90u:80u,value=i<4?first:second;
            if(i==4) {
                method(NV4097_SET_SURFACE_ZETA_OFFSET,0x100000);
                method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,first<<8|first_stencil);method(NV4097_CLEAR_SURFACE,3);
                method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,second<<8|second_stencil);method(NV4097_CLEAR_SURFACE,3);
            }
            if(!i) { method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,first<<8|first_stencil);method(NV4097_CLEAR_SURFACE,3); }
            method(NV4097_SET_TEXTURE_IMAGE_RECT,width<<16|64u);
            draw();
            if(!report(&timestamp,&count) || !texture_pixel(0xA00000,pixel)) return 29;
            const u8 wanted=(u8)(((u64)value*255+0x7fffff)/0xffffff);
            if(pixel[0]!=wanted) {
                fprintf(stderr,"alternating width %u turn %u got %u expected %u\n",width,i,pixel[0],wanted);
                return 30;
            }
        }
        return 0;
    }
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0xC00000);
    method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,514u<<16);
    method(NV4097_SET_SURFACE_CLIP_VERTICAL,252u<<16);
    method(NV4097_SET_SCISSOR_HORIZONTAL,514u<<16);
    method(NV4097_SET_SCISSOR_VERTICAL,252u<<16);
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,second<<8|second_stencil);
    method(NV4097_CLEAR_SURFACE,mask);
    if(!report(&timestamp,&count) || count || off_ds_find(0x100000)!=slot ||
       s_d3d.off_ds[slot].res!=storage) return 5;
    if(strstr(mode,"zcull")) {
        /* The union is 514 wide through row 251, then 372 through row 667.
         * A rectangle just one row taller must not inherit the wider clear. */
        const u32 h=s_d3d.zcull_clear_heights[0];
        if(h!=704 || !s_d3d.zcull_clear_rows[0]) return 31;
        for(u32 plane=0;plane<2;++plane) {
            const u32* rows=s_d3d.zcull_clear_rows[0]+plane*h;
            if(!zcull_prefix_covered(rows,h,514,252) || zcull_prefix_covered(rows,h,514,253) ||
               !zcull_prefix_covered(rows,h,372,668) || zcull_prefix_covered(rows,h,372,669) ||
               !zcull_prefix_covered(rows,h,514,0) || zcull_prefix_covered(rows,h,1,h+1)) return 32;
        }
    }
    const u32 top_depth=(mask&1)?second:first,top_stencil=(mask&2)?second_stencil:first_stencil;
    const u8 top[4]={(u8)(top_depth>>8),(u8)top_depth,(u8)top_stencil,(u8)(top_depth>>16)};
    if(!depth_storage_pixel(372,668,100,100,pixel) || memcmp(pixel,top,4)) return 6;
    u8 bottom[4]={(u8)(first>>8),(u8)first,(u8)first_stencil,(u8)(first>>16)};
    if(strstr(mode,"wrong_oracle")) bottom[2]^=1;
    if(!depth_storage_pixel(372,668,100,600,pixel) || memcmp(pixel,bottom,4)) return strstr(mode,"wrong_oracle")?1:7;
    if(strstr(mode,"hole")) { depth_storage_pixel(514,668,500,600,pixel);return 8; }
    if(mask==3) {
        if(!depth_storage_pixel(514,252,500,100,pixel) || memcmp(pixel,top,4)) return 9;
        method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
        if(!d3d12_report(NULL,0x17CC,1,NULL,NULL) || !d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 10;
        draw();if(!report(&timestamp,&count) || count!=4096) return 11;
        if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 12;
        draw();if(!report(&timestamp,&count) || count) { fprintf(stderr,"retained depth second ZPASS=%u\n",count);return 13; }
        if(strstr(mode,"zcull")) {
            method(NV4097_SET_SURFACE_COLOR_TARGET,0);
            method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,372u<<16);
            method(NV4097_SET_SURFACE_CLIP_VERTICAL,668u<<16);
            method(NV4097_SET_SCISSOR_VERTICAL,64u<<16|600u);
            method(NV4097_SET_VIEWPORT_VERTICAL,64u<<16|600u);
            scalar(0xA24,632.0f);
            method(NV4097_SET_DEPTH_FUNC,0x204);method(NV4097_SET_DEPTH_MASK,0);
            if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 17;
            draw();if(!report(&timestamp,&count) || count!=4096) return 18;
            if(strstr(mode,"reuse")) {
                method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,64u<<16);
                method(NV4097_SET_SURFACE_CLIP_VERTICAL,64u<<16);
                method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
                method(NV4097_SET_VIEWPORT_VERTICAL,64u<<16);scalar(0xA24,32.0f);
                method(NV4097_SET_SURFACE_ZETA_OFFSET,0x980000);method(NV4097_SET_SURFACE_PITCH_Z,256);
                method(NV4097_SET_DEPTH_FUNC,0x201);method(NV4097_SET_STENCIL_TEST_ENABLE,1);
                method(NV4097_SET_STENCIL_FUNC,0x202);method(NV4097_SET_STENCIL_FUNC_REF,0);
                method(NV4097_SET_STENCIL_FUNC_MASK,255);method(NV4097_SET_STENCIL_MASK,0);
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 19;
                draw();if(!report(&timestamp,&count) || count!=(strstr(mode,"bad_result")?0u:4096u)) return strstr(mode,"bad_result")?1:20;
                /* The overlapping region claimed both planes. A new, smaller
                 * claim must not restore the earlier 514-wide coverage. */
                if(s_d3d.zcull_clear_owner & 0x101u) return 33;
                for(u32 i=0;i<2*s_d3d.zcull_clear_heights[0];++i)
                    if(s_d3d.zcull_clear_rows[0][i]) return 34;
                method(NV4097_SET_SURFACE_ZETA_OFFSET,0x100000);method(NV4097_SET_SURFACE_PITCH_Z,6144);
                method(NV4097_SET_DEPTH_FUNC,0x202);method(NV4097_SET_STENCIL_FUNC_REF,second_stencil);
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 21;
                draw();if(!report(&timestamp,&count) || count!=4096) return 22;
                const u32 h=s_d3d.zcull_clear_heights[0];
                for(u32 plane=0;plane<2;++plane) {
                    const u32* rows=s_d3d.zcull_clear_rows[0]+plane*h;
                    if(!zcull_prefix_covered(rows,h,64,64) || zcull_prefix_covered(rows,h,65,64)) return 35;
                }
            }
        }
    }
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 14;
    puts("GPU depth storage: changed clip retains native resource, both planes and old rows; independent clears, real ZPASS and no presentation");
    return 0;
}
