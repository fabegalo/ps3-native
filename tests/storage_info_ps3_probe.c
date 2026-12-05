/* BSD-3-Clause. Read-only syscalls 609/808/822/867/873 probe; no firmware-derived code.
 * Requires a permitted process. Record firmware/model/authority/boot conditions.
 * Arguments: hexadecimal device ID, --stat /guest/path, --blocks /guest/path [1..3],
 * --appliance-info, or --product-mode.
 * --blocks optionally nulls one output to expose original partial-copy behavior.
 * No geometry is inferred here. */
#include <stdint.h>
extern int printf(const char*, ...);
extern int strcmp(const char*,const char*);

static int32_t query(uint32_t number,uint64_t device,uint8_t* output) {
    register uint64_t r3 __asm__("r3")=device;
    register uint64_t r4 __asm__("r4")=(uintptr_t)output;
    register uint64_t r11 __asm__("r11")=number;
    __asm__ volatile("sc" : "+r"(r3), "+r"(r4), "+r"(r11) : :
        "r0", "r5", "r6", "r7", "r8", "r9", "r10", "r12",
        "cr0", "cr1", "cr5", "cr6", "cr7", "ctr", "lr", "xer", "memory");
    return (int32_t)r3;
}

static int32_t query_blocks(const char* path,uint8_t* sector,uint8_t* allocation,uint8_t* logical) {
    register uint64_t r3 __asm__("r3")=(uintptr_t)path;
    register uint64_t r4 __asm__("r4")=(uintptr_t)sector;
    register uint64_t r5 __asm__("r5")=(uintptr_t)allocation;
    register uint64_t r6 __asm__("r6")=(uintptr_t)logical;
    register uint64_t r11 __asm__("r11")=822;
    __asm__ volatile("sc" : "+r"(r3), "+r"(r4), "+r"(r5), "+r"(r6), "+r"(r11) : :
        "r0", "r7", "r8", "r9", "r10", "r12", "cr0", "cr1", "cr5", "cr6", "cr7",
        "ctr", "lr", "xer", "memory");
    return (int32_t)r3;
}

