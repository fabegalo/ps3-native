// Compiled for the baseline instruction set and run before any other
// initializer: a module built for x86-64-v3 must not start on an older host.
#include <stdio.h>
#include <stdlib.h>
#include "native_isa.h"
static void require_host_isa(void) {
    if (ps3_native_host_has_x64_v3()) return;
    fprintf(stderr, "[native-blocked] this module was compiled for x86-64-v3 (AVX2, FMA, BMI); prepare it again on this computer\n");
    fflush(stderr); _Exit(86);
}
#ifdef _MSC_VER
#pragma section(".CRT$XCB", read)
__declspec(allocate(".CRT$XCB")) void (*const ps3_native_isa_check)(void) = require_host_isa;
#pragma comment(linker, "/include:ps3_native_isa_check")
#else
__attribute__((constructor(101))) static void ps3_native_isa_check(void) { require_host_isa(); }
#endif
