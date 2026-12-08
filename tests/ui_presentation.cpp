#define PPU_NO_INLINE_LOADS
#include "ppu_recomp.h"
#include "native_ui.h"
#include "guest_process.h"
#include "vm.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
uint8_t* vm_base=nullptr;
void ppu_register_function(uint64_t,void(*)(ppu_context*));
}
#define check(x) do {if(!(x)){fprintf(stderr,"Own UI presentation failed at %u\n",unsigned(__LINE__));abort();}}while(0)
static NativeUiPresentation presentation{};
static unsigned step=0,strings=0,frames=0;
static unsigned constructed=0,destroyed=0,unloads=0,loads=0;
static bool begun=false,failed=false;
extern "C" const NativeUiServiceDefinition* ps3_native_ui_service_definition() {
    static NativeUiServiceDefinition definition{};definition.presentation=&presentation;return &definition;
}
extern "C" int ps3_native_service_request_ui(){return begun?2:1;}
extern "C" void ps3_native_service_ui_begin(ppu_context*){check(step==0);begun=true;}
extern "C" int ps3_native_service_stopping(){return frames==4;}
static void request_ctor(ppu_context* c){check(begun && (step==0 || (step==4 && unloads==1)) && c->gpr[3]==0x910000);if(!step)step=1;++constructed;vm_write32(0x910060,0x12345678);}
static void load_ctor(ppu_context* c){check((step==1 || (step==4 && frames==3)) && c->gpr[3]==0x910100);if(step==1)step=2;++loads;}
static void string_assign(ppu_context* c){const unsigned offsets[]={0,0x1C,0x48,0x98};const auto index=strings%4;check((step==2 || step==4) && strings<8 && c->gpr[3]==0x910100+offsets[index] && c->gpr[4]==presentation.strings[index]);++strings;}
static void load(ppu_context* c){
    check((step==2 || (step==4 && frames==3)) && strings==loads*4 && c->gpr[3]==0x910100 && c->gpr[4]==presentation.loaded_callback && !c->gpr[5]);if(step==2)step=3;
    check(vm_read32(0x9101B4)==1 && vm_read32(0x9101B8)==1 && vm_read32(0x91017C)==3072 && vm_read32(0x910184)==1 && vm_read32(0x9101BC)==0x44);
    check(!ps3_native_ui_show_save(0x21,2));
}
static void load_dtor(ppu_context* c){check((step==3 || step==4) && c->gpr[3]==0x910100);step=4;}
static void find(ppu_context* c){check(step==4 && (frames==1 || frames==4) && c->gpr[3]==presentation.strings[0]);c->gpr[3]=0x910600;}
static void get_interface(ppu_context* c){check(c->gpr[3]==0x910600 && c->gpr[4]==1);c->gpr[3]=0x910610;}
static void show(ppu_context* c){
    check(c->gpr[3]==2 && c->gpr[4]==0x910200 && c->gpr[5]==presentation.completion_callback && !c->gpr[6]);
    check(vm_read32(0x910200)==0x21 && !vm_read32(0x910204) && vm_read32(0x910208)==0x910060 && vm_read32(0x91020C)==0x91005C);
    for(unsigned i=16;i<40;i+=4)check(!vm_read32(0x910200+i));
    c->gpr[3]=failed?0x80023201:0;
}
static void unload(ppu_context* c){check(frames==2 && ++unloads==1 && c->gpr[3]==presentation.strings[0] && c->gpr[4]==presentation.unloaded_callback && !c->gpr[5]);check(!ps3_native_ui_hide_save());}
static void frame(ppu_context* c){
    check(step==4);++frames;
    if(frames==1)ps3_native_call_opd(c,presentation.loaded_callback);
    else if(frames==2)check(ps3_native_ui_show_save(0x21,2) && !ps3_native_ui_hide_save());
    else if(frames==3){check(!ps3_native_ui_hide_save());ps3_native_call_opd(c,presentation.unloaded_callback);check(ps3_native_ui_hide_save() && !ps3_native_ui_show_save(0x21,2));}
    else {check(frames==4);ps3_native_call_opd(c,presentation.loaded_callback);check(ps3_native_ui_show_save(0x21,2));}
}
static void request_dtor(ppu_context* c){check((frames==3 || frames==4) && step==4 && c->gpr[3]==0x910000);++destroyed;if(frames==4)step=5;}
int main(int argc,char** argv){
    failed=argc>1 && !strcmp(argv[1],"rejected");
    check(!vm_init());const auto process=guest_process_create();check(process && guest_process_bind(process));
    check(guest_process_map_private(0x900000,0x10000) && guest_process_map_private(0x910000,0x10000));
    void(*functions[])(ppu_context*)={request_ctor,request_dtor,load_ctor,string_assign,load_dtor,load,find,get_interface,frame,unload,ps3_native_ui_view_loaded,ps3_native_ui_view_unloaded,show};
    for(unsigned i=0;i<13;++i){const auto opd=0x900100+i*8;vm_write32(opd,0x900000+i*4);vm_write32(opd+4,0x900800);ppu_register_function(0x900000+i*4,functions[i]);if(i<UI_OPERATION_COUNT)presentation.operations[i]=opd;}
    presentation.workspace=0x910000;presentation.loaded_callback=0x900150;presentation.unloaded_callback=0x900158;presentation.completion_callback=0x900180;
    for(unsigned i=0;i<4;++i)presentation.strings[i]=0x910700+i*32;
    vm_write32(0x910614,0x900160);
    check(!ps3_native_ui_show_save(0x21,2));ppu_context c{};c.thread_id=1;c.gpr[1]=0x91FF00;
    ps3_native_ui_run(&c);check(step==5 && constructed==2 && destroyed==2 && unloads==1 && loads==2 && ps3_native_ui_show_save(0x21,2));
    puts("Original UI transport: deferred callback, original operation ABI, pending/result gating and frame dispatch verified with own fixtures");
}