int main(int argc,char** argv) {
    if((argc==3 || argc==4) && !strcmp(argv[1],"--blocks")) {
        unsigned null_output=0;
        if(argc==4) {
            if(argv[3][0]<'1' || argv[3][0]>'3' || argv[3][1]) return 2;
            null_output=(unsigned)(argv[3][0]-'0');
        }
        _Alignas(8) struct { uint8_t before[8],value[8],after[8]; } output[3];
        for(unsigned i=0;i<sizeof output;++i) ((uint8_t*)output)[i]=0xA5;
        const int32_t result=query_blocks(argv[2],null_output==1 ? 0 : output[0].value,
            null_output==2 ? 0 : output[1].value,null_output==3 ? 0 : output[2].value);
        int intact=1;
        for(unsigned i=0;i<3;++i) for(unsigned j=0;j<8;++j)
            if(output[i].before[j]!=0xA5 || output[i].after[j]!=0xA5) intact=0;
        printf("{\"probe\":\"ps3-native-fs-blocks-v1\",\"syscall\":822,\"result\":\"%08x\","
               "\"null_output\":%u,\"canaries_intact\":%s,\"outputs\":[",(unsigned)result,null_output,intact?"true":"false");
        for(unsigned i=0;i<3;++i) {
            printf(i?",\"":"\"");
            for(unsigned j=0;j<8;++j) printf("%02x",(unsigned)output[i].value[j]);
            printf("\"");
        }
        printf("],\"path_bytes\":\"");
        for(unsigned i=0;argv[2][i];++i) printf("%02x",(unsigned)(uint8_t)argv[2][i]);
        printf("\"}\n");return !intact?3:result?2:0;
    }

    if(argc==2 && !strcmp(argv[1],"--product-mode")) {
        struct { uint8_t before[8],value[1],after[8]; } output;
        for(unsigned i=0;i<sizeof output;++i) ((uint8_t*)&output)[i]=0xA5;
        const int32_t result=query(873,(uintptr_t)output.value,0);int intact=1;
        for(unsigned i=0;i<8;++i) if(output.before[i]!=0xA5 || output.after[i]!=0xA5) intact=0;
        printf("{\"probe\":\"ps3-native-product-mode-v1\",\"syscall\":873,\"result\":\"%08x\","
               "\"canaries_intact\":%s,\"bytes\":\"%02x\"}\n",
               (unsigned)result,intact?"true":"false",(unsigned)output.value[0]);
        return !intact?3:result?2:0;
    }
    if(argc==2 && !strcmp(argv[1],"--appliance-info")) {
        struct { uint8_t before[8],value[8],after[8]; } output;
        for(unsigned i=0;i<sizeof output;++i) ((uint8_t*)&output)[i]=0xA5;
        const int32_t result=query(867,0x19004,output.value);int intact=1;
        for(unsigned i=0;i<8;++i) if(output.before[i]!=0xA5 || output.after[i]!=0xA5) intact=0;
        printf("{\"probe\":\"ps3-native-appliance-info-v1\",\"syscall\":867,\"package\":\"00019004\","
               "\"result\":\"%08x\",\"canaries_intact\":%s,\"bytes\":\"",(unsigned)result,intact?"true":"false");
        for(unsigned i=0;i<8;++i) printf("%02x",(unsigned)output.value[i]);
        printf("\"}\n");return !intact?3:result?2:0;
    }
    if(argc==3 && !strcmp(argv[1],"--stat")) {
        struct { uint8_t before[8],value[52],after[8]; } output;
        for(unsigned i=0;i<sizeof output;++i) ((uint8_t*)&output)[i]=0xA5;
        const int32_t result=query(808,(uintptr_t)argv[2],output.value);int intact=1;
        for(unsigned i=0;i<8;++i) if(output.before[i]!=0xA5 || output.after[i]!=0xA5) intact=0;
        printf("{\"probe\":\"ps3-native-fs-stat-v1\",\"syscall\":808,\"result\":\"%08x\","
               "\"canaries_intact\":%s,\"bytes\":\"",(unsigned)result,intact?"true":"false");
        for(unsigned i=0;i<52;++i) printf("%02x",(unsigned)output.value[i]);
        printf("\",\"path_bytes\":\"");
        for(unsigned i=0;argv[2][i];++i) printf("%02x",(unsigned)(uint8_t)argv[2][i]);
        printf("\"}\n");return !intact?3:result?2:0;
    }
    uint64_t device=UINT64_C(0x0100000000000001);
    if(argc>2) return 2;
    if(argc==2) {
        const char* p=argv[1];unsigned digits=0;device=0;
        if(p[0]=='0' && (p[1]=='x' || p[1]=='X')) p+=2;
        for(;*p;++p) {
            unsigned digit=*p>='0' && *p<='9' ? (unsigned)(*p-'0') :
                *p>='a' && *p<='f' ? (unsigned)(*p-'a'+10) :
                *p>='A' && *p<='F' ? (unsigned)(*p-'A'+10) : 16;
            if(digit>15 || digits++==16) return 2;
            device=(device<<4)|digit;
        }
        if(!digits) return 2;
    }
    struct { uint8_t before[8],value[64],after[8]; } output;
    for(unsigned i=0;i<sizeof output;++i) ((uint8_t*)&output)[i]=0xA5;
    const int32_t result=query(609,device,output.value);int intact=1;
    for(unsigned i=0;i<8;++i) if(output.before[i]!=0xA5 || output.after[i]!=0xA5) intact=0;
    printf("{\"probe\":\"ps3-native-storage-info-v1\",\"syscall\":609,\"device\":\"%016llx\","
           "\"result\":\"%08x\",\"canaries_intact\":%s,\"bytes\":\"",
           (unsigned long long)device,(unsigned)result,intact ? "true" : "false");
    for(unsigned i=0;i<64;++i) printf("%02x",(unsigned)output.value[i]);
    printf("\"}\n");return !intact ? 3 : result ? 2 : 0;
}
