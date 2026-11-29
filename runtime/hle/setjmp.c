// Host setjmp slots for the guest's setjmp/longjmp imports.
#include <setjmp.h>
#include <string.h>
#include "cpu.h"
#include "hle.h"

#define MAX_SLOTS 256
static jmp_buf slots[MAX_SLOTS];
static uint64_t keys[MAX_SLOTS];

jmp_buf *rt_setjmp_slot(Cpu *c, uint64_t gbuf) {
    (void)c;
    for (int i = 0; i < MAX_SLOTS; i++) if (keys[i] == gbuf && gbuf) return &slots[i];
    for (int i = 0; i < MAX_SLOTS; i++) if (!keys[i]) { keys[i] = gbuf ? gbuf : 1; return &slots[i]; }
    FATAL("setjmp slots exhausted\n");
}
