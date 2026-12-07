#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#define PPU_CONTEXT_H
#include "sys_event.h"
#include "sys_ppu_thread.h"
#include "guest_process.h"
#include "vm.h"
#include "ps3emu/error_codes.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <initializer_list>
#include <thread>
extern "C" void lv2_init_syscalls();
extern "C" uint32_t sys_event_flag_waiter_count_host(uint32_t);

namespace {
constexpr uint32_t out=0x31080, attr=0x31100;
uint32_t call(uint32_t n,uint64_t id,uint64_t bits=0,uint64_t mode=0,uint64_t result=out,
              uint64_t timeout=0,uint64_t thread=0) {
    ppu_context c{};c.thread_id=thread;c.gpr[11]=n;c.gpr[3]=id;c.gpr[4]=bits;
    c.gpr[5]=mode;c.gpr[6]=result;c.gpr[7]=timeout;c.gpr[29]=0x31500;
    lv2_syscall(&c);return (uint32_t)c.gpr[3];
}
uint32_t create(uint32_t protocol=1,uint32_t type=0x20000,uint64_t initial=0) {
    vm_write32(attr,protocol);vm_write32(attr+4,0x200);vm_write32(attr+20,type);
    if(call(82,0x31000,attr,initial)) return 0;
    return vm_read32(0x31000);
}
template<class Predicate> bool until(Predicate predicate) {
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    do { if(predicate()) return true;std::this_thread::yield(); } while(std::chrono::steady_clock::now()<end);
    return false;
}
bool queued(uint32_t id,uint32_t count) {
    return until([&]{return sys_event_flag_waiter_count_host(id)==count;});
}
}

