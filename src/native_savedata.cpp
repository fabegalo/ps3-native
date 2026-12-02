#include "native_savedata.h"
#include "native_storage.h"
#include <array>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

extern "C" [[noreturn]] void ps3_native_stop();
namespace native_savedata {
namespace {
[[noreturn]] void blocked(const char* reason) {
    std::fprintf(stderr,"[native-blocked] native savedata: %s\n",reason);
    std::fflush(stderr);ps3_native_stop();
}
void put32(uint8_t* p,uint32_t value) { for(unsigned i=0;i<4;++i) p[i]=uint8_t(value>>(24-8*i)); }
void check_path(const std::filesystem::path& root,const std::filesystem::path& path) {
    const auto relative=path.lexically_relative(root);
    if(relative.empty() || relative.is_absolute()) blocked("transaction escaped mounted storage");
    auto current=root;
    for(const auto& part:relative) {
        if(part=="..") blocked("transaction escaped mounted storage");
        current/=part;
        std::error_code error;const auto state=std::filesystem::symlink_status(current,error);
        if(error && error!=std::errc::no_such_file_or_directory) blocked("cannot inspect transaction path");
        if(std::filesystem::is_symlink(state)) blocked("transaction path contains a link");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(current.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT)) blocked("transaction path contains a reparse point");
#endif
    }
}
}
std::unique_ptr<Transaction> begin(uint32_t user,const std::string& name,const uint8_t* metadata) try {
    if(!user || !metadata || name.empty() || name.size()>=32 || name=="." || name==".." ||
       name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=name.npos)
        blocked("invalid transaction identity");
    char translated[32768];
    if(!ps3_native_storage_translate("/dev_hdd0",translated,sizeof translated,nullptr)) blocked("missing mounted storage");
    const auto root=std::filesystem::canonical(std::filesystem::u8path(translated));
    char selected[16];std::snprintf(selected,sizeof selected,"%08u",user);
    auto transaction=std::make_unique<Transaction>();transaction->user=user;transaction->name=name;
    const auto parent=root/".native-savedata"/selected;
    const auto original=root/"home"/selected/"savedata"/name;
    check_path(root,original);
    if(std::filesystem::exists(original)) blocked("original save appeared after stat; preserved unchanged");
    transaction->pending=parent/(".pending-"+name);transaction->target=parent/name;
    check_path(root,transaction->pending);check_path(root,transaction->target);
    if(std::filesystem::exists(transaction->target)) blocked("existing native save requires verified load/update handling");
    std::filesystem::create_directories(parent);
    check_path(root,transaction->pending);
    if(!std::filesystem::create_directory(transaction->pending)) blocked("pending transaction needs recovery; files preserved");
    // Native storage contains the real local user and caller metadata, never a fabricated PS3 SFO/PFD.
    std::array<uint8_t,1636> state{};std::memcpy(state.data(),"PS3NSAV1",8);
    put32(state.data()+8,user);put32(state.data()+12,1552);put32(state.data()+16,1);
    std::memcpy(state.data()+20,name.c_str(),name.size()+1);std::memcpy(state.data()+52,metadata,1552);
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm=nullptr;
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) blocked("metadata digest unavailable");
    const auto hashed=BCryptHash(algorithm,nullptr,0,state.data(),1604,state.data()+1604,32);
    BCryptCloseAlgorithmProvider(algorithm,0);
    if(hashed<0) blocked("metadata digest failed");
    const auto file_path=transaction->pending/"state.bin";
    check_path(root,file_path);
    HANDLE file=CreateFileW(file_path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE) blocked("cannot create exclusive transaction metadata");
    BY_HANDLE_FILE_INFORMATION information{};
    if(!GetFileInformationByHandle(file,&information) || information.nNumberOfLinks!=1 ||
       (information.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))) {
        CloseHandle(file);blocked("unsupported metadata file or link");
    }
    std::array<wchar_t,32768> final_name{};
    const auto length=GetFinalPathNameByHandleW(file,final_name.data(),DWORD(final_name.size()),FILE_NAME_NORMALIZED);
    if(!length || length>=final_name.size()) { CloseHandle(file);blocked("cannot validate opened transaction path"); }
    std::wstring final(final_name.data(),length);
    if(final.starts_with(L"\\\\?\\UNC\\")) final=L"\\\\"+final.substr(8);
    else if(final.starts_with(L"\\\\?\\")) final.erase(0,4);
    const auto relative=std::filesystem::path(final).lexically_relative(root);
    if(relative.empty() || relative.is_absolute() || *relative.begin()==".." ||
       CompareStringOrdinal(final.c_str(),-1,file_path.c_str(),-1,TRUE)!=CSTR_EQUAL) {
        CloseHandle(file);blocked("opened transaction handle escapes storage");
    }
    DWORD count=0;const bool written=WriteFile(file,state.data(),DWORD(state.size()),&count,nullptr) &&
        count==state.size() && FlushFileBuffers(file);
    const bool closed=CloseHandle(file)!=0;
    if(!written || !closed) blocked("transaction metadata write/flush failed; pending files preserved");
#else
    blocked("durable native save transactions are not implemented on this platform");
#endif
    std::fprintf(stderr,"[sysutil-server] native SAVE transaction staged user=%08u directory=%s\n",user,name.c_str());
    return transaction;
} catch(...) { blocked("host failure; existing saves and pending data preserved"); }
}
