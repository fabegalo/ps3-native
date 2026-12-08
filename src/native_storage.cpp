#include "native_storage.h"
#include "native_fat.h"
#include <memory>
#include <filesystem>
#include <vector>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <map>
#include <set>
#include <cerrno>
#include <sys/stat.h>
#include "ps3emu/error_codes.h"
#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/statvfs.h>
#ifdef __linux__
#include <sys/syscall.h>
#include <linux/fs.h>
#endif
#endif

extern "C" [[noreturn]] void ps3_native_stop(void);
extern "C" uint64_t ps3_native_host_logical_sector(const char*);
extern "C" void ps3_native_diagnostic_pause(const void*,const char*,uint64_t);
extern "C" int ppu_process_control_at_least(uint64_t);
extern "C" uint64_t guest_process_current(void);
extern "C" const char* cellGame_get_title_id(void);
extern "C" int cellGameDataIdentityHost(const char*,const char*);
extern "C" uint64_t sys_event_queue_generation(uint32_t);
extern "C" uint64_t sys_event_queue_owned_generation(uint32_t);
extern "C" int32_t sys_event_queue_push_generation(uint32_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t);
extern "C" int ps3_native_guest_range_backed(uint32_t,uint32_t);
extern "C" void ppu_write_coherent(uint32_t,const void*,uint32_t);
extern "C" void ps3_native_config_storage_publish(uint64_t,int);
extern "C" void ps3_native_config_storage_watch(void (*)(uint64_t,bool));
extern "C" void ps3_vfs_ps3game_fallback(char*,size_t);
namespace storage {
namespace fs=std::filesystem;
// Logical GameOS device identities; directory backing provides file access,
// never a fabricated disk geometry or a sector-addressable image.
constexpr uint64_t hdd=UINT64_C(0x0101000000000007),flash=UINT64_C(0x0100000000000001),disc=UINT64_C(0x0101000000000006);
struct Mount { std::string name;fs::path root;uint64_t device;bool readonly;uint64_t generation; std::shared_ptr<native_fat::Volume> volume; };
std::mutex catalog_mutex,medium_mutex;
std::vector<Mount> mounts;
uint64_t generation=0;
struct CacheMount { fs::path base,root;std::string id;uint64_t owner=0; } cache_mount;
std::mutex cache_operation;
std::map<uint64_t,fs::path> content_roots;
fs::path writable_content_root(const char* guest) {
    if(!guest) return {};
    const auto grant=content_roots.find(guest_process_current());
    if(grant==content_roots.end()) return {};
    for(const auto& mount:mounts) if(mount.name=="/dev_hdd0" && !mount.readonly) {
        const auto relative=grant->second.lexically_relative(mount.root);
        if(relative.empty() || *relative.begin()=="..") return {};
        const auto prefix=std::string("/dev_hdd0/")+relative.generic_string();
        if(!strncmp(guest,prefix.c_str(),prefix.size()) && guest[prefix.size()]=='/') return grant->second;
    }
    return {};
}
fs::path base;
std::map<uint32_t,uint64_t> medium_queues;
uint32_t medium_source=0;
std::vector<uint64_t> devices_locked() {
    std::set<uint64_t> devices;
    for(const auto& mount:mounts) if(mount.device) devices.insert(mount.device);
    return {devices.begin(),devices.end()};
}
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] storage device: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
fs::path environment(const char* key) {
#ifdef _WIN32
    const std::wstring wide(key,key+strlen(key));
    const auto* value=_wgetenv(wide.c_str());
    return value ? fs::path(value) : fs::path();
#else
    const auto* value=getenv(key);
    return value ? fs::u8path(value) : fs::path();
#endif
}
bool contains(const fs::path& root,const fs::path& path) {
    auto at=path.begin();
    for(const auto& part:root) if(at==path.end() || *at++!=part) return false;
    return true;
}
void refresh(const char* fallback) {
    std::lock_guard lock(catalog_mutex);
    std::vector<Mount> next;
    const auto add=[&](const char* guest,fs::path root,uint64_t device,bool readonly) {
        if(root.empty()) return;
        std::error_code error;
        if(!fs::exists(root,error) && (!error || error==std::errc::no_such_file_or_directory)) return;
        root=fs::canonical(root,error);
        if(error || !fs::is_directory(root,error) || error) blocked("configured backing is unavailable");
        next.push_back(Mount{guest,std::move(root),device,readonly,0});
    };
    add("/dev_hdd0",environment("PS3_HDD0_ROOT"),hdd,false);
    auto cache_root=environment("PS3_HDD1_ROOT");
    if(!cache_mount.root.empty()) {
        std::error_code error;
        const auto selected=fs::weakly_canonical(cache_mount.root,error);
        if(cache_root!=cache_mount.base || error || !contains(fs::weakly_canonical(cache_mount.base),selected))
            blocked("cache backing moved outside its session root");
        cache_root=selected;
    }
    add("/dev_hdd1",cache_root,hdd,false);
    add("/dev_flash2",environment("PS3_FLASH2_ROOT"),flash,false);
    add("/dev_flash3",environment("PS3_FLASH3_ROOT"),flash,false);
    for(auto& mount:next) if(mount.name=="/dev_flash2" || mount.name=="/dev_flash3") {
        const auto image=environment(mount.name=="/dev_flash2" ? "PS3_FLASH2_VOLUME" : "PS3_FLASH3_VOLUME");
        if(image.empty()) continue;
        const auto* profile=getenv("PS3_STORAGE_PROFILE");
        if(!profile || strcmp(profile,"virtual-fat16-v1")) blocked("volume images require the explicit virtual storage profile");
        std::error_code error;const auto parent=fs::canonical(image.parent_path(),error);
        if(error || parent!=mount.root.parent_path() || image.filename()!=fs::path(mount.name.substr(1)+".fat"))
            blocked("volume image is outside its owned session state");
        const auto resolved=parent/image.filename();
        for(const auto& old:mounts) if(old.name==mount.name && old.root==resolved) mount.volume=old.volume;
        mount.root=resolved;
        if(!mount.volume) mount.volume=std::make_shared<native_fat::Volume>(resolved);
    }
    add("/dev_flash",environment("PS3_DEV_FLASH"),flash,true);
    auto configured=environment("PS3_VFS_ROOT");
    if(!configured.empty()) base=configured;
    if(base.empty() && fallback && *fallback) base=fs::u8path(fallback);
    if(!base.empty()) {
        add("/app_home",base,0,true);add("/host_root",base,0,true);
        const auto* profile=getenv("PS3_VFS_DISC");
        if(!profile || !strcmp(profile,"present")) add("/dev_bdvd",base,disc,true);
        else if(strcmp(profile,"none")) blocked("disc presence profile requires audit");
    }
    bool changed=next.size()!=mounts.size();
    for(size_t i=0;!changed && i<next.size();++i)
        changed=next[i].name!=mounts[i].name || next[i].root!=mounts[i].root;
    if(!changed) return;
    if(generation==UINT64_MAX) blocked("mount generation exhausted");
    ++generation;
    std::set<uint64_t> old_devices,new_devices,altered;
    for(const auto& m:mounts) if(m.device) old_devices.insert(m.device);
    for(auto& m:next) {
        if(m.device) new_devices.insert(m.device);
        m.generation=generation;
        for(const auto& old:mounts) if(old.name==m.name && old.root!=m.root && m.device) {
            // Selecting a cache view does not detach the underlying HDD.
            const bool cache_view=m.name=="/dev_hdd1" && !cache_mount.root.empty() &&
                old.root==fs::weakly_canonical(cache_mount.base) && m.root==cache_mount.root;
            if(!cache_view) altered.insert(m.device);
        }
    }
    mounts=std::move(next);
    // Lock order: catalog -> config -> medium; consumers never query the catalog.
    for(auto device:old_devices) if(!new_devices.count(device) || altered.count(device)) ps3_native_config_storage_publish(device,0);
    for(auto device:new_devices) if(!old_devices.count(device) || altered.count(device)) ps3_native_config_storage_publish(device,1);
}
std::pair<std::shared_ptr<native_fat::Volume>,std::string> volume(const char* guest) {
    refresh(nullptr);std::lock_guard lock(catalog_mutex);
    if(guest) for(const auto& mount:mounts) if(mount.volume && !strncmp(guest,mount.name.c_str(),mount.name.size()) &&
        (!guest[mount.name.size()] || guest[mount.name.size()]=='/')) return {mount.volume,guest+mount.name.size()};
    return {};
}
struct Directory { std::shared_ptr<native_fat::Volume> volume;std::string path;uint32_t cursor=0; };
struct File { std::shared_ptr<native_fat::Volume> volume;uint32_t entry,flags;uint64_t position=0; };
void stat_bytes(const native_fat::Stat& stat,uint8_t* output) {
    const auto put=[&](unsigned at,uint64_t value,unsigned length) { for(unsigned i=0;i<length;++i) output[at+i]=uint8_t(value>>(8*(length-i-1))); };
    put(0,stat.mode,4);put(4,stat.uid,4);put(8,stat.gid,4);put(12,stat.atime,8);put(20,stat.mtime,8);put(28,stat.ctime,8);put(36,stat.size,8);put(44,stat.block,8);
}
void medium_change(uint64_t device,bool registered) {
    std::lock_guard lock(medium_mutex);
    for(auto it=medium_queues.begin();it!=medium_queues.end();) {
        if(sys_event_queue_generation(it->first)!=it->second) { it=medium_queues.erase(it);continue; }
        // 0x27DFF0/0x27DFD4 -> 0x27DE40: kind, zero, service user ID.
        // 0x2B4CC uses the full internal port pointer; 612 copies its low word.
        const auto result=sys_event_queue_push_generation(it->first,it->second,UINT64_C(0x8000000000000000)|medium_source,
            registered ? 0x101 : 0x102,0,device);
        if(result) blocked("medium notification delivery requires verified backpressure");
        ++it;
    }
}
}
extern "C" int ps3_native_storage_translate(const char* guest,char* out,size_t capacity,const char* fallback) try {
    if(!guest || !out || !capacity) return 0;
    storage::refresh(fallback);
    std::lock_guard lock(storage::catalog_mutex);
    for(const auto& mount:storage::mounts) {
        const size_t width=mount.name.size();
        if(strncmp(guest,mount.name.c_str(),width) || (guest[width] && guest[width]!='/')) continue;
        if(mount.volume) {
            std::fprintf(stderr,"[storage] unsupported FAT path operation '%s'\n",guest);
            storage::blocked("FAT path requires an implemented image operation; host directory fallback is forbidden");
        }
        const char* relative=guest+width+(guest[width]=='/');
        const auto path=*relative ? (mount.root/std::filesystem::u8path(relative)).lexically_normal() : mount.root;
        std::error_code error;
        const auto resolved=std::filesystem::weakly_canonical(path,error);
        if(error || !storage::contains(mount.root,resolved)) storage::blocked("path escapes its mount backing");
        const auto text=path.u8string();
        if(text.size()>=capacity) storage::blocked("translated path exceeds output buffer");
        memcpy(out,text.data(),text.size());out[text.size()]=0;
        if(mount.readonly && mount.device!=storage::flash) {
            ps3_vfs_ps3game_fallback(out,capacity);
            const auto projected=std::filesystem::weakly_canonical(std::filesystem::u8path(out),error);
            if(error || !storage::contains(mount.root,projected)) storage::blocked("content projection escapes its mount backing");
        }
        return 1;
    }
    if(!strncmp(guest,"/dev_hdd",8) || !strncmp(guest,"/dev_flash",10) || !strncmp(guest,"/dev_bdvd",9))
        storage::blocked("requested device has no configured mount");
    return 0;
} catch(const std::exception&) { storage::blocked("host error while resolving a device mount"); }
extern "C" int ps3_native_storage_volume_path(const char* guest) try {
    return storage::volume(guest).first ? 1 : 0;
} catch(const std::exception& e) { storage::blocked(e.what()); }
namespace storage {
struct Allocation { uint64_t sector=0,available=0,total=0;uint32_t unit=0; };
static int32_t measure_allocation(const char* guest,Allocation& out) {
    if(storage::volume(guest).first) storage::blocked("FAT free allocation query requires implementation");
    char translated[1100];
    if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return int32_t(CELL_ENOENT);
    const auto path=std::filesystem::u8path(translated);
    std::error_code error;const auto status=std::filesystem::status(path,error);
    if(error==std::errc::no_such_file_or_directory || (!error && !std::filesystem::exists(status))) return int32_t(CELL_ENOENT);
    if(error==std::errc::permission_denied) return int32_t(CELL_EACCES);
    if(error) return int32_t(CELL_EIO);
    uint64_t bytes,blocks,total_blocks;
#ifdef _WIN32
    wchar_t volume[MAX_PATH];DWORD sectors,sector_bytes,free_clusters,total;
    if(!GetVolumePathNameW(path.c_str(),volume,MAX_PATH) ||
       !GetDiskFreeSpaceW(volume,&sectors,&sector_bytes,&free_clusters,&total)) return int32_t(CELL_EIO);
    out.sector=sector_bytes;bytes=uint64_t(sectors)*sector_bytes;blocks=free_clusters;total_blocks=total;
#else
    struct statvfs measured{};
    if(statvfs(path.c_str(),&measured)) return int32_t(errno==EACCES?CELL_EACCES:CELL_EIO);
    bytes=measured.f_frsize;blocks=measured.f_bavail;total_blocks=measured.f_blocks;
    out.sector=ps3_native_host_logical_sector(path.c_str());
#endif
    if(!bytes || bytes>UINT32_MAX) storage::blocked("host filesystem allocation unit exceeds the guest field");
    out.unit=uint32_t(bytes);out.available=blocks;out.total=total_blocks;return 0;
}
}
extern "C" int32_t ps3_native_storage_free_size(const char* guest,uint32_t* unit,uint64_t* available) try {
    if(!guest || !unit || !available) return int32_t(CELL_EFAULT);
    storage::Allocation measured;const auto status=storage::measure_allocation(guest,measured);
    if(status) return status;
    *unit=measured.unit;*available=measured.available;return 0;
} catch(const std::exception&) { storage::blocked("host error while measuring free allocation units"); }
extern "C" int32_t ps3_native_storage_geometry(const char* guest,uint64_t* sector,uint64_t* allocation,uint64_t* logical) try {
    if(!guest || !sector || !allocation || !logical) return int32_t(CELL_EFAULT);
    const auto hdd=[](const char* path,const char* prefix) { return !std::strncmp(path,prefix,9) && (!path[9] || path[9]=='/'); };
    if(!hdd(guest,"/dev_hdd0") && !hdd(guest,"/dev_hdd1")) storage::blocked("block geometry outside native directory HDD mounts requires audit");
    storage::Allocation measured;const auto status=storage::measure_allocation(guest,measured);
    if(status) return status;
    if(!measured.sector) storage::blocked("host logical sector size is unavailable on this platform");
    // 4.93: backend getter +0x58 -> mount +0x18 -> sys_fs_get_block_size's third output.
    *sector=measured.sector;*allocation=measured.unit;*logical=measured.sector;
    std::fprintf(stderr,"[storage] native virtual geometry '%s' sector=%llu allocation=%u logical=%llu\n",guest,
        (unsigned long long)measured.sector,measured.unit,(unsigned long long)measured.sector);
    return 0;
} catch(const std::exception&) { storage::blocked("host error while measuring block geometry"); }
extern "C" int32_t ps3_native_storage_disk_free(const char* guest,uint64_t* capacity,uint64_t* available) try {
    if(!guest || !capacity || !available) return int32_t(CELL_EFAULT);
    if(std::strcmp(guest,"/dev_hdd0") && std::strcmp(guest,"/dev_hdd1")) storage::blocked("native disk space query requires an audited HDD mount name");
    storage::Allocation measured;const auto result=storage::measure_allocation(guest,measured);
    if(result) return result;
    if(measured.total>UINT64_MAX/measured.unit || measured.available>measured.total) storage::blocked("host allocation counts exceed the guest disk space contract");
    // FAT 4.93 0x1E143C..0x1E1458: capacity=(used+free)*unit; available=free*unit.
    *capacity=measured.total*measured.unit;*available=measured.available*measured.unit;
    std::fprintf(stderr,"[storage] native virtual disk '%s' capacity=%llu available=%llu\n",guest,(unsigned long long)*capacity,(unsigned long long)*available);
    return 0;
} catch(const std::exception&) { storage::blocked("host error while measuring disk space"); }
extern "C" int32_t ps3_native_storage_volume_stat(const char* guest,uint8_t* output) try {
    const auto [volume,path]=storage::volume(guest);
    if(!volume) storage::blocked("FAT stat without a volume binding");
    storage::stat_bytes(volume->stat(path),output);
    return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_opendir(const char* guest,void** out) try {
    const auto [volume,path]=storage::volume(guest);if(!volume) storage::blocked("FAT opendir without a volume");
    volume->directory(path);*out=new storage::Directory{volume,path,0};return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_readdir(void* token,uint8_t* output,uint64_t* count) try {
    auto& dir=*static_cast<storage::Directory*>(token);
    *count=dir.volume->readdir(dir.path,dir.cursor,output) ? 258 : 0;return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" void ps3_native_storage_volume_closedir(void* token) { delete static_cast<storage::Directory*>(token); }
extern "C" int32_t ps3_native_storage_volume_read(void* token,void* output,uint32_t requested,uint32_t* count) try {
    auto& file=*static_cast<storage::File*>(token);*count=0;
    if((file.flags&3)==1) return int32_t(CELL_EBADF);
    *count=file.volume->read(file.entry,file.position,output,requested);file.position+=*count;return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_write(void* token,const void* input,uint32_t requested,uint32_t* count) try {
    auto& file=*static_cast<storage::File*>(token);*count=0;
    if(!(file.flags&3)) return int32_t(CELL_EBADF);
    *count=file.volume->write(file.entry,file.position,input,requested);file.position+=*count;return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_seek(void* token,int64_t offset,uint32_t origin,uint64_t* result) try {
    auto& file=*static_cast<storage::File*>(token);
    if(origin>2) return int32_t(CELL_EINVAL);
    const auto base=origin==0 ? 0 : origin==1 ? file.position : file.volume->size(file.entry);
    uint64_t position;
    if(offset<0) { const auto magnitude=uint64_t(-(offset+1))+1;if(magnitude>base) return int32_t(CELL_EINVAL);position=base-magnitude; }
    else { if(uint64_t(offset)>uint64_t(INT64_MAX)-base) return int32_t(CELL_EINVAL);position=base+uint64_t(offset); }
    *result=file.position=position;return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_fstat(void* token,uint8_t* output) try {
    auto& file=*static_cast<storage::File*>(token);storage::stat_bytes(file.volume->fstat(file.entry),output);return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_sync(void* token) try {
    static_cast<storage::File*>(token)->volume->sync();return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" void ps3_native_storage_volume_close(void* token) { delete static_cast<storage::File*>(token); }
extern "C" int32_t ps3_native_storage_medium(uint32_t device,uint32_t queue,uint64_t output) try {
    // 4.93 0x27C4B0 uses the root control predicate before object lookup.
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return int32_t(CELL_EPERM);
    if(device) return int32_t(CELL_ESRCH); // No raw device handles can be opened yet.
    storage::refresh(nullptr);
    // LV2 0x27F7EC resolves the queue in the calling process's object namespace.
    const auto epoch=sys_event_queue_owned_generation(queue);
    if(!epoch) return int32_t(CELL_ESRCH);
    uint32_t source;
    {
        std::lock_guard lock(storage::medium_mutex);
        if(!storage::medium_source) storage::medium_source=0x2C000020; // Aligned opaque kernel-port identity, not a hardware address.
        storage::medium_queues[queue]=epoch;source=storage::medium_source;
    }
    ps3_native_config_storage_watch(storage::medium_change);
    // The original queue binding precedes copyout, including a failed copy.
    if(output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),4)) return int32_t(CELL_EFAULT);
    const uint8_t bytes[]={uint8_t(source>>24),uint8_t(source>>16),uint8_t(source>>8),uint8_t(source)};
    ppu_write_coherent(uint32_t(output),bytes,4);
    return CELL_OK;
} catch(const std::bad_alloc&) { storage::blocked("medium context allocation failed"); }
extern "C" int32_t ps3_native_storage_configuration(uint64_t revision_output,uint64_t count_output) try {
    // LV2 4.93 0x27BA40: root check, locked snapshot, then two ordered copyouts.
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return int32_t(CELL_EPERM);
    storage::refresh(nullptr);
    uint32_t revision,count;
    {
        std::lock_guard lock(storage::catalog_mutex);
        if(storage::generation>UINT32_MAX) storage::blocked("device list revision exhausted");
        revision=uint32_t(storage::generation);count=uint32_t(storage::devices_locked().size());
    }
    const auto copy=[&](uint64_t address,uint32_t value) {
        if(address>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(address),4)) return false;
        const uint8_t bytes[]={uint8_t(value>>24),uint8_t(value>>16),uint8_t(value>>8),uint8_t(value)};
        ppu_write_coherent(uint32_t(address),bytes,4);return true;
    };
    if(!copy(revision_output,revision) || !copy(count_output,count)) return int32_t(CELL_EFAULT);
    return CELL_OK;
} catch(const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
extern "C" int32_t ps3_native_storage_device_list(uint32_t revision,uint32_t first,uint32_t count,uint64_t output) try {
    // 0x27B8DC -> 0x278D5C: root, allocation, revision/range, then copyout.
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return int32_t(CELL_EPERM);
    // shortcut: lists above 4096 IDs stop until kernel allocation accounting is modeled.
    if(count>4096) storage::blocked("device list allocation requires modeled kernel capacity");
    std::vector<uint8_t> bytes(size_t(count)*8);
    storage::refresh(nullptr);
    {
        std::lock_guard lock(storage::catalog_mutex);
        if(storage::generation>UINT32_MAX) storage::blocked("device list revision exhausted");
        const auto devices=storage::devices_locked();
        if(revision!=uint32_t(storage::generation) || !count || uint64_t(first)+count>devices.size())
            return int32_t(CELL_EINVAL); // 0x27CFE8 maps both -5 and -2 to EINVAL.
        // Only publish actual catalog identities; directory names do not imply partitions.
        for(uint32_t i=0;i<count;++i) for(unsigned b=0;b<8;++b)
            bytes[size_t(i)*8+b]=uint8_t(devices[first+i]>>(56-b*8));
    }
    if(output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),uint32_t(bytes.size())))
        return int32_t(CELL_EFAULT);
    ppu_write_coherent(uint32_t(output),bytes.data(),uint32_t(bytes.size()));return CELL_OK;
} catch(const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
extern "C" int32_t ps3_native_storage_info(uint64_t device,uint64_t output) {
    // 4.93 0x27B6A8 checks root before lookup, and copies 64 bytes only on success.
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return int32_t(CELL_EPERM);
    storage::refresh(nullptr);
    const uint64_t parent=device&UINT64_C(0xFFFFFF00FFFFFFFF);
    bool found=false;
    {
        std::lock_guard lock(storage::catalog_mutex);
        for(const auto& mount:storage::mounts) if(mount.device && mount.device==parent) found=true;
    }
    // 0x279B00 returns -5 for an absent controller; 0x27CFE8 maps it to EINVAL.
    if(!found) return int32_t(CELL_EINVAL);
    ps3_native_diagnostic_pause(nullptr,"storage-info",device);
    std::fprintf(stderr,"[native-blocked] storage info device=0x%016llX output=0x%llX: directory backing has no verified 64-byte block-device metadata; output remains untouched\n",
        (unsigned long long)device,(unsigned long long)output);
    std::fflush(stderr);ps3_native_stop();
}
namespace storage {
#ifdef _WIN32
bool private_directory(const fs::path& path) {
    PSECURITY_DESCRIPTOR descriptor=nullptr;PSID owner=nullptr;PACL acl=nullptr;
    if(GetNamedSecurityInfoW(path.c_str(),SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,
            &owner,nullptr,&acl,nullptr,&descriptor)!=ERROR_SUCCESS) return false;
    SECURITY_DESCRIPTOR_CONTROL control=0;DWORD revision=0;void* entry=nullptr;
    bool result=GetSecurityDescriptorControl(descriptor,&control,&revision) && (control&SE_DACL_PROTECTED) &&
        owner && acl && acl->AceCount==1 && GetAce(acl,0,&entry);
    if(result) {
        const auto* ace=static_cast<const ACCESS_ALLOWED_ACE*>(entry);
        result=ace->Header.AceType==ACCESS_ALLOWED_ACE_TYPE && !(ace->Header.AceFlags&INHERIT_ONLY_ACE) &&
            (ace->Mask&FILE_ALL_ACCESS)==FILE_ALL_ACCESS && EqualSid(owner,(PSID)&ace->SidStart);
    }
    LocalFree(descriptor);return result;
}
#endif
}
extern "C" int ps3_native_storage_directory_mode(const char* guest,uint32_t* mode) try {
    char translated[1100];
    if(!mode || !ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return 0;
    const auto path=std::filesystem::u8path(translated);
    if(!std::filesystem::is_directory(path)) return 0;
#ifdef _WIN32
    if(!storage::private_directory(path)) return 0;
    *mode=0700;
#else
    struct stat info{};
    if(stat(path.c_str(),&info) || !S_ISDIR(info.st_mode)) return 0;
    *mode=info.st_mode&0777;
#endif
    return 1;
} catch(const std::exception&) { storage::blocked("directory permission query failed"); }
static int32_t storage_mkdir(const char* guest,uint32_t mode,bool system_cache) try {
    if(system_cache && (!guest || (std::strcmp(guest,"/dev_hdd1/caches") && std::strncmp(guest,"/dev_hdd1/caches/",17))))
        storage::blocked("cache service directory is outside its namespace");
    if(const auto [volume,path]=storage::volume(guest);volume) {
        if(!system_cache && !ppu_process_control_at_least(UINT64_C(0x4000000000000000))) storage::blocked("FAT mkdir caller rights require audit");
        volume->mkdir(path,mode);std::fprintf(stderr,"[storage] virtual FAT mkdir '%s' mode=%o\n",guest,mode);return CELL_OK;
    }
    if(!guest || guest[0]!='/') return int32_t(CELL_ENOENT);
    if(strpbrk(guest,"\\:") || strlen(guest)>=1024) storage::blocked("mkdir path syntax/length requires audit");
    for(const auto& part:std::filesystem::u8path(guest)) if(part=="..") storage::blocked("mkdir parent traversal");
    char translated[1100];
    if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return int32_t(CELL_ENOTMOUNTED);
    const auto path=std::filesystem::u8path(translated);
    std::filesystem::path root;bool own_cache=false,own_content=false;
    {
        std::lock_guard lock(storage::catalog_mutex);
        own_content=!storage::writable_content_root(guest).empty();
        for(const auto& mount:storage::mounts) if(!strncmp(guest,mount.name.c_str(),mount.name.size()) &&
                (!guest[mount.name.size()] || guest[mount.name.size()]=='/')) {
            if(mount.readonly) return int32_t(CELL_EROFS);
            root=mount.root;
            own_cache=mount.name=="/dev_hdd1" && !storage::cache_mount.root.empty() &&
                mount.root==storage::cache_mount.root && storage::cache_mount.owner==guest_process_current();
            break;
        }
    }
    if(root.empty()) storage::blocked("mkdir has no writable mount authority");
    // The utility cache is writable by its mounting process (4.93 mkdir 0x1966C4 -> FAT 0x1D2174).
    if(!system_cache && !own_cache && !own_content && !ppu_process_control_at_least(UINT64_C(0x4000000000000000))) storage::blocked("mkdir caller write rights require audit");
    // The existing adapter ignored mode; only the verified owner-private contract is enabled.
    if(mode!=0700) storage::blocked("mkdir mode requires a verified permission mapping");
    auto current=root;const auto relative=path.lexically_relative(root);
    if(relative.empty() || relative==".") return int32_t(CELL_EEXIST);
    for(const auto& component:relative) {
        if(component==".." || component=="." || component.empty()) storage::blocked("mkdir invalid path component");
        current/=component;std::error_code error;
        const auto status=std::filesystem::symlink_status(current,error);
        if(error && error!=std::errc::no_such_file_or_directory) storage::blocked("mkdir path inspection failed");
        if(std::filesystem::is_symlink(status)) storage::blocked("mkdir path contains a link");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(current.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT)) storage::blocked("mkdir path contains a reparse point");
#endif
        if(current==path) {
            if(std::filesystem::exists(status)) return int32_t(CELL_EEXIST);
        } else if(!std::filesystem::exists(status)) return int32_t(CELL_ENOENT);
        else if(!std::filesystem::is_directory(status)) return int32_t(CELL_ENOTDIR);
    }
#ifdef _WIN32
    HANDLE token=nullptr;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) storage::blocked("mkdir cannot read host owner");
    DWORD length=0;GetTokenInformation(token,TokenUser,nullptr,0,&length);
    std::vector<uint8_t> user(length);
    const bool read=length && GetTokenInformation(token,TokenUser,user.data(),length,&length);
    CloseHandle(token);
    if(!read) storage::blocked("mkdir cannot read host owner SID");
    const auto sid=reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;
    std::vector<uint8_t> bytes(sizeof(ACL)+sizeof(ACCESS_ALLOWED_ACE)-sizeof(DWORD)+GetLengthSid(sid));
    const auto acl=reinterpret_cast<PACL>(bytes.data());SECURITY_DESCRIPTOR descriptor{};
    if(!InitializeAcl(acl,(DWORD)bytes.size(),ACL_REVISION) ||
       !AddAccessAllowedAceEx(acl,ACL_REVISION,CONTAINER_INHERIT_ACE|OBJECT_INHERIT_ACE,FILE_ALL_ACCESS,sid) ||
       !InitializeSecurityDescriptor(&descriptor,SECURITY_DESCRIPTOR_REVISION) ||
       !SetSecurityDescriptorOwner(&descriptor,sid,FALSE) || !SetSecurityDescriptorDacl(&descriptor,TRUE,acl,FALSE) ||
       !SetSecurityDescriptorControl(&descriptor,SE_DACL_PROTECTED,SE_DACL_PROTECTED)) storage::blocked("mkdir cannot represent mode 0700");
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES),&descriptor,FALSE};
    if(!CreateDirectoryW(path.c_str(),&attributes)) {
        switch(GetLastError()) {
        case ERROR_ALREADY_EXISTS:case ERROR_FILE_EXISTS:return int32_t(CELL_EEXIST);
        case ERROR_PATH_NOT_FOUND:return int32_t(CELL_ENOENT);
        case ERROR_ACCESS_DENIED:return int32_t(CELL_EACCES);
        case ERROR_DISK_FULL:return int32_t(CELL_ENOSPC);
        default:storage::blocked("host mkdir error requires audit");
        }
    }
    if(!storage::private_directory(path)) storage::blocked("host filesystem did not preserve mkdir permissions");
#else
    if(mkdir(path.c_str(),0700)) {
        switch(errno) {
        case EEXIST:return int32_t(CELL_EEXIST);
        case ENOENT:return int32_t(CELL_ENOENT);
        case ENOTDIR:return int32_t(CELL_ENOTDIR);
        case EACCES:return int32_t(CELL_EACCES);
        case ENOSPC:return int32_t(CELL_ENOSPC);
        case EROFS:return int32_t(CELL_EROFS);
        default:storage::blocked("host mkdir error requires audit");
        }
    }
    struct stat info{};
    if(stat(path.c_str(),&info) || (info.st_mode&0777)!=0700) storage::blocked("host umask changed mkdir permissions");
#endif
    std::fprintf(stderr,"[storage] mkdir '%s' mode=0700\n",guest);return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_mkdir(const char* guest,uint32_t mode) {
    return storage_mkdir(guest,mode,false);
}
static int32_t storage_remove(const char* guest,bool directory) try {
    std::lock_guard operation(storage::cache_operation);
    if(storage::volume(guest).first) storage::blocked("FAT remove requires an implemented image operation");
    if(!guest || guest[0]!='/') return int32_t(CELL_ENOENT);
    if(strpbrk(guest,"\\:") || strlen(guest)>=1024) storage::blocked("remove path syntax/length requires audit");
    for(const auto& part:std::filesystem::u8path(guest))
        if(part==".." || part==".") storage::blocked("remove path traversal");
    char translated[1100];
    if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return int32_t(CELL_ENOTMOUNTED);
    const auto path=std::filesystem::u8path(translated);
    std::filesystem::path root,content;bool own_cache=false;
    {
        std::lock_guard lock(storage::catalog_mutex);
        content=storage::writable_content_root(guest);
        for(const auto& mount:storage::mounts) if(!strncmp(guest,mount.name.c_str(),mount.name.size()) &&
                (!guest[mount.name.size()] || guest[mount.name.size()]=='/')) {
            if(mount.readonly) return int32_t(CELL_EROFS);
            root=mount.root;
            own_cache=mount.name=="/dev_hdd1" && root==storage::cache_mount.root &&
                storage::cache_mount.owner==guest_process_current();
            break;
        }
    }
    if(root.empty()) storage::blocked("remove has no writable mount authority");
    if(!own_cache && content.empty() && !ppu_process_control_at_least(UINT64_C(0x4000000000000000)))
        storage::blocked("remove caller write rights require audit");
    if(!content.empty()) root=content;
    const auto relative=path.lexically_relative(root);
    if(relative.empty() || relative==".") storage::blocked("remove mount/content root lifecycle requires audit");
    auto current=root;
    for(const auto& part:relative) {
        if(part==".." || part=="." || part.empty()) storage::blocked("remove invalid path component");
        current/=part;std::error_code error;
        const auto status=std::filesystem::symlink_status(current,error);
        if(error==std::errc::no_such_file_or_directory || (!error && !std::filesystem::exists(status))) return int32_t(CELL_ENOENT);
        if(error==std::errc::not_a_directory) return int32_t(CELL_ENOTDIR);
        if(error==std::errc::permission_denied) return int32_t(CELL_EACCES);
        if(error) storage::blocked("remove path inspection failed");
        if(std::filesystem::is_symlink(status)) storage::blocked("remove path contains a link");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(current.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT))
            storage::blocked("remove path contains a reparse point");
#endif
        if(current!=path || directory) {
            if(!std::filesystem::is_directory(status)) return int32_t(CELL_ENOTDIR);
        } else {
            if(std::filesystem::is_directory(status)) return int32_t(CELL_EISDIR);
            if(!std::filesystem::is_regular_file(status)) storage::blocked("remove file type requires audit");
        }
    }
    // Each host operation removes one entry; directory removal rejects concurrent additions.
#ifdef _WIN32
    if(!(directory ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str()))) {
        switch(GetLastError()) {
        case ERROR_DIR_NOT_EMPTY:return int32_t(CELL_ENOTEMPTY);
        case ERROR_FILE_NOT_FOUND:case ERROR_PATH_NOT_FOUND:return int32_t(CELL_ENOENT);
        case ERROR_DIRECTORY:return int32_t(CELL_ENOTDIR);
        case ERROR_ACCESS_DENIED:return int32_t(CELL_EACCES);
        default:storage::blocked("host remove error requires audit");
        }
    }
#else
    if(directory ? rmdir(path.c_str()) : unlink(path.c_str())) {
        switch(errno) {
        case ENOTEMPTY:case EEXIST:return int32_t(CELL_ENOTEMPTY);
        case ENOENT:return int32_t(CELL_ENOENT);
        case ENOTDIR:return int32_t(CELL_ENOTDIR);
        case EISDIR:return int32_t(CELL_EISDIR);
        case EACCES:return int32_t(CELL_EACCES);
        case EROFS:return int32_t(CELL_EROFS);
        default:storage::blocked("host remove error requires audit");
        }
    }
#endif
    std::fprintf(stderr,"[storage] %s '%s'\n",directory?"rmdir":"unlink",guest);return CELL_OK;
} catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_rmdir(const char* guest) { return storage_remove(guest,true); }
extern "C" int32_t ps3_native_storage_unlink(const char* guest) { return storage_remove(guest,false); }
namespace {
bool file_component(const std::string&);
int32_t open_bound_file(const std::filesystem::path&,const std::filesystem::path&,uint32_t,uint32_t,FILE**);
}
extern "C" int32_t ps3_native_storage_open(const char* guest,uint32_t flags,uint32_t mode,FILE** result) try {
    *result=nullptr;
    constexpr char install_namespace[]="/dev_hdd0/.native-install/";
    if(guest && !std::strncmp(guest,install_namespace,sizeof install_namespace-1))
        return ps3_native_install_open(guest,flags,mode,result);
    if(const auto [volume,path]=storage::volume(guest);volume) {
        if((flags&3) && !ppu_process_control_at_least(UINT64_C(0x4000000000000000))) storage::blocked("FAT open caller write rights require audit");
        // This is a backend attachment to the existing kernel FD table, never a stdio stream.
        auto file=std::make_unique<storage::File>();file->volume=volume;file->flags=flags;file->entry=volume->open(path,flags,mode);
        *result=reinterpret_cast<FILE*>(file.release());return CELL_OK;
    }
    std::filesystem::path cache_root;const char* writable_namespace="/dev_hdd1";
    {
        std::lock_guard lock(storage::catalog_mutex);
        if(guest && !std::strncmp(guest,"/dev_hdd1/",10) && !storage::cache_mount.root.empty() &&
           storage::cache_mount.owner==guest_process_current()) cache_root=storage::cache_mount.root;
        if(cache_root.empty()) {
            cache_root=storage::writable_content_root(guest);
            if(!cache_root.empty()) writable_namespace="/dev_hdd0";
        }
    }
    if(!cache_root.empty()) {
        const uint32_t access=flags&3;
        if((flags&~0x6C3u) || access==3) return (int32_t)CELL_EINVAL;
        if(!access || ((flags&0x80) && !(flags&0x40)) || ((flags&0x40) ? mode!=0600 : mode!=0))
            storage::blocked("cache open flags or private mode require audit");
        for(const auto& part:std::filesystem::u8path(guest).lexically_relative(writable_namespace)) {
            const auto text=part.u8string();
            if(!file_component(std::string((const char*)text.data(),text.size()))) storage::blocked("invalid cache file component");
        }
        char translated[1100];
        if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return (int32_t)CELL_ENOTMOUNTED;
        return open_bound_file(cache_root,std::filesystem::u8path(translated),flags,0600,result);
    }
    if(!guest || guest[0]!='/') return int32_t(CELL_ENOENT);
    if(strpbrk(guest,"\\:") || strlen(guest)>=1024) storage::blocked("write open path syntax/length requires audit");
    for(const auto& part:std::filesystem::u8path(guest)) if(part=="..") storage::blocked("write open parent traversal");
    char translated[1100];
    if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return int32_t(CELL_ENOTMOUNTED);
    {
        std::lock_guard lock(storage::catalog_mutex);
        for(const auto& mount:storage::mounts) if(!strncmp(guest,mount.name.c_str(),mount.name.size()) &&
                (!guest[mount.name.size()] || guest[mount.name.size()]=='/')) {
            // Deny a valid write request before requiring a writable backend.
            const auto access=flags&3u;
            if(mount.readonly && !(flags&~0x6C3u) && (access==1 || access==2) &&
               (!(flags&0x80u) || (flags&0x40u))) return int32_t(CELL_EROFS);
            break;
        }
    }
    if((flags!=1 && flags!=2) || mode) {
        std::fprintf(stderr,"[storage] write open '%s' flags=%X mode=%o requires preparation\n",guest,flags,mode);
        ps3_native_diagnostic_pause(nullptr,"storage-open",flags);
        storage::blocked("write open needs verified creation/descriptor binding");
    }
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) storage::blocked("write open caller rights require audit");
    if((flags==1 || flags==2) && !mode) {
        for(auto parent=std::filesystem::u8path(translated).parent_path();!parent.empty();) {
            std::error_code error;const auto status=std::filesystem::status(parent,error);
            if(!error && std::filesystem::exists(status) && !std::filesystem::is_directory(status)) return int32_t(CELL_ENOTDIR);
            const auto next=parent.parent_path();if(next==parent) break;parent=next;
        }
        std::error_code error;const auto status=std::filesystem::status(std::filesystem::u8path(translated),error);
        if(error==std::errc::no_such_file_or_directory || (!error && !std::filesystem::exists(status))) return int32_t(CELL_ENOENT);
        if(error==std::errc::not_a_directory) return int32_t(CELL_ENOTDIR);
        if(error==std::errc::permission_denied) return int32_t(CELL_EACCES);
        if(!error && std::filesystem::is_directory(status)) return int32_t(CELL_EISDIR);
    }
    std::fprintf(stderr,"[storage] write open '%s' flags=%X mode=%o requires preparation\n",guest,flags,mode);
    ps3_native_diagnostic_pause(nullptr,"storage-open",flags);
    storage::blocked("write open needs verified creation/descriptor binding");
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
namespace {
namespace fs = std::filesystem;
constexpr int32_t param = (int32_t)0x8002CB07u, failure = (int32_t)0x8002CB22u;
std::mutex install_lock;
using Fields = std::map<std::string, std::pair<std::string, uint32_t>>;
struct Installation { fs::path root, transaction, data, target; std::string name, guest; Fields fields; uint64_t owner=0; } pending;
[[noreturn]] void stop(const char* reason) {
    std::fprintf(stderr, "[native-blocked] installation: %s\n", reason);
    std::fflush(stderr); ps3_native_stop();
}
bool component(const std::string& name) {
    return !name.empty() && name.size() < 32 && name != "." && name != ".." && name.find_first_of("/\\:") == name.npos;
}
fs::path root_path() {
    char translated[32768];
    if(!ps3_native_storage_translate("/dev_hdd0",translated,sizeof translated,nullptr)) stop("explicit HDD mount missing");
    const auto root=fs::u8path(translated);
    return root;
}
bool contained(const fs::path& root, const fs::path& path) {
    std::error_code ec;
    auto actual = fs::weakly_canonical(path, ec);
    if (ec) stop("cannot resolve HDD path");
    auto i = actual.begin();
    for (const auto& part : root) if (i == actual.end() || *i++ != part) return false;
    return true;
}
FILE* open_file(const fs::path& path, const char* mode) {
#ifdef _WIN32
    return _wfopen(path.c_str(), !std::strcmp(mode, "rb") ? L"rb" : L"wbx");
#else
    return std::fopen(path.c_str(), mode);
#endif
}
std::vector<uint8_t> read_file(const fs::path& path) {
    FILE* f = open_file(path, "rb");
    if (!f) stop("cannot read recovery metadata");
    std::vector<uint8_t> bytes(4096);
    auto n = std::fread(bytes.data(), 1, bytes.size(), f);
    const bool failed = std::ferror(f) || !std::feof(f);
    std::fclose(f);
    if (failed) stop("invalid or oversized recovery metadata");
    bytes.resize(n); return bytes;
}
void write_new(const fs::path& path, const std::vector<uint8_t>& bytes) {
    FILE* f = open_file(path, "wbx");
    if (!f) stop("cannot create exclusive metadata file");
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size() && !std::fflush(f);
#ifdef _WIN32
    ok = ok && !_commit(_fileno(f));
#else
    ok = ok && !fsync(fileno(f));
#endif
    ok = !std::fclose(f) && ok;
    if (!ok) stop("metadata write or synchronization failed");
}
void le16(std::vector<uint8_t>& b, uint16_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
void le32(std::vector<uint8_t>& b, uint32_t v) { le16(b, (uint16_t)v); le16(b, (uint16_t)(v >> 16)); }
std::vector<uint8_t> encode(const Fields& fields) {
    std::vector<uint8_t> keys, values, entries;
    for (const auto& [key, field] : fields) {
        while (values.size() % 4) values.push_back(0);
        const auto length = (uint32_t)field.first.size() + 1;
        le16(entries, (uint16_t)keys.size()); le16(entries, 0x204);
        le32(entries, length); le32(entries, field.second); le32(entries, (uint32_t)values.size());
        keys.insert(keys.end(), key.begin(), key.end()); keys.push_back(0);
        values.insert(values.end(), field.first.begin(), field.first.end()); values.push_back(0);
        values.resize(values.size() + field.second - length);
    }
    while (keys.size() % 4) keys.push_back(0);
    std::vector<uint8_t> result{0,'P','S','F'};
    le32(result, 0x101); le32(result, 20 + (uint32_t)entries.size());
    le32(result, 20 + (uint32_t)entries.size() + (uint32_t)keys.size()); le32(result, (uint32_t)fields.size());
    result.insert(result.end(), entries.begin(), entries.end()); result.insert(result.end(), keys.begin(), keys.end());
    result.insert(result.end(), values.begin(), values.end()); return result;
}
void copy_paths(const std::string& guest, char* info, char* usrdir) {
    if (guest.size() + 8 >= 128) stop("guest installation path exceeds ABI buffer");
    if (info) std::strcpy(info, guest.c_str());
    if (usrdir) std::strcpy(usrdir, (guest + "/USRDIR").c_str());
}
}
extern "C" int ps3_native_install_validate(const char* name) {
    if (!name || !component(name)) return 0;
    auto root = root_path();
    try { return contained(root, root / "game" / fs::u8path(name) / "PARAM.SFO"); }
    catch (const fs::filesystem_error&) { return 0; }
}
extern "C" void ps3_native_storage_content_permit(const char* name) try {
    // The offline content service already validated the game-data metadata before closing its transaction.
    if(!name || !component(name) || !cellGameDataIdentityHost(name,cellGame_get_title_id())) stop("game-data write identity requires audit");
    auto root=root_path();const auto user=root/"game"/fs::u8path(name)/"USRDIR";
    if(!contained(root,user) || !fs::is_directory(user)) stop("permitted game-data directory is missing or escaping");
    for(auto path=user;path!=root;path=path.parent_path()) {
        if(fs::is_symlink(fs::symlink_status(path))) stop("permitted game-data path contains a link");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&FILE_ATTRIBUTE_REPARSE_POINT)) stop("permitted game-data path contains a reparse point");
#endif
    }
    std::lock_guard lock(storage::catalog_mutex);
    storage::content_roots[guest_process_current()]=user;
    std::fprintf(stderr,"[storage] game-data USRDIR writes permitted for process %llu\n",(unsigned long long)guest_process_current());
} catch(const std::exception&) { stop("game-data write permission validation failed"); }
extern "C" int32_t ps3_native_install_create(const char* name, const uint8_t* init, char* info, char* usrdir) try {
    std::lock_guard lock(install_lock);
    if (!name || !component(name) || !init) return param;
    if (!pending.name.empty()) return failure;
    const char* identity = std::getenv("PS3_NATIVE_CONTENT_ID");
    if (!identity || std::strlen(identity) != 64 || std::strspn(identity, "0123456789abcdef") != 64)
        stop("verified content identity missing");
    Installation next;
    next.fields["CATEGORY"] = {"GD", 3};
    struct Input { const char* key; unsigned offset, capacity; };
    for (const auto& input : {Input{"TITLE",0,128}, Input{"TITLE_ID",128,10}, Input{"VERSION",140,6}}) {
        const auto* end = (const uint8_t*)std::memchr(init + input.offset, 0, input.capacity);
        if (!end) return param;
        next.fields[input.key] = {std::string((const char*)init + input.offset, (size_t)(end - init - input.offset)), input.capacity};
    }
    if(next.fields["TITLE_ID"].first!=cellGame_get_title_id()) stop("installation TITLE_ID differs from the verified content identity");
    next.owner=guest_process_current();
    next.root = root_path(); next.name = name;
    const std::string suffix = next.name + '-' + std::string(identity, 16);
    next.transaction = next.root / ".native-install" / suffix;
    next.data = next.transaction / "data";
    next.target = next.root / "game" / fs::u8path(name);
    next.guest = "/dev_hdd0/.native-install/" + suffix + "/data";
    if (!contained(next.root, next.transaction / "owner") || !contained(next.root, next.target)) stop("escaping installation path");
    if (fs::exists(next.target)) stop("existing target requires explicit recovery; preserved unchanged");
    std::string owner = "ps3-native-install-v1\n" + std::string(identity) + '\n';
    auto initial = encode(next.fields);
    std::vector<uint8_t> marker(owner.begin(), owner.end()); marker.insert(marker.end(), initial.begin(), initial.end());
    std::error_code ec;
    fs::create_directories(next.transaction.parent_path(), ec); if (ec) stop("cannot create transaction parent");
    if (fs::create_directory(next.transaction, ec)) write_new(next.transaction / "owner", marker);
    else if (ec || read_file(next.transaction / "owner") != marker) stop("recovery identity or metadata mismatch");
    if (!contained(next.root, next.data / "USRDIR")) stop("escaping recovered installation");
    fs::create_directories(next.data / "USRDIR", ec); if (ec) stop("cannot create installation directory");
    copy_paths(next.guest, info, usrdir);
    pending = std::move(next);
    return 0;
} catch (const fs::filesystem_error&) { stop("host error while staging installation");
}
extern "C" int32_t ps3_native_install_permit(const char* name, char* info, char* usrdir) try {
    std::lock_guard lock(install_lock);
    if (pending.name.empty() || !name || pending.name != name) return failure;
    if(pending.owner!=guest_process_current()) stop("installation belongs to a different process");
    if (!contained(pending.root, pending.data / "PARAM.SFO") || !contained(pending.root, pending.target)) stop("installation path changed");
    uint64_t bytes = 0; unsigned entries = 0;
    for (const auto& entry : fs::recursive_directory_iterator(pending.data)) {
        // shortcut: bounded installation validation; increase only with measured title requirements.
        if (++entries > 200 || fs::is_symlink(entry.symlink_status())) stop("installation entry budget or unsupported link");
        if (!contained(pending.data, entry.path())) stop("escaping staged file");
        if (entry.is_regular_file()) bytes += entry.file_size();
        else if (!entry.is_directory()) stop("unsupported staged file type");
        if (bytes > 1024ull * 1024 * 1024) stop("installation exceeds 1 GiB validation budget");
    }
    auto sfo = pending.data / "PARAM.SFO";
    auto encoded = encode(pending.fields);
    if (fs::exists(sfo)) { if (read_file(sfo) != encoded) stop("staged PARAM.SFO differs; preserved unchanged"); }
    else write_new(sfo, encoded);
    std::error_code ec;
    fs::create_directories(pending.target.parent_path(), ec); if (ec) stop("cannot create game-data parent");
#ifdef _WIN32
    const bool moved = MoveFileExW(pending.data.c_str(), pending.target.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
#elif defined(__linux__)
    const bool moved = syscall(SYS_renameat2, AT_FDCWD, pending.data.c_str(), AT_FDCWD, pending.target.c_str(), RENAME_NOREPLACE) == 0;
#elif defined(__APPLE__)
    const bool moved = renamex_np(pending.data.c_str(), pending.target.c_str(), RENAME_EXCL) == 0;
#else
    const bool moved = false;
#endif
    if (!moved) stop("atomic publication failed; original target and recovery data preserved");
#ifndef _WIN32
    int parent = open(pending.target.parent_path().c_str(), O_RDONLY);
    if (parent < 0 || fsync(parent)) { if (parent >= 0) close(parent); stop("cannot synchronize published parent"); }
    close(parent);
#endif
    copy_paths("/dev_hdd0/game/" + pending.name, info, usrdir);
    pending = {};
    return 0;
} catch (const fs::filesystem_error&) { stop("host error while publishing installation");
}
extern "C" int32_t ps3_native_install_string(int32_t id, const char* text) {
    std::lock_guard lock(install_lock);
    if (pending.name.empty()) return failure;
    if(pending.owner!=guest_process_current()) stop("installation belongs to a different process");
    if (id < 0 || id > 21) stop("unreviewed installation string parameter");
    if (!text || std::strlen(text) >= 128) return param;
    char key[16] = "TITLE";
    if (id >= 2) std::snprintf(key, sizeof key, "TITLE_%02d", id - 2);
    pending.fields[key] = {text, 128};
    return 0;
}

namespace {
int32_t file_error(int error) {
    switch (error) {
    case ENOENT: return (int32_t)CELL_ENOENT;
    case EEXIST: return (int32_t)CELL_EEXIST;
    case EACCES: return (int32_t)CELL_EACCES;
    case ENOSPC: return (int32_t)CELL_ENOSPC;
    case ENOMEM: return (int32_t)CELL_ENOMEM;
    case EMFILE: return (int32_t)CELL_EMFILE;
    case EINVAL: return (int32_t)CELL_EINVAL;
    default: return (int32_t)CELL_EIO;
    }
}
bool file_component(const std::string& value) {
    if (value.empty() || value == "." || value == ".." || value.size() > 255 ||
        value.find_first_of("\\:*?\"<>|") != value.npos || value.back() == '.' || value.back() == ' ') return false;
    std::string stem = value.substr(0, value.find('.'));
    for (char& ch : stem) if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CLOCK$") return false;
    return !(stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem[3] >= '1' && stem[3] <= '9');
}
int32_t open_bound_file(const fs::path& root,const fs::path& host,uint32_t flags,uint32_t create_mode,FILE** result) {
    const uint32_t access=flags&3;
    if(!contained(root,host)) storage::blocked("opened file escapes its mount");
    auto current=root;
    for(const auto& part:host.lexically_relative(root)) {
        current/=part;std::error_code error;const auto status=fs::symlink_status(current,error);
        if(error && error!=std::errc::no_such_file_or_directory && error!=std::errc::not_a_directory)
            return file_error(error.value());
        if(fs::is_symlink(status)) storage::blocked("opened file path contains a link");
#ifdef _WIN32
        const auto attrs=GetFileAttributesW(current.c_str());
        if(attrs!=INVALID_FILE_ATTRIBUTES && (attrs&FILE_ATTRIBUTE_REPARSE_POINT)) storage::blocked("opened file path contains a reparse point");
#endif
        if(current!=host && fs::exists(status) && !fs::is_directory(status)) return (int32_t)CELL_ENOTDIR;
    }
    if(fs::is_directory(host)) return (int32_t)CELL_EISDIR;
    if(fs::exists(host) && (!fs::is_regular_file(host) || fs::hard_link_count(host)!=1)) storage::blocked("opened file has unsupported type or hard links");
    int native_flags = access == 2 ? O_RDWR : O_WRONLY;
    if (flags & 0x40) native_flags |= O_CREAT;
    if (flags & 0x80) native_flags |= O_EXCL;
    if (flags & 0x400) native_flags |= O_APPEND;
#ifdef _WIN32
    int descriptor = _wopen(host.c_str(), native_flags | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
#else
    int descriptor = open(host.c_str(), native_flags | O_NOFOLLOW | O_CLOEXEC, create_mode);
#endif
    if (descriptor < 0) return file_error(errno);
    bool valid = false;
#ifdef _WIN32
    HANDLE handle = (HANDLE)_get_osfhandle(descriptor);
    BY_HANDLE_FILE_INFORMATION info;
    std::vector<wchar_t> final_name(32768);
    DWORD length = GetFinalPathNameByHandleW(handle, final_name.data(), (DWORD)final_name.size(), FILE_NAME_NORMALIZED);
    if (length && length < final_name.size() && GetFileInformationByHandle(handle, &info) &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) && info.nNumberOfLinks == 1) {
        std::wstring final(final_name.data(), length);
        if (final.starts_with(L"\\\\?\\UNC\\")) final = L"\\\\" + final.substr(8);
        else if (final.starts_with(L"\\\\?\\")) final.erase(0, 4);
        valid = contained(root, fs::path(final));
    }
    if (!valid) { _close(descriptor); stop("opened file handle escapes its mount or has links"); }
    if ((flags & 0x200) && _chsize_s(descriptor, 0)) { int error = errno; _close(descriptor); return file_error(error); }
#else
    struct stat info;
    valid = !fstat(descriptor, &info) && S_ISREG(info.st_mode) && info.st_nlink == 1;
    if (!valid) { close(descriptor); stop("opened file handle has unsupported type or links"); }
    if ((flags & 0x200) && ftruncate(descriptor, 0)) { int error = errno; close(descriptor); return file_error(error); }
#endif
    const char* stream_mode = access == 2 ? "rb+" : "wb";
    FILE* stream = fdopen(descriptor, stream_mode);
    if (!stream) {
        int error = errno;
#ifdef _WIN32
        _close(descriptor);
#else
        close(descriptor);
#endif
        return file_error(error);
    }
    if (setvbuf(stream, nullptr, _IONBF, 0)) { fclose(stream); return (int32_t)CELL_EIO; }
    *result = stream;
    return 0;
}

}
extern "C" int32_t ps3_native_install_open(const char* guest, uint32_t flags, uint32_t mode, FILE** result) try {
    std::lock_guard lock(install_lock);
    *result = nullptr;
    const uint32_t access = flags & 3;
    if ((flags & ~0x6C3u) || access == 3) return (int32_t)CELL_EINVAL;
    if (!access || ((flags & 0x80) && !(flags & 0x40))) stop("unreviewed installation open flags");
    if((flags&0x40) ? (mode!=0600 && mode!=0666) : mode!=0) stop("unreviewed installation open mode");
    const std::string path = guest ? guest : "", prefix = pending.guest + '/';
    if (pending.name.empty() || !path.starts_with(prefix)) {
        std::fprintf(stderr, "[storage] refused write open '%s' flags=0x%X\n", path.c_str(), flags);
        stop("write is outside the active installation");
    }
    if(pending.owner!=guest_process_current()) stop("installation belongs to a different process");
    fs::path relative;
    for (size_t start = prefix.size(); start < path.size();) {
        auto end = path.find('/', start); if (end == path.npos) end = path.size();
        auto part = path.substr(start, end - start);
        if (!part.empty() && part != ".") {
            if (!file_component(part)) stop("invalid installation file component");
            relative /= fs::u8path(part);
        }
        start = end + 1;
    }
    if (relative.empty()) return (int32_t)CELL_EISDIR;
    const auto utf8_leaf = relative.generic_u8string();
    std::string leaf(reinterpret_cast<const char*>(utf8_leaf.data()), utf8_leaf.size());
    for (char& ch : leaf) if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    if (leaf == "PARAM.SFO") stop("installation SFO is owned by the metadata transaction");
    auto host = pending.data / relative;
    if (!contained(pending.data, host)) stop("escaping installation file");
    auto current = pending.root;
    for (const auto& part : host.lexically_relative(pending.root)) {
        current /= part;
        std::error_code ec;
        auto status = fs::symlink_status(current, ec);
        if (!ec && fs::is_symlink(status)) stop("installation path contains a link");
    }
    if (fs::is_directory(host)) return (int32_t)CELL_EISDIR;
    if (fs::exists(host) && (!fs::is_regular_file(host) || fs::hard_link_count(host) != 1)) stop("unsupported installation file or hard link");
    unsigned entries = 0;
    for (const auto& unused : fs::recursive_directory_iterator(pending.data)) {
        (void)unused; if (++entries > 200) stop("installation entry budget exceeded");
    }
    if (entries == 200 && !fs::exists(host)) stop("installation entry budget exhausted");
    return open_bound_file(pending.data,host,flags,mode,result);
} catch (const fs::filesystem_error&) { stop("host error while opening installation file"); }

extern "C" void ps3_native_install_charge(uint64_t requested) {
    std::lock_guard lock(install_lock);
    static uint64_t written;
    if (requested > 1024ull * 1024 * 1024 - written) stop("session write budget of 1 GiB exhausted");
    written += requested;
}

extern "C" int32_t ps3_native_fs_existing_mount(const char* device,const char* type,const char* guest,const char* translated) {
    if(ps3_native_storage_volume_path(guest) && !strcmp(device,"CELL_FS_IOS:BUILTIN_FLASH") &&
       !strcmp(type,"CELL_FS_FAT") && (!strcmp(guest,"/dev_flash2") || !strcmp(guest,"/dev_flash3"))) return int32_t(CELL_EBUSY);
    // Configured flash roots are already exposed by the same VFS translator.
    // Retail 4.93 0x296D94..0x296DBC preserves EBUSY for an existing mount.
    char registered[32768];
    const bool bound=ps3_native_storage_translate(guest,registered,sizeof registered,nullptr)!=0;
    std::error_code error;
    const auto actual=fs::canonical(fs::u8path(translated),error);
    const bool served=bound && !error && actual==fs::u8path(registered);
    if (strcmp(device,"CELL_FS_IOS:BUILTIN_FLASH") || strcmp(type,"CELL_FS_FAT") ||
        (strcmp(guest,"/dev_flash2") && strcmp(guest,"/dev_flash3")) || !served) {
        std::fprintf(stderr,"[native-blocked] filesystem mount needs an audited, configured device binding device=%s type=%s guest=%s served=%u\n",device,type,guest,unsigned(served));
        std::fflush(stderr); ps3_native_stop();
    }
    return (int32_t)CELL_EBUSY;
}

extern "C" int32_t ps3_native_cache_clear() try {
    namespace fs=std::filesystem;
    std::lock_guard operation(storage::cache_operation);
    storage::refresh(nullptr);
    storage::CacheMount selected;
    { std::lock_guard lock(storage::catalog_mutex);selected=storage::cache_mount; }
    if(selected.root.empty() || selected.owner!=guest_process_current())
        storage::blocked("cache clear requires a mounted cache owned by this process");
    const auto base=fs::canonical(selected.base),root=fs::canonical(selected.root);
    if(root!=base/"caches"/fs::u8path(selected.id) || root==base || !storage::contains(base,root))
        storage::blocked("cache clear target is outside its exact mounted identity");
    auto validate=[&](const fs::path& path) {
        const auto status=fs::symlink_status(path);
        if(fs::is_symlink(status) || (!fs::is_regular_file(status) && !fs::is_directory(status)) ||
           (fs::is_regular_file(status) && fs::hard_link_count(path)!=1) ||
           !storage::contains(root,fs::canonical(path))) storage::blocked("cache clear refuses escaping paths, links or special files");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&FILE_ATTRIBUTE_REPARSE_POINT))
            storage::blocked("cache clear refuses reparse points");
        if(fs::is_regular_file(status)) {
            HANDLE handle=CreateFileW(path.c_str(),DELETE|FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            if(handle==INVALID_HANDLE_VALUE) storage::blocked("cache clear found an open file or denied delete access");
            CloseHandle(handle);
        }
#endif
    };
    for(auto path=selected.root;path!=base;path=path.parent_path()) {
        if(path.empty() || path==path.parent_path() || fs::is_symlink(fs::symlink_status(path)))
            storage::blocked("cache clear mount ancestry changed");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&FILE_ATTRIBUTE_REPARSE_POINT))
            storage::blocked("cache clear mount ancestry contains a reparse point");
