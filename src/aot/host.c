// Windows x64 host for an offline translation. No guest address is built into this source.
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel.h"
#include "usb/ohci.h"
#include "apu/apu.h"
extern MCPXAPUState *g_apu_state;
#include "xbox_memory_layout.h"
#include "recomp_icall_feedback.h"
#include "layout.h"

typedef void (*function)(void);
extern function recomp_lookup(uint32_t);
extern function lookup_observed(uint32_t);
extern int recomp_dispatch_init(void);
extern RECOMP_TLS uint32_t g_esp;
extern void xbox_FramebufferWindowStart(void);
extern void recomp_env_init(void);

static LONG CALLBACK handle_mmio(EXCEPTION_POINTERS *ep) {
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && xbox_VehMmioFault(ep))
        return EXCEPTION_CONTINUE_EXECUTION;
    return EXCEPTION_CONTINUE_SEARCH;
}

// The SDK queries its extension table before reporting a missed call.
function recomp_lookup_manual(uint32_t va) {
    return lookup_observed(va);
}

// CLI/STI mask devices without changing the guest's IRQL. Multiple host
// threads may be in a masked region. Repeated CLI by one thread is idempotent.
volatile LONG xbox_native_masked_threads;
static RECOMP_TLS int masked;
extern RECOMP_TLS uint32_t g_eflags;

void recomp_unimpl(const char *name, uint32_t va) {
    if (!strcmp(name, "cli")) {
        if (!masked) InterlockedIncrement(&xbox_native_masked_threads);
        masked = 1;
        g_eflags &= ~0x200u;
        return;
    }
    if (!strcmp(name, "sti")) {
        g_eflags |= 0x200u;
        if (masked) InterlockedDecrement(&xbox_native_masked_threads);
        masked = 0;
        return;
    }
    fprintf(stderr, "unsupported %s at %08X\nsp=%08X\n", name, va, g_esp);
    if (g_esp >= XBOX_STACK_TOP - 0x10000 && g_esp <= XBOX_STACK_TOP - 64) {
        const uint32_t *stack = (const uint32_t *)(xbox_GetMemoryOffset() + g_esp);
        for (unsigned i = 0; i < 16; ++i) fprintf(stderr, "%08X ", stack[i]);
        fputc('\n', stderr);
    }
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

// Reset is synchronous for a guest read immediately following a store.
// A transfer must never expose the intermediate reset bit to the guest.
void native_ac97_write(unsigned int address, unsigned char value) {
    volatile uint8_t *reg = (volatile uint8_t *)(xbox_GetMemoryOffset() + address);
    if ((address - 0xFEC0010Bu) < 128 && (address & 15) == 11 && (value & 2)) {
        uint8_t enables = *reg & 0x1c;
        volatile uint8_t *channel = reg - 11;
        for (int i = 0; i < 11; i++) channel[i] = i == 6 ? 1 : 0;
        *reg = enables;
    } else {
        *reg = value;
    }
}

int main(void) {
    recomp_env_init();
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    const wchar_t *source = _wgetenv(L"XBOX_NATIVE_SOURCE");
    FILE *f = _wfopen(source ? source : L"source.xbe", L"rb");
    if (!f || fseek(f, 0, SEEK_END)) return 2;
    long size = ftell(f);
    if (size <= 0 || size > 64 * 1024 * 1024) return 3;
    rewind(f);
    unsigned char *data = malloc(size);
    if (!data || fread(data, 1, size, f) != (size_t)size) return 4;
    fclose(f);
    if (!AddVectoredExceptionHandler(0, handle_mmio)) return 5;
    // PE heap reservations are virtual. Mapping large reservations onto
    // mirrored physical RAM corrupts existing allocations at each wrap.
    // Keep the retail memory budget, with separate virtual address space.
    if (size < 0x138) return 3;
    uint32_t reserve;
    memcpy(&reserve, data + 0x134, sizeof(reserve));
    if (reserve >= XBOX_TOTAL_RAM) xbox_SetMapSize(512u * 1024 * 1024);
    if (!xbox_MemoryLayoutInit(data, size)) return 6;
    if (getenv("RECOMP_AC97_READY")) {
        g_apu_state = mcpx_apu_init_standalone((uint8_t *)xbox_GetMemoryBase());
        if (!g_apu_state) return 10;
    }
    xbox_kernel_init();
    xbox_path_init("media", "state");
    xbox_kernel_bridge_init();
    g_esp = XBOX_STACK_TOP;
    if (!recomp_dispatch_init()) return 7;
    function start = recomp_lookup(AOT_ENTRY);
    if (!start) return 8;
    if (xbox_Nv2aMirrorFence(DEVICE, SUBMITTED, FENCE_PTR) ||
        (SWAP_POSTED && xbox_Nv2aMirrorCounter(DEVICE, SWAP_POSTED, SWAP_DONE))) return 9;
    if (FRAME_COUNTER && xbox_Nv2aFrameCounter(DEVICE, FRAME_COUNTER)) return 11;
    xbox_OhciInit();
    xbox_FramebufferWindowStart();
    fprintf(stderr, "AOT entry %08X\n", AOT_ENTRY);
    xbox_WatchdogStart();
    start();
    if (g_apu_state) mcpx_apu_shutdown(g_apu_state);
    xbox_kernel_shutdown();
    xbox_MemoryLayoutShutdown();
    free(data);
    return 0;
}
