/* BSD-3-Clause. Read-only syscall 609 probe; no firmware-derived code.
 * Requires a permitted process. Record firmware/model/authority/boot conditions.
 * Optional argument: hexadecimal device ID. No geometry is inferred here. */
#include <stdint.h>
extern int printf(const char*, ...);

static int32_t query(uint64_t device,uint8_t* output) {
    register uint64_t r3 __asm__("r3")=device;
    register uint64_t r4 __asm__("r4")=(uintptr_t)output;
    register uint64_t r11 __asm__("r11")=609;
    __asm__ volatile("sc" : "+r"(r3), "+r"(r4), "+r"(r11) : :
        "r0", "r5", "r6", "r7", "r8", "r9", "r10", "r12",
        "cr0", "cr1", "cr5", "cr6", "cr7", "ctr", "lr", "xer", "memory");
    return (int32_t)r3;
}

int main(int argc,char** argv) {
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
    const int32_t result=query(device,output.value);int intact=1;
    for(unsigned i=0;i<8;++i) if(output.before[i]!=0xA5 || output.after[i]!=0xA5) intact=0;
    printf("{\"probe\":\"ps3-native-storage-info-v1\",\"syscall\":609,\"device\":\"%016llx\","
           "\"result\":\"%08x\",\"canaries_intact\":%s,\"bytes\":\"",
           (unsigned long long)device,(unsigned)result,intact ? "true" : "false");
    for(unsigned i=0;i<64;++i) printf("%02x",(unsigned)output.value[i]);
    printf("\"}\n");return !intact ? 3 : result ? 2 : 0;
}
