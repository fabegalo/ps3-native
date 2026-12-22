#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <new>
#include <vector>
#include <set>
#include <cstring>
#include <cstdlib>
#include "ps3emu/error_codes.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"

extern "C" uint64_t sys_event_queue_generation(uint32_t);
extern "C" uint64_t sys_event_queue_owned_generation(uint32_t);
extern "C" int32_t sys_event_queue_push_generation(uint32_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t);
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" uint8_t* vm_base;
extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" void ps3_native_input_start(void);

namespace {
struct Session { uint32_t queue; uint64_t generation,process; };
struct Listener { uint32_t config; uint64_t service, verbosity; uint32_t mode; std::set<uint32_t> delivered; std::vector<uint8_t> filter; };
struct Service { uint32_t config; uint64_t key, user, verbosity; std::vector<uint8_t> data; uint64_t pointer_process=UINT64_MAX; const char* unverified=nullptr; };
struct Event { uint32_t config; std::vector<uint8_t> bytes; };
std::mutex mutex;
std::map<uint32_t, Session> sessions;
std::map<uint32_t, Listener> listeners;
std::map<uint32_t, Service> services;
std::map<uint32_t, Event> events;
uint32_t next_id = 0x10000;
uint32_t error_session = 0;
bool owns(uint32_t id) {
    const auto found=sessions.find(id);
    return found!=sessions.end() && found->second.process==guest_process_current();
}
void (*storage_observer)(uint64_t,bool)=nullptr;
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] Config: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
bool matches(const Service& service,const Listener& listener) {
    // 4.93 0x9DDC0: user-service identity and minimum verbosity; opaque
    // negative service IDs bypass the device-specific filter comparison.
    const auto owner=sessions.find(listener.config);
    if (service.key!=listener.service || service.verbosity<listener.verbosity ||
        (service.pointer_process!=UINT64_MAX && (owner==sessions.end() || owner->second.process!=service.pointer_process)))
        return false;
    // 0x9DE30..0x9DE7C: internal services with a descriptor and a filtered
    // listener call 0x9D05C, which matches the first-byte class masks.
    if (!(service.key>>63) && !service.data.empty() && !listener.filter.empty())
        return (service.data[0]&listener.filter[0])!=0;
    return true;
}
uint32_t identity() {
    if (next_id==UINT32_MAX) blocked("handle namespace exhausted");
    return next_id++;
}
void encode(std::vector<uint8_t>& bytes,size_t offset,uint64_t value,unsigned count) {
    for (unsigned i=0;i<count;++i) bytes[offset+i]=uint8_t(value>>((count-i-1)*8));
}
void notify(uint32_t listener_id,Listener& listener,uint32_t service_id,const Service& service,bool registered) {
    if (listener.mode!=1) blocked("matching one-shot listener requires lifecycle audit");
    if (registered && service.unverified) blocked(service.unverified);
    const auto session=sessions.find(listener.config);
    if (session==sessions.end()) blocked("notification lost its owning session");
    unsigned pending=0;
    for (const auto& [id,event]:events) pending+=event.config==listener.config;
    if (pending>=32) blocked("service event capacity requires verified backpressure");
    const uint32_t id=identity();
    // 4.93 0x9BD68/0x9BE40 clone the registration payload into the event.
    std::vector<uint8_t> bytes(registered ? 40+service.data.size() : 24);
    encode(bytes,0,listener_id,4);encode(bytes,4,registered,4);
    encode(bytes,8,service.key,8);encode(bytes,16,service.user,8);
    if (registered) {
        encode(bytes,24,service.verbosity,8);encode(bytes,32,service.data.size(),4);
        if (!service.data.empty()) std::memcpy(bytes.data()+40,service.data.data(),service.data.size());
    }
    const auto size=bytes.size();
    events.emplace(id,Event{listener.config,std::move(bytes)});
    const auto& route=session->second;
    // 0x9B9F4 sends source=1, config, (registered<<32)|event, byte size.
    const auto sent=sys_event_queue_push_generation(route.queue,route.generation,1,listener.config,
        (uint64_t(registered)<<32)|id,size);
    if (sent) blocked("service notification queue is unavailable; retry protocol requires audit");
    if (registered) listener.delivered.insert(service_id); else listener.delivered.erase(service_id);
}
void notify_all(uint32_t id,const Service& service,bool registered) {
    for (auto& [listener_id,listener]:listeners)
        if (matches(service,listener) &&
            (registered || listener.delivered.count(id))) notify(listener_id,listener,id,service,registered);
}
}

