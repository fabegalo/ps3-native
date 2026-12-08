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
    s_d3d.cmd_queue->lpVtbl->ExecuteCommandLists(s_d3d.cmd_queue,1,lists);wait_for_gpu();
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
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0xC00000);
    method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,514u<<16);
    method(NV4097_SET_SURFACE_CLIP_VERTICAL,252u<<16);
    method(NV4097_SET_SCISSOR_HORIZONTAL,514u<<16);
    method(NV4097_SET_SCISSOR_VERTICAL,252u<<16);
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,second<<8|second_stencil);
    method(NV4097_CLEAR_SURFACE,mask);
    if(!report(&timestamp,&count) || count || off_ds_find(0x100000)!=slot ||
       s_d3d.off_ds[slot].res!=storage) return 5;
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
                method(NV4097_SET_SURFACE_ZETA_OFFSET,0x100000);method(NV4097_SET_SURFACE_PITCH_Z,6144);
                method(NV4097_SET_DEPTH_FUNC,0x202);method(NV4097_SET_STENCIL_FUNC_REF,second_stencil);
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 21;
                draw();if(!report(&timestamp,&count) || count!=4096) return 22;
            }
        }
    }
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 14;
    puts("GPU depth storage: changed clip retains native resource, both planes and old rows; independent clears, real ZPASS and no presentation");
    return 0;
}
