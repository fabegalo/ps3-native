#include "spu_context.h"
#include "spu_helpers.h"
#include "spu_interp.h"
#include "spu_overlay_residency.h"
#include "external_calls/meta.h"
#include <stdio.h>
#include <setjmp.h>
#include <string.h>

uint8_t* vm_base;
extern int spu_run_with_halt(void (*)(spu_context*),spu_context*);
static spu_context context;
int main(int argc,char** argv) {
    if(argc!=2)return 1;
#if defined(_M_ARM64) || defined(_M_ARM64EC)
    // The SPU halt and IRQ paths share this hook. Detect a clobbered jump
    // buffer even when the particular CRT happens to survive the return.
    extern void spu_jmp_no_unwind(void*);
    jmp_buf probe;
    unsigned char original[sizeof(probe)];
    memset(probe,0xA5,sizeof(probe));
    memcpy(original,probe,sizeof(probe));
    spu_jmp_no_unwind(probe);
    if(memcmp(original,probe,sizeof(probe))) {
        fputs("SPU modified the ARM64 jump buffer\n",stderr);
        return 6;
    }
#endif
    spu_context_init(&context,1);
    context.image_id=OWN_EXTERNAL_CALLER_ID;
    memcpy(context.ls+0x1000,own_external_caller,sizeof own_external_caller);
    if(strcmp(argv[1],"missing"))memcpy(context.ls+0x2000,own_external_provider,sizeof own_external_provider);
    if(!strcmp(argv[1],"other") || !strcmp(argv[1],"wrong_oracle"))memcpy(context.ls+0x2000,own_external_other,sizeof own_external_other);
    if(!strcmp(argv[1],"corrupt"))context.ls[0x200F]^=1;
    context.gpr[1]=spu_make_preferred_u32(0x3F000);
    if(!spu_overlay_bind_initial_image(&context))return 2;
    void (*entry)(spu_context*)=spu_lifted_lookup(&context,0x1000);
    if(!entry)return 3;
    spu_run_with_halt(entry,&context);
    if(strcmp(argv[1],"normal") && strcmp(argv[1],"other") && strcmp(argv[1],"wrong_oracle"))return 4;
    const unsigned expected=!strcmp(argv[1],"other")?10:9;
    if(context.gpr[3]._u32[0]!=expected || context.gpr[4]._u32[0]!=17 || context.host_depth ||
       context.image_id!=OWN_EXTERNAL_CALLER_ID || context.status!=SPU_STATUS_STOPPED_BY_STOP) {
        fprintf(stderr,"SPU external result differs from oracle: expected=%u actual=%u\n",expected,context.gpr[3]._u32[0]);return 5;
    }
    puts("SPU direct calls: verified provider, nested return to common code and restored caller image/stack depth");
    return 0;
}
