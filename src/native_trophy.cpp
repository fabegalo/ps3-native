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
#include <algorithm>
#include <mutex>
#include <climits>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace {
std::array<uint8_t,128> modulus;
std::array<uint8_t,64> hmac_key;
uint32_t version;
bool configured;
std::mutex storage_mutex;
struct Text { int32_t language;std::string title,description; };
struct Package { std::string identity; uint64_t size; std::array<uint8_t,32> digest;std::vector<ps3_native_trophy_entry> entries;std::vector<Text> texts; };
std::vector<Package>& packages() { static std::vector<Package> values;return values; }
extern "C" [[noreturn]] void ps3_native_stop();
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] trophy resource: %s\n",reason);std::fflush(stderr);ps3_native_stop();
}
uint32_t read32(const uint8_t* p) { return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3]; }
void write32(uint8_t* p,uint32_t value) { for(unsigned i=0;i<4;++i) p[i]=uint8_t(value>>(24-i*8)); }
uint64_t read64(const uint8_t* p) { uint64_t value=0;for(unsigned i=0;i<8;++i) value=(value<<8)|p[i];return value; }
void write64(uint8_t* p,uint64_t value) { for(unsigned i=0;i<8;++i) p[i]=uint8_t(value>>(56-i*8)); }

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

void ps3_native_trophy_package_register(const char* identity,uint64_t size,const uint8_t* digest,const ps3_native_trophy_entry* entries,uint32_t count) {
    if(!identity || std::strlen(identity)!=12 || !digest || size<64 || size>64*1024*1024) std::abort();
    for(const auto& existing:packages()) if(existing.identity==identity) std::abort();
    if(count>128 || (count && !entries) || std::memcmp(identity,"NPWR",4) || identity[9]!='_') std::abort();
    for(unsigned i=4;i<12;++i) if(i!=9 && (identity[i]<'0' || identity[i]>'9')) std::abort();
    for(unsigned i=0;i<count;++i) {
        const auto& entry=entries[i];
        if(entry.grade<1 || entry.grade>4 || entry.hidden>1 || entry.parent < -1 || entry.parent>=int(count) ||
           entry.parent==int(i) || (entry.parent>=0 && (entry.grade==1 || entries[entry.parent].grade!=1))) std::abort();
    }
    Package value{identity,size,{},{}};std::memcpy(value.digest.data(),digest,32);
    if(count) value.entries.assign(entries,entries+count);
    packages().push_back(std::move(value));
}
void ps3_native_trophy_text_register(const char* identity,int32_t language,const char* title,const char* description) {
    if(!identity || !title || !description || language < -1 || language>99 || std::strlen(title)>=128 || std::strlen(description)>=1024) std::abort();
    for(auto& prepared:packages()) if(prepared.identity==identity) {
        for(const auto& text:prepared.texts) if(text.language==language) std::abort();
        prepared.texts.push_back({language,title,description});return;
    }
    std::abort();
}

