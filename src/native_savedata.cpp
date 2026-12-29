#include "native_savedata.h"
#include "native_storage.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
#include <algorithm>
#include <utility>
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
uint32_t get32(const uint8_t* p) { uint32_t value=0;for(unsigned i=0;i<4;++i) value=(value<<8)|p[i];return value; }
uint64_t get64(const uint8_t* p) { return (uint64_t(get32(p))<<32)|get32(p+4); }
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
#ifdef _WIN32
BY_HANDLE_FILE_INFORMATION check_handle(HANDLE file,const std::filesystem::path& file_path,bool directory=false) {
    BY_HANDLE_FILE_INFORMATION information{};
    std::array<wchar_t,32768> final_name{};
    const auto length=GetFinalPathNameByHandleW(file,final_name.data(),DWORD(final_name.size()),FILE_NAME_NORMALIZED);
    if(!GetFileInformationByHandle(file,&information) || information.nNumberOfLinks!=1 ||
       (information.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) ||
       bool(information.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=directory || !length || length>=final_name.size()) {
        CloseHandle(file);blocked("unsupported transaction handle or link");
    }
    std::wstring final(final_name.data(),length);
    if(final.starts_with(L"\\\\?\\UNC\\")) final=L"\\\\"+final.substr(8);
    else if(final.starts_with(L"\\\\?\\")) final.erase(0,4);
    if(CompareStringOrdinal(final.c_str(),-1,file_path.c_str(),-1,TRUE)!=CSTR_EQUAL) {
        CloseHandle(file);blocked("opened transaction handle escapes its owner");
    }
    return information;
}
std::array<uint64_t,3> timestamps(const BY_HANDLE_FILE_INFORMATION& information) {
    auto seconds=[](FILETIME time) {
        const uint64_t ticks=(uint64_t(time.dwHighDateTime)<<32)|time.dwLowDateTime;
        constexpr uint64_t epoch=116444736000000000ull;
        if(ticks<epoch) blocked("native save timestamp predates the supported epoch");
        return (ticks-epoch)/10000000;
    };
    return {seconds(information.ftLastAccessTime),seconds(information.ftLastWriteTime),seconds(information.ftCreationTime)};
}
struct Directory {
    HANDLE handle;
    Directory(const std::filesystem::path& path) : handle(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)) {
        if(handle==INVALID_HANDLE_VALUE) blocked("cannot inspect native save directory");
        check_handle(handle,path,true);
    }
    ~Directory() { CloseHandle(handle); }
    Directory(const Directory&)=delete;
    Directory& operator=(const Directory&)=delete;
};
std::array<uint8_t,32> digest(std::span<const uint8_t> bytes) {
    std::array<uint8_t,32> result{};BCRYPT_ALG_HANDLE algorithm=nullptr;
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) blocked("digest unavailable");
    const auto status=BCryptHash(algorithm,nullptr,0,const_cast<uint8_t*>(bytes.data()),ULONG(bytes.size()),result.data(),32);
    BCryptCloseAlgorithmProvider(algorithm,0);if(status<0) blocked("digest failed");return result;
}
std::vector<uint8_t> read_file(const std::filesystem::path& path,size_t limit=64*1024*1024+56,
                               std::array<uint64_t,3>* times=nullptr,BY_HANDLE_FILE_INFORMATION* original=nullptr) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE) blocked("cannot inspect pending file");
    const auto information=check_handle(file,path);LARGE_INTEGER length{};
    if(times) *times=timestamps(information);
    if(original) *original=information;
    if(!GetFileSizeEx(file,&length) || length.QuadPart<0 || uint64_t(length.QuadPart)>limit) {
        CloseHandle(file);blocked("pending file exceeds native validation budget");
    }
    std::vector<uint8_t> bytes(size_t(length.QuadPart));DWORD count=0;
    const bool read=bytes.empty() || (ReadFile(file,bytes.data(),DWORD(bytes.size()),&count,nullptr) && count==bytes.size());
    const bool closed=CloseHandle(file)!=0;if(!read || !closed) blocked("pending file read/close failed");return bytes;
}
void write_new(const std::filesystem::path& path,std::span<const uint8_t> bytes,
               const BY_HANDLE_FILE_INFORMATION* original=nullptr) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE) blocked("cannot create exclusive transaction metadata");
    check_handle(file,path);DWORD count=0;
    const bool written=WriteFile(file,bytes.data(),DWORD(bytes.size()),&count,nullptr) && count==bytes.size() &&
        (!original || SetFileTime(file,&original->ftCreationTime,&original->ftLastAccessTime,&original->ftLastWriteTime)) &&
        FlushFileBuffers(file);
    const bool closed=CloseHandle(file)!=0;if(!written || !closed) blocked("transaction write/flush failed; pending data preserved");
}
#endif
}
static Snapshot inspect_directory(const std::filesystem::path& root,const std::filesystem::path& target,
    uint32_t user,const std::string& name,const std::vector<uint8_t>* recovered_state=nullptr,
    const std::vector<uint8_t>* recovered_index=nullptr) try {
    check_path(root,target);
    Snapshot snapshot;
    const bool present=std::filesystem::exists(target),cleaning=recovered_state && recovered_index;
    if(!present && !cleaning) return snapshot;
#ifdef _WIN32
    std::unique_ptr<Directory> directory;
    if(present) {
        directory=std::make_unique<Directory>(target);snapshot.times=timestamps(check_handle(directory->handle,target,true));
        for(const auto& entry:std::filesystem::directory_iterator(target)) {
            const auto leaf=entry.path().filename();
            if(leaf!="state.bin" && leaf!="files.bin" && leaf!="data") blocked("unknown native save entry");
            check_path(root,entry.path());
        }
    }
    const auto state=cleaning?*recovered_state:read_file(target/"state.bin",1636);
    if(cleaning && std::filesystem::exists(target/"state.bin") && read_file(target/"state.bin",1636)!=state)
        blocked("previous metadata differs from its recovery record");
    if(state.size()!=1636 || std::memcmp(state.data(),"PS3NSAV1",8) || get32(state.data()+8)!=user ||
       get32(state.data()+12)!=1552 || get32(state.data()+16)!=1 ||
       std::memcmp(state.data()+20,name.c_str(),name.size()+1) ||
       !std::all_of(state.begin()+20+name.size()+1,state.begin()+52,[](uint8_t value) { return value==0; }))
        blocked("native save identity or metadata header differs");
    const auto state_hash=digest(std::span(state).first(1604));
    if(!std::equal(state_hash.begin(),state_hash.end(),state.begin()+1604)) blocked("native save metadata digest differs");
    std::copy_n(state.data()+52,snapshot.metadata.size(),snapshot.metadata.data());
    for(const auto& field:std::array<std::pair<size_t,size_t>,4>{{{0,128},{128,128},{256,1024},{1288,8}}})
        if(!std::memchr(snapshot.metadata.data()+field.first,0,field.second)) blocked("native save metadata string is unterminated");
    const auto index=cleaning?*recovered_index:read_file(target/"files.bin",12+128*60+32);
    if(cleaning && std::filesystem::exists(target/"files.bin") && read_file(target/"files.bin",12+128*60+32)!=index)
        blocked("previous catalog differs from its recovery record");
    if(index.size()<44 || std::memcmp(index.data(),"PS3NFIL1",8)) blocked("invalid native save file catalog");
    const uint32_t count=get32(index.data()+8);
    if(count>128 || index.size()!=12+size_t(count)*60+32) blocked("native save file catalog length differs");
    const auto index_hash=digest(std::span(index).first(index.size()-32));
    if(!std::equal(index_hash.begin(),index_hash.end(),index.end()-32)) blocked("native save file catalog digest differs");
    for(uint32_t i=0;i<count;++i) {
        const auto* item=index.data()+12+60*i;
        const auto* end=static_cast<const uint8_t*>(std::memchr(item,0,16));
        if(!end || !std::all_of(end,item+16,[](uint8_t value) { return value==0; })) blocked("invalid native save filename field");
        FileRecord record{std::string(reinterpret_cast<const char*>(item),size_t(end-item)),get32(item+16),get64(item+20),{}};
        std::copy_n(item+28,32,record.digest.begin());
        const auto& file_name=record.name;const auto dot=file_name.find('.');
        if(record.type>5 || record.size>native_save_crypto::max_plaintext_size || file_name.empty() || file_name.size()>12 ||
           file_name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")!=file_name.npos ||
           (dot==file_name.npos ? file_name.size()>8 : (!dot || dot>8 || file_name.size()-dot-1<1 ||
            file_name.size()-dot-1>3 || file_name.find('.',dot+1)!=file_name.npos)))
            blocked("native save file record exceeds its name, type or size contract");
        if(record.type>=2 && file_name!=(record.type==2?"ICON0.PNG":record.type==3?"ICON1.PAM":record.type==4?"PIC1.PNG":"SND0.AT3"))
            blocked("native content filename differs from its type");
        constexpr uint32_t limits[]={0,0,0x37000,0x300000,0x222E00,0x300000};
        if(record.type>=2 && record.size>limits[record.type]) blocked("native content record exceeds its original limit");
        if(record.type<=1 && (file_name.starts_with("PARAM") || file_name.starts_with("ICON") || file_name.starts_with("PIC") || file_name.starts_with("SND")))
            blocked("native data file uses a reserved content name");
        if(std::any_of(snapshot.files.begin(),snapshot.files.end(),[&](const auto& previous) { return previous.record.name==file_name; }))
            blocked("duplicate native save file record");
        snapshot.files.push_back({std::move(record),{}});
    }
    const auto data=target/"data";check_path(root,data);
    if(std::filesystem::exists(data)) {
        Directory data_directory(data);size_t actual_count=0;
        for(const auto& entry:std::filesystem::directory_iterator(data)) {
            if(++actual_count>snapshot.files.size()) blocked("unknown native save data entry");
            check_path(root,entry.path());
            const auto encoded=entry.path().filename().u8string();const std::string leaf(encoded.begin(),encoded.end());
            auto found=std::find_if(snapshot.files.begin(),snapshot.files.end(),[&](const auto& file) {
                return leaf==(file.record.type?"file-":"secure-")+file.record.name;
            });
            if(found==snapshot.files.end()) blocked("unknown native save data filename");
            const auto bytes=read_file(entry.path(),native_save_crypto::max_plaintext_size+native_save_crypto::header_size,&found->times);
            if(digest(bytes)!=found->record.digest) blocked("native save data digest differs");
            if(found->record.type) {
                if(bytes.size()!=found->record.size) blocked("native save data length differs");
            } else if(bytes.size()<native_save_crypto::header_size || std::memcmp(bytes.data(),"PS3NSC01",8) ||
                      get32(bytes.data()+8)!=1 || get32(bytes.data()+12) || get32(bytes.data()+36) ||
                      get64(bytes.data()+16)!=found->record.size || bytes.size()-native_save_crypto::header_size!=found->record.size)
                blocked("native secure save header or logical length differs");
            // The original secure ID is required only for the authenticated read, never to list stored metadata.
        }
        if(!cleaning && actual_count!=snapshot.files.size()) blocked("native save data catalog is incomplete");
    } else if(count && !cleaning) blocked("native save data directory is missing");
    snapshot.generation={digest(state),digest(index)};
    snapshot.exists=true;return snapshot;
#else
    blocked("native save inspection is not implemented on this platform");
#endif
} catch(...) { blocked("host failure while inspecting native save; files preserved"); }
namespace {
void identity(uint32_t user,const std::string& name) {
    if(!user || name.empty() || name.size()>=32 || name=="." || name==".." ||
       name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=name.npos)
        blocked("invalid native save identity");
}
std::filesystem::path storage_root() {
    char translated[32768];
    if(!ps3_native_storage_translate("/dev_hdd0",translated,sizeof translated,nullptr)) blocked("missing mounted storage");
    return std::filesystem::canonical(std::filesystem::u8path(translated));
}
std::filesystem::path save_parent(const std::filesystem::path& root,uint32_t user) {
    char selected[16];std::snprintf(selected,sizeof selected,"%08u",user);
    return root/".native-savedata"/selected;
}
void preserve_original(const std::filesystem::path& root,uint32_t user,const std::string& name) {
    char selected[16];std::snprintf(selected,sizeof selected,"%08u",user);
    const auto original=root/"home"/selected/"savedata"/name;check_path(root,original);
    if(std::filesystem::exists(original)) blocked("original PS3 saves require their verified protected format");
}
#ifdef _WIN32
struct Recovery { std::vector<uint8_t> bytes,state,index;Snapshot snapshot; };
Recovery recovery_record(const std::filesystem::path& root,const std::filesystem::path& marker,
    const std::filesystem::path& previous,uint32_t user,const std::string& name) {
    check_path(root,marker);Recovery record;record.bytes=read_file(marker,12+1636+12+128*60+32+32);
    if(record.bytes.size()<12+1636+44+32 || std::memcmp(record.bytes.data(),"PS3NREC1",8))
        blocked("invalid native recovery record");
    const auto size=get32(record.bytes.data()+8);
    if(size>12+128*60+32 || record.bytes.size()!=12+1636+size_t(size)+32)
        blocked("native recovery record length differs");
    const auto hash=digest(std::span(record.bytes).first(record.bytes.size()-32));
    if(!std::equal(hash.begin(),hash.end(),record.bytes.end()-32)) blocked("native recovery record digest differs");
    record.state.assign(record.bytes.begin()+12,record.bytes.begin()+12+1636);
    record.index.assign(record.bytes.begin()+12+1636,record.bytes.end()-32);
    // The same native identity/catalog validator also accepts only missing
    // entries during resumed cleanup; every remaining byte is still checked.
    record.snapshot=inspect_directory(root,previous,user,name,&record.state,&record.index);
    return record;
}
void delete_verified(const std::filesystem::path& root,const std::filesystem::path& path,const std::array<uint8_t,32>& expected) {
    check_path(root,path);
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ|DELETE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE) blocked("cannot exclusively validate native recovery cleanup");
    check_handle(file,path);LARGE_INTEGER size{};
    if(!GetFileSizeEx(file,&size) || size.QuadPart<0 || uint64_t(size.QuadPart)>native_save_crypto::max_plaintext_size+native_save_crypto::header_size) {
        CloseHandle(file);blocked("native recovery cleanup extent differs");
    }
    std::vector<uint8_t> bytes(size_t(size.QuadPart));DWORD count=0;
    if((!bytes.empty() && (!ReadFile(file,bytes.data(),DWORD(bytes.size()),&count,nullptr) || count!=bytes.size())) || digest(bytes)!=expected) {
        CloseHandle(file);blocked("native recovery cleanup bytes differ; preserved");
    }
    FILE_DISPOSITION_INFO disposition{TRUE};
    if(!SetFileInformationByHandle(file,FileDispositionInfo,&disposition,sizeof disposition)) {
        CloseHandle(file);blocked("native recovery cleanup could not delete verified file");
    }
    if(!CloseHandle(file)) blocked("native recovery cleanup close failed");
}
void clean_previous(const std::filesystem::path& root,const std::filesystem::path& previous,
    const std::filesystem::path& marker,uint32_t user,const std::string& name) {
    const auto record=recovery_record(root,marker,previous,user,name);
    if(std::filesystem::exists(previous)) {
        const auto data=previous/"data";
        if(std::filesystem::exists(data)) {
            for(const auto& file:record.snapshot.files) {
                const auto path=data/((file.record.type?"file-":"secure-")+file.record.name);
                if(std::filesystem::exists(path)) delete_verified(root,path,file.record.digest);
            }
            check_path(root,data);if(!RemoveDirectoryW(data.c_str())) blocked("previous data directory is not safely empty");
        }
        if(std::filesystem::exists(previous/"files.bin")) delete_verified(root,previous/"files.bin",digest(record.index));
        if(std::filesystem::exists(previous/"state.bin")) delete_verified(root,previous/"state.bin",digest(record.state));
        check_path(root,previous);if(!RemoveDirectoryW(previous.c_str())) blocked("previous native directory is not safely empty");
    }
    delete_verified(root,marker,digest(record.bytes));
}
void recover(const std::filesystem::path& root,const std::filesystem::path& parent,uint32_t user,const std::string& name) {
    const auto target=parent/name,previous=parent/(".previous-"+name),pending=parent/(".pending-"+name);
    const auto marker=parent/(".recovery-"+name);check_path(root,previous);check_path(root,marker);check_path(root,target);check_path(root,pending);
    const bool has_previous=std::filesystem::exists(previous),has_marker=std::filesystem::exists(marker);
    if(!has_marker) {
        if(has_previous) blocked("previous native generation has no verified recovery record");
        return;
    }
    const auto record=recovery_record(root,marker,previous,user,name);
    if(!std::filesystem::exists(target)) {
        if(!has_previous) blocked("native recovery has no complete generation to restore");
        inspect_directory(root,previous,user,name);
        if(!MoveFileExW(previous.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)) blocked("cannot restore previous native generation");
        delete_verified(root,marker,digest(record.bytes));
        std::fputs("[sysutil-server] native SAVE interrupted replacement restored; pending bytes preserved\n",stderr);
        return;
    }
    inspect_directory(root,target,user,name);
    if(has_previous && std::filesystem::exists(pending)) blocked("ambiguous three-generation native recovery; preserved");
    clean_previous(root,previous,marker,user,name);
}
#else
void recover(const std::filesystem::path&,const std::filesystem::path&,uint32_t,const std::string&) {
    blocked("native save recovery is not implemented on this platform");
}
#endif
}
Snapshot inspect(uint32_t user,const std::string& name) try {
    identity(user,name);const auto root=storage_root();preserve_original(root,user,name);
    const auto parent=save_parent(root,user);recover(root,parent,user,name);
    return inspect_directory(root,parent/name,user,name);
} catch(...) { blocked("host failure while inspecting native save; files preserved"); }
std::vector<std::string> names(uint32_t user,const std::string& prefix) try {
    identity(user,prefix);const auto root=storage_root();
    char selected[16];std::snprintf(selected,sizeof selected,"%08u",user);
    std::vector<std::string> result;
    for(const auto& parent:{root/"home"/selected/"savedata",save_parent(root,user)}) {
        check_path(root,parent);
        if(!std::filesystem::exists(parent)) continue;
        size_t entries=0;
        for(const auto& entry:std::filesystem::directory_iterator(parent)) {
            if(++entries>65536) blocked("save catalog exceeds validation budget");
            const auto encoded=entry.path().filename().u8string();std::string name(encoded.begin(),encoded.end());
            // Recovery records belong to the same save; inspect validates/restores its committed generation.
            for(const char* marker:{".pending-",".previous-",".recovery-"})
                if(name.starts_with(marker)) { name.erase(0,std::strlen(marker));break; }
            if(!name.starts_with(prefix)) continue;
            identity(user,name);check_path(root,entry.path());result.push_back(std::move(name));
        }
    }
    std::sort(result.begin(),result.end());result.erase(std::unique(result.begin(),result.end()),result.end());
    std::erase_if(result,[&](const auto& name) { return !inspect(user,name).exists; });
    return result;
} catch(...) { blocked("host failure while enumerating saves; files preserved"); }
std::unique_ptr<Transaction> begin(uint32_t user,const std::string& name,const uint8_t* metadata,uint32_t recreate,
                                   const Generation* expected) try {
    if(!user || !metadata || name.empty() || name.size()>=32 || name=="." || name==".." ||
       name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=name.npos)
        blocked("invalid transaction identity");
    if(recreate>3) blocked("unverified native recreation mode");
    const auto root=storage_root();const auto parent=save_parent(root,user);
    preserve_original(root,user,name);recover(root,parent,user,name);
    const auto previous=inspect_directory(root,parent/name,user,name);
    auto transaction=std::make_unique<Transaction>();transaction->user=user;transaction->name=name;transaction->root=root;
    transaction->pending=parent/(".pending-"+name);transaction->target=parent/name;
    transaction->previous=parent/(".previous-"+name);transaction->recovery=parent/(".recovery-"+name);
    check_path(root,transaction->pending);check_path(root,transaction->target);
    // RESET_OWNER can recreate the current local user's own save. The SAVE
    // lease pins user and directory, inspect_directory checked both against
    // the on-disk identity, and stat must still name this exact generation.
    if(previous.exists && recreate==3 && !expected) blocked("existing owner reset requires a matching save stat");
    if(expected && previous.generation!=*expected) blocked("save changed since stat; original preserved");
    if(!recreate && !previous.exists) blocked("update requires an existing native save");
    if(previous.exists && recreate==1) blocked("existing native save requires verified load/update handling");
    transaction->replace=previous.exists;
    transaction->original=previous.generation;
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
    check_handle(file,file_path);
    DWORD count=0;const bool written=WriteFile(file,state.data(),DWORD(state.size()),&count,nullptr) &&
        count==state.size() && FlushFileBuffers(file);
    const bool closed=CloseHandle(file)!=0;
    if(!written || !closed) blocked("transaction metadata write/flush failed; pending files preserved");
    if(!recreate && !previous.files.empty()) {
        const auto data=transaction->pending/"data";
        if(!std::filesystem::create_directory(data)) blocked("update staging directory already exists");
        Directory source(transaction->target/"data"),destination(data);
        for(const auto& file:previous.files) {
            const auto& record=file.record;
            const auto leaf=(record.type?"file-":"secure-")+record.name;
            BY_HANDLE_FILE_INFORMATION original{};
            const auto bytes=read_file(transaction->target/"data"/leaf,
                native_save_crypto::max_plaintext_size+native_save_crypto::header_size,nullptr,&original);
            if(digest(bytes)!=record.digest) blocked("save file changed during update");
            // Keep sealed bytes intact. Only a guest write supplies the ID needed to reopen them.
            write_new(data/leaf,bytes,&original);
            transaction->records.push_back(record);
        }
    }
#else
    blocked("durable native save transactions are not implemented on this platform");
#endif
    transaction->state=state;
    std::fprintf(stderr,"[sysutil-server] native SAVE transaction staged user=%08u directory=%s\n",user,name.c_str());
    return transaction;
} catch(...) { blocked("host failure; existing saves and pending data preserved"); }
void commit(Transaction& transaction) try {
#ifdef _WIN32
    check_path(transaction.root,transaction.pending);check_path(transaction.root,transaction.target);
    const auto state=read_file(transaction.pending/"state.bin",1636);
    if(state.size()!=transaction.state.size() || !std::equal(state.begin(),state.end(),transaction.state.begin()))
        blocked("pending identity or metadata changed before commit");
    char selected[16];std::snprintf(selected,sizeof selected,"%08u",transaction.user);
    const auto original=transaction.root/"home"/selected/"savedata"/transaction.name;
    check_path(transaction.root,original);
    if(std::filesystem::exists(original)) blocked("original save appeared before commit; preserved");
    if(transaction.replace) {
        const auto current=inspect_directory(transaction.root,transaction.target,transaction.user,transaction.name);
        if(!current.exists || current.generation!=transaction.original)
            blocked("previous native generation changed before replacement; preserved");
    } else if(std::filesystem::exists(transaction.target)) blocked("save destination appeared before commit; preserved");
    std::vector<std::filesystem::path> files;
    for(const auto& entry:std::filesystem::directory_iterator(transaction.pending))
        if(entry.path().filename()!="state.bin" && entry.path().filename()!="data") blocked("unknown transaction entry before publication");
    const auto data=transaction.pending/"data";
    if(std::filesystem::exists(data)) {
        check_path(transaction.root,data);
        for(const auto& entry:std::filesystem::directory_iterator(data)) {
            if(files.size()==128) blocked("native save file validation budget exhausted");
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(),files.end());
    if(files.size()!=transaction.records.size()) blocked("pending file catalog changed before publication");
    std::vector<uint8_t> index(12+60*files.size());std::memcpy(index.data(),"PS3NFIL1",8);put32(index.data()+8,uint32_t(files.size()));
    for(size_t i=0;i<files.size();++i) {
        const auto encoded=files[i].filename().u8string();const std::string leaf(encoded.begin(),encoded.end());
        const auto expected=std::find_if(transaction.records.begin(),transaction.records.end(),[&](const auto& item) {
            return leaf==(item.type?"file-":"secure-")+item.name;
        });
        if(expected==transaction.records.end()) blocked("unknown pending file record");
        const auto bytes=read_file(files[i]);const auto hash=digest(bytes);
        if(hash!=expected->digest) blocked("pending file bytes changed before publication");
        auto* record=index.data()+12+60*i;std::memcpy(record,expected->name.c_str(),expected->name.size()+1);put32(record+16,expected->type);
        put32(record+20,uint32_t(expected->size>>32));put32(record+24,uint32_t(expected->size));std::memcpy(record+28,hash.data(),32);
    }
    const auto hash=digest(index);index.insert(index.end(),hash.begin(),hash.end());
    const auto manifest=transaction.pending/"files.bin";check_path(transaction.root,manifest);write_new(manifest,index);
    inspect_directory(transaction.root,transaction.pending,transaction.user,transaction.name);
    if(transaction.replace) {
        check_path(transaction.root,transaction.previous);check_path(transaction.root,transaction.recovery);
        if(std::filesystem::exists(transaction.previous) || std::filesystem::exists(transaction.recovery))
            blocked("native replacement has an unresolved previous generation");
        const auto old_state=read_file(transaction.target/"state.bin",1636);
        const auto old_index=read_file(transaction.target/"files.bin",12+128*60+32);
        if(digest(old_state)!=transaction.original.state || digest(old_index)!=transaction.original.index)
            blocked("previous native metadata changed before replacement; preserved");
        std::vector<uint8_t> record(12);std::memcpy(record.data(),"PS3NREC1",8);put32(record.data()+8,uint32_t(old_index.size()));
        record.insert(record.end(),old_state.begin(),old_state.end());record.insert(record.end(),old_index.begin(),old_index.end());
        const auto record_hash=digest(record);record.insert(record.end(),record_hash.begin(),record_hash.end());
        write_new(transaction.recovery,record);
        if(!MoveFileExW(transaction.target.c_str(),transaction.previous.c_str(),MOVEFILE_WRITE_THROUGH))
            blocked("cannot retain previous native generation; target and pending preserved");
        if(!MoveFileExW(transaction.pending.c_str(),transaction.target.c_str(),MOVEFILE_WRITE_THROUGH)) {
            if(!MoveFileExW(transaction.previous.c_str(),transaction.target.c_str(),MOVEFILE_WRITE_THROUGH))
                blocked("native replacement rollback needs recovery; all generations preserved");
            delete_verified(transaction.root,transaction.recovery,digest(record));
            blocked("native replacement failed; previous generation restored and pending bytes preserved");
        }
        inspect_directory(transaction.root,transaction.target,transaction.user,transaction.name);
        clean_previous(transaction.root,transaction.previous,transaction.recovery,transaction.user,transaction.name);
    } else if(!MoveFileExW(transaction.pending.c_str(),transaction.target.c_str(),MOVEFILE_WRITE_THROUGH))
        blocked("atomic save publication failed; pending data preserved");
    std::fprintf(stderr,"[sysutil-server] native SAVE committed user=%08u files=%zu\n",transaction.user,files.size());
#else
    blocked("native save publication is not implemented on this platform");
#endif
} catch(...) { blocked("host failure during publication; pending data preserved"); }
ReadResult read(uint32_t user,const std::string& save,const std::string& name,uint32_t type,
    uint32_t offset,uint32_t size,std::span<const uint8_t,16> key) try {
    if(type>5 || uint64_t(offset)+size>UINT32_MAX || name.empty() || name.size()>12 ||
       name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")!=name.npos)
        blocked("unverified read file identity or extent");
    const auto dot=name.find('.');
    if((dot==name.npos && name.size()>8) || (dot!=name.npos &&
       (!dot || dot>8 || name.size()-dot-1<1 || name.size()-dot-1>3 || name.find('.',dot+1)!=name.npos)))
        blocked("read filename is outside the original 8.3 contract");
    const auto snapshot=inspect(user,save);
    const auto found=std::find_if(snapshot.files.begin(),snapshot.files.end(),[&](const auto& file) { return file.record.name==name; });
    if(!snapshot.exists || found==snapshot.files.end()) return {0x8002911Au,{}};
    const auto& record=found->record;
    if(!type && record.type) return {0x8002920Cu,{}};
    if(type && !record.type) return {0x8002920Du,{}};
    if(type!=record.type) blocked("read content type differs from the native record");
    // VSH 132EC8 checks EOF before opening with the secure ID.
    if(record.size<=offset) return {0x8002920Eu,{}};
#ifdef _WIN32
    const auto root=storage_root();const auto target=save_parent(root,user)/save;
    const auto path=target/"data"/((type?"file-":"secure-")+name);check_path(root,path);
    const auto stored=read_file(path);
    if(digest(stored)!=record.digest) blocked("native read bytes changed after catalog validation");
    struct Clear {
        native_save_crypto::Key key{};std::vector<uint8_t> bytes;
        ~Clear() {
            volatile uint8_t* secret=key.data();for(size_t i=0;i<key.size();++i) secret[i]=0;
            volatile uint8_t* data=bytes.data();for(size_t i=0;i<bytes.size();++i) data[i]=0;
        }
    } plain;
    if(!type) {
        std::copy(key.begin(),key.end(),plain.key.begin());
        if(!native_save_crypto::open(user,save,name,plain.key,stored,plain.bytes))
            blocked("native read authentication failed; guest error classification requires verification");
    } else plain.bytes=stored;
    if(plain.bytes.size()!=record.size) blocked("authenticated read length differs from the native catalog");
    const auto count=size_t((std::min)(uint64_t(size),record.size-offset));
    ReadResult result;result.bytes.assign(plain.bytes.begin()+offset,plain.bytes.begin()+offset+count);return result;
#else
    blocked("native save reads are not implemented on this platform");
#endif
} catch(...) { blocked("host failure while reading native save; files preserved"); }
Write::~Write() {
#ifdef _WIN32
    if(handle) CloseHandle(handle);
#endif
    volatile uint8_t* secret=key.data();for(size_t i=0;i<key.size();++i) secret[i]=0;
    volatile uint8_t* bytes=plaintext.data();for(size_t i=0;i<plaintext.size();++i) bytes[i]=0;
}
std::unique_ptr<Write> open_write(Transaction& transaction,const std::string& name,uint32_t type,
                                uint32_t operation,uint32_t offset,uint32_t size,std::span<const uint8_t,16> key) try {
    if(type>5 || (operation!=1 && operation!=3) || uint64_t(offset)+size>UINT32_MAX ||
       name.empty() || name.size()>12 || name=="." || name==".." ||
       name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")!=name.npos)
        blocked("unverified file type, name or write operation");
    // shortcut: bounded native records; extend after validating a larger real save.
    if(uint64_t(offset)+size>64*1024*1024) blocked("write exceeds native save record budget");
    if(type>=2 && name!=(type==2?"ICON0.PNG":type==3?"ICON1.PAM":type==4?"PIC1.PNG":"SND0.AT3"))
        blocked("content filename does not match its type");
    const auto dot=name.find('.');
    if((dot==name.npos && name.size()>8) || (dot!=name.npos &&
       (!dot || dot>8 || name.size()-dot-1<1 || name.size()-dot-1>3 || name.find('.',dot+1)!=name.npos)))
        blocked("unsupported file name outside the original 8.3 contract");
    constexpr uint32_t limits[]={0,0,0x37000,0x300000,0x222E00,0x300000};
    if(type>=2 && size>limits[type]) blocked("content file exceeds its original size limit");
    if(type>=2 && offset) blocked("content offset writes require a verified extent contract");
    if(type<=1 && (name.starts_with("PARAM") || name.starts_with("ICON") || name.starts_with("PIC") || name.starts_with("SND")))
        blocked("normal file uses a reserved content name");
    const auto data=transaction.pending/"data",path=data/((type?"file-":"secure-")+name);
    const auto other=data/((type?"secure-":"file-")+name);
    check_path(transaction.pending,path);std::filesystem::create_directory(data);check_path(transaction.pending,path);
    check_path(transaction.pending,other);if(std::filesystem::exists(other)) blocked("file type differs from the pending record");
    auto transfer=std::make_unique<Write>();transfer->expected=size;transfer->operation=operation;
    transfer->owner=&transaction;transfer->name=name;transfer->type=type;transfer->offset=offset;transfer->path=path;
#ifdef _WIN32
    auto opened=path;DWORD creation=OPEN_ALWAYS;
    if(!type) {
        if(!std::any_of(key.begin(),key.end(),[](uint8_t value) { return value!=0; })) blocked("secure file needs its original nonzero ID");
        std::copy(key.begin(),key.end(),transfer->key.begin());
        transfer->existed=std::filesystem::exists(path);
        if(transfer->existed) {
            const auto previous=read_file(path);transfer->previous=digest(previous);
            if(!native_save_crypto::open(transaction.user,transaction.name,name,transfer->key,previous,transfer->plaintext))
                blocked("secure file authentication failed; original record preserved");
        }
        if(size || operation==1) transfer->plaintext.resize((std::max)(transfer->plaintext.size(),size_t(offset)+size));
        transfer->temporary=path;transfer->temporary+=L".writing";opened=transfer->temporary;creation=CREATE_NEW;
        check_path(transaction.pending,opened);
    }
    HANDLE file=CreateFileW(opened.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,creation,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE) blocked("cannot open pending data file");
    check_handle(file,opened);
    LARGE_INTEGER position{};position.QuadPart=offset;
    if(type && !SetFilePointerEx(file,position,nullptr,FILE_BEGIN)) { CloseHandle(file);blocked("cannot seek pending data file"); }
    transfer->handle=file;
#else
    blocked("native save writes are not implemented on this platform");
#endif
    return transfer;
} catch(...) { blocked("host failure while opening pending data file"); }
void Write::append(std::span<const uint8_t> bytes) {
    if(!handle || bytes.size()>expected-received) blocked("file stream exceeds the validated write size");
#ifdef _WIN32
    if(!type) {
        std::copy(bytes.begin(),bytes.end(),plaintext.begin()+offset+received);received+=uint32_t(bytes.size());return;
    }
    DWORD count=0;
    if(!WriteFile(handle,bytes.data(),DWORD(bytes.size()),&count,nullptr) || count!=bytes.size())
        blocked("pending data write failed; partial bytes preserved");
    received+=count;
#else
    blocked("native save writes are not implemented on this platform");
#endif
}
uint32_t Write::finish() {
    if(!handle || received!=expected) blocked("file stream ended before its validated size");
#ifdef _WIN32
    std::vector<uint8_t> sealed;
    if(!type) {
        if(operation==1) plaintext.resize(size_t(offset)+received);
        if(!native_save_crypto::seal(owner->user,owner->name,name,key,plaintext,sealed)) blocked("secure record encryption failed");
        DWORD count=0;
        if(!WriteFile(handle,sealed.data(),DWORD(sealed.size()),&count,nullptr) || count!=sealed.size()) blocked("secure record write failed");
    }
    if((type && operation==1 && !SetEndOfFile(handle)) || !FlushFileBuffers(handle)) blocked("pending file truncation/flush failed");
    const bool closed=CloseHandle(handle)!=0;handle=nullptr;
    if(!closed) blocked("pending file close failed");
    if(!type) {
        check_path(owner->pending,path);
        if(std::filesystem::exists(path)!=existed || (existed && digest(read_file(path))!=previous))
            blocked("secure destination changed; both records preserved");
        if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH|(existed?MOVEFILE_REPLACE_EXISTING:0)))
            blocked("secure record replacement failed; pending records preserved");
    }
    const auto stored=read_file(path);FileRecord record{name,type,type?stored.size():plaintext.size(),digest(stored)};
    const auto found=std::find_if(owner->records.begin(),owner->records.end(),[&](const auto& item) { return item.name==name; });
    if(found==owner->records.end()) owner->records.push_back(std::move(record));else *found=std::move(record);
#endif
    return received;
}
}
