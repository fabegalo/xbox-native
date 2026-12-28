// Windows x64 host for an offline translation. No guest address is built into this source.
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "kernel.h"
#include "usb/ohci.h"
#include "xbox_memory_layout.h"
#include "recomp_icall_feedback.h"
#include "layout.h"

typedef void (*function)(void);
extern function recomp_lookup(uint32_t);
extern function lookup_observed(uint32_t);
extern int recomp_dispatch_init(void);
extern RECOMP_TLS uint32_t g_esp;
extern void xbox_FramebufferWindowStart(void);

static LONG CALLBACK handle_mmio(EXCEPTION_POINTERS *ep) {
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && xbox_VehMmioFault(ep))
        return EXCEPTION_CONTINUE_EXECUTION;
    return EXCEPTION_CONTINUE_SEARCH;
}

// The SDK queries its extension table before reporting a missed call.
function recomp_lookup_manual(uint32_t va) {
    return lookup_observed(va);
}

void recomp_unimpl(const char *name, uint32_t va) {
    fprintf(stderr, "unsupported %s at %08X\n", name, va);
    fflush(stderr);
    ExitProcess(32);
}

void recomp_icall_fail_log(uint32_t va) {
    fprintf(stderr, "missing indirect branch %08X\n", va);
    fflush(stderr);
    ExitProcess(33);
}

void recomp_icall_not_code_log(uint32_t va) {
    recomp_unimpl("non-code branch", va);
}

int main(void) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    FILE *f = fopen("source.xbe", "rb");
    if (!f || fseek(f, 0, SEEK_END)) return 2;
    long size = ftell(f);
    if (size <= 0 || size > 64 * 1024 * 1024) return 3;
    rewind(f);
    unsigned char *data = malloc(size);
    if (!data || fread(data, 1, size, f) != (size_t)size) return 4;
    fclose(f);
    if (!AddVectoredExceptionHandler(0, handle_mmio)) return 5;
    if (!xbox_MemoryLayoutInit(data, size)) return 6;
    xbox_kernel_init();
    xbox_path_init("media", "state");
    xbox_kernel_bridge_init();
    g_esp = XBOX_STACK_TOP;
    if (!recomp_dispatch_init()) return 7;
    function start = recomp_lookup(AOT_ENTRY);
    if (!start) return 8;
    if (xbox_Nv2aMirrorFence(DEVICE, SUBMITTED, FENCE_PTR) ||
        xbox_Nv2aMirrorCounter(DEVICE, SWAP_POSTED, SWAP_DONE)) return 9;
    xbox_OhciInit();
    xbox_FramebufferWindowStart();
    fprintf(stderr, "AOT entry %08X\n", AOT_ENTRY);
    start();
    xbox_kernel_shutdown();
    xbox_MemoryLayoutShutdown();
    free(data);
    return 0;
}