namespace {
void check_path(const std::filesystem::path& path) {
    char host[32768];
    if(!ps3_native_storage_translate("/dev_hdd0",host,sizeof host,nullptr)) blocked("native trophy root has no mount");
    const auto root=std::filesystem::u8path(host).lexically_normal();
    const auto relative=path.lexically_relative(root);
    if(relative.empty() || relative.is_absolute()) blocked("trophy transaction escaped storage");
    auto current=root;
    for(const auto& part:relative) {
        if(part=="..") blocked("trophy transaction escaped storage");
        current/=part;std::error_code error;
        const auto status=std::filesystem::symlink_status(current,error);
        if(error && error!=std::errc::no_such_file_or_directory) blocked("cannot inspect trophy transaction path");
        if(std::filesystem::is_symlink(status)) blocked("trophy transaction path contains a link");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(current.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT)) blocked("trophy transaction path contains a reparse point");
#endif
    }
}
#ifdef _WIN32
void check_handle(HANDLE file,const std::filesystem::path& path,bool directory=false) {
    BY_HANDLE_FILE_INFORMATION info{};std::array<wchar_t,32768> final_name{};
    const auto length=GetFinalPathNameByHandleW(file,final_name.data(),DWORD(final_name.size()),FILE_NAME_NORMALIZED);
    if(!GetFileInformationByHandle(file,&info) || info.nNumberOfLinks!=1 ||
       (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) || bool(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=directory ||
       !length || length>=final_name.size()) {
        CloseHandle(file);blocked("invalid trophy transaction handle or link");
    }
    std::wstring final(final_name.data(),length);
    if(final.starts_with(L"\\\\?\\UNC\\")) final=L"\\\\"+final.substr(8);
    else if(final.starts_with(L"\\\\?\\")) final.erase(0,4);
    if(CompareStringOrdinal(final.c_str(),-1,path.c_str(),-1,TRUE)!=CSTR_EQUAL) {
        CloseHandle(file);blocked("trophy transaction handle escaped its path");
    }
}
struct Directory {
    HANDLE handle;
    explicit Directory(const std::filesystem::path& path) : handle(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)) {
        if(handle==INVALID_HANDLE_VALUE) blocked("cannot pin native trophy directory");
        check_handle(handle,path,true);
    }
    ~Directory() { CloseHandle(handle); }
};
std::array<uint8_t,32> digest(const std::vector<uint8_t>& bytes,size_t size) {
    std::array<uint8_t,32> value{};BCRYPT_ALG_HANDLE algorithm=nullptr;
    if(size>bytes.size() || size>ULONG_MAX || BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)
        blocked("trophy integrity provider unavailable");
    const auto result=BCryptHash(algorithm,nullptr,0,const_cast<uint8_t*>(bytes.data()),ULONG(size),value.data(),ULONG(value.size()));
    BCryptCloseAlgorithmProvider(algorithm,0);if(result<0) blocked("trophy integrity digest failed");return value;
}
#endif
std::vector<uint8_t> read_file(const std::filesystem::path& path,size_t limit) {
    check_path(path);
#ifdef _WIN32
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE) blocked("cannot read native trophy state");
    check_handle(file,path);LARGE_INTEGER size{};
    if(!GetFileSizeEx(file,&size) || size.QuadPart<0 || uint64_t(size.QuadPart)>limit) {
        CloseHandle(file);blocked("native trophy file exceeds its validated bounds");
    }
    std::vector<uint8_t> bytes(size_t(size.QuadPart));DWORD count=0;
    const bool read=bytes.empty() || (ReadFile(file,bytes.data(),DWORD(bytes.size()),&count,nullptr) && count==bytes.size());
    const bool closed=CloseHandle(file)!=0;if(!read || !closed) blocked("native trophy read/close failed");return bytes;
#else
    blocked("native trophy storage is not implemented on this platform");
#endif
}
const Package& package(const char* identity) {
    const Package* prepared=nullptr;
    for(const auto& value:packages()) if(value.identity==identity) prepared=&value;
    if(!prepared) blocked("signed package has not been prepared");
    return *prepared;
}
std::vector<uint8_t> package_bytes(const Package& prepared) {
    char guest[160],host[32768];
    std::snprintf(guest,sizeof guest,"/dev_bdvd/PS3_GAME/TROPDIR/%s/TROPHY.TRP",prepared.identity.c_str());
    if(!ps3_native_storage_translate(guest,host,sizeof host,nullptr)) blocked("package has no mounted source");
    std::ifstream input(std::filesystem::u8path(host),std::ios::binary);
    std::vector<uint8_t> bytes(size_t(prepared.size));
    if(!input.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(bytes.size())) || input.peek()!=EOF) blocked("package length changed or source unavailable");
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm=nullptr;uint8_t digest[32];
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) blocked("SHA256 provider unavailable");
    const auto rc=BCryptHash(algorithm,nullptr,0,bytes.data(),ULONG(bytes.size()),digest,32);
    BCryptCloseAlgorithmProvider(algorithm,0);
    if(rc<0) blocked("package hash provider failed");
    if(std::memcmp(digest,prepared.digest.data(),32)) blocked("package changed after signature verification");
#else
    blocked("package hash provider unavailable on this platform");
