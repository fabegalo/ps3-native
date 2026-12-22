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
extern "C" uint8_t* guest_process_base(void);
extern "C" uint8_t* vm_base;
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
// never a sector-addressable image. The virtual profile declares whole-device
// capacities: the HDD is the measured host volume, the flash a 256 MiB NAND.
constexpr uint64_t hdd=UINT64_C(0x0101000000000007),flash=UINT64_C(0x0100000000000001),disc=UINT64_C(0x0101000000000006);
struct Mount { std::string name;fs::path root;uint64_t device;bool readonly;uint64_t generation; std::shared_ptr<native_fat::Volume> volume; };
std::mutex catalog_mutex,medium_mutex;
std::vector<Mount> mounts;
uint64_t generation=0;
// A console starts its original VSH with /dev_hdd0 unmounted: the VSH checks the raw
// volume through a CELL_FS_SIMPLEFS mount and only then mounts it. Every other session
// starts with the volume mounted. Guarded by catalog_mutex.
enum class Hdd0 { unset,mounted,unmounted,raw } hdd0=Hdd0::unset;
struct RawVolume {};
std::shared_ptr<RawVolume> hdd0_raw;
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
    if(hdd0==Hdd0::unset) {
        const auto* state=getenv("PS3_HDD0_MOUNT");
        const auto* profile=getenv("PS3_STORAGE_PROFILE");
        if(state && (strcmp(state,"deferred") || !profile || strcmp(profile,"virtual-fat16-v1")))
            blocked("a deferred HDD mount requires the explicit virtual storage profile");
        hdd0=state ? Hdd0::unmounted : Hdd0::mounted;
    }
    if(hdd0==Hdd0::mounted) add("/dev_hdd0",environment("PS3_HDD0_ROOT"),hdd,false);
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
struct File { std::shared_ptr<native_fat::Volume> volume;uint32_t entry,flags;uint64_t position=0;std::shared_ptr<RawVolume> raw={}; };
bool hdd0_path(const char* guest) { return guest && !strncmp(guest,"/dev_hdd0",9) && (!guest[9] || guest[9]=='/'); }
// State of /dev_hdd0 for a path below it, or mounted for any other path.
Hdd0 hdd0_state(const char* guest) {
    if(!hdd0_path(guest)) return Hdd0::mounted;
    refresh(nullptr);
    std::lock_guard lock(catalog_mutex);return hdd0;
}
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
    if(storage::hdd0_path(guest) && storage::hdd0!=storage::Hdd0::mounted) return 0;
    if(!strncmp(guest,"/dev_hdd",8) || !strncmp(guest,"/dev_flash",10) || !strncmp(guest,"/dev_bdvd",9))
        storage::blocked("requested device has no configured mount");
    return 0;
} catch(const std::exception&) { storage::blocked("host error while resolving a device mount"); }
extern "C" int ps3_native_storage_volume_path(const char* guest) try {
    return storage::volume(guest).first || storage::hdd0_state(guest)!=storage::Hdd0::mounted ? 1 : 0;
} catch(const std::exception& e) { storage::blocked(e.what()); }
namespace storage {
struct Allocation { uint64_t sector=0,available=0,total=0;uint32_t unit=0; };
static int32_t measure_directory(const std::filesystem::path& path,Allocation& out) {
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
static int32_t measure_allocation(const char* guest,Allocation& out) {
    if(storage::volume(guest).first) storage::blocked("FAT free allocation query requires implementation");
    char translated[1100];
    if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return int32_t(CELL_ENOENT);
    return measure_directory(std::filesystem::u8path(translated),out);
}
// Raw view of the virtual HDD. The device exists only in this project, so its sectors
// describe the volumes it really serves: a partition table, the UFS2 superblock of
// /dev_hdd0 and the FAT32 boot sector of /dev_hdd1, all sized from the measured backing
// directories. Those are the sectors VSH 4.93 reads before mounting (libfs_utility_init
// 0xCBE1938, 0xCBFE924). File contents live in the backing directories, so every other
// sector stops instead of returning invented data.
struct Partitions { uint64_t hdd0=0,hdd1=0,free=0; };
constexpr uint64_t label_sectors=8,sector_size=512,fragment=4096,fragments_per_group=65536;
constexpr uint32_t inodes_per_group=8192,fragments_per_block=4,superblock_offset=65536,superblock_size=8192;
constexpr uint32_t superblock_fragment=(superblock_offset+superblock_size+fragment-1)/fragment+
    (fragments_per_block-(superblock_offset+superblock_size)/fragment%fragments_per_block)%fragments_per_block;
constexpr uint32_t data_fragment=superblock_fragment+2*fragments_per_block+inodes_per_group*256/fragment;
const Partitions& partitions() {
    static const Partitions measured=[] {
        Partitions out;Allocation hdd0_size,hdd1_size;
        const auto measure=[](const char* key,Allocation& size) {
            const auto root=environment(key);
            if(root.empty() || measure_directory(root,size)) blocked("virtual HDD capacity is unavailable");
        };
        measure("PS3_HDD0_ROOT",hdd0_size);measure("PS3_HDD1_ROOT",hdd1_size);
        uint64_t size=hdd0_size.total*hdd0_size.unit/fragment;
        // newfs drops a last cylinder group too small for its own metadata.
        if(size%fragments_per_group && size%fragments_per_group<data_fragment+fragments_per_block) size-=size%fragments_per_group;
        if(size<=data_fragment+fragments_per_block) blocked("virtual HDD backing is too small for a volume");
        out.hdd0=size*(fragment/sector_size);
        out.free=hdd0_size.available*hdd0_size.unit/(fragment*fragments_per_block);
        out.hdd1=std::min<uint64_t>(hdd1_size.total*hdd1_size.unit/sector_size,UINT32_MAX&~7u);
        return out;
    }();
    return measured;
}
uint64_t region_sectors(uint32_t region) {
    const auto& size=partitions();
    return region==0 ? label_sectors+size.hdd0+size.hdd1 : region==1 ? size.hdd0 : region==2 ? size.hdd1 : 0;
}
void put_be(uint8_t* at,uint64_t value,unsigned width) { for(unsigned i=0;i<width;++i) at[i]=uint8_t(value>>(8*(width-1-i))); }
// UFS2 superblock as newfs lays it out for 16 KiB blocks and 4 KiB fragments.
void superblock(uint8_t* out) {
    std::memset(out,0,superblock_size);
    const uint64_t size=partitions().hdd0/(fragment/sector_size);
    const uint32_t groups=uint32_t((size+fragments_per_group-1)/fragments_per_group),block=fragment*fragments_per_block;
    const uint64_t summary=(uint64_t(groups)*16+fragment-1)/fragment;
    const auto w=[&](unsigned at,uint64_t value) { put_be(out+at,uint32_t(value),4); };
    const auto d=[&](unsigned at,uint64_t value) { put_be(out+at,value,8); };
    w(0x08,superblock_fragment);w(0x0C,superblock_fragment+fragments_per_block);
    w(0x10,superblock_fragment+2*fragments_per_block);w(0x14,data_fragment);
    w(0x2C,groups);w(0x30,block);w(0x34,fragment);w(0x38,fragments_per_block);w(0x3C,8);
    w(0x48,~uint64_t(block-1));w(0x4C,~(fragment-1));w(0x50,14);w(0x54,12);w(0x58,8);w(0x5C,block/8);
    w(0x60,2);w(0x64,3);w(0x68,fragment);w(0x74,block/8);w(0x78,block/256);
    w(0x9C,summary*fragment);w(0xA0,3*fragment);w(0xB8,inodes_per_group);w(0xBC,fragments_per_group);
    out[0xD1]=1;                                    // clean: no host write is ever half applied to this volume
    w(0x35C,block);d(0x3E8,superblock_offset);
    d(0x3F8,partitions().free);d(0x400,uint64_t(groups)*inodes_per_group-3);
    d(0x438,size);d(0x440,size-superblock_fragment-uint64_t(groups)*(data_fragment-superblock_fragment)-summary);
    d(0x448,data_fragment);w(0x4AC,16384);w(0x4B0,64);
    w(0x520,2);w(0x524,16);w(0x528,120);            // soft updates
    uint64_t largest=uint64_t(block)*12-1,span=block;
    for(unsigned level=0;level<3;++level) { span*=block/8;largest+=span; }
    d(0x530,largest);d(0x538,block-1);d(0x540,fragment-1);w(0x55C,0x19540119);
}
void boot_sector(uint8_t* out) {
    std::memset(out,0,sector_size);
    const auto l=[&](unsigned at,uint32_t value,unsigned width) { for(unsigned i=0;i<width;++i) out[at+i]=uint8_t(value>>(8*i)); };
    const uint32_t total=uint32_t(partitions().hdd1),cluster=64,reserved=32;
    const uint32_t table=uint32_t((uint64_t(total)-reserved+cluster*128+1)/(cluster*128+2));
    out[0]=0xEB;out[1]=0x58;out[2]=0x90;
    l(11,sector_size,2);out[13]=cluster;l(14,reserved,2);out[16]=2;out[21]=0xF8;l(32,total,4);l(36,table,4);l(44,2,4);
    l(48,1,2);l(50,6,2);out[64]=0x80;out[66]=0x29;std::memcpy(out+71,"NO NAME    FAT32   ",19);out[510]=0x55;out[511]=0xAA;
}
// Partition table layout: multipath-tools kpartx/ps3.c. Its reserved words and per-partition
// access lists stay zero; the virtual device has no logical partitions to restrict.
void disk_label(uint8_t* out) {
    std::memset(out,0,label_sectors*sector_size);
    put_be(out+0x10,0x0FACE0FF,8);put_be(out+0x18,0xDEADFACE,8);
    uint64_t start=label_sectors;
    for(uint32_t region=1;region<=2;++region) {
        put_be(out+0x30+(region-1)*0x90,start,8);put_be(out+0x38+(region-1)*0x90,region_sectors(region),8);
        start+=region_sectors(region);
    }
}
void read_sector(uint32_t region,uint64_t sector,uint8_t* out) {
    const uint64_t asked=sector;const uint32_t device=region;
    if(!region) {
        if(sector<label_sectors) {
            uint8_t label[label_sectors*sector_size];disk_label(label);
            std::memcpy(out,label+sector*sector_size,sector_size);return;
        }
        sector-=label_sectors;region=1;
        if(sector>=partitions().hdd0) { sector-=partitions().hdd0;region=2; }
    }
    if(region==1) {
        // newfs leaves the boot area blank and repeats the superblock in every group.
        if(sector<superblock_offset/sector_size) { std::memset(out,0,sector_size);return; }
        const uint64_t group=sector/(fragments_per_group*(fragment/sector_size));
        const uint64_t copy=(group*fragments_per_group+superblock_fragment)*(fragment/sector_size);
        for(const uint64_t first:{uint64_t(superblock_offset/sector_size),copy})
            if(sector>=first && sector<first+superblock_size/sector_size) {
                uint8_t data[superblock_size];superblock(data);
                std::memcpy(out,data+(sector-first)*sector_size,sector_size);return;
            }
    } else if(!sector) { boot_sector(out);return; }
    std::fprintf(stderr,"[native-blocked] raw HDD region=%u sector=%llu has no representation in the directory-backed volume\n",
        device,(unsigned long long)asked);
    std::fflush(stderr);ps3_native_stop();
}
struct Device { uint64_t process;uint32_t region; };
std::mutex device_mutex;
std::map<uint32_t,Device> open_devices;
uint32_t next_device=0;
bool raw_profile() { const auto* profile=getenv("PS3_STORAGE_PROFILE");return profile && !strcmp(profile,"virtual-fat16-v1"); }
}
// One entry of LV2's mount list (4.93 0x166030): guest path, filesystem type,
// device name, the logical device identity mounts are looked up by (0x164628) and
// three words the kernel clears when it mounts (0x167EB8, 0x167ED4). The names are
// those VSH 4.93 mounts each internal volume with (0x66C7F8..0x66CA10). The
// kernel's own administrative and dummy roots are not volumes of this catalog.
extern "C" uint32_t ps3_native_storage_mount_record(uint32_t index,uint8_t* record) {
    static const struct { const char *guest,*type,*device; } volumes[]={
        {"/dev_flash","CELL_FS_FAT","CELL_FS_IOS:BUILTIN_FLASH"},{"/dev_flash2","CELL_FS_FAT","CELL_FS_IOS:BUILTIN_FLASH"},
        {"/dev_flash3","CELL_FS_FAT","CELL_FS_IOS:BUILTIN_FLASH"},{"/dev_hdd0","CELL_FS_UFS","CELL_FS_IOS:PATA1_HDD_DRIVE"},
        {"/dev_hdd1","CELL_FS_FAT","CELL_FS_IOS:PATA1_HDD_DRIVE"}};
    storage::refresh(nullptr);
    std::lock_guard lock(storage::catalog_mutex);
    uint32_t count=0;
    if(storage::hdd0==storage::Hdd0::raw && count++==index) {
        std::memset(record,0,0x94);
        std::strcpy(reinterpret_cast<char*>(record),"/dev_hdd0");
        std::strcpy(reinterpret_cast<char*>(record+0x20),"CELL_FS_SIMPLEFS");
        std::strcpy(reinterpret_cast<char*>(record+0x40),"CELL_FS_UTILITY:HDD0");
        storage::put_be(record+0x80,storage::hdd|UINT64_C(0x100000000),8);
    }
    for(const auto& volume:volumes) for(const auto& mount:storage::mounts) if(mount.name==volume.guest) {
        if(count++!=index) continue;
        std::memset(record,0,0x94);
        std::strcpy(reinterpret_cast<char*>(record),volume.guest);
        std::strcpy(reinterpret_cast<char*>(record+0x20),volume.type);
        std::strcpy(reinterpret_cast<char*>(record+0x40),volume.device);
        for(unsigned i=0;i<8;++i) record[0x80+i]=uint8_t(mount.device>>(56-8*i));
    }
    for(const auto& mount:storage::mounts) if(mount.name=="/dev_bdvd")
        storage::blocked("mount list with a disc needs its audited filesystem type");
    return count;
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
// A raw volume is one file of the region's size. Its only audited reader (0xCBEFFD8) keeps
// the size and block size and replaces the type bits with those of a block device.
static native_fat::Stat raw_stat() {
    native_fat::Stat stat{};stat.mode=0100600;stat.size=storage::region_sectors(1)*storage::sector_size;stat.block=storage::sector_size;return stat;
}
static int32_t raw_path(const char* guest) {
    if(storage::hdd0_state(guest)==storage::Hdd0::unmounted) return int32_t(CELL_ENOTMOUNTED);
    if(guest[9]) storage::blocked("path below a raw HDD mount requires audit");
    return CELL_OK;
}
extern "C" int32_t ps3_native_storage_volume_stat(const char* guest,uint8_t* output) try {
    if(storage::hdd0_state(guest)!=storage::Hdd0::mounted) {
        const auto status=raw_path(guest);if(!status) storage::stat_bytes(raw_stat(),output);
        return status;
    }
    const auto [volume,path]=storage::volume(guest);
    if(!volume) storage::blocked("FAT stat without a volume binding");
    storage::stat_bytes(volume->stat(path),output);
    return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_opendir(const char* guest,void** out) try {
    if(storage::hdd0_state(guest)!=storage::Hdd0::mounted) { const auto status=raw_path(guest);return status ? status : int32_t(CELL_ENOTDIR); }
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
    if(file.raw) {
        const uint64_t size=storage::region_sectors(1)*storage::sector_size;
        uint8_t sector[storage::sector_size];
        while(*count<requested && file.position<size) {
            const uint32_t skip=uint32_t(file.position%sizeof sector),length=std::min<uint32_t>(requested-*count,uint32_t(sizeof sector)-skip);
            storage::read_sector(1,file.position/sizeof sector,sector);
            std::memcpy(static_cast<uint8_t*>(output)+*count,sector+skip,length);*count+=length;file.position+=length;
        }
        return CELL_OK;
    }
    *count=file.volume->read(file.entry,file.position,output,requested);file.position+=*count;return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_write(void* token,const void* input,uint32_t requested,uint32_t* count) try {
    auto& file=*static_cast<storage::File*>(token);*count=0;
    if(!(file.flags&3)) return int32_t(CELL_EBADF);
    if(file.raw) storage::blocked("raw HDD write has no representation in the directory-backed volume");
    *count=file.volume->write(file.entry,file.position,input,requested);file.position+=*count;return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_seek(void* token,int64_t offset,uint32_t origin,uint64_t* result) try {
    auto& file=*static_cast<storage::File*>(token);
    if(origin>2) return int32_t(CELL_EINVAL);
    const auto base=origin==0 ? 0 : origin==1 ? file.position : file.raw ? storage::region_sectors(1)*storage::sector_size : file.volume->size(file.entry);
    uint64_t position;
    if(offset<0) { const auto magnitude=uint64_t(-(offset+1))+1;if(magnitude>base) return int32_t(CELL_EINVAL);position=base-magnitude; }
    else { if(uint64_t(offset)>uint64_t(INT64_MAX)-base) return int32_t(CELL_EINVAL);position=base+uint64_t(offset); }
    *result=file.position=position;return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_fstat(void* token,uint8_t* output) try {
    auto& file=*static_cast<storage::File*>(token);storage::stat_bytes(file.raw ? raw_stat() : file.volume->fstat(file.entry),output);return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_volume_sync(void* token) try {
    if(auto& file=*static_cast<storage::File*>(token);!file.raw) file.volume->sync();
    return CELL_OK;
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
// Region of the virtual HDD named by a device identity, or -1 when it has none.
static int raw_region(uint64_t device) {
    if((device&UINT64_C(0xFFFFFF00FFFFFFFF))!=storage::hdd || !storage::raw_profile()) return -1;
    const auto region=uint32_t(device>>32)&0xFF;
    return region<=2 ? int(region) : -1;
}
extern "C" int32_t ps3_native_storage_device_open(uint64_t device,uint64_t output) {
    // 4.93 0x27BB78: root, then device; 0x27D660 reports every region lookup failure as ENOENT.
    if(!ppu_process_control_at_least(UINT64_C(0x4000000000000000))) return int32_t(CELL_EPERM);
    const int region=raw_region(device);
    if(region<0) {
        // Other native devices are served as filesystems, so no sector region exists behind them.
        std::fprintf(stderr,"[storage] raw open device=0x%016llX output=0x%llX: no sector region\n",
            (unsigned long long)device,(unsigned long long)output);
        return int32_t(CELL_ENOENT);
    }
    if(!output || output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),4)) return int32_t(CELL_EFAULT);
    uint32_t handle;
    {
        std::lock_guard lock(storage::device_mutex);
        if(storage::next_device==0xFFFF) storage::blocked("raw device handles exhausted");
        handle=0x45000000u|(++storage::next_device<<8);          // kernel object class 0x45
        storage::open_devices[handle]={guest_process_current(),uint32_t(region)};
    }
    uint8_t bytes[4];storage::put_be(bytes,handle,4);ppu_write_coherent(uint32_t(output),bytes,4);
    return CELL_OK;
}
static bool raw_device(uint32_t handle,uint32_t& region) {
    std::lock_guard lock(storage::device_mutex);
    const auto found=storage::open_devices.find(handle);
    if(found==storage::open_devices.end() || found->second.process!=guest_process_current()) return false;
    region=found->second.region;return true;
}
extern "C" int32_t ps3_native_storage_device_close(uint32_t handle) {
    // 0x27BD88 replaces every lookup failure with ENOENT.
    uint32_t region;if(!raw_device(handle,region)) return int32_t(CELL_ENOENT);
    std::lock_guard lock(storage::device_mutex);storage::open_devices.erase(handle);return CELL_OK;
}
extern "C" int32_t ps3_native_storage_device_read(uint32_t handle,uint32_t mode,uint64_t start,uint32_t count,uint64_t output,uint64_t transferred,uint64_t flags) try {
    // 0x27CEDC -> 0x27D6C4: range, transfer, sector count output, then data.
    uint32_t region;if(!raw_device(handle,region)) return int32_t(CELL_ESRCH);
    const uint64_t sectors=storage::region_sectors(region);
    if(start>sectors || count>sectors-start) return int32_t(CELL_EINVAL);
    if(mode || flags || !count || count>0x8000) {
        std::fprintf(stderr,"[native-blocked] raw HDD read requires audit mode=%u count=%u flags=0x%llX\n",mode,count,(unsigned long long)flags);
        std::fflush(stderr);ps3_native_stop();
    }
    std::vector<uint8_t> data(size_t(count)*storage::sector_size);
    for(uint32_t i=0;i<count;++i) storage::read_sector(region,start+i,data.data()+size_t(i)*storage::sector_size);
    if(!transferred || transferred>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(transferred),4)) return int32_t(CELL_EFAULT);
    uint8_t bytes[4];storage::put_be(bytes,count,4);ppu_write_coherent(uint32_t(transferred),bytes,4);
    if(!output || output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),uint32_t(data.size()))) return int32_t(CELL_EFAULT);
    ppu_write_coherent(uint32_t(output),data.data(),uint32_t(data.size()));
    return CELL_OK;
} catch(const std::bad_alloc&) { return int32_t(CELL_ENOMEM); }
// ATA IDENTIFY DEVICE of the virtual HDD, in the device's little-endian words. It declares this
// project's own fixed LBA48 disk: 512-byte logical sectors and no larger physical sector.
static void identify(uint8_t* out) {
    std::memset(out,0,512);
    const auto word=[&](unsigned index,uint64_t value) { out[index*2]=uint8_t(value);out[index*2+1]=uint8_t(value>>8); };
    const auto text=[&](unsigned index,unsigned words,const char* value) {
        const size_t length=strlen(value);
        for(unsigned i=0;i<words*2;++i) out[index*2+(i^1)]=i<length ? uint8_t(value[i]) : ' ';
    };
    const uint64_t sectors=storage::region_sectors(0),lba28=std::min<uint64_t>(sectors,0x0FFFFFFF);
    word(0,0x0040);text(10,10,"0");text(23,4,"1");text(27,20,"PS3-NATIVE VIRTUAL HDD");
    word(49,0x0200);word(60,lba28);word(61,lba28>>16);
    word(83,0x4400);word(84,0x4000);word(86,0x0400);word(87,0x4000);
    for(unsigned i=0;i<4;++i) word(100+i,sectors>>(16*i));
    word(106,0x4000);
}
extern "C" int32_t ps3_native_storage_device_command(uint32_t handle,uint32_t command,uint64_t input,uint64_t input_size,uint64_t output,uint64_t output_size,uint64_t status) {
    // 0x27CA68 -> 0x27E90C: both buffers are copied in, the device runs, then buffer and status go out.
    uint32_t region;if(!raw_device(handle,region)) return int32_t(CELL_ESRCH);
    const auto backed=[](uint64_t address,uint64_t size) {
        return address && address<=UINT32_MAX && size<=UINT32_MAX && ps3_native_guest_range_backed(uint32_t(address),uint32_t(size));
    };
    uint8_t request[32]{};
    if(command==2 && input_size==sizeof request) {
        if(!backed(input,input_size) || !backed(output,output_size)) return int32_t(CELL_EFAULT);
        std::memcpy(request,(guest_process_current() ? guest_process_base() : vm_base)+uint32_t(input),sizeof request);
    }
    // The request libfs_utility_init 0xCBF1754 builds: PIO data-in, one 512-byte block, opcode 0xEC.
    uint8_t expected[32]{};
    expected[11]=0xEC;expected[15]=expected[19]=expected[23]=1;expected[26]=2;
    if(region || command!=2 || input_size!=sizeof request || output_size!=512 || memcmp(request,expected,sizeof request)) {
        std::fprintf(stderr,"[native-blocked] storage device command requires audit region=%u command=%u opcode=0x%02X in=%llu out=%llu\n",
            region,command,request[11],(unsigned long long)input_size,(unsigned long long)output_size);
        std::fflush(stderr);ps3_native_stop();
    }
    uint8_t data[512];identify(data);
    ppu_write_coherent(uint32_t(output),data,sizeof data);
    if(!backed(status,8)) return int32_t(CELL_EFAULT);
    const uint8_t success[8]{};ppu_write_coherent(uint32_t(status),success,sizeof success);
    return CELL_OK;
}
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
    const int region=raw_region(device);
    // 0x279B00 returns -5 for an absent controller or region; 0x27CFE8 maps it to EINVAL.
    if(!found || (parent==storage::hdd && storage::raw_profile() && region<0)) return int32_t(CELL_EINVAL);
    if(region>=0 || (storage::raw_profile() && device==storage::flash)) {
        const uint64_t sectors=region>=0 ? storage::region_sectors(uint32_t(region)) : 0x80000;
        // 0x27B74C..0x27B868: name[32], two zero words, sector count, sector size, 1, state bytes.
        // 0x279CBC and the VSH filter at 0x5269D4 define an available device by bytes 0x39, 0x3A and 0x3F.
        uint8_t info[64]{};
        memcpy(info,"unnamed",7);
        for(unsigned i=0;i<8;++i) info[0x28+i]=uint8_t(sectors>>(56-i*8));
        info[0x32]=2;info[0x37]=1;
        info[0x39]=info[0x3A]=info[0x3F]=1;
        if(output>UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(output),sizeof info)) return int32_t(CELL_EFAULT);
        ppu_write_coherent(uint32_t(output),info,sizeof info);
        return CELL_OK;
    }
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
// NTFS has no POSIX permission bits: the guest mode is kept beside the directory
// while the host ACL stays private to its owner, whatever the guest requested.
bool publish_mode(const fs::path& path,uint32_t mode) {
    const char text[]={char('0'+(mode>>6&7)),char('0'+(mode>>3&7)),char('0'+(mode&7))};
    HANDLE stream=CreateFileW((path.wstring()+L":ps3.mode").c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(stream==INVALID_HANDLE_VALUE) return false;
    DWORD written=0;const bool saved=WriteFile(stream,text,sizeof text,&written,nullptr) && written==sizeof text;
    return CloseHandle(stream) && saved;
}
// Returns false without a recorded mode; a malformed record stops.
bool recorded_mode(const fs::path& path,uint32_t& mode) {
    HANDLE stream=CreateFileW((path.wstring()+L":ps3.mode").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(stream==INVALID_HANDLE_VALUE) {
        if(GetLastError()==ERROR_FILE_NOT_FOUND) return false;
        blocked("recorded directory mode is unreadable");
    }
    char text[4];DWORD length=0;const bool read=ReadFile(stream,text,sizeof text,&length,nullptr);
    CloseHandle(stream);
    if(!read || length!=3) blocked("recorded directory mode is malformed");
    mode=0;
    for(unsigned i=0;i<3;++i) { if(text[i]<'0' || text[i]>'7') blocked("recorded directory mode is malformed");mode=mode<<3|uint32_t(text[i]-'0'); }
    return true;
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
    if(!storage::recorded_mode(path,*mode)) *mode=0700;
#else
    struct stat info{};
    if(stat(path.c_str(),&info) || !S_ISDIR(info.st_mode)) return 0;
    *mode=info.st_mode&0777;
#endif
    return 1;
} catch(const std::exception&) { storage::blocked("directory permission query failed"); }
extern "C" int ps3_native_storage_file_mode(const char* guest,uint32_t* mode) try {
    char translated[1100];
    if(!mode || !guest || std::strncmp(guest,"/dev_hdd0/",10) || !ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return 0;
    const auto path=std::filesystem::u8path(translated);
    if(!std::filesystem::is_regular_file(path)) return 0;
#ifdef _WIN32
    return storage::recorded_mode(path,*mode);
#else
    struct stat info{};
    if(stat(path.c_str(),&info)) return 0;
    *mode=info.st_mode&0777;return 1;
#endif
} catch(const std::exception&) { storage::blocked("file permission query failed"); }
static int32_t storage_mkdir(const char* guest,uint32_t mode,bool system_cache) try {
    if(system_cache && (!guest || (std::strcmp(guest,"/dev_hdd1/caches") && std::strncmp(guest,"/dev_hdd1/caches/",17))))
        storage::blocked("cache service directory is outside its namespace");
    if(const auto [volume,path]=storage::volume(guest);volume) {
        if(!system_cache && !ppu_process_control_at_least(UINT64_C(0x4000000000000000))) storage::blocked("FAT mkdir caller rights require audit");
        volume->mkdir(path,mode);std::fprintf(stderr,"[storage] virtual FAT mkdir '%s' mode=%o\n",guest,mode);return CELL_OK;
    }
    if(!guest || guest[0]!='/') return int32_t(CELL_ENOENT);
    if(strpbrk(guest,"\\:") || strlen(guest)>=1024) storage::blocked("mkdir path syntax/length requires audit");
    // The UFS mkdir looks its path up as a future directory (4.93 0x2BC53C, flag 0x80000), so trailing slashes name it too.
    std::string named(guest);
    while(named.size()>1 && named.back()=='/' && !named.compare(0,10,"/dev_hdd0/")) named.pop_back();
    guest=named.c_str();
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
    // Special bits and modes that lock out their own owner have no verified mapping.
    if((mode&~0777u) || (mode&0700)!=0700) storage::blocked("mkdir mode requires a verified permission mapping");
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
    if(mode!=0700 && !storage::publish_mode(path,mode)) storage::blocked("host filesystem cannot record the guest directory mode");
#else
    // The host umask may narrow mkdir, so the requested bits are applied explicitly.
    if(mkdir(path.c_str(),0700) || (mode!=0700 && chmod(path.c_str(),mode))) {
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
    if(stat(path.c_str(),&info) || (info.st_mode&0777)!=mode) storage::blocked("host umask changed mkdir permissions");
#endif
    std::fprintf(stderr,"[storage] mkdir '%s' mode=0%o\n",guest,mode);return CELL_OK;
} catch(const native_fat::Error& e) { return e.code; }
  catch(const std::exception& e) { storage::blocked(e.what()); }
extern "C" int32_t ps3_native_storage_mkdir(const char* guest,uint32_t mode) {
    return storage_mkdir(guest,mode,false);
}
namespace { enum class Entry { Unlink,Rmdir,Chmod,Truncate,Utime,Rename }; }
// Destination of a rename inside one writable root: an existing directory and a name nobody uses yet.
static int32_t rename_target(const char* guest,const std::string& mount,const std::filesystem::path& root,std::filesystem::path& path) {
    if(!guest || guest[0]!='/') return int32_t(CELL_ENOENT);
    if(strpbrk(guest,"\\:") || strlen(guest)>=1024) storage::blocked("rename target syntax/length requires audit");
    for(const auto& part:std::filesystem::u8path(guest))
        if(part==".." || part==".") storage::blocked("rename target traversal");
    if(strncmp(guest,mount.c_str(),mount.size()) || guest[mount.size()]!='/') return int32_t(CELL_EXDEV);
    char translated[1100];
    if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return int32_t(CELL_ENOTMOUNTED);
    path=std::filesystem::u8path(translated);
    const auto relative=path.lexically_relative(root);
    if(relative.empty() || relative=="." || *relative.begin()=="..") storage::blocked("rename target leaves its writable root");
    auto current=root;
    for(const auto& part:relative) {
        if(part.empty()) storage::blocked("rename target component requires audit");
        current/=part;std::error_code error;
        const auto status=std::filesystem::symlink_status(current,error);
        const bool absent=error==std::errc::no_such_file_or_directory || (!error && !std::filesystem::exists(status));
        if(current==path) {
            if(!absent) storage::blocked("rename onto an existing entry requires audit");
            return CELL_OK;
        }
        if(absent) return int32_t(CELL_ENOENT);
        if(error==std::errc::permission_denied) return int32_t(CELL_EACCES);
        if(error || std::filesystem::is_symlink(status)) storage::blocked("rename target inspection failed");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(current.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT)) storage::blocked("rename target contains a reparse point");
#endif
        if(!std::filesystem::is_directory(status)) return int32_t(CELL_ENOTDIR);
    }
    storage::blocked("rename target has no final component");
}
static int32_t storage_entry(const char* guest,Entry operation_kind,uint32_t mode=0,uint64_t size=0,int64_t accessed=0,const char* target=nullptr) try {
    const bool directory=operation_kind==Entry::Rmdir,change_mode=operation_kind==Entry::Chmod;
    if(change_mode && ((mode&~0777u) || (mode&0600)!=0600)) storage::blocked("chmod mode requires a verified permission mapping");
    std::lock_guard operation(storage::cache_operation);
    if(storage::volume(guest).first) storage::blocked("FAT remove requires an implemented image operation");
    if(!guest || guest[0]!='/') return int32_t(CELL_ENOENT);
    if(strpbrk(guest,"\\:") || strlen(guest)>=1024) storage::blocked("remove path syntax/length requires audit");
    for(const auto& part:std::filesystem::u8path(guest))
        if(part==".." || part==".") storage::blocked("remove path traversal");
    char translated[1100];
    if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return int32_t(CELL_ENOTMOUNTED);
    const auto path=std::filesystem::u8path(translated);
    std::filesystem::path root,content;std::string mount_name;bool own_cache=false;
    {
        std::lock_guard lock(storage::catalog_mutex);
        content=storage::writable_content_root(guest);
        for(const auto& mount:storage::mounts) if(!strncmp(guest,mount.name.c_str(),mount.name.size()) &&
                (!guest[mount.name.size()] || guest[mount.name.size()]=='/')) {
            if(mount.readonly) return int32_t(CELL_EROFS);
            root=mount.root;mount_name=mount.name;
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
            if(std::filesystem::is_directory(status)) {
                if(!change_mode && operation_kind!=Entry::Utime && operation_kind!=Entry::Rename) return int32_t(CELL_EISDIR);
                if(change_mode && (mode&0700)!=0700) storage::blocked("chmod mode requires a verified permission mapping");
            } else if(!std::filesystem::is_regular_file(status)) storage::blocked("remove file type requires audit");
        }
    }
    if(operation_kind==Entry::Rename) {
        std::filesystem::path renamed;
        if(const auto status=rename_target(target,mount_name,root,renamed)) return status;
#ifdef _WIN32
        const bool moved=MoveFileExW(path.c_str(),renamed.c_str(),MOVEFILE_WRITE_THROUGH);
#elif defined(__APPLE__)
        const bool moved=!renamex_np(path.c_str(),renamed.c_str(),RENAME_EXCL);
#else
        // rename(2) alone would replace an entry created since the check above.
        const bool moved=!syscall(SYS_renameat2,AT_FDCWD,path.c_str(),AT_FDCWD,renamed.c_str(),RENAME_NOREPLACE);
#endif
        if(!moved) storage::blocked("host rename error requires audit");
        std::fprintf(stderr,"[storage] rename '%s' -> '%s'\n",guest,target);return CELL_OK;
    }
    if(operation_kind==Entry::Utime) {
        const auto modified=int64_t(size);
        // UFS2 keeps signed 64-bit seconds; the hosts' common range covers every console clock value.
        if(accessed<0 || modified<0 || accessed>INT64_C(32535215999) || modified>INT64_C(32535215999)) storage::blocked("utime value exceeds the host file system range");
#ifdef _WIN32
        HANDLE file=CreateFileW(path.c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
            OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        const auto convert=[](int64_t seconds) {
            const uint64_t ticks=uint64_t(seconds)*10000000+UINT64_C(116444736000000000);
            return FILETIME{DWORD(ticks),DWORD(ticks>>32)};
        };
        const FILETIME access=convert(accessed),write=convert(modified);
        const bool stamped=file!=INVALID_HANDLE_VALUE && SetFileTime(file,nullptr,&access,&write);
        if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
        if(!stamped) storage::blocked("host utime error requires audit");
#else
        const timespec times[2]={{time_t(accessed),0},{time_t(modified),0}};
        if(utimensat(AT_FDCWD,path.c_str(),times,AT_SYMLINK_NOFOLLOW)) storage::blocked("host utime error requires audit");
#endif
        std::fprintf(stderr,"[storage] utime '%s' accessed=%lld modified=%lld\n",guest,(long long)accessed,(long long)modified);return CELL_OK;
    }
    if(operation_kind==Entry::Truncate) {
        const auto before=std::filesystem::file_size(path);
        if(size>before) {
            storage::Allocation measured;
            const auto status=storage::measure_allocation(guest,measured);
            if(status) return status;
            if(size-before>measured.available*measured.unit) return int32_t(CELL_ENOSPC);
        }
#ifdef _WIN32
        // Growth stays a sparse zero range: the guest reserves space, it has not written any.
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
            OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE) {
            if(GetLastError()==ERROR_ACCESS_DENIED) return int32_t(CELL_EACCES);
            storage::blocked("host truncate open error requires audit");
        }
        DWORD returned=0;LARGE_INTEGER end;end.QuadPart=LONGLONG(size);
        const bool resized=(size<=before || DeviceIoControl(file,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&returned,nullptr)) &&
            SetFilePointerEx(file,end,nullptr,FILE_BEGIN) && SetEndOfFile(file);
        CloseHandle(file);
        if(!resized) storage::blocked("host truncate error requires audit");
#else
        if(truncate(path.c_str(),off_t(size))) storage::blocked("host truncate error requires audit");
#endif
        std::fprintf(stderr,"[storage] truncate '%s' bytes=%llu\n",guest,(unsigned long long)size);return CELL_OK;
    }
    if(change_mode) {
#ifdef _WIN32
        if(!storage::publish_mode(path,mode)) storage::blocked("host filesystem cannot record the guest mode");
#else
        if(chmod(path.c_str(),mode)) storage::blocked("host chmod error requires audit");
#endif
        std::fprintf(stderr,"[storage] chmod '%s' mode=0%o\n",guest,mode);return CELL_OK;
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
extern "C" int32_t ps3_native_storage_rmdir(const char* guest) { return storage_entry(guest,Entry::Rmdir); }
extern "C" int32_t ps3_native_storage_unlink(const char* guest) { return storage_entry(guest,Entry::Unlink); }
extern "C" int32_t ps3_native_storage_chmod(const char* guest,uint32_t mode) { return storage_entry(guest,Entry::Chmod,mode); }
extern "C" int32_t ps3_native_storage_utime(const char* guest,int64_t accessed,int64_t modified) {
    return storage_entry(guest,Entry::Utime,0,uint64_t(modified),accessed);
}
extern "C" int32_t ps3_native_storage_rename(const char* guest,const char* target) {
    return storage_entry(guest,Entry::Rename,0,0,0,target);
}
extern "C" int32_t ps3_native_storage_truncate(const char* guest,uint64_t size) {
    if(size>INT64_MAX) return int32_t(CELL_EINVAL);
    return storage_entry(guest,Entry::Truncate,0,size);
}
// The same resize through an open writable host stream. The file position is kept.
extern "C" int32_t ps3_native_storage_truncate_file(FILE* stream,const char* guest,uint64_t size) {
    if(size>INT64_MAX) return int32_t(CELL_EINVAL);
#ifdef _WIN32
    const auto position=_ftelli64(stream);
    if(position<0 || fflush(stream)) return int32_t(CELL_EIO);
    const auto file=reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream)));LARGE_INTEGER before;
    if(!GetFileSizeEx(file,&before)) return int32_t(CELL_EIO);
    const bool grows=size>uint64_t(before.QuadPart);const uint64_t growth=grows ? size-uint64_t(before.QuadPart) : 0;
#else
    const auto position=ftello(stream);struct stat before;
    if(position<0 || fflush(stream) || fstat(fileno(stream),&before)) return int32_t(CELL_EIO);
    const bool grows=size>uint64_t(before.st_size);const uint64_t growth=grows ? size-uint64_t(before.st_size) : 0;
#endif
    if(grows) {
        storage::Allocation measured;
        if(const auto status=storage::measure_allocation(guest,measured)) return status;
        if(growth>measured.available*measured.unit) return int32_t(CELL_ENOSPC);
    }
#ifdef _WIN32
    DWORD returned=0;FILE_END_OF_FILE_INFO end;end.EndOfFile.QuadPart=LONGLONG(size);
    if((grows && !DeviceIoControl(file,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&returned,nullptr)) ||
       !SetFileInformationByHandle(file,FileEndOfFileInfo,&end,sizeof end) ||
       _fseeki64(stream,position,SEEK_SET)) storage::blocked("host truncate error requires audit");
#else
    if(ftruncate(fileno(stream),off_t(size)) || fseeko(stream,position,SEEK_SET)) storage::blocked("host truncate error requires audit");
#endif
    std::fprintf(stderr,"[storage] truncate '%s' bytes=%llu\n",guest,(unsigned long long)size);return CELL_OK;
}
namespace {
bool file_component(const std::string&);
int32_t open_bound_file(const std::filesystem::path&,const std::filesystem::path&,uint32_t,uint32_t,FILE**);
}
extern "C" int32_t ps3_native_storage_open(const char* guest,uint32_t flags,uint32_t mode,FILE** result) try {
    *result=nullptr;
    constexpr char install_namespace[]="/dev_hdd0/.native-install/";
    if(guest && !std::strncmp(guest,install_namespace,sizeof install_namespace-1))
        return ps3_native_install_open(guest,flags,mode,result);
    if(storage::hdd0_state(guest)!=storage::Hdd0::mounted) {
        if(const auto status=raw_path(guest)) return status;
        if((flags&~3u) || !ppu_process_control_at_least(UINT64_C(0x4000000000000000))) storage::blocked("raw HDD open flags or caller rights require audit");
        auto file=std::make_unique<storage::File>();file->entry=0;file->flags=flags;
        { std::lock_guard lock(storage::catalog_mutex);file->raw=storage::hdd0_raw; }
        *result=reinterpret_cast<FILE*>(file.release());return CELL_OK;
    }
    if(const auto [volume,path]=storage::volume(guest);volume) {
        if((flags&3) && !ppu_process_control_at_least(UINT64_C(0x4000000000000000))) storage::blocked("FAT open caller write rights require audit");
        // This is a backend attachment to the existing kernel FD table, never a stdio stream.
        auto file=std::make_unique<storage::File>();file->volume=volume;file->flags=flags;file->entry=volume->open(path,flags,mode);
        *result=reinterpret_cast<FILE*>(file.release());return CELL_OK;
    }
    std::filesystem::path cache_root;const char* writable_namespace="/dev_hdd1";bool system_owner=false;
    {
        std::lock_guard lock(storage::catalog_mutex);
        if(guest && !std::strncmp(guest,"/dev_hdd1/",10) && !storage::cache_mount.root.empty() &&
           storage::cache_mount.owner==guest_process_current()) cache_root=storage::cache_mount.root;
        if(cache_root.empty()) {
            cache_root=storage::writable_content_root(guest);
            if(!cache_root.empty()) writable_namespace="/dev_hdd0";
        }
        // Root-control system processes own the whole internal HDD, not only one content directory.
        if(cache_root.empty() && guest && !std::strncmp(guest,"/dev_hdd0/",10) && !strpbrk(guest,"\\:") && strlen(guest)<1024 &&
           ppu_process_control_at_least(UINT64_C(0x4000000000000000)))
            for(const auto& mount:storage::mounts) if(mount.name=="/dev_hdd0" && !mount.readonly) {
                cache_root=mount.root;writable_namespace="/dev_hdd0";system_owner=true;
            }
    }
    if(!cache_root.empty()) {
        const uint32_t access=flags&3;
        if((flags&~0x6C3u) || access==3) return (int32_t)CELL_EINVAL;
        if(!access || ((flags&0x80) && !(flags&0x40)) || ((flags&0x40) ? mode!=0600 && !(system_owner && !(mode&~0777u) && (mode&0600)==0600) : mode!=0))
            storage::blocked("cache open flags or private mode require audit");
        for(const auto& part:std::filesystem::u8path(guest).lexically_relative(writable_namespace)) {
            const auto text=part.u8string();
            if(!file_component(std::string((const char*)text.data(),text.size()))) storage::blocked("invalid cache file component");
        }
        char translated[1100];
        if(!ps3_native_storage_translate(guest,translated,sizeof translated,nullptr)) return (int32_t)CELL_ENOTMOUNTED;
        const auto host=std::filesystem::u8path(translated);
        const bool created=system_owner && (flags&0x40) && !std::filesystem::exists(host);
        const auto status=open_bound_file(cache_root,host,flags,0600,result);
        if(created && !status) {
            const auto recorded=ps3_native_storage_chmod(guest,mode);
            if(recorded) { fclose(*result);*result=nullptr;return recorded; }
        }
        return status;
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

// sys_fs_mount/sys_fs_umount for a session whose /dev_hdd0 starts unmounted. Returns 0 when
// the volume is served by the fixed catalog instead.
extern "C" int ps3_native_storage_hdd_mount(const char* device,const char* type,const char* guest,int32_t* result) {
    if(strcmp(guest,"/dev_hdd0") || !getenv("PS3_HDD0_MOUNT")) return 0;
    storage::refresh(nullptr);
    const bool raw=!strcmp(device,"CELL_FS_UTILITY:HDD0") && !strcmp(type,"CELL_FS_SIMPLEFS");
    if(!raw && (strcmp(device,"CELL_FS_IOS:PATA1_HDD_DRIVE") || strcmp(type,"CELL_FS_UFS"))) {
        std::fprintf(stderr,"[native-blocked] HDD mount requires audit device=%s type=%s\n",device,type);std::fflush(stderr);ps3_native_stop();
    }
    {
        std::lock_guard lock(storage::catalog_mutex);
        if(storage::hdd0!=storage::Hdd0::unmounted) { *result=int32_t(CELL_EBUSY);return 1; }
        storage::hdd0=raw ? storage::Hdd0::raw : storage::Hdd0::mounted;
        if(raw) storage::hdd0_raw=std::make_shared<storage::RawVolume>();
    }
    storage::refresh(nullptr);
    std::fprintf(stderr,"[storage] mounted '%s' as %s\n",guest,type);
    *result=CELL_OK;return 1;
}
extern "C" int32_t ps3_native_storage_unmount(const char* guest,int32_t flags,int32_t force) {
    storage::refresh(nullptr);
    std::lock_guard lock(storage::catalog_mutex);
    if(strcmp(guest,"/dev_hdd0") || flags || storage::hdd0!=storage::Hdd0::raw) {
        std::fprintf(stderr,"[native-blocked] unmount requires audit path='%s' flags=%d force=%d\n",guest,flags,force);std::fflush(stderr);ps3_native_stop();
    }
    // An open descriptor holds the volume; a forced unmount detaches it.
    if(!force && storage::hdd0_raw.use_count()>1) return int32_t(CELL_EBUSY);
    storage::hdd0_raw.reset();storage::hdd0=storage::Hdd0::unmounted;
    std::fprintf(stderr,"[storage] unmounted '%s'\n",guest);
    return CELL_OK;
}
extern "C" int32_t ps3_native_fs_existing_mount(const char* device,const char* type,const char* guest,const char* translated) {
    if(ps3_native_storage_volume_path(guest) && !strcmp(device,"CELL_FS_IOS:BUILTIN_FLASH") &&
       !strcmp(type,"CELL_FS_FAT") && (!strcmp(guest,"/dev_flash2") || !strcmp(guest,"/dev_flash3"))) return int32_t(CELL_EBUSY);
    // Configured flash and internal HDD roots are already exposed by the same VFS translator.
    // Retail 4.93 0x296D94..0x296DBC preserves EBUSY for an existing mount.
    char registered[32768];
    const bool bound=ps3_native_storage_translate(guest,registered,sizeof registered,nullptr)!=0;
    std::error_code error;
    const auto actual=fs::canonical(fs::u8path(translated),error);
    const bool served=bound && !error && actual==fs::u8path(registered);
    const auto named=[&](const char* d,const char* t,const char* g) { return !strcmp(device,d) && !strcmp(type,t) && !strcmp(guest,g); };
    // VSH 4.93 0xDA0B0 mounts the internal partitions with these exact names (0x66C8A8, 0x66C9A8).
    if (!served || !(named("CELL_FS_IOS:BUILTIN_FLASH","CELL_FS_FAT","/dev_flash2") || named("CELL_FS_IOS:BUILTIN_FLASH","CELL_FS_FAT","/dev_flash3") ||
        named("CELL_FS_IOS:PATA1_HDD_DRIVE","CELL_FS_UFS","/dev_hdd0") || named("CELL_FS_IOS:PATA1_HDD_DRIVE","CELL_FS_FAT","/dev_hdd1"))) {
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
