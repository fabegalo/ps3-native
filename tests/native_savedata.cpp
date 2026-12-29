#include "../src/native_savedata.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace {
struct Stopped {};
std::filesystem::path mounted;
void require(bool value,int line) {
    if(!value) throw std::runtime_error("savedata fixture failed at line "+std::to_string(line));
}
#define CHECK(value) require(bool(value),__LINE__)
std::vector<uint8_t> bytes(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);CHECK(bool(file));
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file),{});
}
void write(const std::filesystem::path& path,std::span<const uint8_t> data) {
    std::ofstream file(path,std::ios::binary|std::ios::trunc);
    CHECK(bool(file) && bool(file.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()))));
    file.flush();CHECK(bool(file));
}
template<class F> void stopped(F&& function) {
    bool rejected=false;try { function(); } catch(const Stopped&) { rejected=true; }
    CHECK(rejected);
}
#ifdef _WIN32
struct Scratch {
    std::filesystem::path root,parent;
    Scratch() {
        parent=std::filesystem::canonical(std::filesystem::temp_directory_path());
        for(unsigned i=0;i<128;++i) {
            root=parent/(L"ps3-native-save-fixture-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(i));
            if(std::filesystem::create_directory(root)) { mounted=std::filesystem::canonical(root);return; }
        }
        throw std::runtime_error("cannot allocate exclusive savedata fixture directory");
    }
    ~Scratch() {
        std::error_code error;const auto resolved=std::filesystem::weakly_canonical(root,error);
        if(!error && resolved.parent_path()==parent && resolved.filename().wstring().starts_with(L"ps3-native-save-fixture-") && resolved==mounted)
            std::filesystem::remove_all(resolved,error);
    }
};
std::array<uint8_t,32> sha(std::span<const uint8_t> data) {
    std::array<uint8_t,32> output{};BCRYPT_ALG_HANDLE algorithm=nullptr;
    CHECK(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0);
    const auto status=BCryptHash(algorithm,nullptr,0,const_cast<uint8_t*>(data.data()),ULONG(data.size()),output.data(),32);
    BCryptCloseAlgorithmProvider(algorithm,0);CHECK(status>=0);return output;
}
void recovery(const std::filesystem::path& marker,const std::vector<uint8_t>& state,const std::vector<uint8_t>& index) {
    std::vector<uint8_t> record(12);std::memcpy(record.data(),"PS3NREC1",8);
    for(unsigned i=0;i<4;++i) record[8+i]=uint8_t(index.size()>>(24-8*i));
    record.insert(record.end(),state.begin(),state.end());record.insert(record.end(),index.begin(),index.end());
    const auto hash=sha(record);record.insert(record.end(),hash.begin(),hash.end());write(marker,record);
}
void store(native_savedata::Transaction& transaction,const std::string& name,uint32_t type,
    std::span<const uint8_t> data,const native_save_crypto::Key& key) {
    auto transfer=native_savedata::open_write(transaction,name,type,1,0,uint32_t(data.size()),key);
    const auto middle=data.size()/2;transfer->append(data.first(middle));transfer->append(data.subspan(middle));
    CHECK(transfer->finish()==data.size());
}
#endif
}
extern "C" [[noreturn]] void ps3_native_stop() { throw Stopped{}; }
extern "C" int ps3_native_storage_translate(const char* guest,char* output,size_t capacity,const char*) {
    if(std::strcmp(guest,"/dev_hdd0")) return 0;
    const auto encoded=mounted.u8string();if(encoded.size()+1>capacity) return 0;
    std::memcpy(output,encoded.data(),encoded.size());output[encoded.size()]=0;return 1;
}
int main() try {
#ifdef _WIN32
    Scratch scratch;
    const auto parent=mounted/".native-savedata"/"00000001";
    std::array<uint8_t,1552> metadata{};std::memcpy(metadata.data(),"Own save fixture",17);
    std::memcpy(metadata.data()+1288,"PROFILE",8);
    native_save_crypto::Key key{};for(unsigned i=0;i<key.size();++i) key[i]=uint8_t(i+1);
    const std::vector<uint8_t> old_data={3,1,4,1,5,9},new_data={2,7,1,8,2,8,1,8},secret={8,6,7,5,3,0,9};
    auto fresh_owner=native_savedata::begin(1,"FRESHOWNER",metadata.data(),3);
    store(*fresh_owner,"DATA.BIN",1,old_data,key);native_savedata::commit(*fresh_owner);
    CHECK(native_savedata::inspect(1,"FRESHOWNER").exists);
    const auto owner_state=bytes(fresh_owner->target/"state.bin");
    const auto owner_index=bytes(fresh_owner->target/"files.bin");
    stopped([&]{native_savedata::begin(1,"FRESHOWNER",metadata.data(),3);});
    stopped([&]{native_savedata::begin(2,"FRESHOWNER",metadata.data(),4);});
    CHECK(bytes(fresh_owner->target/"state.bin")==owner_state && bytes(fresh_owner->target/"files.bin")==owner_index);
    CHECK(!std::filesystem::exists(fresh_owner->pending));
    CHECK(native_savedata::read(1,"FRESHOWNER","DATA.BIN",1,0,100,key).bytes==old_data);
    const auto observed=native_savedata::inspect(1,"FRESHOWNER").generation;
    const native_savedata::Generation absent{};
    stopped([&]{native_savedata::begin(1,"FRESHOWNER",metadata.data(),3,&absent);});
    stopped([&]{native_savedata::begin(2,"FRESHOWNER",metadata.data(),3,&observed);});
    CHECK(!std::filesystem::exists(fresh_owner->pending));
    auto renewed=native_savedata::begin(1,"FRESHOWNER",metadata.data(),3,&observed);
    CHECK(renewed->replace && renewed->records.empty());
    store(*renewed,"NEW.BIN",1,new_data,key);
    CHECK(native_savedata::read(1,"FRESHOWNER","DATA.BIN",1,0,100,key).bytes==old_data);
    native_savedata::commit(*renewed);
    stopped([&]{native_savedata::begin(1,"FRESHOWNER",metadata.data(),3,&observed);});
    CHECK(native_savedata::inspect(1,"FRESHOWNER").files.size()==1);
    CHECK(native_savedata::read(1,"FRESHOWNER","NEW.BIN",1,0,100,key).bytes==new_data);
    CHECK(!native_savedata::inspect(2,"FRESHOWNER").exists && !std::filesystem::exists(renewed->pending));
    auto transaction=native_savedata::begin(1,"REVISION",metadata.data());
    store(*transaction,"OLD.BIN",1,old_data,key);store(*transaction,"SECRET.BIN",0,secret,key);
    CHECK(!native_savedata::inspect(1,"REVISION").exists);
    CHECK(native_savedata::names(1,"REV").empty());
    native_savedata::commit(*transaction);
    auto snapshot=native_savedata::inspect(1,"REVISION");CHECK(snapshot.exists && snapshot.files.size()==2 && snapshot.metadata==metadata);
    CHECK(native_savedata::names(1,"REV")==std::vector<std::string>{"REVISION"});
    CHECK(native_savedata::names(2,"REV").empty() && native_savedata::names(1,"OTHER").empty());
    auto result=native_savedata::read(1,"REVISION","OLD.BIN",1,1,3,key);
    CHECK(!result.status && result.bytes==std::vector<uint8_t>({1,4,1}));
    result=native_savedata::read(1,"REVISION","SECRET.BIN",0,2,100,key);
    CHECK(!result.status && result.bytes==std::vector<uint8_t>({7,5,3,0,9}));
    CHECK(native_savedata::read(1,"REVISION","SECRET.BIN",0,uint32_t(secret.size()),1,key).status==0x8002920E);
    CHECK(native_savedata::read(1,"REVISION","MISSING",1,0,1,key).status==0x8002911A);
    CHECK(native_savedata::read(1,"ABSENT","OLD.BIN",1,0,1,key).status==0x8002911A);
    CHECK(native_savedata::read(1,"REVISION","OLD.BIN",0,0,1,key).status==0x8002920C);
    CHECK(native_savedata::read(1,"REVISION","SECRET.BIN",1,0,1,key).status==0x8002920D);
    const auto secure_path=parent/"REVISION"/"data"/"secure-SECRET.BIN";
    const auto cipher=bytes(secure_path);
    auto wrong=key;wrong[0]^=1;
    stopped([&] { native_savedata::read(1,"REVISION","SECRET.BIN",0,0,1,wrong); });
    CHECK(bytes(secure_path)==cipher);
    auto updated=metadata;updated[128]='U';
    auto update=native_savedata::begin(1,"REVISION",updated.data(),0);
    CHECK(update->replace && update->records.size()==2);
    CHECK(bytes(update->pending/"data"/"secure-SECRET.BIN")==cipher);
    auto patch=native_savedata::open_write(*update,"OLD.BIN",1,3,2,2,key);
    patch->append(std::span(new_data).first(2));CHECK(patch->finish()==2);
    CHECK(native_savedata::read(1,"REVISION","OLD.BIN",1,0,100,key).bytes==old_data);
    native_savedata::commit(*update);
    CHECK(native_savedata::inspect(1,"REVISION").metadata==updated && bytes(secure_path)==cipher);
    stopped([&]{native_savedata::begin(1,"REVISION",metadata.data(),0,&snapshot.generation);});
    CHECK(!std::filesystem::exists(update->pending));
    const std::vector<uint8_t> edited={3,1,2,7,5,9};
    CHECK(native_savedata::read(1,"REVISION","OLD.BIN",1,0,100,key).bytes==edited);
    update=native_savedata::begin(1,"REVISION",metadata.data(),0);
    stopped([&]{native_savedata::open_write(*update,"SECRET.BIN",0,3,1,2,wrong);});
    CHECK(bytes(secure_path)==cipher);
    auto secure=native_savedata::open_write(*update,"SECRET.BIN",0,3,1,2,key);
    secure->append(std::span(new_data).first(2));CHECK(secure->finish()==2);
    native_savedata::commit(*update);
    CHECK(native_savedata::read(1,"REVISION","SECRET.BIN",0,0,100,key).bytes==std::vector<uint8_t>({8,2,7,5,3,0,9}));
    metadata[128]='R';metadata[129]=0;
    auto replacement=native_savedata::begin(1,"REVISION",metadata.data(),2);
    CHECK(replacement->replace && replacement->records.empty());
    CHECK(!std::filesystem::exists(replacement->pending/"data"));
    CHECK(native_savedata::read(1,"REVISION","OLD.BIN",1,0,100,key).bytes==edited);
    store(*replacement,"NEW.BIN",1,new_data,key);native_savedata::commit(*replacement);
    snapshot=native_savedata::inspect(1,"REVISION");CHECK(snapshot.files.size()==1 && snapshot.files[0].record.name=="NEW.BIN");
    CHECK(snapshot.metadata==metadata && !std::filesystem::exists(replacement->previous) && !std::filesystem::exists(replacement->recovery));
    CHECK(native_savedata::read(1,"REVISION","OLD.BIN",1,0,1,key).status==0x8002911A);
    CHECK(native_savedata::read(1,"REVISION","NEW.BIN",1,0,100,key).bytes==new_data);

    // A locked metadata file rejects publication before either generation moves.
    // Directory-handle sharing does not reliably reject MoveFileEx on Windows.
    transaction=native_savedata::begin(1,"ROLLBACK",metadata.data());store(*transaction,"OLD.BIN",1,old_data,key);native_savedata::commit(*transaction);
    replacement=native_savedata::begin(1,"ROLLBACK",metadata.data(),2);store(*replacement,"NEW.BIN",1,new_data,key);
    const auto locked_path=replacement->target/"state.bin";
    HANDLE locked=CreateFileW(locked_path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
        OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    CHECK(locked!=INVALID_HANDLE_VALUE);
    HANDLE denied=CreateFileW(locked_path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    const auto denial=GetLastError();if(denied!=INVALID_HANDLE_VALUE) CloseHandle(denied);
    CHECK(denied==INVALID_HANDLE_VALUE && denial==ERROR_SHARING_VIOLATION);
    stopped([&] { native_savedata::commit(*replacement); });CHECK(CloseHandle(locked));
    CHECK(native_savedata::read(1,"ROLLBACK","OLD.BIN",1,0,100,key).bytes==old_data);
    CHECK(std::filesystem::exists(replacement->pending/"state.bin") && !std::filesystem::exists(replacement->previous));
    CHECK(!std::filesystem::exists(replacement->pending/"files.bin") && !std::filesystem::exists(replacement->recovery));

    // Simulate interruption after retaining the old directory, before publishing the new one.
    transaction=native_savedata::begin(1,"RESTORE",metadata.data());store(*transaction,"OLD.BIN",1,old_data,key);native_savedata::commit(*transaction);
    replacement=native_savedata::begin(1,"RESTORE",metadata.data(),2);
    recovery(replacement->recovery,bytes(replacement->target/"state.bin"),bytes(replacement->target/"files.bin"));
    std::filesystem::rename(replacement->target,replacement->previous);
    CHECK(native_savedata::inspect(1,"RESTORE").exists);
    CHECK(native_savedata::read(1,"RESTORE","OLD.BIN",1,0,100,key).bytes==old_data);
    CHECK(std::filesystem::exists(replacement->pending/"state.bin") && !std::filesystem::exists(replacement->recovery));

    // Resume verified cleanup even when its old metadata and one listed file are already gone.
    transaction=native_savedata::begin(1,"CLEANUP",metadata.data());store(*transaction,"OLD.BIN",1,old_data,key);
    store(*transaction,"SECRET.BIN",0,secret,key);native_savedata::commit(*transaction);
    const auto old_state=bytes(transaction->target/"state.bin"),old_index=bytes(transaction->target/"files.bin");
    const auto old_secret=bytes(transaction->target/"data"/"secure-SECRET.BIN");
    replacement=native_savedata::begin(1,"CLEANUP",metadata.data(),2);store(*replacement,"NEW.BIN",1,new_data,key);native_savedata::commit(*replacement);
    std::filesystem::create_directories(replacement->previous/"data");
    write(replacement->previous/"data"/"secure-SECRET.BIN",old_secret);recovery(replacement->recovery,old_state,old_index);
    const auto extra=replacement->previous/"unlisted.bin";write(extra,old_data);
    stopped([&] { native_savedata::inspect(1,"CLEANUP"); });CHECK(bytes(extra)==old_data && std::filesystem::exists(replacement->recovery));
    CHECK(std::filesystem::remove(extra));
    CHECK(native_savedata::inspect(1,"CLEANUP").files.size()==1);
    CHECK(!std::filesystem::exists(replacement->previous) && !std::filesystem::exists(replacement->recovery));
    CHECK(native_savedata::read(1,"CLEANUP","NEW.BIN",1,0,100,key).bytes==new_data);
    std::puts("Native saves: same-owner recreate3 requires current stat, empty recreate2, replacement, durable recovery and authenticated reads verified");return 0;
#else
    return 2;
#endif
} catch(const std::exception& error) { std::fprintf(stderr,"%s\n",error.what());return 1; }
catch(const Stopped&) { std::fputs("unexpected savedata fail-closed stop\n",stderr);return 1; }