#endif
    return bytes;
}
std::filesystem::path storage_path(const Package& prepared,uint32_t user) {
    char guest[160],host[32768];
    if(!user) blocked("trophy storage needs a selected local user");
    std::snprintf(guest,sizeof guest,"/dev_hdd0/home/%08u/trophy",user);
    if(!ps3_native_storage_translate(guest,host,sizeof host,nullptr)) blocked("user storage has no mounted source");
    std::error_code error;const auto status=std::filesystem::symlink_status(std::filesystem::u8path(host),error);
    if(error && error!=std::errc::no_such_file_or_directory) blocked("cannot inspect existing trophy storage");
    // Original 0x19C98 state 1 is an absent database. Existing databases need their parser.
    if(std::filesystem::exists(status)) blocked("existing trophy database requires verified installation state");
    // HLE-owned storage is explicit; it never impersonates the protected VSH databases.
    std::snprintf(guest,sizeof guest,"/dev_hdd0/.native-trophies/%08u/%s",user,prepared.identity.c_str());
    if(!ps3_native_storage_translate(guest,host,sizeof host,nullptr)) blocked("native trophy storage has no mounted source");
    return std::filesystem::u8path(host);
}
bool load(const Package& prepared,uint32_t user,std::vector<uint8_t>& state) {
    const auto path=storage_path(prepared,user);check_path(path);
    std::error_code error;const auto status=std::filesystem::symlink_status(path,error);
    if(error==std::errc::no_such_file_or_directory || (!error && !std::filesystem::exists(status))) return false;
    if(error || !std::filesystem::is_directory(status)) blocked("invalid native trophy storage directory");
#ifdef _WIN32
    Directory pinned(path);
#endif
    for(const auto* name:{"state.bin","resources.trp"}) {
        if(!std::filesystem::is_regular_file(std::filesystem::symlink_status(path/name,error)) || error)
            blocked("native trophy transaction contains a non-regular file");
    }
    const size_t body_size=64+8*prepared.entries.size();
    state=read_file(path/"state.bin",body_size+32);
    const bool legacy=state.size()==body_size && !std::memcmp(state.data(),"PS3NTRP1",8);
    const bool current=state.size()==body_size+32 && !std::memcmp(state.data(),"PS3NTRP2",8);
    if((!legacy && !current) || std::memcmp(state.data()+8,prepared.identity.data(),12) ||
       read32(state.data()+20)!=user || std::memcmp(state.data()+24,prepared.digest.data(),32) ||
       read32(state.data()+56)!=prepared.entries.size()) blocked("native trophy database identity/length mismatch");
    if(legacy) {
        if(read32(state.data()+60)) blocked("invalid legacy trophy state flags");
        for(size_t i=64;i<body_size;++i) if(state[i]) blocked("unverified legacy trophy unlock state");
    } else {
#ifdef _WIN32
        const auto integrity=digest(state,body_size);
        if(std::memcmp(integrity.data(),state.data()+body_size,32)) blocked("native trophy unlock integrity mismatch");
#else
        blocked("native trophy integrity provider unavailable");
#endif
        unsigned unlocked=0;for(size_t i=0;i<prepared.entries.size();++i) unlocked+=read64(state.data()+64+8*i)!=0;
        const auto generation=read32(state.data()+60);
        if(!generation || generation>unlocked) blocked("invalid native trophy unlock generation");
    }
    const auto original=package_bytes(prepared);
    const auto cached=read_file(path/"resources.trp",original.size());
    if(cached!=original) blocked("installed trophy assets failed integrity validation");
    return true;
}
void write_file(const std::filesystem::path& path,const std::vector<uint8_t>& bytes) {
#ifdef _WIN32
    check_path(path);
    HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE) blocked("cannot create trophy transaction file");
    check_handle(file,path);
    DWORD written=0;const bool okay=WriteFile(file,bytes.data(),DWORD(bytes.size()),&written,nullptr) && written==bytes.size() && FlushFileBuffers(file);
    const bool closed=CloseHandle(file)!=0;
    if(!okay || !closed) blocked("trophy transaction write/flush failed");
#else
    blocked("durable trophy transaction unavailable on this platform");
#endif
}
}
extern "C" uint32_t ps3_native_trophy_storage_status(const char* identity,uint32_t user) try {
    std::lock_guard lock(storage_mutex);
    const auto& prepared=package(identity);package_bytes(prepared);
    std::vector<uint8_t> state;return load(prepared,user,state)?3:1;
} catch(...) { blocked("host failure while inspecting trophy installation"); }