extern "C" void ps3_native_config_input_publish(uint32_t port,int registered) {
    std::lock_guard lock(mutex);
    constexpr uint64_t key=UINT64_C(0x8000000000000001);
    auto found=services.end();
    for (auto it=services.begin();it!=services.end();++it)
        if (!it->second.config && it->second.key==key && it->second.user==port) { found=it;break; }
    try {
        if (registered) {
            if (found!=services.end()) blocked("duplicate input device publication");
            const auto id=identity();services.emplace(id,Service{0,key,port,1,{}});
            notify_all(id,services.at(id),true);
        } else {
            if (found==services.end()) blocked("missing input device removal");
            notify_all(found->first,found->second,false);services.erase(found);
        }
    } catch (const std::bad_alloc&) { blocked("input device notification allocation failed"); }
}

extern "C" void ps3_native_config_pad_publish(uint32_t port,const uint8_t* descriptor,const char* unverified,int registered) {
    if(port>=16) blocked("pad manager port outside 4.93 0x28B7B8 bound");
    std::lock_guard lock(mutex);
    // 4.93 0x28B7AC registers internal service 0x11 for an assigned port:
    // user=port, verbosity 1 and the device's 26-byte descriptor (0x28B8D4).
    constexpr uint64_t key=17;
    auto found=services.end();
    for(auto it=services.begin();it!=services.end();++it)
        if(!it->second.config && it->second.key==key && it->second.user==port) { found=it;break; }
    try {
        if(registered) {
            if(found!=services.end()) blocked("duplicate pad manager port publication");
            Service service{0,key,port,1,std::vector<uint8_t>(descriptor,descriptor+26)};
            service.unverified=unverified;
            const auto id=identity();services.emplace(id,std::move(service));
            notify_all(id,services.at(id),true);
        } else {
            if(found==services.end()) blocked("missing pad manager port removal");
            notify_all(found->first,found->second,false);services.erase(found);
        }
    } catch(const std::bad_alloc&) { blocked("pad manager notification allocation failed"); }
}

extern "C" uint32_t ps3_native_config_resources_publish(uint32_t table) {
    const auto process=guest_process_current();
    if(!process || !ps3_native_guest_range_backed(table,56)) blocked("invalid native resource callback table");
    std::lock_guard lock(mutex);
    constexpr uint64_t key=UINT64_C(0x8000000000001030);
    for(const auto& [id,service]:services) if(service.key==key) blocked("competing Sysutil resource provider");
    try {
        // Original VSH 4.93 0xCB4C8..0xCB568 publishes 0x34 bytes:
        // seven OPD pointers followed by reserved zero words. Pointers may
        // only reach listeners in the native provider's own address space.
        Service service{0,key,0,1,std::vector<uint8_t>(0x34),process};
        for(unsigned i=0;i<7;++i) encode(service.data,i*4,table+i*8,4);
        const auto id=identity();services.emplace(id,std::move(service));
        notify_all(id,services.at(id),true);return id;
    } catch(const std::bad_alloc&) { blocked("resource service publication allocation failed"); }
}
extern "C" void ps3_native_config_resources_remove(uint32_t id) {
    std::lock_guard lock(mutex);
    const auto found=services.find(id);
    if(found==services.end() || found->second.config || found->second.pointer_process!=guest_process_current())
        blocked("resource service retirement owner mismatch");
    notify_all(id,found->second,false);services.erase(found);
}

