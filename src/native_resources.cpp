#include "native_resources.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include "../external/ps3recomp/runtime/syscalls/sys_memory.h"
#include "ps3emu/error_codes.h"
#include <array>
#include <cstdio>
#include <mutex>

extern "C" [[noreturn]] void ps3_native_stop();
extern "C" int ps3_native_guest_range_backed(uint32_t,uint32_t);
extern "C" uint32_t vm_read32(uint64_t);
extern "C" void ppu_register_function(uint64_t,void(*)(ppu_context*));
extern "C" uint32_t ps3_native_config_resources_publish(uint32_t);
extern "C" void ps3_native_config_resources_remove(uint32_t);
namespace {
std::mutex mutex;
uint64_t provider=UINT64_MAX;
uint32_t scratch_address,service,container;
uint32_t revocation_opd,revocation_code,revocation_toc;
bool held;
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] Sysutil resources: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
void owner() {
    if(provider==UINT64_MAX || provider!=guest_process_current()) blocked("callback process mismatch");
}
void acquire(ppu_context* ctx) {
    std::lock_guard lock(mutex);owner();
    // VSH 4.93 0x16EC78 -> 0x16E7DC; sys_audio 0x23AD4 requests
    // resource mask 2, flags 8, no allocation payload, with a revoke callback.
    if(ctx->gpr[3]!=2 || ctx->gpr[4]!=8 || ctx->gpr[5] || ctx->gpr[6]>UINT32_MAX)
        blocked("reservation mask, flags or payload needs audit");
    const auto opd=uint32_t(ctx->gpr[6]);
    if(!opd || (opd&3) || !ps3_native_guest_range_backed(opd,8)) blocked("invalid revoke descriptor");
    const auto code=vm_read32(opd),toc=vm_read32(opd+4);
    if((code&3) || !ps3_native_guest_range_backed(code,4) ||
       !guest_process_lookup_function(code) || !ps3_native_guest_range_backed(toc,1))
        blocked("revoke target is not prepared in its owning process");
    if(held) blocked("overlapping reservations require the original arbitration protocol");
    ppu_context allocation{};
    allocation.gpr[3]=scratch_address;
    // VSH 4.93 0x602648: foreground/background roles 3/4 both
    // select 0x60265C, which creates an actual 3 MiB LV2 container.
    allocation.gpr[4]=3u*1024u*1024u;
    const auto result=int32_t(sys_memory_container_create(&allocation));
    if(result) {
        std::fprintf(stderr,"[resources] LV2 reservation failed rc=0x%08X\n",uint32_t(result));
        blocked("reservation failure needs the verified Sysutil error mapping");
    }
    container=vm_read32(scratch_address);
    if(!container || container==UINT32_MAX) blocked("LV2 returned an invalid container identity");
    revocation_opd=opd;revocation_code=code;revocation_toc=toc;held=true;
    // This callback revokes a reservation; it is not a grant notification.
    ctx->gpr[3]=0;
    std::fprintf(stderr,"[resources] background reservation committed process=%llu container=0x%08X bytes=3145728\n",
        (unsigned long long)provider,container);
}
void query_container(ppu_context* ctx) {
    std::lock_guard lock(mutex);owner();
    if(ctx->gpr[3]!=4) blocked("memory-container role needs audit");
    if(!held) blocked("memory-container query has no active reservation");
    // 0x6024A4 reads the role's current ID; no host allocation is hidden here.
    ctx->gpr[3]=container;
}
void check_released(ppu_context* ctx) {
    std::lock_guard lock(mutex);owner();
    if(ctx->gpr[3]!=2 || !held) blocked("resource barrier has no audited reservation");
    // VSH 4.93 0x16E318 waits for outstanding revocations, then 0x6024BC
    // asserts total == available. It does not destroy the container.
    // Overlapping/preempted leases are rejected before publication above.
    ppu_context query{};query.gpr[3]=scratch_address;query.gpr[4]=container;
    if(sys_memory_container_get_size(&query) ||
       vm_read32(scratch_address)!=vm_read32(scratch_address+4))
        blocked("resource barrier still has live LV2 allocations");
    ctx->gpr[3]=0;
}
void unsupported(ppu_context*) { blocked("release, cancellation or preemption path needs its audited state transition"); }
constexpr std::array<void(*)(ppu_context*),7> callbacks={acquire,unsupported,check_released,unsupported,query_container,unsupported,unsupported};
}
void ps3_native_sysutil_resources_install(uint32_t table,uint32_t scratch) {
    std::lock_guard lock(mutex);
    if(!guest_process_current() || provider!=UINT64_MAX || (table&7) || (scratch&7) ||
       !ps3_native_guest_range_backed(table,7*8) || !ps3_native_guest_range_backed(scratch,16) ||
       (uint64_t(table)<uint64_t(scratch)+16 && uint64_t(scratch)<uint64_t(table)+56))
        blocked("invalid or duplicate native callback installation");
    for(unsigned i=0;i<callbacks.size();++i) {
        const auto opd=table+i*8,code=vm_read32(opd),toc=vm_read32(opd+4);
        if((code&3) || !ps3_native_guest_range_backed(code,4) || vm_read32(code)!=0x4E800020u ||
           !ps3_native_guest_range_backed(toc,1) || guest_process_lookup_function(code))
            blocked("invalid native callback code or table");
        for(unsigned j=0;j<i;++j) if(vm_read32(table+j*8)==code) blocked("aliased native callback entries");
    }
    for(unsigned i=0;i<callbacks.size();++i) ppu_register_function(vm_read32(table+i*8),callbacks[i]);
    provider=guest_process_current();scratch_address=scratch;
    service=ps3_native_config_resources_publish(table);
    if(!service) blocked("cannot publish the process-local callback service");
}
int32_t ps3_native_sysutil_resources_retire() {
    std::lock_guard lock(mutex);owner();
    if(container) {
        if(vm_read32(revocation_opd)!=revocation_code || vm_read32(revocation_opd+4)!=revocation_toc)
            blocked("live revoke descriptor changed");
        ppu_context release{};release.gpr[3]=container;
        const auto result=int32_t(sys_memory_container_destroy(&release));
        if(result) return result;
    }
    ps3_native_config_resources_remove(service);
    held=false;container=service=0;
    // Retired callback addresses stay fail-closed; their process cannot install again.
    provider=UINT64_MAX;
    return 0;
}
