// The NVN bootstrap imports must resolve straight to the guest driver on the default bring-up path. Only the
// Vulkan UI may bind them to host implementations, even though the ported HLE entries are always compiled in.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "runtime/hle.h"
#include "runtime/platform.h"  // (setenv on Windows)
#include "runtime/kernel.h"
#include "runtime/rt.h"

// What the rest of dispatch.c calls: not reached here, but the Windows and macOS linkers want it defined.
void rt_fatal_trace(void) { abort(); }
void rt_thread_pause_point(void) {}
KThread *kernel_current_thread(void) { return NULL; }
bool kernel_guest_readable(uint64_t addr, uint64_t len) { (void)addr; (void)len; return false; }
const char *loader_symbol_at(uint64_t addr, uint64_t *offset) { (void)addr; (void)offset; return NULL; }

// Local entries stand in for runtime/nvn/nvn_boot.c so this test covers the lookup gate alone.
HLE_FUNC("nvnBootstrapLoader", test_bootstrap_loader) { (void)c; }
HLE_FUNC("nvnDeviceGetProcAddress", test_device_get_proc_address) { (void)c; }
HLE_FUNC("_ZN2nn3hid15GetNpadStyleSetERKj", test_hid_style_set) { (void)c; }
HLE_FUNC("_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj", test_hid_npad_state) { (void)c; }
HLE_FUNC("hle_binding_control", test_control) { (void)c; }

static void expect_impl(const char *name, int present) {
    HostFn fn = hle_lookup_impl(name);
    if (present) assert(fn != NULL);
    else assert(fn == NULL);
}

static void expect_nvn(int present) {
    expect_impl("nvnBootstrapLoader", present);
    expect_impl("nvnDeviceGetProcAddress", present);
    expect_impl("hle_binding_control", 1);  // the gate must not disable the whole HLE section
}

int main(void) {
    unsetenv("PAPERCUT_NVN_UI");
    expect_nvn(0);
    setenv("PAPERCUT_NVN_UI", "0", 1);
    expect_nvn(0);
    setenv("PAPERCUT_NVN_UI", "1", 1);
    expect_nvn(1);
    setenv("PAPERCUT_NVN_UI", "vulkan", 1);
    expect_nvn(1);

    unsetenv("PAPERCUT_HID_HLE");
    expect_impl("_ZN2nn3hid15GetNpadStyleSetERKj", 0);
    expect_impl("_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj", 0);
    setenv("PAPERCUT_HID_HLE", "0", 1);
    expect_impl("_ZN2nn3hid15GetNpadStyleSetERKj", 0);
    expect_impl("_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj", 0);
    setenv("PAPERCUT_HID_HLE", "1", 1);
    expect_impl("_ZN2nn3hid15GetNpadStyleSetERKj", 1);
    expect_impl("_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj", 1);

    puts("test_hle_binding: OK");
    return 0;
}
