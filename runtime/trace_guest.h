// Guest-fault helpers shared by dispatch.c and boot_stubs.c. Include only where Cpu is available.
#pragma once
#include <stdio.h>
#include <string.h>

#include "cpu.h"
#include "kernel.h"
#include "rt.h"
#include "trace.h"

// 16 bytes of guest instructions at the PC, or the symbol/offset when the PC is not mapped.
static inline void trace_guest_code_context(uint64_t pc, char *out, size_t n) {
    out[0] = 0;
#if !PAPERCUT_TRACE
    (void)pc; (void)n;
#else
    if (!n) return;
    if (pc >= GUEST_LO && pc + 16 <= GUEST_HI) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)pc;
        size_t used = 0;
        for (int i = 0; i < 16 && used + 4 < n; i++)
            used += (size_t)snprintf(out + used, n - used, i ? " %02x" : "%02x", p[i]);
    } else {
        uint64_t off = 0;
        const char *sym = loader_symbol_at(pc, &off);
        snprintf(out, n, "%s+0x%llx", sym ? sym : "?", (unsigned long long)off);
    }
#endif
}

static inline void trace_guest_fault(Cpu *c, const char *type, uint64_t addr) {
#if !PAPERCUT_TRACE
    (void)c; (void)type; (void)addr;
#else
    if (!c || !trace_enabled()) return;
    KThread *t = kernel_current_thread();
    trace_set_context(t ? t->id : 0, c->pc, NULL);
    uint64_t regs[32];
    for (int i = 0; i < 31; i++) regs[i] = c->x[i];
    regs[31] = c->sp;
    char code[96];
    trace_guest_code_context(c->pc, code, sizeof code);
    trace_fault(type, addr, regs, 32, code);
#endif
}
