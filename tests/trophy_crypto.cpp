#include "native_trophy.h"
#include "sceNpTrophy.h"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <cstdlib>
extern "C" int32_t ps3_native_trophy_destroy_handle_host(int32_t);
extern "C" int32_t ps3_native_trophy_destroy_context_host(int32_t);

namespace {
BCRYPT_KEY_HANDLE signing_key;
std::array<uint8_t,64> own_key;
void require(NTSTATUS status) { if(status<0) std::abort(); }
void hash(const uint8_t* bytes,ULONG size,uint8_t* digest,bool keyed) {
    BCRYPT_ALG_HANDLE algorithm=nullptr;
    require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA1_ALGORITHM,nullptr,keyed?BCRYPT_ALG_HANDLE_HMAC_FLAG:0));
    require(BCryptHash(algorithm,keyed?own_key.data():nullptr,keyed?ULONG(own_key.size()):0,
        const_cast<uint8_t*>(bytes),size,digest,20));BCryptCloseAlgorithmProvider(algorithm,0);
}
}
void own_trophy_signature(uint8_t* signature) {
    if(!signing_key) {
        BCRYPT_ALG_HANDLE algorithm=nullptr;
        require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_RSA_ALGORITHM,nullptr,0));
        require(BCryptGenerateKeyPair(algorithm,&signing_key,1024,0));require(BCryptFinalizeKeyPair(signing_key,0));
        std::array<uint8_t,sizeof(BCRYPT_RSAKEY_BLOB)+3+128> blob{};ULONG written=0;
        require(BCryptExportKey(signing_key,nullptr,BCRYPT_RSAPUBLIC_BLOB,blob.data(),ULONG(blob.size()),&written,0));
        if(written!=blob.size()) std::abort();own_key.fill(0x42);
        ps3_native_trophy_reference(256,blob.data()+sizeof(BCRYPT_RSAKEY_BLOB)+3,own_key.data());
        BCryptCloseAlgorithmProvider(algorithm,0);
    }
    std::memset(signature,0,160);const uint8_t header[]={0xB9,0xDD,0xE1,0x3B,1,0};std::memcpy(signature,header,sizeof header);
    std::array<uint8_t,44> message{};std::memcpy(message.data(),"NPWR00001_00",12);std::memcpy(message.data()+12,signature,12);
    hash(message.data(),24,signature+12,true);std::memcpy(message.data()+24,signature+12,20);
    uint8_t digest[20];hash(message.data(),44,digest,false);ULONG written=0;
    BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA1_ALGORITHM};
    require(BCryptSignHash(signing_key,&padding,digest,20,signature+32,128,&written,BCRYPT_PAD_PKCS1));
    if(written!=128) std::abort();
}
namespace {
void own_package(const ps3_native_trophy_entry* entries,uint32_t count) {
    std::array<uint8_t,8193> bytes;bytes.fill(0x51);uint8_t digest[32];BCRYPT_ALG_HANDLE algorithm=nullptr;
    require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0));
    require(BCryptHash(algorithm,nullptr,0,bytes.data(),ULONG(bytes.size()),digest,32));
    BCryptCloseAlgorithmProvider(algorithm,0);ps3_native_trophy_package_register("NPWR00001_00",bytes.size(),digest,entries,count);
}
}
void own_trophy_package() {
    const ps3_native_trophy_entry entries[]={{1,0,-1},{4,1,0}};own_package(entries,2);
}
void own_trophy_unlock_package() {
    const ps3_native_trophy_entry entries[]={{1,0,-1},{4,1,0},{4,0,0}};own_package(entries,3);
}
void own_trophy_info_package() {
    const ps3_native_trophy_entry entries[]={{1,0,-1},{2,0,-1},{3,0,-1},{4,0,-1}};own_package(entries,4);
    ps3_native_trophy_text_register("NPWR00001_00",-1,"Own title","Own description");
    ps3_native_trophy_text_register("NPWR00001_00",17,"A\xC3\xA7\xC3\xA3o","Descri\xC3\xA7\xC3\xA3o");
}
void own_trophy_state_package() {
    std::array<ps3_native_trophy_entry,128> entries;
    entries.fill({4,0,-1});own_package(entries.data(),uint32_t(entries.size()));
}
int own_trophy_test() {
    const auto* id=(const uint8_t*)"NPWR00001_00";std::array<uint8_t,160> signature{};
    if(ps3_native_trophy_signature(id,signature.data())!=-1) return 1;
    own_trophy_signature(signature.data());
    if(ps3_native_trophy_signature(id,signature.data())!=1) return 2;
    for(unsigned offset:{0u,4u,6u,12u,31u,32u,159u}) {
        signature[offset]^=1;
        if(ps3_native_trophy_signature(id,signature.data())!=0) return 3;
        signature[offset]^=1;
    }
    if(ps3_native_trophy_signature((const uint8_t*)"NPWR00002_00",signature.data())!=0) return 4;
    SceNpCommunicationId communication{};std::memcpy(communication.data,"NPWR00001",9);
    SceNpTrophyContext context=0x1234;signature[40]^=1;
    if(uint32_t(sceNpTrophyCreateContextHost(&context,&communication,signature.data()))!=0x80022918 || context!=0x1234) return 5;
    signature[40]^=1;
    uint64_t space=0x12345678;
    if(uint32_t(sceNpTrophyRequiredSpaceHost(1,0,1,&space))!=0x80022906 || space!=0x12345678) return 10;
    if(uint32_t(sceNpTrophyRequiredSpaceHost(1,1,1,&space))!=0x80022911 || space!=0x12345678) return 11;
    if(uint32_t(sceNpTrophyRequiredSpaceHost(0,1,1,&space))!=0x80022911 || space!=0x12345678) return 12;
    for(int i=1;i<=4;++i) if(sceNpTrophyCreateContextHost(&context,&communication,signature.data()) || context!=i) return 6;
    context=0x1234;
    if(uint32_t(sceNpTrophyCreateContextHost(&context,&communication,signature.data()))!=0x80022907 || context!=0x1234) return 7;
    for(int i=1;i<=4;++i) if(sceNpTrophyCreateHandleHost(&context) || context!=i) return 8;
    context=0x1234;
    if(uint32_t(sceNpTrophyCreateHandleHost(&context))!=0x80022907 || context!=0x1234) return 9;
    if(ps3_native_trophy_destroy_handle_host(3) || uint32_t(ps3_native_trophy_destroy_handle_host(3))!=0x80022911 ||
       uint32_t(ps3_native_trophy_destroy_handle_host(0))!=0x80022906 || sceNpTrophyCreateHandleHost(&context) || context!=3) return 13;
    if(ps3_native_trophy_destroy_context_host(2) || uint32_t(ps3_native_trophy_destroy_context_host(2))!=0x8002290A ||
       uint32_t(ps3_native_trophy_destroy_context_host(0))!=0x80022906 ||
       sceNpTrophyCreateContextHost(&context,&communication,signature.data()) || context!=2) return 14;
    puts("Trophy authentication: generated RSA signatures, HMAC/identity/header mutations, real context exhaustion");return 0;
}