extern "C" void ps3_native_config_ldd_publish(uint32_t handle,uint32_t kind,int registered) {
    if(handle>=6 || kind<3 || kind>5) blocked("invalid original LDD registration identity");
    std::lock_guard lock(mutex);
    // 4.93 295D10 -> 98494 -> 9DF70 stores internal service16 unchanged.
    constexpr uint64_t key=16;
    const uint64_t user=0x300+handle;
    auto found=services.end();
    for(auto it=services.begin();it!=services.end();++it)
        if(!it->second.config && it->second.key==key && it->second.user==user) { found=it;break; }
    try {
        if(registered) {
            if(found!=services.end()) blocked("duplicate LDD device publication");
            // 295CD0 initializes 26 bytes; 9D268/9D054 serialize all 26,
            // independently of the constructor's separate format value16.
            std::vector<uint8_t> data(26);data[0]=1;data[1]=uint8_t(kind);
            const auto id=identity();services.emplace(id,Service{0,key,user,1,std::move(data)});
            notify_all(id,services.at(id),true);
        } else {
            if(found==services.end()) blocked("missing LDD device removal");
            notify_all(found->first,found->second,false);services.erase(found);
        }
    } catch(const std::bad_alloc&) { blocked("LDD notification allocation failed"); }
}

extern "C" void ps3_native_config_storage_publish(uint64_t device,int registered) {
    std::lock_guard lock(mutex);
    auto found=services.end();
    for(auto it=services.begin();it!=services.end();++it)
        if(it->second.key==1 && it->second.user==device) { found=it;break; }
    if(registered) {
        if(found!=services.end()) blocked("duplicate storage service publication");
        try { services.emplace(identity(),Service{0,1,device,1,{}}); }
        catch(const std::bad_alloc&) { blocked("storage service allocation failed"); }
    } else {
        if(found==services.end()) blocked("missing storage service removal");
        services.erase(found);
    }
    // 4.93 0x27DFF0/0x27DFD4 are the internal config-1 callbacks.
    if(storage_observer) storage_observer(device,registered!=0);
}
extern "C" void ps3_native_config_storage_watch(void (*callback)(uint64_t,bool)) {
    std::lock_guard lock(mutex);
    if(storage_observer) {
        if(storage_observer!=callback) blocked("storage observer replacement requires lifecycle audit");
        return;
    }
    storage_observer=callback;
    for(const auto& [id,service]:services)
        if(service.key==1) callback(service.user,true);
}

extern "C" int32_t ps3_native_config_open(uint32_t queue, uint64_t output) {
    // Retail 4.93 0xA0038 retains a queue, allocates a type-0x41 object,
    // registers its handle and copies four bytes out; 0x9707C emits no event.
    const uint64_t generation = sys_event_queue_owned_generation(queue);
    if (!generation) return int32_t(CELL_ESRCH);
    std::lock_guard<std::mutex> lock(mutex);
    if (next_id == UINT32_MAX) {
        std::fprintf(stderr, "[native-blocked] Config handle namespace exhausted\n");
        std::fflush(stderr); ps3_native_stop();
    }
    const uint32_t id = next_id++;
    const auto process=guest_process_current();
    if(!guest_process_retain(process)) return int32_t(CELL_EAGAIN);
    try { sessions.emplace(id, Session{queue, generation,process}); }
    catch (const std::bad_alloc&) { guest_process_release(process);return int32_t(CELL_ENOMEM); }
    if (output > UINT32_MAX || !ps3_native_guest_range_backed((uint32_t)output, 4)) {
        sessions.erase(id);guest_process_release(process);return int32_t(CELL_EFAULT);
    }
    const uint8_t bytes[] = {uint8_t(id >> 24), uint8_t(id >> 16), uint8_t(id >> 8), uint8_t(id)};
    ppu_write_coherent((uint32_t)output, bytes, sizeof bytes);
    return CELL_OK;
}

extern "C" int32_t ps3_native_config_close(uint32_t id) {
    // Retail 4.93 0xA0C90 removes the type-0x41 handle before releasing its state.
    std::lock_guard<std::mutex> lock(mutex);
    if(!owns(id)) return int32_t(CELL_ESRCH);
    for (const auto& [key,service]:services)
        if (service.config==id) blocked("closing a session with registered services requires lifetime audit");
    const auto process=sessions.at(id).process;
    sessions.erase(id);if(error_session==id) error_session=0;
    for (auto it = listeners.begin(); it != listeners.end();)
        if (it->second.config == id) it = listeners.erase(it); else ++it;
    for (auto it=events.begin();it!=events.end();)
        if (it->second.config==id) it=events.erase(it);else ++it;
    guest_process_release(process);return CELL_OK;
}

