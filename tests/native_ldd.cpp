/* Synthetic descriptors and reports exercise the shared LDD/Config contracts. */
#include "../src/native_ldd.cpp"
#include "../src/native_config.cpp"
#include <cassert>
#include <cstdlib>
#include <deque>

namespace {
uint8_t fixture_memory[3][0x10000]{};
uint8_t fixture_written[0x10000]{};
guest_process_id fixture_process=1;
int fixture_retained[3]{};
bool fixture_allowed=true;
struct Notification { uint64_t source,a,b,c; };
std::deque<Notification> fixture_notifications;
void require(bool value,int line) {
    if(!value) { std::fprintf(stderr,"LDD fixture failed at line %d\n",line);std::exit(1); }
}
uint32_t get32(uint32_t address) { return be32(fixture_memory[fixture_process]+address); }
void set32(uint32_t address,uint32_t value) {
    auto* bytes=fixture_memory[fixture_process]+address;
    bytes[0]=uint8_t(value>>24);bytes[1]=uint8_t(value>>16);bytes[2]=uint8_t(value>>8);bytes[3]=uint8_t(value);
}
}
#define CHECK(value) require(bool(value),__LINE__)
extern "C" {
uint8_t* vm_base=fixture_memory[0];
[[noreturn]] void ps3_native_stop(void) { std::fflush(stderr);std::_Exit(86); }
int ps3_native_guest_range_backed(uint32_t address,uint32_t size) {
    return address>=0x100 && address<=0x10000 && size<=0x10000-address;
}
void ppu_write_coherent(uint32_t address,const void* bytes,uint32_t size) {
    assert(ps3_native_guest_range_backed(address,size));
    std::memcpy(fixture_memory[fixture_process]+address,bytes,size);std::memset(fixture_written+address,1,size);
}
guest_process_id guest_process_current(void) { return fixture_process; }
uint32_t guest_process_pid(void) { return uint32_t(100+fixture_process); }
uint8_t* guest_process_base(void) { return fixture_memory[fixture_process]; }
int guest_process_retain(guest_process_id process) { if(process>=3) return 0;++fixture_retained[process];return 1; }
int guest_process_release(guest_process_id process) { assert(process<3 && fixture_retained[process]);--fixture_retained[process];return 1; }
int ppu_process_syscall_allowed(uint32_t number) { assert(number==570);return fixture_allowed; }
void ps3_native_input_start(void) {}
uint64_t sys_event_queue_generation(uint32_t queue) { return queue==3?77:0; }
uint64_t sys_event_queue_owned_generation(uint32_t queue) { return queue==3 && fixture_process==1?77:0; }
int32_t sys_event_queue_push_generation(uint32_t queue,uint64_t generation,uint64_t source,uint64_t a,uint64_t b,uint64_t c) {
    assert(queue==3 && generation==77);fixture_notifications.push_back({source,a,b,c});return CELL_OK;
}
}
int main(int argc,char** argv) {
    std::memcpy(fixture_memory[1]+0x214,"Own software controller",24);
    if(argc==2 && !std::strcmp(argv[1],"kind4")) {
        ps3_native_ldd_register(0x200,0x400,4,0);return 2;
    }
    if(argc==2 && !std::strcmp(argv[1],"unknown_control")) {
        ps3_native_ldd_control(0,0x101,0x400,4);return 2;
    }
    CHECK(ps3_native_config_open(3,0x100)==CELL_OK);const auto config=get32(0x100);
    CHECK(ps3_native_config_listen(config,UINT64_C(0x8000000000000001),1,0,0,1,0x104)==CELL_OK);
    CHECK(fixture_notifications.empty());
    fixture_allowed=false;
    CHECK(ps3_native_ldd_register(0x200,0x400,5,0)==int32_t(CELL_ENOSYS));
    CHECK(fixture_retained[1]==1 && fixture_notifications.empty());
    CHECK(ps3_native_ldd_register(UINT64_MAX,0x400,5,0)==int32_t(CELL_EFAULT));
    fixture_allowed=true;
    CHECK(ps3_native_ldd_register(0x200,0x400,2,0)==int32_t(CELL_EINVAL));
    CHECK(ps3_native_ldd_register(0x200,0x400,5,0)==CELL_OK && get32(0x400)==0);
    CHECK(fixture_retained[1]==2 && fixture_written[0x400] && !fixture_written[0x404]);
    CHECK(fixture_notifications.empty());
    const auto raw=std::find_if(services.begin(),services.end(),[](const auto& entry) {
        return entry.second.key==16 && entry.second.user==0x300;
    });
    CHECK(raw!=services.end() && raw->second.verbosity==1 && raw->second.data.size()==26);
    CHECK(raw->second.data[0]==1 && raw->second.data[1]==5);
    for(unsigned i=2;i<26;++i) CHECK(raw->second.data[i]==0);
    // Only the approved native manager's logical publication reaches libio.
    ps3_native_config_input_publish(3,1);
    CHECK(fixture_notifications.size()==1);
    const auto notification=fixture_notifications.front();fixture_notifications.pop_front();
    CHECK(notification.source==1 && notification.a==config && notification.b>>32==1 && notification.c==40);
    CHECK(ps3_native_config_get_event(config,uint32_t(notification.b),0x800,40)==CELL_OK);
    CHECK(get32(0x808)==0x80000000 && get32(0x80C)==1);
    CHECK(get32(0x810)==0 && get32(0x814)==3 && get32(0x820)==0);
    std::array<uint8_t,276> descriptor{};uint32_t kind=0,caps=1;
    CHECK(ps3_native_ldd_descriptor(0,descriptor.data(),&kind,&caps)==1 && kind==5 && caps==0);
    CHECK(!std::memcmp(descriptor.data(),fixture_memory[1]+0x200,276));
    CHECK(ps3_native_ldd_port(0)==int32_t(CELL_EBUSY));
    CHECK(ps3_native_ldd_map(0,3,1)==CELL_OK && ps3_native_ldd_port(0)==3);
    CHECK(ps3_native_ldd_map(0,4,1)==int32_t(CELL_EBUSY));
    CHECK(ps3_native_ldd_map(0,3,0)==CELL_OK && ps3_native_ldd_port(0)==int32_t(CELL_EBUSY));
    // Public kind5/caps0 forces a digital16-byte report, even for length0.
    set32(0x500,0);fixture_memory[1][0x508]=0;fixture_memory[1][0x509]=8;
    for(unsigned i=12;i<20;++i) fixture_memory[1][0x500+i]=uint8_t(i);
    CHECK(ps3_native_ldd_insert(0,0x500)==CELL_OK);
    std::array<uint8_t,132> report{};report.fill(0xA5);
    CHECK(ps3_native_ldd_read(0,report.data(),128,1)==16);
    CHECK(report[2]==0 && report[3]==0x74 && report[4]==0 && report[5]==8 && report[16]==0xA5);
    CHECK(ps3_native_ldd_read(0,report.data(),2,0)==2);
    CHECK(ps3_native_ldd_read(0,report.data(),128,0)==0);
    CHECK(ps3_native_ldd_insert(0,0x500)==CELL_OK);
    CHECK(ps3_native_ldd_read(0,report.data(),128,0)==16);
    CHECK(ps3_native_ldd_insert(0,0x500)==CELL_OK);
    CHECK(ps3_native_ldd_read(0,report.data(),0,0)==0);
    CHECK(ps3_native_ldd_read(0,report.data(),128,0)==0);
    CHECK(ps3_native_ldd_insert(0,0x500)==CELL_OK);
    CHECK(ps3_native_ldd_clear(0)==CELL_OK && ps3_native_ldd_read(0,report.data(),128,0)==0);
    fixture_process=2;
    CHECK(ps3_native_ldd_insert(0,0x500)==int32_t(CELL_ENOSYS));
    CHECK(ps3_native_ldd_unregister(0)==int32_t(CELL_ENOSYS));
    set32(0x600,7);
    CHECK(ps3_native_ldd_control(0,0x100,0x600,4)==CELL_OK && ps3_native_ldd_mode(0)==7);
    fixture_process=1;
    // Failed registration copyout leaves the actual registered device alive.
    CHECK(ps3_native_ldd_register(0x200,UINT64_MAX,5,0)==int32_t(CELL_EFAULT));
    CHECK(ps3_native_ldd_descriptor(1,descriptor.data(),&kind,&caps)==1);
    CHECK(ps3_native_ldd_unregister(1)==CELL_OK);
    CHECK(ps3_native_ldd_register(0x200,0x404,5,1)==CELL_OK && get32(0x404)==1);
    set32(0x500,64);CHECK(ps3_native_ldd_insert(1,0x500)==CELL_OK);
    CHECK(ps3_native_ldd_read(1,report.data(),128,0)==48 && report[3]==0x7C);
    set32(0x500,UINT32_MAX);CHECK(ps3_native_ldd_insert(1,0x500)==CELL_OK);
    CHECK(ps3_native_ldd_read(1,report.data(),128,0)==48);
    CHECK(ps3_native_ldd_register(0x200,0x408,5,0)==CELL_OK && get32(0x408)==2);
    CHECK(ps3_native_ldd_register(0x200,0x40C,5,0)==CELL_OK && get32(0x40C)==3);
    CHECK(ps3_native_ldd_register(0x200,0x410,5,0)==int32_t(CELL_EAGAIN));
    CHECK(ps3_native_ldd_legacy_register(0x200,0x410)==CELL_OK && get32(0x410)==4);
    CHECK(ps3_native_ldd_legacy_register(0x200,0x414)==int32_t(CELL_EAGAIN));
    set32(0x500,1000);CHECK(ps3_native_ldd_insert(4,0x500)==CELL_OK);
    CHECK(ps3_native_ldd_read(4,report.data(),128,0)==128);
    CHECK(ps3_native_ldd_insert(6,0x500)==int32_t(CELL_EINVAL));
    CHECK(ps3_native_ldd_insert(0,UINT64_C(0xFFFFFFF0))==int32_t(CELL_EFAULT));
    CHECK(ps3_native_ldd_read(0,nullptr,16,0)==int32_t(CELL_EINVAL));
    for(unsigned i=0;i<5;++i) CHECK(ps3_native_ldd_unregister(i)==CELL_OK);
    CHECK(ps3_native_ldd_unregister(0)==int32_t(CELL_ENOSYS));
    CHECK(ps3_native_ldd_read(0,report.data(),16,0)==int32_t(CELL_ENOENT));
    CHECK(ps3_native_ldd_port(6)==int32_t(CELL_EINVAL));
    CHECK(fixture_notifications.empty());
    ps3_native_config_input_publish(3,0);
    CHECK(fixture_notifications.size()==1 && fixture_notifications.front().b>>32==0);
    CHECK(ps3_native_config_close(config)==CELL_OK && fixture_retained[1]==0);
    std::puts("LDD: original ACL, software descriptor, Config payload, owners, capacity, report length/freshness, short reads, mode and lifecycle verified");
}
