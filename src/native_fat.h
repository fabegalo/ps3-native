#pragma once
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace native_fat {
// On-disk values are little endian; guest stat is encoded separately.
struct Stat { uint32_t mode, uid, gid; int64_t atime, mtime, ctime; uint64_t size, block; };
struct Error { int32_t code; };
class Volume {
public:
    explicit Volume(const std::filesystem::path&);
    ~Volume();
    Volume(const Volume&)=delete;
    Volume& operator=(const Volume&)=delete;
    Stat stat(const std::string&);
    void mkdir(const std::string&, uint32_t);
    void directory(const std::string&);
    bool readdir(const std::string&,uint32_t&,uint8_t*);
    uint32_t open(const std::string&,uint32_t,uint32_t);
    uint32_t read(uint32_t,uint64_t,void*,uint32_t);
    uint32_t write(uint32_t,uint64_t,const void*,uint32_t);
    uint64_t size(uint32_t);
    Stat fstat(uint32_t);
    void sync();
private:
    std::filesystem::path path;
    intptr_t lease=-1;
    std::mutex mutex;
    std::vector<uint8_t> bytes;
    uint32_t fat=0, fat_bytes=0, root=0, data=0, clusters=0, cluster_bytes=0, root_entries=0;
    void validate();
    void persist(bool create);
    uint16_t word(size_t) const;
    void word(size_t,uint16_t);
    uint32_t cluster_offset(uint16_t) const;
    std::vector<uint16_t> chain(uint16_t) const;
    std::vector<uint32_t> slots(uint16_t) const;
    uint32_t lookup(const std::string&) const;
    uint16_t allocate();
    Stat entry_stat(uint32_t) const;
    std::string name(uint32_t,const std::vector<uint32_t>&,size_t) const;
    uint32_t create(uint16_t,const std::string&,uint8_t);
};
}