extern "C" int32_t ps3_native_config_listen(uint32_t config, uint64_t service, uint64_t verbosity,
                                           uint64_t input, uint64_t size, uint32_t mode, uint64_t output) {
    if (service==UINT64_C(0x8000000000000001) || service==17) {
        {
            std::lock_guard lock(mutex);
            if (!owns(config)) return int32_t(CELL_ESRCH);
            if ((service>>63 && size) || mode>1) blocked("input listener filter or mode requires audit");
        }
        // Poll outside Config's mutex; real device publication takes that lock.
        ps3_native_input_start();
    }
    std::lock_guard<std::mutex> lock(mutex);
    if (!owns(config)) return int32_t(CELL_ESRCH);
    // 4.93 0x9D3E0 builds the 26-byte device filter only for internal
    // services 0x10-0x12; other internal producers are not modeled.
    const bool device=service>=16 && service<=18 && (!size || size==26);
    // 4.93 0xFF0E8 (USBBTAUDIO) is the only producer of internal service
    // 0x20; it runs when a USB/Bluetooth audio device attaches. With both
    // routes declared empty nothing is produced, and an unfiltered listener
    // (0x9D3E0 builds a filter only for 2756 bytes) receives no events.
    // 0xE3AB8, the only producer of 0x30, publishes the Bluetooth address of a
    // paired or USB-attached motion controller and depends on the same routes.
    const char* usb=std::getenv("PS3_USB_DEVICES");const char* bluetooth=std::getenv("PS3_BLUETOOTH_DEVICES");
    const bool unrouted=(service==32 || service==48) && !size && usb && !std::strcmp(usb,"none") &&
        bluetooth && !std::strcmp(bluetooth,"none");
    if ((!(service >> 63) && !device && !unrouted) || (service >> 63 && size) || mode > 1) {
        std::fprintf(stderr, "[native-blocked] config listener requires verified LV2 producer, filter or mode service=0x%016llX\n",
                     (unsigned long long)service);
        std::fflush(stderr); ps3_native_stop();
    }
    std::vector<uint8_t> filter;
    if (device && size && input) {
        // 0xA0B54..0xA0B88 copy the filter in before creating the listener.
        if (input>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(input),26)) return int32_t(CELL_EFAULT);
        const auto* base=guest_process_current() ? guest_process_base() : vm_base;
        try { filter.assign(base+uint32_t(input),base+uint32_t(input)+26); }
        catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
        std::fprintf(stderr,"[config] device listener service=%llu class-mask=0x%02X\n",
            (unsigned long long)service,filter[0]);
    }
    if (next_id == UINT32_MAX) {
        std::fprintf(stderr, "[native-blocked] Config handle namespace exhausted\n");
        std::fflush(stderr); ps3_native_stop();
    }
    const uint32_t id = next_id++;
    try { listeners.emplace(id, Listener{config, service, verbosity, mode, {}, std::move(filter)}); }
    catch (const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
    if (output > UINT32_MAX || !ps3_native_guest_range_backed((uint32_t)output, 4)) {
        listeners.erase(id); return int32_t(CELL_EFAULT);
    }
    const uint8_t bytes[] = {uint8_t(id >> 24), uint8_t(id >> 16), uint8_t(id >> 8), uint8_t(id)};
    ppu_write_coherent((uint32_t)output, bytes, sizeof bytes);
    try {
        auto& listener=listeners.at(id);
        for (const auto& [service_id,entry]:services)
            if (matches(entry,listener)) notify(id,listener,service_id,entry,true);
    } catch (const std::bad_alloc&) { blocked("notification allocation failed after listener publication"); }
    return CELL_OK;
}

