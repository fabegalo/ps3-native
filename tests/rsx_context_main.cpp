#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "rsx_context.h"
#include "rsx_commands.h"
#include "vm.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

extern "C" {
uint8_t* vm_base=nullptr;
uint32_t process_inline_read32(uint32_t);
void process_inline_write32(uint32_t,uint32_t);
}
static std::atomic<unsigned> failures{},remaining{2},wake_count{};
static guest_process_id a,b,backend_owner;
static unsigned submissions,switches,activations;
static const char* mode;
static std::thread::id host;
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"admission check failed line=%d: %s\n",__LINE__,#x);++failures; } } while(0)
static uint32_t marker(guest_process_id process) { return !process?0x11223344:process==a?0xAABB1234:0xBBCC5678; }
static void wake() { ++wake_count; }
static void activate() {
    CHECK(std::this_thread::get_id()==host && guest_process_current()==backend_owner);
    ++activations;std::fputs("unit-activate\n",stderr);
}
static int submit(void*) {
    CHECK(std::this_thread::get_id()==host && guest_process_current()==backend_owner &&
        process_inline_read32(0x30000)==marker(backend_owner));
    ++submissions;std::fputs("unit-submit\n",stderr);
    return std::strcmp(mode,"submit_failure")!=0;
}
static int select(void*,u64 owner) {
    CHECK(std::this_thread::get_id()==host && guest_process_current()==owner &&
        process_inline_read32(0x30000)==marker(owner));
    ++switches;std::fputs("unit-switch\n",stderr);backend_owner=owner;
    return std::strcmp(mode,"switch_failure")!=0;
}
static void client(guest_process_id process) {
    CHECK(guest_process_bind(process));guest_process_execution_enter();
    for(unsigned i=0;i<20;++i) {
        rsx_context_lock_gpu();
        CHECK(guest_process_current()==process && backend_owner==process &&
            process_inline_read32(0x30000)==marker(process) && !guest_process_bind(0));
        rsx_context_unlock_gpu();
        std::this_thread::yield();
    }
    guest_process_execution_leave();CHECK(guest_process_bind(0));--remaining;
}
int main(int argc,char** argv) {
    mode=argc==2?argv[1]:"okay";host=std::this_thread::get_id();
    if(vm_init()) return 1;
    process_inline_write32(0x30000,marker(0));a=guest_process_create();b=guest_process_create();
    for(auto process:{a,b}) {
        if(!process || !guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000)) return 2;
        process_inline_write32(0x30000,marker(process));
    }
    CHECK(guest_process_bind(0));
    rsx_backend backend{};backend.submit=submit;
    if(std::strcmp(mode,"missing_callback")) backend.switch_context=select;
    rsx_set_backend(&backend);rsx_context_register_host(wake,activate);
    std::atomic<bool> held{},release{};
    std::thread holder([&] {
        rsx_context_lock();held=true;
        while(!release) std::this_thread::yield();
        rsx_context_unlock();
    });
    while(!held) std::this_thread::yield();
    const bool acquired=rsx_context_try_lock();CHECK(!acquired);
    if(acquired) rsx_context_unlock();
    release=true;holder.join();
    CHECK(rsx_context_try_lock());rsx_context_unlock();
    std::thread first(client,a),second(client,b);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    bool pinned=false;
    while(remaining && std::chrono::steady_clock::now()<deadline) {
        rsx_context_lock();
        if(!rsx_context_service_locked()) {
            const auto prior=switches;
            CHECK(!rsx_context_select_locked(0) && switches==prior);pinned=true;
        }
        CHECK(guest_process_bind(0));rsx_context_unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if(remaining) { std::fprintf(stderr,"admission clients timed out\n");std::fflush(stderr);std::_Exit(3); }
    first.join();second.join();
    rsx_context_lock();CHECK(rsx_context_select_locked(0));rsx_context_unlock();
    CHECK(pinned && wake_count>=40 && submissions>=3 && submissions==switches && switches==activations &&
        guest_process_current()==0 && backend_owner==0 && process_inline_read32(0x30000)==marker(0));
    CHECK(guest_process_destroy(a) && guest_process_destroy(b));
    rsx_set_backend(nullptr);vm_shutdown();
    return failures?1:0;
}
