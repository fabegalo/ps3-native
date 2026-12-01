#include "native_trophy.h"
#include "native_storage.h"
#include <array>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>
#include <string>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace {
std::array<uint8_t,128> modulus;
std::array<uint8_t,64> hmac_key;
uint32_t version;
bool configured;
struct Package { std::string identity; uint64_t size; std::array<uint8_t,32> digest; };
std::vector<Package>& packages() { static std::vector<Package> values;return values; }
extern "C" [[noreturn]] void ps3_native_stop();
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] trophy resource: %s\n",reason);std::fflush(stderr);ps3_native_stop();
}
uint32_t read32(const uint8_t* p) { return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3]; }
#ifdef _WIN32
bool sha1(const uint8_t* data, ULONG size, uint8_t* digest, bool keyed) {
    BCRYPT_ALG_HANDLE algorithm=nullptr;
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA1_ALGORITHM,nullptr,keyed?BCRYPT_ALG_HANDLE_HMAC_FLAG:0)<0) return false;
    const auto rc=BCryptHash(algorithm,keyed?hmac_key.data():nullptr,keyed?ULONG(hmac_key.size()):0,
        const_cast<uint8_t*>(data),size,digest,20);
    BCryptCloseAlgorithmProvider(algorithm,0);return rc>=0;
}

#endif
}

void ps3_native_trophy_package_register(const char* identity,uint64_t size,const uint8_t* digest) {
    if(!identity || std::strlen(identity)!=12 || !digest || size<64 || size>64*1024*1024) std::abort();
    for(const auto& existing:packages()) if(existing.identity==identity) std::abort();
    Package value{identity,size,{}};std::memcpy(value.digest.data(),digest,32);packages().push_back(value);
}

extern "C" uint64_t ps3_native_trophy_required_space(const char* identity,uint32_t user) try {
    const Package* prepared=nullptr;
    for(const auto& value:packages()) if(value.identity==identity) prepared=&value;
    if(!prepared) blocked("signed package has not been prepared");
    char guest[160],host[32768];
    std::snprintf(guest,sizeof guest,"/dev_bdvd/PS3_GAME/TROPDIR/%s/TROPHY.TRP",identity);
    if(!ps3_native_storage_translate(guest,host,sizeof host,nullptr)) blocked("package has no mounted source");
    std::ifstream input(std::filesystem::u8path(host),std::ios::binary);
    std::vector<uint8_t> bytes(size_t(prepared->size));
    if(!input.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(bytes.size())) || input.peek()!=EOF) blocked("package length changed or source unavailable");
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm=nullptr;uint8_t digest[32];
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) blocked("SHA256 provider unavailable");
    const auto rc=BCryptHash(algorithm,nullptr,0,bytes.data(),ULONG(bytes.size()),digest,32);
    BCryptCloseAlgorithmProvider(algorithm,0);
    if(rc<0) blocked("package hash provider failed");
    if(std::memcmp(digest,prepared->digest.data(),32)) blocked("package changed after signature verification");
#else
    blocked("package hash provider unavailable on this platform");
#endif
    if(!user) blocked("required space needs a selected local user");
    std::snprintf(guest,sizeof guest,"/dev_hdd0/home/%08u/trophy",user);
    if(!ps3_native_storage_translate(guest,host,sizeof host,nullptr)) blocked("user storage has no mounted source");
    std::error_code error;const auto status=std::filesystem::symlink_status(std::filesystem::u8path(host),error);
    if(error && error!=std::errc::no_such_file_or_directory) blocked("cannot inspect existing trophy storage");
    // Original 0x19C98 state 1 is an absent database. Existing databases need their parser.
    if(std::filesystem::exists(status)) blocked("existing trophy database requires verified installation state");
    uint32_t unit;uint64_t blocks;
    if(ps3_native_storage_free_size("/dev_hdd0",&unit,&blocks)) blocked("cannot measure the backing filesystem");
    // Original np_trophy_util 4.93 0xA460/0x5F14: whole TRP plus software reserve.
    const uint64_t required=((prepared->size+0x100000-1)/unit+1)*unit;
    std::fprintf(stderr,"[sysutil-server] trophy required space=%llu package=%llu allocation=%u\n",
        (unsigned long long)required,(unsigned long long)prepared->size,unit);
    return required;
} catch(...) { blocked("host failure while validating required space"); }
void ps3_native_trophy_reference(uint32_t wire_version,const uint8_t* n,const uint8_t* key) {
    if(configured || !n || !key || !(n[0]&0x80) || !(n[127]&1)) std::abort();
    std::memcpy(modulus.data(),n,modulus.size());std::memcpy(hmac_key.data(),key,hmac_key.size());
    version=wire_version;configured=true;
}

extern "C" int ps3_native_trophy_signature(const uint8_t* communication,const uint8_t* signature) {
    if(!configured) return -1;
    // Original np_trophy_util 4.93 0x2B464..0x2B6CC, sdk 0x8F924 and 0x5EFB0C.
    if(read32(signature)!=0xB9DDE13B || (uint32_t(signature[4])<<8|signature[5])!=version) return 0;
    for(unsigned i=6;i<12;++i) if(signature[i]) return 0;
#ifdef _WIN32
    std::array<uint8_t,44> signed_bytes{};
    std::memcpy(signed_bytes.data(),communication,12);std::memcpy(signed_bytes.data()+12,signature,12);
    uint8_t authentication[20],digest[20];
    if(!sha1(signed_bytes.data(),24,authentication,true)) return -1;
    unsigned difference=0;for(unsigned i=0;i<20;++i) difference|=authentication[i]^signature[12+i];
    if(difference) return 0;
    std::memcpy(signed_bytes.data()+24,signature+12,20);
    if(!sha1(signed_bytes.data(),44,digest,false)) return -1;
    std::array<uint8_t,sizeof(BCRYPT_RSAKEY_BLOB)+3+128> blob{};
    const BCRYPT_RSAKEY_BLOB header{BCRYPT_RSAPUBLIC_MAGIC,1024,3,128,0,0};
    std::memcpy(blob.data(),&header,sizeof header);blob[sizeof header]=1;blob[sizeof header+2]=1;
    std::memcpy(blob.data()+sizeof header+3,modulus.data(),modulus.size());
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_KEY_HANDLE key=nullptr;
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_RSA_ALGORITHM,nullptr,0)<0) return -1;
    auto rc=BCryptImportKeyPair(algorithm,nullptr,BCRYPT_RSAPUBLIC_BLOB,&key,blob.data(),ULONG(blob.size()),0);
    if(rc<0) { BCryptCloseAlgorithmProvider(algorithm,0);return -1; }
    BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA1_ALGORITHM};
    rc=BCryptVerifySignature(key,&padding,digest,sizeof digest,const_cast<uint8_t*>(signature)+32,128,BCRYPT_PAD_PKCS1);
    BCryptDestroyKey(key);BCryptCloseAlgorithmProvider(algorithm,0);
    if(rc==NTSTATUS(0xC000A000u)) return 0; // STATUS_INVALID_SIGNATURE
    return rc>=0?1:-1;
#else
    return -1;
#endif
}
