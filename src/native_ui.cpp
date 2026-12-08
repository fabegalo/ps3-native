#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_ui.h"
#include "native_service.h"
#include "native_scheduler.h"
#include "guest_process.h"
#include <atomic>
#include <cstdio>
#include <mutex>

extern "C" [[noreturn]] void ps3_native_stop();
namespace {
std::mutex request_mutex;
std::atomic<unsigned> stage{0};
uint32_t position=0,mode=0;
guest_process_id owner=0;
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] original UI service: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
const NativeUiPresentation& presentation() {
    const auto* definition=ps3_native_ui_service_definition();
    if(!definition || !definition->presentation)blocked("view preparation is unavailable");
    return *definition->presentation;
}
void call(ppu_context* c,NativeUiOperation operation,uint32_t a=0,uint32_t b=0,uint32_t d=0,uint32_t e=0) {
    c->gpr[3]=a;c->gpr[4]=b;c->gpr[5]=d;c->gpr[6]=e;
    ps3_native_call_opd(c,presentation().operations[operation]);
}
}
extern "C" int ps3_native_ui_show_save(uint32_t requested_position,uint32_t requested_mode) {
    {
        std::lock_guard lock(request_mutex);
        const auto current=stage.load(std::memory_order_acquire);
        if(!current || current==5) {position=requested_position;mode=requested_mode;stage.store(current==5?6:1,std::memory_order_release);}
        else if(position!=requested_position || mode!=requested_mode)blocked("another indicator request is active");
    }
    if(!ps3_native_service_request_ui())blocked("shared original system service is unavailable");
    return stage.load(std::memory_order_acquire)==3;
}
extern "C" int ps3_native_ui_hide_save() {
    unsigned shown=3;stage.compare_exchange_strong(shown,4,std::memory_order_acq_rel);
    const auto state=stage.load(std::memory_order_acquire);
    if(state!=4 && state!=5)blocked("hide requires an accepted original indicator");
    return state==5;
}
extern "C" void ps3_native_ui_view_loaded(ppu_context* c) {
    if(!c || guest_process_current()!=owner || stage.load(std::memory_order_acquire)!=2)
        blocked("unexpected original view completion");
    const auto& p=presentation();const auto request=p.workspace,parameters=request+0x200;
    call(c,UI_VIEW_FIND,p.strings[0]);const auto view=uint32_t(c->gpr[3]);
    if(!view)blocked("original indicator view did not load");
    call(c,UI_VIEW_INTERFACE,view,1);const auto interface=uint32_t(c->gpr[3]);
    if(!guest_process_range_backed(interface,12))blocked("original indicator interface is unavailable");
    for(unsigned offset=0;offset<40;offset+=4)vm_write32(parameters+offset,0);
    vm_write32(parameters,vm_read32(request));
    vm_write32(parameters+8,request+0x60);vm_write32(parameters+12,request+0x5C);
    c->gpr[3]=vm_read32(request+4);c->gpr[4]=parameters;
    c->gpr[5]=p.completion_callback;c->gpr[6]=0;
    ps3_native_call_opd(c,vm_read32(interface+4));
    if(uint32_t(c->gpr[3]))blocked("original indicator rejected the show request");
    std::fputs("[native-ui] original indicator Show accepted; original frame loop active\n",stderr);
    stage.store(3,std::memory_order_release);
}
extern "C" void ps3_native_ui_run(ppu_context* c) {
    ps3_native_service_ui_begin(c);owner=guest_process_current();
    const auto& p=presentation();const auto request=p.workspace,parameters=request+0x100;
    if(!owner || !guest_process_range_backed(request,0x300) || stage.load(std::memory_order_acquire)!=1)
        blocked("invalid original presentation workspace");
    call(c,UI_REQUEST_CTOR,request);
    vm_write32(request,position);vm_write32(request+4,mode);
    call(c,UI_LOAD_CTOR,parameters);
    const uint32_t offsets[]={0,0x1C,0x48,0x98};
    for(unsigned i=0;i<4;++i)call(c,UI_STRING_ASSIGN,parameters+offsets[i],p.strings[i]);
    vm_write32(parameters+0xB4,1);vm_write32(parameters+0xB8,1);
    vm_write32(parameters+0x7C,3072);vm_write32(parameters+0x84,1);vm_write32(parameters+0xBC,0x44);
    stage.store(2,std::memory_order_release);
    call(c,UI_VIEW_LOAD,parameters,p.loaded_callback,0);
    call(c,UI_LOAD_DTOR,parameters);
    std::fputs("[native-ui] original indicator view requested with original SPRX/RCO\n",stderr);
    while(!ps3_native_service_stopping()) {
        if(stage.load(std::memory_order_acquire)==4) {
            call(c,UI_VIEW_FIND,p.strings[0]);const auto view=uint32_t(c->gpr[3]);
            if(!view)blocked("original indicator disappeared before hide");
            call(c,UI_VIEW_INTERFACE,view,1);const auto interface=uint32_t(c->gpr[3]);
            if(!guest_process_range_backed(interface,12))blocked("original hide interface is unavailable");
            c->gpr[3]=interface;ps3_native_call_opd(c,vm_read32(interface+8));
            if(uint32_t(c->gpr[3]))blocked("original indicator rejected the hide request");
            stage.store(5,std::memory_order_release);
        } else if(stage.load(std::memory_order_acquire)==6) {
            call(c,UI_REQUEST_DTOR,request);call(c,UI_REQUEST_CTOR,request);
            vm_write32(request,position);vm_write32(request+4,mode);
            stage.store(2,std::memory_order_release);ps3_native_ui_view_loaded(c);
        }
        call(c,UI_FRAME);
        ppu_scheduler_checkpoint(c->thread_id);
    }
    // shortcut: PAF stays resident until session exit; use original shutdown for a future system handoff.
    call(c,UI_REQUEST_DTOR,request);
}
