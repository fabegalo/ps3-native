// Host block-device queries kept apart from guest storage: Apple framework
// headers declare global names that must not meet the runtime headers.
#include <cstdint>
#include <cstring>
#if defined(__linux__)
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#elif defined(__APPLE__)
#include <sys/param.h>
#include <sys/mount.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/storage/IOMedia.h>
#endif

// Logical sector size of the block device backing `path`, or 0 when the host
// exposes none (tmpfs, overlay, network mounts). Windows measures through
// GetDiskFreeSpaceW in native_storage.cpp.
extern "C" uint64_t ps3_native_host_logical_sector(const char* path) {
    if(!path || !*path) return 0;
#if defined(__linux__)
    struct stat info{};
    if(::stat(path,&info)) return 0;
    const auto device="/sys/dev/block/"+std::to_string(major(info.st_dev))+":"+std::to_string(minor(info.st_dev));
    const auto read=[](const std::string& file) { std::ifstream in(file);uint64_t value=0;return in >> value ? value : 0; };
    if(const auto value=read(device+"/queue/logical_block_size")) return value;
    // A partition has no queue of its own; the kernel resolves .. through the device symlink.
    if(std::ifstream(device+"/partition")) return read(device+"/../queue/logical_block_size");
    return 0;
#elif defined(__APPLE__)
    struct statfs info{};
    if(::statfs(path,&info) || std::strncmp(info.f_mntfromname,"/dev/",5)) return 0;
    const io_service_t media=IOServiceGetMatchingService(MACH_PORT_NULL,IOBSDNameMatching(MACH_PORT_NULL,0,info.f_mntfromname+5));
    if(!media) return 0;
    int64_t value=0;
    if(const CFTypeRef property=IORegistryEntryCreateCFProperty(media,CFSTR(kIOMediaPreferredBlockSizeKey),kCFAllocatorDefault,0)) {
        if(CFGetTypeID(property)!=CFNumberGetTypeID() || !CFNumberGetValue(static_cast<CFNumberRef>(property),kCFNumberSInt64Type,&value)) value=0;
        CFRelease(property);
    }
    IOObjectRelease(media);
    return value>0 ? uint64_t(value) : 0;
#else
    return 0;
#endif
}