#endif
    }
    validate(root);
    std::vector<fs::path> entries;
    uint64_t bytes=0;
    for(const auto& entry:fs::recursive_directory_iterator(root)) {
        validate(entry.path());entries.push_back(entry.path());
        if(entry.is_regular_file()) {
            const auto size=entry.file_size();
            if(size>1024ull*1024*1024-bytes) storage::blocked("cache clear exceeds the bounded storage operation budget");
            bytes+=size;
        }
        // Bound the entire preflight before removing anything.
        if(entries.size()>200 || bytes>1024ull*1024*1024) storage::blocked("cache clear exceeds the bounded storage operation budget");
    }
    for(auto entry=entries.rbegin();entry!=entries.rend();++entry) {
        validate(*entry);
        if(!fs::remove(*entry)) storage::blocked("cache clear lost a preflighted entry");
    }
    if(!fs::is_empty(root)) storage::blocked("cache clear did not complete");
    std::fprintf(stderr,"[storage] native cache cleared entries=%zu id=%s\n",entries.size(),selected.id.c_str());
    return 0;
} catch(const std::exception&) { storage::blocked("cache clear host failure; no success published"); }

extern "C" int32_t ps3_native_cache_mount(const char* id,char* output,size_t capacity) try {
    if(!id || !output || capacity<10) storage::blocked("cache mount needs bounded host buffers");
    const auto component=[](const std::string& name) {
        return !name.empty() && name.size()<32 && name!="." && name!=".." && name.find_first_of("/\\:")==name.npos;
    };
    const std::string title=cellGame_get_title_id(),name=id;
    if(title.size()!=9 || title.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")!=title.npos || !component(name)) storage::blocked("cache identity syntax requires audit");
    const std::string identity=title+"_"+name;
    std::lock_guard operation(storage::cache_operation);
    storage::refresh(nullptr);
    {
        std::lock_guard lock(storage::catalog_mutex);
        if(!storage::cache_mount.root.empty() && (storage::cache_mount.id!=identity || storage::cache_mount.owner!=guest_process_current()))
            storage::blocked("cache switching requires descriptor invalidation and lifecycle support");
    }
    bool mounted;
    { std::lock_guard lock(storage::catalog_mutex);mounted=!storage::cache_mount.root.empty(); }
    int32_t status=1;
    if(!mounted) {
        const std::string parent="/dev_hdd1/caches",guest=parent+"/"+identity;
        for(const auto& directory:{parent,guest}) {
            const auto result=storage_mkdir(directory.c_str(),0700,true);
            if(result && result!=int32_t(CELL_EEXIST)) storage::blocked("cache directory creation failed");
            uint32_t mode=0;
            if(!ps3_native_storage_directory_mode(directory.c_str(),&mode) || mode!=0700)
                storage::blocked("cache backing is not a private directory");
            if(directory==guest) status=result?1:0;
        }
        char translated[32768];
        if(!ps3_native_storage_translate(guest.c_str(),translated,sizeof translated,nullptr))
            storage::blocked("cache target has no mounted backing");
        std::lock_guard lock(storage::catalog_mutex);
        storage::cache_mount={storage::environment("PS3_HDD1_ROOT"),std::filesystem::u8path(translated),identity,guest_process_current()};
    }
    uint32_t mode=0;
    if(!ps3_native_storage_directory_mode("/dev_hdd1",&mode) || mode!=0700)
        storage::blocked("selected cache backing is unavailable");
    std::memcpy(output,"/dev_hdd1",10);
    std::fprintf(stderr,"[storage] native cache %s id=%s\n",status?"relayed":"created empty",identity.c_str());
    return status;
} catch(const std::exception&) { storage::blocked("cache mount failed; existing data preserved"); }
