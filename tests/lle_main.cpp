#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_lle.h"
#include "native_elf_provider.h"
#include "native_ldd.h"
#include "vm.h"
#include "guest_process.h"
#include "ps3emu/error_codes.h"
#include "ps3emu/nid.h"
extern "C" int32_t sys_memory_charge_image(uint32_t,uint32_t,uint32_t*);
extern "C" int ps3_native_lle_main_elf(const uint8_t*,size_t,const char*);
extern "C" void sys_memory_release_image(uint32_t);
extern "C" int sys_memory_bind_process(uint64_t,uint32_t);
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <initializer_list>
#include <array>
#include <filesystem>
#include <fstream>
#include <thread>
#include <chrono>
extern "C" {
uint8_t* vm_base;
uint32_t ppu_load_elf(const char*);
void ps3_hle_call(uint32_t, ppu_context*);
void ps3_hle_register(uint32_t, const char*, void*);
int ppu_register_image_region(uint32_t, uint32_t);
int ps3_native_guest_range_backed(uint32_t, uint32_t);
int ppu_process_set_control(const void*, uint32_t);
void lv2_init_syscalls(void);
int ppu_run(uint32_t, uint32_t);
void ppu_register_function(uint64_t, void (*)(ppu_context*));
void ps3_indirect_call(ppu_context*);
int32_t ppu_prx_register_module(uint64_t,uint64_t);
int32_t ppu_prx_register_library(uint64_t);
extern PPU_THREAD_LOCAL ppu_context* g_active_ctx;
extern u32 g_ppu_main_stack_addr, g_ppu_main_stack_size;
}
static void extra_export(ppu_context* ctx) { ctx->gpr[3] += 1; }
// 1 when the host page of a guest address is inaccessible, 0 when it is not,
// -1 where the host cannot tell.
static int guarded(u32 address) {
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION page{};
    if(!VirtualQuery(vm_base+address,&page,sizeof page)) return -1;
    return page.Protect==PAGE_NOACCESS;
#else
    (void)address; return -1;
#endif
}
static void static_binding_start(ppu_context* ctx) {
    NativeLleExecution execution(0x09000000);
    { NativeLleExecution callee(0x09000000); }
    vm_write32(0x09208008, vm_read32(0x09208008)+1);ctx->gpr[3]=0;
}
static void static_binding_stop(ppu_context* ctx) {
    NativeLleExecution execution(0x09000000);
    vm_write32(0x0920800C,vm_read32(0x0920800C)+1);ctx->gpr[3]=0;
}
static void broken_start(ppu_context* ctx) { ++ctx->gpr[13]; ctx->gpr[3] = 0; }
static void shared_start(ppu_context* ctx) { vm_write32(0x09000030, vm_read32(0x09000030) + 1); ctx->gpr[3] = 0; }
static unsigned fs_bridge_calls = 0;
static void fs_bridge(ppu_context* ctx) { ++fs_bridge_calls; ctx->gpr[11] = 802; lv2_syscall(ctx); }
static uint32_t input_fixture_handle=UINT32_MAX,input_fixture_hid=UINT32_MAX;
static unsigned input_fixture_inserts=0,input_fixture_ends=0;
static std::array<uint8_t,132> input_fixture_report;
static void input_fixture_context(ppu_context* ctx) {
    if(!g_active_ctx || g_active_ctx!=ctx || ctx->thread_id!=17 || ctx->gpr[13]!=0x87654321) std::abort();
}
static void input_fixture_init(ppu_context* ctx) { input_fixture_context(ctx);ctx->gpr[3]=0; }
static void input_fixture_register(ppu_context* ctx) {
    input_fixture_context(ctx);ppu_context call=*ctx;
    call.gpr[11]=574;call.gpr[3]=0x09000400;call.gpr[4]=0x09000600;call.gpr[5]=5;call.gpr[6]=0;
    lv2_syscall(&call);if(uint32_t(call.gpr[3])) std::abort();
    input_fixture_handle=vm_read32(0x09000600);
    if(ps3_native_ldd_mode(input_fixture_handle)) std::abort();
    ctx->gpr[3]=input_fixture_handle;
}
static void input_fixture_port(ppu_context* ctx) {
    input_fixture_context(ctx);ppu_context call=*ctx;call.gpr[11]=575;lv2_syscall(&call);
    const auto port=uint32_t(call.gpr[3]);
    if(port<=6 && input_fixture_hid==UINT32_MAX) {
        call=*ctx;call.gpr[11]=500;call.gpr[3]=1;call.gpr[4]=port;call.gpr[5]=0x09000604;
        lv2_syscall(&call);if(uint32_t(call.gpr[3])) std::abort();
        input_fixture_hid=vm_read32(0x09000604);
    }
    ctx->gpr[3]=port;
}
static void input_fixture_insert(ppu_context* ctx) {
    input_fixture_context(ctx);
    if(ctx->gpr[3]!=input_fixture_handle || !ps3_native_guest_range_backed(uint32_t(ctx->gpr[4]),132)) std::abort();
    for(unsigned i=0;i<132;++i) input_fixture_report[i]=vm_read8(uint32_t(ctx->gpr[4])+i);
    if(input_fixture_report[3]!=8 || input_fixture_report[7]!=0x74) std::abort();
    const uint8_t axes[]={17,240,0,255};
    for(unsigned i=12;i<20;i+=2)
        if(input_fixture_report[i] || input_fixture_report[i+1]!=(input_fixture_inserts==3?axes[(i-12)/2]:128)) std::abort();
    for(unsigned i=20;i<132;++i) if(input_fixture_report[i]) std::abort();
    ++input_fixture_inserts;
    ppu_context call=*ctx;call.gpr[11]=572;lv2_syscall(&call);ctx->gpr[3]=call.gpr[3];
}
static void input_fixture_data(ppu_context* ctx) {
    input_fixture_context(ctx);const auto output=uint32_t(ctx->gpr[4]);
    ppu_context call=*ctx;call.gpr[11]=502;call.gpr[3]=input_fixture_hid;call.gpr[4]=2;call.gpr[5]=output+4;call.gpr[6]=128;
    lv2_syscall(&call);const auto count=int32_t(call.gpr[3]);
    if(count<0) std::abort();vm_write32(output,uint32_t(count)/2);ctx->gpr[3]=0;
}
static void input_fixture_end(ppu_context* ctx) {
    input_fixture_context(ctx);ppu_context call=*ctx;call.gpr[11]=501;call.gpr[3]=input_fixture_hid;
    lv2_syscall(&call);if(uint32_t(call.gpr[3])) std::abort();++input_fixture_ends;ctx->gpr[3]=0;
}
static void own_prx_exports(uint8_t* image, u32 base, const char* name, u32 nid, u32 opd) {
    auto put=[&](u32 off,u32 value){ for(u32 i=0;i<4;++i) image[off+i]=(u8)(value>>(24-i*8)); };
    image[0x300]=0x1C; image[0x303]=1; image[0x305]=1; image[0x307]=1;
    put(0x310,base+0x340); put(0x314,base+0x360); put(0x318,base+0x364);
    memcpy(image+0x340,name,strlen(name)+1); put(0x360,nid); put(0x364,opd);
}
static const char* prx_mode;
static void prx_fixture_start(ppu_context* ctx) { NativeLleExecution execution(0x09000000); shared_start(ctx); if (!strcmp(prx_mode, "prx_failure")) ctx->gpr[3] = uint64_t(int64_t(-7)); }
static void prx_fixture_export(ppu_context* ctx) { NativeLleExecution execution(0x09000000); extra_export(ctx); }
static void prx_fixture_stop(ppu_context* ctx) {
    NativeLleExecution execution(0x09000000);
    vm_write32(0x09000034,vm_read32(0x09000034)+1);
    ctx->gpr[3]=!strcmp(prx_mode,"prx_container_refuse") ? 1 : 0;
}
static const char* crt_mode;
static uint32_t crt_game_opd, crt_game_code, crt_game_toc;
static void crt_aux_start(ppu_context* ctx) {
    if (vm_read32(0x09000100) != 1 || ctx->gpr[13] != 0x09000C00) std::abort();
    vm_write32(0x09000104, 1); ctx->gpr[3] = 0;
}
static void crt_program(ppu_context* ctx) {
    if (vm_read32(0x09000104) != 1 || ctx->gpr[13] != 0x09000C00 ||
        vm_read32((uint32_t)ctx->gpr[13]) != 0xB16B00B5 || ctx->gpr[3] != 1 || !ctx->gpr[4] ||
        vm_read64((uint32_t)ctx->gpr[4] + 8) || !vm_read64((uint32_t)ctx->gpr[4])) std::abort();
    if (!strcmp(crt_mode, "crt_repeat")) { ctx->ctr = crt_game_code; ps3_indirect_call(ctx); }
    if (!strcmp(crt_mode, "crt_game_return")) return;
    puts("CRT fixture: entry OPD, argv, thread identity, replaced TLS, initialized PRX and real process exit verified");
    ctx->gpr[11] = 22; ctx->gpr[3] = 17; ctx->gpr[4] = UINT64_MAX;
    ctx->gpr[5] = !strcmp(crt_mode, "crt_exit_payload") ? 1 : 0;
    lv2_syscall(ctx); std::abort();
}
static void crt_start(ppu_context* ctx) {
    if (ctx->gpr[11] != crt_game_opd || ctx->gpr[7] != ctx->thread_id ||
        ctx->gpr[8] || ctx->gpr[9] || ctx->gpr[10] || ctx->gpr[12] != 0x100000 || vm_read32(0x09000104)) std::abort();
    if (!strcmp(crt_mode, "crt_return")) return;
    if (!strcmp(crt_mode, "crt_export_early")) { ps3_native_lle_dispatch(0xD00DC001, ctx); std::abort(); }
    const ppu_context before = *ctx;
    ctx->gpr[11] = 462; ctx->gpr[3] = UINT64_MAX; ctx->gpr[4] = UINT64_MAX;
    lv2_syscall(ctx);
    if (ctx->gpr[3] != (uint64_t)(int64_t)(int32_t)0x80010003 || vm_read32(0x09000100)) std::abort();
    *ctx = before;
    vm_write64(0x09000200, 0x30); vm_write64(0x09000208, 3);
    vm_write32(0x09000214, UINT32_MAX); vm_write64(0x09000218, UINT64_MAX);
    vm_write32(0x09000224, UINT32_MAX); vm_write32(0x09000228, 0x09000008);
    vm_write8(0x09000250, 'c'); vm_write8(0x09000251, 0);
    ctx->gpr[11] = 484; ctx->gpr[3] = 0x09000250; ctx->gpr[4] = 0x09000200;
    lv2_syscall(ctx);
    if (ctx->gpr[3]) std::abort();
    *ctx = before;
    vm_write32(0x09000100, 1); vm_write32(0x09000C00, 0xB16B00B5);
    ctx->gpr[13] = !strcmp(crt_mode, "crt_tls") ? UINT64_MAX : 0x09000C00;
    ctx->gpr[1] -= 0x100;
    if (!strcmp(crt_mode, "crt_stack")) ctx->gpr[1] = 0x09000800;
    if (!strcmp(crt_mode, "crt_thread")) ++ctx->thread_id;
    ctx->gpr[2] = crt_game_toc + (!strcmp(crt_mode, "crt_toc") ? 4 : 0);
    ctx->ctr = crt_game_code; ps3_indirect_call(ctx);
}
int main(int argc, char** argv) {
    if (argc < 2 || vm_init()) return 1;
    const u32 game_entry = ppu_load_elf(argv[1]);
    if (!game_entry) return 1;
    if(argc==3 && !std::strncmp(argv[2],"static_",7)) {
        const bool elf=!std::strncmp(argv[2],"static_elf",10) || !std::strcmp(argv[2],"static_boot");
        const bool stopping=std::strstr(argv[2],"_stop")!=nullptr;
        const char* hash="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        uint8_t provider_image[0x9000]{},consumer_image[0x400]{};
        auto put=[](uint8_t* bytes,u32 at,u32 value) { for(unsigned i=0;i<4;++i) bytes[at+i]=uint8_t(value>>(24-i*8)); };
        put(provider_image,0,0x09200020);put(provider_image,4,0x09208000);
        put(consumer_image,0,0x09000020);put(consumer_image,4,0x09008000);
        put(consumer_image,0x20,0x3C600921);put(consumer_image,0x24,0x38638008);put(consumer_image,0x28,0x4E800020);
        put(consumer_image,8,0x09000040);put(consumer_image,12,0x09008000);
        const NativeLleFunction pf[]={{0x09200020,extra_export}},cf[]={{0x09000020,static_binding_start},{0x09000040,static_binding_stop}};
        const NativeLleDataExport variables[]={{"ownStaticData",0xFACEBEEF,0x09208000}};
        NativeLleModule provider{"ownStaticProvider","ownStaticData",0x09200000,sizeof provider_image,provider_image,pf,1,nullptr,0};
        provider.data_exports=variables;provider.data_export_count=1;provider.original_sha256=hash;
        NativeLleStaticDataImport refs[]={
            {"ownStaticData",0xFACEBEEF,0x09208000,hash,0x09000022,6,8,0x921},
            {"ownStaticData",0xFACEBEEF,0x09208000,hash,0x09000026,4,8,0x8008},
            {"ownStaticData",0xFACEBEEF,0x09208000,hash,0x09000380,1,4,0x09208004}};
        put(consumer_image,0x380,0x09208004);
        NativeLleModule consumer{"ownStaticConsumer","ownStaticConsumer",0x09000000,sizeof consumer_image,consumer_image,cf,2,nullptr,0,0x09000000};
        consumer.execution_tracked=true;consumer.static_data_imports=refs;consumer.static_data_import_count=3;consumer.original_sha256=hash;
        if(ps3_native_lle_load(&consumer)) return 170;
        if(!std::strcmp(argv[2],"static_optional")) {
            // LV2 links an optional reference when its provider loads after the consumer.
            for(auto& ref:refs) ref.optional=1;
            if(!ps3_native_lle_load(&consumer)) return 190;
            if(!guarded(0x09208000)) return 195;
            if(vm_read32(0x09000380)) return 196;
            auto other=provider;other.original_sha256="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
            if(ps3_native_lle_load(&other)) return 192;
            if(!ps3_native_lle_load(&provider) || guarded(0x09208000)==1) return 193;
            if(vm_read32(0x09000380)!=0x09208004) return 197;
            ppu_context c{};
            if(!ps3_native_lle_start("ownStaticConsumer",&c) || vm_read32(0x09208008)!=1) return 194;
            return 0;
        }
        const NativeLleRange region{0x09200000,sizeof provider_image};
        const NativeLleElfProvider elf_provider{hash,variables,1,&region,1};
        auto admit_elf=[&] {
            auto fail=[](const char* reason) { std::fprintf(stderr,"Own ELF provider fixture: %s\n",reason);return false; };
            if(!ppu_register_image_region(region.address,region.size))return fail("map");
            auto* memory=guest_process_current()?guest_process_base():vm_base;
            std::memcpy(memory+region.address,provider_image,sizeof provider_image);
            vm_write64(0x09200200,0x30);vm_write64(0x09200208,1);
            vm_write8(0x09200250,'e');vm_write8(0x09200251,0);
            if(ppu_prx_register_module(0x09200250,0x09200200))return fail("resident registration");
            own_prx_exports(memory+region.address,region.address,"ownStaticData",0xFACEBEEF,0x09208000);
            vm_write16(0x09200306,0);vm_write16(0x09200308,1);
            if(ps3_native_lle_admit_initialized_elf(&elf_provider) || ps3_native_lle_load(&consumer))return fail("early admission");
            if(ppu_prx_register_library(0x09200300))return fail("library registration");
            auto invalid=elf_provider;invalid.original_sha256="not-a-source-hash";
            if(ps3_native_lle_admit_initialized_elf(&invalid))return false;
            auto bad_symbol=variables[0];bad_symbol.address+=4;invalid=elf_provider;invalid.data_exports=&bad_symbol;
            if(ps3_native_lle_admit_initialized_elf(&invalid))return false;
            NativeLleRange bad_range{0x09200000,0x8000};invalid=elf_provider;invalid.ranges=&bad_range;
            if(ps3_native_lle_admit_initialized_elf(&invalid))return false;
            return ps3_native_lle_admit_initialized_elf(&elf_provider) && !ps3_native_lle_admit_initialized_elf(&elf_provider);
        };
        // The booted ELF provides data by identity, its segments and its own registration.
        auto admit_boot=[&] {
            auto fail=[](const char* reason) { std::fprintf(stderr,"Booted ELF provider fixture: %s\n",reason);return false; };
            if(!ppu_register_image_region(region.address,region.size))return fail("map");
            std::memcpy(vm_base+region.address,provider_image,sizeof provider_image);
            vm_write64(0x09200200,0x30);vm_write64(0x09200208,1);
            vm_write8(0x09200250,'b');vm_write8(0x09200251,0);
            if(ppu_prx_register_module(0x09200250,0x09200200))return fail("resident registration");
            own_prx_exports(vm_base+region.address,region.address,"ownStaticData",0xFACEBEEF,0x09208000);
            vm_write16(0x09200306,0);vm_write16(0x09200308,1);
            uint8_t image[64+2*56]{};
            std::memcpy(image,"\x7F" "ELF\x02\x02\x01",7);image[17]=2;image[19]=21;image[39]=64;image[55]=56;image[57]=2;
            put(image,64,1);put(image,64+20,0x09200000);put(image,64+44,0x9000);
            put(image,120,0x60000002);
            if(ps3_native_lle_main_elf(image,sizeof image,"not-a-source-hash"))return fail("hash");
            image[17]=3;if(ps3_native_lle_main_elf(image,sizeof image,hash))return fail("type");image[17]=2;
            if(!ps3_native_lle_main_elf(image,sizeof image,hash) || ps3_native_lle_main_elf(image,sizeof image,hash))return fail("identity");
            if(ps3_native_lle_load(&consumer))return fail("unregistered export");
            if(ppu_prx_register_library(0x09200300))return fail("library registration");
            return true;
        };
        if(!std::strcmp(argv[2],"static_lifecycle")) provider.start_opd=0x09200000;
        if(!std::strcmp(argv[2],"static_boot") ? !admit_boot() : elf ? !admit_elf() : !ps3_native_lle_load(&provider)) return 171;
        auto invalid=consumer;invalid.static_data_imports=nullptr;
        if(ps3_native_lle_load(&invalid)) return 172;
        for(unsigned mode=0;mode<6;++mode) {
            auto saved=refs[0];
            if(mode==0) refs[0].nid++;
            if(mode==1) refs[0].address+=4;
            if(mode==2) refs[0].provider_sha256="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
            if(mode==3) refs[0].immediate++;
            if(mode==4) refs[0].slot++;
            if(mode==5) refs[0].addend=0x1000;
            if(ps3_native_lle_load(&consumer)) return 173;
            refs[0]=saved;
        }
        for(unsigned mode=0;mode<4;++mode) {
            auto saved=refs[2];
            if(mode==0) refs[2].slot+=2;
            if(mode==1) refs[2].immediate+=4;
            if(mode==2) refs[2].address+=4;
            if(mode==3) refs[2].slot=0x090003FE;
            if(ps3_native_lle_load(&consumer)) return 198;
            refs[2]=saved;
        }
        if(!std::strcmp(argv[2],"static_process") || !std::strcmp(argv[2],"static_elf_process")) {
            const auto child=guest_process_create();
            if(!child || !guest_process_bind(child) || ps3_native_lle_load(&consumer) ||
               (elf ? !admit_elf() : !ps3_native_lle_load(&provider))) return 174;
            vm_write32(0x09208008,100);
            if(!ps3_native_lle_load(&consumer)) return 175;
            ppu_context c{};if(!ps3_native_lle_start("ownStaticConsumer",&c) || vm_read32(0x09208008)!=101) return 176;
            if(!guest_process_bind(0) || vm_read32(0x09208008) || !guest_process_destroy(child)) return 177;
        }
        if(stopping) {
            const char* path="/dev_flash/vsh/module/consumer.sprx";
            memcpy(consumer_image+0x100,path,strlen(path)+1);consumer_image[0x300]=0x1C;
            const NativeLleExport public_export{0xD00DC009,consumer.start_opd};
            if(std::strstr(argv[2],"_public")) {
                consumer.exports=&public_export;consumer.export_count=1;
                own_prx_exports(consumer_image,consumer.base,consumer.library,public_export.nid,public_export.opd);
            }
            NativePrxIdentity identity{&consumer,"consumer.sprx",true,0x09000300,0x0900031C,path,0,0x09000008};
            if(!ps3_native_prx_prepare(&identity)) return 181;
            if(!elf) {
                vm_write64(0x09200200,0x30);vm_write64(0x09200208,1);
                vm_write8(0x09200250,'p');
                if(ppu_prx_register_module(0x09200250,0x09200200))return 182;
            }
            memcpy(vm_base+0x09200400,path,strlen(path)+1);
            ppu_context c{};c.thread_id=11;
            auto call=[&](u32 sc,u32 id,u32 opt=0) { c.gpr[3]=id;c.gpr[4]=0;c.gpr[5]=opt;c.gpr[11]=sc;lv2_syscall(&c);return u32(c.gpr[3]); };
            lv2_init_syscalls();
            const auto id=call(480,0x09200400);if(int32_t(id)<=0)return 183;
            const u32 opt=0x09200500;vm_write64(opt,0x28);vm_write64(opt+8,1);
            if(call(481,id,opt))return 184;ps3_native_call_opd(&c,consumer.start_opd);
            vm_write64(opt+8,2);vm_write64(opt+0x18,c.gpr[3]);if(call(481,id,opt))return 185;
            vm_write64(opt+8,1);
            if(std::strstr(argv[2],"_active")) { NativeLleExecution frame(consumer.base);{ NativeLleExecution callee(consumer.base); }call(482,id,opt);return 186; }
            if(std::strstr(argv[2],"_provider"))refs[0].provider_sha256="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
            if(call(482,id,opt))return 187;
            if(std::strstr(argv[2],"_thread")) { ++c.thread_id;ps3_native_call_opd(&c,identity.stop_opd);return 188; }
            ps3_native_call_opd(&c,identity.stop_opd);
            vm_write64(opt+8,2);vm_write64(opt+0x18,c.gpr[3]);if(call(482,id,opt))return 189;
            if(std::strstr(argv[2],"_retired")) { ps3_native_call_opd(&c,identity.stop_opd);return 190; }
            if(call(483,id) || call(483,id)!=u32(CELL_ESRCH) ||
               ps3_native_guest_range_backed(consumer.base,consumer.size) ||
               vm_read32(0x09208008)!=1 || vm_read32(0x0920800C)!=1)return 191;
            const auto reloaded=call(480,0x09200400);
            if(int32_t(reloaded)<=0 || reloaded==id || vm_read32(consumer.base+0x24)!=0x38638008)return 192;
            puts("Static AOT consumer: original stop, provider retained, stale ID and clean reload verified");return 0;
        }
        if(!ps3_native_lle_load(&consumer)) return 178;
        if(!std::strcmp(argv[2],"static_operand")) vm_write16(0x09000026,0x800C);
        if(!std::strcmp(argv[2],"static_opcode")) vm_write32(0x09000020,0x60600921);
        ppu_context c{};
        if(!ps3_native_lle_start("ownStaticConsumer",&c) || vm_read32(0x09208008)!=1) return 179;
        if((!elf && !ps3_native_lle_load(&provider)) || vm_read32(0x09208008)!=1) return 180;
        puts("Static AOT bindings: exact provider, instruction operands, lifecycle and process isolation verified");return 0;
    }
    if(argc==4 && !std::strcmp(argv[2],"input_ldd")) {
#ifdef _WIN32
        // This own ELF fixture supplies its own unprivileged process profile.
        const uint8_t control[32]{};
        if(!ppu_process_set_control(control,sizeof control)) return 169;
        const auto path=std::filesystem::absolute(std::filesystem::path(argv[3]));
        { std::ofstream file(path,std::ios::binary|std::ios::trunc);if(!file) return 160; }
        if(_putenv_s("PS3_NATIVE_INPUT_MODE","ldd") || _wputenv_s(L"PS3_NATIVE_INPUT_FILE",path.c_str())) return 161;
        std::array<uint8_t,4096> image{};
        const uint32_t base=0x09000000;
        auto put=[&](uint32_t offset,uint32_t value) {
            for(unsigned i=0;i<4;++i) image[offset+i]=uint8_t(value>>(24-i*8));
        };
        for(unsigned i=0;i<6;++i) { put(i*8,base+0x100+i*4);put(i*8+4,base+0x800); }
        std::memcpy(image.data()+0x414,"Own software controller",24);
        const NativeLleFunction functions[]={{base+0x100,input_fixture_init},{base+0x104,input_fixture_register},
            {base+0x108,input_fixture_end},{base+0x10C,input_fixture_data},{base+0x110,input_fixture_port},
            {base+0x114,input_fixture_insert}};
        const NativeLleExport exports[]={{0x1CF98800,base},{0x20A97BA2,base+8},{0x4D9B75D5,base+16},
            {0x8B72CDA1,base+24},{0x8B8231E5,base+32},{0xBAFD6409,base+40}};
        const NativeLleModule module{"ownInput","sys_io",base,uint32_t(image.size()),image.data(),functions,6,exports,6};
        if(!ps3_native_lle_load(&module) || vm_commit(0xD0000000,0x100000)) return 162;
        g_ppu_main_stack_addr=0xD0000000;g_ppu_main_stack_size=0x100000;lv2_init_syscalls();
        ppu_context ctx{};for(unsigned i=0;i<32;++i) ctx.gpr[i]=0x11000000+i;
        ctx.thread_id=17;ctx.gpr[1]=0xD00FFE00;ctx.gpr[2]=0x12345678;ctx.gpr[13]=0x87654321;ctx.lr=0x10000;
        g_active_ctx=&ctx;
        for(unsigned i=0;i<132;++i) vm_write8(uint32_t(ctx.gpr[1])-0x120+i,uint8_t(0x40+i));
        std::array<uint8_t,132> protected_bytes{};
        for(unsigned i=0;i<132;++i) protected_bytes[i]=vm_read8(uint32_t(ctx.gpr[1])-0x120+i);
        auto dispatch=[&](uint32_t nid) {
            const auto before=ctx;
            if(!ps3_native_lle_dispatch(nid,&ctx) || uint32_t(ctx.gpr[3]) || g_active_ctx!=&ctx ||
               ctx.thread_id!=before.thread_id || ctx.lr!=before.lr) std::abort();
            for(unsigned i=0;i<32;++i) if(i!=3 && ctx.gpr[i]!=before.gpr[i]) std::abort();
            for(unsigned i=0;i<132;++i)
                if(vm_read8(uint32_t(ctx.gpr[1])-0x120+i)!=protected_bytes[i]) std::abort();
        };
        dispatch(0x1CF98800);
        if(input_fixture_handle!=0 || ps3_native_ldd_mode(0)!=1 || ps3_native_ldd_port(0)!=0) return 163;
        ctx.gpr[3]=0;ctx.gpr[4]=base+0x700;dispatch(0x8B72CDA1);
        if(input_fixture_inserts!=1 || vm_read32(base+0x700)!=8 || vm_read32(base+0x708)) return 164;
        { std::ofstream file(path,std::ios::binary|std::ios::trunc);if(!(file<<"0x0008 20\n")) return 165; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        dispatch(0x8B72CDA1);
        if(input_fixture_inserts!=2 || vm_read32(base+0x708)!=0x00080000 || input_fixture_report[9]!=8) return 166;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));dispatch(0x8B72CDA1);
        if(input_fixture_inserts!=3 || vm_read32(base+0x708) || input_fixture_report[9]) return 167;
        { std::ofstream file(path,std::ios::binary|std::ios::trunc);if(!(file<<"0x0 100 0 255 17 240\n")) return 170; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));dispatch(0x8B72CDA1);
        if(input_fixture_inserts!=4 || vm_read32(base+0x708) ||
           vm_read32(base+0x70C)!=0x001100F0 || vm_read32(base+0x710)!=0x000000FF) return 171;
        std::this_thread::sleep_for(std::chrono::milliseconds(120));dispatch(0x8B72CDA1);
        if(input_fixture_inserts!=5 || vm_read32(base+0x70C)!=0x00800080 ||
           vm_read32(base+0x710)!=0x00800080) return 172;
        dispatch(0x4D9B75D5);
        if(input_fixture_ends!=1 || ps3_native_ldd_epoch(0)) return 168;
        std::puts("Synthetic input AOT: owning PPU/TLS, original-export hooks, mode/port, 132-byte buttons/axes/release, preserved caller frame and End cleanup verified");
        return 0;
