/* BSD-3-Clause. Read-only hardware probe, no firmware-derived code.
 * Requires a process permitted to use syscall 873; it grants no permissions.
 * Record firmware/hash, hardware model, process authority and boot conditions
 * with the output. A denied call does not establish the repository value. */
#include <stdint.h>
extern int printf(const char*, ...);

static int32_t query(uint8_t* output) {
    register uint64_t r3 __asm__("r3")=(uintptr_t)output;
    register uint64_t r11 __asm__("r11")=873;
    __asm__ volatile("sc" : "+r"(r3), "+r"(r11) : :
        "r0", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r12",
        "cr0", "cr1", "cr5", "cr6", "cr7", "ctr", "lr", "xer", "memory");
    return (int32_t)r3;
}

int main(void) {
    struct { uint8_t before[8], value, after[8]; } output;
    for(unsigned i=0;i<sizeof output;++i) ((uint8_t*)&output)[i]=0xA5;
    const int32_t result=query(&output.value);
    int intact=1;
    for(unsigned i=0;i<8;++i)
        if(output.before[i]!=0xA5 || output.after[i]!=0xA5) intact=0;
    printf("{\"probe\":\"ps3-native-product-mode-v1\",\"syscall\":873,"
           "\"result\":\"%08x\",\"value\":\"%02x\",\"canaries_intact\":%s}\n",
           (unsigned)result,(unsigned)output.value,intact ? "true" : "false");
    return !intact ? 3 : result ? 2 : 0;
}
