/* Own RSX shader/geometry fixture. Include the production backend to inspect
 * the swap chain's real present count without adding a diagnostic product API. */
#include "../external/ps3recomp/libs/video/rsx_d3d12_backend.c"
#include "rsx_test_programs.h"
#include "cellGcmSys.h"
#include "vm.h"
#include "zcull_scene.h"
#include "zcull_cases.h"

uint8_t* vm_base;
/* This fixture owns real VM commits; inspect their host backing instead of
 * the standalone host adapter's deliberately empty guest-allocation table. */
int ps3_native_guest_range_backed(u32 address, u32 size)
{
    if (!vm_base || !size || (u64)address + size > 0x100000000ull) return 0;
    uintptr_t at = (uintptr_t)vm_base + address, end = at + size;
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
extern u32 cellGcm_syscall_bringup(u32);
extern void cellGcm_rsx_process_fifo(void);
extern void cellGcm_syscall_set_fifo(u32, u32);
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
    u8* p = vm_base + address;
    for (u32 i = 0; i < 4; ++i) p[i] = (u8)(value >> (24 - i * 8));
}
static void local_word(u32 offset, u32 value) { word(0xC0000000u + offset, value); }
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
        const int z = off_ds_get(0x100000, 64, 64), rt = off_rt_get(0x180000, 64, 64, 8);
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
        s_d3d.cmd_queue->lpVtbl->ExecuteCommandLists(s_d3d.cmd_queue, 1, list);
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
int main(int argc, char** argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (vm_init() || vm_commit(0xC0000000, 0x200000) || vm_commit(0x10000000, 0x100000) ||
        cellGcmInit(0x100000, 0x100000, 0x10000000) ||
        rsx_d3d12_backend_init(64, 64, "ps3-native GPU report regression")) return 1;
    rsx_state_init(&state);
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
    if (argc == 2 && !strncmp(argv[1], "zcull_alias_", 12)) {
        CellGcmZcullInfo first_region = {0x100000,64,64,0,2,0,0,1,5,128,255,1};
        CellGcmZcullInfo second_region = first_region; second_region.offset = 0x110000;
        if (rsx_zcull_set(0, &first_region, 0x200000) || rsx_zcull_set(1, &second_region, 0x200000) ||
            !rsx_zcull_get(0)->bound || !rsx_zcull_get(1)->bound) return 98;
        if (!strcmp(argv[1], "zcull_alias_unused") || !strcmp(argv[1], "zcull_alias_dirty")) {
            second_region.bound = 0;
            if (rsx_zcull_set(1, &second_region, 0x200000)) return 99;
        }
        method(NV4097_SET_ZSTENCIL_CLEAR_VALUE, 0xFFFFFF00); method(NV4097_CLEAR_SURFACE, 3);
        if (!strcmp(argv[1], "zcull_alias_pending")) {
            method(NV4097_SET_SURFACE_ZETA_OFFSET, second_region.offset);
            method(NV4097_CLEAR_SURFACE, 3); return 103;
        }
        u64 stamp; u32 samples;
        if (!d3d12_report(NULL, 0x17CC, 1, NULL, NULL)) return 100;
        draw(); if (!report(&stamp, &samples) || samples != 4096) return 101;
        if (!strcmp(argv[1], "zcull_alias_live")) {
            method(NV4097_SET_SURFACE_ZETA_OFFSET, second_region.offset);
            method(NV4097_CLEAR_SURFACE, 3); return 104;
        }
        if (!strcmp(argv[1], "zcull_alias_dirty")) {
            second_region.bound = 1; rsx_zcull_set(1, &second_region, 0x200000); return 102;
        }
        if (!d3d12_report(NULL, 0x17C8, 1, NULL, NULL)) return 105;
        draw(); if (!report(&stamp, &samples) || samples) return 106;
        puts("Verified real GPU ZPASS 4096 then 0: unused ZCULL aliases preserve depth across submissions");
        rsx_d3d12_backend_shutdown(); vm_shutdown(); return 0;
    }
    if (argc == 2 && !strncmp(argv[1], "compressed_", 11)) {
        extern int cellGcm_syscall_tile(u32, u32, u32, u32, u32, u32, u32, u32, int);
        local_word(0x100000, 0x12345678);
        if (cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, 512, 9, 16, 0, 1) ||
            cellGcmGetTileInfo(2)->format != 9 || !cellGcmGetTileInfo(2)->bound ||
            cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, 512, 9, 16, 0, 1) ||
            cellGcm_syscall_tile(2, 0, 0, 0, 0, 0, 0, 0, 0) || guest_word(0xC0100000) != 0x12345678 ||
            cellGcm_syscall_tile(2, 0, 0x100000, 0x10000, 512, 9, 16, 0, 1)) return 90;
        if (!strcmp(argv[1], "compressed_cpu_read")) return *(volatile u32*)(vm_base + 0xC0100000);
        if (!strcmp(argv[1], "compressed_cpu_write")) { *(volatile u32*)(vm_base + 0xC0100000) = 1; return 91; }
        if (!strcmp(argv[1], "compressed_copy")) { memcpy(vm_base + 0x10000000, vm_base + 0xC0100000, 64); return 91; }
        if (!strcmp(argv[1], "compressed_alias")) { cellGcm_syscall_tile(3, 0, 0x100000, 0x10000, 512, 0, 16, 0, 1); return 91; }
        if (strcmp(argv[1], "compressed_pitch")) method(NV4097_SET_SURFACE_PITCH_Z, 512);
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
        puts("Verified mode-9 tile metadata, unmodified unused unbind, real GPU visible/hidden geometry and retained depth; physical memory remains guarded");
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
        if (d3d12_scanout(NULL, i >= 3 ? 0x40000 : i == 1 ? 0x10000 : 0, 256, 64, 64) != 1) return 22;
        void* mapped = NULL; D3D12_RANGE read = {0, (SIZE_T)s_d3d.readback_pitch * 64};
        if (FAILED(s_d3d.readback_buf->lpVtbl->Map(s_d3d.readback_buf, 0, &read, &mapped)) || !mapped) return 23;
        const u8* pixel = (const u8*)mapped + 32 * s_d3d.readback_pitch + 32 * 4;
        const int correct = pixel[0] == (i == 1 || i == 3 ? 0 : 255) && pixel[1] == (i >= 3 ? 255 : 0) && pixel[2] == (i == 1 ? 255 : 0);
        D3D12_RANGE written = {0, 0}; s_d3d.readback_buf->lpVtbl->Unmap(s_d3d.readback_buf, 0, &written);
        char path[80]; snprintf(path, sizeof path, "ps3-native-scanout-fixture_%03u.bmp", i); remove(path);
        if (!correct) return 24;
    }
    s_dump_name = NULL;
    if (FAILED(s_d3d.swap_chain->lpVtbl->GetLastPresentCount(s_d3d.swap_chain, &presents_before)) ||
        d3d12_scanout(NULL, 0x20000, 256, 64, 64) != -1 || d3d12_scanout(NULL, 0, 252, 64, 64) != -1 ||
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
