#include "native_fat.h"
#include "ps3emu/error_codes.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace native_fat {
namespace fs=std::filesystem;
namespace {
[[noreturn]] void invalid(const char* message) { throw std::runtime_error(message); }
[[noreturn]] void fail(uint32_t code) { throw Error{int32_t(code)}; }
uint32_t dword(const std::vector<uint8_t>& b,size_t p) {
    return uint32_t(b.at(p))|(uint32_t(b.at(p+1))<<8)|(uint32_t(b.at(p+2))<<16)|(uint32_t(b.at(p+3))<<24);
}
std::vector<std::string> components(const std::string& path) {
    std::vector<std::string> result;
    for(size_t at=0;at<path.size();) {
        if(path[at]=='/') { ++at;continue; }
        auto end=path.find('/',at);if(end==path.npos) end=path.size();
        auto part=path.substr(at,end-at);
        if(part==".." || part=="." || part.find_first_of("\\:\"*?<>|")!=part.npos) fail(CELL_EINVAL);
        if(part.size()>255) fail(CELL_ENAMETOOLONG);
        result.push_back(std::move(part));at=end;
    }
    return result;
}
std::string folded(std::string name) {
    for(auto& ch:name) if(ch>='a' && ch<='z') ch-=32;
    return name;
}
std::u16string utf16(const std::string& text) {
    std::u16string out;
    for(size_t i=0;i<text.size();) {
        const auto first=uint8_t(text[i++]);uint32_t cp=first;unsigned tail=0;uint32_t minimum=0;
        if(first>=0xF0 && first<=0xF4) { cp=first&7;tail=3;minimum=0x10000; }
        else if(first>=0xE0 && first<=0xEF) { cp=first&15;tail=2;minimum=0x800; }
        else if(first>=0xC2 && first<=0xDF) { cp=first&31;tail=1;minimum=0x80; }
        else if(first>=0x80) fail(CELL_EINVAL);
        if(i+tail>text.size()) fail(CELL_EINVAL);
        for(unsigned n=0;n<tail;++n) { const auto next=uint8_t(text[i++]);if((next&0xC0)!=0x80) fail(CELL_EINVAL);cp=(cp<<6)|(next&63); }
        if(cp<minimum || cp>0x10FFFF || (cp>=0xD800 && cp<=0xDFFF) || cp<32) fail(CELL_EINVAL);
        if(cp<0x10000) out+=char16_t(cp);
        else { cp-=0x10000;out+=char16_t(0xD800+(cp>>10));out+=char16_t(0xDC00+(cp&1023)); }
    }
    if(out.empty() || out.size()>255 || out.back()=='.' || out.back()==' ') fail(CELL_EINVAL);
    return out;
}
std::string utf8(const std::u16string& text) {
    std::string out;
    for(size_t i=0;i<text.size();++i) {
        uint32_t cp=text[i];
        if(cp>=0xD800 && cp<=0xDBFF) {
            if(++i==text.size() || text[i]<0xDC00 || text[i]>0xDFFF) invalid("invalid FAT UTF16 surrogate");
            cp=0x10000+((cp-0xD800)<<10)+(text[i]-0xDC00);
        } else if(cp>=0xDC00 && cp<=0xDFFF) invalid("unpaired FAT UTF16 surrogate");
        if(cp<0x80) out+=char(cp);
        else if(cp<0x800) { out+=char(0xC0|(cp>>6));out+=char(0x80|(cp&63)); }
        else if(cp<0x10000) { out+=char(0xE0|(cp>>12));out+=char(0x80|((cp>>6)&63));out+=char(0x80|(cp&63)); }
        else { out+=char(0xF0|(cp>>18));out+=char(0x80|((cp>>12)&63));out+=char(0x80|((cp>>6)&63));out+=char(0x80|(cp&63)); }
    }
    return out;
}
constexpr unsigned lfn_fields[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
uint8_t checksum(const uint8_t* name) {
    uint8_t value=0;for(unsigned i=0;i<11;++i) value=uint8_t((value>>1)|(value<<7))+name[i];return value;
}
std::array<uint8_t,11> short_name(const std::string& name) {
    // Other names require LFN support, never truncation or host-name substitution.
    std::array<uint8_t,11> result;result.fill(' ');
    const auto dot=name.find('.');
    const auto count=dot==name.npos ? name.size() : dot;
    if(!count || count>8 || (dot!=name.npos && (name.size()-dot-1>3 || name.find('.',dot+1)!=name.npos)))
        invalid("FAT long filename preparation is required");
    const auto upper=folded(name);
    for(size_t i=0;i<upper.size();++i) {
        const auto c=uint8_t(upper[i]);
        if(c=='.') continue;
        if(c<=32 || c>=127 || c=='+' || c==',' || c==';' || c=='=' || c=='[' || c==']')
            invalid("FAT filename encoding is not supported");
        result[i<count ? i : 8+i-count-1]=c;
    }
    return result;
}
int64_t seconds(uint16_t date,uint16_t time) {
    using namespace std::chrono;
    const year_month_day day{year{1980+(date>>9)},month{unsigned((date>>5)&15)},std::chrono::day{unsigned(date&31)}};
    if(!day.ok() || (time>>11)>23 || ((time>>5)&63)>59 || (time&31)>29) invalid("invalid FAT timestamp");
    return duration_cast<std::chrono::seconds>((sys_days(day)+hours(time>>11)+minutes((time>>5)&63)+std::chrono::seconds(2*(time&31))).time_since_epoch()).count();
}
std::pair<uint16_t,uint16_t> now() {
    using namespace std::chrono;
    const auto stamp=floor<std::chrono::seconds>(system_clock::now());
    const auto day=floor<days>(stamp);const year_month_day ymd{day};
    const hh_mm_ss tod{stamp-day};const auto y=int(ymd.year());
    if(y<1980 || y>2107) invalid("host clock is outside FAT date range");
    return {uint16_t(((y-1980)<<9)|(unsigned(ymd.month())<<5)|unsigned(ymd.day())),
            uint16_t((tod.hours().count()<<11)|(tod.minutes().count()<<5)|(tod.seconds().count()/2))};
}
}
uint16_t Volume::word(size_t p) const { return uint16_t(bytes.at(p))|(uint16_t(bytes.at(p+1))<<8); }
void Volume::word(size_t p,uint16_t v) { bytes.at(p)=uint8_t(v);bytes.at(p+1)=uint8_t(v>>8); }
Volume::Volume(const fs::path& image):path(image) {
    if(!path.is_absolute() || fs::is_symlink(fs::symlink_status(path))) invalid("unsafe FAT image path");
    const auto lock_path=fs::path(path.native()+fs::path(".lock").native());
#ifdef _WIN32
    const auto handle=CreateFileW(lock_path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(handle==INVALID_HANDLE_VALUE) invalid("FAT image is already leased or unavailable");
    lease=reinterpret_cast<intptr_t>(handle);
#else
    lease=::open(lock_path.c_str(),O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if(lease<0 || ::flock(int(lease),LOCK_EX|LOCK_NB)) { if(lease>=0) ::close(int(lease));lease=-1;invalid("FAT image is already leased or unavailable"); }
#endif
    try {
        // The image is replaced atomically, so a session that ended inside persist() leaves
        // only an uncommitted copy. The lease proves that no other session is writing it.
        const auto next=fs::path(path.native()+fs::path(".next").native());
        const auto leftover=fs::symlink_status(next);
        if(fs::exists(leftover)) {
            if(!fs::is_regular_file(leftover)) invalid("unsafe FAT transaction path");
            fs::remove(next);fprintf(stderr,"[storage] discarded an uncommitted FAT transaction\n");
        }
        if(fs::exists(path)) {
            if(!fs::is_regular_file(path) || fs::file_size(path)!=16*1024*1024) invalid("unexpected FAT image size/type");
#ifdef _WIN32
            FILE* f=_wfopen(path.c_str(),L"rb");
#else
            FILE* f=fopen(path.c_str(),"rb");
#endif
            if(!f) invalid("cannot read FAT image");
            bytes.resize(16*1024*1024);const auto n=fread(bytes.data(),1,bytes.size(),f);const bool error=ferror(f);fclose(f);
            if(n!=bytes.size() || error) invalid("incomplete FAT image read");
            validate();
        } else {
            // Explicit virtual profile v1: two identical 16 MiB FAT16 devices.
            bytes.resize(16*1024*1024);bytes[0]=0xEB;bytes[1]=0x3C;bytes[2]=0x90;
            memcpy(bytes.data()+3,"PS3NATV1",8);word(11,512);bytes[13]=4;word(14,1);bytes[16]=2;
            word(17,512);word(19,32768);bytes[21]=0xF8;word(22,32);bytes[36]=0x80;bytes[38]=0x29;
            memcpy(bytes.data()+43,"PS3 VIRTUAL",11);memcpy(bytes.data()+54,"FAT16   ",8);word(510,0xAA55);
            for(auto offset:{512u,512u+32u*512u}) { word(offset,0xFFF8);word(offset+2,0xFFFF); }
            validate();persist(true);
        }
        fprintf(stderr,"[storage] virtual FAT16 image active (%u sectors, %u-byte sectors, %u-byte clusters)\n",unsigned(bytes.size()/512),512,cluster_bytes);
    } catch(...) {
#ifdef _WIN32
        CloseHandle(reinterpret_cast<HANDLE>(lease));
#else
        ::close(int(lease));
#endif
        lease=-1;throw;
    }
}
Volume::~Volume() {
#ifdef _WIN32
    if(lease!=-1) CloseHandle(reinterpret_cast<HANDLE>(lease));
#else
    if(lease!=-1) ::close(int(lease));
#endif
}
void Volume::validate() {
    // Restrict writable mounts to the emitted profile; never repair a foreign image.
    if(word(510)!=0xAA55 || memcmp(bytes.data()+3,"PS3NATV1",8) || word(11)!=512 || bytes[13]!=4 ||
       word(14)!=1 || bytes[16]!=2 || word(17)!=512 || word(19)!=32768 || word(22)!=32 || dword(bytes,32))
        invalid("invalid or unsupported virtual FAT BPB");
    fat=512;fat_bytes=word(22)*512;root=fat+2*fat_bytes;root_entries=word(17);data=root+root_entries*32;
    cluster_bytes=word(11)*bytes[13];clusters=uint32_t((bytes.size()-data)/cluster_bytes);
    if(clusters<4085 || clusters>=65525 || (clusters+2)*2>fat_bytes ||
       memcmp(bytes.data()+fat,bytes.data()+fat+fat_bytes,fat_bytes) || word(fat)!=0xFFF8 || word(fat+2)!=0xFFFF)
        invalid("invalid FAT16 allocation tables");
    for(uint32_t c=2;c<clusters+2;++c) {
        const auto next=word(fat+c*2);
        if(next && next<0xFFF8 && (next<2 || next>=clusters+2)) invalid("FAT cluster points outside data region");
    }
    // Acyclic, singly owned allocations; catch cross-links before allowing writes.
    std::vector<uint8_t> used(clusters+2);
    std::vector<uint16_t> pending{0};
    for(size_t index=0;index<pending.size();++index) {
        const auto dir=pending[index];
        const auto entries=slots(dir);
        for(size_t index=0;index<entries.size();++index) {
            const auto offset=entries[index];
            const auto first=bytes[offset];if(!first) break;
            if(first==0xE5 || bytes[offset+11]==0x0F || (bytes[offset+11]&8) || first=='.') continue;
            if(word(offset+20)) invalid("FAT16 entry has high cluster bits");
            name(offset,entries,index);
            const auto sequence=chain(word(offset+26));
            for(auto c:sequence) { if(used[c]++) invalid("cross-linked FAT allocations"); }
            if(bytes[offset+11]&16) {
                if(sequence.empty()) invalid("directory without allocated storage");
                pending.push_back(sequence.front());
            } else if(dword(bytes,offset+28)>sequence.size()*uint64_t(cluster_bytes)) invalid("file exceeds its FAT allocation");
        }
    }
    for(uint32_t c=2;c<clusters+2;++c) if(word(fat+c*2) && !used[c]) invalid("unreferenced FAT allocation");
}
uint32_t Volume::cluster_offset(uint16_t c) const {
    if(c<2 || c>=clusters+2) invalid("invalid FAT cluster");
    return data+(c-2)*cluster_bytes;
}
std::vector<uint16_t> Volume::chain(uint16_t c) const {
    std::vector<uint16_t> result;std::set<uint16_t> seen;
    while(c) {
        cluster_offset(c);if(!seen.insert(c).second) invalid("cyclic FAT chain");result.push_back(c);
        const auto next=word(fat+c*2);if(next>=0xFFF8) break;
        if(!next) invalid("unterminated FAT chain");c=next;
    }
    return result;
}
std::vector<uint32_t> Volume::slots(uint16_t dir) const {
    std::vector<uint32_t> result;
    if(!dir) { for(uint32_t i=0;i<root_entries;++i) result.push_back(root+i*32); }
    else for(auto c:chain(dir)) { const auto begin=cluster_offset(c);for(uint32_t i=0;i<cluster_bytes;i+=32) result.push_back(begin+i); }
    return result;
}
uint32_t Volume::lookup(const std::string& path) const {
    uint32_t found=UINT32_MAX;uint16_t dir=0;
    for(const auto& part:components(path)) {
        if(found!=UINT32_MAX && !(bytes[found+11]&16)) fail(CELL_ENOTDIR);
        utf16(part);const auto wanted=folded(part);found=UINT32_MAX;
        const auto entries=slots(dir);
        for(size_t index=0;index<entries.size();++index) {
            const auto offset=entries[index];
            if(!bytes[offset]) break;
            if(bytes[offset]==0xE5 || bytes[offset+11]==0x0F || (bytes[offset+11]&8)) continue;
            std::string alias;
            for(unsigned i=0;i<8 && bytes[offset+i]!=' ';++i) alias+=char(bytes[offset+i]);
            if(bytes[offset+8]!=' ') { alias+='.';for(unsigned i=8;i<11 && bytes[offset+i]!=' ';++i) alias+=char(bytes[offset+i]); }
            if(folded(name(offset,entries,index))==wanted || alias==wanted) { found=offset;break; }
        }
        if(found==UINT32_MAX) fail(CELL_ENOENT);
        dir=word(found+26);
    }
    return found;
}
std::string Volume::name(uint32_t offset,const std::vector<uint32_t>& entries,size_t index) const {
    if(index && bytes[entries[index-1]+11]==0x0F) {
        std::u16string text;const auto sum=checksum(bytes.data()+offset);
        for(unsigned ordinal=1;ordinal<=20;++ordinal) {
            if(index<ordinal) invalid("incomplete FAT long name");
            const auto p=entries[index-ordinal];
            if(bytes[p+11]!=0x0F || bytes[p+12] || bytes[p+13]!=sum || word(p+26) || (bytes[p]&0xBF)!=ordinal)
                invalid("invalid FAT long name sequence/checksum");
            for(auto field:lfn_fields) text+=char16_t(word(p+field));
            if(bytes[p]&0x40) {
                const auto end=text.find(char16_t(0));
                if(end!=text.npos) {
                    for(size_t i=end+1;i<text.size();++i) if(text[i]!=0xFFFF) invalid("invalid FAT long name padding");
                    text.resize(end);
                }
                if(text.empty() || text.size()>255) invalid("invalid FAT long name length");
                const auto result=utf8(text);utf16(result);return result;
            }
        }
        invalid("FAT long name exceeds directory limit");
    }
    std::string result;
    for(unsigned i=0;i<8 && bytes[offset+i]!=' ';++i) result+=char(bytes[offset+i]);
    if(bytes[offset+8]!=' ') { result+='.';for(unsigned i=8;i<11 && bytes[offset+i]!=' ';++i) result+=char(bytes[offset+i]); }
    for(size_t i=0;i<result.size();++i) if(((bytes[offset+12]&8) && (result.find('.')==result.npos || i<result.find('.'))) ||
        ((bytes[offset+12]&16) && result.find('.')!=result.npos && i>result.find('.'))) if(result[i]>='A' && result[i]<='Z') result[i]+=32;
    return result;
}
uint32_t Volume::create(uint16_t dir,const std::string& filename,uint8_t attributes) {
    const auto text=utf16(filename);auto entries=slots(dir);
    std::array<uint8_t,11> alias{};bool long_name=false;uint8_t lower=0;
    try { alias=short_name(filename); } catch(const std::runtime_error&) { long_name=true; }
    const auto dot=filename.find('.');
    for(unsigned segment=0;segment<2;++segment) {
        const auto begin=segment ? (dot==filename.npos ? filename.size() : dot+1) : 0;
        const auto end=segment || dot==filename.npos ? filename.size() : dot;
        bool lowercase=false,capital=false;
        for(size_t i=begin;i<end;++i) { lowercase|=filename[i]>='a' && filename[i]<='z';capital|=filename[i]>='A' && filename[i]<='Z'; }
        if(lowercase && capital) long_name=true;
        if(lowercase && !capital) lower|=uint8_t(segment?16:8);
    }
    if(long_name) {
        const auto cleaned=[](std::string input) { std::string out;for(auto c:folded(input)) if((c>='A'&&c<='Z') || (c>='0'&&c<='9')) out+=c;return out.empty()?std::string("FILE"):out; };
        const auto base=cleaned(filename.substr(0,dot));const auto ext=dot==filename.npos?std::string():cleaned(filename.substr(dot+1));
        bool chosen=false;
        for(unsigned n=1;n<100000;++n) {
            const auto suffix="~"+std::to_string(n);alias.fill(' ');
            const auto head=base.substr(0,8-suffix.size())+suffix;std::copy(head.begin(),head.end(),alias.begin());
            std::copy_n(ext.begin(),std::min<size_t>(ext.size(),3),alias.begin()+8);
            bool exists=false;for(auto p:entries) if(bytes[p] && bytes[p]!=0xE5 && bytes[p+11]!=0x0F && !memcmp(bytes.data()+p,alias.data(),11)) exists=true;
            if(!exists) { chosen=true;break; }
        }
        if(!chosen) fail(CELL_ENOSPC);
    }
    const size_t long_count=long_name ? (text.size()+12)/13 : 0;
    const auto needed=long_count+1;size_t first=0,count=0;
    for(size_t i=0;i<entries.size();++i) {
        const auto p=entries[i];if(!bytes[p] || bytes[p]==0xE5) { if(!count) first=i;if(++count==needed) break; } else count=0;
    }
    if(count<needed) {
        if(!dir) fail(CELL_ENOSPC);
        const auto sequence=chain(dir);const auto added=allocate();
        word(fat+sequence.back()*2,added);word(fat+fat_bytes+sequence.back()*2,added);
        const auto begin=cluster_offset(added);if(!count) first=entries.size();
        for(uint32_t at=0;at<cluster_bytes;at+=32) entries.push_back(begin+at);
        if(count+cluster_bytes/32<needed) invalid("FAT directory extension cannot hold name");
    }
    const auto sum=checksum(alias.data());
    for(size_t i=0;i<long_count;++i) {
        const auto p=entries[first+i];std::fill_n(bytes.begin()+p,32,0xFF);
        const size_t ordinal=long_count-i;bytes[p]=uint8_t(ordinal|(i?0:0x40));bytes[p+11]=0x0F;bytes[p+12]=0;bytes[p+13]=sum;word(p+26,0);
        for(size_t j=0;j<13;++j) { const auto character=(ordinal-1)*13+j;word(p+lfn_fields[j],character<text.size()?text[character]:character==text.size()?0:0xFFFF); }
    }
    const auto slot=entries[first+long_count];std::fill_n(bytes.begin()+slot,32,0);std::copy(alias.begin(),alias.end(),bytes.begin()+slot);
    const auto [date,time]=now();bytes[slot+11]=attributes;bytes[slot+12]=long_name?0:lower;
    word(slot+14,time);word(slot+16,date);word(slot+18,date);word(slot+22,time);word(slot+24,date);return slot;
}
uint16_t Volume::allocate() {
    for(uint32_t c=2;c<clusters+2;++c) if(!word(fat+c*2)) {
        word(fat+c*2,0xFFFF);word(fat+fat_bytes+c*2,0xFFFF);
        memset(bytes.data()+cluster_offset(uint16_t(c)),0,cluster_bytes);return uint16_t(c);
    }
    fail(CELL_ENOSPC);
}
void Volume::persist(bool create) {
    auto next=fs::path(path.native()+fs::path(".next").native());
#ifdef _WIN32
    HANDLE file=CreateFileW(next.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr);
    if(file==INVALID_HANDLE_VALUE) invalid("cannot create FAT transaction");
    DWORD n=0;const bool written=WriteFile(file,bytes.data(),DWORD(bytes.size()),&n,nullptr) && n==bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    const bool replaced=written && MoveFileExW(next.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH|(create?0:MOVEFILE_REPLACE_EXISTING));
    if(!replaced) { DeleteFileW(next.c_str());invalid("FAT transaction was not committed"); }
#else
    const int file=::open(next.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC|O_NOFOLLOW,0600);
    if(file<0) invalid("cannot create FAT transaction");
    size_t count=0;while(count<bytes.size()) { const auto n=::write(file,bytes.data()+count,bytes.size()-count);if(n<=0) break;count+=size_t(n); }
    const bool written=count==bytes.size() && ::fsync(file)==0;::close(file);
    const bool replaced=written && (create ? ::link(next.c_str(),path.c_str())==0 : ::rename(next.c_str(),path.c_str())==0);
    if(!replaced) { ::unlink(next.c_str());invalid("FAT transaction was not committed"); }
    if(create) ::unlink(next.c_str());
    const int parent=::open(path.parent_path().c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(parent<0) invalid("cannot flush FAT parent");const int result=::fsync(parent);::close(parent);if(result) invalid("cannot flush FAT parent");
#endif
}
Stat Volume::stat(const std::string& path) {
    std::lock_guard lock(mutex);const auto entry=lookup(path);
    return entry_stat(entry);
}
Stat Volume::entry_stat(uint32_t entry) const {
    if(entry==UINT32_MAX) invalid("FAT root stat metadata requires an audited mapping");
    const auto attr=bytes[entry+11];const bool dir=attr&16;
    // Retail 4.93 0x16E554: SYSTEM selects root ownership, HIDDEN selects private permissions.
    const uint32_t permission=(attr&4) && !(attr&2) ? ((attr&1)?0444:0644) : ((attr&1)?0400:0600);
    const uint32_t owner=attr&4 ? 0 : UINT32_MAX;
    return {(dir?0040111u:0100000u)|permission,owner,owner,
        seconds(word(entry+18),0),seconds(word(entry+24),word(entry+22)),seconds(word(entry+16),word(entry+14)),
        dir ? chain(word(entry+26)).size()*uint64_t(cluster_bytes) : dword(bytes,entry+28),word(11)};
}
void Volume::mkdir(const std::string& path,uint32_t mode) {
    std::lock_guard lock(mutex);const auto parts=components(path);
    if(parts.empty()) fail(CELL_EEXIST);
    // Enable only the creation mode reached and audited in the original VSH.
    if(mode!=0700) invalid("FAT mkdir mode requires audit");
    std::string parent;for(size_t i=0;i+1<parts.size();++i) parent+='/'+parts[i];
    const auto owner=lookup(parent);
    if(owner!=UINT32_MAX && !(bytes[owner+11]&16)) fail(CELL_ENOTDIR);
    try { lookup(path);fail(CELL_EEXIST); } catch(const Error& e) { if(e.code!=int32_t(CELL_ENOENT)) throw; }
    const uint16_t dir=owner==UINT32_MAX ? 0 : word(owner+26);
    auto before=bytes;
    try {
        const auto slot=create(dir,parts.back(),0x16);
        const auto cluster=allocate();
        // 0x17CA50: owner writable -> !READONLY; root/private -> SYSTEM|HIDDEN.
        word(slot+26,cluster);
        const auto first=cluster_offset(cluster);memcpy(bytes.data()+first,bytes.data()+slot,32);memset(bytes.data()+first,' ',11);bytes[first]='.';
        memcpy(bytes.data()+first+32,bytes.data()+first,32);bytes[first+33]='.';word(first+32+26,dir);
        validate();persist(false);
    } catch(...) { bytes=std::move(before);throw; }
}
void Volume::directory(const std::string& path) {
    std::lock_guard lock(mutex);const auto entry=lookup(path);
    if(entry!=UINT32_MAX && !(bytes[entry+11]&16)) fail(CELL_ENOTDIR);
}
bool Volume::readdir(const std::string& path,uint32_t& cursor,uint8_t* output) {
    std::lock_guard lock(mutex);const auto entry=lookup(path);
    if(entry!=UINT32_MAX && !(bytes[entry+11]&16)) fail(CELL_ENOTDIR);
    const auto entries=slots(entry==UINT32_MAX ? 0 : word(entry+26));
    while(cursor<entries.size()) {
        const auto offset=entries[cursor];
        if(!bytes[offset]) return false;
        ++cursor;
        if(bytes[offset]==0xE5 || (bytes[offset+11]&8)) continue;
        const auto filename=name(offset,entries,cursor-1);
        if(filename.size()>255) fail(CELL_ENAMETOOLONG);
        memset(output,0,258);output[0]=bytes[offset+11]&16 ? 1 : 2;output[1]=uint8_t(filename.size());memcpy(output+2,filename.data(),filename.size());return true;
    }
    return false;
}
uint32_t Volume::open(const std::string& path,uint32_t flags,uint32_t mode) {
    std::lock_guard lock(mutex);
    if(!((flags<=2 && mode==0) || ((flags==0x42 || flags==0x242) && mode==0600))) invalid("FAT open flags/mode require audit");
    uint32_t entry;bool created=false;
    try { entry=lookup(path); }
    catch(const Error& e) {
        if(e.code!=int32_t(CELL_ENOENT) || !(flags&0x40)) throw;
        const auto parts=components(path);if(parts.empty()) fail(CELL_EISDIR);
        std::string parent;for(size_t i=0;i+1<parts.size();++i) parent+='/'+parts[i];
        const auto owner=lookup(parent);
        if(owner!=UINT32_MAX && !(bytes[owner+11]&16)) fail(CELL_ENOTDIR);
        auto before=bytes;
        try { entry=create(owner==UINT32_MAX ? 0 : word(owner+26),parts.back(),0x26);validate();persist(false);created=true; }
        catch(...) { bytes=std::move(before);throw; }
    }
    if(entry==UINT32_MAX || (bytes[entry+11]&16)) fail(CELL_EISDIR);
    if((flags&3) && (bytes[entry+11]&1)) fail(CELL_EACCES);
    if((flags&0x200) && !created) {
        auto before=bytes;
        try {
            for(auto c:chain(word(entry+26))) { word(fat+c*2,0);word(fat+fat_bytes+c*2,0); }
            word(entry+26,0);word(entry+28,0);word(entry+30,0);const auto [date,time]=now();word(entry+22,time);word(entry+24,date);
            validate();persist(false);
        } catch(...) { bytes=std::move(before);throw; }
    }
    return entry;
}
uint64_t Volume::size(uint32_t entry) { std::lock_guard lock(mutex);return dword(bytes,entry+28); }
void Volume::sync() { std::lock_guard lock(mutex);persist(false); }
Stat Volume::fstat(uint32_t entry) { std::lock_guard lock(mutex);return entry_stat(entry); }
uint32_t Volume::read(uint32_t entry,uint64_t position,void* output,uint32_t requested) {
    std::lock_guard lock(mutex);const auto length=dword(bytes,entry+28);
    if(position>=length) return 0;
    const auto count=uint32_t(std::min<uint64_t>(requested,length-position));const auto sequence=chain(word(entry+26));
    uint32_t copied=0;
    while(copied<count) {
        const auto at=position+copied;const auto index=at/cluster_bytes,within=at%cluster_bytes;
        const auto block=uint32_t(std::min<uint64_t>(count-copied,cluster_bytes-within));
        if(index>=sequence.size()) invalid("FAT read exceeds allocation");
        memcpy(static_cast<uint8_t*>(output)+copied,bytes.data()+cluster_offset(sequence[size_t(index)])+within,block);copied+=block;
    }
    return count;
}
uint32_t Volume::write(uint32_t entry,uint64_t position,const void* input,uint32_t requested) {
    std::lock_guard lock(mutex);
    if(!requested) return 0;
    if(position>UINT32_MAX || requested>UINT32_MAX-position || position+requested>uint64_t(clusters)*cluster_bytes) fail(CELL_ENOSPC);
    auto before=bytes;
    try {
        auto sequence=chain(word(entry+26));const auto end=position+requested;
        const auto needed=(end+cluster_bytes-1)/cluster_bytes;
        while(sequence.size()<needed) {
            const auto cluster=allocate();
            if(sequence.empty()) word(entry+26,cluster);
            else { word(fat+sequence.back()*2,cluster);word(fat+fat_bytes+sequence.back()*2,cluster); }
            sequence.push_back(cluster);
        }
        const uint64_t old_size=dword(bytes,entry+28);
        // Zero the seek gap as part of the same allocation transaction.
        for(uint64_t at=old_size;at<position;) {
            const auto n=size_t(std::min<uint64_t>(position-at,cluster_bytes-at%cluster_bytes));
            memset(bytes.data()+cluster_offset(sequence[size_t(at/cluster_bytes)])+at%cluster_bytes,0,n);at+=n;
        }
        uint32_t copied=0;
        while(copied<requested) {
            const auto at=position+copied;const auto n=uint32_t(std::min<uint64_t>(requested-copied,cluster_bytes-at%cluster_bytes));
            memcpy(bytes.data()+cluster_offset(sequence[size_t(at/cluster_bytes)])+at%cluster_bytes,static_cast<const uint8_t*>(input)+copied,n);copied+=n;
        }
        const auto new_size=uint32_t(std::max(old_size,end));word(entry+28,uint16_t(new_size));word(entry+30,uint16_t(new_size>>16));
        const auto [date,time]=now();word(entry+22,time);word(entry+24,date);bytes[entry+11]|=0x20;
        validate();persist(false);return requested;
    } catch(...) { bytes=std::move(before);throw; }
}
}
