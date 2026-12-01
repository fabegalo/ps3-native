#include "native_trophy.h"
#include <array>
#include <cstring>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace {
std::array<uint8_t,128> modulus;
std::array<uint8_t,64> hmac_key;
uint32_t version;
bool configured;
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
