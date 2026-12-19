#include "spu_context.h"
#include "spu_channel_word.h"
#include "spu_recomp.h"
#include "spu_interp.h"
#include "spu_helpers.h"
#include <cstdio>
#include <cstring>

namespace {
constexpr uint64_t address=UINT64_C(0x100031000);
void channel(spu_context* c,uint32_t ch,uint32_t value) { spu_wrch(c,ch,spu_make_preferred_u32(value)); }
struct Memory {
    spu_context* context;
    uint8_t bytes[128];
    unsigned calls=0;
    bool pending=false;
    bool change_domain=false;
};
uint8_t* resolve(spu_context* c,uint64_t ea,uint32_t size,int write,void* owner) {
    auto& m=*static_cast<Memory*>(owner);
    if(c!=m.context || ea<address || ea-address>sizeof m.bytes || size>sizeof m.bytes-(ea-address) ||
       (write && ea-address<64)) return nullptr;
    ++m.calls;
    channel(c,MFC_WrTagUpdate,0);
    m.pending=spu_channel_word(c,MFC_RdTagStat)==0;
    if(m.change_domain) c->execution_domain=SPU_EXECUTION_GAMEOS;
    return m.bytes+(ea-address);
}
void transfer(spu_context* c,uint64_t ea,uint32_t lsa,uint32_t size,uint32_t command) {
    channel(c,MFC_LSA,lsa);channel(c,MFC_EAH,uint32_t(ea>>32));channel(c,MFC_EAL,uint32_t(ea));
    channel(c,MFC_Size,size);channel(c,MFC_TagID,7);channel(c,MFC_WrTagMask,1u<<7);
    channel(c,MFC_Cmd,command);
}
}
int native_isolated_dma_contract(const char* mode) {
    auto* c=new spu_context{};spu_context_init(c,0);c->execution_domain=SPU_EXECUTION_ISOLATED;
    Memory m{c,{}};for(unsigned i=0;i<128;++i) m.bytes[i]=uint8_t(i^0x5A);
    c->isolated_owner=&m;c->isolated_memory=resolve;
    if(!strcmp(mode,"small")) {
        for(uint32_t bytes=1;bytes<=8;bytes*=2) for(uint32_t offset=0;offset<16;offset+=bytes) {
            for(unsigned i=0;i<128;++i)m.bytes[i]=uint8_t(i^0x5A);
            memset(c->ls+0x1000,0xA5,32);m.calls=0;m.pending=false;
            transfer(c,address+offset,0x1000+offset,bytes,MFC_GET_CMD);
            if(m.calls!=1 || !m.pending)return 30;
            for(unsigned i=0;i<32;++i)
                if(c->ls[0x1000+i]!=(i>=offset && i<offset+bytes?uint8_t(i^0x5A):0xA5))return 31;
            transfer(c,address+64+offset,0x1000+offset,bytes,MFC_PUT_CMD);
            if(m.calls!=2 || !m.pending)return 32;
            for(unsigned i=0;i<128;++i)
                if(m.bytes[i]!=(i>=64+offset && i<64+offset+bytes?uint8_t((i-64)^0x5A):uint8_t(i^0x5A)))return 33;
            channel(c,MFC_WrTagUpdate,2);
            if(spu_channel_word(c,MFC_RdTagStat)!=(1u<<7))return 34;
        }
        transfer(c,address+8,SPU_LS_SIZE-8,8,MFC_GET_CMD);
        if(memcmp(c->ls+SPU_LS_SIZE-8,m.bytes+8,8))return 35;
        spu_mfc_release(c);delete c;
        puts("Isolated MFC: small GET/PUT preserve adjacent bytes, offsets, LS bounds and completion tags");return 0;
    }
    uint64_t ea=address;uint32_t lsa=0x1000,size=32,command=MFC_GET_CMD;
    if(!strcmp(mode,"readonly")) command=MFC_PUT_CMD;
    else if(!strcmp(mode,"truncated")) ea=uint32_t(address);
    else if(!strcmp(mode,"outside")) ea+=112;
    else if(!strcmp(mode,"alignment")) ++lsa;
    else if(!strcmp(mode,"ls_end")) lsa=SPU_LS_SIZE-16;
    else if(!strcmp(mode,"ea_end")) ea=UINT64_MAX-15;
    else if(!strcmp(mode,"size")) size=0x4010;
    else if(!strcmp(mode,"zero")) size=0;
    else if(!strcmp(mode,"small_alignment")) {size=2;lsa+=1;ea+=1;}
    else if(!strcmp(mode,"small_offset")) {size=4;lsa+=4;ea+=8;}
    else if(!strcmp(mode,"small_size")) size=3;
    else if(!strcmp(mode,"list")) command=MFC_GETL_CMD;
    else if(!strcmp(mode,"atomic")) command=0xD0;
    else if(!strcmp(mode,"domain")) m.change_domain=true;
    else if(!strcmp(mode,"channel")) { channel(c,SPU_WrOutMbox,1);return 20; }
    else if(!strcmp(mode,"read")) { spu_channel_word(c,SPU_RdInMbox);return 21; }
    else if(!strcmp(mode,"count")) { spu_rchcnt(c,SPU_RdInMbox);return 22; }
    else if(strcmp(mode,"copy")) return 23;
    memset(c->ls+lsa,0xA5,lsa<SPU_LS_SIZE-32?32:16);
    transfer(c,ea,lsa,size,command);
    if(strcmp(mode,"copy")) return 24;
    if(m.calls!=1 || !m.pending || memcmp(c->ls+0x1000,m.bytes,32) || spu_rchcnt(c,MFC_WrTagUpdate)!=1) return 1;
    channel(c,MFC_WrTagUpdate,2);
    if(spu_channel_word(c,MFC_RdTagStat)!=(1u<<7)) return 2;
    for(unsigned i=0;i<32;++i) c->ls[0x1000+i]=uint8_t(0xE0-i);
    transfer(c,address+64,0x1000,32,MFC_PUT_CMD);
    if(m.calls!=2 || !m.pending || memcmp(c->ls+0x1000,m.bytes+64,32)) return 3;
    for(unsigned i=0;i<128;++i) if((i<64 || i>=96) && m.bytes[i]!=uint8_t(i^0x5A)) return 4;
    channel(c,MFC_WrTagUpdate,2);
    if(spu_channel_word(c,MFC_RdTagStat)!=(1u<<7)) return 5;
    auto* other=new spu_context{};spu_context_init(other,0);other->execution_domain=SPU_EXECUTION_ISOLATED;
    Memory second{other,{}};memset(second.bytes,0x37,sizeof second.bytes);
    other->isolated_owner=&second;other->isolated_memory=resolve;
    transfer(other,address,0x1000,32,MFC_GET_CMD);
    if(!second.pending || other->ls[0x1000]!=0x37 || c->ls[0x1000]!=0xE0 || m.bytes[64]!=0xE0) return 6;
    spu_mfc_release(c);spu_mfc_release(other);delete c;delete other;
    puts("Isolated MFC: actual GET/PUT, 64-bit private addresses, permissions, pending/completed tags and separate contexts");return 0;
}