#else
        return 2;
#endif
    }
    if (argc == 3 && !strncmp(argv[2], "prx_", 4)) {
        prx_mode = argv[2];
        const bool isolated_container=!strcmp(prx_mode,"prx_container_process");
        if(isolated_container) lv2_init_syscalls();
        if(isolated_container && (!guest_process_bind(guest_process_create()) ||
           !sys_memory_bind_process(0,UINT32_MAX))) return 107;
        auto* guest_bytes=isolated_container ? guest_process_base() : vm_base;
        uint8_t image[4096]{};
        auto put = [&](u32 off, u32 value) { for (u32 i = 0; i < 4; ++i) image[off+i] = (u8)(value >> (24-i*8)); };
        put(0, 0x09000040); put(4, 0x09000800); put(8, 0x09000060); put(12, 0x09000800);
        put(16,0x09000080); put(20,0x09000800);
        memcpy(image + 0x100, "/dev_flash/sys/external/own.sprx", sizeof("/dev_flash/sys/external/own.sprx"));
        const NativeLleFunction functions[] = {{0x09000040, prx_fixture_start}, {0x09000060, prx_fixture_export},{0x09000080,prx_fixture_stop}};
        const NativeLleExport exports[] = {{0xD00DC001, 0x09000008}};
        NativeLleModule module{"ownPrx", "ownLib", 0x09000000, sizeof image, image, functions, 3, exports, 1, 0x09000000};
        module.execution_tracked=true;
        own_prx_exports(image,0x09000000,"ownLib",0xD00DC001,0x09000008);
        NativePrxIdentity identity{&module, "own.sprx", true,0x09000300,0x0900031C};
        identity.imports_begin=identity.imports_end=0x09000400;
        const bool container_mode=!strncmp(prx_mode,"prx_container",13);
        if (container_mode) { identity.guest_path="/dev_flash/sys/internal/own.sprx"; identity.memory_bytes=0x20000; identity.stop_opd=0x09000010; }
        if(!strcmp(prx_mode,"prx_vsh")) {
            identity.guest_path="/dev_flash/vsh/module/own.sprx";
            memset(image+0x100,0,64);memcpy(image+0x100,identity.guest_path,strlen(identity.guest_path)+1);
            auto invalid=identity;invalid.guest_path="/dev_flash/vsh/module/../own.sprx";
            if(ps3_native_prx_prepare(&invalid))return 108;
        }
        if (!ps3_native_prx_prepare(&identity) || ps3_native_prx_prepare(&identity)) return 60;
        auto overlap=module; overlap.name="ownOverlap"; overlap.library="ownOverlap";
        const NativeLleExport overlap_exports[]={{0xD00DC004,0x09000008}};
        overlap.exports=overlap_exports;
        auto overlap_identity=identity; overlap_identity.module=&overlap; overlap_identity.filename="overlap.sprx"; overlap_identity.guest_path=nullptr;
        if (ps3_native_prx_prepare(&overlap_identity)) return 102;
        if (isolated_container ? !guest_process_map_private(0x30000,0x10000) : vm_commit(0x30000,0x10000)) return 61;
        g_ppu_main_stack_addr = 0x30000; g_ppu_main_stack_size = 0x10000;
        memcpy(guest_bytes + 0x30100, image + 0x100, sizeof("/dev_flash/sys/external/own.sprx"));
        if(!isolated_container) lv2_init_syscalls(); ppu_context c{}; c.thread_id = 42; c.gpr[1] = 0x3FF00;
        auto call = [&](u32 sc, u64 a, u64 b=0, u64 d=0) { c.gpr[11]=sc; c.gpr[3]=a; c.gpr[4]=b; c.gpr[5]=d; lv2_syscall(&c); return (u32)c.gpr[3]; };
        memcpy(guest_bytes+0x30700,"ownPrx",7);memcpy(guest_bytes+0x30720,"ownLib",7);
        if(call(496,0)!=(u32)CELL_EINVAL || call(496,UINT64_MAX)!=(u32)CELL_EPERM ||
           call(496,0x30700)!=0x8001112Eu) return 103;
        memcpy(guest_bytes+0x30600,"ownProcess",11);
        vm_write64(0x30650,0x30); vm_write64(0x30658,1);
        if (call(484,0x30600,0x30650)) return 84;
        if (container_mode) {
            memcpy(guest_bytes+0x30100,identity.guest_path,strlen(identity.guest_path)+1);
            if (!strcmp(prx_mode,"prx_container_path")) memcpy(guest_bytes+0x30100,"/dev_flash/sys/external/own.sprx",sizeof("/dev_flash/sys/external/own.sprx"));
            if (call(324,0x30200,0x100000)) return 86;
            const u32 cid=vm_read32(0x30200);
            c.gpr[6]=0;
            if (call(497,UINT64_MAX,cid)!=(u32)CELL_EFAULT || call(497,0x30100,cid+1)!=(u32)CELL_ESRCH) return 87;
            u32 charge=0;
            if (sys_memory_charge_image(cid,0x100000,&charge)) return 88;
            if (call(497,0x30100,cid)!=(u32)CELL_ENOMEM || ps3_native_guest_range_backed(module.base,module.size)) return 89;
            sys_memory_release_image(charge);
            const u32 id=call(497,0x30100,cid);
            if (id!=0x23000000u || !ps3_native_guest_range_backed(module.base,module.size)) return 90;
            if(call(496,0x30700,UINT64_MAX,UINT64_MAX)!=id || call(496,0x30720)!=0x8001112Eu) return 104;
            if (!strcmp(prx_mode,"prx_container_unstarted_unload")) call(483,id);
            if (call(343,0x30300,cid) || vm_read32(0x30300)!=0x100000 || vm_read32(0x30304)!=0xE0000 || call(325,cid)!=(u32)CELL_EBUSY) return 91;
            vm_write64(0x31000,0x28); vm_write64(0x31008,1);
            if (call(481,id,0,0x31000) || vm_read64(0x31010)!=module.start_opd) return 92;
            ps3_native_call_opd(&c,module.start_opd);
            vm_write64(0x31008,2); vm_write64(0x31018,c.gpr[3]);
            if (call(481,id,0,0x31000) || vm_read32(0x09000030)!=1) return 93;
            if (call(483,id)!=0x80011138u || call(482,id)!=(u32)CELL_EINVAL || call(482,id,0,UINT64_MAX)!=(u32)CELL_EFAULT) return 94;
            vm_write64(0x31008,1);
            if (call(482,id,0,0x31000) || vm_read64(0x31010)!=identity.stop_opd || vm_read32(0x09000034)) return 95;
            if (call(482,id,0,0x31000)!=0x8001113Fu) return 96;
            ps3_native_call_opd(&c,identity.stop_opd);
            vm_write64(0x31008,2); vm_write64(0x31018,c.gpr[3]);
            if (!strcmp(prx_mode,"prx_container_thread")) ++c.thread_id;
            const u32 stopped=call(482,id,0,0x31000);
            if (!strcmp(prx_mode,"prx_container_refuse")) {
                if (stopped!=0x80011136u || call(483,id)!=0x80011138u) return 97;
                puts("PRX stop refusal: original result retained, live image and memory preserved"); return 0;
            }
            if (stopped || vm_read32(0x09000034)!=1) return 98;
            if (!strcmp(prx_mode,"prx_container_repeat_completion")) call(482,id,0,0x31000);
            if (!strcmp(prx_mode,"prx_container_after_stop")) ps3_native_lle_dispatch(0xD00DC001,&c);
            if (!strcmp(prx_mode,"prx_container_active")) { NativeLleExecution executing(module.base); call(483,id); }
            if (call(483,id) || ps3_native_guest_range_backed(module.base,module.size) || call(483,id)!=(u32)CELL_ESRCH) return 99;
            if(call(496,0x30700)!=0x8001112Eu) return 105;
            if (!strcmp(prx_mode,"prx_container_after_unload")) prx_fixture_export(&c);
            if (call(343,0x30300,cid) || vm_read32(0x30304)!=0x100000) return 100;
            const u32 reloaded=call(497,0x30100,cid);
            if (!reloaded || reloaded==id || vm_read32(0x09000030) || vm_read32(0x09000034)) return 101;
            puts("PRX container: quota, exhaustion, original start/stop, unlink, unload, stale ID and clean reload verified"); return 0;
        }
        ps3_native_lle_start_all(&c);
        if (ps3_native_guest_range_backed(0x09000000, sizeof image) || ps3_native_lle_start("ownLib", &c)) return 62;
        if (!strcmp(prx_mode, "prx_early")) ps3_native_lle_dispatch(0xD00DC001, &c);
        if (call(480, UINT64_MAX) != (u32)CELL_EFAULT) return 63;
        if (!strcmp(prx_mode, "prx_path")) vm_write8(0x30118, 'X');
        if (!strcmp(prx_mode, "prx_location")) vm_write8(0x30117, 'X');
        if (!strcmp(prx_mode, "prx_flags")) call(480, 0x30100, 1);
        const u32 id = call(480, 0x30100);
        if (id != 0x23000000u) return 64;
        if(call(496,0x30700,UINT64_MAX,UINT64_MAX)!=id || call(496,0x30720)!=0x8001112Eu) return 104;
        if (!strcmp(prx_mode, "prx_repeat_load")) call(480, 0x30100);
        vm_write64(0x31000, 0x28); vm_write64(0x31008, 1);
        vm_write64(0x31010, 0xA5A5A5A5A5A5A5A5ull);
        if (call(481, id, 0, 0x40000) != (u32)CELL_EFAULT || call(481, id) != (u32)CELL_EINVAL ||
            call(481, 0, 0, 0x31000) != (u32)CELL_EINVAL || call(481, 0x7FFFFFFF, 0, 0x31000) != (u32)CELL_ESRCH ||
            vm_read64(0x31010) != 0xA5A5A5A5A5A5A5A5ull) return 65;
        if (!strcmp(prx_mode, "prx_descriptor")) vm_write32(0x09000000, 0x09000044);
        if (!strcmp(prx_mode, "prx_export_table")) vm_write32(0x09000364,0x09000000);
        if (call(481, id, 0, 0x31000) || vm_read64(0x31010) != 0x09000000 || vm_read64(0x31020) != UINT64_MAX || vm_read32(0x09000030)) return 66;
        c.gpr[3]=9;
        if (!ps3_native_lle_dispatch(0xD00DC001,&c) || c.gpr[3]!=10 || vm_read32(0x09000030)) return 85;
        ps3_native_call_opd(&c, (u32)vm_read64(0x31010));
        const u64 result = c.gpr[3];
        if (vm_read32(0x09000030) != 1) return 67;
        vm_write64(0x31008, 2); vm_write64(0x31018, result);
        if (!strcmp(prx_mode, "prx_thread")) ++c.thread_id;
        if (call(481, id, 0, 0x31000)) return 68;
        c.gpr[3] = 7; c.gpr[2] = 0x11223344;
        vm_write64((u32)c.gpr[1]+0x28, UINT64_MAX);
        ps3_hle_call(0xD00DC001, &c);
        if (c.gpr[3] != 8 || c.gpr[2] != 0x11223344 || vm_read64((u32)c.gpr[1]+0x28) != 0x11223344) return 69;
        vm_write64(0x31008, 1); vm_write64(0x31010, UINT64_MAX);
        if (call(481, id, 0, 0x31000) != 0x80011001u || vm_read64(0x31010) != UINT64_MAX) return 70;
        const auto child = guest_process_create();
        if (!child || !guest_process_bind(child) || !guest_process_map_private(0x30000, 0x10000)) return 71;
        vm_write64(0x31000, 0x28); vm_write64(0x31008, 1);
        c.gpr[3]=id; c.gpr[4]=0; c.gpr[5]=0x31000;
        if (ps3_native_prx_start(&c) != (s32)CELL_ESRCH || ps3_native_lle_library("ownLib") ||
            ps3_native_lle_owns(0xD00DC001) || ps3_native_lle_dispatch(0xD00DC001, &c)) return 72;
        if (!ps3_native_prx_prepare(&identity) || !ps3_native_lle_owns(0xD00DC001)) return 73;
        memcpy(guest_process_base()+0x30700,"ownPrx",7);c.gpr[3]=0x30700;
        if(ps3_native_prx_get_module_id_by_name(&c)!=(s32)0x8001112Eu) return 106;
        memcpy(guest_process_base() + 0x30100, image + 0x100, sizeof("/dev_flash/sys/external/own.sprx"));
        c.gpr[3]=0x30100; c.gpr[4]=c.gpr[5]=0;
        const s64 child_id = ps3_native_prx_load(&c);
        if (child_id != 0x23000100u || vm_read32(0x09000030)) return 74;
        vm_write32(0x09000030, 0xB16B00B5);
        if (!guest_process_bind(0) || !guest_process_destroy(child) || vm_read32(0x09000030) != 1) return 75;
        uint8_t a_image[4096]{}, b_image[4096]{};
        auto descriptor = [](uint8_t* bytes, u32 base) {
            const u32 values[] = {base+0x20, base+0x8000};
            for (u32 j=0;j<2;++j) for(u32 k=0;k<4;++k) bytes[j*4+k]=(u8)(values[j]>>(24-k*8));
        };
        descriptor(a_image,0x0A000000); descriptor(b_image,0x0B000000);
        const NativeLleFunction a_fn[]={{0x0A000020,extra_export}}, b_fn[]={{0x0B000020,extra_export}};
        const NativeLleExport a_ex[]={{0xD00DC002,0x0A000000}}, b_ex[]={{0xD00DC003,0x0B000000}};
        NativeLleModule am{"ownA","ownA",0x0A000000,sizeof a_image,a_image,a_fn,1,a_ex,1};
        NativeLleModule bm{"ownB","ownB",0x0B000000,sizeof b_image,b_image,b_fn,1,b_ex,1};
        own_prx_exports(a_image,0x0A000000,"ownA",0xD00DC002,0x0A000000);
        own_prx_exports(b_image,0x0B000000,"ownB",0xD00DC003,0x0B000000);
        NativePrxIdentity ai{&am,"a.sprx",true,0x0A000300,0x0A00031C}, bi{&bm,"b.sprx",true,0x0B000300,0x0B00031C};
        am.execution_tracked=true;ai.imports_begin=ai.imports_end=0x0A000400;
        // Own B imports own A's library; the attribute decides whether A may stop.
        b_image[0x400]=0x2C;b_image[0x405]=1;b_image[0x410]=0x0B;b_image[0x412]=4;b_image[0x413]=0x40;memcpy(b_image+0x440,"ownA",5);
        bi.imports_begin=0x0B000400;bi.imports_end=0x0B00042B;
        if (ps3_native_prx_prepare(&bi)) return 109;
        bi.imports_end=0x0B00042C;
        if (!ps3_native_prx_prepare(&ai) || !ps3_native_prx_prepare(&bi)) return 77;
        memcpy(vm_base+0x30200,"/dev_flash/sys/external/a.sprx",sizeof("/dev_flash/sys/external/a.sprx"));
        memcpy(vm_base+0x30300,"/dev_flash/sys/external/b.sprx",sizeof("/dev_flash/sys/external/b.sprx"));
        vm_write64(0x30400,0x30200); vm_write64(0x30408,0x30300); vm_write64(0x30500,UINT64_MAX);
        if (ps3_native_guest_range_backed(am.base,am.size) || ps3_native_guest_range_backed(bm.base,bm.size)) return 78;
        c.gpr[6]=0; c.gpr[7]=0x30500;
        if (!strcmp(prx_mode,"prx_batch_flags")) call(465,2,0x30400,1);
        if (!strcmp(prx_mode,"prx_batch_unknown")) vm_write8(0x30318,'X');
        const bool bad_output=!strcmp(prx_mode,"prx_batch_output");
        if (bad_output) c.gpr[7]=UINT64_MAX;
        const u32 loaded_result=call(465,2,0x30400);
        if (!ps3_native_guest_range_backed(am.base,am.size) || !ps3_native_guest_range_backed(bm.base,bm.size)) return 79;
        if (bad_output) {
            if (loaded_result!=(u32)CELL_EFAULT || vm_read64(0x30500)!=UINT64_MAX) return 80;
            puts("PRX batch: real mappings retained on the original late copy-out error"); return 0;
        }
        const u32 aid=vm_read32(0x30500),bid=vm_read32(0x30504);
        if (loaded_result || !aid || !bid || aid==bid || aid==id || bid==id || aid==child_id || bid==child_id) return 81;
        if (!strcmp(prx_mode,"prx_batch_early")) ps3_native_lle_dispatch(0xD00DC002,&c);
        for (const u32 mid : {aid,bid}) {
            vm_write64(0x31008,1);
            if (call(481,mid,0,0x31000) || vm_read64(0x31010)!=UINT64_MAX || vm_read64(0x31020)!=UINT64_MAX) return 82;
            vm_write64(0x31008,2); vm_write64(0x31018,0);
            if (call(481,mid,0,0x31000)) return 83;
        }
        auto stop=[&](u32 mid) {
            vm_write64(0x31008,1); const u32 begun=call(482,mid,0,0x31000); if (begun) return begun;
            vm_write64(0x31008,2); vm_write64(0x31018,0); return call(482,mid,0,0x31000);
        };
        if (stop(aid)!=0x8001113Eu || !ps3_native_lle_dispatch(0xD00DC002,&c)) return 110;
        b_image[0x405]=9;
        if (stop(aid) || stop(aid)!=0x80011135u) return 111;
        puts("PRX fixture: verified identity, deferred host start, real original entry, two-phase LV2 start, result gating, invalid/foreign IDs, import TOC slot and process isolation verified");
        return 0;
    }
    if (argc == 3 && !strncmp(argv[2], "crt", 3)) {
        crt_mode = argv[2]; crt_game_opd = game_entry;
        crt_game_code = vm_read32(game_entry); crt_game_toc = vm_read32(game_entry + 4);
        uint8_t image[4096]{};
        auto put = [&](u32 off, u32 value) { for (u32 i = 0; i < 4; ++i) image[off + i] = (u8)(value >> (24 - i * 8)); };
        put(0, 0x09000040); put(4, 0x09000800); put(8, 0x09000060); put(12, 0x09000800);
        const NativeLleFunction crt_functions[] = {{0x09000040, crt_start}, {0x09000060, extra_export}};
        const NativeLleExport crt_exports[] = {{0xD00DC001, 0x09000008}};
        NativeLleModule crt{"liblv2", "sysPrxForUser", 0x09000000, sizeof(image), image, crt_functions, 2, crt_exports, 1, 0x09000000};
        uint8_t aux_image[64]{};
        aux_image[0] = 0x0A; aux_image[3] = 0x20; aux_image[4] = 0x0A; aux_image[6] = 0x80;
        const NativeLleFunction aux_functions[] = {{0x0A000020, crt_aux_start}};
        const NativeLleExport aux_exports[] = {{0xD00DC002, 0x0A000000}};
        NativeLleModule aux{"ownAux", "ownAux", 0x0A000000, sizeof(aux_image), aux_image, aux_functions, 1, aux_exports, 1, 0x0A000000};
        if (!ps3_native_lle_load(&aux) || !ps3_native_lle_load(&crt)) return 50;
        ppu_context wrong{};
        if (ps3_native_lle_start("sysPrxForUser", &wrong)) return 51;
        if (!strcmp(crt_mode, "crt_descriptor")) vm_write32(0x09000000, 0x09000044);
        ppu_register_function(crt_game_code, crt_program);
        lv2_init_syscalls(); ppu_run(game_entry, 0xD0100000); return 52;
    }
    const auto* module = ps3_native_firmware_definition();
    if (ppu_register_image_region(0x0D000000, 4096)) return 11;
    if (!module || ps3_native_lle_owns(0xD00DFEED)) return 2;
    if (argc == 3) {
        static const struct { const char* mode; const char* library; const char* symbol; } clients[] = {
            {"music_missing_export", "cellMusicUtility", "cellMusicInitialize"},
            {"resc_missing_export", "cellResc", "cellRescInit"},
            {"userinfo_missing_export", "cellUserInfo", "cellUserInfoGetStat"},
            {"search_missing_export", "cellSearchUtility", "cellSearchInitialize"},
            {"np_missing_export", "sceNp", "sceNpInit"},
            {"avc2_missing_export", "cellSysutilAvc2", "cellSysutilAvc2Load"},
            {"pamf_missing_export", "cellPamf", "cellPamfReaderInitialize"},
            {"sail_missing_export", "cellSail", "cellSailPlayerInitialize"},
            {"fiber_missing_export", "cellFiber", "cellFiberPpuInitialize"},
            {"gem_missing_export", "libgem", "cellGemInit"},
            {"camera_missing_export", "cellCamera", "cellCameraInit"}
        };
        for (const auto& test : clients) {
            if (std::strcmp(argv[2], test.mode)) continue;
            auto owned = *module; owned.library = test.library;
            if (!ps3_native_lle_load(&owned)) return 40;
            const auto nid = ps3_compute_nid(test.symbol);
            ps3_hle_register(nid, test.symbol, (void*)extra_export);
            ppu_context ctx{}; ps3_hle_call(nid, &ctx); return 41;
        }
    }
    if (argc == 3 && !std::strcmp(argv[2], "lv2dbg_missing_export")) {
        auto owned = *module; owned.library = "sys_lv2dbg";
        if (!ps3_native_lle_load(&owned)) return 38;
        const char* name = "sys_dbg_get_thread_list";
        const auto nid = ps3_compute_nid(name);
        ps3_hle_register(nid, name, (void*)extra_export);
        ppu_context ctx{}; ps3_hle_call(nid, &ctx); return 39;
    }
    if (argc == 3 && (!std::strcmp(argv[2], "atrac_missing_export") || !std::strcmp(argv[2], "adec_missing_export"))) {
        const bool atrac = !std::strcmp(argv[2], "atrac_missing_export");
        auto owned = *module; owned.library = atrac ? "cellAtrac" : "cellAdec";
        if (!ps3_native_lle_load(&owned)) return 36;
        const char* name = atrac ? "cellAtracDecode" : "cellAdecOpen";
        const auto nid = ps3_compute_nid(name);
        ps3_hle_register(nid, name, (void*)extra_export);
        ppu_context ctx{}; ps3_hle_call(nid, &ctx); return 37;
    }
    if (argc == 3 && !std::strcmp(argv[2], "data")) {
        uint8_t consumer_image[64] = {9,0,0,32,9,0,128,0}; consumer_image[51] = 4; consumer_image[55] = 0x7B;
        const NativeLleFunction consumer_function[] = {{0x09000020, extra_export}};
        const NativeLleExport consumer_export[] = {{0xD00DFC00, 0x09000000}};
        const NativeLleDataImport ref[] = {{"ownData", 0xFACEBEEF, 0x09000030}};
        NativeLleModule consumer{"ownConsumer", "ownConsumer", 0x09000000, 64, consumer_image,
                                consumer_function, 1, consumer_export, 1};
        consumer.data_imports = ref; consumer.data_import_count = 1;
        auto invalid = consumer; invalid.data_imports = nullptr;
        if (ps3_native_lle_load(&invalid) || !ps3_native_lle_load(&consumer) ||
            vm_read32(0x09000030) || vm_read32(0x09000034) != 0x7B) return 32;
        uint8_t provider_image[64] = {9,0x20,0,32,9,0x20,128,0}; provider_image[51] = 7;
        const NativeLleFunction provider_function[] = {{0x09200020, extra_export}};
        const NativeLleDataExport variable[] = {{"ownData", 0xFACEBEEF, 0x09200030}};
        NativeLleModule provider{"ownProvider", "ownData", 0x09200000, 64, provider_image,
                                provider_function, 1, nullptr, 0};
        provider.data_exports = variable; provider.data_export_count = 1;
        const NativeLleDataExport outside[] = {{"ownData", 0xFACEBEEF, 0x09200040}};
        invalid = provider; invalid.data_exports = outside;
        if (ps3_native_lle_load(&invalid) || !ps3_native_lle_load(&provider) ||
            vm_read32(0x09000030) != 0x09200030 || vm_read32(vm_read32(0x09000030)) != 7) return 33;
        vm_write32(0x09200030, 11);
        if (!ps3_native_lle_load(&provider) || vm_read32(0x09200030) != 11) return 34;
        vm_write32(0x09000030, 0x09200031);
        const uint8_t second_image[64] = {9,0x60,0,32,9,0x60,128,0};
        const NativeLleFunction second_function[] = {{0x09600020, extra_export}};
        const NativeLleExport second_export[] = {{0xD00DFC01, 0x09600000}};
        const NativeLleDataImport second_ref[] = {{"ownData", 0xFACEBEEF, 0x09600030}};
        NativeLleModule second{"ownSecondConsumer", "ownSecondConsumer", 0x09600000, 64, second_image,
                              second_function, 1, second_export, 1};
        second.data_imports = second_ref; second.data_import_count = 1;
        if (!ps3_native_lle_load(&second) || vm_read32(0x09600030) != 0x09200030 ||
            vm_read32(0x09000030) != 0x09200031 || vm_read32(0x09200030) != 11) return 35;
        puts("Verified optional PRX data references, late binding, opaque addresses and preserved resident state"); return 0;
    }
    if (argc == 3 && (!std::strcmp(argv[2], "http_missing_export") || !std::strcmp(argv[2], "ssl_missing_export"))) {
        const bool http = !std::strcmp(argv[2], "http_missing_export");
        auto owned = *module; owned.library = http ? "cellHttp" : "cellSsl";
        if (!ps3_native_lle_load(&owned)) return 30;
        const char* name = http ? "cellHttpInit" : "cellSslInit";
        const auto nid = ps3_compute_nid(name);
        ps3_hle_register(nid, name, (void*)extra_export);
        ppu_context ctx{}; ps3_hle_call(nid, &ctx); return 31;
    }
    if (argc == 3 && (!std::strcmp(argv[2], "gcm_missing_export") || !std::strcmp(argv[2], "gcm_missing_private"))) {
        auto owned = *module; owned.library = "cellGcmSys";
        if (!ps3_native_lle_load(&owned)) return 19;
        const char* name = !std::strcmp(argv[2], "gcm_missing_export") ? "cellGcmGetTimeStamp" : "_cellGcmInitBody";
        const auto nid = ps3_compute_nid(name);
        ps3_hle_register(nid, name, (void*)extra_export);
        ppu_context ctx{};
        ps3_hle_call(nid, &ctx);
        return 20;
    }
    if (argc == 3 && !std::strcmp(argv[2], "missing_export")) {
        auto owned = *module;
        owned.library = "cellSpurs";
        if (!ps3_native_lle_load(&owned)) return 9;
        ppu_context ctx{};
        ps3_hle_call(ps3_compute_nid("cellSpursAttributeSetNamePrefix"), &ctx);
        return 10;
    }
    if (argc == 3 && !std::strcmp(argv[2], "overlap")) {
        if (!ppu_register_image_region(module->base, module->size)) return 3;
        vm_write32(module->base, 0xCAFEBABE);
        return ps3_native_lle_load(module) || vm_read32(module->base) != 0xCAFEBABE ||
            ps3_native_lle_owns(0xD00DFEED) ? 4 : 0;
    }
    auto invalid = *module;
    NativeLleExport invalid_export{0xD00DFEED, module->base + module->size - 4};
    invalid.exports = &invalid_export;
    invalid.export_count = 1;
    if (ps3_native_lle_load(&invalid) || ps3_native_lle_owns(0xD00DFEED)) return 5;
    if (!ps3_native_lle_load(module) || !ps3_native_lle_owns(0xD00DFEED) || ps3_native_lle_owns(0xDEADBEEF) ||
        !ps3_native_lle_library("ownSynthetic") || ps3_native_lle_library("cellSpurs")) return 6;
    if (!ps3_native_lle_named(module->name) || ps3_native_lle_named("own-absent-module") || ps3_native_lle_named(nullptr)) return 12;
    static const uint8_t extra_image[64] = {9,0,0,32,9,0,128,0,9,0,0,36,9,0,128,0};
    const bool fs_test = argc == 3 && !std::strcmp(argv[2], "fs_bridge");
    const bool libraries_test = argc == 3 && !std::strcmp(argv[2], "libraries");
    const u32 extra_nid = fs_test ? ps3_compute_nid("cellFsRead") : 0xD00DFAED;
    const NativeLleFunction extra_functions[] = {{0x09000020, fs_test ? fs_bridge : extra_export}, {0x09000024, libraries_test ? shared_start : broken_start}};
    const NativeLleExport extra_exports[] = {{extra_nid, 0x09000000}};
    const char* const extra_libraries[] = {"ownExtraAlias"};
    const NativeLleModule extra{"ownExtra", "ownExtra", 0x09000000, 64, extra_image,
                              extra_functions, 2, extra_exports, 1,
                              libraries_test || (argc == 3 && !std::strcmp(argv[2], "bad_start_abi")) ? 0x09000008u : 0, extra_libraries, 1};
    auto invalid_extra = extra;
    invalid_extra.additional_libraries = nullptr;
    if (ps3_native_lle_load(&invalid_extra)) return 23;
    const char* const duplicate_library[] = {"ownExtra"};
    invalid_extra.additional_libraries = duplicate_library;
    if (ps3_native_lle_load(&invalid_extra)) return 24;
    auto collision = extra;
    const NativeLleExport duplicate[] = {{0xD00DFEED, 0x09000000}};
    collision.exports = duplicate;
    if (ps3_native_lle_load(&collision)) return 15;
    collision = extra; collision.library = "ownSynthetic";
    if (ps3_native_lle_load(&collision) || !ps3_native_lle_load(&extra) ||
        !ps3_native_lle_owns(extra_nid) || !ps3_native_lle_library("ownExtra")) return 16;
    // Same hint bucket, distinct modules. A miss must not resolve a colliding NID.
    if (ps3_native_lle_owns(0xDEADBEED) || !ps3_native_lle_owns(0xD00DFEED) ||
        !ps3_native_lle_owns(extra_nid) || !ps3_native_lle_library("ownExtraAlias")) return 25;
    collision = extra; collision.name = "ownAliasCollision"; collision.library = "ownExtraAlias";
    const uint8_t other_image[64] = {9,0x20,0,32,9,0x20,0x80,0};
    const NativeLleFunction other_function[] = {{0x09200020, extra_export}};
    const NativeLleExport other_export[] = {{0xD00DFA01, 0x09200000}};
    collision.base = 0x09200000; collision.image = other_image;
    collision.functions = other_function; collision.function_count = 1;
    collision.exports = other_export; collision.export_count = 1; collision.start_opd = 0;
    collision.additional_libraries = nullptr; collision.additional_library_count = 0;
    if (ps3_native_lle_load(&collision)) return 26;
    collision.library = "ownDifferent"; collision.additional_libraries = extra_libraries; collision.additional_library_count = 1;
    if (ps3_native_lle_load(&collision)) return 27;
    vm_write64(module->base + 0x180, 2);
    if (!ps3_native_lle_load(module) || vm_read64(module->base + 0x180) != 2) return 7;
    vm_write64(module->base + 0x180, 1);
    if (argc == 3 && !std::strcmp(argv[2], "changed_export")) vm_write32(module->exports[0].opd, module->base + 0x84);
    ppu_context ctx{};
    if (vm_commit(0xD0000000, 0x100000)) return 76;
    g_ppu_main_stack_addr = 0xD0000000; g_ppu_main_stack_size = 0x100000;
    ctx.thread_id = 17; ctx.gpr[1] = 0xD00FFE00; ctx.gpr[2] = 0x12345678;
    ctx.gpr[13] = 0x87654321; ctx.lr = 0x10000;
    vm_write64(ctx.gpr[1] + 0x70, 41);
    g_active_ctx = &ctx;
    if (libraries_test) {
        if (!ps3_native_lle_defer_start("ownExtraAlias")) return 28;
        ps3_native_lle_start_all(&ctx);
        if (vm_read32(0x09000030) || !ps3_native_lle_start("ownExtraAlias", &ctx) ||
            vm_read32(0x09000030) != 1 || !ps3_native_lle_start("ownExtra", &ctx) ||
            vm_read32(0x09000030) != 1 || ps3_native_lle_defer_start("ownExtra")) return 29;
    }
    if (fs_test) {
        lv2_init_syscalls();
        ctx.gpr[3] = UINT32_MAX;
        ps3_hle_call(extra_nid, &ctx);
        return fs_bridge_calls != 1 || (u32)ctx.gpr[3] != 0x8001002Au;
    }
    if (argc == 3 && !std::strcmp(argv[2], "bad_start_abi")) { ps3_native_lle_start("ownExtra", &ctx); return 18; }
    if (argc == 3 && !std::strcmp(argv[2], "changed_start")) vm_write32(module->start_opd, module->base + 0x80);
    ctx.gpr[3] = 41; ps3_hle_call(0xD00DFAED, &ctx);
    if (ctx.gpr[3] != 42 || ctx.gpr[2] != 0x12345678 || g_active_ctx != &ctx) return 17;
    if (argc == 3 && !std::strcmp(argv[2], "not_started")) { ps3_hle_call(0xD00DFEED, &ctx); return 14; }
    if (argc == 3 && !std::strcmp(argv[2], "deferred")) {
        if (!ps3_native_lle_defer_start("ownSynthetic") || ps3_native_lle_defer_start("absent")) return 20;
        ps3_native_lle_start_all(&ctx);
        if (vm_read32(module->base + 0x18C)) return 21;
    }
    if (!ps3_native_lle_start("ownSynthetic", &ctx) || vm_read32(module->base + 0x18C) != 1 ||
        !ps3_native_lle_start("ownSynthetic", &ctx) || vm_read32(module->base + 0x18C) != 1 ||
        ps3_native_lle_start("absent", &ctx)) return 13;
    if (ps3_native_lle_defer_start("ownSynthetic")) return 22;
    ps3_hle_call(0xD00DFEED, &ctx);
    if (ctx.gpr[3] != 42 || ctx.gpr[1] != 0xD00FFE00 || ctx.gpr[2] != 0x12345678 ||
        ctx.gpr[13] != 0x87654321 || ctx.thread_id != 17 || ctx.lr != 0x10000 || g_active_ctx != &ctx) return 8;
    std::puts("Verified original-PRX binding with own PPC AOT, shared stack, TOC, TLS and export ownership");
    vm_shutdown();
    return 0;
}