extern "C" int32_t ps3_native_config_unlisten(uint32_t config, uint32_t listener) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!owns(config)) return int32_t(CELL_ESRCH);
    const auto it = listeners.find(listener);
    if (it == listeners.end() || it->second.config != config) return int32_t(CELL_ESRCH);
    listeners.erase(it); return CELL_OK;
}
// 524/525 (4.93 0x99ED4, 0x99C30): one session at a time receives device I/O error
// records. Host failures stop the runtime instead of reaching a guest device, so
// the list of pending records this sends at registration is always empty.
extern "C" int32_t ps3_native_config_error_listener(uint32_t config,int listening) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!owns(config)) return int32_t(CELL_ESRCH);
    if (listening && error_session) return int32_t(CELL_EEXIST);
    if (!listening && error_session!=config) return int32_t(CELL_EPERM);
    error_session=listening ? config : 0;return CELL_OK;
}
extern "C" int32_t ps3_native_config_register(uint32_t config,uint64_t key,uint64_t user,
    uint64_t verbosity,uint64_t data,uint64_t size,uint64_t output) {
    // 4.93 0xA04CC checks the service sign before the config handle.
    if (!(key>>63)) return int32_t(CELL_EINVAL);
    std::lock_guard lock(mutex);
    if (!owns(config)) return int32_t(CELL_ESRCH);
    for(const auto& [id,service]:services)
        if(service.key==key && service.pointer_process!=UINT64_MAX)
            blocked("original resource provider requires retiring the native provider first");
    if (size>UINT32_MAX) blocked("oversized service data allocation requires audit");
    const bool copy=data && size;
    if (copy && (data>UINT32_MAX || size>UINT64_C(0x100000000)-data ||
        !ps3_native_guest_range_backed(uint32_t(data),uint32_t(size)))) return int32_t(CELL_EFAULT);
    if (next_id==UINT32_MAX) blocked("handle namespace exhausted");
    const uint32_t id=next_id++;
    try {
        Service service{config,key,user,verbosity,{}};
        // 0x9D510 -> 0x9D34C owns an opaque copy, never a guest pointer.
        const auto* base=guest_process_current() ? guest_process_base() : vm_base;
        if (copy) service.data.assign(base+uint32_t(data),base+uint32_t(data)+uint32_t(size));
        services.emplace(id,std::move(service));
        notify_all(id,services.at(id),true);
    } catch (const std::bad_alloc&) {
        if (services.count(id)) blocked("notification allocation failed after service registration");
        return int32_t(CELL_ENOMEM);
    }
    if (output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),4)) {
        try { notify_all(id,services.at(id),false); }
        catch (const std::bad_alloc&) { blocked("registration rollback notification allocation failed"); }
        services.erase(id);return int32_t(CELL_EFAULT);
    }
    const uint8_t bytes[]={uint8_t(id>>24),uint8_t(id>>16),uint8_t(id>>8),uint8_t(id)};
    ppu_write_coherent(uint32_t(output),bytes,4);
    std::fprintf(stderr,"[config] service registered id=%u key=0x%016llX bytes=%llu\n",
        id,(unsigned long long)key,(unsigned long long)(copy ? size : 0));
    return CELL_OK;
}
extern "C" int32_t ps3_native_config_unregister(uint32_t config,uint32_t id) {
    std::lock_guard lock(mutex);
    if (!owns(config)) return int32_t(CELL_ESRCH);
    const auto found=services.find(id);
    if (found==services.end() || found->second.config!=config) return int32_t(CELL_ESRCH);
    try { notify_all(id,found->second,false); }
    catch (const std::bad_alloc&) { blocked("service removal notification allocation failed"); }
    services.erase(found);return CELL_OK;
}
extern "C" int32_t ps3_native_config_get_event(uint32_t config,uint32_t id,uint64_t output,uint64_t size) {
    std::lock_guard lock(mutex);
    if (!owns(config)) return int32_t(CELL_ESRCH);
    auto found=events.find(id);
    if (found==events.end() || found->second.config!=config) return int32_t(CELL_ESRCH);
    // 0x9729C -> 0x9B610 removes the event before serialization, including
    // failed size/copy attempts. Never replay a consumed notification.
    auto bytes=std::move(found->second.bytes);events.erase(found);
    if (size<bytes.size()) return int32_t(CELL_EINVAL);
    const uint32_t header=bytes.size()==24 ? 24 : 40;
    if (output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),header)) return int32_t(CELL_EFAULT);
    // The four alignment bytes have no defined value; preserve guest padding.
    ppu_write_coherent(uint32_t(output),bytes.data(),header==24 ? 24 : 36);
    const auto payload=uint32_t(bytes.size()-header);
    if (payload) {
        if (output+header>UINT32_MAX || payload>UINT64_C(0x100000000)-output-header ||
            !ps3_native_guest_range_backed(uint32_t(output+header),payload)) return int32_t(CELL_EFAULT);
        ppu_write_coherent(uint32_t(output+header),bytes.data()+header,payload);
    }
    return CELL_OK;
}
