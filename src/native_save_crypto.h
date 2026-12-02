#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace native_save_crypto {
using Key = std::array<uint8_t,16>;
inline constexpr size_t header_size=56;
inline constexpr size_t max_plaintext_size=64u*1024u*1024u;

// Private native persistence format; neither PS3 PFD nor a device identity.
// Failure clears output. The storage API never accepts a caller-selected nonce.
bool seal(uint32_t user,std::string_view save,std::string_view name,const Key& key,
          std::span<const uint8_t> plaintext,std::vector<uint8_t>& output) noexcept;
bool open(uint32_t user,std::string_view save,std::string_view name,const Key& key,
          std::span<const uint8_t> container,std::vector<uint8_t>& output) noexcept;
}