extern "C" uint64_t ps3_native_trophy_required_space(const char* identity,uint32_t user) try {
    std::lock_guard lock(storage_mutex);
    const auto& prepared=package(identity);package_bytes(prepared);
    std::vector<uint8_t> state;if(load(prepared,user,state)) return 0;
    uint32_t unit;uint64_t blocks;
    if(ps3_native_storage_free_size("/dev_hdd0",&unit,&blocks)) blocked("cannot measure the backing filesystem");
    // Original np_trophy_util 4.93 0xA460/0x5F14: whole TRP plus software reserve.
    const uint64_t required=((prepared.size+0x100000-1)/unit+1)*unit;
    std::fprintf(stderr,"[sysutil-server] trophy required space=%llu package=%llu allocation=%u\n",
        (unsigned long long)required,(unsigned long long)prepared.size,unit);
    return required;
} catch(...) { blocked("host failure while validating required space"); }

extern "C" void ps3_native_trophy_unlock_state_read(const char* identity,uint32_t user,uint32_t* flags,uint32_t* count) try {
    std::lock_guard lock(storage_mutex);
    const auto& prepared=package(identity);std::vector<uint8_t> state;
    if(!flags || !count || !load(prepared,user,state)) blocked("unlock state requires an installed authenticated catalog");
    uint32_t result[4]{};
    // Original np_trophy_util 15B38..15BA4 clears four words and packs ID % 32.
    for(size_t i=0;i<prepared.entries.size();++i) if(read64(state.data()+64+8*i)) result[i/32]|=uint32_t(1)<<(i%32);
    std::memcpy(flags,result,sizeof result);*count=uint32_t(prepared.entries.size());
} catch(...) { blocked("host failure while reading trophy unlock state"); }

extern "C" void ps3_native_trophy_game_info_read(const char* identity,uint32_t user,int32_t language,ps3_native_trophy_game_info* output) try {
    std::lock_guard lock(storage_mutex);
    const auto& prepared=package(identity);std::vector<uint8_t> state;
    if(!output || !load(prepared,user,state)) blocked("game info requires an installed authenticated catalog");
    const Text* selected=nullptr;
    // Original np_trophy_util 2B1B0..2B2A0: TROP_%02d.SFM, then TROP.SFM.
    for(const auto& text:prepared.texts) if(text.language==language) selected=&text;
    if(!selected) for(const auto& text:prepared.texts) if(text.language==-1) selected=&text;
    if(!selected) blocked("game title has no authenticated localization or default");
    ps3_native_trophy_game_info result{};
    for(size_t i=0;i<prepared.entries.size();++i) {
        const auto grade=prepared.entries[i].grade;
        ++result.total[0];++result.total[grade];
        if(read64(state.data()+64+8*i)) { ++result.unlocked[0];++result.unlocked[grade]; }
    }
    std::memcpy(result.title,selected->title.c_str(),selected->title.size()+1);
    std::memcpy(result.description,selected->description.c_str(),selected->description.size()+1);
    *output=result;
} catch(...) { blocked("host failure while reading trophy game info"); }

