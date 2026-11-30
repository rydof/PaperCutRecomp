// NVN entry points: every NVN function is looked up by name and bound to a host stub.
#include <stdlib.h>
#include <string.h>

#include "../hle.h"

// (debug) SAVAGEWIND_NVN_REAL=1: also asks the game's own NVN driver (the sdk's nvnBootstrapLoader, recompiled
// like the rest) where each function lives and logs it. The real implementations, read in Ghidra, show the NVN
// version's struct sizes (what SetDefaults clears, what Initialize reads), which the HLE layouts must fit in.
static void log_real_proc(Cpu *c, const char *name) {
    static int on = -1;
    static uint64_t real_gpa;
    if (on < 0) on = getenv("SAVAGEWIND_NVN_REAL") != NULL;
    if (!on || !name) return;
    Cpu saved = *c;
    if (!real_gpa) {
        uint64_t boot = loader_find_symbol_in("sdk", "nvnBootstrapLoader");
        if (!boot) { on = 0; LOG("[nvn-real] sdk exports no nvnBootstrapLoader\n"); return; }
        c->x[0] = (uint64_t)(uintptr_t)"nvnDeviceGetProcAddress";
        guest_call(c, boot);
        real_gpa = c->x[0];
        LOG("[nvn-real] bootstrap %llx -> nvnDeviceGetProcAddress %llx\n", (unsigned long long)boot,
            (unsigned long long)real_gpa);
        *c = saved;
        if (!real_gpa) { on = 0; return; }
    }
    c->x[0] = 0;  // (no device: the lookup the game itself does first, FUN_710000eb00(0, ...))
    c->x[1] = (uint64_t)(uintptr_t)name;
    guest_call(c, real_gpa);
    LOG("[nvn-real] %s %llx\n", name, (unsigned long long)c->x[0]);
    *c = saved;
}

static uint64_t nvn_proc(const char *name) {
    if (!name || !*name) return 0;
    static int log = -1;  // SAVAGEWIND_NVN_LOG: every function the game looks up
    if (log < 0) log = getenv("SAVAGEWIND_NVN_LOG") != NULL;
    HostFn fn = hle_lookup_impl(name);
    uint64_t addr = hle_register(name, fn);
    if (log) LOG("[nvn] proc %s%s -> %llx (slot %llu)\n", name, fn ? "" : " (not implemented)",
                 (unsigned long long)addr, (unsigned long long)((addr - HLE_BASE) / 16));
    return addr;
}

// Without PAPERCUT_NVN_UI the ported backend is compiled in but must not replace the guest's own NVN driver: the
// existing binder/nvdrv path depends on those real guest calls generating GPFIFO command streams.
static uint64_t real_bootstrap(void) {
    static uint64_t addr;
    if (!addr) {
        addr = loader_find_symbol_in("sdk", "nvnBootstrapLoader");
        if (!addr) addr = loader_find_symbol("nvnBootstrapLoader");
    }
    return addr;
}

HLE_FUNC("nvnBootstrapLoader", nvn_bootstrap_loader) {
    if (!ui_backend_use_vulkan()) {
        uint64_t addr = real_bootstrap();
        if (addr) guest_call(c, addr);
        else c->x[0] = 0;
        return;
    }
    const char *name = (const char *)(uintptr_t)c->x[0];
    c->x[0] = nvn_proc(name);
}

// void* nvnDeviceGetProcAddress(const NVNdevice*, const char*)
HLE_FUNC("nvnDeviceGetProcAddress", nvn_device_get_proc_address) {
    if (!ui_backend_use_vulkan()) {
        uint64_t boot = real_bootstrap();
        if (!boot) { c->x[0] = 0; return; }
        uint64_t saved_name = c->x[1];
        c->x[0] = (uint64_t)(uintptr_t)"nvnDeviceGetProcAddress";
        guest_call(c, boot);
        uint64_t real_gpa = c->x[0];
        if (!real_gpa) { c->x[1] = saved_name; return; }
        c->x[1] = saved_name;
        guest_call(c, real_gpa);
        return;
    }
    const char *name = (const char *)(uintptr_t)c->x[1];
    log_real_proc(c, name);
    c->x[0] = nvn_proc(name);
}
