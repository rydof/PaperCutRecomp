// Host setjmp slots for the guest's setjmp/longjmp imports.
#include <setjmp.h>
#include <string.h>
#include "cpu.h"
#include "hle.h"

#define MAX_SLOTS 256
static jmp_buf slots[MAX_SLOTS];
static uint64_t keys[MAX_SLOTS];
static uint64_t ages[MAX_SLOTS];
static uint64_t clock_tick;

jmp_buf *rt_setjmp_slot(Cpu *c, uint64_t gbuf) {
    (void)c;
    uint64_t key = gbuf ? gbuf : 1;
    int slot = -1;
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (keys[i] == key) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (!keys[i]) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < MAX_SLOTS; i++)
            if (ages[i] < ages[slot]) slot = i;
    }
    keys[slot] = key;
    ages[slot] = ++clock_tick;
    return &slots[slot];
}