int test_event_flag_wait(bool processes) {
    if(vm_init() || vm_commit(0x30000,0x10000)) return 1;
    g_ppu_main_stack_addr=0x30000;g_ppu_main_stack_size=0x10000;lv2_init_syscalls();
    if(processes) {
        const auto a=guest_process_create(),b=guest_process_create();
        if(!a || !b) return 2;
        for(auto process:{a,b}) {
            if(!guest_process_bind(process) || !guest_process_map_private(0x30000,0x10000)) return 3;
            vm_write32(attr,1);vm_write32(attr+4,0x100);vm_write32(attr+20,0x20000);
            vm_write64(attr+8,0x80004F776E576169ull);vm_write32(attr+16,1);
        }
        if(!guest_process_bind(a) || call(82,0x31000,attr,0)) return 4;
        const auto owner=vm_read32(0x31000);
        if(!guest_process_bind(b) || call(85,owner,1,2,out,1000)!=(uint32_t)CELL_ESRCH || vm_read64(out)) return 5;
        vm_write32(attr+16,2);
        if(call(82,0x31000,attr,0)) return 6;
        const auto imported=vm_read32(0x31000);
        std::atomic<uint32_t> status{UINT32_MAX};uint64_t result=0;
        std::thread waiter([&]{
            if(!guest_process_bind(b)) { status=1;return; }
            status=call(85,imported,0x8000000000000000ull,2,out,1000000);
            result=vm_read64(out);guest_process_bind(0);
        });
        const bool waiting=queued(imported,1);
        if(!guest_process_bind(a)) { waiter.join();return 7; }
        const auto signalled=call(87,owner,0x8000000000000000ull);
        const auto closed=call(83,owner);
        if(!guest_process_bind(0)) { waiter.join();return 8; }
        const bool retired=guest_process_destroy(a);
        waiter.join();
        if(!waiting || signalled || closed || !retired || status || result!=0x8000000000000000ull) return 9;
        if(!guest_process_bind(b) || call(83,imported) || !guest_process_bind(0) || !guest_process_destroy(b)) return 10;
        vm_shutdown();puts("Event flag wait: named import ownership, original high bit, process-local result and retirement verified");return 0;
    }
    const auto id=create(1,0x20000,0x8000000100000003ull);
    if(!id || call(85,id,2,2) || vm_read64(out)!=0x8000000100000003ull ||
       call(86,id,3,1) || vm_read64(out)!=0x8000000100000003ull) return 11;
    if(call(85,id,1,0x11) || vm_read64(out)!=0x8000000100000003ull ||
       call(86,id,0,1) || vm_read64(out)!=0x8000000100000002ull ||
       call(85,id,2,0x22) || vm_read64(out)!=0x8000000100000002ull ||
       call(86,id,1,2)!=(uint32_t)CELL_EBUSY || vm_read64(out)) return 12;
    for(uint32_t mode:{0u,3u,4u,0x31u,0x32u,0x42u}) {
        vm_write64(out,UINT64_MAX);
        if(call(85,id,1,mode)!=(uint32_t)CELL_EINVAL || vm_read64(out)) return 13;
    }
    vm_write32(0x31500,99);vm_write32(0x31524,7);
    if(call(85,id,0,1) || vm_read64(out) || vm_read32(0x31524)!=7) return 14;
    const auto before=std::chrono::steady_clock::now();
    if(call(85,id,0,2,out,1000)!=(uint32_t)CELL_ETIMEDOUT || vm_read64(out) ||
       std::chrono::steady_clock::now()-before<std::chrono::microseconds(500)) return 15;
    if(call(85,UINT32_MAX,1,2)!=(uint32_t)CELL_ESRCH || vm_read64(out) ||
       call(85,UINT32_MAX,1,2,0x100031080ull)!=(uint32_t)CELL_ESRCH) return 16;
    if(call(87,id,3) || call(85,id,1,0x11,0x40000)!=(uint32_t)CELL_EFAULT ||
       call(86,id,0,1) || vm_read64(out)!=2 || call(85,id,2,2,0x100031080ull)!=(uint32_t)CELL_EFAULT ||
       call(85,id,2,2,0) || call(118,id,0)) return 17;
    std::atomic<uint32_t> status{UINT32_MAX};uint64_t result=0;
    std::thread waiter([&]{status=call(85,id,1,2,out,1000000);result=vm_read64(out);});
    const bool waiting=queued(id,1);const auto busy=call(83,id);
    const auto signalled=call(87,id,0x8000000000000001ull);call(118,id,0);
    waiter.join();
    if(!waiting || busy!=(uint32_t)CELL_EBUSY || signalled || status || result!=0x8000000000000001ull) return 18;
    const auto single=create(1,0x10000);
    std::thread first([&]{status=call(85,single,1,2,out,1000000);});
    const bool single_waiting=queued(single,1);
    const auto forbidden=call(85,single,2,2,0x31090,1000);
    call(87,single,1);first.join();
    if(!single_waiting || forbidden!=(uint32_t)CELL_EPERM || status || call(83,single)) return 19;
    for(bool priority:{false,true}) {
        const auto flag=create(priority?2:1);
        g_ppu_threads[10].state=PPU_THREAD_STATE_RUNNING;g_ppu_threads[10].priority=100;
        g_ppu_threads[11].state=PPU_THREAD_STATE_RUNNING;g_ppu_threads[11].priority=10;
        std::atomic<uint32_t> statuses[2]{{UINT32_MAX},{UINT32_MAX}};
        std::thread threads[2];bool ready=true;
        for(unsigned i=0;i<2;++i) {
            threads[i]=std::thread([&,i]{statuses[i]=call(85,flag,1,0x12,out+i*8,1000000,i+11);});
            ready&=queued(flag,i+1);
        }
        call(87,flag,1);
        const unsigned selected=priority?1:0;
        const bool one=until([&]{return statuses[selected].load()!=UINT32_MAX;});
        const bool other_waiting=sys_event_flag_waiter_count_host(flag)==1 && statuses[1-selected]==UINT32_MAX;
        call(87,flag,1);
        for(auto& thread:threads) thread.join();
        if(!ready || !one || !other_waiting || statuses[0] || statuses[1] || vm_read64(out)!=1 ||
           vm_read64(out+8)!=1 || call(83,flag)) return 20;
        g_ppu_threads[10].state=PPU_THREAD_STATE_FREE;g_ppu_threads[11].state=PPU_THREAD_STATE_FREE;
    }
    if(call(83,id)) return 21;
    vm_shutdown();puts("Event flag wait: real AND/OR, pre-clear snapshots, endian, strict faults, zero-pattern negative, deadlines, single/multiple waiters, busy destruction, FIFO and priority grants verified");return 0;
}
