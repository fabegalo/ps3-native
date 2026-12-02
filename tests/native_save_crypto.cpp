// Include the implementation to test its private AES-GCM primitive without exposing nonce selection to storage.
#include "../src/native_save_crypto.cpp"
#include <cstdio>

#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"crypto check failed at line %d\n",__LINE__);return 1; } } while(0)
namespace {
std::vector<uint8_t> hex(std::string_view text) {
    std::vector<uint8_t> result;
    auto digit=[](char c) { return unsigned(c<='9'?c-'0':c-'a'+10); };
    for(size_t i=0;i<text.size();i+=2) result.push_back(uint8_t(digit(text[i])*16+digit(text[i+1])));
    return result;
}
}
int main() {
    using namespace native_save_crypto;
#ifdef _WIN32
    // NIST GCM-AES128 examples 1 and 2, independent ciphertext and authentication tags:
    // https://csrc.nist.gov/CSRC/media/Projects/Cryptographic-Standards-and-Guidelines/documents/examples/AES_GCM.pdf
    const auto key_bytes=hex("feffe9928665731c6d6a8f9467308308");
    Key key;std::copy(key_bytes.begin(),key_bytes.end(),key.begin());
    const auto nonce_bytes=hex("cafebabefacedbaddecaf888");
    std::array<uint8_t,12> nonce;std::copy(nonce_bytes.begin(),nonce_bytes.end(),nonce.begin());
    std::array<uint8_t,16> tag{};std::vector<uint8_t> encrypted,verified;
    CHECK(crypt(true,key,nonce,{}, {},tag,encrypted));
    CHECK(encrypted.empty() && std::equal(tag.begin(),tag.end(),hex("3247184b3c4f69a44dbcd22887bbb418").begin()));
    const auto plain=hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255");
    const auto expected=hex("42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091473f5985");
    CHECK(crypt(true,key,nonce,{},plain,tag,encrypted));CHECK(encrypted==expected);
    CHECK(std::equal(tag.begin(),tag.end(),hex("4d5c2af327cd64a62cf35abd2ba6fab4").begin()));
    CHECK(crypt(false,key,nonce,{},encrypted,tag,verified) && verified==plain);
    auto bad_tag=tag;bad_tag[0]^=1;verified.assign(10,0xEE);
    CHECK(!crypt(false,key,nonce,{},encrypted,bad_tag,verified) && verified.empty());
    const std::array<uint8_t,1> wrong_aad={1};verified.assign(10,0xEE);
    CHECK(!crypt(false,key,nonce,wrong_aad,encrypted,tag,verified) && verified.empty());

    std::vector<uint8_t> message(4096);for(size_t i=0;i<message.size();++i) message[i]=uint8_t(i*31+7);
    std::vector<uint8_t> first,second;
    CHECK(seal(1,"SYNTHETIC_SAVE","DATA.BIN",key,message,first));
    CHECK(seal(1,"SYNTHETIC_SAVE","DATA.BIN",key,message,second));
    CHECK(first.size()==header_size+message.size());
    CHECK(!std::equal(first.begin()+24,first.begin()+36,second.begin()+24));
    CHECK(std::search(first.begin(),first.end(),message.begin(),message.end())==first.end());
    CHECK(open(1,"SYNTHETIC_SAVE","DATA.BIN",key,first,verified) && verified==message);
    auto wrong_key=key;wrong_key[0]^=1;verified.assign(10,0xEE);
    CHECK(!open(1,"SYNTHETIC_SAVE","DATA.BIN",wrong_key,first,verified) && verified.empty());
    for(unsigned field:{0u,8u,12u,16u,23u,24u,35u,36u,40u,55u,56u}) {
        auto altered=first;altered[field]^=1;verified.assign(10,0xEE);
        CHECK(!open(1,"SYNTHETIC_SAVE","DATA.BIN",key,altered,verified) && verified.empty());
    }
    for(size_t size:{size_t(0),size_t(55),first.size()-1}) {
        verified.assign(10,0xEE);
        CHECK(!open(1,"SYNTHETIC_SAVE","DATA.BIN",key,std::span(first).first(size),verified) && verified.empty());
    }
    auto extended=first;extended.push_back(0);verified.assign(10,0xEE);
    CHECK(!open(1,"SYNTHETIC_SAVE","DATA.BIN",key,extended,verified) && verified.empty());
    verified.assign(10,0xEE);CHECK(!open(2,"SYNTHETIC_SAVE","DATA.BIN",key,first,verified) && verified.empty());
    verified.assign(10,0xEE);CHECK(!open(1,"OTHER_SAVE","DATA.BIN",key,first,verified) && verified.empty());
    verified.assign(10,0xEE);CHECK(!open(1,"SYNTHETIC_SAVE","OTHER.BIN",key,first,verified) && verified.empty());
    CHECK(seal(1,"AB","C",key,message,second));
    CHECK(!open(1,"A","BC",key,second,verified) && verified.empty());
    CHECK(seal(1,"SYNTHETIC_SAVE","EMPTY.BIN",key,{},second));
    CHECK(open(1,"SYNTHETIC_SAVE","EMPTY.BIN",key,second,verified) && verified.empty());
    auto oversized=second;put64(oversized.data()+16,max_plaintext_size+1);
    CHECK(!open(1,"SYNTHETIC_SAVE","EMPTY.BIN",key,oversized,verified) && verified.empty());
    Key zero{};CHECK(!seal(1,"SYNTHETIC_SAVE","DATA.BIN",zero,message,verified) && verified.empty());
    CHECK(!seal(0,"SYNTHETIC_SAVE","DATA.BIN",key,message,verified) && verified.empty());
    CHECK(!seal(1,std::string_view("A\0B",3),"DATA.BIN",key,message,verified) && verified.empty());
    CHECK(!seal(1,"SYNTHETIC_SAVE",std::string_view("A\0B",3),key,message,verified) && verified.empty());
    CHECK(seal(1,"SYNTHETIC_SAVE","DATA.BIN",key,message,message));
    CHECK(open(1,"SYNTHETIC_SAVE","DATA.BIN",key,message,message) && message.size()==4096);
    std::puts("Native secure save: NIST AES-GCM vectors, authenticated identity, bounded container and tamper rejection passed");
#else
    Key key{};key[0]=1;std::vector<uint8_t> output(1,1);
    CHECK(!seal(1,"SYNTHETIC_SAVE","DATA.BIN",key,{},output) && output.empty());
    CHECK(!open(1,"SYNTHETIC_SAVE","DATA.BIN",key,{},output) && output.empty());
    std::puts("Native secure save: unsupported platform rejects without a crypto fallback");
#endif
    return 0;
}
