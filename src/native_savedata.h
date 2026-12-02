#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace native_savedata {
struct Transaction {
    std::filesystem::path pending, target;
    uint32_t user;
    std::string name;
};
std::unique_ptr<Transaction> begin(uint32_t user, const std::string& name, const uint8_t* metadata);
}
