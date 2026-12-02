/* Own controller samples exercise the real HID and Config implementations. */
#include "../src/native_input.cpp"
#include "../src/native_config.cpp"
#include <cassert>
#include <deque>

namespace {
uint8_t memory[3][0x10000]{};
uint8_t written[0x10000]{};
guest_process_id current_process=1;
int retained[3]{};
CellPadHostState samples[4]{};
uint64_t sample_generations[4]{};
int identity_result=1,route_result=1,rumble_result=1;
unsigned rumble_count=0;
uint8_t rumble_small=0,rumble_large=0;
bool mutate_during_rumble=false;
struct Queued { uint64_t source,data1,data2,data3; };
std::deque<Queued> queued;
uint32_t read32(uint32_t address) {
    const auto* b=memory[current_process]+address;
    return (uint32_t(b[0])<<24)|(uint32_t(b[1])<<16)|(uint32_t(b[2])<<8)|b[3];
}
uint64_t read64(uint32_t address) { return (uint64_t(read32(address))<<32)|read32(address+4); }
void require(bool value,int line) { if (!value) { std::fprintf(stderr,"HID fixture failed at line %d\n",line);std::exit(1); } }
}
#define CHECK(value) require(bool(value),__LINE__)
extern "C" {
uint8_t* vm_base=memory[0];
[[noreturn]] void ps3_native_stop(void) { std::fflush(stderr);std::_Exit(86); }
int ps3_native_guest_range_backed(uint32_t address,uint32_t size) { return address>=0x100 && address<=0x10000 && size<=0x10000-address; }
void ppu_write_coherent(uint32_t address,const void* data,uint32_t size) {
    assert(ps3_native_guest_range_backed(address,size));std::memcpy(memory[current_process]+address,data,size);
    std::memset(written+address,1,size);
}
guest_process_id guest_process_current(void) { return current_process; }
uint8_t* guest_process_base(void) { return memory[current_process]; }
int guest_process_retain(guest_process_id process) { if (process>=3) return 0;++retained[process];return 1; }
int guest_process_release(guest_process_id process) { assert(process<3 && retained[process]);--retained[process];return 1; }
int cellPadHostSnapshot(u32 port,CellPadHostState* state,u64* generation) {
    if (port>=4 || !state || !generation) return 0;*state=samples[port];*generation=sample_generations[port];return 1;
}
int cellPadHostIdentity(u32 port,u16* vendor,u16* product) {
    if (!samples[port].connected) return 0;
    if (identity_result==1) { *vendor=0x1234;*product=0x5678; }return identity_result;
}
int cellPadHostRumble(u32 port,u8 small,u8 large) {
    if (!samples[port].connected) return 0;
    if (rumble_result==1) {
        ++rumble_count;rumble_small=small;rumble_large=large;
        if (mutate_during_rumble) std::memset(memory[current_process]+0x400,0xEE,8);
    }
    return rumble_result;
}
uint64_t sys_event_queue_generation(uint32_t queue) { return queue==3 ? 77:0; }
uint64_t sys_event_queue_owned_generation(uint32_t queue) { return queue==3 && current_process==1 ? 77:0; }
int32_t sys_event_queue_push_generation(uint32_t queue,uint64_t generation,uint64_t source,uint64_t a,uint64_t b,uint64_t c) {
    if (queue!=3 || generation!=77) return int32_t(CELL_ESRCH);
    if (queued.size()>=32) return int32_t(CELL_EBUSY);
    queued.push_back({source,a,b,c});return CELL_OK;
}
}
int ps3_native_pad_usb_route(uint16_t vendor,uint16_t product,uint8_t route[8]) {
    assert(vendor==0x1234 && product==0x5678);
    const uint8_t own_route[]={1,2,3,0,0,0,0,0};if (route_result==1) std::memcpy(route,own_route,8);return route_result;
}
int main(int argc,char** argv) {
    samples[0].connected=1;samples[0].capabilities=CELL_PAD_CAPABILITY_PS3_CONFORMITY|
        CELL_PAD_CAPABILITY_HP_ANALOG_STICK|CELL_PAD_CAPABILITY_ACTUATOR;
    samples[0].buttons=CELL_PAD_CTRL_START|CELL_PAD_CTRL_CROSS;
    samples[0].analog_lx=0x11;samples[0].analog_ly=0x22;samples[0].analog_rx=0x33;samples[0].analog_ry=0x44;
    sample_generations[0]=1;
    if (argc==2 && !std::strcmp(argv[1],"identity_unavailable")) identity_result=-1;
    if (argc==2 && !std::strcmp(argv[1],"route_ambiguous")) route_result=-1;
    // Query-before-listen initializes the same catalog used by later callbacks.
    memory[1][0x100]=1;
    CHECK(ps3_native_input_query(14,0x100,1)==1);
    CHECK(ps3_native_config_open(3,0x104)==CELL_OK);const auto config=read32(0x104);
    CHECK(ps3_native_config_listen(config,UINT64_C(0x8000000000000001),1,0,0,1,0x108)==CELL_OK);
    CHECK(queued.size()==1);auto event=queued.front();queued.pop_front();
    CHECK(event.source==1 && event.data1==config && event.data2>>32==1 && event.data3==40);
    CHECK(ps3_native_config_get_event(config,uint32_t(event.data2),0x800,40)==CELL_OK);
    CHECK(read32(0x800)==read32(0x108) && read32(0x804)==1 && read64(0x808)==UINT64_C(0x8000000000000001));
    CHECK(read64(0x810)==0 && read64(0x818)==1 && read32(0x820)==0);
    CHECK(ps3_native_hid_open(1,0,UINT64_MAX)==int32_t(CELL_EFAULT));
    CHECK(ps3_native_hid_open(1,6,0x110)==int32_t(CELL_EINVAL));
    CHECK(ps3_native_hid_open(1,0,0x110)==CELL_OK);const auto first=read32(0x110);
    CHECK(ps3_native_hid_open(1,0,0x114)==CELL_OK);const auto second=read32(0x114);
    CHECK(first==0x100 && second==0x101 && retained[1]==3);
    current_process=2;
    CHECK(ps3_native_hid_close(first)==int32_t(CELL_ENOSYS));
    CHECK(ps3_native_hid_read(first,2,0x600,16)==int32_t(CELL_ENOSYS));
    current_process=1;
    std::memset(memory[1]+0x200,0xA5,24);std::memset(memory[1]+0x200+17,0,4);
    CHECK(ps3_native_hid_control(first,2,0x200,20)==int32_t(CELL_EINVAL));
    CHECK(ps3_native_hid_control(first,2,0x200,21)==CELL_OK);
    CHECK(read32(0x200)==0x12345678 && memory[1][0x204]==1);
    const uint8_t route[]={1,2,3,0,0,0,0,0};CHECK(!std::memcmp(memory[1]+0x205,route,8));
    CHECK(read32(0x20D)==0xA5A5A5A5 && read32(0x211)==0x1C00 && memory[1][0x215]==0xA5);
    std::memset(memory[1]+0x300,0xA5,64);
    std::memset(written,0,sizeof written);
    CHECK(ps3_native_hid_control(first,0x68,0x300,64)==CELL_OK && memory[1][0x301]==0);
    for (unsigned i=0;i<64;++i) {
        CHECK(written[0x300+i]);if (i!=1) CHECK(memory[1][0x300+i]==0xA5);
    }
    CHECK(!written[0x2FF] && !written[0x340]);
    if (argc==2 && !std::strcmp(argv[1],"unknown_packet")) { ps3_native_hid_read(first,0x82,0x600,128);return 2; }
    std::memset(memory[1]+0x400,0,8);memory[1][0x400]=1;memory[1][0x401]=200;
    if (argc==2 && !std::strcmp(argv[1],"rumble_error")) rumble_result=-1;
    mutate_during_rumble=true;std::memset(written,0,sizeof written);
    CHECK(ps3_native_hid_control(first,0xB,0x400,8)==CELL_OK && rumble_count==1 && rumble_small==1 && rumble_large==200);
    CHECK(memory[1][0x400]==1 && memory[1][0x401]==200);
    for (unsigned i=0;i<8;++i) { CHECK(written[0x400+i]);if(i>1) CHECK(memory[1][0x400+i]==0); }
    CHECK(!written[0x3FF] && !written[0x408]);
    std::memset(memory[1]+0x5FF,0xA5,19);
    CHECK(ps3_native_hid_read(first,2,0x600,128)==16);
    const uint8_t report[]={0,0,0,0x74,0,8,0,0x40,0,0x33,0,0x44,0,0x11,0,0x22};
    CHECK(!std::memcmp(memory[1]+0x600,report,16) && memory[1][0x5FF]==0xA5 && memory[1][0x610]==0xA5);
    CHECK(ps3_native_hid_read(first,2,0x600,128)==0);
    CHECK(ps3_native_hid_read(second,2,0x600,5)==0); // Ordinary freshness is physical-device-wide.
    samples[0].buttons=0;++sample_generations[0];
    CHECK(ps3_native_hid_read(first,2,UINT64_MAX,128)==int32_t(CELL_EFAULT));
    CHECK(ps3_native_hid_read(first,2,0x600,128)==0); // Copy faults still consume the physical read.
    CHECK(ps3_native_hid_read(second,2,0x600,128)==0);
    samples[0].buttons=CELL_PAD_CTRL_CIRCLE;++sample_generations[0];
    CHECK(ps3_native_hid_read(second,2,0x600,5)==5);
    CHECK(ps3_native_hid_read(first,2,0x600,128)==0);
    samples[0].buttons=CELL_PAD_CTRL_CROSS;++sample_generations[0];
    CHECK(ps3_native_hid_control(first,1,0,0)==CELL_OK && ps3_native_hid_read(second,2,0x600,128)==0);
    samples[0].buttons=CELL_PAD_CTRL_START;++sample_generations[0];
    std::memset(memory[1]+0x500,0x5A,32);std::memset(written,0,sizeof written);
    CHECK(ps3_native_hid_control(first,1,0x500,32)==CELL_OK && ps3_native_hid_read(second,2,0x600,128)==0);
    for (unsigned i=0;i<32;++i) CHECK(written[0x500+i] && memory[1][0x500+i]==0x5A);
    CHECK(!written[0x4FF] && !written[0x520]);
    samples[0].buttons=0;++sample_generations[0];
    CHECK(ps3_native_hid_read(second,2,0x600,128)==16 && read32(0x604)==0);
    CHECK(queued.empty());
    samples[0].connected=0;++sample_generations[0];ps3_native_input_poll();
    CHECK(queued.size()==1);event=queued.front();queued.pop_front();
    CHECK(event.data2>>32==0 && event.data3==24);
    CHECK(ps3_native_config_get_event(config,uint32_t(event.data2),0x800,24)==CELL_OK && read32(0x804)==0);
    CHECK(ps3_native_input_query(14,0x100,1)==0);
    CHECK(ps3_native_hid_close(first)==CELL_OK && ps3_native_hid_close(first)==int32_t(CELL_ENOSYS));
    CHECK(ps3_native_hid_close(second)==CELL_OK && ps3_native_config_close(config)==CELL_OK && retained[1]==0);
    std::puts("HID: measured-source callbacks, descriptor endian/padding, process handles, live buttons, freshness, copy faults and removal verified with own samples");
    return 0;
}