extern "C" void ps3_native_trophy_install(const char* identity,uint32_t user,uint8_t* unlocked,uint64_t* times,uint32_t* count,
    ps3_native_trophy_progress progress,void* argument) try {
    std::lock_guard lock(storage_mutex);
    const auto& prepared=package(identity);
    if(prepared.entries.empty()) blocked("installation requires an authenticated trophy catalog");
    const auto bytes=package_bytes(prepared);
    std::vector<uint8_t> state;
    if(!load(prepared,user,state)) {
        const auto path=storage_path(prepared,user);
        const auto pending=path.parent_path()/(prepared.identity+".pending");
        check_path(path);check_path(pending);
        std::filesystem::create_directories(path.parent_path());
        if(!std::filesystem::create_directory(pending)) blocked("pending trophy transaction needs recovery; preserving its files");
        state.assign(64+8*prepared.entries.size(),0);
        std::memcpy(state.data(),"PS3NTRP1",8);std::memcpy(state.data()+8,identity,12);
        write32(state.data()+20,user);std::memcpy(state.data()+24,prepared.digest.data(),32);write32(state.data()+56,uint32_t(prepared.entries.size()));
        progress(argument,5,0,2);
        write_file(pending/"resources.trp",bytes);progress(argument,6,1,2);
        write_file(pending/"state.bin",state);progress(argument,6,2,2);
#ifdef _WIN32
        if(!MoveFileExW(pending.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH)) {
            const DWORD error=GetLastError();
            std::fprintf(stderr,"[trophy-storage] initial commit Win32 error=%lu\n",error);
            blocked("trophy transaction commit failed; preserving pending files");
        }
#else
        blocked("atomic trophy transaction unavailable on this platform");
#endif
        progress(argument,7,2,2);
    }
    *count=uint32_t(prepared.entries.size());
    for(unsigned i=0;i<*count;++i) {
        uint64_t tick=0;for(unsigned j=0;j<8;++j) tick=tick<<8|state[64+8*i+j];
        times[i]=tick;unlocked[i]=tick!=0;
    }
    std::fprintf(stderr,"[sysutil-server] native trophy installation committed user=%08u identity=%s trophies=%u\n",user,identity,*count);
} catch(...) { blocked("host failure during trophy transaction; existing state preserved"); }
extern "C" uint32_t ps3_native_trophy_unlock(const char* identity,uint32_t user,uint32_t id,uint64_t tick,
    int32_t* platinum,uint8_t* unlocked,uint64_t* times,uint32_t* count) try {
    std::lock_guard lock(storage_mutex);
    const auto& prepared=package(identity);
    if(id>=prepared.entries.size()) return PS3_NATIVE_TROPHY_INVALID_ID;
    if(!tick || !platinum || !unlocked || !times || !count) blocked("unlock needs a real timestamp and validated host outputs");
    std::vector<uint8_t> state;
    if(!load(prepared,user,state)) blocked("registered native trophy installation disappeared");
    if(read64(state.data()+64+8*id)) return PS3_NATIVE_TROPHY_ALREADY_UNLOCKED;
    if(prepared.entries[id].grade==1) return PS3_NATIVE_TROPHY_DIRECT_PLATINUM;
    const auto path=storage_path(prepared,user);check_path(path);
#ifdef _WIN32
    Directory pinned(path);
    const size_t body_size=64+8*prepared.entries.size();
    const auto previous=state;
    state.resize(body_size+32);std::memcpy(state.data(),"PS3NTRP2",8);
    const uint32_t generation=read32(previous.data()+60);
    if(generation==UINT32_MAX) blocked("native trophy generation overflow");
    write32(state.data()+60,generation+1);write64(state.data()+64+8*id,tick);
    int32_t awarded=-1;
    const int32_t parent=prepared.entries[id].parent;
    if(parent>=0 && !read64(state.data()+64+8*uint32_t(parent))) {
        bool complete=true;
        for(unsigned child=0;child<prepared.entries.size();++child)
            if(prepared.entries[child].parent==parent && !read64(state.data()+64+8*child)) complete=false;
        if(complete) {
            // Original np_trophy_util 17C14..17C50/15668 advances the same
            // captured clock pair by one second for the automatic parent.
            if(tick>UINT64_MAX-1000000) blocked("automatic platinum timestamp overflow");
            write64(state.data()+64+8*uint32_t(parent),tick+1000000);awarded=parent;
        }
    }
    const auto integrity=digest(state,body_size);
    std::memcpy(state.data()+body_size,integrity.data(),integrity.size());
    const auto pending=path/"state.pending";
    write_file(pending,state);
    if(read_file(path/"state.bin",body_size+32)!=previous || read_file(pending,body_size+32)!=state)
        blocked("native trophy state changed before publication; preserving pending state");
    if(!MoveFileExW(pending.c_str(),(path/"state.bin").c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        blocked("native trophy unlock commit failed; preserving original and pending state");
    *platinum=awarded;*count=uint32_t(prepared.entries.size());
    for(unsigned i=0;i<*count;++i) { times[i]=read64(state.data()+64+8*i);unlocked[i]=times[i]!=0; }
    std::fprintf(stderr,"[sysutil-server] native trophy unlock committed user=%08u identity=%s id=%u platinum=%d clock=ordinary-rtc format=PS3NTRP2\n",
        user,identity,id,awarded);
    return PS3_NATIVE_TROPHY_UNLOCKED;
#else
    blocked("durable trophy unlock unavailable on this platform");
#endif
} catch(...) { blocked("host failure during trophy unlock; existing state preserved"); }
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
