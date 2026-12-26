#include "ppu_recomp.h"
#include "ps3emu/nid.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cstring>
#include "cellSysmodule.h"
#include "cellGcmSys.h"
#include "ps3emu/guest_call.h"
#include "native_lle.h"
#include "guest_process.h"
#include "vm.h"
extern "C" int lv2_syscall_null_493(uint32_t);
extern "C" ps3_guest_caller_fn g_ps3_guest_caller;
extern "C" int ps3_native_context_ready(uint32_t);
extern "C" int ps3_hle_has(uint32_t);
extern "C" const char* ps3_hle_symbol_name(uint32_t);
extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" void ps3_native_diagnostic_pause(const void*,const char*,uint64_t);
extern "C" int sys_memory_range_backed(uint32_t, uint32_t);
extern "C" int sys_vm_range_backed(uint32_t, uint32_t);
extern "C" int ps3_sysprx_heap_range_backed(uint32_t, uint32_t);
extern "C" int ppu_thread_stack_range_backed(uint32_t, uint32_t);
extern "C" int ppu_callback_stack_range_backed(uint32_t, uint32_t);
extern "C" int cellAudioGuestRangeBacked(uint32_t, uint32_t);
extern "C" int sys_rsx_guest_range_backed(uint32_t, uint32_t);
extern "C" int ps3_native_rsxaudio_range_backed(uint32_t,uint32_t);
extern "C" uint32_t g_ppu_main_stack_addr, g_ppu_main_stack_size;
extern "C" void ps3_native_gpu_access(uint64_t, uint64_t);
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
static bool guest_backed_other(uint32_t address, uint32_t size) {
    // Pure predicates: the device view goes first because the original audio
    // server polls it constantly, then the memory the RSX reads. The thread
    // stacks go last: that check locks and scans the whole thread table.
    return ps3_native_rsxaudio_range_backed(address,size) ||
         ((uint64_t)address + size > VM_HLE_HEAP_BASE && sys_memory_range_backed(address, size)) ||
         sys_rsx_guest_range_backed(address, size) ||
         ps3_sysprx_heap_range_backed(address, size) ||
         cellAudioGuestRangeBacked(address, size) ||
         ppu_callback_stack_range_backed(address, size) ||
         ppu_thread_stack_range_backed(address, size);
}
static bool guest_backed(uint32_t address, uint32_t size) {
    if (guest_process_current()) return guest_process_range_backed(address, size) != 0;
    const uint64_t end = (uint64_t)address + size;
    if (end > 0x100000000ull) return false;
    if (address >= g_ppu_main_stack_addr && end <= (uint64_t)g_ppu_main_stack_addr + g_ppu_main_stack_size) return true;
    // LV2 copies results into sys_vm mappings too: the 4.93 VSH keeps its
    // per-thread C library state in one and creates mutexes there (0x18C40).
    if (address >= VM_SYS_VM_BASE && address < VM_SYS_VM_BASE + VM_SYS_VM_SIZE) return sys_vm_range_backed(address, size) != 0;
    // Keep infrequent providers out of the image/allocation access path.
    if (end <= VM_HLE_HEAP_BASE && sys_memory_range_backed(address, size)) return true;
    return guest_backed_other(address, size);
}
extern "C" int ps3_native_guest_range_backed(uint32_t address, uint32_t size) {
    ps3_native_gpu_access(address, size);
    return guest_backed(address, size);
}
static uint32_t guest_string_size(uint32_t address) {
    // shortcut: scans stop at 1 MiB, extend when a verified caller needs longer strings.
    for (uint32_t size = 0; size < 0x100000 && (uint64_t)address + size <= UINT32_MAX &&
         guest_backed(address + size, 1); ++size)
        if (!vm_read8(address + size)) return size + 1;
    return 0;
}
static int64_t guest_string_prefix(uint32_t address, uint64_t limit) {
    for (uint32_t size = 0; size < limit && size < 0x100000; ++size) {
        if ((uint64_t)address + size > UINT32_MAX || !guest_backed(address + size, 1)) return -1;
        if (!vm_read8(address + size)) return size;
    }
    return limit <= 0x100000 ? (int64_t)limit : -1;
}
static void filesystem_path(ppu_context* ctx) {
    if (ctx->gpr[3] > UINT32_MAX || !guest_string_size((u32)ctx->gpr[3])) {
        std::fprintf(stderr, "[native-blocked] invalid filesystem path pointer\n");
        std::fflush(stderr); ps3_native_stop();
    }
    const auto address = (uint32_t)ctx->gpr[3];
    std::string path;
    if (address && address <= UINT32_MAX - 1024) {
        for (unsigned i = 0; i < 1024; ++i) {
            const char value = (char)vm_read8(address + i);
            if (!value) break;
            path += value;
        }
    }
    // Relative names are rejected by the LV2 handlers before any host translation.
    if (path.size() < 1024 && (path.empty() || path[0] != '/')) return;
    bool mount = false;
    for (const char* name : {"/dev_bdvd", "/app_home", "/dev_hdd0", "/dev_hdd1", "/dev_flash", "/dev_flash2", "/dev_flash3"}) {
        std::string prefix(name);
        mount |= path == prefix || path.starts_with(prefix + '/');
    }
    bool safe = mount && path.size() < 1024 && path.find_first_of("\\:") == std::string::npos;
    for (size_t start = 0; start < path.size();) {
        auto end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        if (path.substr(start, end - start) == "..") safe = false;
        start = end + 1;
    }
    if (!safe) {
        std::fprintf(stderr, "[native-blocked] unsupported or escaping filesystem path='%s' lr=0x%08X\n", path.c_str(), (uint32_t)ctx->lr);
        std::fflush(stderr); ps3_native_stop();
    }
}
extern "C" void ps3_native_fs_path_gate(ppu_context* ctx) {
    filesystem_path(ctx);
}
extern "C" void ps3_native_hle_gate(uint32_t nid, ppu_context* ctx) {
    if (guest_process_current()) {
        std::fprintf(stderr, "[native-blocked] isolated process HLE ownership is not integrated\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (ps3_native_lle_library("cellGcmSys")) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (symbol && (!std::strncmp(symbol, "cellGcm", 7) || !std::strncmp(symbol, "_cellGcm", 8))) {
            std::fprintf(stderr, "[native-blocked] original GCM owner has no prepared export nid=0x%08X\n", nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (ps3_native_lle_library("sys_fs")) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (symbol && (!std::strncmp(symbol, "cellFs", 6) || !std::strncmp(symbol, "_cellFs", 7))) {
            std::fprintf(stderr, "[native-blocked] original sys_fs owner has no prepared export nid=0x%08X\n", nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (ps3_native_lle_library("cellHttp") || ps3_native_lle_library("cellSsl")) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (symbol && ((ps3_native_lle_library("cellHttp") &&
                      (!std::strncmp(symbol, "cellHttp", 8) || !std::strncmp(symbol, "cellHttps", 9))) ||
                      (ps3_native_lle_library("cellSsl") && !std::strncmp(symbol, "cellSsl", 7)))) {
            std::fprintf(stderr, "[native-blocked] original HTTP/SSL owner has no prepared export nid=0x%08X\n", nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (ps3_native_lle_library("cellAtrac") || ps3_native_lle_library("cellAdec")) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (symbol && ((ps3_native_lle_library("cellAtrac") && !std::strncmp(symbol, "cellAtrac", 9)) ||
                       (ps3_native_lle_library("cellAdec") && !std::strncmp(symbol, "cellAdec", 8)))) {
            std::fprintf(stderr, "[native-blocked] original ATRAC/ADEC owner has no prepared export nid=0x%08X\n", nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (ps3_native_lle_library("sys_lv2dbg")) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (symbol && !std::strncmp(symbol, "sys_dbg_", 8)) {
            std::fprintf(stderr, "[native-blocked] original LV2DBG owner has no prepared export nid=0x%08X\n", nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (ps3_native_lle_library("sys_io")) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (symbol && (!std::strncmp(symbol, "cellPad", 7) || !std::strncmp(symbol, "cellKb", 6) ||
                       !std::strncmp(symbol, "cellMouse", 9))) {
            std::fprintf(stderr, "[native-blocked] original input owner has no prepared export nid=0x%08X\n", nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (ps3_native_lle_library("cellMusicUtility")) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (symbol && !std::strncmp(symbol, "cellMusic", 9)) {
            std::fprintf(stderr, "[native-blocked] original music owner has no prepared export nid=0x%08X\n", nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    static const struct { const char* library; const char* prefix; } clients[] = {
        {"cellSysmodule", "cellSysmodule"}, {"cellResc", "cellResc"}, {"cellUserInfo", "cellUserInfo"},
        {"cellSearchUtility", "cellSearch"}, {"cellSysutilAvc2", "cellSysutilAvc2"},
        {"cellPamf", "cellPamf"}, {"cellSail", "cellSail"},
        {"cellFiber", "cellFiber"}, {"libgem", "cellGem"}, {"cellCamera", "cellCamera"}
    };
    for (const auto& client : clients) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (ps3_native_lle_library(client.library) && symbol &&
            !std::strncmp(symbol, client.prefix, std::strlen(client.prefix))) {
            std::fprintf(stderr, "[native-blocked] original client owner has no prepared export library=%s nid=0x%08X\n", client.library, nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (ps3_native_lle_library("sceNp")) {
        const char* symbol = ps3_hle_symbol_name(nid);
        if (symbol && !std::strncmp(symbol, "sceNp", 5)) {
            std::fprintf(stderr, "[native-blocked] original NP owner has no prepared export nid=0x%08X\n", nid);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (nid == ps3_compute_nid("cellGcmGetTimeStamp") && ctx->gpr[3] < 2048) return;
    if (nid == ps3_compute_nid("_sys_strlen") && guest_string_size((uint32_t)ctx->gpr[3])) return;
    if (nid == ps3_compute_nid("cellGcmSetFlipMode") && ctx->gpr[3] != CELL_GCM_DISPLAY_VSYNC) {
        std::fprintf(stderr, "[native-blocked] RSX scanout sync mode needs backend timing support\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("_sys_strncmp")) {
        const u64 a = ctx->gpr[3], b = ctx->gpr[4], limit = ctx->gpr[5];
        if (a <= UINT32_MAX && b <= UINT32_MAX && limit <= 0x100000) {
            for (u64 i = 0; i < limit; ++i) {
                if (a + i > UINT32_MAX || b + i > UINT32_MAX ||
                    !guest_backed((u32)(a + i), 1) || !guest_backed((u32)(b + i), 1)) break;
                const u8 left = vm_read8((u32)(a + i)), right = vm_read8((u32)(b + i));
                if (!left || left != right || i + 1 == limit) return;
            }
            if (!limit) return;
        }
        std::fprintf(stderr, "[native-blocked] invalid or unbounded string comparison\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("sys_spu_image_import") && ctx->gpr[5] == 1) return;
    if (nid == ps3_compute_nid("_sys_strncat")) {
        const auto dst = (uint32_t)ctx->gpr[3], src = (uint32_t)ctx->gpr[4];
        const auto prefix = guest_string_size(dst);
        const auto length = guest_string_prefix(src, ctx->gpr[5]);
        if (prefix && length >= 0 && guest_backed(dst, prefix + (uint32_t)length) && (!length ||
            (uint64_t)dst >= (uint64_t)src + length || (uint64_t)src >= (uint64_t)dst + prefix + length)) return;
        std::fprintf(stderr, "[native-blocked] invalid or overlapping bounded string append\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("_sys_strcpy") || nid == ps3_compute_nid("_sys_strcat")) {
        const auto dst = (uint32_t)ctx->gpr[3], src = (uint32_t)ctx->gpr[4];
        const auto size = guest_string_size(src);
        const bool append = nid == ps3_compute_nid("_sys_strcat");
        const auto prefix = append ? guest_string_size(dst) : 1u;
        const auto total = prefix ? prefix - 1 + size : 0;
        if (size && prefix && guest_backed(dst, total) && ((!append && dst == src) ||
            (uint64_t)dst >= (uint64_t)src + size || (uint64_t)src >= (uint64_t)dst + total)) return;
        std::fprintf(stderr, "[native-blocked] invalid, overlapping or unbounded string copy\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("_sys_memset") || nid == ps3_compute_nid("_sys_memcpy")) {
        const uint64_t size = ctx->gpr[5];
        const auto dst = (uint32_t)ctx->gpr[3], src = (uint32_t)ctx->gpr[4];
        const bool copy = nid == ps3_compute_nid("_sys_memcpy");
        const bool overlap = copy && dst != src && dst < (uint64_t)src + size && src < (uint64_t)dst + size;
        if (size > UINT32_MAX || (size && (!guest_backed(dst, (uint32_t)size) ||
            (copy && !guest_backed(src, (uint32_t)size)))) || overlap) {
            std::fprintf(stderr, "[native-blocked] invalid or overlapping bulk-memory operation\n");
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (ps3_native_lle_library("cellSpurs")) {
        for (const char* name : {"_cellSpursAttributeInitialize", "cellSpursAttributeSetNamePrefix",
             "cellSpursAttributeEnableSpuPrintfIfAvailable", "cellSpursAttributeSetSpuThreadGroupType"}) {
            if (nid == ps3_compute_nid(name)) {
                std::fprintf(stderr, "[native-blocked] original cellSpurs owner has no prepared export nid=0x%08X\n", nid);
                std::fflush(stderr); ps3_native_stop();
            }
        }
    }
    // Expand only after inspecting and testing the upstream implementation.
    if (nid == 0x886D0747u || nid == 0x40C7538Eu) return;
    static const char* audited[] = {"sys_prx_get_module_id_by_name", "sys_initialize_tls", "sys_lwmutex_create", "sys_lwmutex_lock", "sys_lwmutex_unlock",
                                    "sys_lwmutex_destroy",
                                    "sys_time_get_system_time", "sys_ppu_thread_get_id",
                                    "sys_process_is_stack",
                                    "sys_process_get_paramsfo",
                                    "sys_lwcond_create", "sys_lwcond_destroy", "sys_lwcond_signal", "sys_lwcond_signal_all", "sys_lwcond_wait",
                                    "_sys_memset", "_sys_memcpy", "_sys_malloc",
                                    "_sys_spu_printf_attach_group", "_sys_spu_printf_detach_group",
                                    "_sys_spu_printf_attach_thread", "_sys_spu_printf_detach_thread",
                                    "_sys_spu_printf_initialize", "_sys_spu_printf_finalize",
                                    "_sys_process_atexitspawn", "_sys_process_at_Exitspawn",
                                    "cellSysmoduleLoadModule", "cellSysmoduleIsLoaded", "cellSysmoduleInitialize",
                                    "cellSysmoduleUnloadModule",
                                    "_cellSpursAttributeInitialize", "cellSpursAttributeSetNamePrefix",
                                    "cellSpursAttributeEnableSpuPrintfIfAvailable",
                                    "cellSpursAttributeSetSpuThreadGroupType",
                                    "cellSysutilRegisterCallback", "cellSysutilUnregisterCallback", "cellSysutilCheckCallback",
                                    "cellSysutilGetSystemParamInt",
                                    "cellRtcGetCurrentTick", "cellRtcGetCurrentClockLocalTime", "cellRtcGetDayOfWeek",
                                    "cellPadInit", "cellPadEnd",
                                    "cellPadGetInfo2",
                                    "cellPadSetPortSetting",
                                    "cellPadGetData",
                                    "cellPadSetActDirect",
                                    "sceNpInit", "sceNpTerm", "sceNpManagerGetStatus",
                                    "sceNpTrophyInit", "sceNpTrophyTerm",
                                    "cellAudioPortOpen", "cellAudioGetPortConfig",
                                    "cellAudioPortStart", "cellAudioPortStop", "cellAudioPortClose",
                                    "cellGameBootCheck", "cellGameContentPermit", "cellGameDataCheck",
                                    "cellGameCreateGameData",
                                    "cellGameSetParamString",
                                    "cellGameGetParamString",
                                    "sys_mmapper_allocate_memory", "sys_mmapper_map_memory",
                                    "sys_ppu_thread_create", "sys_ppu_thread_exit", "sys_ppu_thread_once",
                                    "sys_ppu_thread_register_atexit", "sys_ppu_thread_unregister_atexit",
                                    "_cellGcmInitBody",
                                    "cellGcmGetConfiguration", "cellGcmGetControlRegister", "cellGcmGetLabelAddress", "cellGcmAddressToOffset",
                                    "cellGcmMapMainMemory",
                                    "cellGcmSetTileInfo", "cellGcmBindTile", "cellGcmUnbindTile", "cellGcmSetDisplayBuffer", "cellGcmSetPrepareFlip", "cellGcmSetFlipImmediate",
                                    "cellVideoOutGetNumberOfDevice", "cellVideoOutGetState", "cellVideoOutGetResolution",
                                    "cellVideoOutGetDeviceInfo",
                                    "cellAudioOutGetSoundAvailability",
                                    "cellAudioOutConfigure",
                                    "cellAudioInit",
                                    "cellGcmGetTiledPitchSize", "cellGcmSetFlipMode", "cellGcmSetVBlankHandler",
                                    "cellGcmSetDebugOutputLevel",
                                    "cellGcmResetFlipStatus", "cellGcmGetFlipStatus",
                                    "cellGcmSetFlipHandler", "cellGcmSetUserHandler", "cellGcmSetGraphicsHandler",
                                    "cellVideoOutGetResolutionAvailability", "cellVideoOutConfigure", "cellVideoOutGetConfiguration",
                                    "cellFsOpen", "cellFsRead", "cellFsWrite", "cellFsClose", "cellFsStat", "cellFsFstat", "cellFsFsync", "cellFsLseek"};
    if (nid == ps3_compute_nid("cellSysmoduleLoadModule") || nid == ps3_compute_nid("cellSysmoduleIsLoaded")) {
        bool ready = false;
        if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_FS) {
            ready = true;
            for (const char* name : {"cellFsOpen", "cellFsRead", "cellFsWrite", "cellFsClose", "cellFsStat", "cellFsFstat", "cellFsLseek"})
                ready &= ps3_native_context_ready(ps3_compute_nid(name)) != 0;
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_SPURS) {
            // Activation exposes audited attribute handlers; execution APIs remain gated separately.
            ready = ps3_native_lle_library("cellSpurs") ?
                    ps3_native_lle_owns(ps3_compute_nid("cellSpursInitializeWithAttribute")) :
                    ps3_native_context_ready(ps3_compute_nid("_cellSpursAttributeInitialize")) &&
                    ps3_native_context_ready(ps3_compute_nid("cellSpursAttributeSetNamePrefix"));
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_SYSUTIL) {
            ready = ps3_native_context_ready(ps3_compute_nid("cellSysutilRegisterCallback")) &&
                    ps3_native_context_ready(ps3_compute_nid("cellSysutilCheckCallback"));
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_RTC) {
            ready = ps3_native_context_ready(ps3_compute_nid("cellRtcGetCurrentTick"));
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_HTTP || (uint16_t)ctx->gpr[3] == CELL_SYSMODULE_HTTP_UTIL) {
            ready = ps3_native_lle_library("cellHttp") && ps3_native_lle_library("cellHttpUtil");
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_SSL) {
            ready = ps3_native_lle_library("cellSsl");
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_HTTPS) {
            ready = ps3_native_lle_library("cellHttp") && ps3_native_lle_library("cellHttpUtil") && ps3_native_lle_library("cellSsl");
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_ATRAC3PLUS) {
            ready = ps3_native_lle_library("cellAtrac") && ps3_native_lle_library("cellAdec") &&
                    ps3_native_lle_library("cellAtrac3dec") && ps3_native_lle_library("cellAtracXdec");
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_ADEC_AL) {
            ready = ps3_native_lle_library("cellAdec");
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_ADEC_AT3 || (uint16_t)ctx->gpr[3] == CELL_SYSMODULE_ADEC_ATX) {
            ready = ps3_native_lle_library("cellAdec") && ps3_native_lle_library(
                (uint16_t)ctx->gpr[3] == CELL_SYSMODULE_ADEC_AT3 ? "cellAtrac3dec" : "cellAtracXdec");
        } else if (const char* library = ps3_native_sysmodule_library((u16)ctx->gpr[3]); library && ps3_native_lle_library(library)) {
            ready = ps3_native_lle_library(library);
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_LV2DBG) {
            ready = ps3_native_lle_library("sys_lv2dbg");
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_VDEC_MPEG2) {
            ready = ps3_native_lle_library("libvdec") && ps3_native_lle_library("libsmvd2");
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_VDEC_AL) {
            ready = ps3_native_lle_library("libvdec");
        } else if ((uint16_t)ctx->gpr[3] == CELL_SYSMODULE_NET && ps3_native_lle_library("sys_net")) {
            ready = ps3_native_lle_owns(ps3_compute_nid("sys_net_initialize_network_ex"));
        } else {
            // Loading a statically linked provider records availability only. Every API call
            // still passes the separate execution allowlist below, including unsupported stubs.
            static const struct { uint16_t id; const char* symbol; } providers[] = {
                {CELL_SYSMODULE_GCM_SYS, "cellGcmGetConfiguration"},
                {CELL_SYSMODULE_AUDIO, "cellAudioInit"},
                {CELL_SYSMODULE_NET, "sys_net_initialize_network_ex"},
                {CELL_SYSMODULE_NETCTL, "cellNetCtlInit"},
                {CELL_SYSMODULE_IO, "cellPadInit"},
                {CELL_SYSMODULE_PNGDEC, "cellPngDecCreate"},
                {CELL_SYSMODULE_SYSUTIL_GAME, "cellGameBootCheck"},
                {CELL_SYSMODULE_SYSUTIL_NP, "sceNpInit"},
                {CELL_SYSMODULE_SYSUTIL_NP_TROPHY, "sceNpTrophyInit"},
                {CELL_SYSMODULE_MIC, "cellMicInit"},
                {CELL_SYSMODULE_AVCONF_EXT, "cellAudioOutGetDeviceInfo"},
                {CELL_SYSMODULE_OVIS, "cellOvisGetOverlayTableSize"},
                {CELL_SYSMODULE_SYNC, "cellSyncMutexInitialize"},
                {CELL_SYSMODULE_SYSUTIL_SAVEDATA, "cellSaveDataAutoLoad2"},
            };
            for (const auto& provider : providers)
                if ((uint16_t)ctx->gpr[3] == provider.id) ready = ps3_hle_has(ps3_compute_nid(provider.symbol)) != 0;
        }
        if (!ready) {
            std::fprintf(stderr, "[native-blocked] HLE module provider not ready id=0x%llX\n", (unsigned long long)ctx->gpr[3]);
            std::fflush(stderr); ps3_native_stop();
        }
    }
    if (nid == ps3_compute_nid("sys_ppu_thread_create") && (ctx->gpr[8] & ~1ull)) {
        std::fprintf(stderr, "[native-blocked] unsupported PPU thread creation flags\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("cellGcmSetTileInfo") && (uint8_t)ctx->gpr[8] != 0) {
        std::fprintf(stderr, "[native-blocked] compressed RSX tiles need validated compression semantics\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("cellVideoOutGetResolution") && ctx->gpr[3] != 2) {
        std::fprintf(stderr, "[native-blocked] unaudited video resolution id=%llu\n", (unsigned long long)ctx->gpr[3]);
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("cellGameGetParamString") &&
        ((u32)ctx->gpr[3] != 100 || ctx->gpr[4] > UINT32_MAX - (u32)ctx->gpr[5])) {
        std::fprintf(stderr, "[native-blocked] unaudited game string id or overflowing guest output\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("cellRtcGetCurrentTick") && ctx->gpr[3] > UINT32_MAX - 7u) {
        std::fprintf(stderr, "[native-blocked] RTC tick output crosses guest address space\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("cellSysutilCheckCallback") && !g_ps3_guest_caller) {
        std::fprintf(stderr, "[native-blocked] sysutil callback dispatcher is not installed\n");
        std::fflush(stderr); ps3_native_stop();
    }
    if (nid == ps3_compute_nid("cellFsOpen")) {
        filesystem_path(ctx);
    }
    if (nid == ps3_compute_nid("cellFsStat")) filesystem_path(ctx);
    static std::atomic<unsigned> calls{0};
    for (const char* name : audited) {
        if (ps3_compute_nid(name) == nid) {
            if (calls.fetch_add(1) < 100) std::fprintf(stderr, "[native-hle] %s lr=0x%08X\n", name, (uint32_t)ctx->lr);
            return;
        }
    }
    if(nid!=ps3_compute_nid("_sys_strlen") && nid!=ps3_compute_nid("sys_spu_image_import") &&
       nid!=ps3_compute_nid("cellGcmGetTimeStamp")) ps3_native_diagnostic_pause(ctx,"hle",nid);
    std::fprintf(stderr, "[native-blocked] HLE requires audit nid=0x%08X cia=0x%08X lr=0x%08X r3=0x%llX\n",
                 nid, (uint32_t)ctx->cia, (uint32_t)ctx->lr, (unsigned long long)ctx->gpr[3]);
    std::fflush(stderr);
    ps3_native_stop();
}
extern "C" void ps3_native_syscall_gate(ppu_context* ctx) {
    if (guest_process_current()) {
        const auto n=ctx->gpr[11];
        // These handlers use the calling address space and enforce thread ownership.
        if(n==1 || n==41 || n==43 || n==44 || n==45 || n==47 || n==48 || n==52 || n==53) return;
        if(n==128 || n==129 || n==130 || n==131 || n==133 ||
           n==134 || n==135 || n==136 || n==137 || n==138 || n==140) return;
        if(n==480 || n==481 || n==482 || n==483 || n==484 || n==486 || n==496 || n==497 || n==30 || n==25) return;
        if((n>=95 && n<=104) || n==117) return;
        if((n>=90 && n<=94) || n==114) return;
        if((n>=120 && n<=125) || n==127 || n==148) return;
        if(n==403) return;
        if(n==675) return;
        if(n==668 || n==669 || n==670 || n==672) return;
        if(n==674 && (ctx->gpr[4]==1 || ctx->gpr[4]==0x101 || ctx->gpr[4]==0x104 ||
                      ctx->gpr[4]==0x108 || ctx->gpr[4]==0x10A)) return;
        if(n==348 || n==349 || n==351 || n==352) return;
        if(n==324 || n==325 || n==343 || n==350 || n==331 || n==332 || n==334 || n==335 || n==329 || n==337 || n==339 || n==362) return;
        if(n==330) {
            const uint64_t flags=ctx->gpr[4],page=flags&~uint64_t(0xF);
            if(((flags&0xF)==0 || (flags&0xF)==0xF) && (page==0 || page==0x200 || page==0x400)) return;
        }
        if(n==70 || n==71 || (n>=73 && n<=76)) return;
        if(n==300 || n==301) return;
        if(n==14 || n==141 || n==142 || n==147) return;
        if(n==867 || n==871 || n==872 || n==873 || n==512) return;
        if((n>=500 && n<=503) || (n>=508 && n<=511) || n==513 || n==514) return;
        if(n>=516 && n<=522) return;
        if(n==530 || n==531 || n==532 || n==535 || n==540 || n==563) return;
        if(lv2_syscall_null_493(uint32_t(n))) return;
        if(n==54 || n==55 || n==378 || n==157 || n==191 || n==193 || n==170 || n==171 || n==172 || n==248 || n==250 || n==253 || n==254) return;
        if(n==82 || n==83 || n==85 || n==86 || n==87 || n==118) return;
        if(n>=650 && n<=658) return;
        if(n==579 || n==635) return;
        if((n>=600 && n<=602) || (n>=609 && n<=612) || n==616) return;
        if(n>=367 && n<=370) return;
        if(n==817 && uint32_t(ctx->gpr[4])==0xC0000006u) return;
        if((n>=801 && n<=809) || n==811 || n==815 || n==818 || n==820 || n==822 || n==832 || n==839 || n==840 || n==847) return;
        if(n==105 || n==106 || n==107 || n==108 || n==462) return;
        if((n>=111 && n<=113) || n==115 || n==116) return;
        std::fprintf(stderr, "[native-blocked] isolated process LV2/SPU/RSX ownership is not integrated syscall=%llu\n",(unsigned long long)n);
        std::fflush(stderr); ps3_native_stop();
    }
    const auto number = ctx->gpr[11];
    if (number==70 || number==71 || (number>=73 && number<=76)) return;
    if (number == 865 || number == 867 || number == 872 || number == 873) return;
    if (number == 1 || number == 462) return;
    // Retail 4.93 0x1A3A0 ignores r4 only when the parent payload size is zero.
    if (number == 22 && !ctx->gpr[5]) return;
    if (number == 25 || number == 45 || number == 47 || number == 52 || number == 53 || number == 56) return;
    if (number == 30) return;
    if (number == 300 || number == 301) return;
    if (number == 584 || number == 591 || number == 598 || number == 638) return;
    if (number == 465 || (number >= 480 && number <= 484) || number == 486 || number == 496 || number == 497) return;
    if (number == 988) return;
    if (number == 956) return;
    if (number == 871) return;
    if (number == 516 || number == 517) return;
    if ((number >= 518 && number <= 522) || number == 524 || number == 525) return;
    if (number >= 500 && number <= 514) return;
    if(number>=570 && number<=575) return;
    if (number == 621) return;
    if ((number >= 600 && number <= 602) || (number >= 609 && number <= 612) || number == 616) return;
    if (number >= 367 && number <= 370) return;
    if (number == 119 || number == 143 || number == 146 || number == 375 || number == 561 || number == 863 || number == 874 || number == 875 || (number >= 700 && number <= 716) || (number >= 721 && number <= 726)) return;
    if (number == 380 || number == 382 || number == 386 || number == 392 || number == 393 || number == 398 || number == 27 || number == 866) return;
    if (number == 530 || number == 531 || number == 532 || number == 535 || number == 540 || number == 563) return;
    if (number == 324 || number == 325 || number == 343 || number == 350) return;
    if (number == 329 || number == 331 || number == 334 || number == 335 || number == 337 || number == 339 || number == 362) return;
    if (number == 817 || number == 822 || (number >= 840 && number <= 842)) return;
    if (number == 815 || number == 837 || number == 838 || number == 839 || number == 832 || number == 847) return;
    if (number == 944 || number == 945 || number == 976 || number == 977 || number == 984) return;
    if (number == 675 || number == 668 || number == 669 || number == 670 || number == 672 || number == 673 || number == 674 || number == 677) return;
    // Reservation capability is classified by the upstream LV2 address/rights contract.
    if (number == 14) return;
    if (number == 90 && guest_backed((uint32_t)ctx->gpr[3], 4) &&
        guest_backed((uint32_t)ctx->gpr[4], 32) &&
        vm_read32((uint32_t)ctx->gpr[4] + 4) == 0x200) return;
    if (number >= 91 && number <= 94) return;
    if ((number >= 95 && number <= 99) || number == 117) return;
    if (number >= 100 && number <= 104) return;
    if (number == 105 || number == 106 || number == 108 || number == 109 || number == 110) return;
    // 4.93 0x217FC clamps the timeout to 2^48-1 us before the shared wait.
    if (number == 107) return;
    if ((number >= 111 && number <= 113) || number == 115 || number == 116) return;
    if ((number >= 120 && number <= 125) || number == 127 || number == 148) return;
    if (number == 403) return;
    if (number == 801 || number == 802 || number == 803 || (number >= 804 && number <= 809) || number == 811 || number == 818 || number == 820) return;
    if (number == 130 || number == 131 || number == 133) return;
    if (number == 138) return;
    if (number >= 250 && number <= 254) return;
    if (number == 185) return;
    if (number == 182) return;
    if (number == 190) return;
    if (number == 173) return;
    // 4.93 0x4B574: kernel-owned SPU image import.
    if (number == 157) return;
    // 4.93 0x48B58: SPU queue binding, consumed by stop 0x110 (0x3BF80).
    if (number == 193) return;
    // 4.93 0x1FCB0/0x1FD94: PPU pool shares.
    if (number == 54 || number == 55) return;
    // 4.93 0xAB48: system manager external events (none in the virtual console).
    if (number == 378) return;
    // 4.93 0x26D2A0: the null handler of unused table entries answers ENOSYS.
    if (lv2_syscall_null_493(uint32_t(number))) return;
    // 4.93 0x48894: SPU thread event connection; DMA events stop in the handler.
    if (number == 191) return;
    if (number == 171) return;
    if (number == 248) return;
    if (number == 82 || number == 83 || number == 85 || number == 86 || number == 87 || number == 118) return;
    if (number >=650 && number<=658) return;
    if (number == 579 || number == 635) return;
    if (number == 178 && guest_backed((u32)ctx->gpr[4], 4) && guest_backed((u32)ctx->gpr[5], 4)) return;
    if (number == 186 && (ctx->gpr[4] == 1 || ctx->gpr[4] == 2 || ctx->gpr[4] == 4)) return;
    if (number == 170 && guest_backed((uint32_t)ctx->gpr[6], 12) &&
        (vm_read32((uint32_t)ctx->gpr[6] + 8) == 0x18 || vm_read32((uint32_t)ctx->gpr[6] + 8) == 0x20A ||
         vm_read32((uint32_t)ctx->gpr[6] + 8) == 0x20 || vm_read32((uint32_t)ctx->gpr[6] + 8) == 0 ||
         vm_read32((uint32_t)ctx->gpr[6] + 8) == 4)) return;
    if (number == 172 && guest_backed((uint32_t)ctx->gpr[7], 12) &&
        (vm_read32((uint32_t)ctx->gpr[7] + 8) & ~2u) == 0 && guest_backed((uint32_t)ctx->gpr[6], 16) &&
        vm_read32((uint32_t)ctx->gpr[6]) <= 1) return;
    if (number == 128 && guest_backed((uint32_t)ctx->gpr[3], 4) &&
        guest_backed((uint32_t)ctx->gpr[4], 16)) return;
    if (number == 134 && guest_backed((uint32_t)ctx->gpr[3], 4) &&
        ctx->gpr[3] <= UINT32_MAX) return;
    if (number == 140) return;
    if (number == 129 || number == 135 || number == 137) return;
    if (number == 136) return;
    if (number == 332 && ctx->gpr[6] <= UINT32_MAX && guest_backed((uint32_t)ctx->gpr[6], 4)) return;
    if (number == 330) {
        const auto flags = ctx->gpr[4];
        const auto page = flags & ~0xFull;
        if ((flags & 0xF) == 0 || (flags & 0xF) == 0xF)
            if (page == 0 || page == 0x200 || page == 0x400) return;
    }
    // Host clocks and allocator operations have state/result regressions.
    if (number == 41 || number == 42 || number == 44 || number == 48 || number == 49 || number == 141 || number == 142 || number == 144 || number == 145 || number == 147 || number == 169 || number == 348 || number == 349 || number == 351 || number == 352) return;
    if (number == 170 && guest_backed((u32)ctx->gpr[6], 12))
        std::fprintf(stderr, "[native-blocked] SPU group type=0x%X name_bytes=%u\n",
                     vm_read32((u32)ctx->gpr[6] + 8), vm_read32((u32)ctx->gpr[6]));
    bool conditional=false;
    for(const auto n:{22,90,128,134,170,172,178,186,330,332}) conditional|=number==(uint64_t)n;
    if(!conditional) ps3_native_diagnostic_pause(ctx,"syscall",number);
    std::fprintf(stderr, "[native-blocked] LV2 requires audit syscall=%llu lr=0x%08X args=%llX,%llX,%llX,%llX\n",
                 (unsigned long long)number, (uint32_t)ctx->lr, (unsigned long long)ctx->gpr[3],
                 (unsigned long long)ctx->gpr[4], (unsigned long long)ctx->gpr[5], (unsigned long long)ctx->gpr[6]);
    std::fflush(stderr);
    ps3_native_stop();
}
