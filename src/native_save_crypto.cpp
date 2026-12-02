#include "native_save_crypto.h"
#include <algorithm>
#include <cstring>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

namespace native_save_crypto {
namespace {
constexpr uint8_t magic[]={'P','S','3','N','S','C','0','1'};
constexpr char domain[]="ps3-native.secure-save";
void discard(std::vector<uint8_t>& bytes) noexcept {
    // Authentication failure must never expose even a partial plaintext.
    volatile uint8_t* data=bytes.data();
    for(size_t i=0;i<bytes.size();++i) data[i]=0;
    bytes.clear();
}
void put32(uint8_t* out,uint32_t value) {
    for(unsigned i=0;i<4;++i) out[i]=uint8_t(value>>(24-8*i));
}
uint32_t get32(const uint8_t* in) {
    uint32_t value=0;for(unsigned i=0;i<4;++i) value=(value<<8)|in[i];return value;
}
void put64(uint8_t* out,uint64_t value) {
    for(unsigned i=0;i<8;++i) out[i]=uint8_t(value>>(56-8*i));
}
uint64_t get64(const uint8_t* in) {
    uint64_t value=0;for(unsigned i=0;i<8;++i) value=(value<<8)|in[i];return value;
}
bool identity(uint32_t user,std::string_view save,std::string_view name,const Key& key) {
    return user && !save.empty() && save.size()<32 && !name.empty() && name.size()<=12 &&
        save.find('\0')==save.npos && name.find('\0')==name.npos &&
        std::any_of(key.begin(),key.end(),[](uint8_t b) { return b!=0; });
}
std::vector<uint8_t> associated(uint32_t user,std::string_view save,std::string_view name,
                                std::span<const uint8_t> header) {
    std::vector<uint8_t> aad;
    aad.insert(aad.end(),domain,domain+sizeof domain);
    aad.insert(aad.end(),header.begin(),header.end());
    auto word=[&](uint32_t value) { const auto p=aad.size();aad.resize(p+4);put32(aad.data()+p,value); };
    word(user);word(uint32_t(save.size()));aad.insert(aad.end(),save.begin(),save.end());
    word(uint32_t(name.size()));aad.insert(aad.end(),name.begin(),name.end());
    return aad;
}
#ifdef _WIN32
struct Cipher {
    BCRYPT_ALG_HANDLE algorithm=nullptr;
    BCRYPT_KEY_HANDLE key=nullptr;
    ~Cipher() { if(key) BCryptDestroyKey(key);if(algorithm) BCryptCloseAlgorithmProvider(algorithm,0); }
};
// Nonce injection stays private and is exercised only by independent known-answer tests.
bool crypt(bool encrypt,const Key& key,std::span<const uint8_t,12> nonce,
           std::span<const uint8_t> aad,std::span<const uint8_t> input,
           std::span<uint8_t,16> tag,std::vector<uint8_t>& output) {
    if(input.size()>max_plaintext_size || aad.size()>UINT32_MAX) return false;
    Cipher cipher;
    if(BCryptOpenAlgorithmProvider(&cipher.algorithm,BCRYPT_AES_ALGORITHM,MS_PRIMITIVE_PROVIDER,0)<0 ||
       BCryptSetProperty(cipher.algorithm,BCRYPT_CHAINING_MODE,
           reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),sizeof(BCRYPT_CHAIN_MODE_GCM),0)<0 ||
       BCryptGenerateSymmetricKey(cipher.algorithm,&cipher.key,nullptr,0,
           const_cast<PUCHAR>(key.data()),ULONG(key.size()),0)<0) return false;
    output.resize(input.size());
    uint8_t empty=0;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth;BCRYPT_INIT_AUTH_MODE_INFO(auth);
    auth.pbNonce=const_cast<PUCHAR>(nonce.data());auth.cbNonce=ULONG(nonce.size());
    auth.pbAuthData=const_cast<PUCHAR>(aad.data());auth.cbAuthData=ULONG(aad.size());
    auth.pbTag=tag.data();auth.cbTag=ULONG(tag.size());
    auto source=input.empty()?&empty:const_cast<PUCHAR>(input.data());
    auto target=output.empty()?&empty:output.data();
    ULONG count=0;
    const auto status=encrypt ?
        BCryptEncrypt(cipher.key,source,ULONG(input.size()),&auth,nullptr,0,target,ULONG(output.size()),&count,0) :
        BCryptDecrypt(cipher.key,source,ULONG(input.size()),&auth,nullptr,0,target,ULONG(output.size()),&count,0);
    if(status<0 || count!=input.size()) { discard(output);return false; }
    return true;
}
#endif
}
bool seal(uint32_t user,std::string_view save,std::string_view name,const Key& key,
          std::span<const uint8_t> plaintext,std::vector<uint8_t>& output) noexcept try {
    if(!identity(user,save,name,key) || plaintext.size()>max_plaintext_size) { discard(output);return false; }
#ifdef _WIN32
    std::vector<uint8_t> container(header_size);
    std::copy(std::begin(magic),std::end(magic),container.begin());
    put32(container.data()+8,1); // Native format version.
    put32(container.data()+12,0); // Secure file type, authenticated as part of the header.
    put64(container.data()+16,plaintext.size());
    if(BCryptGenRandom(nullptr,container.data()+24,12,BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0) { discard(output);return false; }
    const auto aad=associated(user,save,name,std::span(container).first(40));
    std::vector<uint8_t> encrypted;
    if(!crypt(true,key,std::span<const uint8_t,12>(container.data()+24,12),aad,plaintext,
              std::span<uint8_t,16>(container.data()+40,16),encrypted)) { discard(output);return false; }
    container.insert(container.end(),encrypted.begin(),encrypted.end());
    discard(output);output.swap(container);return true;
#else
    discard(output);return false;
#endif
} catch(...) { discard(output);return false; }

bool open(uint32_t user,std::string_view save,std::string_view name,const Key& key,
          std::span<const uint8_t> container,std::vector<uint8_t>& output) noexcept try {
    if(!identity(user,save,name,key) || container.size()<header_size ||
       container.size()>header_size+max_plaintext_size ||
       std::memcmp(container.data(),magic,sizeof magic) || get32(container.data()+8)!=1 ||
       get32(container.data()+12) || get32(container.data()+36) ||
       get64(container.data()+16)!=container.size()-header_size) { discard(output);return false; }
#ifdef _WIN32
    const auto aad=associated(user,save,name,container.first(40));
    std::array<uint8_t,16> tag;std::copy_n(container.data()+40,tag.size(),tag.begin());
    std::vector<uint8_t> plaintext;
    if(!crypt(false,key,std::span<const uint8_t,12>(container.data()+24,12),aad,
              container.subspan(header_size),tag,plaintext)) { discard(output);return false; }
    discard(output);output.swap(plaintext);return true;
#else
    discard(output);return false;
#endif
} catch(...) { discard(output);return false; }
}
