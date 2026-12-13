#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <span>
#include <array>
#include <vector>
#include "native_save_crypto.h"

namespace native_savedata {
struct FileRecord { std::string name;uint32_t type;uint64_t size;std::array<uint8_t,32> digest; };
struct FileStat { FileRecord record;std::array<uint64_t,3> times{}; };
struct Generation {
    std::array<uint8_t,32> state{},index{};
    bool operator==(const Generation&) const = default;
};
struct Snapshot {
    bool exists=false;
    Generation generation;
    std::array<uint8_t,1552> metadata{};
    std::array<uint64_t,3> times{};
    std::vector<FileStat> files;
};
Snapshot inspect(uint32_t user,const std::string& name);
std::vector<std::string> names(uint32_t user,const std::string& prefix);
struct Transaction {
    std::filesystem::path root,pending,target,previous,recovery;
    uint32_t user;
    std::string name;
    std::array<uint8_t,1636> state{};
    std::vector<FileRecord> records;
    bool replace=false;
    Generation original;
};
std::unique_ptr<Transaction> begin(uint32_t user, const std::string& name, const uint8_t* metadata,uint32_t recreate=1,
                                   const Generation* expected=nullptr);
void commit(Transaction& transaction);
struct ReadResult { uint32_t status=0;std::vector<uint8_t> bytes; };
ReadResult read(uint32_t user,const std::string& save,const std::string& name,uint32_t type,
                uint32_t offset,uint32_t size,std::span<const uint8_t,16> key);
struct Write {
    void* handle=nullptr;
    uint32_t expected=0,received=0,operation=0;
    Transaction* owner=nullptr;
    std::string name;
    uint32_t type=0,offset=0;
    std::filesystem::path path,temporary;
    native_save_crypto::Key key{};
    std::vector<uint8_t> plaintext;
    bool existed=false;
    std::array<uint8_t,32> previous{};
    ~Write();
    void append(std::span<const uint8_t> bytes);
    uint32_t finish();
};
std::unique_ptr<Write> open_write(Transaction& transaction,const std::string& name,uint32_t type,
                                uint32_t operation,uint32_t offset,uint32_t size,
                                std::span<const uint8_t,16> key);
}
