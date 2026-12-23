/* Own controller samples exercise the real HID and Config implementations. */
#undef NDEBUG
#include "../src/native_input.cpp"
#include "../src/native_config.cpp"
#include <cassert>
#include <deque>
#include <fstream>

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
unsigned host_snapshot_count=0;
bool process_privileged=false;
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
uint32_t guest_process_pid(void) { return uint32_t(100+current_process); }
uint8_t* guest_process_base(void) { return memory[current_process]; }
int ppu_process_syscall_allowed(uint32_t number) { assert(number==570);return 1; }
int ppu_process_control_at_least(uint64_t value) { assert(value==UINT64_C(0x4000000000000000));return process_privileged; }
int guest_process_retain(guest_process_id process) { if (process>=3) return 0;++retained[process];return 1; }
int guest_process_release(guest_process_id process) { assert(process<3 && retained[process]);--retained[process];return 1; }
int cellPadHostSnapshot(u32 port,CellPadHostState* state,u64* generation) {
    ++host_snapshot_count;
    if (port>=4 || !state || !generation) return 0;*state=samples[port];*generation=sample_generations[port];return 1;
}
int cellPadHostIdentity(u32 port,u16* vendor,u16* product) {
    if (!samples[port].connected) return 0;
    if (identity_result==1) { *vendor=0x1234;*product=0x5678; }return identity_result;
}
int cellPadHostRumble(u32 port,u8 motor_small,u8 motor_large) {
    if (!samples[port].connected) return 0;
    if (rumble_result==1) {
        ++rumble_count;rumble_small=motor_small;rumble_large=motor_large;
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
    if(argc==3 && !std::strcmp(argv[1],"virtual")) {
#ifdef _WIN32
        // The virtual pad is present without a host controller and holds no USB identity.
        const auto path=std::filesystem::absolute(std::filesystem::path(argv[2]));
        { std::ofstream file(path,std::ios::binary|std::ios::trunc);CHECK(bool(file)); }
        CHECK(!_putenv_s("PS3_NATIVE_INPUT_MODE","virtual"));
        CHECK(!_wputenv_s(L"PS3_NATIVE_INPUT_FILE",path.c_str()));
        CHECK(ps3_native_hid_open(1,0,0x404)==CELL_OK);const auto handle=read32(0x404);
        CHECK(ps3_native_hid_open(1,1,0x408)==int32_t(CELL_EINVAL) && host_snapshot_count>=3);
        CHECK(pads[0].registered && !pads[0].vendor && !pads[0].product && !pads[1].registered);
        CHECK(pads[0].sample.analog_lx==128 && pads[0].sample.analog_ry==128 && !pads[0].sample.buttons);
        { std::ofstream file(path,std::ios::binary|std::ios::trunc);CHECK(bool(file<<"0x0008 500\n")); }
        const auto deadline=InputClock::now()+std::chrono::seconds(5);
        do ps3_native_input_poll(); while(!pads[0].sample.buttons && InputClock::now()<deadline);
        CHECK(pads[0].sample.buttons==CELL_PAD_CTRL_START && std::filesystem::file_size(path)==0);
        CHECK(ps3_native_hid_read(handle,2,0x700,16)==16 && read32(0x704)==0x00080000);
        std::filesystem::remove(path);std::puts("Virtual pad: connected, neutral, no identity, command consumed and read back");
#endif
        return 0;
    }
    if(argc==3 && (!std::strcmp(argv[1],"ldd") || !std::strcmp(argv[1],"ldd_stale"))) {
#ifdef _WIN32
        const auto path=std::filesystem::absolute(std::filesystem::path(argv[2]));
        { std::ofstream file(path,std::ios::binary|std::ios::trunc);CHECK(bool(file)); }
        CHECK(!_putenv_s("PS3_NATIVE_INPUT_MODE","ldd"));
        CHECK(!_wputenv_s(L"PS3_NATIVE_INPUT_FILE",path.c_str()));
        CHECK(ps3_native_input_automation_ldd_mode()==1);
        std::memcpy(memory[1]+0x214,"Own software controller",24);
        CHECK(ps3_native_ldd_register(0x200,0x400,5,0)==CELL_OK);
        const auto ldd=read32(0x400);const auto first_epoch=ps3_native_ldd_epoch(ldd);
        CHECK(first_epoch && ps3_native_ldd_port(ldd)==int32_t(CELL_EBUSY));
        CHECK(ps3_native_input_ldd_assign(ldd)==0 && ps3_native_ldd_port(ldd)==0);
        put32(memory[1]+0x500,8);put16(memory[1]+0x508,CELL_PAD_CTRL_START);
        CHECK(ps3_native_ldd_insert(ldd,0x500)==CELL_OK);
        CHECK(ps3_native_hid_open(1,0,0x404)==CELL_OK);const auto first=read32(0x404);
        uint8_t peek[16]{};
        CHECK(ps3_native_ldd_read_checked(ldd,first_epoch,peek,16,1)==0);
        CHECK(ps3_native_hid_open(1,0,0x408)==CELL_OK);const auto second=read32(0x408);
        std::memset(memory[1]+0x600,0xA5,25);
        CHECK(ps3_native_hid_control(first,2,0x600,25)==CELL_OK);
        for(unsigned i=0;i<13;++i) CHECK(memory[1][0x600+i]==(i==4?5:0));
        for(unsigned i=13;i<17;++i) CHECK(memory[1][0x600+i]==0xFF);
        CHECK(read32(0x611)==0x401);
        for(unsigned i=21;i<25;++i) CHECK(memory[1][0x600+i]==0xA5);
        CHECK(ps3_native_hid_control(first,2,0x600,20)==int32_t(CELL_ENOTSUP));
        std::memset(memory[1]+0x640,0xA5,8);
        CHECK(ps3_native_hid_control(first,0xB,0x640,8)==int32_t(CELL_ENOTSUP));
        for(unsigned i=0;i<8;++i) CHECK(memory[1][0x640+i]==0xA5);
        CHECK(ps3_native_hid_control(first,0xB,UINT64_MAX,0)==int32_t(CELL_ENOTSUP));
        CHECK(ps3_native_hid_control(first,0xB,UINT64_MAX,8)==int32_t(CELL_EFAULT));
        { std::ofstream file(path,std::ios::binary|std::ios::trunc);CHECK(bool(file<<"0x0008 500\n")); }
        CHECK(ps3_native_input_automation_ldd_sample()==(UINT64_C(0x80808080)<<16|CELL_PAD_CTRL_START));
        CHECK(std::filesystem::file_size(path)==0);
        put16(memory[1]+0x508,uint16_t(ps3_native_input_automation_ldd_sample()));
        for(unsigned i=12;i<20;i+=2) put16(memory[1]+0x500+i,128);
        CHECK(ps3_native_ldd_insert(ldd,0x500)==CELL_OK);
        CHECK(ps3_native_ldd_mode(ldd)==0);
        CHECK(ps3_native_hid_read(first,2,0x700,16)==0);
        CHECK(ps3_native_ldd_read_checked(ldd,first_epoch,peek,16,1)==16 && peek[5]==CELL_PAD_CTRL_START);
        put32(memory[1]+0x580,1);
        CHECK(ps3_native_ldd_control(ldd,0x100,0x580,4)==CELL_OK);
        CHECK(ps3_native_hid_read(first,2,0x700,16)==16 && read32(0x704)==0x00080000);
        CHECK(ps3_native_hid_read(second,2,0x700,16)==0);
        process_privileged=true;
        CHECK(ps3_native_hid_read(second,0x81,0x740,128)==16 && read32(0x744)==0x00080000);
        CHECK(ps3_native_hid_read(second,0x81,0x740,128)==0);
        process_privileged=false;
        // Re-inserting identical data is a new original LDD sample.
        CHECK(ps3_native_ldd_insert(ldd,0x500)==CELL_OK);
        CHECK(ps3_native_hid_read(second,2,0x700,8)==8);
        process_privileged=true;
        CHECK(ps3_native_hid_read(second,0x81,0x740,128)==16 && read32(0x74C)==0x00800080);
        CHECK(ps3_native_hid_read(second,0x81,0x740,128)==0);
        process_privileged=false;
        CHECK(ps3_native_hid_read(first,2,0x700,16)==0);
        CHECK(ps3_native_ldd_insert(ldd,0x500)==CELL_OK);
        CHECK(ps3_native_hid_control(first,1,0,0)==CELL_OK);
        CHECK(ps3_native_hid_read(second,2,0x700,16)==0);
        put16(memory[1]+0x508,0);
        CHECK(ps3_native_ldd_insert(ldd,0x500)==CELL_OK);
        CHECK(ps3_native_hid_read(first,2,0x700,16)==16 && read32(0x704)==0);
        CHECK(host_snapshot_count==0);
        CHECK(ps3_native_ldd_unregister(ldd)==CELL_OK);ps3_native_input_poll();
        CHECK(ps3_native_ldd_read_checked(ldd,first_epoch,peek,16,0)==int32_t(CELL_ENOENT));
        CHECK(ps3_native_ldd_register(0x200,0x400,5,0)==CELL_OK && read32(0x400)==ldd);
        CHECK(ps3_native_ldd_epoch(ldd)!=first_epoch);
        CHECK(ps3_native_input_ldd_assign(ldd)==0);
        CHECK(ps3_native_ldd_read_checked(ldd,first_epoch,peek,16,0)==int32_t(CELL_ENOENT));
        if(!std::strcmp(argv[1],"ldd_stale")) {
            ps3_native_hid_read(first,2,0x700,16);return 2;
        }
        CHECK(ps3_native_hid_close(first)==CELL_OK && ps3_native_hid_close(second)==CELL_OK);
        CHECK(ps3_native_hid_open(1,0,0x404)==CELL_OK);const auto replacement=read32(0x404);
        CHECK(ps3_native_ldd_control(ldd,0x100,0x580,4)==CELL_OK);
        CHECK(ps3_native_ldd_insert(ldd,0x500)==CELL_OK);
        CHECK(ps3_native_hid_read(replacement,2,0x700,16)==16);
        CHECK(ps3_native_hid_close(replacement)==CELL_OK);
        CHECK(ps3_native_ldd_unregister(ldd)==CELL_OK);ps3_native_input_poll();
        CHECK(retained[1]==0 && host_snapshot_count==0);
        std::puts("Virtual LDD HID: explicit source, software descriptor, mode, real report freshness, clear and retired-handle isolation verified");return 0;
#else
        return 2;
#endif
    }
    samples[0].connected=1;samples[0].capabilities=CELL_PAD_CAPABILITY_PS3_CONFORMITY|
        CELL_PAD_CAPABILITY_HP_ANALOG_STICK|CELL_PAD_CAPABILITY_ACTUATOR;
    samples[0].buttons=CELL_PAD_CTRL_START|CELL_PAD_CTRL_CROSS;
    samples[0].analog_lx=0x11;samples[0].analog_ly=0x22;samples[0].analog_rx=0x33;samples[0].analog_ry=0x44;
    sample_generations[0]=1;
    if(argc==3 && !std::strncmp(argv[1],"automation",10)) {
#ifdef _WIN32
        const auto path=std::filesystem::absolute(std::filesystem::path(argv[2]));
        CHECK(!_wputenv_s(L"PS3_NATIVE_INPUT_FILE",path.c_str()));
        auto command=[&](const char* value) { std::ofstream file(path,std::ios::binary|std::ios::trunc);CHECK(bool(file<<value)); };
        const bool bad=std::strcmp(argv[1],"automation")!=0;
        const char* invalid="0x10000 500\n";
        if(!std::strcmp(argv[1],"automation_axis_range")) invalid="0x0 500 0 256 128 128\n";
        if(!std::strcmp(argv[1],"automation_axis_partial")) invalid="0x0 500 0 128\n";
        if(!std::strcmp(argv[1],"automation_axis_extra")) invalid="0x0 500 0 128 128 128 1\n";
        if(!std::strcmp(argv[1],"automation_neutral")) invalid="0x0 500 128 128 128 128\n";
        if(!std::strcmp(argv[1],"automation_duration_zero")) invalid="0x4000 0\n";
        if(!std::strcmp(argv[1],"automation_duration_long")) invalid="0x4000 1001\n";
        command(bad?invalid:"");samples[0].buttons=CELL_PAD_CTRL_CROSS;
        CHECK(ps3_native_hid_open(1,0,0x110)==CELL_OK);const auto first=read32(0x110);
        CHECK(ps3_native_hid_open(1,0,0x114)==CELL_OK);const auto second=read32(0x114);
        CHECK(ps3_native_hid_read(first,2,0x600,16)==16 && read32(0x604)==0x40);
        const auto start=InputClock::now()+std::chrono::milliseconds(20);
        auto tick=[&](InputClock::time_point when) { auto sample=samples[0];auto generation=sample_generations[0];input_automate(sample,generation,when);return sample; };
        command("0x0008");tick(start);CHECK(!automated_input.buttons && std::filesystem::file_size(path)==6);
        command("0x0008 500\n");tick(start+std::chrono::milliseconds(20));
        CHECK(std::filesystem::file_size(path)==0);
        CHECK(ps3_native_hid_read(first,2,0x600,16)==16 && read32(0x604)==0x00080040);
        CHECK(ps3_native_hid_read(second,2,0x600,16)==0);
        CHECK(ps3_native_hid_control(first,1,0,0)==CELL_OK);
        tick(start+std::chrono::milliseconds(600));
        CHECK(ps3_native_hid_read(second,2,0x600,16)==16 && read32(0x604)==0x40);
        CHECK(ps3_native_hid_read(first,2,0x600,16)==0);
        samples[0].buttons|=CELL_PAD_CTRL_START;++sample_generations[0];
        command("0x0008 500\n");tick(start+std::chrono::milliseconds(700));
        CHECK(ps3_native_hid_read(first,2,0x600,16)==16);
        tick(start+std::chrono::milliseconds(1300));
        CHECK(ps3_native_hid_read(second,2,0x600,16)==16 && read32(0x604)==0x00080040);
        command("0x0008 500\n");tick(start+std::chrono::milliseconds(1400));
        samples[0].connected=0;++sample_generations[0];tick(start+std::chrono::milliseconds(1500));
        CHECK(!automated_input.buttons);
        command("0x0008 500\n");tick(start+std::chrono::milliseconds(1600));
        CHECK(!automated_input.buttons && std::filesystem::file_size(path)==0);
        samples[0].connected=1;samples[0].buttons=CELL_PAD_CTRL_CROSS;++sample_generations[0];
        CHECK(ps3_native_hid_read(first,2,0x600,16)==16 && read32(0x604)==0x40);
        command("0x0 500 0 255 17 240\n");
        tick(start+std::chrono::milliseconds(1700));
        CHECK(automated_input.active && !automated_input.buttons);
        CHECK(ps3_native_hid_read(first,2,0x600,16)==16);
        CHECK(read32(0x608)==0x001100F0 && read32(0x60C)==0x000000FF);
        tick(start+std::chrono::milliseconds(2300));
        CHECK(!automated_input.active && !automated_input.axes_present);
        CHECK(ps3_native_hid_read(second,2,0x600,16)==16);
        CHECK(read32(0x608)==0x00330044 && read32(0x60C)==0x00110022);
        samples[0].buttons=0;++sample_generations[0];
        command("0x4000 1 0 255 17 240\n");
        auto held=tick(start+std::chrono::milliseconds(2400));
        CHECK(held.buttons==CELL_PAD_CTRL_CROSS && held.analog_lx==0 && held.analog_ly==255);
        command("0x0 1000 0 255 17 240\n");
        const auto previous_generation=automated_input.generation;
        auto released=tick(start+std::chrono::milliseconds(2401));
        CHECK(automated_input.active && automated_input.axes_present && automated_input.generation==previous_generation+2);
        CHECK(std::filesystem::file_size(path)==0 && released.buttons==0 &&
            released.analog_lx==0 && released.analog_ly==255 && released.analog_rx==17 && released.analog_ry==240);
        CHECK(ps3_native_hid_read(first,2,0x600,16)==16 && read32(0x604)==0 &&
            read32(0x608)==0x001100F0 && read32(0x60C)==0x000000FF);
        held=tick(start+std::chrono::milliseconds(3400));
        CHECK(automated_input.active && held.analog_lx==0 && held.analog_ly==255);
        released=tick(start+std::chrono::milliseconds(3401));
        CHECK(!automated_input.active && !automated_input.axes_present && released.buttons==0 &&
            released.analog_lx==0x11 && released.analog_ly==0x22 && released.analog_rx==0x33 && released.analog_ry==0x44);
        CHECK(ps3_native_hid_close(first)==CELL_OK && ps3_native_hid_close(second)==CELL_OK);
        std::puts("Automated input: same-sample queued release preserves stick axes, bounded durations, shared freshness, physical state and disconnect cancellation verified");return 0;
#else
        return 2;
#endif
    }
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
    // Port map: a direct boot starts with the identity assignment VSH leaves behind.
    CHECK(ps3_native_hid_port(1,0,0,1)==int32_t(CELL_ENOSYS) && ps3_native_hid_hotkey(3,0,1)==int32_t(CELL_ENOSYS));
    process_privileged=true;
    CHECK(ps3_native_hid_port(4,0,0,1)==int32_t(CELL_EINVAL) && ps3_native_hid_port(1,0,7,1)==int32_t(CELL_EINVAL));
    CHECK(ps3_native_hid_port(1,0,0,1)==int32_t(CELL_EINVAL) && ps3_native_hid_port(1,1,0,0)==int32_t(CELL_EINVAL));
    CHECK(ps3_native_hid_port(1,0,0,0)==CELL_OK && ps3_native_hid_open(1,0,0x110)==int32_t(CELL_EINVAL));
    CHECK(ps3_native_hid_port(1,0,5,1)==CELL_OK && ps3_native_hid_open(1,5,0x110)==CELL_OK);
    CHECK(read32(0x110)==0x05000100);
    // System configuration of a third-party pad follows the LDD class.
    CHECK(ps3_native_hid_control(0x05000100,0x64,0x200,4)==int32_t(0x80010037u));
    CHECK(ps3_native_hid_control(0x05000100,4,0x200,4)==int32_t(0x80010037u) && ps3_native_hid_control(0x05000100,0,0x200,68)==CELL_OK);
    CHECK(ps3_native_hid_control(0x05000100,3,UINT64_MAX,4)==int32_t(CELL_EFAULT));
    CHECK(ps3_native_hid_close(0x05000100)==CELL_OK);
    CHECK(ps3_native_hid_port(1,0,5,0)==CELL_OK && ps3_native_hid_port(1,0,0,1)==CELL_OK);
    CHECK(ps3_native_hid_hotkey(4,0,1)==int32_t(CELL_EINVAL) && ps3_native_hid_hotkey(3,0,1)==CELL_OK);
    CHECK(ps3_native_hid_hotkey(3,0,1)==int32_t(CELL_EAGAIN) && ps3_native_hid_hotkey(3,1,0)==CELL_OK);
    CHECK(ps3_native_hid_hotkey(3,0,1)==int32_t(CELL_EAGAIN) && ps3_native_hid_hotkey(3,0,0)==CELL_OK);
    process_privileged=false;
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
    if (argc==2 && !std::strcmp(argv[1],"system_unfocused")) {
        process_privileged=true;CHECK(ps3_native_input_set_owner(500)==0);
        ps3_native_hid_read(first,0x81,0x600,128);return 2;
    }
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
    // 0x81 system reads of a physical pad follow the reader's focus (4.93 0x288C28).
    samples[0].buttons=CELL_PAD_CTRL_START;++sample_generations[0];
    CHECK(ps3_native_hid_read(first,0x81,0x600,128)==16 && read32(0x604)==0x00080000);
    CHECK(ps3_native_hid_read(first,0x81,0x600,128)==0);
    process_privileged=true;CHECK(ps3_native_input_set_owner(500)==0 && ps3_native_input_focus(500,1)==0);process_privileged=false;
    samples[0].buttons=0;++sample_generations[0];
    CHECK(ps3_native_hid_read(first,0x81,0x600,128)==0);
    process_privileged=true;CHECK(ps3_native_input_focus(500,0)==0);process_privileged=false;
    CHECK(ps3_native_hid_read(first,0x81,0x600,4)==4 && read32(0x600)==0x74);
    CHECK(ps3_native_hid_read(second,2,0x600,128)==0);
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
