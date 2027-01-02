/* Own RSX shader/geometry fixture. Include the production backend to inspect
 * the swap chain's real present count without adding a diagnostic product API. */
#include "../external/ps3recomp/libs/video/rsx_d3d12_backend.c"
#include "rsx_test_programs.h"
#include "rsx_vertex_compact.h"
#include "spu/spu_coherency.h"
#include "rsx_fp_units.h"
#include "rsx_vp_decompiler.h"
#include "cellGcmSys.h"
#include "rsx_context.h"
#include "vm.h"
#include "zcull_scene.h"
#include "zcull_cases.h"

uint8_t* vm_base;
/* This fixture owns real VM commits; inspect their host backing instead of
 * the standalone host adapter's deliberately empty guest-allocation table. */
int ps3_native_guest_range_backed(u32 address, u32 size)
{
    /* As in the product: asking about compressed bytes is already an access. */
    extern void ps3_native_gpu_access(u64, u64);
    ps3_native_gpu_access(address, size);
    u8* base=guest_process_current()?guest_process_base():vm_base;
    if (!base || !size || (u64)address + size > 0x100000000ull) return 0;
    uintptr_t at = (uintptr_t)base + address, end = at + size;
    while (at < end) {
        MEMORY_BASIC_INFORMATION info;
        if (!VirtualQuery((const void*)at, &info, sizeof info) || info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
        const uintptr_t next = (uintptr_t)info.BaseAddress + info.RegionSize;
        if (next <= at) return 0;
        at = next;
    }
    return 1;
}
extern int cellGcm_syscall_bind_context(u32, u32);
extern void cellGcm_register_rsx_host(void);
extern volatile unsigned long g_gcm_drain_tid;
extern int cellGcmVideoNext(u64,u64*);
extern void cellGcmVideoTick(u64);
extern u64 ppu_timebase_now(void);
extern u32 cellGcm_syscall_bringup(u32);
extern void cellGcm_rsx_process_fifo(void);
extern void* cellGcm_fifo_kick_event(void);
static int queued_completions(void)
{
    for(u32 i=0;i<FRAME_COUNT;++i) if(s_d3d.batches[i].releases) return 1;
    return s_d3d.open_releases!=0;
}
/* Queued completions publish once their fence wakes the walker host. Poll
 * like a guest would: wait for the kick, then let the host drain again. */
static void await_queued_completions(void)
{
    const HANDLE kick=(HANDLE)cellGcm_fifo_kick_event();
    for(int n=0;n<50 && queued_completions();++n) {
        WaitForSingleObject(kick,100);cellGcm_rsx_process_fifo();
    }
}
extern void cellGcm_syscall_set_fifo(u32, u32);
extern u32 cellGcmResolveIO(u32);
static rsx_state state;
static u8 scene_vp[32];
static void method(u32 address, u32 value)
{
    if (address >= NV4097_SET_TRANSFORM_PROGRAM && address < NV4097_SET_TRANSFORM_PROGRAM + sizeof scene_vp)
        rsx_test_put_le32(scene_vp + address - NV4097_SET_TRANSFORM_PROGRAM, value);
    if (rsx_process_method(&state, address, value)) {
        fprintf(stderr, "unhandled fixture method 0x%X\n", address); exit(1);
    }
}
static void scalar(u32 address, float value)
{
    u32 bits; memcpy(&bits, &value, 4); method(address, bits);
}
static void word(u32 address, u32 value)
{
    u8* p = (guest_process_current()?guest_process_base():vm_base) + address;
    for (u32 i = 0; i < 4; ++i) p[i] = (u8)(value >> (24 - i * 8));
}
static u32 fixture_local=0xC0000000u;
static void local_word(u32 offset, u32 value) { word(fixture_local + offset, value); }
static u32 fifo_size;
static void fifo_emit(u32 address, u32 value)
{
    if (fifo_size + 8 > 0x70000) exit(2);
    word(0x10000000u + fifo_size, 0x40000u | address);
    word(0x10000004u + fifo_size, value); fifo_size += 8;
}
static u32 guest_word(u32 address)
{
    const u8* p = vm_base + address;
    return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}
static void draw(void)
{
    method(NV4097_SET_BEGIN_END, RSX_PRIMITIVE_QUADS);
    method(NV4097_DRAW_ARRAYS, 3u << 24);
    method(NV4097_SET_BEGIN_END, 0);
}
static int report(u64* timestamp, u32* value)
{
    return s_d3d12_backend.report(s_d3d12_backend.userdata, 0x1800, 1u << 24, timestamp, value);
}
static void probe_emit(u32 address, u32 value)
{
    if (address == 0x17C8 || address == 0x17CC) {
        if (!d3d12_report(NULL, address, value, NULL, NULL)) exit(2);
    } else method(address, value);
}
static int probe_bind(u32 index, u32 offset, u32 start)
{
    const CellGcmZcullInfo region = {offset,64,64,start,2,0,0,1,4,128,255,1};
    return rsx_zcull_set(index, &region, 0x200000) == 0;
}
static int probe_read(const char* name, u32 type, u32 expected)
{
    u64 timestamp = 0xAABBCCDD11223344ull; u32 value = 0xCAFEBABE;
    const int available = d3d12_report(NULL, 0x1800, type << 24 | 0x640, &timestamp, &value);
    if (available) {
        printf("{\"backend\":\"d3d12\",\"case\":\"%s\",\"type\":%u,\"available\":true,"
               "\"timestamp\":\"%016llx\",\"value\":\"%08x\",\"zpass_expected\":%u}\n",
               name, type, (unsigned long long)timestamp, value, expected);
    } else {
        printf("{\"backend\":\"d3d12\",\"case\":\"%s\",\"type\":%u,\"available\":false,"
               "\"timestamp\":null,\"value\":null,\"zpass_expected\":%u}\n", name, type, expected);
    }
    return type == 1 ? available && value == expected :
        !available && timestamp == 0xAABBCCDD11223344ull && value == 0xCAFEBABE;
}
static DWORD WINAPI submit_from_worker(void* unused)
{
    (void)unused;
    return d3d12_submit(NULL) ? 0 : 1;
}
/* An SPU transfer reports each PUT to the GCM layer after it lands. That note
 * must not wait for the RSX context the FIFO walker holds while it executes. */
static DWORD WINAPI spu_put_from_worker(void* unused)
{
    (void)unused;
    extern void (*g_spu_put_hook)(uint32_t, uint32_t);
    if (!g_spu_put_hook) return 2;
    g_spu_put_hook(0x10000000u, 0x80u);   /* mapped IO memory */
    g_spu_put_hook(0xC0000000u, 0x10u);   /* local memory */
    return 0;
}
static int spu_put_unlocked_probe(void)
{
    rsx_context_lock();
    HANDLE worker = CreateThread(NULL, 0, spu_put_from_worker, NULL, 0, NULL);
    const DWORD waited = worker ? WaitForSingleObject(worker, 2000) : WAIT_FAILED;
    rsx_context_unlock();
    DWORD code = 1;
    if (worker) { WaitForSingleObject(worker, INFINITE); GetExitCodeThread(worker, &code); CloseHandle(worker); }
    if (waited != WAIT_OBJECT_0 || code) {
        fprintf(stderr, "SPU PUT note waited for the RSX context (wait=%lu code=%lu)\n", waited, code);
        return 1;
    }
    puts("SPU PUT notes complete while the FIFO walker holds the RSX context");
    return 0;
}
static int texture_pixel_at(u32 offset, u32 x, u32 y, u8 rgba[4])
{
    /* Like a guest observer, finish the batch before reading its pixels. */
    if (s_d3d.draw_count && !s_d3d12_backend.submit(s_d3d12_backend.userdata)) return 0;
    const int rt = off_rt_find(offset);
    if (rt < 0) return 0;
    ID3D12Resource* readback = NULL;
    D3D12_HEAP_PROPERTIES hp = {0}; hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd = {0};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = 256; rd.Height = 1;
    rd.DepthOrArraySize = rd.MipLevels = rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE,
        &rd, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void**)&readback))) return 0;
    wait_for_gpu();
    const u32 fi = s_d3d.frame_index;
    if (FAILED(s_d3d.cmd_allocators[fi]->lpVtbl->Reset(s_d3d.cmd_allocators[fi])) ||
        FAILED(s_d3d.cmd_list->lpVtbl->Reset(s_d3d.cmd_list, s_d3d.cmd_allocators[fi], NULL))) return 0;
    ID3D12Resource* resolved = NULL;
    if (s_d3d.off_rt[rt].samples > 1) {
        D3D12_HEAP_PROPERTIES gpu = {0}; gpu.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC image;
        s_d3d.off_rt[rt].res->lpVtbl->GetDesc(s_d3d.off_rt[rt].res, &image);
        image.Alignment = 0;
        image.SampleDesc.Count = 1; image.SampleDesc.Quality = 0; image.Flags = D3D12_RESOURCE_FLAG_NONE;
        if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &gpu, D3D12_HEAP_FLAG_NONE,
            &image, D3D12_RESOURCE_STATE_RESOLVE_DEST, NULL, &IID_ID3D12Resource, (void**)&resolved))) return 0;
        off_rt_transition(rt, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        s_d3d.cmd_list->lpVtbl->ResolveSubresource(s_d3d.cmd_list, resolved, 0,
            s_d3d.off_rt[rt].res, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
        D3D12_RESOURCE_BARRIER barrier = {0}; barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = resolved; barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RESOLVE_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        s_d3d.cmd_list->lpVtbl->ResourceBarrier(s_d3d.cmd_list, 1, &barrier);
    } else off_rt_transition(rt, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION dst = {0}, src = {0};
    dst.pResource = readback; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint.Format = (DXGI_FORMAT)s_d3d.off_rt[rt].dxgi;
    dst.PlacedFootprint.Footprint.Width = dst.PlacedFootprint.Footprint.Height = 1;
    dst.PlacedFootprint.Footprint.Depth = 1; dst.PlacedFootprint.Footprint.RowPitch = 256;
    src.pResource = resolved ? resolved : s_d3d.off_rt[rt].res; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_BOX box = {x, y, 0, x + 1, y + 1, 1};
    s_d3d.cmd_list->lpVtbl->CopyTextureRegion(s_d3d.cmd_list, &dst, 0, 0, 0, &src, &box);
    for (int i = 0; i < MAX_OFF_RTS; ++i)
        if (s_d3d.off_rt[i].res) off_rt_transition(i, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    if (FAILED(s_d3d.cmd_list->lpVtbl->Close(s_d3d.cmd_list))) return 0;
    ID3D12CommandList* lists[] = {(ID3D12CommandList*)s_d3d.cmd_list};
    queue_execute(lists[0]);
    wait_for_gpu();
    void* mapped = NULL; D3D12_RANGE range = {0, 4};
    if (FAILED(readback->lpVtbl->Map(readback, 0, &range, &mapped)) || !mapped) return 0;
    memcpy(rgba, mapped, 4);
    D3D12_RANGE written = {0, 0}; readback->lpVtbl->Unmap(readback, 0, &written);
    readback->lpVtbl->Release(readback);
    if (resolved) resolved->lpVtbl->Release(resolved);
    return 1;
}
static int texture_pixel(u32 offset, u8 rgba[4]) {
    const int rt = off_rt_find(offset);
    return rt >= 0 && texture_pixel_at(offset, s_d3d.off_rt[rt].w / 2, s_d3d.off_rt[rt].h / 2, rgba);
}
static int depth_pixel(u32 offset,u8 rgba[4]) {
    wait_for_gpu();const u32 fi=s_d3d.frame_index;
    if(FAILED(s_d3d.cmd_allocators[fi]->lpVtbl->Reset(s_d3d.cmd_allocators[fi])) ||
       FAILED(s_d3d.cmd_list->lpVtbl->Reset(s_d3d.cmd_list,s_d3d.cmd_allocators[fi],NULL))) return 0;
    const int z=off_ds_find(offset),rt=off_rt_get(0x1C0000,64,64,8,0);
    if(z<0 || rt<0) return 0;
    ds_convert(z,rt);
    if(FAILED(s_d3d.cmd_list->lpVtbl->Close(s_d3d.cmd_list))) return 0;
    ID3D12CommandList* lists[]={(ID3D12CommandList*)s_d3d.cmd_list};
    queue_execute(lists[0]);wait_for_gpu();
    return texture_pixel(0x1C0000,rgba);
}
static void context_draw_fifo(void) {
    fifo_emit(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);
    fifo_emit(NV4097_DRAW_ARRAYS,3u<<24);fifo_emit(NV4097_SET_BEGIN_END,0);
}
static int context_probe(int wrong_oracle,int partial) {
    const guest_shared_id device=guest_shared_create(VM_RSX_DEVICE_SIZE);
    if(!device || !guest_process_map_shared(device,VM_RSX_DEVICE_BASE,0,VM_RSX_DEVICE_SIZE)) return 13;
    const guest_process_id child=guest_process_create();
    if (!child || !guest_process_bind(child) ||
        !guest_process_map_shared(device,VM_RSX_DEVICE_BASE,0,VM_RSX_DEVICE_SIZE) ||
        !guest_process_map_private(0x10000000,0x100000) ||
        !guest_process_map_private(0xCF900000,0x200000) ||
        !guest_process_map_private(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
        cellGcm_syscall_bringup_at(0x200000,0xCF900000)!=0xCF900000u ||
        !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 1;
    if(!guest_shared_close(device)) return 14;
    cellGcm_syscall_iomap(0x10000000,0,0x100000);
    if (!guest_process_bind(0) || cellGcm_syscall_bringup(0x200000)!=0xC0000000u ||
        vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
        !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 2;
    cellGcm_register_rsx_host();
    if (g_gcm_drain_tid != GetCurrentThreadId()) return 23;
    UINT before=0,after=0;
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 3;
    u64 timestamps[2]={0};int slots[2]={-1,-1};
    for (unsigned pass=0;pass<8;++pass) {
        const unsigned n=pass&1;const guest_process_id owner=n?child:0;
        if (!guest_process_bind(owner)) return 4;
        if(partial && pass<2) {
            rsx_context_lock_gpu();
            const CellGcmZcullInfo region={0x100000,64,64,n*4096,2,0,0,1,4,128,255,1};
            const int result=rsx_zcull_set(n,&region,0x200000);
            rsx_context_unlock_gpu();if(result) return 21;
        }
        fixture_local=n?0xCF900000u:0xC0000000u;
        fifo_size=0;
        if(pass==1) {
            fifo_emit(0x60,0x56616661);fifo_emit(0x64,0x30);fifo_emit(0x6C,1);
        }
        if (pass<2) {
            zcull_probe_scene(fifo_emit,local_word,0);
            fifo_emit(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
            fifo_emit(NV4097_SET_CONTEXT_DMA_COLOR_B,n?0:CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
            fifo_emit(NV4097_SET_ANTI_ALIASING_CONTROL,n?0x00020000:0x00010001);
            fifo_emit(NV4097_SET_COLOR_MASK_MRT,n?0x80:0x20);
            fifo_emit(NV4097_SET_BLEND_ENABLE_MRT,n?2:4);
            for (u32 i=0;i<4;++i) {
                local_word(0x20010+i*32,n?0:0x3F800000);
                local_word(0x20014+i*32,n?0x3F800000:0);
                local_word(0x20018+i*32,0);
            }
            fifo_emit(NV4097_SET_COLOR_CLEAR_VALUE,n?0xFF00FF00:0xFFFF0000);
            fifo_emit(NV4097_SET_ZSTENCIL_CLEAR_VALUE,n?0xFFFFFF6B:0xFFFFFF5A);
            if(partial) {
                fifo_emit(NV4097_CLEAR_SURFACE,0xF0);
                fifo_emit(NV4097_SET_SCISSOR_HORIZONTAL,(n?16u:64u)<<16);
                fifo_emit(NV4097_SET_SCISSOR_VERTICAL,(n?16u:64u)<<16);
                fifo_emit(NV4097_CLEAR_SURFACE,3);
            } else fifo_emit(NV4097_CLEAR_SURFACE,0xF3);
            fifo_emit(0x17CC,n?0:1);
        }
        if (pass==5) fifo_emit(0x17CC,1);
        if (pass>=4) {
            fifo_emit(NV4097_SET_DEPTH_TEST_ENABLE,0);fifo_emit(NV4097_SET_STENCIL_TEST_ENABLE,1);
            const u32 ref=(n?0x6Bu:0x5Au)+(pass>=6);
            fifo_emit(NV4097_SET_STENCIL_MASK,0);
            if (partial) {
                /* End an incrementing packet (passes 4/5) or a repeated
                 * method (6/7) at byte 128, then cross it in the other context. */
                const u32 start=(pass<6?112u:100u)+4*n;
                while (fifo_size<start) {
                    word(0x10000000u+fifo_size,0);
                    fifo_size+=4;
                }
                word(0x10000000u+fifo_size,(3u<<18)|NV4097_SET_STENCIL_FUNC);
                word(0x10000004u+fifo_size,0x202);
                word(0x10000008u+fifo_size,pass<6?ref:0);
                word(0x1000000Cu+fifo_size,0x7F);
                fifo_size+=16;
                if (pass>=6) {
                    word(0x10000000u+fifo_size,0x40000000u|(2u<<18)|NV4097_SET_STENCIL_FUNC_REF);
                    word(0x10000004u+fifo_size,ref-1);
                    word(0x10000008u+fifo_size,ref);
                    fifo_size+=12;
                }
            } else {
                fifo_emit(NV4097_SET_STENCIL_FUNC,0x202);fifo_emit(NV4097_SET_STENCIL_FUNC_MASK,255);
                fifo_emit(NV4097_SET_STENCIL_FUNC_REF,ref);
            }
        }
        fifo_emit(0x17C8,1);context_draw_fifo();
        /* Seed an unused constant once in each process. Subsequent walks
         * alternate owners and must retain the entire original packet. */
        if (pass<2) {
            fifo_emit(NV4097_SET_TRANSFORM_CONSTANT_LOAD,400);
            word(0x10000000u+fifo_size,(4u<<18)|NV4097_SET_TRANSFORM_CONSTANT);
            fifo_size+=4;
            for(u32 lane=0;lane<4;++lane) {
                word(0x10000000u+fifo_size,0x3F800000u+(n<<12)+lane);
                fifo_size+=4;
            }
        }
        cellGcm_syscall_set_fifo(fifo_size,0);
        if (pass==2 || pass==3) {
            u64 previous_stamp=0;u32 previous_samples=UINT32_MAX;
            if(!report(&previous_stamp,&previous_samples) || previous_samples!=(n?0:4096) ||
                previous_stamp<timestamps[n]) return 12;
        }
        cellGcm_rsx_process_fifo();
        if(partial) for(u32 plane=0;plane<2;++plane) {
            const u32 edge=n?16:64;
            if(!s_d3d.zcull_clear_rows[n] || s_d3d.zcull_clear_heights[n]!=64) return 22;
            for(u32 y=0;y<64;++y)
                if(s_d3d.zcull_clear_rows[n][plane*64+y]!=(y<edge?edge:0)) return 22;
            if(s_d3d.zcull_clear_rows[n^1]) for(u32 y=0;y<s_d3d.zcull_clear_heights[n^1];++y)
                if(s_d3d.zcull_clear_rows[n^1][plane*s_d3d.zcull_clear_heights[n^1]+y]) return 22;
        }
        if(!s_d3d.current_rsx_state || s_d3d.current_rsx_state->surface_color_dma[1] !=
            (n?0:CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER)) return 18;
        if (partial && pass>=4 && (s_d3d.current_rsx_state->stencil_func!=0x202 ||
            s_d3d.current_rsx_state->stencil_ref!=(n?0x6Bu:0x5Au)+(pass>=6) ||
            s_d3d.current_rsx_state->stencil_mask!=0x7F)) return 25;
        for(u32 lane=0;lane<4;++lane) {
            u32 bits;
            memcpy(&bits,&s_d3d.current_rsx_state->vertex_constants[400][lane],sizeof bits);
            if(bits!=0x3F800000u+(n<<12)+lane) return 24;
        }
        if(!s_d3d.current_rsx_state->anti_alias_control_known ||
           s_d3d.current_rsx_state->anti_alias_control!=(n?0x00020000u:0x00010001u)) return 19;
        if(!s_d3d.current_rsx_state->color_mask_mrt_known || !s_d3d.current_rsx_state->blend_enable_mrt_known ||
           s_d3d.current_rsx_state->color_mask_mrt!=(n?0x80:0x20) ||
           s_d3d.current_rsx_state->blend_enable_mrt!=(n?2:4)) return 20;
        if(pass==1) {
            if(guest_word(VM_RSX_DEVICE_BASE+0x30)!=1 || !guest_process_bind(0)) return 15;
            word(VM_RSX_DEVICE_BASE+0x30,0);
            const u64 epoch=ppu_timebase_now(),period=79800000ull*1001/60000;u64 edge=0;
            if(cellGcmVideoNext(epoch,&edge) || !cellGcmVideoNext(epoch+period,&edge)) return 16;
            cellGcmVideoTick(edge);
            if(guest_word(VM_RSX_DEVICE_BASE+0x30) || !guest_process_bind(child)) return 17;
        }
        u64 stamp=0;u32 samples=UINT32_MAX;
        if (!report(&stamp,&samples) || samples!=((pass==0 || (pass>=4 && pass<6))?(partial&&n?256:4096):0) ||
            !stamp || stamp<timestamps[n]) return 5;
        timestamps[n]=stamp;u8 pixel[4];
        if (!texture_pixel(0x180000,pixel)) return 6;
        const u8 expected[4]={n || wrong_oracle?0:255,n || wrong_oracle?255:0,0,255};
        if (memcmp(pixel,expected,4)) {
            fprintf(stderr,"context pixel mismatch pass=%u actual=%02X%02X%02X%02X\n",pass,pixel[0],pixel[1],pixel[2],pixel[3]);return 7;
        }
        if(pass<2) slots[n]=off_ds_find(0x100000);
        else if(off_ds_find(0x100000)!=slots[n]) return 8;
    }
    if (slots[0]<0 || slots[1]<0 || slots[0]==slots[1] ||
        FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 9;
    if (!guest_process_bind(0)) return 10;
    rsx_context_lock_gpu();rsx_context_unlock_gpu();
    rsx_d3d12_backend_shutdown();
    if (!guest_process_destroy(child)) return 11;
    vm_shutdown();
    puts("Verified real GPU context colors, preserved separate depth/stencil, ZPASS 4096/0, timestamps and no presentation");
    return 0;
}
static int texture_identity_probe(int wrong_oracle)
{
    if (cellGcm_syscall_bringup(0x200000) != 0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE) ||
        !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE + 0x40, VM_RSX_CONTEXT_BASE + 0x200000)) return 1;
    method(NV4097_SET_DEPTH_TEST_ENABLE, 0); method(NV4097_SET_STENCIL_TEST_ENABLE, 0);
    method(NV4097_SET_BLEND_ENABLE, 0);
    /* Real GPU sources: red guest target, unrelated blue frame-sized target,
     * and a yellow reduced-viewport candidate. They must remain distinct. */
    const u32 offsets[] = {0x180000, 0x1A0000, 0x1C0000};
    const u32 colors[] = {0xFFFF0000, 0xFF0000FF, 0xFFFFFF00};
    for (u32 i = 0; i < 3; ++i) {
        const u32 edge = i == 2 ? 32 : 64;
        method(NV4097_SET_SURFACE_CLIP_HORIZONTAL, edge << 16);
        method(NV4097_SET_SURFACE_CLIP_VERTICAL, edge << 16);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET, offsets[i]);
        method(NV4097_SET_COLOR_CLEAR_VALUE, colors[i]); method(NV4097_CLEAR_SURFACE, 0xF0);
    }
    if (!d3d12_submit(NULL)) return 2;
    u8 pixel[4];
    if (!texture_pixel(offsets[0], pixel)) return 3;
    if (memcmp(pixel, "\xFF\0\0\xFF", 4)) {
        fprintf(stderr, "texture source clear mismatch actual=%02X%02X%02X%02X\n", pixel[0], pixel[1], pixel[2], pixel[3]);
        return 3;
    }
    const int blue = off_rt_find(offsets[1]), yellow = off_rt_find(offsets[2]);
    if (blue < 0 || yellow < 0) return 4;
    ID3D12Resource* saved_screen = s_screen_copy;
    s_screen_copy = s_d3d.off_rt[blue].res;
    s_subvp_n = 1; s_subvp[0].res = s_d3d.off_rt[yellow].res;
    s_subvp[0].w = s_subvp[0].h = 32; s_subvp[0].x = s_subvp[0].y = 0;
    u8 vp[32];
    rsx_test_vp_mov_out(vp, 0, RSX_TEST_VP_SWZ_IDENT, 0, 0);
    rsx_test_vp_mov_out(vp + 16, 3, RSX_TEST_VP_SWZ_IDENT, 7, 1);
    method(NV4097_SET_TRANSFORM_PROGRAM_LOAD, 0);
    for (u32 i = 0; i < sizeof vp; i += 4)
        method(NV4097_SET_TRANSFORM_PROGRAM + i, (u32)vp[i] | (u32)vp[i+1] << 8 | (u32)vp[i+2] << 16 | (u32)vp[i+3] << 24);
    rsx_test_fp_tex_r0_tc0(vm_base + 0xC0030000u, 0);
    method(NV4097_SET_SHADER_PROGRAM, 0x30001);
    for (u32 i = 0; i < 4; ++i) {
        local_word(0x20010 + i*32, 0x3F000000); local_word(0x20014 + i*32, 0x3F000000);
    }
    method(NV4097_SET_SURFACE_CLIP_HORIZONTAL, 64u << 16);
    method(NV4097_SET_SURFACE_CLIP_VERTICAL, 64u << 16);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET, 0x190000);
    method(NV4097_SET_TEXTURE_FORMAT, 1u | (2u << 4) | (0xA5u << 8) | (1u << 16));
    method(NV4097_SET_TEXTURE_CONTROL0, 0x80000000u);
    method(NV4097_SET_TEXTURE_CONTROL1, 0xAAE4);
    method(NV4097_SET_TEXTURE_ADDRESS, 0x00030303);
    method(NV4097_SET_TEXTURE_FILTER, 0x01010000);
    int result = 0;
    for (u32 i = 0; i < 2; ++i) {
        const u32 edge = i ? 32 : 64;
        method(NV4097_SET_TEXTURE_OFFSET, i ? 0x1B0000 : offsets[0]);
        method(NV4097_SET_TEXTURE_IMAGE_RECT, edge << 16 | edge);
        method(NV4097_SET_TEXTURE_CONTROL3, edge * 4);
        draw(); if (!d3d12_submit(NULL) || !texture_pixel(0x190000, pixel)) { result = 5; break; }
        const u8 expected[4] = {i ? 0 : wrong_oracle ? 0 : 255, 0, wrong_oracle && !i ? 255 : 0, i ? 0 : 255};
        if (memcmp(pixel, expected, 4)) {
            fprintf(stderr, "texture identity mismatch stage=%u actual=%02X%02X%02X%02X expected=%02X%02X%02X%02X\n",
                i, pixel[0], pixel[1], pixel[2], pixel[3], expected[0], expected[1], expected[2], expected[3]);
            result = 7; break;
        }
    }
    s_screen_copy = saved_screen; s_subvp[0].res = NULL; s_subvp_n = 0;
    if (!result) puts("Verified real GPU guest target identity and zero-byte texture upload against unrelated frame/viewport resources");
    return result;
}
static int depth_copy_probe(int wrong_oracle)
{
    static const u32 depths[] = {0, 1, 0x123456, 0x7FFFFF, 0x800000, 0xABCDEF, 0xFFFFFE, 0xFFFFFF};
    const u32 fi = s_d3d.frame_index;
    UINT before = 0, after = 0;
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &before))) return 1;
    ID3D12Resource* readback = NULL;
    D3D12_HEAP_PROPERTIES hp = {0}; hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd = {0};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = 64 * 256; rd.Height = 1;
    rd.DepthOrArraySize = rd.MipLevels = rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE,
            &rd, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void**)&readback))) return 2;
    for (u32 n = 0; n < sizeof depths / sizeof depths[0]; ++n) {
        wait_for_gpu();
        if (FAILED(s_d3d.cmd_allocators[fi]->lpVtbl->Reset(s_d3d.cmd_allocators[fi])) ||
            FAILED(s_d3d.cmd_list->lpVtbl->Reset(s_d3d.cmd_list, s_d3d.cmd_allocators[fi], NULL))) return 3;
        const int z = off_ds_get(0x100000, 64, 64, 1, 256), rt = off_rt_get(0x180000, 64, 64, 8,0);
        if (z < 0 || rt < 0 || !dsconv_init()) return 4;
        const u8 stencil = (u8)(n * 37);
        off_ds_transition(z, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        s_d3d.cmd_list->lpVtbl->ClearDepthStencilView(s_d3d.cmd_list, off_ds_dsv(z),
            D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, (float)depths[n] / 16777215.0f, stencil, 0, NULL);
        s_d3d.off_ds[z].gen++;
        ds_convert(z, rt);
        off_rt_transition(rt, D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION dst = {0}, src = {0};
        dst.pResource = readback; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        dst.PlacedFootprint.Footprint.Width = dst.PlacedFootprint.Footprint.Height = 64;
        dst.PlacedFootprint.Footprint.Depth = 1; dst.PlacedFootprint.Footprint.RowPitch = 256;
        src.pResource = s_d3d.off_rt[rt].res; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        s_d3d.cmd_list->lpVtbl->CopyTextureRegion(s_d3d.cmd_list, &dst, 0, 0, 0, &src, NULL);
        if (FAILED(s_d3d.cmd_list->lpVtbl->Close(s_d3d.cmd_list))) return 5;
        ID3D12CommandList* list[] = {(ID3D12CommandList*)s_d3d.cmd_list};
        queue_execute(list[0]);
        wait_for_gpu();
        void* mapped = NULL; D3D12_RANGE range = {0, 64 * 256};
        if (FAILED(readback->lpVtbl->Map(readback, 0, &range, &mapped)) || !mapped) return 6;
        const u8 expected[] = {(u8)(depths[n] >> 8), (u8)depths[n], (u8)(stencil ^ wrong_oracle), (u8)(depths[n] >> 16)};
        int correct = 1;
        for (u32 pixel = 0; pixel < 64 * 64; ++pixel) {
            const u8* actual = (const u8*)mapped + pixel * 4;
            if (memcmp(actual, expected, 4)) {
                fprintf(stderr, "depth copy mismatch depth=%06X stencil=%02X pixel=%u actual=%02X%02X%02X%02X\n",
                    depths[n], stencil, pixel, actual[0], actual[1], actual[2], actual[3]);
                correct = 0; break;
            }
        }
        D3D12_RANGE written = {0, 0}; readback->lpVtbl->Unmap(readback, 0, &written);
        if (!correct) { readback->lpVtbl->Release(readback); return 7; }
    }
    readback->lpVtbl->Release(readback);
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &after)) || before != after) return 8;
    puts("Verified real GPU D24S8-to-RGBA bytes for eight depth/stencil patterns, completed fences and no present; no compressed-memory claim");
    return 0;
}
/* Read the host samples independently. Uniform clears have no guest
 * sample-order dependency; this is not an NV47 raster-position oracle. */
static int native_sample_snapshot(int index,int depth,u8* pixels)
{
    if(index<0 || index>=(depth?MAX_OFF_DS:MAX_OFF_RTS)) return 0;
    const u32 samples=depth?s_d3d.off_ds[index].samples:s_d3d.off_rt[index].samples;
    if(samples!=2 && samples!=4) return 0;
    const u32 height=64*(samples/2);
    wait_for_gpu();const u32 fi=s_d3d.frame_index;
    if(FAILED(s_d3d.cmd_allocators[fi]->lpVtbl->Reset(s_d3d.cmd_allocators[fi])) ||
       FAILED(s_d3d.cmd_list->lpVtbl->Reset(s_d3d.cmd_list,s_d3d.cmd_allocators[fi],NULL))) return 0;
    const int rt=off_rt_get(0x1C0000,128,height,8,0);
    if(rt<0 || native_sample_export(index,rt,3) || native_sample_export(-1,rt,depth) ||
       native_sample_export(index,index,0) || !native_sample_export(index,rt,depth)) return 0;
    ID3D12GraphicsCommandList* cl=s_d3d.cmd_list;
    off_rt_transition(rt,D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12Resource* readback=NULL;D3D12_HEAP_PROPERTIES hp={0};hp.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd={0};rd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;rd.Width=height*512;
    rd.Height=rd.DepthOrArraySize=rd.MipLevels=rd.SampleDesc.Count=1;rd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if(FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device,&hp,0,&rd,D3D12_RESOURCE_STATE_COPY_DEST,NULL,&IID_ID3D12Resource,(void**)&readback))) return 0;
    D3D12_TEXTURE_COPY_LOCATION dst={0},src={0};dst.pResource=readback;dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint=(D3D12_SUBRESOURCE_FOOTPRINT){DXGI_FORMAT_R8G8B8A8_UNORM,128,height,1,512};
    src.pResource=s_d3d.off_rt[rt].res;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    cl->lpVtbl->CopyTextureRegion(cl,&dst,0,0,0,&src,NULL);if(FAILED(cl->lpVtbl->Close(cl))) return 0;
    ID3D12CommandList* list[]={(ID3D12CommandList*)cl};queue_execute(list[0]);wait_for_gpu();
    void* data=NULL;D3D12_RANGE range={0,height*512};
    if(FAILED(readback->lpVtbl->Map(readback,0,&range,&data)) || !data) return 0;
    memcpy(pixels,data,height*512);D3D12_RANGE written={0,0};readback->lpVtbl->Unmap(readback,0,&written);readback->lpVtbl->Release(readback);
    return 1;
}
static void square_clear(u32 x,u32 y,u32 edge,u32 rgba,u32 zs)
{
    method(NV4097_SET_SCISSOR_HORIZONTAL,(edge<<16)|x);
    method(NV4097_SET_SCISSOR_VERTICAL,(edge<<16)|y);
    method(NV4097_SET_COLOR_CLEAR_VALUE,rgba);method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,zs);
    method(NV4097_CLEAR_SURFACE,0xF3);
}
static int square_roundtrip(void)
{
    static const u32 colours[]={0xDE123456,0x784A9A5B,0x0055AACC,0xF09F0011,0xFF332211,0x453321EF,0xCC335577};
    static const u32 depths[]={0x00000000,0x123456A5,0x7FFFFF5A,0xFFFFFFFF,0x812345C3,0x09135829,0xCCDEABFE};
    u8 pixels[128*128*4];
    int first_z=-1,first_rt=-1;
    UINT before=0,after=0;s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before);
    if(!d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 40;
    for(int pass=0;pass<2;++pass) {
        method(NV4097_SET_SURFACE_FORMAT,0x148);
        method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,128u<<16);method(NV4097_SET_SURFACE_CLIP_VERTICAL,128u<<16);
        if(!pass) {
            square_clear(0,0,128,colours[4],depths[4]);
            for(u32 i=0;i<4;++i) square_clear(i&1,i>>1,1,colours[i],depths[i]);
        } else square_clear(127,127,1,colours[6],depths[6]);
        /* The second pass has a 4x surface and no unencoded draws. */
        if(pass && !batches_in_flight()) return 54;
        /* Leave the single-sample writes pending on the same queue. */
        queue_draws();
        const u32 producer=previous_slot();
        const u64 producer_fence=s_d3d.batches[producer].fence;
        if (!producer_fence) return 41;
        const int one_z=off_ds_find(0x100000),one_rt=off_rt_find(0x180000);
        if(one_z<0 || one_rt<0 || s_d3d.off_ds[one_z].samples!=1 || s_d3d.off_rt[one_rt].samples!=1) return 42;
        if(pass && (first_z!=one_z || first_rt!=one_rt)) return 43;
        first_z=one_z;first_rt=one_rt;
        method(NV4097_SET_SURFACE_FORMAT,0x4148);
        method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,64u<<16);method(NV4097_SET_SURFACE_CLIP_VERTICAL,64u<<16);
        const double start=perf_now();
        square_clear(1+pass,1,1,colours[5],depths[5]);
        if(s_d3d.batches[producer].fence!=producer_fence ||
           s_d3d.batches[previous_slot()].fence<=producer_fence) return 55;
        printf("1x to 4x RGBA8+D24S8 (128x128, %s) %.3f ms\n",pass?"warm":"first",(perf_now()-start)*1e3);
        if(!d3d12_submit(NULL)) return 44;
        const int four_z=off_ds_find(0x100000);
        if(four_z<0) return 48;
        /* Preserve four distinct Z24S8 words across both directions
         * and ensure repeated draws reuse the two physical allocations. */
        ID3D12Resource* standard=s_d3d.off_ds[four_z].res;
        ID3D12Resource* central=NULL;
        const u64 baseline=s_d3d.depth_pattern_changes;
        method(NV4097_SET_SURFACE_COLOR_TARGET,0);
        method(NV4097_SET_DEPTH_TEST_ENABLE,1);
        method(NV4097_SET_DEPTH_FUNC,0x200);
        method(NV4097_SET_DEPTH_MASK,1);
        method(NV4097_SET_STENCIL_TEST_ENABLE,1);
        method(NV4097_SET_STENCIL_FUNC,0x207);
        method(NV4097_SET_STENCIL_MASK,0);
        for(u32 phase=0;phase<6;++phase) {
            const int center=phase<2 || phase==4;
            const u32 changes[]={1,1,2,2,3,4};
            method(NV4097_SET_ANTI_ALIASING_CONTROL,0xFFFF0000u|!center);
            draw();
            if(!d3d12_submit(NULL) || off_ds_find(0x100000)!=four_z ||
               s_d3d.depth_pattern_changes!=baseline+changes[phase]) return 51;
            if(!phase) central=s_d3d.off_ds[four_z].res;
            if(central==standard || s_d3d.off_ds[four_z].res!=(center?central:standard) ||
               !native_sample_snapshot(four_z,1,pixels)) return 52;
            for(u32 sample=0;sample<4;++sample) {
                const u32 value=depths[sample];
                const u8 expected[]={(u8)(value>>16),(u8)(value>>8),(u8)value,(u8)(value>>24)};
                const u8* got=pixels+4*((sample>>1)*128+(sample&1));
                if(memcmp(got,expected,4)) {
                    fprintf(stderr,"pattern phase %u sample %u got %02x%02x%02x%02x expected %08x\n",
                        phase,sample,got[3],got[0],got[1],got[2],value);
                    return 53;
                }
            }
        }
        method(NV4097_SET_SURFACE_COLOR_TARGET,1);
        method(NV4097_SET_STENCIL_TEST_ENABLE,0);
        OffDS* src=&s_d3d.off_ds[one_z];
        const u32 stencil=src->valid_stride*src->allocation_h;
        const u32 prefix_w=src->valid_w[1];
        src->valid_bits[stencil]&=~1u;src->valid_w[1]=0; /* a hole is outside the known prefix */
        if(native_sample_pass(one_z,four_z,SAMPLE_EXPAND_ZS)) return 49;
        src->valid_bits[stencil]|=1u;src->valid_w[1]=prefix_w;
        if(native_sample_pass(one_z,four_z,SAMPLE_COLLAPSE_ZS)) return 50;
        for(int plane=0;plane<2;++plane) {
            const int slot=plane?off_ds_find(0x100000):off_rt_find(0x180000);
            if(slot<0 || (plane?s_d3d.off_ds[slot].samples:s_d3d.off_rt[slot].samples)!=4 ||
               !native_sample_snapshot(slot,plane,pixels)) return 45;
            for(u32 y=0;y<128;++y) for(u32 x=0;x<128;++x) {
                const u32 index=x<2 && y<2?x+2*y:y/2==1 && (x/2==1 || (pass && x/2==2))?5:
                                pass && x==127 && y==127?6:4;
                const u32 value=plane?depths[index]:colours[index];
                const u8 expected[]={(u8)(value>>16),(u8)(value>>8),(u8)value,(u8)(value>>24)};
                const u8* got=pixels+4*(128*y+x);
                if(memcmp(got,expected,4)) {
                    fprintf(stderr,"roundtrip pass=%d plane=%d at=%u,%u expected=%08X actual=%02X%02X%02X%02X\n",
                        pass,plane,x,y,value,got[3],got[0],got[1],got[2]);return 46;
                }
            }
        }
    }
    u64 stamp=0;u32 count=1;
    s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after);
    if(before!=after || !report(&stamp,&count) || !stamp || count) return 47;
    puts("GPU layout 1x -> 4x -> 1x -> 4x: exact RGBA8/D24S8, partial writes retained, zero ZPASS and presents");
    return 0;
}
static int msaa_clear_probe(int wrong)
{
    extern int cellGcm_syscall_tile(u32,u32,u32,u32,u32,u32,u32,u32,int);
    CellGcmZcullInfo region={0x100000,64,64,0,2,3,0,1,5,128,255,1};
    if(cellGcm_syscall_tile(2,0,0x80000,0x10000,512,7,16,0,1) ||
       cellGcm_syscall_tile(3,0,0x100000,0x10000,512,11,16,0,1) ||
       cellGcm_syscall_tile(4,0,0x110000,0x10000,512,11,16,0,1) || rsx_zcull_set(0,&region,0x200000)) return 1;
    region.offset=0x110000;region.cullStart=0x1000;if(rsx_zcull_set(1,&region,0x200000)) return 2;
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x80000);
    method(NV4097_SET_SURFACE_FORMAT,0x3148);method(NV4097_SET_SURFACE_PITCH_A,512);method(NV4097_SET_SURFACE_PITCH_Z,512);
    method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF123456);method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF5A);
    UINT before=0,after=0;if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 3;
    const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
    method(NV4097_CLEAR_SURFACE,0xF3);if(!d3d12_submit(NULL)) return 4;
    const int first=off_ds_find(0x100000);if(first<0 || s_d3d.off_ds[first].samples!=2 ||
       off_ds_get(0x100000,64,64,1,512)!=-1 || off_ds_get(0x100000,128,64,2,512)!=-1) return 5;
    if(wrong==2) { ds_convert(first,off_rt_find(0x80000)); return 12; }
    static u8 pixels[64*128*4];
    for(u32 stage=0;stage<5;++stage) {
        if(stage==1) {
            method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0x123456B8);method(NV4097_CLEAR_SURFACE,0xF1);
            method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xABCDEF6B);method(NV4097_CLEAR_SURFACE,2);
        }
        if(stage==2) {
            method(NV4097_SET_SCISSOR_HORIZONTAL,16u<<16|16);method(NV4097_SET_SCISSOR_VERTICAL,16u<<16|16);
            method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xABCDEF01);method(NV4097_CLEAR_SURFACE,0xF1);
        }
        if(stage==3) {
            method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
            method(NV4097_SET_SURFACE_ZETA_OFFSET,0x110000);method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0x000000DC);
            method(NV4097_CLEAR_SURFACE,1);if(!d3d12_submit(NULL)) return 6;
            const int other=off_ds_find(0x110000);if(other<0 || s_d3d.off_ds[other].valid_w[1]) return 7;
            method(NV4097_CLEAR_SURFACE,2);
        }
        if(stage==4) method(NV4097_SET_SURFACE_ZETA_OFFSET,0x100000);
        if(!d3d12_submit(NULL) || !native_sample_snapshot(stage==3?off_ds_find(0x110000):first,1,pixels)) return 8;
        for(u32 y=0;y<64;++y) for(u32 x=0;x<128;++x) {
            const int inside=x/2>=16 && x/2<32 && y>=16 && y<32;
            const u32 depth=stage==0?0xFFFFFF:stage==3?0:stage>=2&&inside?0xABCDEF:0x123456;
            const u8 stencil=stage==0?0x5A:stage==3?0xDC:0x6B;
            const u8 expected[]={(u8)(depth>>8),(u8)depth,(u8)(stencil^wrong),(u8)(depth>>16)};
            if(memcmp(pixels+(y*128+x)*4,expected,4)) {
                fprintf(stderr,"two-sample clear mismatch stage=%u pixel=%u,%u sample=%u\n",stage,x/2,y,x&1);return wrong?64:9;
            }
        }
        u8 rgba[4];const u8 expected[]={0x12,0x34,0x56,0xFF};
        if(!texture_pixel(0x80000,rgba) || memcmp(rgba,expected,4)) return 10;
    }
    if(s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<=fence ||
       FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 11;
    puts("GPU: both samples preserve colour/depth/stencil, F1 mask, scissor, pending clear order and surface switches; no raster-position or physical-encoding claim");
    return 0;
}
/* Native D3D12 coverage contract, not an RSX sample-position calibration.
 * A full-pixel quad makes the sample positions irrelevant to the oracle. */
static int native_msaa_probe(int wrong,u32 sample_count)
{
    if(sample_count==4) {
        const DXGI_FORMAT formats[]={DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_D24_UNORM_S8_UINT};
        for(u32 i=0;i<2;++i) {
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels={formats[i],4,D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE,0};
            if(FAILED(s_d3d.device->lpVtbl->CheckFeatureSupport(s_d3d.device,D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS,&levels,sizeof levels)) || !levels.NumQualityLevels) return 23;
        }
        D3D12_FEATURE_DATA_D3D12_OPTIONS2 options={0};
        if(FAILED(s_d3d.device->lpVtbl->CheckFeatureSupport(s_d3d.device,D3D12_FEATURE_D3D12_OPTIONS2,&options,sizeof options))) return 24;
        printf("Native four-sample GPU: RGBA8/D24S8 supported, programmable sample positions tier=%u; RSX layout unverified\n",options.ProgrammableSamplePositionsTier);
    }
    method(NV4097_SET_STENCIL_TEST_ENABLE,1);method(NV4097_SET_STENCIL_FUNC,0x207);
    method(NV4097_SET_STENCIL_FUNC_MASK,255);method(NV4097_SET_STENCIL_MASK,255);
    method(NV4097_SET_STENCIL_OP_ZPASS,0x1E01);method(NV4097_SET_STENCIL_FUNC_REF,0xA6);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF5A);method(NV4097_CLEAR_SURFACE,0xF3);
    draw();if(s_d3d.draw_count!=2) return 2;
    const D3D12DrawRecord seed=s_d3d.draws[1];const u32 parity=s_d3d.vp_parity;
    if(!d3d12_submit(NULL)) return 3;
    u32 dim[16][3];const u32 unnorm=dr_unnorm_units(&seed,dim);
    ID3D12PipelineState* one=vp_get_fp_pso(&seed,seed.vs_idx,seed.fp_addr,seed.blend_key,1,
        DXGI_FORMAT_R8G8B8A8_UNORM,seed.fp_ctrl,seed.cmask,seed.cull,dr_cube_mask(&seed),unnorm,dim,seed.zs_key,1,UINT_MAX);
    const int entries=s_d3d.vp_fp_n;
    if(!one || vp_get_fp_pso(&seed,seed.vs_idx,seed.fp_addr,seed.blend_key,1,DXGI_FORMAT_R8G8B8A8_UNORM,
        seed.fp_ctrl,seed.cmask,seed.cull,0,unnorm,dim,seed.zs_key,3,UINT_MAX) || entries!=s_d3d.vp_fp_n) return 4;
    UINT before=0,after=0;if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 5;
    ID3D12PipelineState* pipelines[16]={0};const u32 two_masks[]={3,1,2,0,3},four_masks[]={15,1,2,4,8,0,5,10,15};
    const u32* masks=sample_count==4?four_masks:two_masks;
    static u8 depth_pixels[128*128*4];
    for(u32 stage=0;stage<(sample_count==4?9u:5u);++stage) {
        const u32 mask=masks[stage];s_d3d.vp_parity=parity;
        ID3D12PipelineState* two=vp_get_fp_pso(&seed,seed.vs_idx,seed.fp_addr,seed.blend_key,1,
            DXGI_FORMAT_R8G8B8A8_UNORM,seed.fp_ctrl,seed.cmask,seed.cull,dr_cube_mask(&seed),unnorm,dim,seed.zs_key,sample_count,mask);
        if(!two || two==one || (pipelines[mask] && pipelines[mask]!=two)) return 6;
        for(u32 m=0;m<(1u<<sample_count);++m) if(m!=mask && pipelines[m]==two) return 7;
        pipelines[mask]=two;
        if(!d3d12_report(NULL,0x17C8,1,NULL,NULL) || !d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 8;
        D3D12DrawRecord clear={0};clear.is_vp=clear.is_clear=1;clear.tex_slot=-1;
        clear.zcull_region=clear.compressed_tile=-1;clear.rt_off=0x190000;clear.zeta_off=0x110000;
        clear.rt_w=clear.rt_h=64;clear.rt_fmt=sample_count==4?0x4148:0x3148;clear.samples=sample_count;clear.sample_mask=UINT_MAX;clear.zeta_pitch=512;
        clear.clear_mask=0xF3;clear.cc[3]=1;clear.clear_z=1;clear.clear_s=0x5A;
        clear.clear_has_rect=1;clear.clear_rect=(D3D12_RECT){0,0,64,64};
        s_d3d.draws[0]=clear;s_d3d.draws[1]=seed;s_d3d.draw_count=2;
        D3D12DrawRecord* dr=&s_d3d.draws[1];dr->rt_off=clear.rt_off;dr->zeta_off=clear.zeta_off;
        dr->rt_fmt=clear.rt_fmt;dr->samples=sample_count;dr->sample_mask=mask;dr->zeta_pitch=clear.zeta_pitch;
        u64 timestamp=0;u32 count=UINT_MAX;
        u32 covered=0;for(u32 i=0;i<sample_count;++i) covered+=(mask>>i)&1u;
        const u32 expected_count=covered*4096;
        if(!report(&timestamp,&count) || !timestamp) return 9;
        if(count!=(expected_count^(wrong==1?1u:0u))) {
            fprintf(stderr,"native MSAA coverage mask=%u count=%u expected=%u\n",mask,count,expected_count);return wrong==1?96:10;
        }
        u8 rgba[4];
        const int read=texture_pixel(0x190000,rgba);
        /* The test-only native UNORM resolve may round half intensity either
         * way; coverage and the independent sample depths remain exact. */
        const u32 low=255*covered/sample_count,high=(255*covered+sample_count-1)/sample_count;
        const int colour_ok=read && rgba[3]==255 && rgba[0]>=low && rgba[0]<=high &&
            rgba[1]>=low && rgba[1]<=high && rgba[2]>=low && rgba[2]<=high;
        if(!colour_ok) {
            fprintf(stderr,"native MSAA colour mask=%u read=%d actual=%02X%02X%02X%02X expected RGB=%u..%u alpha=255\n",
                mask,read,rgba[0],rgba[1],rgba[2],rgba[3],low,high);return 11;
        }
        if(!native_sample_snapshot(off_rt_find(0x190000),0,depth_pixels)) return 15;
        for(u32 y=0;y<64*(sample_count/2);++y) for(u32 x=0;x<128;++x) {
            const u32 ordinal=(x&1)+(sample_count==4?(y&1)*2:0);
            const u8 sample=(mask&(1u<<(ordinal^(wrong==2))))?255:0;
            const u8 expected[]={sample,sample,sample,255};
            if(memcmp(depth_pixels+(y*128+x)*4,expected,4)) return wrong==2?97:16;
        }
        if(!native_sample_snapshot(off_ds_find(0x110000),1,depth_pixels)) return 12;
        for(u32 y=0;y<64*(sample_count/2);++y) for(u32 x=0;x<128;++x) {
            const u32 ordinal=(x&1)+(sample_count==4?(y&1)*2:0);
            const u32 expected_depth=(mask&(1u<<ordinal))?0x800000u:0xFFFFFFu;
            const u8 expected[]={(u8)(expected_depth>>8),(u8)expected_depth,(mask&(1u<<ordinal))?0xA6:0x5A,(u8)(expected_depth>>16)};
            if(memcmp(depth_pixels+(y*128+x)*4,expected,4)) {
                fprintf(stderr,"native MSAA depth mask=%u pixel=%u,%u sample=%u\n",mask,x/2,y,x&1);return 13;
            }
        }
    }
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 14;
    printf("GPU native %u-sample pipelines: distinct/reused cache entries, per-sample masks, actual coverage counts, colour, independent depth/stencil, fences and no present; RSX mapping not certified\n",sample_count);
    return 0;
}
/* Test individual lines and an eight-row block followed by four rows
 * across a 64-row band, with a reservation inside the block. Check every
 * byte against scalar address translation, including the untouched area. */
static int tiled_line_probe(const rsx_tile* tile,u32 ea,int block)
{
    static spu_context spu;
    static u8 expected[0x10000];
    u8 source[12*512];
    OffRT rt={0};
    rt.main_tile=*tile;rt.main_pitch=tile->pitch;rt.w=block?64:80;rt.h=block?12:8;
    const u32 delta=block?56*tile->pitch+256:60*tile->pitch+64;
    rt.off=MAIN_RT_KEY|(tile->offset+delta);rt.main_ea=ea+delta;
    for(u32 y=0;y<rt.h;++y) for(u32 x=0;x<512;++x) source[y*512+x]=(u8)(y*37+x*11+(x>>8));
    memset(vm_base+ea,0xA5,sizeof expected);memset(expected,0xA5,sizeof expected);
    --rt.h;if(main_rt_publish_lines(&rt,source,512)) return 0;
    ++rt.h;--rt.w;if(main_rt_publish_lines(&rt,source,512)) return 0;
    ++rt.w;
    if(memcmp(vm_base+ea,expected,sizeof expected)) return 0;
    for(u32 y=0;y<rt.h;++y) for(u32 x=0;x<rt.w*4;++x) {
        const u32 at=rsx_tile_address(tile,tile->offset+delta+y*tile->pitch+x);
        if(at-tile->offset>=sizeof expected) return 0;
        expected[at-tile->offset]=source[y*512+((x&~3u)|((x+3)&3u))];
    }
    const u32 reserved=tile->offset+delta+(block?4*tile->pitch+224:0);
    const u32 line=ea+(rsx_tile_address(tile,reserved)-tile->offset);
    spu_context_init(&spu,0);
    spu_lockline_lock();spu_coh_reserve(&spu,line);spu.resv_ea=line;spu.resv_valid=1;spu_lockline_unlock();
    const int ok=main_rt_publish_lines(&rt,source,512);
    spu_coh_unregister(&spu);
    /* Upload must invert the guest permutation without touching the row
     * padding or the four rows left to the generic importer. */
    u8 upload[sizeof source];memset(upload,0xDA,sizeof upload);
    const u32 rows=main_rt_blocks(&rt,upload,NULL,512);
    if(rows!=(block?8u:0u)) return 0;
    for(u32 i=0;i<sizeof upload;++i)
        if(upload[i]!=(i/512<rows && i%512<rt.w*4?source[i]:0xDA)) return 0;
    return ok && !memcmp(vm_base+ea,expected,sizeof expected) &&
           !spu.resv_valid && (spu.event_status&SPU_EVENT_LR);
}

/* A 2D transfer into a tiled main surface: whole blocks followed by four rows,
 * then a destination that starts inside a 64-byte column. Every 32-byte run of
 * the source has its own colour, and every byte of the tile is checked. */
static int color_download_tiled(void)
{
    extern int cellGcm_syscall_tile(u32,u32,u32,u32,u32,u32,u32,u32,int);
    static u8 expected[0x10000];
    const u32 source=0x100000;
    if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
       !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000) ||
       cellGcm_syscall_tile(2,0,source,0x10000,512,7,16,0,1)) return 180;
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,source);method(NV4097_SET_SURFACE_FORMAT,0x108);
    method(NV4097_SET_SURFACE_PITCH_A,512);
    for(u32 y=0;y<64;++y) for(u32 x=0;x<8;++x) {
        method(NV4097_SET_SCISSOR_HORIZONTAL,8u<<16|x*8u);method(NV4097_SET_SCISSOR_VERTICAL,1u<<16|y);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0x40302010u+(y<<16|x<<8|(y^x)));method(NV4097_CLEAR_SURFACE,0xF0);
    }
    for(u8 bank=0;bank<4;++bank) {
        const rsx_tile tile={0x80000,sizeof expected,512,bank};
        const u32 ea=cellGcmResolveIO(tile.offset);
        if(cellGcmSetTile(12,1,tile.offset,tile.size,tile.pitch,0,0,tile.bank)) return 181;
        static const struct { u32 delta,w,h; } part[]={{8*512+256,64,60},{72*512+4,30,16}};
        memset(vm_base+ea-16,0xA5,sizeof expected+32);memset(expected,0xA5,sizeof expected);
        for(u32 p=0;p<sizeof part/sizeof part[0];++p) {
            const u32 to=tile.offset+part[p].delta;
            if(!s_d3d12_backend.copy_color_to_main(NULL,source,512,to,tile.pitch,part[p].w,part[p].h)) return 182;
            for(u32 y=0;y<part[p].h;++y) for(u32 x=0;x<part[p].w;++x) {
                const u32 color=0x40302010u+(y<<16|x/8<<8|(y^x/8));
                const u32 at=rsx_tile_address(&tile,to+y*tile.pitch+x*4)-tile.offset;
                if(at>sizeof expected-4) return 183;
                for(u32 i=0;i<4;++i) expected[at+i]=(u8)(color>>(24-8*i));
            }
            for(u32 i=0;i<sizeof expected;++i) if(vm_base[ea+i]!=expected[i]) {
                fprintf(stderr,"tiled transfer %u bank %u byte %X actual=%02X expected=%02X\n",p,bank,i,vm_base[ea+i],expected[i]);
                return 184;
            }
        }
        for(u32 i=0;i<16;++i) if(vm_base[ea-16+i]!=0xA5 || vm_base[ea+sizeof expected+i]!=0xA5) return 185;
    }
    rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
}

static int tiled_main_probe(const char* mode)
{
    if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
       !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 31;
    const rsx_tile tile={0x80000,0x10000,512,0};const u32 ea=0x10080000;
    /* Fixed address vectors from the pinned MIT tiler's envytools reference. */
    const rsx_tile reference={0x10000,0x40000,512,3};
    if(rsx_tile_address(&reference,0x4EC1B)!=0x4B2DB ||
       rsx_tile_address(&reference,0x3838C)!=0x3862C) return 32;
    /* At pitch 1280 each 64-row band needs five 16 KiB blocks. A
     * 64 KiB tile holds four, even though all five fit on a linear row. */
    for(u8 bank=0;bank<4;++bank) {
        rsx_tile live;
        if(cellGcmSetTile(12,1,tile.offset,tile.size,1280,0,0,bank) ||
           main_surface_tile(tile.offset,256,1,1280,&live)!=1 ||
           main_surface_tile(tile.offset,257,1,1280,&live)!=-1 ||
           cellGcmSetTile(12,1,tile.offset,tile.size,1024,0,0,bank) ||
           main_surface_tile(tile.offset,256,64,1024,&live)!=1 ||
           main_surface_tile(tile.offset+64,256,64,1024,&live)!=-1 ||
           cellGcmSetTile(13,1,tile.offset,tile.size,1024,0,0,bank) ||
           main_surface_tile(tile.offset,256,64,1024,&live)!=-1 ||
           cellGcmUnbindTile(13)) return 32;
    }
    for(u8 bank=0;bank<4;++bank) {
        rsx_tile probe=tile;probe.bank=bank;
        if(!tiled_line_probe(&probe,ea,0) || !tiled_line_probe(&probe,ea,1)) return 45;
    }
    memset(vm_base+ea-16,0xA5,tile.size+32);
    if(cellGcmSetTile(12,1,tile.offset,tile.size,tile.pitch,0,0,tile.bank)) return 33;
    method(NV4097_SET_SURFACE_COLOR_TARGET,1);method(NV4097_CLEAR_SURFACE,0xF0);
    method(NV4097_SET_SURFACE_COLOR_BOFFSET,tile.offset);
    method(NV4097_SET_CONTEXT_DMA_COLOR_B,CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
    method(NV4097_SET_SURFACE_PITCH_B,tile.pitch);
    method(NV4097_SET_SURFACE_COLOR_TARGET,0x13);method(NV4097_SET_COLOR_MASK_MRT,0xF0);
    const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
    UINT before=0,after=0;if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 34;
    draw();u64 stamp=0;u32 count=0;
    if(!report(&stamp,&count) || count!=4096 || s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<=fence) return 35;
    const int wrong=!strcmp(mode,"mrt_tiled_wrong_oracle");
    u8* expected=malloc(tile.size);if(!expected) return 36;memset(expected,0xA5,tile.size);
    for(u32 y=0;y<64;++y) for(u32 x=0;x<64;++x) {
        const u32 at=rsx_tile_address(&tile,tile.offset+y*tile.pitch+x*4)-tile.offset;
        if(guest_word(ea+at)!=(0xFF0000FFu^(wrong?1u:0u))) return wrong?1:37;
        expected[at]=255;expected[at+1]=0;expected[at+2]=0;expected[at+3]=255;
        word(ea+at,0xFF102030);
    }
    const OffRT retired=s_d3d.spare_main;
    if(!retired.res || !retired.up || !retired.main_readback ||
       retired.st!=D3D12_RESOURCE_STATE_COPY_SOURCE) return 46;
    /* CPU edits must be re-imported through the same permutation. */
    method(NV4097_SET_COLOR_MASK_MRT,0x80);
    method(NV4097_SET_SCISSOR_HORIZONTAL,16u|(16u<<16));method(NV4097_SET_SCISSOR_VERTICAL,16u|(16u<<16));
    if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 38;
    draw();if(!report(&stamp,&count) || count!=256) return 39;
    if(s_d3d.spare_main.res!=retired.res || s_d3d.spare_main.up!=retired.up ||
       s_d3d.spare_main.main_readback!=retired.main_readback) return 47;
    memset(expected,0xA5,tile.size);
    for(u32 y=0;y<64;++y) for(u32 x=0;x<64;++x) {
        const u32 at=rsx_tile_address(&tile,tile.offset+y*tile.pitch+x*4)-tile.offset;
        expected[at]=255;expected[at+1]=16;expected[at+2]=32;
        expected[at+3]=(x>=16&&x<32&&y>=16&&y<32)?255:48;
    }
    if(memcmp(vm_base+ea,expected,tile.size)) return 40;
    method(NV4097_SET_SURFACE_COLOR_TARGET,2);method(NV4097_SET_SURFACE_PITCH_A,tile.pitch);
    method(NV4097_SET_COLOR_CLEAR_VALUE,0xFFABCDEF);method(NV4097_CLEAR_SURFACE,0xF0);
    for(u32 y=16;y<32;++y) for(u32 x=16;x<32;++x) {
        const u32 at=rsx_tile_address(&tile,tile.offset+y*tile.pitch+x*4)-tile.offset;
        expected[at]=255;expected[at+1]=0xAB;expected[at+2]=0xCD;expected[at+3]=0xEF;
    }
    if(memcmp(vm_base+ea,expected,tile.size)) return 41;
    method(NV4097_SET_SURFACE_COLOR_TARGET,1);
    method(NV4097_SET_CONTEXT_DMA_COLOR_A,CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,tile.offset);
    method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF123456);method(NV4097_CLEAR_SURFACE,0xF0);
    for(u32 y=16;y<32;++y) for(u32 x=16;x<32;++x) {
        const u32 at=rsx_tile_address(&tile,tile.offset+y*tile.pitch+x*4)-tile.offset;
        expected[at]=255;expected[at+1]=0x12;expected[at+2]=0x34;expected[at+3]=0x56;
    }
    if(memcmp(vm_base+ea,expected,tile.size)) return 44;
    /* Packed snapshots keep guest order, omit row padding and include a short tail. */
    u8 packed[61*256];
    if(main_texture_blocks(tile.offset,64,61,tile.pitch,packed)!=56 ||
       main_texture_blocks(tile.offset,63,61,tile.pitch,packed)!=0) return 73;
    MainTextureSource snap;
    main_texture_snapshot(64,61,1,0xA5,0,1,tile.pitch,tile.offset,&snap);
    if(snap.size!=sizeof packed || memcmp(snap.bytes,packed,56*256)) return 74;
    for(u32 y=0;y<61;++y) for(u32 x=0;x<256;++x) {
        const u32 at=rsx_tile_address(&tile,tile.offset+y*tile.pitch+x)-tile.offset;
        if(snap.bytes[y*256+x]!=expected[at]) return 75;
    }
    free(snap.bytes);
    /* Sample the physical tile through the original main-memory texture path. */
    u8 vp[32];rsx_test_vp_mov_out(vp,0,RSX_TEST_VP_SWZ_IDENT,0,0);
    rsx_test_vp_mov_out(vp+16,3,RSX_TEST_VP_SWZ_IDENT,7,1);
    method(NV4097_SET_TRANSFORM_PROGRAM_LOAD,0);
    for(u32 i=0;i<sizeof vp;i+=4) method(NV4097_SET_TRANSFORM_PROGRAM+i,(u32)vp[i]|(u32)vp[i+1]<<8|(u32)vp[i+2]<<16|(u32)vp[i+3]<<24);
    rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
    for(u32 i=0;i<4;++i) {local_word(0x20010+i*32,0x3ECC0000);local_word(0x20014+i*32,0x3EC00000);}
    method(NV4097_SET_CONTEXT_DMA_COLOR_A,CELL_GCM_CONTEXT_DMA_MEMORY_FRAME_BUFFER);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1E0000);
    method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
    method(NV4097_SET_TEXTURE_OFFSET,tile.offset);
    method(NV4097_SET_TEXTURE_FORMAT,2u|(2u<<4)|(0xA5u<<8)|(1u<<16));
    method(NV4097_SET_TEXTURE_IMAGE_RECT,64u<<16|64u);method(NV4097_SET_TEXTURE_CONTROL3,tile.pitch);
    method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
    method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);method(NV4097_SET_TEXTURE_FILTER,0x01010000);
    const u32 sample=rsx_tile_address(&tile,tile.offset+24*tile.pitch+25*4)-tile.offset;
    const u8 old_color[]={0x12,0x34,0x56,255},green[]={0,255,0,255};u8 sampled[4];
    if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 51;
    const u32 first=s_d3d.vp_parity;
    const u32 label=(u32)(uintptr_t)cellGcmGetLabelAddress(9);
    word(label,0);
    method(0x1A4,0x66606660);method(0x1D6C,0x90);
    draw();
    if(!rsx_queue_texture_release(&state,1) || guest_word(label)) return 64;
    /* The release follows its draw into one batch. END already captured the
     * main texture, so the subsequent CPU rewrite cannot reach the draw. */
    word(ea+sample,0xFF00FF00);
    if(s_d3d.batches[first].fence || s_d3d.draw_count!=1 || s_d3d.open_releases!=1) return 52;
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1C0000);
    draw();
    if(!rsx_queue_texture_release(&state,2) || guest_word(label)) return 65;
    s_d3d12_backend.finish_releases(NULL,0,(label&~127u)+128,128);
    if(guest_word(label)) return 68;
    if(batches_in_flight() || s_d3d.draw_count!=2 || s_d3d.open_releases!=2) return 53;
    word(ea+sample,0xFFFF0000);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1B0000);
    draw();
    if(guest_word(label) || !rsx_queue_texture_release(&state,3)) return 66;
    if(s_d3d.draw_count!=3 || s_d3d.open_releases!=3 || s_d3d.vp_parity!=first) return 54;
    word(ea+sample,0xFF123456);
    if(!report(&stamp,&count) || count!=3*4096 || batches_in_flight()) return 55;
    if(guest_word(label)!=3) return 67;
    const u8 red[]={255,0,0,255};
    if(!texture_pixel(0x1C0000,sampled) || memcmp(sampled,green,4) ||
       !texture_pixel(0x1B0000,sampled) || memcmp(sampled,red,4)) return 56;
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1E0000);
    draw();
    if(!rsx_queue_texture_release(&state,4)) return 69;
    s_d3d12_backend.finish_releases(NULL,0,label&~127u,128);
    if(guest_word(label)!=4) return 70;
    word(ea+sample,0xFF00FF00);
    if(!texture_pixel(0x1E0000,sampled) || memcmp(sampled,old_color,4)) return 45;
    int cached=-1;
    for(u32 i=0;i<VP_TEX_SLOTS;++i) if(s_d3d.vp_tex[i].source_bytes && s_d3d.vp_tex[i].source_io==tile.offset) cached=(int)i;
    if(cached<0) return 46;
    VPTexSlot* source=&s_d3d.vp_tex[cached];
    ID3D12Resource* storage=source->res;
    main_texture_invalidate(ea,tile.size);
    if(!storage || source->res!=storage || !source->source_bytes) return 71;
    const u64 old_hash=tex_csum(source->source_bytes,source->source_size);
    u8* changed=malloc(source->source_size);if(!changed) return 47;
    memcpy(changed,source->source_bytes,source->source_size);
    const u32 pixel=24*256+25*4;changed[pixel]=255;changed[pixel+1]=0;changed[pixel+2]=255;changed[pixel+3]=0;
    if(tex_csum(changed,source->source_size)==old_hash) return 48;
    free(changed);
    draw();
    /* One changed pixel refreshes the bytes; batching may place them in another slot. */
    int fresh=-1;
    for(u32 i=0;i<VP_TEX_SLOTS;++i) if(s_d3d.vp_tex[i].source_bytes && s_d3d.vp_tex[i].source_io==tile.offset &&
        s_d3d.vp_tex[i].source_size>pixel+2 && s_d3d.vp_tex[i].source_bytes[pixel+2]==255) fresh=(int)i;
    if(fresh<0 || !texture_pixel(0x1E0000,sampled) || memcmp(sampled,green,4)) return 49;
    source=&s_d3d.vp_tex[fresh];
    u8* unchanged=source->source_bytes;
    main_texture_invalidate(ea,tile.size);
    draw();
    if(!texture_pixel(0x1E0000,sampled) || memcmp(sampled,green,4) || source->source_bytes!=unchanged) return 50;
    /* A bound but unused main texture must not split a local command group. */
    rsx_test_fp_mov_r0_col0(vm_base+0xC0030000u,RSX_TEST_FP_SWZ_IDENT);
    if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 57;
    const u32 group=s_d3d.vp_parity;
    draw();draw();
    if(s_d3d.draw_count!=2 || !report(&stamp,&count) || count!=8192) return 58;
    if(!(s_d3d.null_srvs[group][0]&1)) return 59;
    rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
    draw();draw();
    /* Captured main reads keep both draws in the next group as well. */
    if(s_d3d.draw_count!=2 || !d3d12_report(NULL,0x17C8,1,NULL,NULL) || (s_d3d.null_srvs[previous_slot()][0]&1) ||
       !report(&stamp,&count) || count || !texture_pixel(0x1E0000,sampled) || memcmp(sampled,green,4)) return 60;
    /* A backend exposing only the original completion contract must receive
     * the same draws and produce identical pixels and query totals. */
    const u32 colors[]={0xFF123456,0xFF00FF00,0xFFFF0000};
    const u32 targets[]={0x1E0000,0x1C0000,0x1B0000};
    const u8* pixels[]={old_color,green,red};
    /* END captures main texture bytes: without a boundary the draws share one
     * submission, and each keeps the bytes it fetched at its own END. */
    if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 71;
    for(u32 i=0;i<3;++i) {
        word(ea+sample,colors[i]);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,targets[i]);
        draw();
        if(s_d3d.draw_count!=i+1) return 72;
    }
    word(ea+sample,0xFF0000FF);
    if(!report(&stamp,&count) || count!=3*4096) return 73;
    for(u32 i=0;i<3;++i)
        if(!texture_pixel(targets[i],sampled) || memcmp(sampled,pixels[i],4)) return 74;
    if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 75;
    rsx_backend* backend=rsx_get_backend();
    int (*capture)(void*)=backend->capture_reads;
    backend->capture_reads=NULL;
    for(u32 i=0;i<3;++i) {
        word(ea+sample,colors[i]);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,targets[i]);
        draw();
        if(s_d3d.draw_count || batches_in_flight() ||
           s_d3d.report_value!=(i+1)*4096) return 61;
    }
    backend->capture_reads=capture;
    if(!report(&stamp,&count) || count!=3*4096) return 62;
    for(u32 i=0;i<3;++i)
        if(!texture_pixel(targets[i],sampled) || memcmp(sampled,pixels[i],4)) return 63;
    free(expected);
    for(u32 i=0;i<16;++i) if(vm_base[ea-16+i]!=0xA5 || vm_base[ea+tile.size+i]!=0xA5) return 42;
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 43;
    puts("GPU tiled main colour/texture: common MIT permutation, coherent ARGB, CPU re-import, masks, scissor, clear, ZPASS, END snapshot, exact cache under sparse-hash collision, no present; no PS3 hardware certification");
    return 0;
}
static int mrt_probe(const char* mode)
{
    method(NV4097_SET_DEPTH_TEST_ENABLE,0);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
    method(NV4097_SET_SURFACE_COLOR_BOFFSET,0x1A0000);
    if(!strcmp(mode,"mrt_unknown")) {
        method(NV4097_SET_SURFACE_COLOR_TARGET,0x13);draw();return 2;
    }
    method(NV4097_SET_COLOR_MASK_MRT,0);method(NV4097_SET_BLEND_ENABLE_MRT,0);
    rsx_test_fp_mrt_col0(vm_base+0xC0030000u,RSX_TEST_FP_SWZ_IDENT,RSX_TEST_FP_SWZ(2,1,0,3));
    for(u32 i=0;i<4;++i) { local_word(0x20010+i*32,0x3F800000);local_word(0x20014+i*32,0);local_word(0x20018+i*32,0); }
    if(!d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 3;
    if(!strncmp(mode,"mrt_tiled",9)) return tiled_main_probe(mode);
    if(!strncmp(mode,"mrt_compressed",14)) {
        extern int cellGcm_syscall_tile(u32,u32,u32,u32,u32,u32,u32,u32,int);
        if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
           !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 40;
        if(strstr(mode,"uninitialized") || (strstr(mode,"partial_clear") && !strstr(mode,"_zero"))) local_word(0x1BFFFC,1);
        if(strstr(mode,"texture_initial_unknown")) local_word(0x1B0000,1);
        if(cellGcm_syscall_tile(2,0,0x180000,strstr(mode,"four_clear")?0x80000:0x40000,512,7,16,0,1)) return 40;
        if(strstr(mode,"upload_guard")) {
            vp_upload_tex_slot_data(strstr(mode,"cross")?0xC017FF80u:0xC0180000u,64,64,1,0xA5,0,1,512,NULL);
            return 70;
        }
        method(NV4097_SET_SURFACE_FORMAT,0x108);
        method(NV4097_SET_SURFACE_PITCH_A,512);method(NV4097_SET_SURFACE_PITCH_B,512);
        if(strstr(mode,"msaa4")) {
            // Both 64x64 targets occupy 128 physical rows of 512 bytes.
            method(NV4097_SET_SURFACE_FORMAT,0x4148);
            method(NV4097_SET_ANTI_ALIASING_CONTROL,0xFFFF0001);
            method(NV4097_SET_SURFACE_COLOR_BOFFSET,strstr(mode,"overlap")?0x188000:0x190000);
            method(NV4097_SET_SURFACE_COLOR_TARGET,0x13);
            method(NV4097_SET_COLOR_MASK_MRT,0xF0);
            method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF00FF00);
            method(NV4097_CLEAR_SURFACE,0xF0);
            draw();
            u64 stamp=0;u32 count=0;
            if(!report(&stamp,&count) || count!=16384) return 76;
            const u8 expected[][4]={{255,0,0,255},{0,0,255,255}};
            static u8 pixels[128*128*4];
            for(u32 i=0;i<2;++i) {
                const int slot=off_rt_find(0x180000+i*0x10000);
                if(slot<0 || s_d3d.off_rt[slot].samples!=4 || !native_sample_snapshot(slot,0,pixels)) return 77;
                for(u32 j=0;j<128*128;++j) if(memcmp(pixels+j*4,expected[i],4)) return 78;
            }
            return 0;
        }
        const int uninitialized=strstr(mode,"uninitialized")!=NULL,masked=strstr(mode,"masked")!=NULL;
        const int four=strstr(mode,"four_clear")!=NULL,b_only=strstr(mode,"b_clear")!=NULL;
        if(four) {
            method(NV4097_SET_SURFACE_COLOR_COFFSET,0x1C0000);method(NV4097_SET_SURFACE_COLOR_DOFFSET,0x1E0000);
            method(NV4097_SET_SURFACE_PITCH_C,512);method(NV4097_SET_SURFACE_PITCH_D,512);
        }
        if(strstr(mode,"_zero")) {
            UINT before=0,after=0;if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 52;
            const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
            if(strstr(mode,"alias")) {
                method(NV4097_SET_SURFACE_COLOR_TARGET,1);method(NV4097_SET_COLOR_CLEAR_VALUE,0xFFFF0000);
                method(NV4097_CLEAR_SURFACE,0xF0);if(!d3d12_submit(NULL)) return 53;
                method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180200);draw();u64 t;u32 n;report(&t,&n);return 54;
            }
            method(NV4097_SET_SURFACE_COLOR_TARGET,strstr(mode,"feedback")?1:0x13);
            method(NV4097_SET_SCISSOR_HORIZONTAL,32u<<16);method(NV4097_SET_SCISSOR_VERTICAL,32u<<16);
            const int partial_clear=strstr(mode,"partial_clear")!=NULL;
            if(partial_clear) {
                method(NV4097_SET_COLOR_CLEAR_VALUE,0x0000FF00);method(NV4097_CLEAR_SURFACE,0xF0);
                if(!d3d12_submit(NULL)) return 55;
            } else {
                method(NV4097_SET_COLOR_MASK,0x00010101);method(NV4097_SET_COLOR_MASK_MRT,0xE0);
                method(NV4097_SET_BLEND_FUNC_SFACTOR,0x00010001);method(NV4097_SET_BLEND_FUNC_DFACTOR,0x00010001);
                method(NV4097_SET_BLEND_EQUATION,0x80068006);method(NV4097_SET_BLEND_ENABLE,1);method(NV4097_SET_BLEND_ENABLE_MRT,2);
                if(strstr(mode,"feedback")) {
                    rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
                    method(NV4097_SET_TEXTURE_OFFSET,0x180000);method(NV4097_SET_TEXTURE_FORMAT,1u|(2u<<4)|(0xA5u<<8)|(1u<<16));
                    method(NV4097_SET_TEXTURE_IMAGE_RECT,64u<<16|64u);method(NV4097_SET_TEXTURE_CONTROL3,512);
                    method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
                    method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);method(NV4097_SET_TEXTURE_FILTER,0x01010000);
                }
                draw();u64 stamp;u32 count;if(!report(&stamp,&count) || count!=1024) return 56;
                if(strstr(mode,"feedback")) return 57;
            }
            wait_for_gpu();const u32 offsets[]={0x180000,0x1A0000};
            for(u32 i=0;i<2;++i) {
                const u8 zero[]={0,0,0,0};u8 inside[4],outside[4],expected[]={i?0:255,partial_clear?255:0,i&&!partial_clear?255:0,0};
                if(partial_clear) expected[0]=0;
                if(strstr(mode,"wrong_oracle")) expected[0]^=1;
                if(!texture_pixel_at(offsets[i],16,16,inside) || !texture_pixel_at(offsets[i],48,48,outside) ||
                   memcmp(inside,expected,4) || memcmp(outside,zero,4)) return strstr(mode,"wrong_oracle")?1:58;
            }
            if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after ||
               s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<=fence) return 59;
            puts("GPU proved-zero import: partial RGB masks/blending or spatial clear, both MRTs, untouched pixels, completed fences and no present");return 0;
        }
        if(!strcmp(mode,"mrt_compressed_overlap")) method(NV4097_SET_SURFACE_COLOR_BOFFSET,0x180040);
        UINT initial_present=0,cleared_present=0;
        if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&initial_present))) return 47;
        const u64 initial_fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0x0000FF00);
        method(NV4097_SET_SURFACE_COLOR_TARGET,uninitialized||masked?1:b_only?2:four?0x1F:0x13);
        if(strstr(mode,"partial_clear")) method(NV4097_SET_SCISSOR_HORIZONTAL,32u<<16);
        method(NV4097_CLEAR_SURFACE,0xF0);
        if(!d3d12_submit(NULL)) return 41;
        wait_for_gpu();
        if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&cleared_present)) ||
           initial_present!=cleared_present || s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<=initial_fence) return 48;
        if(strstr(mode,"cpu_read")) return *(volatile u32*)(vm_base+0xC01A0000);
        if(!strcmp(mode,"mrt_compressed_overlap") || strstr(mode,"partial_clear")) return 42;
        if(strstr(mode,"depth_overlap")) {
            method(NV4097_SET_SURFACE_FORMAT,0x148);method(NV4097_SET_SURFACE_ZETA_OFFSET,0x180000);
            method(NV4097_SET_SURFACE_PITCH_Z,512);method(NV4097_SET_DEPTH_TEST_ENABLE,1);
            method(NV4097_SET_COLOR_MASK_MRT,0xF0);draw();u64 stamp;u32 count;report(&stamp,&count);return 49;
        }
        if(four || b_only) {
            const u8 green[]={0,255,0,0};u8 rgba[4];
            const u32 offsets[]={0x180000,0x1A0000,0x1C0000,0x1E0000};
            for(u32 i=b_only?1:0;i<(four?4:2);++i) {
                const int slot=off_rt_find(offsets[i]);
                if(slot<0 || !s_d3d.off_rt[slot].initialized || !texture_pixel(offsets[i],rgba) || memcmp(rgba,green,4)) return 50;
            }
            if(b_only && off_rt_find(offsets[0])>=0) return 51;
            puts("GPU compressed colour clear: selected B or all four independent attachments, real pixels, fences and no present");return 0;
        }
        if(strstr(mode,"narrow_clear")) {
            const u8 red[]={255,0,0,255},green[]={0,255,0,0};
            u8 inside[4],outside[4];
            method(NV4097_SET_SURFACE_COLOR_TARGET,1);
            method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,32u<<16);
            method(NV4097_SET_SCISSOR_HORIZONTAL,32u<<16);
            method(NV4097_SET_COLOR_CLEAR_VALUE,0xFFFF0000);
            method(NV4097_CLEAR_SURFACE,0xF0);
            if(!d3d12_submit(NULL)) return 78;
            if(!texture_pixel_at(0x180000,31,20,inside) || !texture_pixel_at(0x180000,32,20,outside) ||
               memcmp(inside,red,4) || memcmp(outside,green,4)) return 79;
            return 0;
        }
        if(uninitialized || masked) {
            method(NV4097_SET_SURFACE_COLOR_TARGET,0x13);method(NV4097_SET_COLOR_MASK_MRT,masked?0:0xF0);
            draw();u64 stamp;u32 count;if(!report(&stamp,&count) || count!=4096) return 43;
            if(uninitialized) return 44;
            u8 rgba[4];const u8 red[]={255,0,0,255};
            if(off_rt_find(0x1A0000)>=0 || !texture_pixel(0x180000,rgba) || memcmp(rgba,red,4)) return 45;
            puts("Compressed MRT: disabled trailing attachment consumes no resource; real primary colour and ZPASS");return 0;
        }
        if(strstr(mode,"_texture")) {
            const int unnorm=strstr(mode,"unnorm")!=NULL;
            const int initial=strstr(mode,"texture_initial")!=NULL;
            const int pending=initial && strstr(mode,"pending");
            const int unused=strstr(mode,"texture_unused")!=NULL;
            if(strstr(mode,"disabled")) {
                rsx_texture_state texture={0};
                texture.offset=0x1B0000;texture.format=0x0001A529;texture.image_rect=64u<<16|64u;
                texture.control0=0x80000000u;texture.control1=0xAAE4;texture.control3=512;
                d3d12_bind_texture(NULL,2,&texture);
                if(!s_d3d.cur_texs[2].set) return 65;
                texture.control0=0;d3d12_bind_texture(NULL,2,&texture);
                if(s_d3d.cur_texs[2].set) return 66;
                texture.control0=0x80000000u;texture.offset=0x180000;
                d3d12_bind_texture(NULL,2,&texture);
                if(!s_d3d.cur_texs[2].set || s_d3d.cur_texs[2].raw!=texture.offset) return 67;
                texture.control0=0;d3d12_bind_texture(NULL,2,&texture);
                if(s_d3d.cur_texs[2].set || s_d3d.cur_texs[2].raw!=texture.offset) return 68;
                texture.format=0x0001A129;texture.offset=0x40000;texture.control0=0x80000000u;
                d3d12_bind_texture(NULL,0,&texture);
                if(!s_d3d.tex_bound || !s_d3d.cur_texs[0].set) return 71;
                texture.control0=0;d3d12_bind_texture(NULL,0,&texture);
                if(s_d3d.tex_bound || s_d3d.cur_texs[0].set) return 72;
            }
            method(NV4097_SET_SURFACE_COLOR_TARGET,2);method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF0000FF);
            method(NV4097_CLEAR_SURFACE,0xF0);if(!d3d12_submit(NULL)) return 60;
            if(pending) {
                method(NV4097_SET_SURFACE_COLOR_TARGET,1);method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1B0000);
                method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,128u<<16);method(NV4097_SET_SCISSOR_HORIZONTAL,128u<<16);
                method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF112233);method(NV4097_CLEAR_SURFACE,0xF0);
                method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);
            }
            if(strstr(mode,"half_pair")) {
                method(NV4097_SET_SURFACE_COLOR_TARGET,1);
                method(NV4097_SET_COLOR_CLEAR_VALUE,0x34013A01);method(NV4097_CLEAR_SURFACE,0xF0);
                if(!d3d12_submit(NULL)) return 76;
            }
            if(unnorm) {
                method(NV4097_SET_SCISSOR_HORIZONTAL,32u<<16);method(NV4097_SET_SCISSOR_VERTICAL,32u<<16);
                for(u32 source=0;source<2;++source) {
                    method(NV4097_SET_SURFACE_COLOR_TARGET,source?2:1);
                    method(NV4097_SET_COLOR_CLEAR_VALUE,source?0xFF445566:0xFF112233);
                    method(NV4097_CLEAR_SURFACE,0xF0);
                }
                if(!d3d12_submit(NULL)) return 64;
                method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
            }
            method(NV4097_SET_SURFACE_COLOR_TARGET,1);
            method(NV4097_SET_SURFACE_COLOR_AOFFSET,unused||strstr(mode,"feedback")?0x180000:strstr(mode,"alias")?0x180200:0x1E0000);
            method(NV4097_SET_SURFACE_PITCH_A,unused||strstr(mode,"feedback")||strstr(mode,"alias")?512:256);
            method(NV4097_SET_DEPTH_TEST_ENABLE,0);method(NV4097_SET_STENCIL_TEST_ENABLE,0);
            u8 vp[32];rsx_test_vp_mov_out(vp,0,RSX_TEST_VP_SWZ_IDENT,0,0);
            rsx_test_vp_mov_out(vp+16,3,RSX_TEST_VP_SWZ_IDENT,7,1);
            method(NV4097_SET_TRANSFORM_PROGRAM_LOAD,0);
            for(u32 i=0;i<32;i+=4) method(NV4097_SET_TRANSFORM_PROGRAM+i,(u32)vp[i]|(u32)vp[i+1]<<8|(u32)vp[i+2]<<16|(u32)vp[i+3]<<24);
            rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
            if(unused) {
                u8* fp=vm_base+0xC0030000u;memset(fp,0,80);
                fixture_fp_fetch(fp,strstr(mode,"_read")?4:0);fixture_fp_ife(fp+16,48,64);
                rsx_test_fp_put_word(fp+64,1);
                if(strstr(mode,"bad_flow")) rsx_test_fp_put_word(fp+16,0x41000000u);
                method(NV4097_SET_TEXTURE_OFFSET+4*32,strstr(mode,"unknown")?0x1B0000:0x180000);
                method(NV4097_SET_TEXTURE_FORMAT+4*32,0x0001A529);method(NV4097_SET_TEXTURE_IMAGE_RECT+4*32,64u<<16|64u);
                method(NV4097_SET_TEXTURE_CONTROL3+4*4,1u<<20|512u);
                method(NV4097_SET_TEXTURE_CONTROL1+4*32,0xAAE4);
                method(NV4097_SET_TEXTURE_CONTROL0+4*32,strstr(mode,"alpha")?0x80000004u:0x80000000u);
            }
            for(u32 i=0;i<4;++i) {local_word(0x20010+i*32,unnorm?0x41840000:0x3F000000);local_word(0x20014+i*32,unnorm?0x41840000:0x3F000000);}
            method(NV4097_SET_TEXTURE_FORMAT,strstr(mode,"half_pair")?0x0001BF29:strstr(mode,"border")?0x0001A521:strstr(mode,"format")?0x00018529:strstr(mode,"mips")?0x0002A529:unnorm?0x0001E529:0x0001A529);
            method(NV4097_SET_TEXTURE_IMAGE_RECT,(initial?128u:(strstr(mode,"extent")||strstr(mode,"crop")||strstr(mode,"half_pair"))?32u:64u)<<16|64u);
            method(NV4097_SET_TEXTURE_CONTROL3,(1u<<20)|(strstr(mode,"pitch")?256:512));
            method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);
            method(NV4097_SET_TEXTURE_CONTROL1,strstr(mode,"remap")?0xAAF4:strstr(mode,"permute")?0xAA93:0xAAE4);
            method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);method(NV4097_SET_TEXTURE_FILTER,0x01010000);
            for(u32 source=0;source<(initial||unused||strstr(mode,"half_pair")?1u:2u);++source) {
                method(NV4097_SET_TEXTURE_OFFSET,unused?0x1A0000:initial?0x1B0000:source?0x1A0000:0x180000);
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 61;
                draw();u64 stamp;u32 samples=0;u8 rgba[4]={0};u8 expected[4]={0,source?0:255,source?255:0,source?255:0};
                if(strstr(mode,"disabled") && s_d3d.draws[s_d3d.draw_count-1].tex[2].set) return 69;
                if(unnorm) {expected[0]=source?0x44:0x11;expected[1]=source?0x55:0x22;expected[2]=source?0x66:0x33;expected[3]=0xFF;}
                if(initial) {expected[0]=pending?0x11:0;expected[1]=pending?0x22:0;expected[2]=pending?0x33:0;expected[3]=pending?0xFF:0;}
                if(strstr(mode,"half_pair")) {expected[0]=expected[2]=191;expected[1]=expected[3]=64;}
                if(unused && !strstr(mode,"_read")) {expected[0]=0;expected[1]=0;expected[2]=255;expected[3]=255;}
                /* A,R,G,B selected from B,A,R,G, with distinct values in all four lanes. */
                if(strstr(mode,"permute")) {
                    const u8 alpha=expected[3];
                    expected[3]=expected[2];expected[2]=expected[1];expected[1]=expected[0];expected[0]=alpha;
                }
                if(strstr(mode,"wrong_oracle")) expected[0]=1;
                if(!report(&stamp,&samples) || samples!=4096 || !texture_pixel(unused||strstr(mode,"feedback")?0x180000:0x1E0000,rgba) || memcmp(rgba,expected,4))
                {
                    fprintf(stderr,"MRT samples=%u RGBA=%u,%u,%u,%u expected=%u,%u,%u,%u\n",
                        samples,rgba[0],rgba[1],rgba[2],rgba[3],expected[0],expected[1],expected[2],expected[3]);
                    return strstr(mode,"wrong_oracle")?1:62;
                }
                if(strstr(mode,"half_pair")) {
                    int view=half_pair_view(off_rt_find(0x180000),32,64,0);
                    const u8 halves[]={1,0x34,1,0x3A};
                    if(view<0 || !texture_pixel(s_d3d.off_rt[view].off,rgba) || memcmp(rgba,halves,4)) return 77;
                }
                if(initial && strstr(mode,"cpu")) return *(volatile u32*)(vm_base+0xC01B0000u);
                if(initial && !pending) {
                    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1B0000);
                    method(NV4097_SET_SURFACE_PITCH_A,512);
                    method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,128u<<16);method(NV4097_SET_SCISSOR_HORIZONTAL,128u<<16);
                    method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF557799);method(NV4097_CLEAR_SURFACE,0xF0);
                    if(!d3d12_submit(NULL)) return 73;
                    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1E0000);
                    method(NV4097_SET_SURFACE_PITCH_A,256);
                    method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);
                    if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 74;
                    draw();const u8 changed[]={0x55,0x77,0x99,0xFF};
                    if(!report(&stamp,&samples) || samples!=4096 || !texture_pixel(0x1E0000,rgba) || memcmp(rgba,changed,4)) return 75;
                }
            }
            UINT after=0;if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || after!=initial_present) return 63;
            puts("GPU canonical compressed colour views: exact A/B identity, real green/blue pixels and ZPASS4096, no physical read and no present");return 0;
        }
        const u8 green[]={0,255,0,0};u8 a[4],b[4];
        const int ai=off_rt_find(0x180000),bi=off_rt_find(0x1A0000);
        if(ai<0 || bi<0 || !s_d3d.off_rt[ai].initialized || !s_d3d.off_rt[bi].initialized ||
           !texture_pixel(0x180000,a) || !texture_pixel(0x1A0000,b) || memcmp(a,green,4) || memcmp(b,green,4)) return 46;
    }
    const int main_target=!strncmp(mode,"mrt_main",8);
    if(main_target) {
        if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
           !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 4;
        const u32 ea=0x10080000,pitch=320;
        memset(vm_base+ea-16,0xA5,64*pitch+32);memset(vm_base+0xC0080000,0x5A,64*pitch);
        method(NV4097_SET_SURFACE_COLOR_TARGET,1);method(NV4097_CLEAR_SURFACE,0xF0);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x80000);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0xFFFF00FF);method(NV4097_CLEAR_SURFACE,0xF0);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
        method(NV4097_SET_SURFACE_COLOR_BOFFSET,0x80000);
        method(NV4097_SET_CONTEXT_DMA_COLOR_B,CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
        method(NV4097_SET_SURFACE_PITCH_B,!strcmp(mode,"mrt_main_pitch")?288:pitch);
        if(!strcmp(mode,"mrt_main_unmapped")) method(NV4097_SET_SURFACE_COLOR_BOFFSET,0x200000);
        if(!strcmp(mode,"mrt_main_readonly")) {DWORD old;if(!VirtualProtect(vm_base+ea,0x10000,PAGE_READONLY,&old)) return 20;}
        method(NV4097_SET_SURFACE_COLOR_TARGET,0x13);
        const int enabled=strcmp(mode,"mrt_main_masked")!=0;
        if(enabled) method(NV4097_SET_COLOR_MASK_MRT,0xF0);
        if(!strcmp(mode,"mrt_main_partial_clear")) {method(NV4097_CLEAR_SURFACE,0x10);return 29;}
        if(!strcmp(mode,"mrt_main_zero_mask")) {method(NV4097_SET_SURFACE_COLOR_TARGET,2);method(NV4097_SET_COLOR_MASK,0);}
        const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        UINT before=0,after=0;if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 21;
        draw();u64 stamp=0;u32 count=0;
        if(enabled && s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<=fence) return 13;
        if(!report(&stamp,&count) || count!=4096 || off_rt_find(0x80000)<0 || off_rt_find(MAIN_RT_KEY|0x80000)>=0) return 5;
        const int wrong=!strcmp(mode,"mrt_main_wrong_oracle");
        for(u32 y=0;y<64;++y) {
            for(u32 x=0;x<64;++x) if(guest_word(ea+y*pitch+x*4)!=(enabled?(0xFF0000FFu^(wrong?1u:0u)):0xA5A5A5A5u)) return wrong?1:6;
            for(u32 x=256;x<pitch;++x) if(vm_base[ea+y*pitch+x]!=0xA5) return 14;
        }
        if(enabled) {
            for(u32 y=0;y<64;++y) for(u32 x=0;x<64;++x) word(ea+y*pitch+x*4,0xFF102030);
            method(NV4097_SET_COLOR_MASK_MRT,0x80);
            method(NV4097_SET_SCISSOR_HORIZONTAL,16u|(16u<<16));method(NV4097_SET_SCISSOR_VERTICAL,16u|(16u<<16));
            if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 15;
            draw();if(!report(&stamp,&count) || count!=256) return 16;
            for(u32 y=0;y<64;++y) for(u32 x=0;x<64;++x)
                if(guest_word(ea+y*pitch+x*4)!=((x>=16 && x<32 && y>=16 && y<32)?0xFF1020FFu:0xFF102030u)) return 17;
            wait_for_gpu();const u32 fi=s_d3d.frame_index;
            if(FAILED(s_d3d.cmd_allocators[fi]->lpVtbl->Reset(s_d3d.cmd_allocators[fi])) ||
               FAILED(s_d3d.cmd_list->lpVtbl->Reset(s_d3d.cmd_list,s_d3d.cmd_allocators[fi],NULL))) return 23;
            const int cached=vp_upload_tex_slot(ea,64,64,1,0xA5,0,1,pitch,0x80000,NULL);if(cached<0) return 24;
            if(FAILED(s_d3d.cmd_list->lpVtbl->Close(s_d3d.cmd_list))) return 25;
            ID3D12CommandList* lists[]={(ID3D12CommandList*)s_d3d.cmd_list};
            queue_execute(lists[0]);wait_for_gpu();
            rsx_test_fp_mrt_col0(vm_base+0xC0030000u,RSX_TEST_FP_SWZ_IDENT,RSX_TEST_FP_SWZ(1,0,2,3));
            method(NV4097_SET_COLOR_MASK_MRT,0xF0);
            method(NV4097_SET_SCISSOR_HORIZONTAL,24u|(1u<<16));method(NV4097_SET_SCISSOR_VERTICAL,24u|(1u<<16));
            ID3D12Resource* storage=s_d3d.vp_tex[cached].res;
            draw();
            if(guest_word(ea+24*pitch+24*4)!=0xFF00FF00 || !storage || s_d3d.vp_tex[cached].res!=storage) return 26;
            u8 vp[32];rsx_test_vp_mov_out(vp,0,RSX_TEST_VP_SWZ_IDENT,0,0);
            rsx_test_vp_mov_out(vp+16,3,RSX_TEST_VP_SWZ_IDENT,7,1);
            method(NV4097_SET_TRANSFORM_PROGRAM_LOAD,0);
            for(u32 i=0;i<sizeof vp;i+=4) method(NV4097_SET_TRANSFORM_PROGRAM+i,(u32)vp[i]|(u32)vp[i+1]<<8|(u32)vp[i+2]<<16|(u32)vp[i+3]<<24);
            rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
            for(u32 i=0;i<4;++i) {local_word(0x20010+i*32,0x3EC00000);local_word(0x20014+i*32,0x3EC00000);}
            method(NV4097_SET_SURFACE_COLOR_TARGET,1);method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1E0000);
            method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
            method(NV4097_SET_TEXTURE_OFFSET,0x80000);
            method(NV4097_SET_TEXTURE_FORMAT,2u|(2u<<4)|(0xA5u<<8)|(1u<<16));
            method(NV4097_SET_TEXTURE_IMAGE_RECT,64u<<16|64u);method(NV4097_SET_TEXTURE_CONTROL3,pitch);
            method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
            method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);method(NV4097_SET_TEXTURE_FILTER,0x01010000);
            draw();if(!d3d12_submit(NULL)) return 27;
            u8 sampled[4];const u8 green[]={0,255,0,255};
            if(!texture_pixel(0x1E0000,sampled) || memcmp(sampled,green,4)) return 28;
            method(NV4097_SET_TEXTURE_CONTROL0,0);method(NV4097_SET_SURFACE_COLOR_TARGET,2);
            rsx_test_vp_mov_out(vp+16,3,RSX_TEST_VP_SWZ_IDENT,1,1);
            method(NV4097_SET_TRANSFORM_PROGRAM_LOAD,0);
            for(u32 i=0;i<sizeof vp;i+=4) method(NV4097_SET_TRANSFORM_PROGRAM+i,(u32)vp[i]|(u32)vp[i+1]<<8|(u32)vp[i+2]<<16|(u32)vp[i+3]<<24);
            rsx_test_fp_mov_r0_col0(vm_base+0xC0030000u,RSX_TEST_FP_SWZ_IDENT);
            for(u32 i=0;i<4;++i) {local_word(0x20010+i*32,0x3F800000);local_word(0x20014+i*32,0);}
            draw();
            for(u32 y=0;y<64;++y) for(u32 x=0;x<64;++x) if(guest_word(ea+y*pitch+x*4)!=0xFFFF0000u) return 30;
        }
        for(u32 i=0;i<64*pitch;++i) if(vm_base[0xC0080000+i]!=0x5A) return 18;
        for(u32 i=0;i<16;++i) if(vm_base[ea-16+i]!=0xA5 || vm_base[ea+64*pitch+i]!=0xA5) return 19;
        if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 22;
        u8 rgba[4];const u8 red[]={255,0,0,255};
        if(!texture_pixel(0x180000,rgba) || memcmp(rgba,red,4)) return 7;
        const u8 magenta[]={255,0,255,255};
        if(!texture_pixel(0x80000,rgba) || memcmp(rgba,magenta,4)) return 31;
        puts("GPU MRT main colour: real fences, coherent ARGB, partial masks, CPU rewrite, scissor, ZPASS 4096/256, padding, canaries and local/main identity; disabled targets consume no backing");return 0;
    }
    method(NV4097_SET_BLEND_FUNC_SFACTOR,0x00010001);method(NV4097_SET_BLEND_FUNC_DFACTOR,0x00010001);
    method(NV4097_SET_BLEND_EQUATION,0x80068006);
    const u32 masks[]={0xF0,0x80,0x10,0,0xF0,0xF0};
    const u8 expected_b[][4]={{0,0,255,255},{0,255,255,0},{0,255,0,255},{0,255,0,0},{0,255,255,255},{0,0,255,255}};
    UINT before=0,after=0;s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before);
    for(u32 stage=0;stage<6;++stage) {
        method(NV4097_SET_SURFACE_COLOR_TARGET,1);method(NV4097_SET_COLOR_CLEAR_VALUE,0x0000FF00);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);method(NV4097_CLEAR_SURFACE,0xF0);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1A0000);method(NV4097_CLEAR_SURFACE,0xF0);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);method(NV4097_SET_SURFACE_COLOR_TARGET,0x13);
        method(NV4097_SET_COLOR_MASK_MRT,masks[stage]);method(NV4097_SET_BLEND_ENABLE_MRT,stage==4?2:0);
        method(NV4097_SET_BLEND_ENABLE,stage==5?1:0);
        if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 8;
        draw();u64 stamp=0;u32 count=0;if(!report(&stamp,&count) || count!=4096) return 9;
        u8 a[4],b[4];const u8 expected_a[]={255,stage==5?255:0,0,255};
        if(!texture_pixel(0x180000,a) || !texture_pixel(0x1A0000,b)) return 10;
        u8 expected[4];memcpy(expected,expected_b[stage],4);if(strstr(mode,"wrong_oracle")) expected[0]^=1;
        if(memcmp(a,expected_a,4) || memcmp(b,expected,4)) {
            fprintf(stderr,"MRT stage=%u A=%02X%02X%02X%02X B=%02X%02X%02X%02X\n",stage,a[0],a[1],a[2],a[3],b[0],b[1],b[2],b[3]);
            return strstr(mode,"wrong_oracle")?1:11;
        }
    }
    if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 12;
    puts("GPU MRT per-target masks, alpha/blue lanes, disabled target, independent additive blending in both directions, pipeline switches, ZPASS and no present");return 0;
}
static int inline_constants_probe(const char* mode)
{
    if (vm_init() || vm_commit(0xC0000000, 0x200000) || vm_commit(0x10000000, 0x100000) ||
        cellGcmInit(0x100000, 0x100000, 0x10000000) || cellGcm_syscall_bringup(0x200000) != 0xC0000000u) return 1;
    /* Own instruction canaries surrounding two parameter destinations in the
     * same 64-byte block. NV308A's 0x300 is COLOR_FORMAT, not NV309E FORMAT. */
    for (u32 i = 0; i < 64; i += 4) local_word(0x30000 + i, 0xA5000000u + i);
    fifo_emit(0x6188, 0xFEED0000u);
    fifo_emit(0x6300, 0xBu); fifo_emit(0x6304, 0x10001000u); fifo_emit(0x630C, 0x30000);
    if (strcmp(mode, "inline_constants_unbound")) {
        fifo_emit(0x8000, 0x31337A73u);
        fifo_emit(0xA000, !strcmp(mode, "inline_constants_object") ? 0xDEADBEEFu : 0x31337808u);
    }
    fifo_emit(0x8300, 0x0001000Au); fifo_emit(0x8304, 0x50000);
    fifo_emit(0xA300, !strcmp(mode, "inline_constants_format") ? 5 : 4);
    for (u32 pass = 0; pass < 2; ++pass) {
        fifo_emit(0xA304, pass ? 12 : 4);
        fifo_emit(0xA308, 0x10004); fifo_emit(0xA30C, 0x10004);
        for (u32 i = 0; i < 4; ++i) fifo_emit(0xA400 + i * 4, 0xB6000000u + pass * 4 + i);
    }
    /* Rebind the same two objects to each other's slots. Their register
     * meanings follow the objects, not the last FORMAT write or slot number. */
    fifo_emit(0xA000, 0x31337A73u); fifo_emit(0x8000, 0x31337808u);
    fifo_emit(0xA300, 0x0001000Au); fifo_emit(0xA304, 0x50000);
    fifo_emit(0x8300, 4); fifo_emit(0x8304, 8);
    fifo_emit(0x8308, 0x10004); fifo_emit(0x830C, 0x10004);
    for (u32 i = 0; i < 4; ++i) fifo_emit(0x8400 + i * 4, 0xC7000000u + i);
    cellGcm_syscall_set_fifo(fifo_size, 0); cellGcm_rsx_process_fifo();
    for (u32 i = 0; i < 16; ++i) {
        const u32 expected = i >= 12 ? 0xB6000004u + i - 12 : i >= 8 ? 0xC7000000u + i - 8 :
                             i >= 4 && i < 8 ? 0xB6000000u + i - 4 : 0xA5000000u + i * 4;
        if (guest_word(0xC0030000u + i * 4) != expected) {
            fprintf(stderr, "inline parameter destination mismatch word=%u actual=%08X expected=%08X\n",
                i, guest_word(0xC0030000u + i * 4), expected); return 2;
        }
    }
    if (!strcmp(mode, "inline_constants_reinit") || !strcmp(mode, "inline_constants_reinit_format")) {
        /* A new device lifetime must not inherit either a trusted object
         * binding or its previously accepted inline COLOR_FORMAT. */
        cellGcm_syscall_set_fifo(0, 0); /* The first stream is fully drained. */
        cellGcmTerminate();
        if (cellGcmInit(0x100000, 0x100000, 0x10000000) ||
            cellGcm_syscall_bringup(0x200000) != 0xC0000000u) return 3;
        fifo_size = 0;
        fifo_emit(0x6188, 0xFEED0000u);
        fifo_emit(0x6304, 0x10001000u); fifo_emit(0x630C, 0x30000);
        if (!strcmp(mode, "inline_constants_reinit_format")) fifo_emit(0xA000, 0x31337808u);
        fifo_emit(0xA304, 4);
        fifo_emit(0xA400, 0xD8000000u);
        cellGcm_syscall_set_fifo(fifo_size, 0); cellGcm_rsx_process_fifo();
        fprintf(stderr, "reinitialized device accepted stale transfer trust\n");
        return 4;
    }
    vm_shutdown();
    puts("Verified FIFO inline parameter offsets, repeated POINT updates and preserved instruction canaries");
    return 0;
}
static int inspect_fragment_program(int argc, char** argv)
{
    if (argc != 4 || !argv[2][0]) {
        fprintf(stderr, "usage: fp_inspect <raw-file> <ctrl-hex>\n");
        return 2;
    }
    const char* digits = argv[3];
    if (digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X')) digits += 2;
    u32 ctrl = 0, count = 0;
    for (; *digits; ++digits) {
        const unsigned char c = (unsigned char)*digits;
        const u32 digit = c >= '0' && c <= '9' ? c - '0' :
                          c >= 'a' && c <= 'f' ? c - 'a' + 10 :
                          c >= 'A' && c <= 'F' ? c - 'A' + 10 : 16;
        if (digit > 15 || ++count > 8) {
            fprintf(stderr, "FP control must contain 1..8 hexadecimal digits\n");
            return 2;
        }
        ctrl = (ctrl << 4) | digit;
    }
    if (!count) { fprintf(stderr, "FP control is empty\n"); return 2; }
    FILE* input = fopen(argv[2], "rb");
    if (!input) { fprintf(stderr, "cannot open FP input\n"); return 2; }
    u8 bytes[4096];
    const size_t length = fread(bytes, 1, sizeof bytes, input);
    const int extra = fgetc(input), read_error = ferror(input);
    const int close_error = fclose(input);
    if (read_error || close_error || extra != EOF || length < 16 || length % 16) {
        fprintf(stderr, "FP input must be a readable 16-byte-aligned payload of 16..4096 bytes\n");
        return 2;
    }
    static char hlsl[RSX_FP_HLSL_BUFFER_SIZE];
    const int decoded = rsx_fp_decompile(bytes, (u32)length, ctrl, hlsl, sizeof hlsl);
    if (decoded <= 0) { fprintf(stderr, "FP decompiler rejected the bounded input\n"); return 3; }
    printf("decoded=%d input_bytes=%zu program_bytes=%u ctrl=0x%08X texture_units=0x%04X\n%s", decoded, length,
           rsx_fp_program_size(bytes, (u32)length), ctrl, rsx_fp_texture_units(bytes,(u32)length), hlsl);
    return ferror(stdout) ? 4 : 0;
}

#include "rsx_color_local.h"
#include "rsx_color_blit.h"
#include "rsx_depth_storage.h"

static unsigned geometry_runs, geometry_errors;
static void geometry_run(void* user, u32 primitive, u32 first, u32 count)
{
    const rsx_state* st = user;
    const unsigned run = geometry_runs++;
    if (run > 1 || primitive != RSX_PRIMITIVE_TRIANGLES || count != 3 || first != 2 + run*4) {
        ++geometry_errors;
        return;
    }
    for (u32 i = 0; i < count; ++i) {
        float v[4];
        const u32 ix = rsx_guest_index(st,first+i);
        rsx_fetch_attrib(st,0,ix,v);
        if (ix != run*3+i || v[0] != 10.f+ix || v[1] != -5.f || v[2] != 0 || v[3] != 1)
            ++geometry_errors;
    }
}

static unsigned observed_ranges;
static void observe_range(void* user,int flags,u32 start,u32 bytes)
{
    (void)user;
    const u32 ranges[][2]={{0x10000100,48},{0x10000140,40},{0x100FFFFC,4},{0x11000000,36}};
    const unsigned i=observed_ranges++;
    if(i>=4 || start!=ranges[i][0] || bytes!=ranges[i][1] ||
       flags!=(RSX_FINISH_MAIN|RSX_FINISH_FORWARDED|(rsx_primitive_recorded?RSX_FINISH_SUBMITTED:0)))
        ++geometry_errors;
}

static int pending_vertex_write(void* user,u32 address,u8* copy,u32 bytes)
{
    (void)user;(void)copy;
    return address<=0x12100000u && (u64)address+bytes>0x12100000u;
}

static unsigned limit_seen,limit_draws;
static void limit_observe(void* user,int flags,u32 start,u32 bytes)
{
    (void)user;
    if(start!=0x10000108u || bytes!=8 ||
       !(flags&RSX_FINISH_MAIN) || !(flags&RSX_FINISH_FORWARDED)) ++geometry_errors;
    ++limit_seen;
}
static void limit_draw(void* user,u32 primitive,u32 first,u32 count)
{
    const rsx_state* st=user;
    if(!limit_seen || count!=1 || first || primitive!=RSX_PRIMITIVE_POINTS ||
       rsx_guest_index(st,0)!=UINT32_MAX) ++geometry_errors;
    ++limit_draws;
}

static int geometry_probe(void)
{
    rsx_backend sink = {0};
    sink.userdata = &state;
    rsx_backend* original=rsx_get_backend();
    sink.draw_indexed = geometry_run;
    rsx_set_backend(&sink);
    rsx_state_init(&state);
    method(0x1738,0x0fffff00);
    method(0x173c,2);
    method(0x1dac,1);
    method(0x1db0,0xffff);
    method(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET,0x80000300);
    method(NV4097_SET_VERTEX_DATA_ARRAY_FORMAT,0x00010c22);
    method(NV4097_SET_INDEX_ARRAY_ADDRESS,0x400);
    method(NV4097_SET_INDEX_ARRAY_DMA,0x10);
    const u8 indices[] = {0,0, 0,1, 0,2, 255,255, 0,3, 0,4, 0,5};
    memcpy(vm_base+0xc0000404,indices,sizeof indices);
    for (u32 i=0; i<6; ++i) {
        const u8 xy[] = {0x41,(u8)(0x20+16*i),0,0, 0xc0,0xa0,0,0};
        memcpy(vm_base+0x10000200+(i+2)*12,xy,sizeof xy);
    }
    method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_TRIANGLES);
    method(NV4097_DRAW_INDEX_ARRAY,0x06000002);
    method(NV4097_SET_BEGIN_END,0);
    if (geometry_errors || geometry_runs!=2 || state.index_count) return 1;
    if (vm_commit(0x11000000,0x100000) ||
        cellGcmMapEaIoAddress(0x11000000,0x100000,0x100000)) return 2;
    /* Reverse order, a hole, then a span across two unrelated mappings. */
    static rsx_state ranges;
    const u32 offsets[]={0x108,0x100,0x140,0xFFFFC};
    for(unsigned i=0;i<4;++i) {
        ranges.vertex_attribs[i]=state.vertex_attribs[0];
        ranges.vertex_attribs[i].offset=0x80000000u|offsets[i];
        ranges.vertex_attribs[i].stride=16;
        ranges.vertex_attribs[i].frequency=1;
    }
    sink.finish_releases=observe_range;
    rsx_observe_vertices(&ranges,0,3);
    sink.finish_releases=NULL;
    if(observed_ranges!=4 || geometry_errors) return 70;
    /* UINT32_MAX is a vertex when restart is disabled or has another
     * marker. Adding one to its base selects element zero of this array. */
    static rsx_state edge;
    edge.vertex_attribs[0]=ranges.vertex_attribs[0];
    edge.vertex_base_index=1;
    edge.index_array_offset=0x500;
    edge.primitive_type=RSX_PRIMITIVE_POINTS;
    edge.restart_value=UINT32_MAX;
    word(0xc0000500,UINT32_MAX);
    sink.userdata=&edge;
    sink.draw_indexed=limit_draw;
    sink.finish_releases=limit_observe;
    for(unsigned i=0;i<3;++i) {
        edge.restart_enabled=i!=0;
        edge.restart_value=i==2?7u:UINT32_MAX;
        limit_seen=limit_draws=0;
        rsx_draw_index_range(&edge,&sink,0,1);
        const unsigned expected=i!=1;
        if(limit_seen!=expected || limit_draws!=expected || geometry_errors) {
            fprintf(stderr,"limit case=%u seen=%u draws=%u errors=%u\n",i,limit_seen,limit_draws,geometry_errors);
            return 94;
        }
    }
    sink.userdata=&state;
    sink.draw_indexed=geometry_run;
    sink.finish_releases=NULL;
    /* One 32-bit index packet, split across non-contiguous guest pages. */
    for (u32 i=0; i<3; ++i) word(0x100ffff4+i*4,i);
    word(0x11000000,0xffffffff);
    for (u32 i=0; i<3; ++i) word(0x11000004+i*4,i+3);
    geometry_runs=0;
    method(0x1db0,0xffffffff);
    method(NV4097_SET_INDEX_ARRAY_ADDRESS,0xfffec);
    method(NV4097_SET_INDEX_ARRAY_DMA,1);
    method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_TRIANGLES);
    method(NV4097_DRAW_INDEX_ARRAY,0x06000002);
    method(NV4097_SET_BEGIN_END,0);
    word(0x100ffffc,0x3fc00000);
    word(0x11000000,0xc0000000);
    method(0x1738,0);
    method(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET,0x800ffffc);
    float xy[4];
    rsx_fetch_attrib(&state,0,0,xy);
    if (xy[0]!=1.5f || xy[1]!=-2.f || xy[2]!=0 || xy[3]!=1) return 3;
    /* Compare all slots, including the split IO read above, a local
     * modulo array, zero stride and a disabled nonzero current register. */
    rsx_vertex_source source;
    float all[RSX_MAX_VERTEX_ATTRIBS][4], single[4];
    /* The same split float2 can only be prepared as one stream when
     * the second IO page continues the first guest address range. */
    rsx_fetch_job split_job;
    const u32 order[]={1,0,1};
    float split_out[3][RSX_MAX_VERTEX_ATTRIBS][4];
    rsx_vertex_source_init(&source,&state);
    if(rsx_fetch_prepare(&source,order,3,split_out,&split_job)) return 71;
    if(vm_commit(0x12000000,0x200000) ||
       cellGcmMapEaIoAddress(0x12000000,0x200000,0x200000)) return 72;
    source.active[0].offset=0x2FFFFC;
    word(0x120FFFFC,0x3FC00000);
    word(0x12100000,0xC0000000);
    word(0x12100008,0x40400000);
    word(0x1210000C,0x3F800000);
    if(!rsx_fetch_prepare(&source,order,3,split_out,&split_job)) return 73;
    rsx_fetch_run(&split_job);
    if(split_out[1][0][0]!=1.5f || split_out[1][0][1]!=-2.f ||
       split_out[0][0][0]!=3.f || split_out[0][0][1]!=1.f ||
       memcmp(split_out[0],split_out[2],sizeof split_out[0])) return 74;
    word(0x12100000,0x40800000);
    if(!rsx_fetch_prepare(&source,order,3,split_out,&split_job)) return 75;
    rsx_fetch_run(&split_job);
    if(split_out[1][0][1]!=4.f) return 76;
    sink.forward_stores=pending_vertex_write;
    rsx_queued_stores=1;
    if(rsx_fetch_prepare(&source,order,3,split_out,&split_job)) return 79;
    rsx_queued_stores=0;
    sink.forward_stores=NULL;
    rsx_set_backend(original);
    cellGcm_syscall_iounmap(0x300000,0x100000);
    if(rsx_fetch_prepare(&source,order,3,split_out,&split_job)) return 77;
    cellGcm_syscall_iomap(0x10100000,0x300000,0x100000);
    if(rsx_fetch_prepare(&source,order,3,split_out,&split_job)) return 78;
    rsx_set_backend(&sink);
    state.vertex_data4f[7][2] = 17.f;
    state.vertex_attribs[1] = state.vertex_attribs[0];
    state.vertex_attribs[1].offset = 0x400;
    state.vertex_attribs[1].frequency = 2;
    state.frequency_divider_op |= 2;
    state.vertex_attribs[2] = state.vertex_attribs[1];
    state.vertex_attribs[2].stride = 0;
    state.vertex_data4f[2][3] = -3.f;
    rsx_vertex_source_init(&source, &state);
    for (u32 vi=0; vi<4; ++vi) {
        rsx_fetch_vertex(&source, vi, all);
        for (int k=0; k<RSX_MAX_VERTEX_ATTRIBS; ++k) {
            rsx_fetch_attrib(&state, k, vi, single);
            if (memcmp(all[k], single, sizeof single)) return 4;
        }
    }
    state.vertex_attribs[1].enabled = 0;
    state.vertex_data4f[1][0] = 33.f;
    rsx_vertex_source_init(&source, &state);
    rsx_fetch_vertex(&source, 0, all);
    if (all[0][0]!=1.5f || all[0][1]!=-2.f || all[1][0]!=33.f ||
        all[2][3]!=-3.f || all[7][2]!=17.f) return 5;
    /* An indexed base wraps at 20 bits. Read an ordinary local array,
     * a divided array and a split MAIN attribute from the same source.
     * A second fetch must see guest writes without rebuilding the layout. */
    state.index_count=1;
    state.vertex_base_index=0xfffff;
    state.vertex_attribs[3]=state.vertex_attribs[0];
    state.vertex_attribs[3].offset=0x500;
    state.vertex_attribs[3].frequency=1;
    state.vertex_attribs[4]=state.vertex_attribs[3];
    state.vertex_attribs[4].frequency=2;
    state.frequency_divider_op=0;
    word(0xc0000500,0x3f800000);
    rsx_vertex_source_init(&source, &state);
    for (u32 vi=1; vi<=3; ++vi) {
        rsx_fetch_vertex(&source, vi, all);
        for (int k=0; k<RSX_MAX_VERTEX_ATTRIBS; ++k) {
            rsx_fetch_attrib(&state, k, vi, single);
            if (memcmp(all[k], single, sizeof single)) return 6;
        }
        if (vi==1 && (all[0][0]!=1.5f || all[0][1]!=-2.f || all[3][0]!=1.f)) return 7;
    }
    word(0xc0000500,0x40400000);
    word(0x11000000,0x40800000);
    rsx_fetch_vertex(&source,1,all);
    if(all[3][0]!=3.f || all[0][1]!=4.f) return 8;
    /* Reordered and repeated indices, a partial group, base-index wrap,
     * discontiguous IO pages, a divided attribute and all disabled slots. */
    u32 ids[69];
    float packet[69][RSX_MAX_VERTEX_ATTRIBS][4];
    for(u32 j=0;j<69;++j) ids[j]=1+(j*7)%3;
    rsx_fetch_packet(&source,ids,69,packet);
    for(u32 j=0;j<69;++j) {
        rsx_fetch_vertex(&source,ids[j],all);
        if(memcmp(all,packet[j],sizeof all)) return 9;
    }
    /* Common packed formats must preserve exact bits on a single page. */
    const u32 types[]={2,3,3,6,7}, widths[]={4,2,4,1,4};
    for(u32 i=0;i<5;++i) {
        state.vertex_attribs[i]=state.vertex_attribs[3];
        state.vertex_attribs[i].offset=0x80000000u+i*16;
        state.vertex_attribs[i].stride=80;
        state.vertex_attribs[i].type=types[i];
        state.vertex_attribs[i].size=widths[i];
    }
    for(u32 i=0;i<69;++i) ids[i]=1+(i*17)%64;
    for(u32 i=0;i<64*80;++i) vm_base[0x10000000u+i]=(u8)(i*197u^(i>>3));
    rsx_vertex_source_init(&source,&state);
    rsx_fetch_packet(&source,ids,69,packet);
    for(u32 j=0;j<69;++j) {
        rsx_fetch_vertex(&source,ids[j],all);
        if(memcmp(all,packet[j],sizeof all)) return 10;
    }
    state.index_count=0;
    rsx_set_backend(NULL);
    return geometry_errors || geometry_runs!=2 || state.index_count;
}

/* Interleave snapshot sizes, then force each independent retention limit. */
static int snapshot_storage(void)
{
    const u32 small_size=64u<<10,large_size=8u<<20;
    source_clear_spares();
    u8* first=source_alloc(large_size);
    if(!first) return 0;
    source_free(first,large_size,0);
    for(u32 i=0;i<16;++i) {
        u8* p=(u8*)malloc(small_size);
        if(!p) return 0;
        source_free(p,small_size,0);
    }
    if(s_spare_count!=17 || s_spare_bytes!=large_size+16*small_size) return 0;
    u8* hit=source_alloc(large_size);
    if(hit!=first || s_spare_bytes!=16*small_size) return 0;
    free(hit);
    for(u32 i=0;i<17;++i) {
        u8* p=(u8*)malloc(small_size);
        if(!p) return 0;
        source_free(p,small_size,0);
    }
    if(s_spare_count!=32 || s_spare_bytes!=32*small_size) return 0;
    for(u32 i=0;i<9;++i) {
        u8* p=(u8*)malloc(large_size);
        if(!p) return 0;
        source_free(p,large_size,0);
    }
    if(s_spare_count!=8 || s_spare_bytes!=8*large_size) return 0;
    source_clear_spares();
    return !s_spare_count && !s_spare_bytes;
}

/* Compare complete packets and restart slices with the scalar element rule,
 * including translations across the 20-bit wrap. */
static void check_index_slice(void* user,u32 primitive,u32 first,u32 count)
{
    (void)primitive;
    int* calls=user;
    const u32* ids=state.index_values+(first-state.index_first);
    rsx_vertex_source src;
    rsx_vertex_source_init(&src,&state);
    rsx_fetch_job job;
    if(*calls<0 || !count || !rsx_fetch_prepare(&src,ids,count,NULL,&job)) { *calls=-1;return; }
    u32 lo=UINT32_MAX;
    for(u32 i=0;i<count;++i) {
        const u32 e=(ids[i]+state.vertex_base_index)&0xfffff;
        if(e<lo) lo=e;
    }
    for(u32 i=0;i<count;++i) {
        const u32 e=(ids[i]+state.vertex_base_index)&0xfffff;
        if(job.elements[i]!=e-lo) { *calls=-1;return; }
    }
    if(count<state.index_count ? state.index_limit!=0 :
       (state.index_min!=3 || state.index_limit!=18)) { *calls=-1;return; }
    ++*calls;
}

static int index_packet_bounds(void)
{
    int calls=0;
    rsx_backend probe={0};
    probe.userdata=&calls;probe.draw_indexed=check_index_slice;
    rsx_state_init(&state);
    state.index_array_offset=0x60000;state.index_array_dma=0x10;
    const u8 data[]={0,8,0,3,0,17,0,6};
    memcpy(vm_base+0xC0060000u+2,data,sizeof data);
    const u32 bases[]={0,7,0xffff0,0xfffff,0x100000,0xfffffffa,UINT32_MAX};
    for(u32 i=0;i<sizeof bases/sizeof *bases;++i) {
        state.vertex_base_index=bases[i];
        rsx_draw_index_range(&state,&probe,1,4);
        if(calls!=(int)i+1 || state.index_count || state.index_limit) return 0;
    }
    state.restart_enabled=1;state.restart_value=0xffff;
    rsx_draw_index_range(&state,&probe,1,4);
    if(calls!=8) return 0;
    state.restart_value=3;
    rsx_draw_index_range(&state,&probe,1,4);
    return calls==10 && !state.index_count && !state.index_limit;
}

/* Run dependent copies without starting a worker so that every intermediate
 * fence is observable. Cross both the slot boundary and the u32 wrap. */
static int helper_copy_fences(void)
{
    enum { COPIES=FETCH_BATCH+5 };
    u8 data[COPIES+1]={0xB7};
    const u32 base=0u-5u;
    if (s_fetch.thread || s_fetch.head!=s_fetch.tail || s_fetch.turn) return 0;
    const LONG saved=s_fetch.head;
    s_fetch.head=s_fetch.tail=(LONG)base;
    for (u32 i=0;i<COPIES;++i) {
        FetchJob* job=fetch_slot();
        job->kind=FETCH_COPY;
        job->copy.dst=data+i+1;job->copy.src=data+i;
        job->copy.row=job->copy.rows=job->copy.dst_stride=job->copy.src_stride=1;
        __atomic_store_n(&s_fetch.tail,(LONG)(base+i+1u),__ATOMIC_RELEASE);
    }
    fetch_wait(base+3u);
    if ((u32)s_fetch.head!=base+3u || data[3]!=data[0] || data[4]) return 0;
    /* The helper may have passed the fence before the caller took the turn. */
    if (fetch_step(0,base+2u) || (u32)s_fetch.head!=base+3u || data[4]) return 0;
    if (!fetch_step(1,0) || (u32)s_fetch.head!=base+3u+FETCH_BATCH ||
        data[3+FETCH_BATCH]!=data[0] || data[4+FETCH_BATCH]) return 0;
    fetch_join();
    if (s_fetch.head!=s_fetch.tail || s_fetch.turn) return 0;
    for (u32 i=1;i<=COPIES;++i) if (data[i]!=data[0]) return 0;
    s_fetch.head=s_fetch.tail=saved;
    return 1;
}

/* What the draw helper leaves of a frame's worth of jobs against a direct read of
 * every index when it was asked for: lists, strips and fans that share vertices
 * across batches, and copies of memory the guest changes once they are done. */
/* Exercise the texture job with non-aligned, padded output. The oracle
 * interleaves every coordinate independently of the decoder's tile walk. */
static int helper_swizzled_bytes(void)
{
    const u32 sizes[][2]={{4,4},{16,8},{8,32},{2,16},{32,2},{64,64}};
    u8 src[64*64],out[1+67*64],expected[sizeof out];
    u32 seed=17;
    for (u32 i=0;i<sizeof src;++i) src[i]=(u8)((seed=seed*1664525u+1013904223u)>>24);
    for (u32 i=0;i<sizeof sizes/sizeof sizes[0];++i) {
        const u32 w=sizes[i][0],h=sizes[i][1],pitch=w+3;
        FetchJob job={0};
        job.kind=FETCH_TEXELS;
        job.texels.src=src;job.texels.dst=out+1;
        job.texels.w=w;job.texels.h=h;job.texels.pitch=pitch;
        rsx_texture_layout(0x81,w,h,&job.texels.layout);
        memset(out,0xa5,sizeof out);
        memset(expected,0xa5,sizeof expected);
        for (u32 y=0;y<h;++y) for (u32 x=0;x<w;++x)
            expected[1+y*pitch+x]=src[rsx_swizzle_offset(x,y,rsx_log2_ceil(w),rsx_log2_ceil(h))];
        fetch_run(&job);
        if (memcmp(out,expected,sizeof out)) return 0;
    }
    return 1;
}

static int helper_jobs(int wrong)
{
    if(!helper_swizzled_bytes()) return 11;
    if(!snapshot_storage()) return 8;
    if(!index_packet_bounds()) return 9;
    if(!helper_copy_fences()) return 10;
    enum { VERTICES=400, STRIDE=80, RUNS=64, PARTS=6, INDICES=RUNS*PARTS*3*RSX_FETCH_ELEMENTS, COPIES=12, ROWS=9, ROW=600, APART=704 };
    static u8 copied[COPIES][ROWS*ROW],before[COPIES][ROWS*ROW];
    typedef float Vertex[RSX_MAX_VERTEX_ATTRIBS][4];
    Vertex* told=calloc(VERTICES*2,sizeof *told);
    struct { u32 vbase,at,count,version; } run[RUNS];
    u32* ids=malloc(INDICES*sizeof *ids),seed=0x1234567,jobs=0;
    s_d3d.vp_vb_mapped=VirtualAlloc(NULL,(size_t)MAX_VERTICES*VP_VERT_STRIDE,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    s_d3d.vp_ib_mapped=malloc(VP_MAX_INDICES*sizeof(u32));
    if (!told || !ids || !s_d3d.vp_vb_mapped || !s_d3d.vp_ib_mapped) return 2;
#define DRAW(n) ((seed=seed*1664525u+1013904223u)>>8)%(n)
    rsx_state_init(&state);
    const u32 types[]={2,3,3,6,7,4}, widths[]={4,2,4,1,4,4};
    for (u32 i=0;i<6;++i) {
        rsx_vertex_attrib* a=&state.vertex_attribs[i*2];
        a->enabled=1;a->type=types[i];a->size=widths[i];a->stride=STRIDE;
        a->offset=(i&1?0x40000u:0x80010000u)+i/2*16;       /* local and main memory */
    }
    state.vertex_data4f[5][1]=6.5f;                        /* a register, not an array */
    state.index_array_offset=0x60000;state.index_array_dma=0x10;
    /* The first run can use the final complete range of tags. The
     * second must clear those live entries before reusing slot zero. */
    const u32 last_base=UINT32_MAX-(1u<<20)+1u;
    s_run.gen=last_base;
    for (u32 turn=0;turn<12;++turn) {
        u32 used=0;
        s_d3d.vp_vb_offset=s_d3d.vp_ib_offset=0;
        state.index_count=0;
        /* A quarter of the turns has an array the jobs do not take. */
        state.vertex_attribs[14]=state.vertex_attribs[2];
        state.vertex_attribs[14].frequency=2;state.vertex_attribs[14].enabled=turn%4==3;
        for (u32 n=0;n<RUNS;++n) {
            if (n%(RUNS/2)==0) {
                /* The guest may reuse the memory: nothing queued reads it any more. */
                fetch_join();
                for (u32 i=0;i<VERTICES*STRIDE;++i) vm_base[0x10010000u+i]=(u8)(DRAW(256)),vm_base[0xC0040000u+i]=(u8)(DRAW(256));
                rsx_vertex_source source;rsx_vertex_source_init(&source,&state);
                for (u32 i=0;i<VERTICES;++i) rsx_fetch_vertex(&source,i,told[n/(RUNS/2)*VERTICES+i]);
                for (u32 i=0;i<4096;++i) { const u32 ix=i&1?i/8%VERTICES:DRAW(VERTICES);vm_base[0xC0060000u+2*i]=(u8)(ix>>8);vm_base[0xC0060001u+2*i]=(u8)ix; }
            }
            rsx_vertex_source source;rsx_vertex_source_init(&source,&state);
            const u32 parts=1+DRAW(PARTS);
            run[n].at=used;run[n].version=n/(RUNS/2);run[n].count=0;
            for (u32 part=0;part<parts;++part) {
                const u32 shape=DRAW(3),elements=3+DRAW(RSX_FETCH_ELEMENTS-2),count=shape?(elements-2)*3:elements;
                const VPStream stream={&state,DRAW(3000),0,DRAW(2),{0},1};
                /* Cover full and partial decoded packets, including a list
                 * starting inside one. Keep cached values different from RAM
                 * so a fallback for the entire packet cannot pass by chance. */
                state.index_count=state.index_limit=0;
                if (!shape && elements<=255 && (n&3)) {
                    const u32 prefix=(n&3)==2 && stream.first!=0;
                    state.index_first=stream.first-prefix;
                    state.index_count=elements+prefix-((n&3)==3);
                    for (u32 j=0;j<state.index_count;++j)
                        state.index_values[j]=(j*17+n)%VERTICES;
                    state.index_min=UINT32_MAX;
                    for (u32 j=0;j<state.index_count;++j) {
                        const u32 v=state.index_values[j];
                        if (v<state.index_min) state.index_min=v;
                        if (v>=state.index_limit) state.index_limit=v+1;
                    }
                }
                if (upload_tris_vp_ix(&state,&source,stream.first,count,part!=0,shape?&stream:NULL,shape==2)!=count) return 3;
                for (u32 k=0;k<count;++k) ids[used++]=ix_element(&state,stream.first,shape?&stream:NULL,shape==2,k);
                run[n].count+=count;++jobs;
            }
            run[n].vbase=s_ix_vbase;
        }
        for (u32 c=0;c<COPIES;++c) {
            u8* guest=vm_base+0x10040000u;
            for (u32 i=0;i<ROWS*APART;++i) guest[i]=(u8)(DRAW(256));
            for (u32 row=0;row<ROWS;++row) memcpy(before[c]+row*ROW,guest+row*APART,ROW);
            FetchJob* job=fetch_slot();
            job->copy.dst=copied[c];job->copy.src=guest;job->copy.row=ROW;job->copy.rows=ROWS;
            job->copy.dst_stride=ROW;job->copy.src_stride=APART;
            fetch_wait(fetch_push(FETCH_COPY));
        }
        if (turn%5==4) fetch_stop();
        fetch_join();
        if (memcmp(copied,before,sizeof copied)) return 4;
        if (wrong) ((u32*)s_d3d.vp_ib_mapped)[used/2]^=1u;
        const u32* ib=s_d3d.vp_ib_mapped;
        for (u32 n=0;n<RUNS;++n) for (u32 k=run[n].at;k<run[n].at+run[n].count;++k)
            if (memcmp((u8*)s_d3d.vp_vb_mapped+(u64)(run[n].vbase+ib[k])*VP_VERT_STRIDE,
                       told[run[n].version*VERTICES+ids[k]],sizeof(Vertex))) return 1;
    }
#undef DRAW
    fetch_stop();
    printf("%u helper jobs match a direct read\n",jobs);
    if (s_fetch.thread || s_run.gen<=1 || s_run.gen>1+(RUNS*12-2)*VERTICES) return 5;
    /* Exercise the full 20-bit range including the last possible tag. */
    s_run.gen=last_base-1; s_run.count=1;
    run_begin(0);
    if (s_run.gen!=last_base) return 6;
    *ix_seen(0xFFFFF)=s_run.gen+0xFFFFF;
    s_run.count=1u<<20;
    run_begin(0);
    if (s_run.gen!=1 || s_run.count || *ix_seen(0xFFFFF)) return 7;
    return 0;
}

/* The bitmap is the authority; the cleared prefix only answers early.
 * Compare both after nested and holed clears, slot reuse and recreation. */
static int depth_bits_cover(const OffDS* z,u32 plane,u32 l,u32 t,u32 r,u32 b)
{
    if(l==r || t==b) return 1;
    for(u32 y=t;y<b;++y) for(u32 x=l;x<r;++x)
        if(!(z->valid_bits[((size_t)plane*z->allocation_h+y)*z->valid_stride+x/32]&(1u<<(x&31)))) return 0;
    return 1;
}
static int depth_prefix_agrees(int i,u32* checked)
{
    const OffDS* z=&s_d3d.off_ds[i];
    static const u32 edges[]={0,1,31,32,33,63,64,65,95,127,128};
    for(u32 plane=0;plane<2;++plane)
        for(u32 a=0;a<11;++a) for(u32 b=a;b<11;++b) for(u32 c=0;c<11;++c) for(u32 d=c;d<11;++d) {
            const u32 l=edges[a],r=edges[b],t=edges[c],bo=edges[d];
            if(r>z->allocation_w || bo>z->allocation_h) continue;
            ++*checked;
            if(off_ds_initialized(z,plane,l,t,r,bo)!=depth_bits_cover(z,plane,l,t,r,bo)) {
                fprintf(stderr,"prefix disagrees plane=%u rect=%u,%u-%u,%u prefix=%ux%u\n",
                    plane,l,t,r,bo,z->valid_w[plane],z->valid_h[plane]);
                return 0;
            }
        }
    return 1;
}
static int depth_prefix_invariant(int wrong)
{
    u32 checked=0;
    int z=off_ds_get(0x100000,96,96,1,1024);
    if(z<0 || s_d3d.off_ds[z].valid_w[0] || s_d3d.off_ds[z].valid_h[1]) return 2;
    const u32 aw=s_d3d.off_ds[z].allocation_w,ah=s_d3d.off_ds[z].allocation_h;
    if(aw<96 || ah<96 || !depth_prefix_agrees(z,&checked)) return 3;
    const D3D12_RECT top={0,0,64,32},holed={0,40,96,64},nested={0,0,33,65},grow={0,0,96,96};
    off_ds_mark_clear(&s_d3d.off_ds[z],&top,1);       /* depth prefix 64x32 */
    off_ds_mark_clear(&s_d3d.off_ds[z],&holed,3);     /* rows 32..39 stay unset */
    if(s_d3d.off_ds[z].valid_w[0]!=64 || s_d3d.off_ds[z].valid_h[0]!=32 || s_d3d.off_ds[z].valid_w[1]) return 4;
    if(!depth_prefix_agrees(z,&checked)) return 5;
    off_ds_mark_clear(&s_d3d.off_ds[z],&nested,1);    /* not a superset: prefix unchanged */
    if(s_d3d.off_ds[z].valid_w[0]!=64 || s_d3d.off_ds[z].valid_h[0]!=32 || !depth_prefix_agrees(z,&checked)) return 6;
    /* Reuse within the allocation keeps storage, bits and prefix together. */
    if(off_ds_get(0x100000,48,48,1,1024)!=z || off_ds_get(0x100000,96,96,1,1024)!=z ||
       s_d3d.off_ds[z].allocation_w!=aw || s_d3d.off_ds[z].valid_w[0]!=64 || !depth_prefix_agrees(z,&checked)) return 7;
    off_ds_mark_clear(&s_d3d.off_ds[z],&grow,2);
    if(s_d3d.off_ds[z].valid_w[1]!=96 || s_d3d.off_ds[z].valid_h[1]!=96 || !depth_prefix_agrees(z,&checked)) return 8;
    if(wrong) {
        s_d3d.off_ds[z].valid_w[0]=96;s_d3d.off_ds[z].valid_h[0]=64; /* claims the unset rows */
        return depth_prefix_agrees(z,&checked)?9:1;
    }
    /* Recreation (a layout change before any write) starts with no prefix. */
    if(off_ds_get(0x100000,96,96,2,1024)!=z || s_d3d.off_ds[z].samples!=2 ||
       s_d3d.off_ds[z].valid_w[0] || s_d3d.off_ds[z].valid_w[1] || !depth_prefix_agrees(z,&checked) ||
       off_ds_initialized(&s_d3d.off_ds[z],0,0,0,1,1)) return 10;
    release_depth(z);release_depth(z+MAX_OFF_DS);
    if(off_ds_find(0x100000)>=0 || s_d3d.off_ds[z].valid_bits || s_d3d.off_ds[z].valid_w[0]) return 11;
    printf("depth prefix: %u rectangles agree with the bitmap across holes, reuse and recreation\n",checked);
    return 0;
}

static int release_filter_check(void)
{
    ReleaseBounds bounds={0};
    QueuedRelease list[4];
    u32 count=0;
    const int poll=RSX_FINISH_MAIN|RSX_FINISH_NO_REPORTS;
    append_release(list,&count,&bounds,(QueuedRelease){0x10000,0,1,QUEUED_REPORT});
    append_release(list,&count,&bounds,(QueuedRelease){0x20000,1,0,QUEUED_RELEASE});
    if(may_observe_release(&bounds,poll,0,0) ||
       !may_observe_release(&bounds,RSX_FINISH_MAIN,0x10000,4) ||
       !may_observe_release(&bounds,RSX_FINISH_NO_REPORTS,0x20000,4)) return 0;
    append_release(list,&count,&bounds,(QueuedRelease){0x30000,2,1,QUEUED_RELEASE});
    if(!may_observe_release(&bounds,poll,0,0)) return 0;
    count=0;
    append_release(list,&count,&bounds,(QueuedRelease){0x10000,0,1,QUEUED_REPORT});
    if(may_observe_release(&bounds,poll,0,0)) return 0;
    append_release(list,&count,&bounds,(QueuedRelease){0x40000,4,1,QUEUED_COPY});
    return may_observe_release(&bounds,poll|RSX_FINISH_COPIES,0x40000,4);
}

/* Up to BATCH_RELEASES texture-read releases share a batch and publish in FIFO order,
 * repeated stores to one label included, only after the batch fence. */
static int release_batches(int wrong)
{
    if(!release_filter_check()) return 65;
    zcull_probe_scene(probe_emit,local_word,0x80000);
    method(NV4097_SET_DEPTH_TEST_ENABLE,0);
    const u32 label=(u32)(uintptr_t)cellGcmGetLabelAddress(9),other=label+16;
    word(label,0);word(other,0);
    method(0x1A4,0x66606660);
    const u64 frames=s_d3d.frame_count;
    for(u32 i=1;i<BATCH_RELEASES;++i) {
        draw();
        method(0x1D6C,i&1?0x90:0xA0);
        if(!rsx_queue_texture_release(&state,i)) return 3;
    }
    if(s_d3d.open_bounds.first!=label || s_d3d.open_bounds.end!=(u64)other+4 ||
       !may_observe_release(&s_d3d.open_bounds,0,other+3,1) ||
       !may_observe_release(&s_d3d.open_bounds,0,0,0)) return 63;
    if(s_d3d.frame_count!=frames || s_d3d.draw_count!=BATCH_RELEASES-1 || s_d3d.open_releases!=BATCH_RELEASES-1 ||
       guest_word(label) || guest_word(other)) return 4;
    /* A release that observes no new draw still follows the earlier ones;
     * the last that fits ends the batch: one submission, nothing visible yet. */
    method(0x1D6C,0xA0);
    if(!rsx_queue_texture_release(&state,BATCH_RELEASES)) return 5;
    const u32 slot=previous_slot();
    if(s_d3d.frame_count!=frames+1 || s_d3d.draw_count || s_d3d.open_releases ||
       s_d3d.batches[slot].releases!=BATCH_RELEASES || guest_word(label) || guest_word(other)) return 6;
    if(wrong) { /* publishing in reverse leaves the first stores last */
        QueuedRelease* q=s_d3d.batches[slot].release;
        for(u32 i=0,n=BATCH_RELEASES;i<n/2;++i) { const QueuedRelease t=q[i];q[i]=q[n-1-i];q[n-1-i]=t; }
    }
    /* Never waits: the fence signals the event, then the completed batch
     * publishes on the next call. */
    const HANDLE wake=CreateEventA(NULL,FALSE,FALSE,NULL);
    if(!wake) return 7;
    int pending=s_d3d12_backend.publish_releases(NULL,wake);
    if(pending && WaitForSingleObject(wake,5000)!=WAIT_OBJECT_0) return 8;
    if(pending) pending=s_d3d12_backend.publish_releases(NULL,wake);
    CloseHandle(wake);
    if(pending || s_d3d.batches[slot].releases || s_d3d.batches[slot].fence) return 9;
    if(guest_word(label)!=BATCH_RELEASES-1 || guest_word(other)!=BATCH_RELEASES) {
        fprintf(stderr,"release order label=%u other=%u\n",guest_word(label),guest_word(other));
        return 1;
    }
    /* An observer of one label retires only through the batch holding it:
     * the later, still unencoded release stays pending. */
    draw();method(0x1D6C,0x90);
    if(!rsx_queue_texture_release(&state,100)) return 10;
    if(!s_d3d12_backend.publish_releases(NULL,NULL) && guest_word(label)!=100) return 11;
    draw();method(0x1D6C,0xA0);
    if(!rsx_queue_texture_release(&state,200)) return 12;
    s_d3d12_backend.finish_releases(NULL,0,label,4);
    if(guest_word(label)!=100 || guest_word(other)!=BATCH_RELEASES || s_d3d.open_releases!=1 || s_d3d.draw_count!=1) return 13;
    s_d3d12_backend.finish_releases(NULL,0,other,4);
    if(guest_word(other)!=200 || s_d3d.open_releases || s_d3d.draw_count ||
       s_d3d12_backend.releases_outstanding(NULL)) return 14;
    /* Without new draws a release joins the newest batch, or is refused
     * for the caller's synchronous store once that batch has retired. */
    draw();method(0x1D6C,0x90);
    if(!rsx_queue_texture_release(&state,300) || !s_d3d12_backend.publish_releases(NULL,NULL) &&
       guest_word(label)!=300) return 15;
    s_d3d12_backend.finish_releases(NULL,0,0,0);
    if(guest_word(label)!=300 || rsx_queue_texture_release(&state,301)) return 16;
    /* Only the newest queued store of a label can answer a wait for it, whether
     * its draws are encoded or not; one already published cannot. */
    const rsx_backend* b=&s_d3d12_backend;
    if(b->release_ahead(NULL,label,300)) return 17;
    for(u32 i=0;i<2;++i) {
        draw();method(0x1D6C,0x90);
        if(!rsx_queue_texture_release(&state,400+i)) return 18;
        if(!b->release_ahead(NULL,label,400+i) || b->release_ahead(NULL,label,401-i) || b->release_ahead(NULL,label,300) ||
           b->release_ahead(NULL,other,400+i) || guest_word(label)!=300) return 19;
        if(!i && (!b->flush(NULL) || s_d3d.draw_count || s_d3d.open_releases)) return 20;
        if(!i && s_d3d.batches[previous_slot()].releases!=1) return 21;
    }
    b->finish_releases(NULL,0,0,0);
    if(guest_word(label)!=401 || b->release_ahead(NULL,label,401)) return 22;
    /* A flip leaves only the host's presentation queued: a release after it is
     * stored at once, and the next draws still wait for that presentation. */
    s_d3d.queue_dirty=QUEUE_SCANOUT;
    if(!rsx_queue_texture_release(&state,500) || guest_word(label)!=500 || s_d3d.queue_dirty!=QUEUE_SCANOUT) return 23;
    s_d3d.queue_dirty=QUEUE_PRESENT;
    if(rsx_queue_texture_release(&state,501) || guest_word(label)!=500) return 24;
    draw();
    if(!rsx_queue_texture_release(&state,502)) return 25;
    b->finish_releases(NULL,0,0,0);
    if(guest_word(label)!=502 || s_d3d.queue_dirty) return 26;
    /* Behind a full list, completions without draws still join the submitted
     * batch until its room ends. The gate keeps the GPU from finishing first. */
    ID3D12Fence* gate=NULL;
    if(FAILED(s_d3d.device->lpVtbl->CreateFence(s_d3d.device,0,D3D12_FENCE_FLAG_NONE,&IID_ID3D12Fence,(void**)&gate)) ||
       FAILED(s_d3d.cmd_queue->lpVtbl->Wait(s_d3d.cmd_queue,gate,1))) return 27;
    int joined=1;
    for(u32 i=0;i<BATCH_ROOM;++i) {
        if(i<BATCH_RELEASES) draw();
        joined&=rsx_queue_texture_release(&state,600+i);
    }
    const u32 held=s_d3d.batches[previous_slot()].releases;
    const int refused=!rsx_queue_texture_release(&state,900),early=guest_word(label)!=502;
    if(FAILED(gate->lpVtbl->Signal(gate,1))) return 28;
    b->finish_releases(NULL,0,0,0);
    gate->lpVtbl->Release(gate);
    if(!joined || held!=BATCH_ROOM || !refused || early || guest_word(label)!=600+BATCH_ROOM-1) return 29;
    puts("texture releases: a full list per batch, published in FIFO order after the fence, ranged observers split only their batch");
    return 0;
}

/* One FIFO pass of ZPASS work into main-memory reports at IO `io`: repeated
 * reports, a reset between draws, uncounted and zero-sample draws, a reused
 * address, a report and a reset with no draw between, then 4x MSAA. */
#define QUEUE_REPORTS 8u
extern void cellGcm_set_report_deferrable(int (*)(uint32_t));
static int report_signals_tasks(uint32_t address) { (void)address; return 0; }
static void report_queue_pass(u32 io)
{
    const u32 r=0x01000000u|io;
    fifo_emit(0x210,0);fifo_emit(0x214,0x100000);
    fifo_emit(NV4097_SET_SURFACE_FORMAT,0x148);fifo_emit(NV4097_SET_SURFACE_PITCH_A,256);
    fifo_emit(NV4097_SET_SURFACE_PITCH_Z,256);fifo_emit(NV4097_SET_ANTI_ALIASING_CONTROL,0xFFFF0000u);
    fifo_emit(0xA74,1);fifo_emit(0xA70,0);fifo_emit(0xA6C,0x201);fifo_emit(0x1D8C,0xFFFFFF00);fifo_emit(0x1D94,0xF3);
    /* A non-incrementing packet can change the DMA target twice on
     * the captured line. The last write must direct all reports to main. */
    word(0x10000000u+fifo_size,0x40080000u|0x1A8u);
    word(0x10000004u+fifo_size,0x66626660u);
    word(0x10000008u+fifo_size,0xFEED0001u);
    fifo_size+=12;
    fifo_emit(0x17C8,1);fifo_emit(0x17CC,1);
    probe_draw(fifo_emit);fifo_emit(0x1800,r);                                  /* 0: 4096, later reused */
    probe_draw(fifo_emit);fifo_emit(0x1800,r+16);                               /* 1: 8192 */
    probe_draw(fifo_emit);fifo_emit(0x17C8,1);probe_draw(fifo_emit);fifo_emit(0x1800,r+32); /* 2: 4096 */
    fifo_emit(0x17CC,0);probe_draw(fifo_emit);fifo_emit(0x1800,r+48);fifo_emit(0x17CC,1); /* 3: 4096 */
    fifo_emit(0xA6C,0x200);probe_draw(fifo_emit);fifo_emit(0x1800,r+64);fifo_emit(0xA6C,0x201); /* 4: 4096 */
    probe_draw(fifo_emit);fifo_emit(0x1800,r);                                  /* 0: 8192 */
    fifo_emit(0x1800,r+80);                                                     /* 5: 8192 */
    fifo_emit(0x17C8,1);fifo_emit(0x1800,r+96);                                 /* 6: 0 */
    fifo_emit(0x210,0x40000);fifo_emit(0x214,0x140000);
    fifo_emit(NV4097_SET_SURFACE_FORMAT,0x4148);fifo_emit(NV4097_SET_SURFACE_PITCH_A,512);
    fifo_emit(NV4097_SET_SURFACE_PITCH_Z,512);fifo_emit(NV4097_SET_ANTI_ALIASING_CONTROL,0xFFFF0001u);
    fifo_emit(0xA74,0);probe_draw(fifo_emit);fifo_emit(0x1800,r+112);           /* 7: 16384 */
    word(cellGcm_control_guest_addr(),fifo_size);cellGcm_rsx_process_fifo();
}

/* Queued reports against the blocking method on the same FIFO pass. */
static int report_queue_matches_blocking(int wrong)
{
    if (cellGcm_syscall_bringup(0x200000) != 0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE) ||
        !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE + 0x40, VM_RSX_CONTEXT_BASE + 0x200000)) return 3;
    if (vm_commit(0x10100000, 0x100000)) return 4;
    cellGcm_syscall_iomap(0x10100000,0x100000,0x100000);
    memset(vm_base+0x10100000,0xA5,0x200);
    zcull_probe_scene(fifo_emit,local_word,0);
    const u64 queued_start=s_d3d.frame_count;
    report_queue_pass(0x100000);
    const u64 queued_frames=s_d3d.frame_count-queued_start;
    await_queued_completions();
    if(queued_completions()) return 6;
    rsx_backend* backend=rsx_get_backend();
    int (*queue)(void*,u32,u32,u32,int)=backend->queue_report;
    backend->queue_report=NULL;
    const u64 blocking_start=s_d3d.frame_count;
    report_queue_pass(0x100100);
    const u64 blocking_frames=s_d3d.frame_count-blocking_start;
    backend->queue_report=queue;
    static const u32 expected[QUEUE_REPORTS]={8192,8192,4096,4096,4096,8192,0,16384};
    static const u32 order[QUEUE_REPORTS-1]={1,2,3,4,0,5,6};
    for(u32 run=0;run<2;++run) {
        u64 previous=0;
        for(u32 n=0;n<QUEUE_REPORTS;++n) {
            const u32 i=n<QUEUE_REPORTS-1?order[n]:7,at=0x10100000+run*0x100+i*16;
            const u64 stamp=(u64)guest_word(at)<<32|guest_word(at+4);
            /* The wrong oracle compares each report with its successor. */
            const u32 value=guest_word(at+8),blocking=guest_word(0x10100100+(wrong?(i+1)%QUEUE_REPORTS:i)*16+8);
            if(!stamp || stamp<previous || guest_word(at+12) || value!=blocking) {
                fprintf(stderr,"report %u run %u value=%u blocking=%u stamp=%llu previous=%llu\n",
                    i,run,value,blocking,(unsigned long long)stamp,(unsigned long long)previous);
                return 1;
            }
            if(value!=expected[i]) return 7;
            previous=stamp;
        }
    }
    /* Reports that SPURS may answer with signals stay on the blocking path. */
    cellGcm_set_report_deferrable(report_signals_tasks);
    const u64 coordinated_start=s_d3d.frame_count;
    report_queue_pass(0x100000);
    await_queued_completions();
    const u64 coordinated_frames=s_d3d.frame_count-coordinated_start;
    cellGcm_set_report_deferrable(NULL);
    for(u32 i=0;i<QUEUE_REPORTS;++i) if(guest_word(0x10100008+i*16)!=guest_word(0x10100108+i*16)) return 9;
    fprintf(stderr,"[report-queue] submissions queued=%llu blocking=%llu coordinated=%llu\n",
        (unsigned long long)queued_frames,(unsigned long long)blocking_frames,(unsigned long long)coordinated_frames);
    if(queued_frames>2 || blocking_frames<QUEUE_REPORTS || coordinated_frames<QUEUE_REPORTS-2) return 8; /* two follow no draw */
    puts("ZPASS reports: queued values, resets, switches, reuse and 4x MSAA match the blocking method in fewer submissions");
    return 0;
}

/* A queued report ends its batch only for a primitive whose main-memory
 * vertex array reads it; another main array keeps the batch open. */
static int report_vertex_reads(int wrong)
{
    if (cellGcm_syscall_bringup(0x200000) != 0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE) ||
        !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE + 0x40, VM_RSX_CONTEXT_BASE + 0x200000)) return 3;
    if (vm_commit(0x10100000, 0x100000)) return 4;
    cellGcm_syscall_iomap(0x10100000,0x100000,0x100000);
    zcull_probe_scene(probe_emit,local_word,0x80000);
    method(NV4097_SET_DEPTH_TEST_ENABLE,0);
    memcpy(vm_base+0x10100400,vm_base+fixture_local+0xA0000,128);
    memcpy(vm_base+0x101001E0,vm_base+fixture_local+0xA0000,128);
    memset(vm_base+0x10100200,0xA5,16); /* the report's bytes, read as vertex data */
    if(!s_d3d12_backend.queue_report(NULL,0x17CC,1,0,0) || !s_d3d12_backend.queue_report(NULL,0x17C8,1,0,0) &&
       s_d3d.report_value) return 5;
    s_d3d12_backend.finish_releases(NULL,0,0,0);
    /* A report with no draw to follow and an idle queue takes a batch of its own. */
    memset(vm_base+0x10100300,0xA5,16);
    const u64 frames=s_d3d.frame_count;
    if(!s_d3d12_backend.queue_report(NULL,0x1800,0x01100300,0x10100300,1) || s_d3d.frame_count!=frames+1 ||
       s_d3d.open_releases) return 9;
    s_d3d12_backend.finish_releases(NULL,0,0,0);
    if(guest_word(0x10100308) || guest_word(0x1010030C) || !guest_word(0x10100300) && !guest_word(0x10100304) ||
       guest_word(0x10100300)==0xA5A5A5A5u) return 10;
    draw();
    if(!s_d3d12_backend.queue_report(NULL,0x1800,0x01100200,0x10100200,1) || s_d3d.open_releases!=1) return 6;
    /* Two reads enclose a queued report without touching any of its bytes. */
    static rsx_state gap;
    for(unsigned i=0;i<2;++i) {
        gap.vertex_attribs[i]=state.vertex_attribs[3];
        gap.vertex_attribs[i].enabled=1;
        gap.vertex_attribs[i].type=RSX_VTX_TYPE_FLOAT;
        gap.vertex_attribs[i].size=4;
        gap.vertex_attribs[i].stride=16;
        gap.vertex_attribs[i].frequency=1;
        gap.vertex_attribs[i].offset=i?0x80100210:0x801001E0;
    }
    rsx_observe_vertices(&gap,0,2);
    if(s_d3d.open_releases!=1 || guest_word(0x10100208)!=0xA5A5A5A5) return 71;
    method(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET+12,0x80100410);       /* [0x10100410, 0x10100480) */
    draw();
    if(s_d3d.open_releases!=1 || s_d3d.draw_count!=2 || guest_word(0x10100208)!=0xA5A5A5A5) return 7;
    method(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET+12,0x801001F0);       /* covers the report */
    draw();
    const int published=guest_word(0x10100208)==4096 && !guest_word(0x1010020C) && guest_word(0x10100200);
    if(wrong?published:!published) {
        fprintf(stderr,"report value=%08X pad=%08X open=%u draws=%u\n",guest_word(0x10100208),
            guest_word(0x1010020C),s_d3d.open_releases,s_d3d.draw_count);
        return 1;
    }
    if(s_d3d.open_releases || s_d3d.draw_count!=1) return 8;
    s_d3d12_backend.finish_releases(NULL,0,0,0);
    puts("main vertex arrays: only a read of the queued report ends its batch before the primitive");
    return 0;
}

/* Inline transfers to main memory behind queued releases: a patched fragment
 * constant and stored vertices serve the next draw before they are visible. */
static void inline_store(u32 io,const u32* words,u32 count)
{
    fifo_emit(0x630C,io);fifo_emit(0xA304,0);
    word(0x10000000u+fifo_size,count<<18|0xA400u);
    for(u32 i=0;i<count;++i) word(0x10000004u+fifo_size+i*4,words[i]);
    fifo_size+=4+count*4;
}
static void inline_store_pass(void)
{
    static const u32 rgb[4]={0x3f800000u,0,0,0x3f800000u};
    u32 quad[32];
    for(u32 i=0;i<32;++i) quad[i]=guest_word(0xC00A0000u+i*4);
    memset(vm_base+0x10120000,0,sizeof quad);
    rsx_test_fp_instr(vm_base+0x10110000,RSX_TEST_FP_OPC(RSX_TEST_FP_OP_MOV)|RSX_TEST_FP_MASK_XYZW|RSX_TEST_FP_END,
                      2u|RSX_TEST_FP_SWZ_IDENT);
    for(u32 c=0;c<4;++c) rsx_test_fp_put_word(vm_base+0x10110010+4*c,rgb[c]);
    fifo_emit(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET,0xA0000);
    fifo_emit(NV4097_SET_SHADER_PROGRAM,0x110002);
    fifo_emit(0x6188,0xFEED0001u);fifo_emit(0x6300,0xBu);fifo_emit(0x6304,0x10001000u);
    fifo_emit(0xA000,0x31337808u);fifo_emit(0xA300,4);
    for(u32 i=0;i<4;++i) {
        fifo_emit(NV4097_SET_SURFACE_COLOR_AOFFSET,0x80000+i*0x10000);
        if(i==3) {
            inline_store(0x120000,quad,32);
            fifo_emit(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET,0x80120000u);
        }
        probe_draw(fifo_emit);
        fifo_emit(0x1D6C,0x90);fifo_emit(0x1D70,i+1);
        /* Red, green, blue, then green again: the halves of a word are swapped. */
        u32 next[4];
        for(u32 c=0;c<4;++c) {
            const u32 value=c==3 || c==(i==1?2u:1u)?0x3f800000u:0;
            next[c]=value>>16|value<<16;
        }
        if(i!=3) inline_store(0x110010,next,4);
    }
    word(cellGcm_control_guest_addr(),fifo_size);cellGcm_rsx_process_fifo();
}
static int inline_stores(int wrong)
{
    if (cellGcm_syscall_bringup(0x200000) != 0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE) ||
        !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE + 0x40, VM_RSX_CONTEXT_BASE + 0x200000)) return 3;
    if (vm_commit(0x10100000, 0x100000)) return 4;
    cellGcm_syscall_iomap(0x10100000,0x100000,0x100000);
    zcull_probe_scene(fifo_emit,local_word,0x80000);
    fifo_emit(NV4097_SET_DEPTH_TEST_ENABLE,0);fifo_emit(0x1A4,0x66606660);
    rsx_backend* backend=rsx_get_backend();
    int (*queue)(void*,u32,const u8*,u32)=backend->queue_main_store;
    u64 frames[2];
    for(u32 run=0;run<2;++run) {
        backend->queue_main_store=run?NULL:queue;
        const u64 start=s_d3d.frame_count;
        inline_store_pass();
        frames[run]=s_d3d.frame_count-start;
        await_queued_completions();
        if(rsx_queued_stores || queued_completions()) return 5;
        static const u8 expected[4][3]={{255,0,0},{0,255,0},{0,0,255},{0,255,0}};
        for(u32 i=0;i<4;++i) {
            u8 p[4];
            if(!texture_pixel(0x80000+i*0x10000,p)) return 6;
            if(memcmp(p,expected[wrong?(i+1)&3:i],3)) {
                fprintf(stderr,"run %u target %u: %u,%u,%u\n",run,i,p[0],p[1],p[2]);
                return 1;
            }
        }
        if(guest_word(0x10120000)!=guest_word(0xC00A0000u) || guest_word(0x10110014)!=0x00003f80u) return 7;
    }
    backend->queue_main_store=queue;
    fprintf(stderr,"[inline-stores] submissions queued=%llu blocking=%llu\n",(unsigned long long)frames[0],(unsigned long long)frames[1]);
    if(frames[0]>=frames[1]) return 8;
    /* The store lies between two releases and reaches memory with them. */
    zcull_probe_scene(probe_emit,local_word,0x80000);
    method(NV4097_SET_DEPTH_TEST_ENABLE,0);method(0x1A4,0x66606660);method(0x1D6C,0x90);
    const u32 label=(u32)(uintptr_t)cellGcmGetLabelAddress(9),at=0x10130000;
    const u8 first[16]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16},second[4]={0xA1,0xA2,0xA3,0xA4};
    memset(vm_base+at-16,0xEE,64);
    if(queue(NULL,at,first,16)) return 9; /* nothing to follow */
    draw();
    if(!rsx_queue_texture_release(&state,70) || !queue(NULL,at,first,16) || !queue(NULL,at+4,second,4) ||
       !rsx_queue_texture_release(&state,71) || !queue(NULL,at+32,second,4)) return 10;
    if(s_d3d.open_releases!=4 || s_d3d.open_release[0].kind!=QUEUED_RELEASE || s_d3d.open_release[1].kind!=QUEUED_STORES ||
       s_d3d.open_release[1].value!=2 || s_d3d.open_release[2].kind!=QUEUED_RELEASE || s_d3d.open_release[3].value!=1 ||
       rsx_queued_stores!=3) return 11;
    u8 copy[24];memcpy(copy,vm_base+at-8,24);
    static const u8 merged[24]={0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,0xEE,1,2,3,4,0xA1,0xA2,0xA3,0xA4,9,10,11,12,13,14,15,16};
    if(!backend->forward_stores(NULL,at-8,copy,24) || memcmp(copy,merged,24) || backend->forward_stores(NULL,at+16,NULL,16)) return 12;
    /* A forwarded or unrelated read leaves them queued; any other waits. */
    backend->finish_releases(NULL,RSX_FINISH_MAIN|RSX_FINISH_FORWARDED,at,16);
    backend->finish_releases(NULL,RSX_FINISH_MAIN|RSX_FINISH_NO_REPORTS,0,0);
    backend->finish_releases(NULL,0,at+16,16);
    if(s_d3d.open_releases!=4 || guest_word(at)!=0xEEEEEEEEu || guest_word(label)==70) return 13;
    backend->finish_releases(NULL,0,at+15,1);
    if(s_d3d.draw_count || rsx_queued_stores || guest_word(label)!=71 || memcmp(vm_base+at-8,merged,24) ||
       guest_word(at+32)!=0xA1A2A3A4u) return 14;
    /* One store seen through two mappings: a reader forwards the addresses the
     * store names, and waits when its range also reaches the other view. */
    const guest_shared_id shared=guest_shared_create(0x100000);
    const u32 view=0x50000000,other=0x50100000;
    if(!shared || !guest_process_map_shared(shared,view,0,0x100000) || !guest_process_map_shared(shared,other,0,0x100000)) return 19;
    static const struct { u32 start,bytes; int waits; } reads[]={
        {0x50000000,0x20000,0},{0x50010004,8,0},{0x5010F000,0x1000,0},{0x50110008,4,1},{0x50010000,0x100010,1},{0x50008000,0x100000,0}};
    for(u32 i=0;i<sizeof reads/sizeof *reads;++i) {
        draw();
        if(!rsx_queue_texture_release(&state,80+i) || !queue(NULL,view+0x10000,first,16)) return 20;
        backend->finish_releases(NULL,RSX_FINISH_MAIN|RSX_FINISH_FORWARDED,reads[i].start,reads[i].bytes);
        if((rsx_queued_stores==0)!=reads[i].waits) { fprintf(stderr,"shared view read %u\n",i);return 21; }
        backend->finish_releases(NULL,0,0,0);
        if(rsx_queued_stores || memcmp(vm_base+other+0x10000,first,16)) return 22;
        memset(vm_base+view+0x10000,0,16);
    }
    guest_shared_close(shared);
    /* A batch without room for another transfer ends there; none is lost. */
    draw();
    if(!rsx_queue_texture_release(&state,72)) return 15;
    for(u32 i=0;i<BATCH_STORES;++i) {
        u8 value[4]={0,0,(u8)(i>>8),(u8)i};
        if(!queue(NULL,at+(i&1)*4,value,4)) return 16;
    }
    if(s_d3d.draw_count || s_d3d.open_releases) return 17;
    backend->finish_releases(NULL,0,0,0);
    if(rsx_queued_stores || guest_word(at)!=BATCH_STORES-2 || guest_word(at+4)!=BATCH_STORES-1) return 18;
    puts("inline transfers: forwarded to fragment constants and vertices, visible in order with the queued releases");
    return 0;
}

/* A quad over the whole 64x64 target that samples one linear A8R8G8B8 main-memory texture. */
static void main_texture_scene(void)
{
    zcull_probe_scene(probe_emit,local_word,0);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1E0000);
    method(NV4097_SET_DEPTH_TEST_ENABLE,0);
    u8 vp[32];rsx_test_vp_mov_out(vp,0,RSX_TEST_VP_SWZ_IDENT,0,0);
    rsx_test_vp_mov_out(vp+16,3,RSX_TEST_VP_SWZ_IDENT,7,1);
    method(NV4097_SET_TRANSFORM_PROGRAM_LOAD,0);
    for(u32 i=0;i<sizeof vp;i+=4) method(NV4097_SET_TRANSFORM_PROGRAM+i,(u32)vp[i]|(u32)vp[i+1]<<8|(u32)vp[i+2]<<16|(u32)vp[i+3]<<24);
    rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
    for(u32 i=0;i<4;++i) {local_word(0x20010+i*32,0x3EC00000);local_word(0x20014+i*32,0x3EC00000);}
    method(NV4097_SET_TEXTURE_FORMAT,2u|(2u<<4)|(0xA5u<<8)|(1u<<16));
    method(NV4097_SET_TEXTURE_IMAGE_RECT,64u<<16|64u);method(NV4097_SET_TEXTURE_CONTROL3,256);
    method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
    method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);method(NV4097_SET_TEXTURE_FILTER,0x01010000);
}
static int transfer_is(const char* step,u32 r,u32 g,u32 b)
{
    u8 c[4];
    draw();
    if(!d3d12_submit(NULL) || !texture_pixel(0x1E0000,c)) return 0;
    if(abs((int)c[0]-(int)r)<=1 && abs((int)c[1]-(int)g)<=1 && abs((int)c[2]-(int)b)<=1) return 1;
    fprintf(stderr,"%s: %u,%u,%u expected %u,%u,%u\n",step,c[0],c[1],c[2],r,g,b);
    return 0;
}
/* sRGB on the way in (texture ADDRESS bits 20-23) and out (SET_SHADER_PACKER),
 * the blend constant, and the polygon offset. */
static int color_transfer(int wrong)
{
    enum { IO=0x40000,GAMMA=7u<<20 };
    main_texture_scene();
    method(NV4097_SET_SHADER_CONTROL,0);   /* half exports: 32-bit ones bypass the packer */
    rsx_test_fp_put_word(vm_base+0xC0030000u,rsx_fp_read_word(vm_base+0xC0030000u)|0x80u);   /* H0 */
    for(u32 i=0;i<64*64;++i) word(0x10000000u+IO+i*4,0xFF804020);
    method(NV4097_SET_TEXTURE_OFFSET,IO);
    if(!transfer_is("plain",128,64,32)) return 3;
    method(NV4097_SET_TEXTURE_ADDRESS,0x00030303|GAMMA);
    if(!transfer_is("decode",wrong?128:55,13,4)) return wrong?1:4;
    method(NV4097_SET_SHADER_PACKER,1);
    if(!transfer_is("decode and encode",128,64,32)) return 5;
    method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);
    if(!transfer_is("encode",188,137,99)) return 6;
    method(NV4097_SET_SHADER_CONTROL,0x40);
    rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
    if(!transfer_is("32-bit export",128,64,32)) return 7;
    method(NV4097_SET_SHADER_PACKER,0);
    method(NV4097_SET_BLEND_ENABLE,1);method(NV4097_SET_BLEND_EQUATION,0x80068006);
    method(NV4097_SET_BLEND_FUNC_SFACTOR,0x00018001);method(NV4097_SET_BLEND_FUNC_DFACTOR,0);
    method(NV4097_SET_BLEND_COLOR,0x40804020);
    if(!transfer_is("constant colour",64,16,4)) return 8;
    method(NV4097_SET_BLEND_FUNC_SFACTOR,0x00018003);
    if(!transfer_is("constant alpha",32,16,8)) return 9;
    method(NV4097_SET_BLEND_COLOR,0xFFFFFFFF);
    if(!transfer_is("constant changed",128,64,32)) return 10;
    method(NV4097_SET_BLEND_ENABLE,0);
    /* The same depth again passes LESS only once the offset brings it closer. */
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF00);method(NV4097_CLEAR_SURFACE,3);
    method(NV4097_SET_DEPTH_TEST_ENABLE,1);method(NV4097_SET_DEPTH_MASK,1);method(NV4097_SET_DEPTH_FUNC,0x0201);
    if(!transfer_is("depth",128,64,32)) return 11;
    method(NV4097_SET_TEXTURE_ADDRESS,0x00030303|GAMMA);
    scalar(NV4097_SET_POLYGON_OFFSET_SCALE_FACTOR,0);scalar(NV4097_SET_POLYGON_OFFSET_BIAS,-1000);
    if(!transfer_is("offset disabled",128,64,32)) return 12;
    method(NV4097_SET_POLY_OFFSET_FILL_ENABLE,1);
    if(!transfer_is("offset closer",55,13,4)) return 13;
    method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);scalar(NV4097_SET_POLYGON_OFFSET_BIAS,1000);
    if(!transfer_is("offset farther",55,13,4)) return 14;
    /* Beyond the far plane: clipped by default, drawn at the plane when clamped. */
    method(NV4097_SET_DEPTH_TEST_ENABLE,0);
    for(u32 i=0;i<4;++i) local_word(0x20008+i*32,0x40A00000);
    method(NV4097_SET_ZMIN_MAX_CONTROL,1);
    if(!transfer_is("clipped",55,13,4)) return 15;
    method(NV4097_SET_ZMIN_MAX_CONTROL,0x110);
    if(!transfer_is("clamped",128,64,32)) return 16;
    puts("GPU colour transfer: gamma decode, sRGB encode, 32-bit bypass, blend constants, polygon offset, depth clip and clamp");
    return 0;
}
static int reuse_draw(u32 io,u32 expected)
{
    method(NV4097_SET_TEXTURE_OFFSET,io);
    draw();
    if(!d3d12_submit(NULL)) return -1;
    u8 rgba[4];
    if(!texture_pixel(0x1E0000,rgba) || ((u32)rgba[0]<<16|(u32)rgba[1]<<8|rgba[2])!=expected) return -1;
    for(int i=0;i<VP_TEX_SLOTS;++i) if(s_d3d.vp_tex[i].res && s_d3d.vp_tex[i].source_io==io) return i;
    return -1;
}
/* A texture nothing sampled for a while gives its storage to a new one of the
 * same shape; recent ones, and the bytes each address shows, stay as they are. */
static int texture_reuse(int wrong)
{
    enum { A=0x40000,B=0x50000,C=0x60000 };
    main_texture_scene();
    for(u32 i=0;i<64*64;++i) {
        word(0x10000000u+A+i*4,0xFFFF0000);word(0x10000000u+B+i*4,0xFF00FF00);word(0x10000000u+C+i*4,0xFF0000FF);
    }
    const int a=reuse_draw(A,0xFF0000),b=reuse_draw(B,0x00FF00);
    if(a<0 || b<0 || a==b) return 2;
    ID3D12Resource* storage=s_d3d.vp_tex[a].res;
    s_d3d.frame_count+=TEX_IDLE_BATCHES+1u;
    const int c=reuse_draw(C,wrong?0x0000FE:0x0000FF);
    if(c<0) return wrong?1:3;
    if(c!=a || s_d3d.vp_tex[c].res!=storage) return 4;
    if(reuse_draw(B,0x00FF00)!=b) return 5;
    const int again=reuse_draw(A,0xFF0000);
    if(again<0 || again==b || again==c) return 6;
    /* Over the byte limit, the least recently used one leaves first. */
    s_d3d.vp_tex[c].bytes=VP_TEX_BYTES;
    tex_make_room(-1,1);
    if(s_d3d.vp_tex[c].res || !s_d3d.vp_tex[b].res || !s_d3d.vp_tex[again].res) return 7;
    if(reuse_draw(C,0x0000FF)<0 || reuse_draw(B,0x00FF00)!=b || reuse_draw(A,0xFF0000)!=again) return 8;
    puts("GPU texture storage: idle reuse, recent textures kept, old address uploaded again, byte limit drops the oldest");
    return 0;
}
/* A 3D texture is sampled at its third coordinate: slice after slice when
 * linear (rows padded to the pitch), one Morton block when swizzled. */
static int volume_texture(int wrong)
{
    /* More distinct layouts than slots, then visit the same keys in reverse.
     * A direct-mapped lookup must check every field after a collision. */
    rsx_texture_state layout={0};
    if(texture_storage_extent(&layout)!=0) return 70;
    layout.format=(1u<<16)|(0xA5u<<8)|(2u<<4);
    for(u32 pass=0;pass<2;++pass) for(u32 i=1;i<=257;++i) {
        const u32 width=pass?258-i:i;
        layout.image_rect=(width<<16)|8u;
        if(texture_storage_extent(&layout)!=width*8u*4u) return 71;
    }
    layout.image_rect=(8u<<16)|8u;
    layout.control3=(4u<<20)|64u;
    if(texture_storage_extent(&layout)!=512) return 72;
    layout.format|=1u<<4;  /* volume */
    if(texture_storage_extent(&layout)!=2048) return 73;
    layout.control3=(3u<<20)|32u;
    if(texture_storage_extent(&layout)!=768) return 74;
    layout.control3=0;
    layout.format=(2u<<16)|(0x86u<<8)|(2u<<4);  /* DXT1 at 8x8 and 4x4 */
    if(texture_storage_extent(&layout)!=40) return 75;
    layout.format|=4u;
    if(texture_storage_extent(&layout)!=6*128) return 76;
    /* Upload may bind the same source as a single face. Recheck the
     * currently bound local tile even when the mip layout hits. */
    if(texture_layout_bytes(0x86,8,8,1,0,1,0)!=32 ||
       texture_layout_bytes(0x86,8,8,1,0,2,0)!=40 ||
       texture_layout_bytes(0x86,8,8,1,1,2,0)!=768) return 77;
    CellGcmTileInfo* tile=cellGcmGetTileInfo(CELL_GCM_MAX_TILE_COUNT-1);
    const CellGcmTileInfo saved=*tile;
    extern u32 cellGcmResolveLocated(int,u32);
    const u32 base=cellGcmResolveLocated(1,0),off=base+0x140000;
    *tile=(CellGcmTileInfo){0};
    tile->offset=0x140000;tile->size=0x10000;tile->format=7;tile->bound=1;
    const int match=compressed_tile_at(base,off-32,40);
    const int before=compressed_tile_at(base,off-32,32);
    const int after=compressed_tile_at(base,off+0x10000,40);
    tile->tile=1;
    const int main_only=compressed_tile_at(base,off,40);
    tile->tile=0;tile->bound=0;
    const int unbound=compressed_tile_at(base,off,40);
    *tile=saved;
    if(match!=CELL_GCM_MAX_TILE_COUNT-1 || before!=-1 || after!=-1 ||
       main_only!=-1 || unbound!=-1) return 78;
    enum { IO=0x40000,LOCAL=0x160000,W=8,H=8,D=4,PITCH=64 };
    /* Compressed volumes: 4x4 blocks of up to four layers follow each other. */
    rsx_tex_layout dxt;u8 blocks[6*4*8]={0},slice[4*8];u32 at=0;
    rsx_texture_layout(0x86,8,8,&dxt);
    for(u32 group=0;group<6;group+=4) for(u32 i=0;i<4;++i) for(u32 z=group;z<6 && z<group+4;++z,at+=8) blocks[at]=(u8)(z*16+i);
    for(u32 z=0;z<6;++z) {
        const u8* rows=rsx_texture_volume_slice(blocks,8,8,6,z,&dxt,slice);
        for(u32 i=0;i<4;++i) if(rows[i*8]!=z*16+i) return 15;
    }
    main_texture_scene();
    for(u32 i=0;i<4;++i) local_word(0x20018+i*32,0x3F200000);   /* r = 0.625: slice 2 of 4 */
    method(NV4097_SET_TEXTURE_IMAGE_RECT,W<<16|H);
    for(u32 swizzled=0;swizzled<2;++swizzled) for(u32 local=0;local<2;++local) {
        const u32 base=local?0xC0000000u+LOCAL:0x10000000u+IO;
        for(u32 step=0;step<2;++step) {
            /* The second step rewrites the sampled slice alone. */
            for(u32 z=step?2:0;z<(step?3u:(u32)D);++z) for(u32 y=0;y<H;++y) for(u32 x=0;x<W;++x)
                word(base+(swizzled?rsx_swizzle_offset_3d(x,y,z,3,3,2)*4:z*H*PITCH+y*PITCH+x*4),
                     0xFF000000u|(z*64+step*32)<<16|(x*32)<<8|y*16);
            method(NV4097_SET_TEXTURE_OFFSET,local?LOCAL:IO);
            method(NV4097_SET_TEXTURE_CONTROL3,D<<20|(swizzled?0:PITCH));
            method(NV4097_SET_TEXTURE_FORMAT,(local?1u:2u)|(3u<<4)|((swizzled?0x85u:0xA5u)<<8)|(1u<<16));
            if(!transfer_is(swizzled?"swizzled slice":"linear slice",wrong?0:128+step*32,96,48)) return wrong?1:3+(int)(swizzled*4+local*2+step);
        }
    }
    /* Slices rendered as consecutive surfaces and then read as one volume, the
     * sampled one drawn again within the batch and in the next. */
    enum { SLICES=0x100000,SIDE=64 };
    method(NV4097_SET_TEXTURE_OFFSET,SLICES);
    method(NV4097_SET_TEXTURE_IMAGE_RECT,SIDE<<16|SIDE);
    method(NV4097_SET_TEXTURE_CONTROL3,D<<20|SIDE*4);
    method(NV4097_SET_TEXTURE_FORMAT,1u|(3u<<4)|(0xA5u<<8)|(1u<<16));
    for(u32 step=0;step<3;++step) {
        for(u32 z=step?2:0;z<(step?3u:(u32)D);++z) {
            method(NV4097_SET_SURFACE_COLOR_AOFFSET,SLICES+z*SIDE*SIDE*4);
            method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF000000u|(z*64+step*16)<<16|0x4020);
            method(NV4097_CLEAR_SURFACE,0xF0);
        }
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1E0000);
        if(!step) { draw();continue; }
        if(!transfer_is("rendered slice",wrong?0:128+step*16,64,32)) return 12+(int)step;
    }
    /* The same bytes bound as a 2D image are its first slice again. */
    method(NV4097_SET_TEXTURE_IMAGE_RECT,W<<16|H);
    method(NV4097_SET_TEXTURE_FORMAT,2u|(2u<<4)|(0x85u<<8)|(1u<<16));
    method(NV4097_SET_TEXTURE_OFFSET,IO);
    for(u32 y=0;y<H;++y) for(u32 x=0;x<W;++x) word(0x10000000u+IO+rsx_swizzle_offset(x,y,3,3)*4,0xFF102030);
    if(!transfer_is("2D image",16,32,48)) return 11;
    puts("3D textures: linear and swizzled, main and local, sampled at r, one slice rewritten, and rendered slices");
    return 0;
}
/* Half registers hold fp16: 1.0004 and 1.0006 land on neighbouring steps. */
static int half_registers(int wrong)
{
    main_texture_scene();
    u8* fp=vm_base+0xC0030000u;
    const float value[4]={1.0004f,1.0006f,1,1},scale[4]={1024,-1024,0,0};
    rsx_test_fp_instr(fp,RSX_TEST_FP_OPC(RSX_TEST_FP_OP_MOV)|RSX_TEST_FP_MASK_XYZW|(wrong?0:0x80u),2u|RSX_TEST_FP_SWZ_IDENT);
    rsx_test_fp_instr(fp+32,RSX_TEST_FP_OPC(4)|RSX_TEST_FP_MASK_XYZW|RSX_TEST_FP_END,(wrong?0:0x100u)|RSX_TEST_FP_SWZ_IDENT);
    rsx_test_fp_put_word(fp+40,2u|RSX_TEST_FP_SWZ(0,0,0,0));
    rsx_test_fp_put_word(fp+44,2u|RSX_TEST_FP_SWZ(1,1,1,1));
    for(u32 i=0;i<4;++i) {
        u32 bits;
        memcpy(&bits,value+i,4);rsx_test_fp_put_word(fp+16+i*4,bits);
        memcpy(&bits,scale+i,4);rsx_test_fp_put_word(fp+48+i*4,bits);
    }
    if(!transfer_is("half registers",0,255,0)) return wrong?1:3;
    puts("fragment half registers: writes round to fp16");
    return 0;
}
/* Passes that test depth EQUAL draw the same triangles through different
 * vertex programs. Their positions agree only while no compiler may fuse or
 * reorder the arithmetic behind them. */
static int position_is_precise(char* hlsl)
{
    ID3DBlob *code=NULL,*text=NULL,*errors=NULL;
    if(FAILED(D3DCompile(hlsl,strlen(hlsl),"vp",NULL,NULL,"main","vs_5_0",0,0,&code,&errors)) ||
       FAILED(D3DDisassemble(code->lpVtbl->GetBufferPointer(code),code->lpVtbl->GetBufferSize(code),0,NULL,&text))) return -1;
    int exact=0,loose=0;
    for(char* line=strtok(text->lpVtbl->GetBufferPointer(text),"\n");line;line=strtok(NULL,"\n")) {
        while(*line==' ') ++line;
        if(!strncmp(line,"mad",3) || !strncmp(line,"dp",2)) ++loose;
        else if(!strncmp(line,"mul",3) || !strncmp(line,"add",3)) *(strstr(line,"[precise")?&exact:&loose)+=1;
    }
    text->lpVtbl->Release(text);code->lpVtbl->Release(code);
    printf("position arithmetic: %d exact, %d free to change\n",exact,loose);
    return exact && !loose;
}
static int position_precision(int wrong)
{
    u8 vp[16];static char hlsl[65536];
    rsx_test_vp_vec_out(vp,7,0,RSX_TEST_VP_SWZ_IDENT,0,1);   /* DP4 o[0], v[0], c[0] */
    u32 d2;memcpy(&d2,vp+8,4);
    rsx_test_put_le32(vp+8,(d2&~(0x1FFFFu<<6))|rsx_test_vp_src(3,0,RSX_TEST_VP_SWZ_IDENT)<<6);
    if(rsx_vp_decompile(vp,sizeof vp,hlsl,sizeof hlsl)<=0) return 3;
    if(wrong) for(char* p=hlsl;(p=strstr(p,"precise "))!=NULL;) memset(p,' ',8);
    const int precise=position_is_precise(hlsl);
    return precise==1?0:precise<0?4:1;
}
/* A short attribute may end exactly at a guest page boundary. Include
 * negative zero, a NaN payload and unaligned, repeated indices. */
/* Compare every state byte, including draw-joining serial and dirty
 * ranges, with individual FIFO words. Exercise misaligned source bytes. */
static int vp_packets(void)
{
    static rsx_state one, many;
    u8 source[1 + 33 * 4], *words=source+1;
    for (u32 i=0;i<33*4;i++) words[i]=(u8)(i*73+47);
    const u32 starts[]={NV4097_SET_TRANSFORM_PROGRAM,NV4097_SET_TRANSFORM_CONSTANT_LOAD,
                        NV4097_SET_TRANSFORM_CONSTANT};
    for(u32 k=0;k<3;k++) for(u32 variant=0;variant<3;variant++) {
        const u32 n=k==1?33:32;
        for(u32 offset=0;offset<(k==1?1:n);++offset) for(u32 count=1;count<=n-offset;count++) {
            const u32 addr=starts[k]+offset*4, load=variant==2?~0u:variant?510:15;
            if(k==1) {
                const u32 be=__builtin_bswap32(load);
                memcpy(words,&be,4);
            }
            memset(&one,0,sizeof one);
            one.transform_constant_load=load;
            one.state_serial=~3u;
            one.vp_ucode_write=variant==2?0xfffffffcu:variant?sizeof(one.vp_ucode)-12:32;
            memcpy(&many,&one,sizeof one);
            for(unsigned pass=0;pass<2;pass++) {
                if(pass) {
                    one.vp_dirty=many.vp_dirty=0;
                    one.vp_ucode_write=many.vp_ucode_write=32;
                }
                if (!rsx_process_vp_run(&many,addr,words,count)) return 1;
                for(u32 i=0;i<count;i++) {
                    u32 word;memcpy(&word,words+i*4,4);
                    if(rsx_process_method(&one,addr+4*i,__builtin_bswap32(word))) return 2;
                }
                if (memcmp(&many,&one,sizeof one)) {
                    fprintf(stderr,"VP mismatch method=%x count=%u pass=%u variant=%u\n",addr,count,pass,variant);
                    return 3;
                }
            }
        }
    }
    if(rsx_process_vp_run(&many,starts[0],words,33) ||
       rsx_process_vp_run(&many,starts[2],words,~0u) ||
       rsx_process_vp_run(&many,starts[2]+1,words,1) ||
       memcmp(&many,&one,sizeof one)) return 4;
    memset(&one,0,sizeof one);
    if(rsx_process_method(&one,NV4097_SET_VERTEX_DATA_ARRAY_FORMAT+15*4,0x201083) ||
       rsx_process_method(&one,NV4097_SET_VERTEX_DATA_ARRAY_OFFSET+15*4,0x80000100u) ||
       rsx_process_method(&one,0x1A00+15*32,0x80001234u) ||
       rsx_process_method(&one,NV4097_SET_TEXTURE_CONTROL3+15*4,0x55) ||
       rsx_process_method(&one,NV4097_SET_TRANSFORM_CONSTANT_LOAD,12) ||
       one.state_serial!=5 || !one.vertex_dirty || !one.texture_dirty ||
       !one.vertex_attribs[15].enabled || one.vertex_attribs[15].offset!=0x80000100u ||
       one.textures[15].offset!=0x1234 || one.textures[15].control3!=0x55 ||
       one.transform_constant_load!=12) return 5;
    return 0;
}

static int vertex_streams(void)
{
    const u32 indices[] = {2, 0, 1, 2};
    const u8 data[] = {0x80,0,0,0, 0x7f,0xc1,0x23,0x45, 0x40,0,0,0, 0xff,0,0,1};
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    u8* pages = VirtualAlloc(NULL, 2*info.dwPageSize, MEM_RESERVE, PAGE_NOACCESS);
    if (!pages || !VirtualAlloc(pages, info.dwPageSize, MEM_COMMIT, PAGE_READWRITE)) return 1;
    for (u32 n=1; n<=6; ++n) {
        const u32 bytes=n>=5 ? 4 : n*4, stride=bytes+1;
        rsx_vertex_stream stream={0};
        stream.slot=7; stream.stride=stride; stream.bytes=(u8)bytes;
        stream.type=n==6 ? RSX_VTX_TYPE_CMP32 : n==5 ? RSX_VTX_TYPE_UNORM8 : RSX_VTX_TYPE_FLOAT;
        stream.components=(u8)(n==6 ? 1 : n==5 ? 4 : n);
        u8* base=pages+info.dwPageSize-2*stride-bytes;
        for(u32 i=0;i<3;++i) {
            memcpy(base+i*stride,data,bytes);
            base[i*stride+3]=(u8)i;
            if(n==6) {
                /* Minimum and maximum signed fields, and minus one. */
                const u32 words[] = {0x80200400u, 0x7FDFFBFFu, 0xFFFFFFFFu};
                const u32 be=__builtin_bswap32(words[i]);
                memcpy(base+i*stride,&be,4);
            }
        }
        float out[4][RSX_MAX_VERTEX_ATTRIBS][4], expected[4][RSX_MAX_VERTEX_ATTRIBS][4];
        memset(out,0x55,sizeof out);
        memcpy(expected,out,sizeof out);
        for (u32 i=0;i<4;++i)
            if(!rsx_vertex_decode_element(stream.type,stream.components,base+indices[i]*stride,expected[i][7])) return 2;
        if(!rsx_decode_stream(&stream,base,indices,4,out) || memcmp(out,expected,sizeof out)) return 3;

        /* Cross group boundaries, change every source index between groups,
         * and check both disabled registers and the short final group. */
        rsx_fetch_job job={0};
        u8 packet[RSX_FETCH_ELEMENTS+1][sizeof job.registers];
        job.dst=(u8*)packet; job.count=RSX_FETCH_ELEMENTS;
        job.streams=1; job.stream[0]=stream; job.base[0]=base;
        memset(job.registers,0x55,sizeof job.registers);
        memset(packet,0xcc,sizeof packet);
        for (u32 i=0;i<job.count;++i) job.elements[i]=i%3;
        rsx_fetch_run(&job);
        for (u32 i=0;i<job.count;++i)
            if(memcmp(packet[i],expected[(i+1)%3],sizeof packet[i])) return 4;
        for (u32 i=0;i<sizeof packet[0];++i)
            if(packet[job.count][i]!=0xcc) return 5;
        /* Eight nonconsecutive attributes, with one decoded and seven
         * register values. Exercise the last slot and a partial group. */
        for(u32 k=0;k<16;++k) for(u32 c=0;c<4;++c) job.registers[k][c]=k*17+c;
        memset(packet,0xcc,sizeof packet);
        fetch_packed(&job,0xc1b5);
        for(u32 i=0;i<job.count;++i){
            u32 n=0;
            for(u32 k=0;k<16;++k) if(0xc1b5&(1u<<k)){
                const float* q=k==7?expected[(i+1)%3][7]:job.registers[k];
                if(memcmp(job.dst+i*128+n*16,q,16)) return 6;
                ++n;
            }
        }
        if(job.dst[job.count*128]!=0xcc) return 7;
        u8 single[128];
        pack_vertex(single,job.registers,0xc135);
        memset(packet,0xcc,sizeof packet);
        fetch_packed(&job,0xc135);
        for (u32 i=0;i<job.count;++i)
            if (memcmp(job.dst+i*128,single,sizeof single)) return 8;
    }
    VirtualFree(pages,0,MEM_RELEASE);
    return 0;
}

static int vp_constant_blocks_test(void)
{
    extern int rsx_vp_decompile_blocks(const u8*, u32, char*, u32, u64*);
    static char hlsl[262144];
    /* All three source slots, first/last bank blocks and address indexing. */
    u32 words[12] = {
        0, 1u<<22, 3u<<23, 15u<<13,
        0, (2u<<22)|(40u<<12), 3u<<6, 15u<<13,
        0, (4u<<22)|(511u<<12), 0, (3u<<21)|(15u<<13)|1
    };
    u64 blocks;
    if (rsx_vp_decompile_blocks((const u8*)words,sizeof words,hlsl,sizeof hlsl,&blocks)<=0 ||
        blocks!=(UINT64_C(1)|(UINT64_C(1)<<5)|(UINT64_C(1)<<63))) return 1;
    words[7]|=2;
    if (rsx_vp_decompile_blocks((const u8*)words,sizeof words,hlsl,sizeof hlsl,&blocks)<=0 ||
        blocks!=UINT64_MAX) return 2;
    /* A guard block on each side catches stores off either end. */
    u8 bank[8192], out[8192+256];
    for (unsigned i=0;i<sizeof bank;++i) bank[i]=(u8)(i*23+(i>>7));
    u64 mask = 1;
    for (unsigned trial=0;trial<1024;++trial) {
        if (trial==0) mask=0;
        else if (trial==1) mask=UINT64_MAX;
        else if (trial<66) mask=UINT64_MAX << (trial-2);
        else mask=mask*UINT64_C(6364136223846793005)+1;
        memset(out,0xcd,sizeof out);
        vp_copy_blocks((char*)out+128,bank,mask);
        for (unsigned i=0;i<sizeof out;++i) {
            unsigned j=i-128;
            if (out[i]!=(j<sizeof bank && ((mask>>(j/128))&1) ? bank[j] : 0xcd)) return 3;
        }
    }
    /* A later state change must not touch the preceding draw. A full
     * diagnostic snapshot and the primary VS still need all 512 slots. */
    static rsx_state state;
    static float upload[3][VP_CB_STRIDE/sizeof(float)];
    D3D12DrawRecord draw={0};
    memset(upload,0xcd,sizeof upload);
    memcpy(state.vertex_constants,bank,sizeof bank);
    state.viewport_scale[2]=0.25f;
    s_d3d.current_rsx_state=&state;
    s_d3d.vp_cb_mapped=upload;
    s_d3d.vp_vs_n=1;
    s_d3d.vp_vs[0].constant_blocks=UINT64_C(1)<<63;
    vp_record_cb(0,0,&draw);
    memset(state.vertex_constants,0xa1,sizeof bank);
    state.viewport_scale[2]=0.5f;
    s_d3d.vp_full_snapshot=1;
    vp_record_cb(1,0,&draw);
    s_d3d.vp_full_snapshot=0;
    vp_record_cb(2,-1,&draw);
    const u8* prior=(const u8*)upload[0];
    if (prior[0]!=0xcd || prior[8063]!=0xcd || memcmp(prior+8064,bank+8064,128) ||
        memcmp(upload[1],state.vertex_constants,sizeof bank) || memcmp(upload[2],upload[1],sizeof bank) ||
        upload[0][512*4+2]!=0.25f || upload[1][512*4+2]!=0.5f) return 5;
    s_d3d.vp_vs_n=VP_VS_CACHE+2;
    for (int i=0;i<s_d3d.vp_vs_n;++i) s_d3d.vp_vs[i].constant_blocks=(u64)i;
    /* A later upload can replace a program at the same address, and
     * trimming the compiled programs moves the surviving slots. */
    state.vp_ucode_bytes=32;
    state.vp_ucode[12]=state.vp_ucode[28]=1;
    state.vp_ucode[16]=7;
    s_d3d.vp_vs[2].hash=vp_hash_ucode(state.vp_ucode,16);
    s_d3d.vp_vs[3].hash=vp_hash_ucode(state.vp_ucode+16,16);
    if(vp_get_vs(&state, 0)!=2 || vp_get_vs(&state, 0)!=2) return 6;
    state.transform_program_start=1;
    if(vp_get_vs(&state, 0)!=3) return 7;
    state.vp_ucode[16]=0;
    if(vp_get_vs(&state, 0)!=2) return 8;
    vp_trim_cache();
    if(vp_get_vs(&state, 0)!=0) return 9;
    if (s_d3d.vp_vs_n!=VP_VS_CACHE || s_d3d.vp_vs[0].constant_blocks!=2 ||
        s_d3d.vp_vs[VP_VS_CACHE-1].constant_blocks!=VP_VS_CACHE+1) return 4;
    return 0;
}

static HRESULT STDMETHODCALLTYPE no_extensions(ID3D12GraphicsCommandList* list, REFIID iid, void** out)
{
    (void)list; (void)iid; *out=NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE release_stub(ID3D12GraphicsCommandList* list)
{
    (void)list;
    return 0;
}

/* Force both workers through the idle path. Do not let the producer help
 * until we have checked that the copy worker woke up on its own. */
static int worker_wakeup(void)
{
    ID3D12GraphicsCommandListVtbl table={0};
    table.QueryInterface=no_extensions;
    table.Release=release_stub;
    ID3D12GraphicsCommandList real={&table};
    ID3D12GraphicsCommandList* list=replay_start(&real,NULL,report_failure);
    if (!list) return 1;
    u8 src[9]={0},dst[9]={0};
    int rc=0;
    for (u32 i=0;i<sizeof src;++i) {
        if (i) {
            while (!__atomic_load_n(&s_replay.asleep,__ATOMIC_ACQUIRE) ||
                   !__atomic_load_n(&s_fetch.asleep,__ATOMIC_ACQUIRE)) Sleep(1);
        }
        src[i]=(u8)(i+1);
        FetchJob* job=fetch_slot();
        job->copy.dst=dst+i;job->copy.src=src+i;
        job->copy.row=job->copy.rows=job->copy.dst_stride=job->copy.src_stride=1;
        const u32 end=fetch_push(FETCH_COPY);
        while ((u32)__atomic_load_n(&s_fetch.head,__ATOMIC_ACQUIRE)!=end) Sleep(1);
        *(u32*)replay_push(replay_run_fetch,sizeof(u32))=end;
        /* An unpublished tail must remain private even while the worker polls. */
        if (s_replay.fill==__atomic_load_n(&s_replay.done,__ATOMIC_ACQUIRE)) rc=2;
        replay_join();
        if (memcmp(src,dst,sizeof src)) rc=3;
    }
    list->lpVtbl->Release(list);
    fetch_stop();
    return rc;
}

static int fp_retained_draws(void)
{
    if(vm_init() || vm_commit(0xC0000000,0x200000) || vm_commit(0x10000000,0x100000) ||
       cellGcmInit(0x100000,0x100000,0x10000000)) return 87;
    static rsx_state state;
    static float upload[VP_CB_STRIDE/sizeof(float)];
    static u32 constants[2048];
    s_d3d.current_rsx_state=&state;
    s_d3d.vp_cb_mapped=upload;
    s_d3d.vp_fpcb_mapped=constants;
    u8* code=vm_base+0x10040000;
    memset(code,0,8192);
    rsx_test_fp_put_word(code+4080,0x01000001u);
    rsx_test_fp_put_word(code+4084,2);
    rsx_test_fp_put_word(code+4096,0x3F800000u);
    D3D12DrawRecord draw={0};
    draw.is_vp=1;draw.fp_addr=0x40002;
    vp_record_cb(0,-1,&draw);
    const RetainedFP* first=draw.fp_code;
    if(!first || first->size!=4112 || first->key!=rsx_fp_structural_key(code,4112) ||
       constants[0]!=0x3F800000u) return 88;
    code[4112]=1; /* outside the literal */
    vp_record_cb(0,-1,&draw);
    if(draw.fp_code!=first || s_main_fp_count!=1 || draw.fp_cb_offset!=256 ||
       constants[64]!=0x3F800000u) return 89;
    rsx_test_fp_put_word(code+4096,0x40000000u);
    vp_record_cb(0,-1,&draw);
    if(draw.fp_code==first || first->key!=draw.fp_code->key ||
       constants[128]!=0x40000000u || constants[0]!=0x3F800000u ||
       rsx_fp_read_word(first->bytes+4096)!=0x3F800000u) return 90;
    rsx_test_fp_tex_r0_tc0(code,2);
    vp_record_cb(0,-1,&draw);
    if(draw.fp_bytes!=16 || sampled_units(&draw)!=4 || s_main_fp_count!=3) return 91;
    main_sources_release();
    rsx_test_fp_tex_r0_tc0(code,3);
    vp_record_cb(0,-1,&draw);
    if(sampled_units(&draw)!=8 || s_main_fp_count!=1 ||
       draw.fp_code->key!=rsx_fp_structural_key(code,16)) return 92;
    main_sources_release();
    /* The compressed view mask must follow the fragment program consumed by
     * the draw, even across a page or an unretired main-memory write. */
    CellGcmTileInfo* tile=cellGcmGetTileInfo(CELL_GCM_MAX_TILE_COUNT-1);
    const CellGcmTileInfo saved=*tile;
    *tile=(CellGcmTileInfo){0};
    tile->bound=1;tile->format=10;tile->offset=0x100000;tile->size=0x10000;tile->pitch=512;
    for(u32 unit=2;unit<=3;++unit) {
        rsx_texture_state* t=&state.textures[unit];
        t->offset=0x100000;t->format=0x1A529;
        t->image_rect=(64u<<16)|64u;t->control0=0x80000000u;
        t->control1=0xAAE4;t->control3=512;
    }
    state.shader_program=draw.fp_addr;
    memset(code,0,8192);
    rsx_test_fp_tex_r0_tc0(code+4096,2);
    vp_record_cb(0,-1,&draw);
    rec_zeta(&draw);
    if(draw.fp_bytes!=4112 || sampled_units(&draw)!=4 ||
       rsx_fp_texture_units(code,4096)!=0xFFFFu) return 94;
    const u32 long_views=draw.sample_views;
    main_sources_release();
    rsx_test_fp_tex_r0_tc0(code,2);
    /* An exact hit must still use this draw's controls and constants.
     * The last program byte and unretired writes are part of the image. */
    vp_record_cb(0,-1,&draw);
    const RetainedFP* short_fp=draw.fp_code;
    if(!short_fp || short_fp->size!=16) return 110;
    state.shader_window=0x11000u|720u;
    vp_record_cb(0,-1,&draw);
    float window[4];
    memcpy(window,constants+draw.fp_cb_offset/4+4,sizeof window);
    if(draw.fp_code!=short_fp || sampled_units(&draw)!=4 ||
       window[1]!=720.0f || window[2]!=-0.5f) return 111;
    state.shader_window=0;
    code[15]^=1;
    vp_record_cb(0,-1,&draw);
    if(draw.fp_code==short_fp || memcmp(draw.fp_code->bytes,code,16)) return 112;
    code[15]^=1;
    vp_record_cb(0,-1,&draw);
    if(memcmp(draw.fp_code->bytes,code,16)) return 113;
    MainStores* stores=&s_main_stores[s_d3d.vp_parity];
    stores->bounds.first=0x1004000F;stores->bounds.end=0x10040010;
    stores->count=1;stores->used=1;
    stores->item[0].address=0x1004000F;stores->item[0].bytes=1;stores->item[0].at=0;
    stores->bytes[0]=code[15]^1u;
    rsx_queued_stores=1;
    vp_record_cb(0,-1,&draw);
    if(draw.fp_code->bytes[15]!=stores->bytes[0] || memcmp(draw.fp_code->bytes,code,15)) return 114;
    memset(stores,0,sizeof *stores);
    rsx_queued_stores=0;
    vp_record_cb(0,-1,&draw);
    if(memcmp(draw.fp_code->bytes,code,16)) return 115;
    stores->bounds.first=0x10040000;stores->bounds.end=0x10040010;
    stores->count=1;stores->used=16;
    stores->item[0].address=0x10040000;stores->item[0].bytes=16;stores->item[0].at=0;
    rsx_test_fp_tex_r0_tc0(stores->bytes,3);
    rsx_queued_stores=1;
    vp_record_cb(0,-1,&draw);
    rec_zeta(&draw);
    if(sampled_units(&draw)!=8 || rsx_fp_texture_units(code,16)!=4) return 95;
    if(long_views!=4 || draw.sample_views!=8) {
        fprintf(stderr,"FP view masks: long=%x forwarded=%x\n",long_views,draw.sample_views);
        return 96;
    }
    memset(stores,0,sizeof *stores);
    rsx_queued_stores=0;
    state.textures[2].control0|=4u; /* alpha kill still observes unit 2 */
    rec_zeta(&draw);
    if(draw.sample_views!=12) return 97;
    vp_record_cb(0,-1,&draw);
    rec_zeta(&draw);
    if(draw.sample_views!=4) return 98;
    *tile=saved;
    main_sources_release();
    cellGcmTerminate();vm_shutdown();
    return 0;
}

static int fp_page_constants(void)
{
    u8 code[4112]={0};
    rsx_fp_constant_block block;
    u32 offset=0;
    rsx_test_fp_put_word(code,0x01000000u);
    rsx_test_fp_put_word(code+4,2);
    rsx_test_fp_put_word(code+16,0x3F800000u);
    rsx_test_fp_put_word(code+4080,0x01000001u);
    if(rsx_fp_program_size(code,4096)!=4096 ||
       rsx_fp_collect_constants(code,4096,&block)!=1) return 81;
    rsx_test_fp_put_word(code+4084,2);
    rsx_test_fp_put_word(code+4096,0x40000000u);
    if(rsx_fp_program_size(code,4096) ||
       rsx_fp_collect_constants(code,4096,&block)!=-1) return 82;
    if(rsx_fp_scan_constants(code,4096,&offset,&block)!=0 ||
       offset!=4080 || block.count!=1 || block.values[0][0]!=0x3F800000u) return 83;
    if(rsx_fp_scan_constants(code,4111,&offset,&block)!=0 ||
       offset!=4080 || block.count!=1) return 84;
    if(rsx_fp_scan_constants(code,sizeof code,&offset,&block)!=1 ||
       offset!=sizeof code || block.count!=2 || block.values[1][0]!=0x40000000u ||
       rsx_fp_program_size(code,sizeof code)!=offset) return 85;
    rsx_test_fp_put_word(code+4096,0x40400000u);
    if(rsx_fp_collect_constants(code,sizeof code,&block)!=2 ||
       block.values[1][0]!=0x40400000u) return 86;
    return 0;
}

/* Two clipped rows cross page boundaries. The gap and the source stay clean. */
static int watched_local_rows(void)
{
    const u32 source=0x140000, dest=0x180000, base=0xC0000000u, pitch=0x4000;
    const u32 from=fifo_size, size=2*pitch;
    u8* src=vm_base+base+source;
    u8* dst=vm_base+base+dest;
    for(u32 i=0;i<size;++i) src[i]=(u8)(i*7u+(i>>8));
    memset(dst,0xA5,size);
    const u64 se=vm_watch(base+source,size), de=vm_watch(base+dest,size);
    if(!se || !de) return 201;
    fifo_emit(0x6184,0xFEED0000);fifo_emit(0x6300,0xA);
    fifo_emit(0x6304,(pitch<<16)|pitch);fifo_emit(0x630C,dest);
    fifo_emit(0xC184,0xFEED0000);fifo_emit(0xC198,0x313371C3);
    fifo_emit(0xC300,3);fifo_emit(0xC304,3);
    fifo_emit(0xC308,960);fifo_emit(0xC30C,(2u<<16)|128);
    fifo_emit(0xC310,0);fifo_emit(0xC314,(2u<<16)|1152);
    fifo_emit(0xC318,0x100000);fifo_emit(0xC31C,0x100000);
    fifo_emit(0xC400,(2u<<16)|1152);fifo_emit(0xC404,0x20000|pitch);
    fifo_emit(0xC408,source);fifo_emit(0xC40C,0);
    vm_watch_stats_t before,after;
    vm_watch_stats(&before);
    cellGcm_syscall_set_fifo(fifo_size,from);cellGcm_rsx_process_fifo();
    vm_watch_stats(&after);
    for(u32 i=0;i<size;++i) {
        const u32 col=i%pitch;
        if(dst[i]!=(col>=3840 && col<4352 ? src[i] : 0xA5)) return 202;
    }
    if(!vm_clean_since(base+source,size,se)) return 203;
    for(u32 y=0;y<2;y++) {
        const u32 row=base+dest+y*pitch;
        if(vm_clean_since(row,4096,de) || vm_clean_since(row+4096,4096,de) ||
           !vm_clean_since(row+8192,8192,de)) return 204;
    }
    vm_watch_forget(base+source,size,1);
    vm_watch_forget(base+dest,size,1);
    if(after.notes-before.notes!=4 || after.faults!=before.faults) return 205;
    return 0;
}

static int watch_regression(void)
{
    const u32 addr=0xc1000000u,other=0xc2000000u,bytes=0x20000u;
    if(!vm_watch_active()) return 50;
    const guest_shared_id data=guest_shared_create(bytes), fresh=guest_shared_create(bytes);
    if(!data || !fresh || !guest_process_map_shared(data,addr,0,bytes))return 51;
    VPTexSlot slot={0};slot.off=addr;
    for(unsigned i=0;i<4;i++)if(texture_unchanged(&slot,bytes))return 52;
    if(!texture_unchanged(&slot,bytes))return 53;
    vm_base[addr+bytes-1]=1;
    if(texture_unchanged(&slot,bytes))return 54;
    vm_watch_forget(addr,bytes,1);
    slot.watch_nb=0;
    if(texture_unchanged(&slot,bytes)||!texture_unchanged(&slot,bytes))return 55;
    if(!guest_process_map_shared(data,other,0,bytes))return 56;
    vm_base[other+4]=3;
    if(!guest_process_unmap(other,bytes) || vm_base[addr+4]!=3 || texture_unchanged(&slot,bytes))return 57;
    vm_watch_forget(addr,bytes,1);
    slot.watch_nb=0;
    if(texture_unchanged(&slot,bytes)||!texture_unchanged(&slot,bytes))return 58;
    const u64 old=slot.watch_epoch;
    if(!guest_process_unmap(addr,bytes) || !guest_process_map_shared(fresh,addr,0,bytes))return 59;
    if(vm_clean_since(addr,bytes,old) || texture_unchanged(&slot,bytes) || vm_base[addr+4])return 60;
    slot.watch_nb=0;
    if(texture_unchanged(&slot,bytes)||!texture_unchanged(&slot,bytes))return 61;
    if(vm_protect(addr,bytes,1,0,0)||texture_unchanged(&slot,bytes))return 62;
    if(vm_protect(addr,bytes,1,1,0))return 63;
    /* Packed textures share a page, in either order: watching one must not
     * refuse the other, and a page the runtime made read-only still must. */
    const u32 part=0x10000u,wide=part*4;
    const guest_shared_id packed=guest_shared_create(wide);
    if(!packed || !guest_process_map_shared(packed,other,0,wide))return 65;
    VPTexSlot first={0},middle={0},last={0};
    first.off=other+0x80u;middle.off=first.off+part;last.off=middle.off+part;
    for(unsigned i=0;i<4;i++)
        if(texture_unchanged(&first,part)||texture_unchanged(&last,part))return 66;
    for(unsigned i=0;i<4;i++)if(texture_unchanged(&middle,part))return 67;
    if(!texture_unchanged(&first,part)||!texture_unchanged(&middle,part)||!texture_unchanged(&last,part))return 68;
    vm_base[middle.off+part/2]=1;
    if(texture_unchanged(&middle,part)||!texture_unchanged(&first,part)||!texture_unchanged(&last,part))return 69;
    vm_base[last.off]=1;
    if(texture_unchanged(&last,part)||!texture_unchanged(&first,part))return 70;
    if(vm_protect(middle.off&~0xfffu,0x1000u,1,0,0))return 71;
    middle.watch_nb=0;
    if(texture_unchanged(&middle,part)||middle.watch_epoch)return 72;
    if(vm_protect(middle.off&~0xfffu,0x1000u,1,1,0)||
       !guest_process_unmap(other,wide)||!guest_shared_close(packed))return 73;
    if(!guest_process_unmap(addr,bytes)||!guest_shared_close(data)||!guest_shared_close(fresh))return 64;
    return 0;
}
int main(int argc, char** argv)
{
    if(argc==2 && !strcmp(argv[1],"texture_watch"))return vm_init()?49:watch_regression();
    if(argc==2 && !strcmp(argv[1],"vertex_constants")) return vp_constant_blocks_test();
    if(argc==2 && !strcmp(argv[1],"worker_wakeup")) return worker_wakeup();
    if(argc==2 && !strcmp(argv[1],"vertex_streams")) { int rc=vp_packets();return rc?rc:vertex_streams(); }
    if(argc==2 && !strncmp(argv[1],"position_precision",18)) {
        const int wrong=!strcmp(argv[1],"position_precision_wrong_oracle"),rc=position_precision(wrong);
        return wrong?(rc==1?0:2):rc;
    }
    if(argc==2 && !strcmp(argv[1],"fp_texture_flow")) {
        int rc=fp_page_constants();
        if(!rc) rc=fp_flow_units_probe();
        return rc?rc:fp_retained_draws();
    }
    if(argc==2 && !strncmp(argv[1],"fp_texture_components",21)) {
        u8 code[32];rsx_test_fp_tex_r0_tc0(code,2);
        const u32 original=rsx_fp_read_word(code),read=original&~(4u<<9);
        rsx_test_fp_put_word(code,read);
        const int wrong=!strcmp(argv[1],"fp_texture_components_wrong_oracle");
        if(rsx_fp_texture_result_mask(code,16,2)!=(wrong?10u:11u)) return wrong?1:2;
        if(rsx_fp_texture_units(code,16)!=4 || rsx_fp_texture_units(NULL,16)!=0xFFFF ||
           rsx_fp_texture_units(code,15)!=0xFFFF) return 7;
        if(rsx_fp_texture_result_mask(code,16,1) || rsx_fp_texture_result_mask(NULL,16,2)!=15 ||
           rsx_fp_texture_result_mask(code,16,16)!=15 || rsx_fp_texture_result_mask(code,15,2)!=15) return 3;
        rsx_test_fp_put_word(code,read&~1u);rsx_test_fp_tex_r0_tc0(code+16,2);
        rsx_test_fp_put_word(code+16,(original&~(15u<<9))|(4u<<9));
        if(rsx_fp_texture_result_mask(code,32,2)!=15 || rsx_fp_texture_result_mask(code,16,2)!=15) return 4;
        rsx_test_fp_put_word(code,read);rsx_test_fp_put_word(code+4,(rsx_fp_read_word(code+4)&~3u)|2u);
        if(rsx_fp_texture_units(code,32)!=4 || rsx_fp_texture_units(code,16)!=0xFFFF) return 8;
        if(rsx_fp_texture_result_mask(code,32,2)!=11 || rsx_fp_texture_result_mask(code,16,2)!=15) return 5;
        rsx_test_fp_put_word(code+8,0x80000000u);
        if(rsx_fp_texture_units(code,32)!=0xFFFF) return 9;
        if(rsx_fp_texture_result_mask(code,32,2)!=15) return 6;
        puts("FP texture result masks: components, per-unit union, inline data exclusion, truncated and branched programs conservatively require RGBA");return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "fp_inspect")) return inspect_fragment_program(argc, argv);
    if (argc == 2 && !strncmp(argv[1], "inline_constants", 16)) return inline_constants_probe(argv[1]);
    setvbuf(stdout, NULL, _IONBF, 0);
    if (vm_init() || vm_commit(0xC0000000, 0x200000) || vm_commit(0x10000000, 0x100000) ||
        cellGcmInit(0x100000, 0x100000, 0x10000000) ||
        rsx_d3d12_backend_init(64, 64, "ps3-native GPU report regression")) return 1;
    /* The test environment presents through a window that is never shown. */
    if (getenv("PS3_NATIVE_HIDDEN_WINDOW") && IsWindowVisible(s_d3d.hwnd)) return 1;
    if (argc==2 && !strncmp(argv[1],"depth_prefix_invariant",22)) {
        const int wrong=!strcmp(argv[1],"depth_prefix_invariant_wrong_oracle");
        const int rc=depth_prefix_invariant(wrong);
        return wrong?(rc==1?0:2):rc;
    }
    if (argc == 2 && !strcmp(argv[1], "geometry")) {
        const int check=vm_watch_active()?watch_regression():0;
        return check?check:geometry_probe();
    }
    if (argc == 2 && !strcmp(argv[1], "spu_put_unlocked")) return spu_put_unlocked_probe();
    if (argc==2 && (!strcmp(argv[1],"contexts") || !strcmp(argv[1],"contexts_wrong_oracle") ||
        !strcmp(argv[1],"contexts_partial") || !strcmp(argv[1],"contexts_partial_wrong_oracle")))
    {
        const int wrong=strstr(argv[1],"wrong_oracle")!=NULL;const int result=context_probe(wrong,strstr(argv[1],"partial")!=NULL);
        return wrong?(result==7?1:2):result;
    }
    if (argc==2 && !strcmp(argv[1],"initial_report")) {
        u64 stamp=0x1122334455667788ull;u32 count=0xAABBCCDD;
        const u64 before=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        if (s_d3d.report_value_known || !report(&stamp,&count) || !stamp || count ||
            !s_d3d.report_value_known || s_d3d.report_completed_fence<=before ||
            s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<s_d3d.report_completed_fence) return 114;
        if(s_d3d.clock_list) return 116;
        const u64 frames=s_d3d.frame_count;
        const u32 parity=s_d3d.vp_parity;
        ID3D12GraphicsCommandList* clock=NULL;
        for(u32 i=0;i<32;++i) {
            const u64 previous=stamp,fence=s_d3d.report_completed_fence;
            if(!report(&stamp,&count) || stamp<=previous || count || s_d3d.queue_dirty ||
               s_d3d.report_completed_fence<=fence || s_d3d.frame_count!=frames || s_d3d.vp_parity!=parity ||
               !s_d3d.clock_list || (clock && clock!=s_d3d.clock_list)) return 117;
            clock=s_d3d.clock_list;
        }
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 115;
    rsx_state_init(&state);
    if(state.anti_alias_control_known) return 157;
    method(NV4097_SET_ANTI_ALIASING_CONTROL,0xFFFF0111);
    if(!state.anti_alias_control_known || state.anti_alias_control!=0xFFFF0111) return 158;
    if (state.depth_bounds_test_enable || state.depth_bounds_min != 0.0f || state.depth_bounds_max != 1.0f) return 110;
    state.depth_dirty = 0;
    method(NV4097_SET_DEPTH_BOUNDS_TEST_ENABLE, 3);
    scalar(NV4097_SET_DEPTH_BOUNDS_MIN, 0.25f);
    scalar(NV4097_SET_DEPTH_BOUNDS_MAX, 0.75f);
    if (!state.depth_bounds_test_enable || state.depth_bounds_min != 0.25f || state.depth_bounds_max != 0.75f ||
        !state.depth_dirty) return 111;
    method(NV4097_SET_DEPTH_BOUNDS_TEST_ENABLE, 2);
    if (state.depth_bounds_test_enable) return 112;
    rsx_state_init(&state);
    if (state.depth_bounds_test_enable || state.depth_bounds_min != 0.0f || state.depth_bounds_max != 1.0f) return 113;
    if (argc==2 && !strncmp(argv[1],"report_vertex_reads",19)) {
        const int wrong=!strcmp(argv[1],"report_vertex_reads_wrong_oracle");
        const int rc=report_vertex_reads(wrong);
        rsx_d3d12_backend_shutdown();vm_shutdown();
        return wrong?(rc==1?0:2):rc;
    }
    if (argc==2 && !strncmp(argv[1],"helper_jobs",11)) {
        const int wrong=!strcmp(argv[1],"helper_jobs_wrong_oracle");
        const int rc=helper_jobs(wrong);
        return wrong?(rc==1?0:2):rc;
    }
    if (argc==2 && !strncmp(argv[1],"inline_stores",13)) {
        const int wrong=!strcmp(argv[1],"inline_stores_wrong_oracle");
        const int rc=inline_stores(wrong);
        rsx_d3d12_backend_shutdown();vm_shutdown();
        return wrong?(rc==1?0:2):rc;
    }
    if (argc==2 && !strncmp(argv[1],"report_queue",12)) {
        const int wrong=!strcmp(argv[1],"report_queue_wrong_oracle");
        const int rc=report_queue_matches_blocking(wrong);
        rsx_d3d12_backend_shutdown();vm_shutdown();
        return wrong?(rc==1?0:2):rc;
    }
    if (argc==2 && !strncmp(argv[1],"color_transfer",14)) {
        const int wrong=!strcmp(argv[1],"color_transfer_wrong_oracle");
        const int rc=color_transfer(wrong);
        rsx_d3d12_backend_shutdown();vm_shutdown();
        return wrong?(rc==1?0:2):rc;
    }
    if (argc==2 && !strncmp(argv[1],"texture_reuse",13)) {
        const int wrong=!strcmp(argv[1],"texture_reuse_wrong_oracle");
        const int rc=texture_reuse(wrong);
        rsx_d3d12_backend_shutdown();vm_shutdown();
        return wrong?(rc==1?0:2):rc;
    }
    if (argc==2 && (!strncmp(argv[1],"volume_texture",14) || !strncmp(argv[1],"half_registers",14))) {
        const int wrong=strstr(argv[1],"wrong_oracle")!=NULL;
        const int rc=argv[1][0]=='v'?volume_texture(wrong):half_registers(wrong);
        rsx_d3d12_backend_shutdown();vm_shutdown();
        return wrong?(rc==1?0:2):rc;
    }
    if (argc==2 && !strncmp(argv[1],"release_batches",15)) {
        const int wrong=!strcmp(argv[1],"release_batches_wrong_oracle");
        const int rc=release_batches(wrong);
        rsx_d3d12_backend_shutdown();vm_shutdown();
        return wrong?(rc==1?0:2):rc;
    }
    if (argc==2 && !strcmp(argv[1],"fragment_main_batch")) {
        zcull_probe_scene(probe_emit,local_word,0x80000);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        method(NV4097_SET_SHADER_PROGRAM,0x90002);
        u8* fp=vm_base+0x10090000;
        const u64 initial=s_d3d.frame_count;
        const u32 mov=RSX_TEST_FP_OPC(RSX_TEST_FP_OP_MOV)|RSX_TEST_FP_MASK_XYZW|RSX_TEST_FP_END;
        /* Alternating programs take an entry each; the last one ends the batch. */
        for(u32 i=0;i<MAIN_FP_RETAINED;++i) {
            method(NV4097_SET_SURFACE_COLOR_AOFFSET,i&1?0x90000:0x80000);
            rsx_test_fp_instr(fp,mov,((i&1)?RSX_TEST_FP_SRC_INPUT:2u)|RSX_TEST_FP_SWZ_IDENT);
            for(u32 c=0;c<4;++c) rsx_test_fp_put_word(fp+16+4*c,c==0 || c==3?0x3f800000u:0);
            draw();
            memset(fp,0,32);
            if(i+1<MAIN_FP_RETAINED && (s_d3d.draw_count!=i+1 || s_d3d.frame_count!=initial)) return 3;
        }
        if(s_d3d.draw_count || s_d3d.frame_count!=initial+1) return 4;
        u64 stamp;u32 count;u8 a[4],b[4];
        if(!report(&stamp,&count) || !texture_pixel(0x80000,a) || !texture_pixel(0x90000,b)) return 5;
        fprintf(stderr,"main FP batch red=%u,%u WPOS=%u,%u\n",a[0],a[1],b[0],b[1]);
        if(a[0]!=255 || a[1]!=0 || b[0]!=255 || b[1]!=255) return 6;
        /* One repeated program: the draws themselves bound the batch. */
        rsx_test_fp_instr(fp,mov,2u|RSX_TEST_FP_SWZ_IDENT);
        for(u32 c=0;c<4;++c) rsx_test_fp_put_word(fp+16+4*c,c?0x3f800000u:0);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x80000);
        const u64 repeated=s_d3d.frame_count;
        for(u32 i=0;i<MAIN_CAPTURED_DRAWS;++i) {
            draw();
            if(i+1<MAIN_CAPTURED_DRAWS && (s_d3d.draw_count!=i+1 || s_d3d.frame_count!=repeated)) return 7;
        }
        memset(fp,0,32);
        if(s_d3d.draw_count || s_d3d.frame_count!=repeated+1) return 8;
        if(!report(&stamp,&count) || !texture_pixel(0x80000,a) || a[0] || a[1]!=255 || a[2]!=255) return 9;
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc==2 && !strcmp(argv[1],"batch_capacity")) {
        /* More primitives than a record table holds, then batches of a single
         * BEGIN/END: nothing may be lost at the boundary, and batches with no
         * method between them share one record. */
        zcull_probe_scene(probe_emit,local_word,0x80000);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        if(!d3d12_report(NULL,0x17CC,1,NULL,NULL) || !d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 3;
        const u64 initial=s_d3d.frame_count;
        const u32 batches=MAX_DRAWS+52u;
        for(u32 i=0;i<batches;++i) {
            method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);method(NV4097_DRAW_ARRAYS,3u<<24);
            if(i+1<batches) method(NV4097_SET_BEGIN_END,0);
        }
        const u32 pending=s_d3d.draw_count;
        for(u32 i=1;i<8;++i) method(NV4097_DRAW_ARRAYS,3u<<24);
        const u32 joined=s_d3d.draw_count;
        method(NV4097_SET_COLOR_MASK,0x01010101u);
        method(NV4097_DRAW_ARRAYS,3u<<24);
        const u32 separate=s_d3d.draw_count;
        method(NV4097_SET_BEGIN_END,0);
        u64 stamp;u32 samples;
        if(!report(&stamp,&samples)) return 4;
        fprintf(stderr,"batches=%u pending=%u joined=%u separate=%u encoded=%llu samples=%u\n",batches,pending,joined,separate,
                (unsigned long long)(s_d3d.frame_count-initial),samples);
        if(pending!=52u || joined!=52u || separate!=53u || samples!=(batches+8u)*4096u || s_d3d12_stats.drop[D3D12_DROP_RECORDS_FULL]) return 5;
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc==2 && !strcmp(argv[1],"reshaped_target")) {
        /* One address drawn at alternating sizes inside pending work: every draw
         * covers the shape it was issued for, and storage is reused. */
        zcull_probe_scene(probe_emit,local_word,0x80000);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        if(!d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 3;
        u32 held[2]={0,0};
        for(u32 pass=0;pass<2;++pass) {
            if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 4;
            u32 expected=0;
            for(u32 i=0;i<16;++i) {
                const u32 side=(i&1)?32:64;
                method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,side<<16);method(NV4097_SET_SURFACE_CLIP_VERTICAL,side<<16);
                method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);method(NV4097_DRAW_ARRAYS,3u<<24);method(NV4097_SET_BEGIN_END,0);
                expected+=side*side;
            }
            u64 stamp;u32 samples;
            if(!report(&stamp,&samples)) return 5;
            u32 parked=0;
            for(u32 i=0;i<MAX_OFF_RTS;++i) if(s_d3d.off_rt[i].res) {
                ++held[pass];parked+=s_d3d.off_rt[i].owner==PARKED_OWNER;
            }
            fprintf(stderr,"samples=%u expected=%u surfaces=%u parked=%u\n",samples,expected,held[pass],parked);
            if(samples!=expected || !parked || parked>PARKED_RTS+2) return 6;
        }
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc==2 && !strcmp(argv[1],"batch_no_depth")) {
        /* Records reuse slots. A draw without depth must not inherit the last
         * user's depth layout: read as a surface at offset 0, it overlaps low
         * textures and makes every textured draw a submission of its own. */
        zcull_probe_scene(probe_emit,local_word,0x80000);
        method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);method(NV4097_DRAW_ARRAYS,3u<<24);method(NV4097_SET_BEGIN_END,0);
        u64 stamp;u32 samples;
        if(!report(&stamp,&samples)) return 3;
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        method(NV4097_SET_TEXTURE_OFFSET,0x1000);method(NV4097_SET_TEXTURE_FORMAT,1u|(2u<<4)|(0xA5u<<8)|(1u<<16));
        method(NV4097_SET_TEXTURE_IMAGE_RECT,(16u<<16)|16u);method(NV4097_SET_TEXTURE_CONTROL3,(1u<<20)|64u);
        method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);
        const u64 initial=s_d3d.frame_count;
        for(u32 i=0;i<8;++i) {
            method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);method(NV4097_DRAW_ARRAYS,3u<<24);method(NV4097_SET_BEGIN_END,0);
        }
        fprintf(stderr,"pending=%u encoded=%llu\n",s_d3d.draw_count,(unsigned long long)(s_d3d.frame_count-initial));
        if(s_d3d.draw_count!=8 || s_d3d.frame_count!=initial) return 4;
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc==2 && !strcmp(argv[1],"split_primitives")) {
        /* Every split of a full-screen primitive over two or more batches of one
         * BEGIN/END covers it once; END and an index restart drop the rest. */
        static const struct { u32 primitive; u16 index[8]; u32 count, samples; } cases[]={
            {RSX_PRIMITIVE_QUADS,{0,1,2,3},4,4096},
            {RSX_PRIMITIVE_TRIANGLES,{0,1,2,0,2,3},6,4096},
            {RSX_PRIMITIVE_TRIANGLE_STRIP,{0,1,3,2},4,4096},
            {RSX_PRIMITIVE_TRIANGLE_FAN,{0,1,2,3},4,4096},
            {RSX_PRIMITIVE_POLYGON,{0,1,2,3},4,4096},
            {RSX_PRIMITIVE_QUAD_STRIP,{0,1,3,2},4,4096},
            {RSX_PRIMITIVE_TRIANGLE_STRIP,{0,1,0xffff,3,0,1,3,2},8,0}, /* the undivided draw is the reference */
        };
        zcull_probe_scene(probe_emit,local_word,0x80000);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        method(0x1dac,1);
        method(0x1db0,0xffff);
        method(NV4097_SET_INDEX_ARRAY_ADDRESS,0xD0000);
        method(NV4097_SET_INDEX_ARRAY_DMA,0x10);
        if(!d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 3;
        for(u32 c=0;c<sizeof cases/sizeof cases[0];++c) {
            for(u32 i=0;i<cases[c].count;++i) {
                vm_base[0xC00D0000u+2*i]=(u8)(cases[c].index[i]>>8);
                vm_base[0xC00D0001u+2*i]=(u8)cases[c].index[i];
            }
            u32 expected=cases[c].samples;
            for(u32 cut=0;cut<(1u<<(cases[c].count-1));++cut) {
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 4;
                method(NV4097_SET_BEGIN_END,cases[c].primitive);
                for(u32 i=0,start=0;i<cases[c].count;++i) if((cut&(1u<<i)) || i+1==cases[c].count) {
                    method(NV4097_DRAW_INDEX_ARRAY,(i-start)<<24|start);
                    start=i+1;
                }
                method(NV4097_SET_BEGIN_END,0);
                if (c == 1 && !cut && ix_on() &&
                    (!s_d3d.draw_count || !s_d3d.draws[s_d3d.draw_count-1].packed_inputs)) return 13;
                u64 stamp;u32 samples;
                if(!report(&stamp,&samples)) return 5;
                if(!expected && samples>4096) expected=samples;
                if(samples!=expected) {
                    fprintf(stderr,"primitive %u case %u cut %x samples=%u\n",cases[c].primitive,c,cut,samples);
                    return 6;
                }
            }
        }
        /* Both triangles of a strip or fan face the same way, also when an odd
         * one starts a batch: culling keeps all of it or nothing. */
        method(NV4097_SET_CULL_FACE_ENABLE,1);
        for(u32 c=2;c<4;++c) {
            for(u32 i=0;i<4;++i) {
                vm_base[0xC00D0000u+2*i]=0;
                vm_base[0xC00D0001u+2*i]=(u8)cases[c].index[i];
            }
            for(u32 cut=0;cut<8;++cut) {
                u32 kept=0;
                for(u32 face=0x404;face<=0x405;++face) {
                    method(NV4097_SET_CULL_FACE,face);
                    if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 9;
                    method(NV4097_SET_BEGIN_END,cases[c].primitive);
                    for(u32 i=0,start=0;i<4;++i) if((cut&(1u<<i)) || i==3) {
                        method(NV4097_DRAW_INDEX_ARRAY,(i-start)<<24|start);
                        start=i+1;
                    }
                    method(NV4097_SET_BEGIN_END,0);
                    u64 stamp;u32 samples;
                    if(!report(&stamp,&samples)) return 10;
                    if(samples==4096) ++kept;
                    else if(samples) {fprintf(stderr,"mixed facing: case %u cut %x samples=%u\n",c,cut,samples);return 11;}
                }
                if(kept!=1) return 12;
            }
        }
        method(NV4097_SET_CULL_FACE_ENABLE,0);
        /* Sequential vertices, and a triangle left open by a full batch. */
        if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 7;
        method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_TRIANGLE_FAN);
        method(NV4097_DRAW_ARRAYS,1u<<24);
        method(NV4097_DRAW_ARRAYS,1u<<24|2u);
        method(NV4097_SET_BEGIN_END,0);
        u64 stamp;u32 samples;
        if(!report(&stamp,&samples) || samples!=4096) return 8;
        if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 9;
        method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_TRIANGLES);
        method(NV4097_DRAW_ARRAYS,2u<<24);
        method(NV4097_SET_BEGIN_END,0);
        u32 whole;
        if(!report(&stamp,&whole) || !whole || whole>=4096) return 11;
        if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 9;
        method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_TRIANGLES);
        method(NV4097_DRAW_ARRAYS,1u<<24);
        s_d3d.fp_cb_used=FP_BATCH_BYTES;
        method(NV4097_DRAW_ARRAYS,2u);
        method(NV4097_SET_BEGIN_END,0);
        if(!report(&stamp,&samples) || samples!=whole) { fprintf(stderr,"open triangle samples=%u\n",samples);return 10; }
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc==2 && !strcmp(argv[1],"fragment_window")) {
        zcull_probe_scene(probe_emit,local_word,0x80000);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        /* MUL r0, WPOS, 0.5. The first row at the guest origin maps
         * to 0.25 or zero, avoiding a UNORM rounding tie at 0.5. */
        u8* fp=vm_base+0xC00B0000u;
        rsx_test_fp_instr(fp,
            RSX_TEST_FP_OPC(0x02)|RSX_TEST_FP_MASK_XYZW|RSX_TEST_FP_END,
            RSX_TEST_FP_SRC_INPUT|RSX_TEST_FP_SWZ_IDENT);
        rsx_test_fp_put_word(fp+8,2u|RSX_TEST_FP_SWZ_IDENT);
        for(u32 c=0;c<4;++c) rsx_test_fp_put_word(fp+16+4*c,0x3f000000u);
        int pipelines=0;
        for(u32 phase=0;phase<4;++phase) {
            const u32 bottom=phase&1,integer=phase>>1;
            method(0x1D88,64u|(bottom<<12)|(integer<<16));
            draw();
            u64 stamp;u32 count;u8 top[4],last[4];
            if(!report(&stamp,&count) || !texture_pixel_at(0x80000,0,0,top) ||
               !texture_pixel_at(0x80000,0,63,last)) return 3;
            fprintf(stderr,"window %u top=%u,%u bottom=%u,%u\n",phase,top[0],top[1],last[0],last[1]);
            const u8 center=integer?0:64;
            if(top[0]!=center || last[0]!=center || top[1]!=(bottom?255:center) ||
               last[1]!=(bottom?center:255)) return 4;
            if(phase && pipelines!=s_d3d.vp_fp_n) return 5;
            pipelines=s_d3d.vp_fp_n;
        }
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc==2 && !strcmp(argv[1],"fragment_constants")) {
        zcull_probe_scene(probe_emit,local_word,0x80000);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        u8* fp=vm_base+0xC00B0000u;
        rsx_test_fp_instr(fp,RSX_TEST_FP_OPC(RSX_TEST_FP_OP_MOV)|RSX_TEST_FP_MASK_XYZW|RSX_TEST_FP_END,
                          2u|RSX_TEST_FP_SWZ_IDENT);
        int pipelines=0;
        for(u32 i=0;i<2;++i) {
            for(u32 c=0;c<4;++c) rsx_test_fp_put_word(fp+16+4*c,c==i || c==3 ? 0x3f800000u:0);
            draw();
            u64 stamp;u32 count;u8 pixel[4]={0};
            if(!report(&stamp,&count) || !texture_pixel_at(0x80000,32,32,pixel)) return 3;
            fprintf(stderr,"constant %u -> %u,%u,%u,%u PSOs=%d\n",i,pixel[0],pixel[1],pixel[2],pixel[3],s_d3d.vp_fp_n);
            if(pixel[i]!=255 || pixel[1-i] || pixel[2] || pixel[3]!=255) return 4;
            if(i && pipelines!=s_d3d.vp_fp_n) return 5;
            pipelines=s_d3d.vp_fp_n;
        }
        method(NV4097_SET_ALPHA_TEST_ENABLE,1);
        method(NV4097_SET_ALPHA_FUNC,0x204);
        rsx_test_fp_put_word(fp+28,0x3f000000u);
        for(u32 i=0;i<2;++i) {
            method(NV4097_SET_ALPHA_REF,i?64:192);
            if(!d3d12_report(NULL,0x17CC,1,NULL,NULL) || !d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 6;
            draw();
            u64 stamp;u32 samples;
            if(!report(&stamp,&samples) || samples!=(i?4096u:0u)) return 7;
            if(s_d3d.vp_fp_n!=pipelines+1) return 8;
        }
        /* A shader whose final instruction and constant lie past 4 KiB. */
        memcpy(fp+4096,fp,32);
        memset(fp,0,4096);
        method(NV4097_SET_ALPHA_TEST_ENABLE,0);
        draw();
        u64 last;u32 passed;u8 rgba[4];
        if(!report(&last,&passed) || !texture_pixel_at(0x80000,32,32,rgba) ||
           rgba[0] || rgba[1]!=255 || rgba[2]) return 9;
        return 0;
    }
    if (argc==2 && !strcmp(argv[1],"inline_array")) {
        zcull_probe_scene(probe_emit,local_word,0x80000);
        probe_emit(0x17cc,1);
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xffffff00);
        method(NV4097_CLEAR_SURFACE,0xf3);
        /* Two non-adjacent attributes, no guest stride. A full-screen
         * triangle must survive a stream split across method writes. */
        method(NV4097_SET_VERTEX_DATA_ARRAY_FORMAT,0x22);
        method(NV4097_SET_VERTEX_DATA_ARRAY_FORMAT+12,0x42);
        method(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_TRIANGLES);
        const float xy[][2]={{-1,3},{3,-1},{-1,-1}};
        for (int v=0;v<3;++v) {
            scalar(NV4097_INLINE_ARRAY,xy[v][0]);
            scalar(NV4097_INLINE_ARRAY,xy[v][1]);
            scalar(NV4097_INLINE_ARRAY,1);
            scalar(NV4097_INLINE_ARRAY,0);
            scalar(NV4097_INLINE_ARRAY,0);
            scalar(NV4097_INLINE_ARRAY,1);
        }
        method(NV4097_SET_BEGIN_END,0);
        u64 stamp=0; u32 samples=0;
        u8 pixel[4];
        if (state.inline_bytes || state.inline_stride || !report(&stamp,&samples) ||
            samples!=4096 || !texture_pixel_at(0x80000,32,32,pixel) ||
            memcmp(pixel,(u8[]){255,0,0,255},4)) return 7;
        return 0;
    }
    if (argc==2 && (!strcmp(argv[1],"viewport_transform") || !strcmp(argv[1],"viewport_split") ||
                    !strcmp(argv[1],"pass_capture"))) {
        const int capture = !strcmp(argv[1],"pass_capture");
        const int split = capture || !strcmp(argv[1],"viewport_split");
        if (capture) {
            if (!passes.armed) return 4;
            pass_flip();
            if (!passes.log) return 5;
        }
        zcull_probe_scene(probe_emit,local_word,0x80000);
        probe_emit(0x17cc,1);
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,capture ? 0xffffff5a : 0xffffff00);
        method(NV4097_CLEAR_SURFACE,0xf3);
        /* Map the full-screen quad to x=[8,40), y=[40,56) while the clip
         * remains 64x64. The second draw must not reuse the first transform. */
        scalar(0xa20,24); scalar(0xa24,48);
        scalar(0xa30,16); scalar(0xa34,-8);
        draw();
        u64 stamp=0; u32 samples=0;
        if (split) {
            if (!report(&stamp,&samples) || samples!=512) return 3;
            probe_emit(0x17c8,1);
        }
        scalar(0xa20,56); scalar(0xa24,8);
        scalar(0xa30,8); scalar(0xa34,-8);
        draw();
        const u32 expected = split ? 256 : 768;
        if (!report(&stamp,&samples) || samples!=expected) {
            fprintf(stderr,"RSX viewport coverage %u, expected %u\n",samples,expected);
            return 1;
        }
        u8 pixel[4];
        if (!texture_pixel_at(0x80000,8,40,pixel) || !pixel[0] ||
            !texture_pixel_at(0x80000,55,7,pixel) || !pixel[0] ||
            !texture_pixel_at(0x80000,40,40,pixel) || pixel[0]) return 2;
        if (capture && (cellGcmSetDisplayBuffer(0,0x80000,256,64,64) ||
                        d3d12_scanout(NULL,0x80000,256,64,64,CELL_GCM_DISPLAY_VSYNC)!=1 ||
                        passes.log || passes.read)) return 6;
        return 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "depth_copy") || !strcmp(argv[1], "depth_copy_wrong_oracle"))) {
        const int wrong = !strcmp(argv[1], "depth_copy_wrong_oracle");
        const int result = depth_copy_probe(wrong);
        rsx_d3d12_backend_shutdown(); vm_shutdown();
        return wrong ? (result == 7 ? 1 : 2) : result;
    }
    zcull_probe_scene(method, local_word, 0);
    u8 expected_vp[32], expected_fp[16];
    rsx_test_vp_mov_out(expected_vp, 0, RSX_TEST_VP_SWZ_IDENT, 0, 0);
    rsx_test_vp_mov_out(expected_vp + 16, 3, RSX_TEST_VP_SWZ_IDENT, 1, 1);
    rsx_test_fp_mov_r0_col0(expected_fp, RSX_TEST_FP_SWZ_IDENT);
    if (memcmp(scene_vp, expected_vp, 32) || memcmp(vm_base + 0xC0030000u, expected_fp, 16)) return 82;
    if(argc==2 && !strncmp(argv[1],"depth_storage",13)) {
        const int result=depth_storage_probe(argv[1]);rsx_d3d12_backend_shutdown();vm_shutdown();return result;
    }
    if(argc==2 && !strcmp(argv[1],"view_guest_offset")) {
        if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
           !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 12;
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,NATIVE_COLOR_VIEW|0x80000);
        method(NV4097_CLEAR_SURFACE,0xF0);return 13;
    }
    if(argc==2 && !strncmp(argv[1],"mrt_",4)) {
        const int result=mrt_probe(argv[1]);rsx_d3d12_backend_shutdown();vm_shutdown();return result;
    }
    if(argc==2 && (!strcmp(argv[1],"msaa_diagnostic") || !strncmp(argv[1],"msaa_export_",12))) {
        const int square=!strncmp(argv[1],"msaa_export_square",18);
        if(cellGcmSetTile(2,0,0x180000,0x10000,512,7,0,0) ||
           cellGcmSetTile(3,0,0x100000,0x10000,512,square?10:11,0,0)) return 3;
        /* A compressed tile with no GPU source: zero-backed bytes are a proven
         * mode-7 zero block (bd08eec); any other pattern stays unconvertible. */
        const int no_source=!strcmp(argv[1],"msaa_export_no_source"),zero_source=!strcmp(argv[1],"msaa_export_zero_source");
        if(no_source) local_word(0x1A0000+0x80,0x01000000);
        if((no_source || zero_source) && cellGcmSetTile(4,0,0x1A0000,0x10000,512,7,0,0)) return 11;
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
        method(NV4097_SET_SURFACE_FORMAT,square?0x4148:0x3148);
        method(NV4097_SET_SURFACE_PITCH_A,512);method(NV4097_SET_SURFACE_PITCH_Z,512);
        method(NV4097_SET_ANTI_ALIASING_CONTROL,0xFFFF0001);
        if(!strcmp(argv[1],"msaa_export_square_roundtrip")) {
            const int rc=square_roundtrip();rsx_d3d12_backend_shutdown();vm_shutdown();return rc;
        }
        const int depth_only=!strcmp(argv[1],"msaa_export_depth_only");
        const int uninitialized=depth_only || !strcmp(argv[1],"msaa_export_stencil_uninitialized");
        const u32 backbuffer=s_d3d.frame_index;
        const u64 pending_fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF5A);method(NV4097_CLEAR_SURFACE,uninitialized?0xF1:0xF3);
        if(!d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 4;
        const u64 cleared=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        if(s_d3d.queue_dirty || s_d3d.frame_index!=backbuffer || cleared<=pending_fence ||
           !d3d12_submit(NULL) || s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)!=cleared) return 51;
        draw();u64 stamp=0;u32 count=0;
        if(!report(&stamp,&count) || !stamp || count!=(square?16384u:8192u)) return 5;
        if(s_d3d.queue_dirty || s_d3d.frame_index!=backbuffer || s_d3d.report_completed_fence<=cleared ||
           s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)!=s_d3d.report_completed_fence) return 52;
        const u64 first_stamp=stamp;
        if(!report(&stamp,&count) || stamp<=first_stamp || count!=(square?16384u:8192u)) return 53;
        if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 6;
        draw();if(!report(&stamp,&count) || count) return 7;
        if(!strcmp(argv[1],"msaa_export_unused_depth") || !strcmp(argv[1],"msaa_export_depth_feedback")) {
            method(NV4097_SET_TEXTURE_OFFSET,0x100000);
            method(NV4097_SET_TEXTURE_FORMAT,1u|(2u<<4)|(0xA5u<<8)|(1u<<16));
            method(NV4097_SET_TEXTURE_IMAGE_RECT,128u<<16|64u);method(NV4097_SET_TEXTURE_CONTROL3,512);
            method(NV4097_SET_TEXTURE_CONTROL0,0x80000000);method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
            if(!strcmp(argv[1],"msaa_export_depth_feedback")) rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
            method(NV4097_CLEAR_SURFACE,1);
            if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 12;
            draw();if(!report(&stamp,&count) || count!=8192 || off_rt_find(NATIVE_DEPTH_VIEW|0x100000)>=0) return 13;
            puts("GPU native MSAA: unused depth descriptor does not consume/export samples; actual depth and geometry remain, ZPASS 8192");
            rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
        }
        if(!strncmp(argv[1],"msaa_export_",12)) {
            UINT before=0,after=0;s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before);
            method(NV4097_SET_SURFACE_FORMAT,0x148);method(NV4097_SET_SURFACE_PITCH_A,256);
            method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x1E0000);method(NV4097_SET_SURFACE_ZETA_OFFSET,0x110000);
            method(NV4097_SET_DEPTH_TEST_ENABLE,0);
            u8 vp[32];rsx_test_vp_mov_out(vp,0,RSX_TEST_VP_SWZ_IDENT,0,0);
            rsx_test_vp_mov_out(vp+16,3,RSX_TEST_VP_SWZ_IDENT,7,1);
            method(NV4097_SET_TRANSFORM_PROGRAM_LOAD,0);
            for(u32 i=0;i<sizeof vp;i+=4) method(NV4097_SET_TRANSFORM_PROGRAM+i,(u32)vp[i]|(u32)vp[i+1]<<8|(u32)vp[i+2]<<16|(u32)vp[i+3]<<24);
            rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);
            const int unnormalized=!strcmp(argv[1],"msaa_export_square_pixels");
            const u32 coord=unnormalized?0x42800000u:0x3F000000u;
            for(u32 i=0;i<4;++i) {local_word(0x20010+i*32,coord);local_word(0x20014+i*32,coord);}
            method(NV4097_SET_TEXTURE_FORMAT,unnormalized?0x1E529u:0x1A529u);
            const u32 view_h=square && strcmp(argv[1],"msaa_export_square_short")?128u:64u;
            method(NV4097_SET_TEXTURE_IMAGE_RECT,128u<<16|view_h);method(NV4097_SET_TEXTURE_CONTROL3,512);
            method(NV4097_SET_TEXTURE_CONTROL0,0x80000000);method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
            method(NV4097_SET_TEXTURE_ADDRESS,0x00030303);method(NV4097_SET_TEXTURE_FILTER,0x01010000);
            if(!strcmp(argv[1],"msaa_export_feedback")) {
                method(NV4097_SET_SURFACE_FORMAT,0x3148);method(NV4097_SET_SURFACE_PITCH_A,512);
                method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
            }
            const u8 expected[][4]={{255,255,255,255},{0,0,0x5A,0x80}};
            for(u32 plane=0;plane<2;++plane) {
                if(plane && depth_only) {
                    method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF000033);method(NV4097_CLEAR_SURFACE,0xF0);
                    method(NV4097_SET_COLOR_MASK,0x01010100);
                    u8* code=vm_base+0xC0030000u;
                    rsx_test_fp_put_word(code,rsx_fp_read_word(code)&~(4u<<9));
                }
                method(NV4097_SET_TEXTURE_OFFSET,no_source || zero_source?0x1A0000:plane?0x100000:0x180000);
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 8;
                draw();u8 pixel[4]={0};
                const u8 depth_pixel[]={0,0,0x33,0x80},zero_pixel[4]={0};
                const u8* golden=zero_source?zero_pixel:plane && depth_only?depth_pixel:expected[plane];
                if(!report(&stamp,&count) || count!=4096 || !texture_pixel(0x1E0000,pixel) || memcmp(pixel,golden,4)) {
                    fprintf(stderr,"native sample consumer plane=%u ZPASS=%u pixel=%02X%02X%02X%02X\n",plane,count,pixel[0],pixel[1],pixel[2],pixel[3]);return 9;
                }
            }
            if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || after!=before) return 10;
            puts("RSX sample views (RPCS3 column order): original-method consumers read actual colour/depth/stencil; internal conversion draws excluded from ZPASS; no present");
        }
        printf("Original-method %u-sample draw with real GPU ZPASS %u then 0\n",square?4u:2u,square?16384u:8192u);
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if(argc==2 && (!strcmp(argv[1],"native_msaa") || !strcmp(argv[1],"native_msaa_wrong_oracle") || !strcmp(argv[1],"native_msaa_export_wrong_oracle") || !strncmp(argv[1],"native_msaa4",12))) {
        const int wrong=strstr(argv[1],"export_wrong_oracle")?2:strstr(argv[1],"wrong_oracle")!=NULL;
        const int result=native_msaa_probe(wrong,!strncmp(argv[1],"native_msaa4",12)?4:2);
        rsx_d3d12_backend_shutdown();vm_shutdown();return wrong?((result==96 || result==97)?1:2):result;
    }
    if(argc==2 && !strncmp(argv[1],"msaa_clear",10)) {
        if(!strcmp(argv[1],"msaa_clear_extent")) method(NV4097_SET_SURFACE_ZETA_OFFSET,0x108100);
        const int wrong=!strcmp(argv[1],"msaa_clear_wrong_oracle");
        const int result=msaa_clear_probe(!strcmp(argv[1],"msaa_clear_export")?2:wrong);
        rsx_d3d12_backend_shutdown();vm_shutdown();return wrong?(result==64?1:2):result;
    }
    if(argc==2 && !strncmp(argv[1],"clear_bound_textures",20)) {
        extern int cellGcm_syscall_tile(u32,u32,u32,u32,u32,u32,u32,u32,int);
        if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
           !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 159;
        zcull_probe_scene(method,local_word,0);
        if(cellGcm_syscall_tile(2,0,0x120000,0x10000,512,7,16,0,1)) return 160;
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
        method(NV4097_SET_TEXTURE_OFFSET,0x120000);method(NV4097_SET_TEXTURE_FORMAT,0x0001A529);
        method(NV4097_SET_TEXTURE_IMAGE_RECT,64u<<16|64u);method(NV4097_SET_TEXTURE_CONTROL3,512);
        method(NV4097_SET_TEXTURE_CONTROL0,0x80000000u);method(NV4097_SET_TEXTURE_CONTROL1,0xAAE4);
        method(NV4097_SET_VERTEX_TEXTURE_OFFSET,0x120000);method(NV4097_SET_VERTEX_TEXTURE_FORMAT,0x0001A529);
        method(NV4097_SET_VERTEX_TEXTURE_IMAGE_RECT,64u<<16|64u);method(NV4097_SET_VERTEX_TEXTURE_CONTROL3,512);
        method(NV4097_SET_VERTEX_TEXTURE_CONTROL0,0x80000000u);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0x7FDCBA98);method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF5A);
        method(NV4097_CLEAR_SURFACE,0xF0);method(NV4097_CLEAR_SURFACE,3);
        if(!d3d12_submit(NULL) || off_rt_find(0x120000)>=0) return 161;
        u8 pixel[4],expected[]={0xDC,0xBA,0x98,0x7F};
        if(!strcmp(argv[1],"clear_bound_textures_wrong_oracle")) expected[0]^=1;
        if(!texture_pixel(0x180000,pixel) || memcmp(pixel,expected,4)) return 1;
        method(NV4097_SET_VERTEX_TEXTURE_CONTROL0,0);
        if(!strcmp(argv[1],"clear_bound_textures_fetch")) {
            rsx_test_fp_tex_r0_tc0(vm_base+0xC0030000u,0);draw();return 162;
        }
        method(NV4097_SET_TEXTURE_CONTROL0,0);
        if(!d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 163;
        draw();u64 stamp=0;u32 samples=0;
        if(!report(&stamp,&samples) || !stamp || samples!=4096) return 164;
        puts("Real GPU colour/depth clears ignore bound opaque textures; exact RGBA and ZPASS 4096; texture remained uninitialized");
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "io_unmap")) {
        if (cellGcm_syscall_bringup(0x200000) != 0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE) ||
            !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE + 0x40, VM_RSX_CONTEXT_BASE + 0x200000)) return 119;
        if (vm_commit(0x10100000, 0x200000)) return 120;
        memcpy(vm_base+0x10120000,vm_base+0xC0020000,128);
        memcpy(vm_base+0x10220000,vm_base+0xC0020000,128);
        for (u32 i=0;i<4;++i) word(0x10220008+i*32,0x3F800000); /* Hidden behind the first draw. */
        cellGcm_syscall_iomap(0x10100000,0x100000,0x100000);
        UINT before=0, after=0;
        if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 121;
        const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        zcull_probe_scene(fifo_emit,local_word,0);
        fifo_emit(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET,0x80120000);
        fifo_emit(NV4097_SET_VERTEX_DATA_ARRAY_OFFSET+12,0x80120010);
        fifo_emit(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF00);fifo_emit(NV4097_CLEAR_SURFACE,3);
        fifo_emit(0x17CC,1);
        fifo_emit(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);fifo_emit(NV4097_DRAW_ARRAYS,3u<<24);fifo_emit(NV4097_SET_BEGIN_END,0);
        word(cellGcm_control_guest_addr(),fifo_size);cellGcm_rsx_process_fifo();
        // Submitted draws precede a still-pending CPU semaphore, as in original GCM.
        const u32 pending=fifo_size,label=(u32)(uintptr_t)cellGcmGetLabelAddress(9);
        word(label,0);word(label+16,0);
        fifo_emit(0x64,0x90);fifo_emit(0x68,1);fifo_emit(0x64,0xA0);fifo_emit(0x6C,9);
        word(cellGcm_control_guest_addr(),fifo_size);cellGcm_rsx_process_fifo();
        // GET exposes fetched bytes: it covers the acquire argument and stays within PUT.
        const u32 fetched=guest_word(cellGcm_control_guest_addr()+4);
        if(fetched<pending+16 || fetched>fifo_size || guest_word(label+16)) return 125;
        cellGcm_syscall_iounmap(0x100000,0x100000);
        if(guest_word(cellGcm_control_guest_addr()+4)!=fetched || guest_word(label+16)) return 126;
        const u64 completed=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        if(s_d3d.draw_count || s_d3d.queue_dirty || completed<=fence) return 124;
        u64 stamp=0;u32 samples=0;
        const int got_report = report(&stamp,&samples);
        fprintf(stderr,"[iounmap] first samples=%u timestamp=%llu fence=%llu initial=%llu completed=%llu\n",samples,(unsigned long long)stamp,(unsigned long long)s_d3d.fence_values[s_d3d.frame_index],(unsigned long long)fence,(unsigned long long)s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence));
        if(cellGcmResolveIO(0x120000) || !got_report || samples!=4096 || !stamp) return 122;
        word(label,1);cellGcm_rsx_process_fifo();
        if(guest_word(cellGcm_control_guest_addr()+4)!=fifo_size || guest_word(label+16)!=9) return 127;
        cellGcm_syscall_iomap(0x10200000,0x100000,0x100000);
        fifo_emit(0x17C8,1);
        fifo_emit(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);fifo_emit(NV4097_DRAW_ARRAYS,3u<<24);fifo_emit(NV4097_SET_BEGIN_END,0);
        word(cellGcm_control_guest_addr(),fifo_size);cellGcm_rsx_process_fifo();
        const int second_report = report(&stamp,&samples);
        fprintf(stderr,"[iounmap] remapped samples=%u timestamp=%llu\n",samples,(unsigned long long)stamp);
        if(!second_report || samples ||
           FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 123;
        /* Texture releases must retire in order before the acquire in this
         * same drain, and the final mapped release must retire at PUT. */
        fifo_emit(0x1A4,0x66606660);fifo_emit(0x1D6C,0x90);
        for(u32 value=7;value<=8;++value) {
            fifo_emit(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);
            fifo_emit(NV4097_DRAW_ARRAYS,3u<<24);fifo_emit(NV4097_SET_BEGIN_END,0);
            /* A back-end release swaps bytes 0 and 2 of what it stores. */
            if(value==7) fifo_emit(0x1D74,value); else fifo_emit(0x1D70,value<<16);
        }
        fifo_emit(0x64,0x90);fifo_emit(0x68,8);fifo_emit(0x64,0xA0);fifo_emit(0x6C,11);
        word(0x10280000,0);
        fifo_emit(0x1A4,0xFEED0001);fifo_emit(0x1D6C,0x180000);
        fifo_emit(NV4097_SET_BEGIN_END,RSX_PRIMITIVE_QUADS);
        fifo_emit(NV4097_DRAW_ARRAYS,3u<<24);fifo_emit(NV4097_SET_BEGIN_END,0);
        fifo_emit(0x1D74,0x1234ABCD);
        const HANDLE kick=(HANDLE)cellGcm_fifo_kick_event();
        word(cellGcm_control_guest_addr(),fifo_size);cellGcm_rsx_process_fifo();
        if(!kick || guest_word(label)!=8 || guest_word(label+16)!=11 || s_d3d.open_releases || s_d3d.draw_count ||
           guest_word(cellGcm_control_guest_addr()+4)!=fifo_size) return 128;
        /* PUT submitted the final release without waiting. Its fence wakes the
         * host, whose empty drain publishes it without another submission. */
        for(int n=0;n<50 && guest_word(0x10280000)!=0x1234ABCD;++n) {
            WaitForSingleObject(kick,100);cellGcm_rsx_process_fifo();
        }
        if(guest_word(0x10280000)!=0x1234ABCD || queued_completions() ||
           guest_word(cellGcm_control_guest_addr()+4)!=fifo_size) return 129;
        puts("Verified real GPU IO unmap completion, preserved pending FIFO and semaphore order, remapped bindings, ZPASS 4096 then 0, no implicit present");
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "texture_identity") || !strcmp(argv[1], "texture_identity_wrong_oracle"))) {
        const int wrong = !strcmp(argv[1], "texture_identity_wrong_oracle");
        const int result = texture_identity_probe(wrong);
        rsx_d3d12_backend_shutdown(); vm_shutdown();
        return wrong ? (result == 7 ? 1 : 2) : result;
    }
    if(argc==2 && !strcmp(argv[1],"center_coverage")) {
        if(cellGcmSetTile(2,0,0x190000,0x10000,512,7,0,0)) return 200;
        static u8 rgba[128*128*4];
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x190000);
        method(NV4097_SET_SURFACE_FORMAT,0x4148);
        method(NV4097_SET_SURFACE_PITCH_A,512);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        method(NV4097_SET_STENCIL_TEST_ENABLE,0);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF000000);
        /* Move the right edge to x=32.25, then 32.75. Check all four
         * samples individually and bracket them with standard coverage. */
        const u32 expected[4]={1,0,4,3};
        for(int i=0;i<4;++i) {
            method(NV4097_SET_ANTI_ALIASING_CONTROL,0xffff0001u);
            method(NV4097_CLEAR_SURFACE,0xf0);
            method(NV4097_SET_ANTI_ALIASING_CONTROL,i==1||i==2?0xffff0000u:0xffff0001u);
            const float edge=(i<2?0.25f:0.75f)/32.f;
            u32 bits;memcpy(&bits,&edge,4);
            local_word(0x20020,bits);local_word(0x20040,bits);
            if(!d3d12_report(NULL,0x17CC,1,NULL,NULL) || !d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 201;
            draw();u64 stamp;u32 n;
            if(!report(&stamp,&n) || !native_sample_snapshot(off_rt_find(0x190000),0,rgba)) return 202;
            unsigned covered=0;
            for(unsigned j=0;j<4;++j) {
                const u8* v=rgba+4*((64+j/2)*128+64+j%2);
                if((v[0]!=0 && v[0]!=255) || v[0]!=v[1] || v[1]!=v[2] || v[3]!=255) return 203;
                covered+=v[0]!=0;
            }
            fprintf(stderr,"edge %d covered=%u ZPASS=%u\n",i,covered,n);
            if(covered!=expected[i] || n!=64u*(128+expected[i])) return 204;
        }
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "depth_bounds")) {
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);
        method(NV4097_SET_STENCIL_TEST_ENABLE,0);
        method(NV4097_SET_DEPTH_BOUNDS_TEST_ENABLE,1);
        // Stored depth 0x400000 is about 0.25. Inverted intervals and intervals
        // outside [0,1] pass exactly the stored values inside them.
        static const struct { float min,max; u32 clear,expected; } phases[]={
            {0.1f,0.3f,0x4000005A,4096},{0.4f,0.7f,0x4000005A,0},{0.1f,0.3f,0x4000005A,4096},
            {0.3f,0.1f,0x4000005A,0},{-1.0f,2.0f,0x4000005A,4096},
            {1.5f,2.0f,0xFFFFFF5A,0},{0.5f,2.0f,0xFFFFFF5A,4096},
            {-2.0f,-1.0f,0x0000005A,0},{-1.0f,0.0f,0x0000005A,4096}};
        for(u32 i=0;i<sizeof phases/sizeof phases[0];++i) {
            method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,phases[i].clear);
            method(NV4097_CLEAR_SURFACE,3);
            scalar(NV4097_SET_DEPTH_BOUNDS_MIN,phases[i].min);
            scalar(NV4097_SET_DEPTH_BOUNDS_MAX,phases[i].max);
            if(!d3d12_report(NULL,0x17CC,1,NULL,NULL) || !d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 120;
            draw();
            u64 stamp;u32 n=0;
            if(!report(&stamp,&n) || n!=phases[i].expected) {
                fprintf(stderr,"depth bounds phase %u samples %u\n",i,n);
                return 121;
            }
        }
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "depth_bounds_no_depth")) {
        method(NV4097_SET_DEPTH_TEST_ENABLE, 0);
        method(NV4097_SET_STENCIL_TEST_ENABLE, 0);
        method(NV4097_SET_DEPTH_BOUNDS_TEST_ENABLE, 1);
        method(NV4097_SET_SURFACE_ZETA_OFFSET,0);
        draw(); return 114;
    }
    if(argc==2 && (!strcmp(argv[1],"zcull_views") || !strcmp(argv[1],"zcull_views_ambiguous") ||
                   !strcmp(argv[1],"zcull_views_aa4_consumer"))) {
        const int consumer=!strcmp(argv[1],"zcull_views_aa4_consumer");
        // Pitches fit four samples, so only the written AA0 contents can refuse AA4.
        if(consumer) {method(NV4097_SET_SURFACE_PITCH_A,512);method(NV4097_SET_SURFACE_PITCH_Z,512);}
        CellGcmZcullInfo plain={0x100000,128,128,0,2,0,0,1,5,128,255,1};
        CellGcmZcullInfo aa4=plain;aa4.width=aa4.height=64;aa4.aaFormat=4;aa4.cullStart=0x10000;
        local_word(0x100000,0x12345678);
        UINT before=0,after=0;
        if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before)) ||
           rsx_zcull_set(0,&plain,0x200000) || rsx_zcull_set(4,&aa4,0x200000) ||
           off_ds_find(plain.offset)>=0 || guest_word(0xC0100000)!=0x12345678 ||
           rsx_zcull_find(plain.offset,2,0,64,64)!=0 || rsx_zcull_find(plain.offset,2,4,64,64)!=4) return 150;
        if(!strcmp(argv[1],"zcull_views_ambiguous")) {
            plain.cullStart=0x20000;
            if(rsx_zcull_set(5,&plain,0x200000)) return 151;
            draw();return 152;
        }
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF00);method(NV4097_CLEAR_SURFACE,3);
        if(!d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 153;
        draw();u64 stamp=0;u32 samples=0;
        if(!report(&stamp,&samples) || !stamp || samples!=4096) return 154;
        const int depth=off_ds_find(plain.offset);
        if(depth<0 || s_d3d.off_ds[depth].samples!=1 || !s_d3d.off_ds[depth].gen) return 155;
        ID3D12Resource* preserved=s_d3d.off_ds[depth].res;
        aa4.sRef=127;
        if(rsx_zcull_set(4,&aa4,0x200000) || off_ds_find(plain.offset)!=depth ||
           s_d3d.off_ds[depth].res!=preserved || !d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 156;
        draw();if(!report(&stamp,&samples) || samples ||
           FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 157;
        if(consumer) {
            // Depth-only: the written AA0 depth is the AA4 consumer's only source.
            method(NV4097_SET_SURFACE_COLOR_TARGET,0);
            method(NV4097_SET_SURFACE_FORMAT,0x4148);method(NV4097_SET_ANTI_ALIASING_CONTROL,0xFFFF0001);
            draw();d3d12_submit(NULL);return 158;
        }
        puts("GPU ZCULL views: AA0/AA4 metadata share depth address without allocating samples; real AA0 ZPASS 4096/0 survives inactive rebind, no implicit present");
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if(argc==2 && !strcmp(argv[1],"zcull_partial_probe")) {
        puts("{\"probe\":\"ps3-native-zcull-partial-v1\",\"backend\":\"d3d12\",\"surface\":[64,64],\"scissors\":[64,32,16,32]}");
        const int passed=zcull_partial_cases(probe_emit,probe_read,probe_bind,0);
        printf("{\"probe_complete\":%s,\"counter_semantics_verified\":false}\n",passed?"true":"false");
        rsx_d3d12_backend_shutdown();vm_shutdown();return passed?0:1;
    }
    if (argc == 2 && !strncmp(argv[1], "zcull_alias_", 12)) {
        CellGcmZcullInfo first_region = {0x100000,64,64,0,2,0,0,1,5,128,255,1};
        CellGcmZcullInfo second_region = first_region; second_region.offset = 0x110000;
        if (rsx_zcull_set(0, &first_region, 0x200000) || rsx_zcull_set(1, &second_region, 0x200000) ||
            !rsx_zcull_get(0)->bound || !rsx_zcull_get(1)->bound) return 98;
        if (!strcmp(argv[1], "zcull_alias_unused") || !strcmp(argv[1], "zcull_alias_dirty")) {
            second_region.bound = 0;
            if (rsx_zcull_set(1, &second_region, 0x200000)) return 99;
        }
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE, 0xFFFFFF00);
        method(NV4097_CLEAR_SURFACE,!strcmp(argv[1],"zcull_alias_reset_depth_stencil_missing")?1:3);
        const int color_only = !strcmp(argv[1], "zcull_alias_color_only");
        if (color_only) {
            method(NV4097_SET_SURFACE_ZETA_OFFSET, second_region.offset);
            method(NV4097_SET_DEPTH_BOUNDS_TEST_ENABLE, 1);
            method(NV4097_CLEAR_SURFACE, 0xF0);
            const D3D12DrawRecord* clear = &s_d3d.draws[s_d3d.draw_count-1];
            if (!clear->is_clear || clear->zeta_off || clear->zcull_region != -1) return 107;
            method(NV4097_SET_DEPTH_BOUNDS_TEST_ENABLE, 0);
            method(NV4097_SET_SURFACE_ZETA_OFFSET, first_region.offset);
        }
        if (!strcmp(argv[1], "zcull_alias_pending")) {
            method(NV4097_SET_SURFACE_ZETA_OFFSET, second_region.offset);
            method(NV4097_SET_SCISSOR_HORIZONTAL,16u<<16);
            method(NV4097_CLEAR_SURFACE, 1);
            method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);draw();return 103;
        }
        if(!strncmp(argv[1],"zcull_alias_reset",17)) {
            const int depth_only=strstr(argv[1],"_depth")!=NULL;
            if(depth_only && strcmp(argv[1],"zcull_alias_reset_depth_stencil_missing")) {
                method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF5A);method(NV4097_CLEAR_SURFACE,3);
                method(NV4097_SET_SURFACE_ZETA_OFFSET,second_region.offset);
                method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF6B);method(NV4097_CLEAR_SURFACE,3);
            }
            method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
            if(!d3d12_report(NULL,0x17CC,1,NULL,NULL)) return 3;
            UINT before=0,after=0;s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before);
            for(u32 stage=0;stage<4;++stage) {
                const u32 n=stage&1,offset=n?0x110000:0x100000;
                method(NV4097_SET_SURFACE_ZETA_OFFSET,offset);
                method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0xFFFFFF00|(n?0x6B:0x5A));
                method(NV4097_CLEAR_SURFACE,depth_only?1:3);
                if(stage==0 && !strcmp(argv[1],"zcull_alias_reset_depth_stencil_missing")) {
                    method(NV4097_SET_STENCIL_TEST_ENABLE,1);draw();
                    u64 timestamp=0;u32 samples=0;report(&timestamp,&samples);return 11;
                }
                if(stage==1 && !strcmp(argv[1],"zcull_alias_reset_stale")) {
                    method(NV4097_SET_SURFACE_ZETA_OFFSET,0x100000);
                    if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 8;
                    draw();u64 timestamp=0;u32 samples=UINT32_MAX;u8 pixel[4];
                    const u8 expected[]={0,0,0x5A,0x80};
                    if(!report(&timestamp,&samples) || samples || !depth_pixel(0x100000,pixel) || memcmp(pixel,expected,4)) return 8;
                    puts("GPU ZCULL alias: retained depth and stencil survive A-B-A without another clear; real ZPASS remains zero");
                    rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
                }
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 4;
                draw();u64 stamp=0;u32 count=0;
                const int wrong=strstr(argv[1],"wrong_oracle")!=NULL;
                if(!report(&stamp,&count) || count!=(4096u^(wrong?1u:0u))) return wrong?1:5;
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 6;
                draw();if(!report(&stamp,&count) || count) return 7;
                if(stage) {
                    u8 rgba[4];const u8 expected[]={0,0,n?0x5A:0x6B,0x80};
                    if(!depth_pixel(n?0x100000:0x110000,rgba) || memcmp(rgba,expected,4)) return 9;
                }
            }
            if(depth_only) {
                method(NV4097_SET_ZSTENCIL_CLEAR_VALUE,0x1234568E);method(NV4097_CLEAR_SURFACE,2);
                method(NV4097_SET_DEPTH_FUNC,0x202);method(NV4097_SET_STENCIL_TEST_ENABLE,1);
                method(NV4097_SET_STENCIL_FUNC,0x202);method(NV4097_SET_STENCIL_FUNC_REF,0x8E);
                method(NV4097_SET_STENCIL_FUNC_MASK,255);
                if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 12;
                draw();u64 stamp=0;u32 count=0;u8 rgba[4];const u8 expected[]={0,0,0x8E,0x80};
                if(!report(&stamp,&count) || count!=4096 || !depth_pixel(0x110000,rgba) || memcmp(rgba,expected,4)) return 13;
            }
            if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 10;
            puts("GPU overlapping ZCULL storage: ordered full clears, ZPASS 4096/0, four switches, other surface depth/stencil retained, no present; no stale-history or NV47-stat claim");
            rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
        }
        u64 stamp; u32 samples;
        if (!d3d12_report(NULL, 0x17CC, 1, NULL, NULL)) return 100;
        draw(); if (!report(&stamp, &samples) || samples != 4096) return 101;
        if(!strncmp(argv[1],"zcull_alias_empty_clear",23)) {
            const int first=off_ds_find(first_region.offset);
            if(first<0 || off_ds_find(second_region.offset)>=0) return 180;
            const u32 pending=s_d3d.draw_count,owners=s_d3d.zcull_clear_owner;
            const u64 generation=s_d3d.off_ds[first].gen;
            const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
            method(NV4097_SET_SURFACE_ZETA_OFFSET,second_region.offset);
            for(u32 axis=0;axis<3;++axis) {
                method(NV4097_SET_SCISSOR_HORIZONTAL,axis==0?(16u<<16)|64u:axis==2?0:64u<<16);
                method(NV4097_SET_SCISSOR_VERTICAL,axis==1?(16u<<16)|64u:64u<<16);
                method(NV4097_CLEAR_SURFACE,3);
                if(s_d3d.draw_count!=pending || s_d3d.zcull_clear_owner!=owners ||
                   s_d3d.off_ds[first].gen!=generation || off_ds_find(second_region.offset)>=0 ||
                   s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)!=fence) return 181;
            }
            method(NV4097_SET_SURFACE_ZETA_OFFSET,first_region.offset);
            method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
            if(!d3d12_report(NULL,0x17C8,1,NULL,NULL)) return 182;
            draw();const int wrong=strstr(argv[1],"wrong_oracle")!=NULL;
            if(!report(&stamp,&samples) || samples!=(wrong?1u:0u)) return wrong?1:183;
            puts("GPU empty scissored clears: both outside axes and zero width preserve pending work, ZCULL ownership, actual depth, fences and surface lifetime");
            rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
        }
        if(!strcmp(argv[1],"zcull_alias_partial_texture") || !strcmp(argv[1],"zcull_alias_depth_texture_stencil")) {
            const int depth_only=strstr(argv[1],"_stencil")!=NULL;
            method(NV4097_SET_SURFACE_ZETA_OFFSET,second_region.offset);
            method(NV4097_SET_SCISSOR_HORIZONTAL,(depth_only?64u:32u)<<16);
            method(NV4097_SET_SCISSOR_VERTICAL,(depth_only?64u:32u)<<16);
            method(NV4097_CLEAR_SURFACE,depth_only?1:3);
            if(!d3d12_submit(NULL)) return 184;
            u8 pixel[4];depth_pixel(second_region.offset,pixel);return 185;
        }
        if(!strcmp(argv[1],"zcull_alias_partial_corner")) {
            method(NV4097_SET_SURFACE_ZETA_OFFSET,second_region.offset);
            method(NV4097_SET_SCISSOR_HORIZONTAL,32u<<16);method(NV4097_SET_SCISSOR_VERTICAL,16u<<16);
            method(NV4097_CLEAR_SURFACE,3);
            method(NV4097_SET_SCISSOR_HORIZONTAL,16u<<16);method(NV4097_SET_SCISSOR_VERTICAL,32u<<16);
            method(NV4097_CLEAR_SURFACE,3);
            method(NV4097_SET_SCISSOR_HORIZONTAL,32u<<16);draw();return 186;
        }
        if (!strcmp(argv[1], "zcull_alias_no_depth")) {
            if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 108;
            method(NV4097_SET_DEPTH_TEST_ENABLE, 0);method(NV4097_SET_STENCIL_TEST_ENABLE, 0);
            method(NV4097_SET_SURFACE_ZETA_OFFSET, second_region.offset);draw();
            if (s_d3d.draws[s_d3d.draw_count-1].zeta_off || !report(&stamp, &samples) || samples != 4096) return 109;
            method(NV4097_SET_SURFACE_ZETA_OFFSET, first_region.offset);
            method(NV4097_SET_DEPTH_TEST_ENABLE, 1);
        }
        if (!strcmp(argv[1], "zcull_alias_live")) {
            method(NV4097_SET_SURFACE_ZETA_OFFSET, second_region.offset);
            method(NV4097_SET_SCISSOR_HORIZONTAL,16u<<16);
            method(NV4097_CLEAR_SURFACE, 3);
            method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);draw();return 104;
        }
        if (!strcmp(argv[1], "zcull_alias_dirty")) {
            second_region.bound = 1; rsx_zcull_set(1, &second_region, 0x200000); return 102;
        }
        if (color_only) {
            method(NV4097_SET_SURFACE_ZETA_OFFSET, second_region.offset);
            method(NV4097_CLEAR_SURFACE, 0xF0);
            method(NV4097_SET_SURFACE_ZETA_OFFSET, first_region.offset);
        }
        if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 105;
        draw(); if (!report(&stamp, &samples) || samples) return 106;
        puts("Verified real GPU ZPASS 4096 then 0: unused ZCULL aliases preserve depth across submissions");
        rsx_d3d12_backend_shutdown(); vm_shutdown(); return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "main_clear_", 11)) {
        const int wrong=!strcmp(argv[1],"main_clear_wrong_oracle");
        if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
           !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 146;
        const u32 io=0x80000,ea=cellGcmResolveIO(io),pitch=320;
        if(ea!=0x10080000) return 147;
        memset(vm_base+ea-16,0xA5,pitch*64+32);
        method(NV4097_SET_CONTEXT_DMA_COLOR_A,CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,!strcmp(argv[1],"main_clear_unmapped")?0x200000:io);
        method(NV4097_SET_SURFACE_PITCH_A,!strcmp(argv[1],"main_clear_pitch")?pitch-32:pitch);
        if(!strcmp(argv[1],"main_clear_offset")) method(NV4097_SET_SURFACE_COLOR_AOFFSET,io+4);
        if(!strcmp(argv[1],"main_clear_format")) method(NV4097_SET_SURFACE_FORMAT,0x144);
        if(!strcmp(argv[1],"main_clear_multisample")) method(NV4097_SET_SURFACE_FORMAT,0x3148);
        if(!strcmp(argv[1],"main_clear_tiled") && cellGcmSetTile(12,1,io,0x10000,512,0,0,0)) return 148;
        UINT before=0,after=0;
        if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 149;
        const u32 patterns[]={0xFF123456,0,0xFFFFFFFF,0x7FDCBA98};
        for(u32 n=0;n<4;++n) {
            const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
            method(NV4097_SET_COLOR_CLEAR_VALUE,patterns[n]);
            method(NV4097_CLEAR_SURFACE,!strcmp(argv[1],"main_clear_partial_channels")?0x10:0xF0);
            if(s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<=fence) return 150;
            for(u32 y=0;y<64;++y) {
                for(u32 x=0;x<64;++x) if(guest_word(ea+y*pitch+x*4)!=(patterns[n]^(wrong?1u:0u))) return wrong?1:151;
                for(u32 x=256;x<pitch;++x) if(vm_base[ea+y*pitch+x]!=0xA5) return 152;
            }
        }
        method(NV4097_SET_SCISSOR_HORIZONTAL,16u|(16u<<16));
        method(NV4097_SET_SCISSOR_VERTICAL,16u|(16u<<16));
        method(NV4097_SET_COLOR_CLEAR_VALUE,0x01020304);method(NV4097_CLEAR_SURFACE,0xF0);
        for(u32 y=0;y<64;++y) for(u32 x=0;x<64;++x)
            if(guest_word(ea+y*pitch+x*4)!=((x>=16 && x<32 && y>=16 && y<32)?0x01020304:patterns[3])) return 153;
        for(u32 y=0;y<64;++y) for(u32 x=256;x<pitch;++x) if(vm_base[ea+y*pitch+x]!=0xA5) return 154;
        for(u32 i=0;i<16;++i) if(vm_base[ea-16+i]!=0xA5 || vm_base[ea+pitch*64+i]!=0xA5) return 155;
        if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 156;
        puts("Real GPU main-memory clears: four ARGB patterns, padded rows, scissor preservation, coherent big-endian copyout, completed fences, unchanged canaries and no presentation");
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "surface_dma_", 12)) {
        if (cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
            !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 140;
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);
        method(NV4097_SET_CONTEXT_DMA_COLOR_B,CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
        method(NV4097_SET_CONTEXT_DMA_ZETA,CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
        method(NV4097_SET_DEPTH_TEST_ENABLE,0);method(NV4097_SET_STENCIL_TEST_ENABLE,0);
        if(state.surface_color_dma[0]!=CELL_GCM_CONTEXT_DMA_MEMORY_FRAME_BUFFER ||
           state.surface_color_dma[1]!=CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER ||
           state.surface_zeta_dma!=CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER) return 141;
        if (!strcmp(argv[1],"surface_dma_main") || !strcmp(argv[1],"surface_dma_draw"))
            method(NV4097_SET_CONTEXT_DMA_COLOR_A,CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
        if (!strcmp(argv[1],"surface_dma_main")) method(NV4097_SET_SURFACE_FORMAT,0x144);
        if (!strcmp(argv[1],"surface_dma_unbound")) method(NV4097_SET_CONTEXT_DMA_COLOR_A,0);
        if (!strcmp(argv[1],"surface_dma_draw")) { draw();return 142; }
        method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF123456);
        if (!strcmp(argv[1],"surface_dma_depth")) { method(NV4097_CLEAR_SURFACE,3);return 143; }
        method(NV4097_CLEAR_SURFACE,0xF0);
        if(!d3d12_submit(NULL)) return 144;
        u8 actual[4];const u8 expected[4]={0x12,0x34,0x56,0xFF};
        const int rt=off_rt_find(0x180000);
        if(rt<0 || !texture_pixel_at(0x180000,32,32,actual) || memcmp(actual,expected,4)) return 145;
        // Rebinding active A without consuming it cannot access main memory.
        method(NV4097_SET_CONTEXT_DMA_COLOR_A,CELL_GCM_CONTEXT_DMA_MEMORY_HOST_BUFFER);
        method(NV4097_SET_CONTEXT_DMA_COLOR_A,CELL_GCM_CONTEXT_DMA_MEMORY_FRAME_BUFFER);
        puts("GPU: unused main/unbound surface contexts preserved; local clear pixels verified; active unsupported main/depth access remains guarded");
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "zcull_msaa_", 11)) {
        CellGcmZcullInfo region = {0x100000,64,64,0,2,3,0,1,5,128,255,1};
        if (!strcmp(argv[1], "zcull_msaa_dirty")) {
            method(NV4097_SET_SURFACE_COLOR_AOFFSET, 0x180000);
            method(NV4097_CLEAR_SURFACE, 3);
            if (!d3d12_submit(NULL)) return 132;
            const int depth = off_ds_find(region.offset);
            if (depth < 0 || !s_d3d.off_ds[depth].gen) return 139;
        }
        if (!strcmp(argv[1], "zcull_msaa_unknown") || !strcmp(argv[1],"zcull_msaa_4_registration")) region.aaFormat = 4;
        local_word(0x100000, 0x12345678);
        const u64 fence = s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        UINT before, after;
        if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &before)) ||
            rsx_zcull_set(0, &region, 0x200000) || rsx_zcull_find(region.offset,2,region.aaFormat,64,64) != 0 ||
            memcmp(rsx_zcull_get(0), &region, sizeof region) || off_ds_find(region.offset) >= 0 ||
            guest_word(0xC0100000) != 0x12345678) return 133;
        region.offset = 0x110000;
        if (rsx_zcull_set(1, &region, 0x200000) || rsx_zcull_find(region.offset,2,region.aaFormat,64,64) != 1 ||
            off_ds_find(region.offset) >= 0) return 134;
        region.bound = 0;
        if (rsx_zcull_set(1, &region, 0x200000)) return 135;
        method(NV4097_SET_SURFACE_FORMAT, 0x3148);
        if (!strcmp(argv[1], "zcull_msaa_draw")) { draw(); return 136; }
        if (!strcmp(argv[1],"zcull_msaa_unknown")) { method(NV4097_SET_SURFACE_FORMAT,0x4148);draw();return 136; }
        if (!strcmp(argv[1], "zcull_msaa_clear")) {
            method(NV4097_SET_SURFACE_FORMAT, 0x4148); // Unsupported four-sample mode remains guarded.
            method(NV4097_CLEAR_SURFACE, 3); return 137;
        }
        if (s_d3d.queue_dirty || s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence) < fence ||
            FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &after)) || before != after) return 138;
        puts("ZCULL MSAA registration preserves physical bytes, unused aliases, region identity and GPU completion; depth sample contents remain uninitialized and unsupported consumers remain blocked");
        rsx_d3d12_backend_shutdown(); vm_shutdown(); return 0;
    }
    if(argc==2 && !strncmp(argv[1],"color_local_",12)) return color_local_probe(argv[1]+12);
    if(argc==2 && !strncmp(argv[1],"color_blit_",11)) return color_blit_probe(argv[1]+11);
    if(argc==2 && !strcmp(argv[1],"color_download_tiled")) return color_download_tiled();
    if (argc == 2 && !strncmp(argv[1], "color_download_", 15)) {
        extern int cellGcm_syscall_tile(u32,u32,u32,u32,u32,u32,u32,u32,int);
        if(cellGcm_syscall_bringup(0x200000)!=0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE,VM_RSX_CONTEXT_SIZE) ||
           !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE+0x40,VM_RSX_CONTEXT_BASE+0x200000)) return 165;
        const u32 io=0x80000,ea=cellGcmResolveIO(io),pitch=320;
        memset(vm_base+ea-16,0xA5,pitch*64+32);
        if(!strcmp(argv[1],"color_download_full") && vm_watch_active()) {
            const int check=watched_local_rows();
            if(check) return check;
            cellGcm_syscall_set_fifo(0,0);
            fifo_size=0;
        }
        const int initial=strstr(argv[1],"_initial")!=NULL;
        const int alias=!strcmp(argv[1],"color_download_initial_alias");
        const int wrong=strstr(argv[1],"wrong_oracle")!=NULL;
        const u32 source=!strcmp(argv[1],"color_download_zero")?0:0x100000;
        if(!strcmp(argv[1],"color_download_initial_nonzero") ||
           !strcmp(argv[1],"color_download_uninitialized")) local_word(source+0xFFFC,1);
        if(cellGcm_syscall_tile(2,0,source,0x10000,512,7,16,0,1)) return 166;
        if(!strcmp(argv[1],"color_download_initial_rebind")) {
            if(cellGcm_syscall_tile(2,0,0,0,0,0,0,0,0)) return 172;
            local_word(source+0xFFFC,1);
            if(cellGcm_syscall_tile(2,0,source,0x10000,512,7,16,0,1)) return 173;
        }
        method(NV4097_SET_SURFACE_COLOR_AOFFSET,source);
        method(NV4097_SET_SURFACE_FORMAT,0x108);
        method(NV4097_SET_SURFACE_PITCH_A,512);
        if(!strcmp(argv[1],"color_download_uninitialized")) method(NV4097_SET_SCISSOR_HORIZONTAL,32u<<16);
        if(alias) method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,32u<<16);
        if(!initial || alias) {
        method(NV4097_SET_COLOR_CLEAR_VALUE,0x7FDCBA98);method(NV4097_CLEAR_SURFACE,0xF0);
        method(NV4097_SET_SCISSOR_HORIZONTAL,16u<<16|16u);method(NV4097_SET_SCISSOR_VERTICAL,16u<<16|16u);
        method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF123456);method(NV4097_CLEAR_SURFACE,0xF0);
        }
        if(!strcmp(argv[1],"color_download_initial_reports")) {
            method(NV4097_SET_SURFACE_COLOR_AOFFSET,0x180000);method(NV4097_SET_SURFACE_PITCH_A,256);
            method(NV4097_SET_DEPTH_TEST_ENABLE,0);probe_emit(0x17C8,1);probe_emit(0x17CC,1);draw();
        }
        UINT before=0,after=0;
        if(FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&before))) return 167;
        const u64 fence=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        if(!strcmp(argv[1],"color_download_no_backend")) s_d3d12_backend.copy_color_to_main=NULL;
        /* One release aliases the first pixel and must be overwritten by
         * the copy. A second release outside the rectangle must survive. */
        const int ordered=!strcmp(argv[1],"color_download_reports");
        const u32 marker=ea+pitch*64+64;
        if(ordered) {
            word(marker,0);
            if(!d3d12_queue_release(NULL,marker,0x12345678u,1) ||
               !d3d12_queue_main_store(NULL,ea,(const u8[]){0xAB,0xCD,0xEF,0},4) ||
               guest_word(ea)!=0xA5A5A5A5u || guest_word(marker)) return 191;
        }
        const int clipped=!strcmp(argv[1],"color_download_clip");
        for(u32 part=0;part<(clipped?1u:2u);++part) {
            const u32 width=clipped?64:32;
            fifo_emit((3u<<13)|0x184,0xFEED0001);fifo_emit((3u<<13)|0x300,0xA);
            fifo_emit((3u<<13)|0x304,pitch<<16);fifo_emit((3u<<13)|0x30C,!strcmp(argv[1],"color_download_unmapped")?0x200000:io+part*128+(clipped?4:0));
            fifo_emit((6u<<13)|0x184,0xFEED0000);fifo_emit((6u<<13)|0x198,0x313371C3);
            fifo_emit((6u<<13)|0x300,3);fifo_emit((6u<<13)|0x304,3);
            fifo_emit((6u<<13)|0x308,clipped?(12u<<16|20u):0);
            fifo_emit((6u<<13)|0x30C,clipped?(8u<<16|20u):(64u<<16|64u));
            fifo_emit((6u<<13)|0x310,0);fifo_emit((6u<<13)|0x314,64u<<16|width);
            fifo_emit((6u<<13)|0x318,!strcmp(argv[1],"color_download_scaled")?0x80000:0x100000);
            fifo_emit((6u<<13)|0x31C,0x100000);fifo_emit((6u<<13)|0x400,64u<<16|width);
            fifo_emit((6u<<13)|0x404,0x20000|512);fifo_emit((6u<<13)|0x408,source+part*128);
            fifo_emit((6u<<13)|0x40C,0);
        }
        cellGcm_syscall_set_fifo(fifo_size,0);cellGcm_rsx_process_fifo();
        if(ordered && (guest_word(marker)!=0x12345678u || d3d12_releases_outstanding(NULL) ||
                       rsx_queued_stores || s_d3d.queue_dirty || batches_in_flight())) return 192;
        for(u32 y=0;y<64;++y) for(u32 x=0;x<pitch/4;++x) {
            const int copied=clipped?(x>=21 && x<41 && y>=12 && y<20):x<64;
            const u32 sx=clipped?x-1:x;
            u32 expected=copied?(initial?0:((sx>=16 && sx<32 && y>=16 && y<32)?0xFF123456:0x7FDCBA98)):0xA5A5A5A5;
            if(wrong && !x && !y) expected^=1;
            if(guest_word(ea+y*pitch+x*4)!=expected) return wrong?1:168;
        }
        for(u32 n=0;n<16;++n) if(vm_base[ea-16+n]!=0xA5 || vm_base[ea+pitch*64+n]!=0xA5) return 169;
        if(!strcmp(argv[1],"color_download_initial_retained")) {
            /* Odd height, partial rows and a crossing of a 1 MiB IO page.
             * Neither worker may touch the padding or outlive its scratch. */
            enum { W=509, H=131, P=2112, S=2048 };
            if (vm_commit(0x10100000, 0x200000)) return 190;
            cellGcm_syscall_iomap(0x10100000,0x100000,0x200000);
            const u32 dest=cellGcmResolveIO(0x1e0000u);
            if(!dest || cellGcmResolveIO(0x200000u)!=dest+0x20000u) return 191;
            u8* input=malloc(S*H);
            if(!input) return 192;
            memset(vm_base+dest,0x9a,P*H);
            for(u32 y=0;y<H;++y) for(u32 x=0;x<W;++x) {
                const u32 v=(y<<24)|(x<<8)|0x4b;
                memcpy(input+y*S+4*x,&v,4);
            }
            u8 scratch[8*W];
            const ColorRows rows={input,scratch,guest_process_current(),dest+4,S,W*4,H,P};
            publish_split(rows);
            free(input);
            for(u32 y=0;y<H;++y) for(u32 x=0;x<P/4;++x) {
                const u32 actual=guest_word(dest+y*P+x*4);
                const u32 expected=x && x<=W ? (y<<24)|(0x4bu<<16)|(((x-1)&255)<<8)|((x-1)>>8) : 0x9a9a9a9a;
                if(actual!=expected) return 193;
            }
            method(NV4097_SET_SURFACE_CLIP_HORIZONTAL,128u<<16);
            method(NV4097_SET_SCISSOR_HORIZONTAL,128u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
            method(NV4097_SET_COLOR_CLEAR_VALUE,0xFEDCBA98);method(NV4097_CLEAR_SURFACE,0xF0);
            if(!s_d3d12_backend.copy_color_to_main(NULL,source,512,io,pitch,64,64)) return 175;
            for(u32 y=0;y<64;++y) for(u32 x=0;x<pitch/4;++x)
                if(guest_word(ea+y*pitch+x*4)!=(x<64?0xFEDCBA98u:0xA5A5A5A5u)) return 176;
            /* The rest of a wide source is private until requested. A draw
             * between two transfers must retire the old readback. */
            const u32 out=io+0x10000,base=cellGcmResolveIO(out);
            memset(vm_base+base,0xA5,512*64);
            method(NV4097_SET_SCISSOR_HORIZONTAL,32u<<16|96u);
            method(NV4097_SET_COLOR_CLEAR_VALUE,0xFF345678);method(NV4097_CLEAR_SURFACE,0xF0);
            if(!s_d3d12_backend.copy_color_to_main(NULL,source,512,out,512,96,64)) return 185;
            const u64 ready=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
            for(u32 y=0;y<64;++y) for(u32 x=0;x<128;++x)
                if(guest_word(base+y*512+x*4)!=(x<96?0xFEDCBA98u:0xA5A5A5A5u)) return 186;
            if(!s_d3d12_backend.copy_color_to_main(NULL,source+384,512,out+384,512,32,64) ||
               s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)!=ready) return 187;
            for(u32 y=0;y<64;++y) for(u32 x=96;x<128;++x)
                if(guest_word(base+y*512+x*4)!=0xFF345678) return 188;
            if(!s_d3d12_backend.copy_color_to_main(NULL,source,512,out,512,96,64)) return 189;
            method(NV4097_SET_COLOR_CLEAR_VALUE,0xFFAABBCC);method(NV4097_CLEAR_SURFACE,0xF0);
            if(!s_d3d12_backend.copy_color_to_main(NULL,source+384,512,out+384,512,32,64) ||
               guest_word(base+384)!=0xFFAABBCC) return 190;
        }
        if(!strcmp(argv[1],"color_download_initial_wrap")) {
            if(s_d3d12_backend.copy_color_to_main(NULL,source+500,512,io,pitch,32,64)) return 177;
            puts("Initial colour transfer rejects a row that crosses the source pitch");
        }
        if(!strcmp(argv[1],"color_download_initial_reports")) {
            u64 first=0,last=0;u32 samples=0;
            if(!report(&first,&samples) || !first || samples!=4096 ||
               !s_d3d12_backend.copy_color_to_main(NULL,source,512,io,pitch,64,64) ||
               !report(&last,&samples) || last<first || samples!=4096) return 174;
        }
        if(!strcmp(argv[1],"color_download_reports")) {
            method(NV4097_SET_SCISSOR_HORIZONTAL,64u<<16);method(NV4097_SET_SCISSOR_VERTICAL,64u<<16);
            method(NV4097_SET_DEPTH_TEST_ENABLE,0);
            probe_emit(0x17C8,1);probe_emit(0x17CC,1);draw();
            u64 first=0,last=0;u32 samples=0;
            if(!s_d3d12_backend.copy_color_to_main(NULL,source,512,io,pitch,64,64) ||
               !report(&first,&samples) || !first || samples!=4096 ||
               !s_d3d12_backend.copy_color_to_main(NULL,source,512,io,pitch,64,64) ||
               !report(&last,&samples) || last<first || samples!=4096) return 171;
        }
        if(s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence)<=fence ||
           FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain,&after)) || before!=after) return 170;
        puts("GPU colour download: pending clears, two source windows or clipped unaligned destination, BE ARGB, real fences, preserved padding and no presentation");
        rsx_d3d12_backend_shutdown();vm_shutdown();return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "color_tile_", 11)) {
        extern int cellGcm_syscall_tile(u32, u32, u32, u32, u32, u32, u32, u32, int);
        const int single = strstr(argv[1], "single") != NULL;
        const CellGcmTileInfo* tiles=cellGcmGetTileInfo(0);
        for (u32 i=0;i<CELL_GCM_MAX_TILE_COUNT;++i)
            if (cellGcmGetTileInfo((u8)i)!=tiles+i) return 174;
        const u32 samples = single ? 1 : 2, pitch = 512;
        local_word(0x100000, 0x12345678);
        if (cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, pitch, 7, 16, 0, 1) ||
            cellGcmGetTileInfo(2)->format != 7 || !cellGcmGetTileInfo(2)->bound ||
            compressed_tile_range(0xFFFFF,1)!=-1 || compressed_tile_range(0xFFFFF,2)!=2 ||
            compressed_tile_range(0x10FFFF,1)!=2 || compressed_tile_range(0x110000,1)!=-1 ||
            cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, pitch, 7, 16, 0, 1) ||
            cellGcm_syscall_tile(2, 0, 0, 0, 0, 0, 0, 0, 0) || guest_word(0xC0100000) != 0x12345678 ||
            compressed_tile_range(0x100000,1)!=-1 ||
            cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, pitch, 7, 16, 0, 1)) return 120;
        if (!strcmp(argv[1], "color_tile_cpu")) return *(volatile u32*)(vm_base + 0xC0100000);
        method(NV4097_SET_SURFACE_COLOR_AOFFSET, 0x100000);
        method(NV4097_SET_SURFACE_FORMAT, single ? 0x108 : 0x3108);
        method(NV4097_SET_SURFACE_PITCH_A, !strcmp(argv[1], "color_tile_pitch") ? pitch / 2 : pitch);
        if (!strcmp(argv[1], "color_tile_draw")) { draw(); return 121; }
        UINT before = 0, after = 0;
        if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &before))) return 122;
        const u64 fence = s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        if (strstr(argv[1], "uninitialized") != NULL) method(NV4097_SET_SCISSOR_HORIZONTAL, 32u << 16);
        const u32 colors[] = {0xFF123456, 0, 0xFFFFFFFF, 0x7FDCBA98};
        for (u32 i = 0; i < 4; ++i) {
            method(NV4097_SET_COLOR_CLEAR_VALUE, colors[i]);
            method(NV4097_CLEAR_SURFACE, 0xF0);
            if (!d3d12_submit(NULL)) return 123;
            const int rt = off_rt_find(0x100000);
            if (rt < 0 || s_d3d.off_rt[rt].up || !s_d3d.off_rt[rt].compressed || s_d3d.off_rt[rt].samples != samples || !s_d3d.off_rt[rt].initialized) return 124;
            D3D12_RESOURCE_DESC desc;
            s_d3d.off_rt[rt].res->lpVtbl->GetDesc(s_d3d.off_rt[rt].res, &desc);
            if (desc.SampleDesc.Count != samples || desc.Width != 64 || desc.Height != 64) return 125;
            u8 pixel[4] = {0}, expected[4] = {(u8)(colors[i] >> 16), (u8)(colors[i] >> 8), (u8)colors[i], (u8)(colors[i] >> 24)};
            if (!strcmp(argv[1], "color_tile_wrong_oracle")) expected[0] ^= 1;
            const int read = texture_pixel(0x100000, pixel);
            if (!read || memcmp(pixel, expected, 4)) {
                fprintf(stderr, "color tile oracle read=%d pass=%u actual=%02X%02X%02X%02X expected=%02X%02X%02X%02X removed=%08lX\n",
                    read,i,pixel[0],pixel[1],pixel[2],pixel[3],expected[0],expected[1],expected[2],expected[3],
                    s_d3d.device->lpVtbl->GetDeviceRemovedReason(s_d3d.device));
                return !strcmp(argv[1], "color_tile_wrong_oracle") ? 1 : 126;
            }
        }
        method(NV4097_SET_COLOR_CLEAR_VALUE, 0xFF123456);
        method(NV4097_SET_SCISSOR_HORIZONTAL, 16u << 16 | 16u);
        method(NV4097_SET_SCISSOR_VERTICAL, 16u << 16 | 16u);
        method(NV4097_CLEAR_SURFACE, 0xF0);
        if (!d3d12_submit(NULL)) return 127;
        const u32 points[][2] = {{24,24}, {8,24}, {40,24}, {24,8}, {24,40}};
        for (u32 i = 0; i < 5; ++i) {
            u8 pixel[4];
            const u8 inside[] = {0x12,0x34,0x56,0xFF}, outside[] = {0xDC,0xBA,0x98,0x7F};
            if (!texture_pixel_at(0x100000, points[i][0], points[i][1], pixel) ||
                memcmp(pixel, i ? outside : inside, 4)) return 128;
        }
        if (!strcmp(argv[1], "color_tile_dirty_unbind")) {
            cellGcm_syscall_tile(2, 0, 0, 0, 0, 0, 0, 0, 0); return 129;
        }
        if (!single && (cellGcmSetDisplayBuffer(0, 0x100000, 256, 64, 64) ||
            d3d12_scanout(NULL, 0x100000, 256, 64, 64, CELL_GCM_DISPLAY_VSYNC) != -1)) return 131;
        if (s_d3d.queue_dirty || s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence) < fence ||
            FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &after)) || before != after) return 130;
        puts("Real GPU mode7 uniform/scissored single/two-sample clears, four RGBA patterns, retained contents, completed fences and no present; raster/sample order and physical encoding not certified");
        rsx_d3d12_backend_shutdown(); vm_shutdown(); return 0;
    }
    if ((argc == 2 || argc == 3) && !strncmp(argv[1], "compressed_", 11)) {
        const u32 compression=argc==3 && !strcmp(argv[2],"10") ? 10 : 9;
        if(argc==3 && compression!=10) return 98;
        extern int cellGcm_syscall_tile(u32, u32, u32, u32, u32, u32, u32, u32, int);
        local_word(0x100000, 0x12345678);
        if (cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, 512, compression, 16, 0, 1) ||
            cellGcmGetTileInfo(2)->format != compression || !cellGcmGetTileInfo(2)->bound ||
            cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, 512, compression, 16, 0, 1) ||
            cellGcm_syscall_tile(2, 0, 0, 0, 0, 0, 0, 0, 0) || guest_word(0xC0100000) != 0x12345678 ||
            cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, 512, compression, 16, 0, 1)) return 90;
        if (!strcmp(argv[1], "compressed_cpu_read")) return *(volatile u32*)(vm_base + 0xC0100000);
        if (!strcmp(argv[1], "compressed_cpu_write")) { *(volatile u32*)(vm_base + 0xC0100000) = 1; return 91; }
        if (!strcmp(argv[1], "compressed_copy")) { memcpy(vm_base + 0x10000000, vm_base + 0xC0100000, 64); return 91; }
        if (!strcmp(argv[1], "compressed_alias")) { cellGcm_syscall_tile(3, 0, 0x100000, 0x10000, 512, 0, 16, 0, 1); return 91; }
        if (strcmp(argv[1], "compressed_pitch")) method(NV4097_SET_SURFACE_PITCH_Z, 512);
        if (!strcmp(argv[1],"compressed_aa")) method(NV4097_SET_SURFACE_FORMAT,0x3148);
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE, 0xFFFFFF5A);
        if (strcmp(argv[1], "compressed_uninitialized")) method(NV4097_CLEAR_SURFACE, 3);
        u64 stamp = 0; u32 samples = 0;
        if (!d3d12_report(NULL, 0x17CC, 1, NULL, NULL)) return 92;
        draw(); if (!report(&stamp, &samples) || samples != 4096) return 93;
        if (!strcmp(argv[1], "compressed_dirty_unbind")) { cellGcm_syscall_tile(2, 0, 0, 0, 0, 0, 0, 0, 0); return 91; }
        if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 94;
        draw(); if (!report(&stamp, &samples) || samples) return 95;
        method(NV4097_SET_DEPTH_TEST_ENABLE, 0);
        method(NV4097_SET_STENCIL_TEST_ENABLE, 1);
        method(NV4097_SET_STENCIL_FUNC, 0x202); method(NV4097_SET_STENCIL_FUNC_MASK, 255);
        method(NV4097_SET_STENCIL_MASK, 0);
        for (u32 ref = 0x5A; ref <= 0x5B; ++ref) {
            method(NV4097_SET_STENCIL_FUNC_REF, ref);
            if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 96;
            draw(); if (!report(&stamp, &samples) || samples != (ref == 0x5A ? 4096 : 0)) return 97;
        }
        printf("Verified mode-%u tile metadata, unmodified unused unbind, real GPU visible/hidden geometry, retained depth and stencil; physical encoding remains unverified/guarded\n",compression);
        rsx_d3d12_backend_shutdown(); vm_shutdown(); return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "probe")) {
        puts("{\"probe\":\"ps3-native-zcull-v1\",\"backend\":\"d3d12\",\"width\":64,\"height\":64,\"samples\":1}");
        const int passed = zcull_probe_cases(probe_emit, probe_read, probe_bind, 0);
        if (passed) puts("{\"probe_complete\":true,\"counter_semantics_verified\":false}");
        rsx_d3d12_backend_shutdown(); vm_shutdown();
        return passed ? 0 : 83;
    }
    UINT presents_before = 0, presents_after = 0;
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_before))) return 2;
    u64 first = 0, second = 0; u32 count = 0;
    if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL) || !d3d12_report(NULL, 0x17CC, 1, NULL, NULL)) return 3;
    method(NV4097_SET_COLOR_CLEAR_VALUE, 0xFF000000);
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE, 0xFFFFFF00);
    if (argc == 2 && (!strncmp(argv[1], "report_", 7) || !strncmp(argv[1], "conditional_", 12))) {
        if (cellGcm_syscall_bringup(0x200000) != 0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE) ||
            !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE + 0x40, VM_RSX_CONTEXT_BASE + 0x200000)) return 86;
        fifo_emit(0x1A8, 0xFEED0001u);
        if (!strcmp(argv[1], "report_unmapped")) fifo_emit(0x1800, 0x01900000);
        else if (!strcmp(argv[1], "report_misaligned")) fifo_emit(0x1800, 0x01000001);
        else if (!strcmp(argv[1], "conditional_unmapped")) fifo_emit(0x1E98, 0x02900000);
        else if (!strcmp(argv[1], "conditional_mode")) fifo_emit(0x1E98, 0x03000000);
        else return 87;
        cellGcm_syscall_set_fifo(fifo_size, 0); cellGcm_rsx_process_fifo(); return 88;
    }
    if (argc == 2) {
        CellGcmZcullInfo uninitialized = {0x100000,64,64,0,2,0,0,1,5,128,255,1};
        if (rsx_zcull_set(0, &uninitialized, 0x200000)) return 60;
        if (!strcmp(argv[1], "zcull_format")) method(NV4097_SET_SURFACE_FORMAT, 0x128);
        draw(); u64 stamp; u32 samples;
        report(&stamp, &samples); return 61;
    }
    method(NV4097_CLEAR_SURFACE, 0xF3);
    for (u32 type = 2; type <= 5; ++type) {
        count = 0xCAFEBABE;
        if (d3d12_report(NULL, 0x1800, type << 24, &first, &count) || first != second || count != 0xCAFEBABE ||
            FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) ||
            presents_after != presents_before) return 18;
        second = first;
    }
    draw();
    if (!report(&first, &count) || count != 4096 || first < second) { fprintf(stderr, "visible samples=%u\n", count); return 4; }
    if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 5;
    draw();
    if (!report(&second, &count) || count || second < first) { fprintf(stderr, "preserved depth samples=%u\n", count); return 6; }
    if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 11;
    method(NV4097_SET_SCISSOR_HORIZONTAL, (16u << 16) | 8u);
    method(NV4097_SET_SCISSOR_VERTICAL, (16u << 16) | 8u);
    method(NV4097_CLEAR_SURFACE, 3);
    method(NV4097_SET_SCISSOR_HORIZONTAL, 64u << 16);
    method(NV4097_SET_SCISSOR_VERTICAL, 64u << 16);
    draw();
    if (!report(&first, &count) || count != 256 || first < second) return 12;
    if (!d3d12_report(NULL, 0x17CC, 0, NULL, NULL)) return 7;
    method(NV4097_CLEAR_SURFACE, 3);
    draw();
    if (!report(&second, &count) || count != 256 || second < first) return 8;
    for (u32 zeta = 1; zeta <= 2; ++zeta) {
        method(NV4097_SET_SURFACE_FORMAT, 0x108 | (zeta << 5));
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE, zeta == 1 ? 0xFFFF : 0xFFFFFF00);
        if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL) || !d3d12_report(NULL, 0x17CC, 1, NULL, NULL)) return 13;
        method(NV4097_CLEAR_SURFACE, 1);
        draw();
        if (!report(&first, &count) || count != 4096 || first < second) return 14;
        second = first;
    }
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) || presents_after != presents_before) return 9;
    method(NV4097_CLEAR_SURFACE, 0xF0);
    const u64 fence_before = s_d3d.fence_values[s_d3d.frame_index];
    method(0x1D6C, 0x90);
    method(0x1D74, 0x12345678);
    if (memcmp(vm_base + VM_HLE_INJECT_BASE + 0x90, "\x12\x34\x56\x78", 4) ||
        s_d3d.fence_values[s_d3d.frame_index] <= fence_before ||
        s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence) < s_d3d.fence_values[s_d3d.frame_index] ||
        FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) || presents_after != presents_before) return 17;
    if (!s_pending_display_content || s_d3d.draw_count) return 15;
    rsx_d3d12_backend_present();
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) || presents_after != presents_before + 1 || s_pending_display_content) return 16;
    for (u32 type = 2; type <= 6; ++type) {
        first = 0xAABBCCDD11223344ull; count = 0xCAFEBABE;
        if (d3d12_report(NULL, 0x1800, type << 24, &first, &count) || first != 0xAABBCCDD11223344ull || count != 0xCAFEBABE) return 10;
    }
    u32 preserved = 0;
    if (!report(&first, &preserved) || !d3d12_report(NULL, 0x17C8, 2, NULL, NULL) ||
        !report(&second, &count) || count != preserved || second < first) return 27;
    for (u32 type = 2; type <= 5; ++type) {
        first = 0xAABBCCDD11223344ull; count = 0xCAFEBABE;
        if (d3d12_report(NULL, 0x1800, type << 24, &first, &count) ||
            first != 0xAABBCCDD11223344ull || count != 0xCAFEBABE) return 28;
    }
    draw(); first = 0xAABBCCDD11223344ull; count = 0xCAFEBABE;
    if (d3d12_report(NULL, 0x1800, 2u << 24, &first, &count) || first != 0xAABBCCDD11223344ull || count != 0xCAFEBABE ||
        !d3d12_report(NULL, 0x17C8, 3, NULL, NULL) || !report(&first, &count) || count ||
        d3d12_report(NULL, 0x1800, 2u << 24, &second, &count)) return 29;
    CellGcmZcullInfo region = {0x100000,64,64,0,2,0,0,1,5,128,255,1};
    method(NV4097_SET_SURFACE_FORMAT, 0x148);
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE, 0xFFFFFF07);
    method(NV4097_CLEAR_SURFACE, 3);
    const u64 region_fence = s_d3d.fence_values[s_d3d.frame_index];
    if (rsx_zcull_set(0, &region, 0x200000) || !rsx_zcull_get(0)->bound ||
        s_d3d.fence_values[s_d3d.frame_index] <= region_fence ||
        s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence) < s_d3d.fence_values[s_d3d.frame_index]) return 40;
    method(NV4097_CLEAR_SURFACE, 3);
    if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 41;
    draw(); if (!report(&first, &count) || count != 4096) return 42;
    CellGcmZcullInfo unsupported_region = region; unsupported_region.aaFormat = 3;
    if (d3d12_set_zcull(NULL, 0, &unsupported_region) || rsx_zcull_get(0)->aaFormat) return 55;
    region.offset = 0x110000; region.cullStart = 4096;
    if (rsx_zcull_set(1, &region, 0x200000)) return 43;
    if (!report(&first, &count) || count != 4096) return 56;
    first = 0xAABBCCDD11223344ull; count = 0xCAFEBABE;
    if (d3d12_report(NULL, 0x1800, 2u << 24, &first, &count) || first != 0xAABBCCDD11223344ull || count != 0xCAFEBABE) return 57;
    method(NV4097_SET_SURFACE_ZETA_OFFSET, region.offset);
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE, 0xFFFFFF09); method(NV4097_CLEAR_SURFACE, 3);
    if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 44;
    draw(); if (!report(&first, &count) || count != 4096) return 45;
    region = *rsx_zcull_get(0); region.bound = 0;
    if (rsx_zcull_set(0, &region, 0x200000)) return 46;
    region.bound = 1;
    if (rsx_zcull_set(0, &region, 0x200000)) return 47;
    method(NV4097_SET_SURFACE_ZETA_OFFSET, region.offset);
    if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 48;
    draw(); if (!report(&first, &count) || count) return 49;
    method(NV4097_SET_DEPTH_TEST_ENABLE, 0); method(NV4097_SET_STENCIL_TEST_ENABLE, 1);
    method(NV4097_SET_STENCIL_FUNC, 0x202); method(NV4097_SET_STENCIL_FUNC_REF, 7);
    method(NV4097_SET_STENCIL_FUNC_MASK, 255); method(NV4097_SET_STENCIL_MASK, 0);
    draw(); if (!report(&first, &count) || count != 4096) return 50;
    method(NV4097_SET_SURFACE_ZETA_OFFSET, 0x110000);
    if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 51;
    draw(); if (!report(&first, &count) || count) return 52;
    for (u32 i = 0; i < 2; ++i) {
        region = *rsx_zcull_get(i); region.bound = 0;
        if (rsx_zcull_set(i, &region, 0x200000)) return 53;
    }
    method(NV4097_SET_STENCIL_TEST_ENABLE, 0);
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) || presents_after != presents_before + 1) return 54;
    /* Packed NV47 counters remain unsupported after reset and while disabled;
     * neither an empty draw interval nor ZPASS establishes their bit layout. */
    if (!d3d12_report(NULL, 0x17C8, 2, NULL, NULL)) return 62;
    method(NV4097_SET_ZCULL_STATS_ENABLE, 0);
    if (state.zcull_stats_enable) return 63;
    draw();
    for (u32 type = 2; type <= 5; ++type) {
        first = 0xAABBCCDD11223344ull; count = 0xCAFEBABE;
        if (d3d12_report(NULL, 0x1800, type << 24, &first, &count) ||
            first != 0xAABBCCDD11223344ull || count != 0xCAFEBABE) return 64;
    }
    method(NV4097_SET_ZCULL_STATS_ENABLE, 1); draw();
    method(NV4097_SET_ZCULL_STATS_ENABLE, 0);
    for (u32 type = 2; type <= 5; ++type) {
        first = 0xAABBCCDD11223344ull; count = 0xCAFEBABE;
        if (d3d12_report(NULL, 0x1800, type << 24, &first, &count) ||
            first != 0xAABBCCDD11223344ull || count != 0xCAFEBABE) return 65;
    }
    if (!d3d12_report(NULL, 0x17C8, 2, NULL, NULL)) return 66;
    draw();
    first = 0xAABBCCDD11223344ull; count = 0xCAFEBABE;
    if (d3d12_report(NULL, 0x1800, 2u << 24, &first, &count) ||
        first != 0xAABBCCDD11223344ull || count != 0xCAFEBABE) return 67;
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) ||
        presents_after != presents_before + 1) return 68;
    /* Conditional rendering reads a completed report once per SET_RENDER_ENABLE,
     * latches that predicate, and preserves the accumulating ZPASS count. */
    const u32 predicate = 0x10010000;
    method(NV4097_SET_DEPTH_TEST_ENABLE, 1); method(NV4097_SET_DEPTH_MASK, 0);
    method(NV4097_SET_ZSTENCIL_CLEAR_VALUE, 0xFFFFFF00); method(NV4097_CLEAR_SURFACE, 3);
    if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL) || !d3d12_report(NULL, 0x17CC, 1, NULL, NULL)) return 69;
    word(predicate + 8, 0);
    if (!rsx_set_conditional_render(&state, 2, predicate) ||
        rsx_set_conditional_render(&state, 2, predicate + 1) ||
        rsx_set_conditional_render(&state, 2, 0x40000000) ||
        rsx_set_conditional_render(&state, 3, predicate)) return 70;
    draw(); if (!report(&first, &count) || count) return 71;
    word(predicate + 8, 4096);
    draw(); if (!report(&first, &count) || count) return 72;
    if (!rsx_set_conditional_render(&state, 2, predicate)) return 73;
    draw(); if (!report(&first, &count) || count != 4096) return 74;
    word(predicate + 8, 0);
    draw(); if (!report(&first, &count) || count != 8192) return 75;
    if (!rsx_set_conditional_render(&state, 2, predicate)) return 76;
    draw(); if (!report(&first, &count) || count != 8192) return 77;
    method(NV4097_SET_RENDER_ENABLE, 1u << 24);
    draw(); if (!report(&first, &count) || count != 12288) return 78;
    for (u32 i = 0; i < 32; ++i) {
        if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 79;
        draw(); draw();
        if (!s_d3d.draw_count || !report(&first, &count) || count != 8192 ||
            !report(&second, &count) || count != 8192 || second < first) return 80;
        if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL) || !report(&first, &count) || count) return 81;
    }
    if (cellGcm_syscall_bringup(0x200000) != 0xC0000000u || vm_commit(VM_RSX_CONTEXT_BASE, VM_RSX_CONTEXT_SIZE) ||
        !cellGcm_syscall_bind_context(VM_RSX_CONTEXT_BASE + 0x40, VM_RSX_CONTEXT_BASE + 0x200000)) return 19;
    if (cellGcmSetDisplayBuffer(0, 0, 256, 64, 64) || cellGcmSetDisplayBuffer(1, 0x10000, 256, 64, 64) ||
        cellGcmSetDisplayBuffer(2, 0x40000, 256, 64, 64)) return 26;
    for (u32 i = 0; i < 64 * 64; ++i) word(0xC0040000u + i * 4, 0xFF00FF00);
    const int rt_before_zero_clear = off_rt_find(0);
    method(NV4097_CLEAR_SURFACE, 0);
    if (s_d3d.draw_count || off_rt_find(0) != rt_before_zero_clear) return 31;
    method(NV4097_SET_SURFACE_FORMAT, 0x148);
    method(NV4097_SET_SURFACE_COLOR_AOFFSET, 0);
    method(NV4097_SET_COLOR_CLEAR_VALUE, 0xFFFF0000);
    method(NV4097_CLEAR_SURFACE, 0xF0);
    if (!d3d12_submit(NULL)) return 20;
    method(NV4097_SET_SURFACE_COLOR_AOFFSET, 0x10000);
    method(NV4097_SET_COLOR_CLEAR_VALUE, 0xFF0000FF);
    method(NV4097_CLEAR_SURFACE, 0xF0);
    if (!d3d12_submit(NULL) || off_rt_find(0) < 0 || off_rt_find(0) == off_rt_find(0x10000)) return 21;
    s_dump_name = "ps3-native-scanout-fixture";
    for (u32 i = 0; i < 5; ++i) {
        if (i == 4) for (u32 pixel = 0; pixel < 64 * 64; ++pixel) word(0xC0040000u + pixel * 4, 0xFFFFFF00);
        s_d3d.dump_frames_left = 1;
        const u32 presented_frame = s_d3d.frame_index;
        if (d3d12_scanout(NULL, i >= 3 ? 0x40000 : i == 1 ? 0x10000 : 0, 256, 64, 64, (i&1) && s_d3d.tearing ? CELL_GCM_DISPLAY_HSYNC : CELL_GCM_DISPLAY_VSYNC) != 1) return 22;
        const u64 presented_fence = s_d3d.fence_values[presented_frame];
        if (s_d3d.queue_dirty || !presented_fence || presented_fence != s_d3d.fence_values[s_d3d.frame_index] ||
            s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence) < presented_fence) return 72;
        void* mapped = NULL; D3D12_RANGE read = {0, (SIZE_T)s_d3d.readback_pitch * 64};
        if (FAILED(s_d3d.readback_buf->lpVtbl->Map(s_d3d.readback_buf, 0, &read, &mapped)) || !mapped) return 23;
        const u8* pixel = (const u8*)mapped + 32 * s_d3d.readback_pitch + 32 * 4;
        const int correct = pixel[0] == (i == 1 || i == 3 ? 0 : 255) && pixel[1] == (i >= 3 ? 255 : 0) && pixel[2] == (i == 1 ? 255 : 0);
        D3D12_RANGE written = {0, 0}; s_d3d.readback_buf->lpVtbl->Unmap(s_d3d.readback_buf, 0, &written);
        char path[80]; snprintf(path, sizeof path, "ps3-native-scanout-fixture_%03u.bmp", i); remove(path);
        if (!correct) return 24;
    }
    s_dump_name = NULL;
    printf("[fixture] native HSYNC scanout %s\n",s_d3d.tearing?"tested with real tearing capability":"unsupported by this adapter");
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_before)) ||
        d3d12_scanout(NULL, 0x20000, 256, 64, 64, CELL_GCM_DISPLAY_VSYNC) != -1 || d3d12_scanout(NULL, 0, 252, 64, 64, CELL_GCM_DISPLAY_HSYNC) != -1 ||
        d3d12_scanout(NULL, 0, 256, 64, 64, 99) != -1 ||
        FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) || presents_before != presents_after) return 25;
    method(NV4097_SET_COLOR_CLEAR_VALUE, 0xFF00FFFF); method(NV4097_CLEAR_SURFACE, 0xF0);
    const u64 reference_fence = s_d3d.fence_values[s_d3d.frame_index];
    word(0x10000000, 0x40050); word(0x10000004, 0xC0FFEE);
    word(VM_RSX_CONTEXT_BASE + 0x40, 8); word(VM_RSX_CONTEXT_BASE + 0x44, 0); word(VM_RSX_CONTEXT_BASE + 0x48, 0xA5A5A5A5);
    cellGcm_rsx_process_fifo();
    if (memcmp(vm_base + VM_RSX_CONTEXT_BASE + 0x48, "\x00\xC0\xFF\xEE", 4) ||
        s_d3d.fence_values[s_d3d.frame_index] <= reference_fence ||
        s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence) < s_d3d.fence_values[s_d3d.frame_index] ||
        FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) || presents_after != presents_before) return 30;
    /* The window owner waits without pumping while a guest worker submits.
     * A synchronous window-title update here deadlocks against the FIFO owner. */
    method(NV4097_CLEAR_SURFACE, 0xF0);
    Sleep(1100);
    HANDLE worker = CreateThread(NULL, 0, submit_from_worker, NULL, 0, NULL);
    if (!worker || WaitForSingleObject(worker, 3000) != WAIT_OBJECT_0) return 55;
    DWORD worker_result = 1;
    if (!GetExitCodeThread(worker, &worker_result) || worker_result) return 56;
    CloseHandle(worker);
    if (rsx_d3d12_backend_pump_messages()) return 57;
    char title[256];
    GetWindowTextA(s_d3d.hwnd, title, sizeof title);
    if (!strstr(title, "draws:")) return 58;
    /* Actual FIFO -> report DMA -> coherent guest publication -> conditional draw. */
    UINT publication_presents = 0;
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &publication_presents))) return 85;
    zcull_probe_scene(fifo_emit, local_word, 0);
    fifo_emit(0x1A8, 0xFEED0001u); fifo_emit(0x17C8, 1); fifo_emit(0x17CC, 1);
    fifo_emit(0xA70, 0); fifo_emit(0x1D8C, 0xFFFFFF00); fifo_emit(0x1D94, 3);
    probe_draw(fifo_emit); fifo_emit(0x1800, 0x01080000);
    fifo_emit(0x1E98, 0x02080000); probe_draw(fifo_emit); fifo_emit(0x1800, 0x01080010);
    fifo_emit(0x17C8, 1); fifo_emit(0xA6C, 0x200); fifo_emit(0x1E98, 0x01000000);
    probe_draw(fifo_emit); fifo_emit(0x1800, 0x01080020);
    fifo_emit(0xA6C, 0x201); fifo_emit(0x1E98, 0x02080020);
    probe_draw(fifo_emit); fifo_emit(0x1800, 0x01080030);
    fifo_emit(0x1E98, 0x01000000); probe_draw(fifo_emit); fifo_emit(0x1800, 0x01080040);
    fifo_emit(0x1A8, 0x66626660u); fifo_emit(0x1800, 0x01000640);
    memset(vm_base + 0x1007FFF0, 0xA5, 0x70);
    const u64 publication_fence = s_d3d.report_completed_fence;
    cellGcm_syscall_set_fifo(fifo_size, 0);
    cellGcm_rsx_process_fifo();
    await_queued_completions();
    const u32 expected_counts[5] = {4096,8192,0,0,4096};
    u64 previous_timestamp = 0;
    for (u32 i = 0; i < 5; ++i) {
        const u32 address = 0x10080000 + i * 16;
        const u64 timestamp = (u64)guest_word(address) << 32 | guest_word(address + 4);
        if (!timestamp || timestamp < previous_timestamp || guest_word(address + 8) != expected_counts[i] ||
            guest_word(address + 12)) return 84;
        previous_timestamp = timestamp;
    }
    if (guest_word(0x1007FFF0) != 0xA5A5A5A5 || guest_word(0x10080050) != 0xA5A5A5A5 ||
        guest_word(VM_RSX_CONTEXT_BASE + 0x200000 + 0x1400 + 0x648) != 4096 ||
        guest_word(VM_RSX_CONTEXT_BASE + 0x200000 + 0x1400 + 0x64C) ||
        s_d3d.report_completed_fence <= publication_fence ||
        s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence) < s_d3d.report_completed_fence ||
        FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_after)) ||
        presents_after != publication_presents) {
        fprintf(stderr, "publication guard=%X/%X local=%X/%X fence=%llu/%llu/%llu present=%u/%u\n",
            guest_word(0x1007FFF0), guest_word(0x10080050),
            guest_word(VM_RSX_CONTEXT_BASE + 0x200000 + 0x1400 + 0x648),
            guest_word(VM_RSX_CONTEXT_BASE + 0x200000 + 0x1400 + 0x64C),
            (unsigned long long)publication_fence,
            (unsigned long long)s_d3d.fence_values[s_d3d.frame_index],
            (unsigned long long)s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence),
            presents_before, presents_after);
        return 85;
    }
    rsx_d3d12_backend_shutdown(); vm_shutdown();
    puts("Verified real GPU samples, timestamps, semaphore completion, preserved depth and no implicit present");
    return 0;
}
