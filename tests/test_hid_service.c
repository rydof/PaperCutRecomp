#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/hle.h"
#include "runtime/ipc.h"

extern Service *hid_service_new(void);
extern int hid_inject_enabled(void);
extern uint64_t hid_inject_buttons(uint64_t now_ms);
extern int hid_inject_fullkey_state(uint64_t id, uint64_t sample, uint64_t now_ms, void *state);
extern uint32_t hid_inject_style_set(uint32_t id);
extern int hid_inject_npad_state(uint64_t id, uint64_t sample, uint64_t now_ms, void *state, unsigned size);

static KSharedMem shared_memory;
static uint32_t next_handle = 0x1234;

Service *service_new(const char *name, ServiceHandler handler, void *state) {
    Service *s = calloc(1, sizeof *s);
    assert(s);
    s->name = name;
    s->handler = handler;
    s->state = state;
    return s;
}

void ipc_return_object(IpcResp *resp, Service *s) {
    assert(resp->nobjects < 8);
    resp->objects[resp->nobjects++] = s;
}

KSharedMem *kernel_create_shared_memory(uint64_t size, void (*on_map)(KSharedMem *), uint32_t *handle) {
    memset(&shared_memory, 0, sizeof shared_memory);
    shared_memory.size = size;
    shared_memory.on_map = on_map;
    *handle = next_handle;
    return &shared_memory;
}

uint32_t kernel_new_handle(KObject *object) {
    assert(object);
    return next_handle++;
}

void rt_fatal_trace(void) { abort(); }
uint64_t plat_now_ns(void) { return 123456789ull; }
uint64_t loader_find_symbol_in(const char *module, const char *name) { (void)module; (void)name; return 0; }
uint64_t loader_find_symbol(const char *name) { (void)name; return 0; }
void guest_call(Cpu *c, uint64_t addr) { (void)c; (void)addr; }

int main(void) {
    Service *hid = hid_service_new();
    assert(hid && !strcmp(hid->name, "hid"));
    IpcReq req = {.cmd = 1};  // ActivateDebugPad
    IpcResp resp = {0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 100, .data_size = 16};  // SetSupportedNpadStyleSet
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 102, .data_size = 16};  // SetSupportedNpadIdType
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 103};  // ActivateNpad in this SDK
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    // SetNpadJoyHoldType (cmd 120) must succeed: nn::hid aborts if this setup call returns an error.
    uint8_t hold_args[16] = {0};
    req = (IpcReq){.cmd = 120, .data = hold_args, .data_size = sizeof hold_args};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 1);
    Service *applet_resource = resp.objects[0];
    assert(!strcmp(applet_resource->name, "IAppletResource"));

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    applet_resource->handler(applet_resource, &req, &resp);
    assert(resp.result == 0 && resp.ncopy == 1);
    assert(resp.copy_handles[0] == 0x1234);
    assert(shared_memory.size == 0x40000);

    // Env-gated input injection: player one reports a connected FullKey controller with A+START pulses so the
    // game can advance past its title screen when no host controller backend exists.
    unsigned char state[0x28];
    unsigned char untouched[0x28];
    memset(state, 0xa5, sizeof state);
    memcpy(untouched, state, sizeof untouched);
    assert(hid_inject_buttons(100) == 0x401);          // phase 0: A+Plus
    assert(hid_inject_buttons(500) == 0x8000);         // phase 2: Down
    assert(hid_inject_fullkey_state(1, 7, 100, state) == 0);
    assert(!memcmp(state, untouched, sizeof state));
    assert(hid_inject_fullkey_state(0, 8, 100, state) == 1);
    uint64_t sample = 0, buttons = 0, expected_sample = 8ull | (8ull << 32);
    uint32_t attributes = 0;
    memcpy(&sample, state + 0x00, sizeof sample);
    memcpy(&buttons, state + 0x08, sizeof buttons);
    memcpy(&attributes, state + 0x20, sizeof attributes);
    assert(sample == expected_sample);
    assert(buttons == 0x401);
    assert(attributes == 1);
    for (unsigned i = 0x10; i < 0x20; i++) assert(state[i] == 0);
    for (unsigned i = 0x24; i < 0x28; i++) assert(state[i] == 0);
    unsetenv("PAPERCUT_HID_INJECT");
    assert(!hid_inject_enabled());
    setenv("PAPERCUT_HID_INJECT", "1", 1);
    assert(hid_inject_enabled());
    setenv("PAPERCUT_HID_INJECT", "0", 1);
    assert(!hid_inject_enabled());

    // Hold mode is for bring-up when the game samples once, long after the periodic pulse has ended.
    unsetenv("PAPERCUT_HID_INJECT_HOLD");
    assert(hid_inject_buttons(500) == 0x8000);
    setenv("PAPERCUT_HID_INJECT_HOLD", "1", 1);
    assert(hid_inject_buttons(500) == 0x8401);  // A+Plus+Down
    unsetenv("PAPERCUT_HID_INJECT_HOLD");

    // The title/menu selector may poll any Npad style. Injection must cover the common styles, not only FullKey.
    // nn::hid NpadStyle bits: FullKey=1<<0, Handheld=1<<1, JoyDual=1<<2, JoyLeft=1<<3, JoyRight=1<<4.
    uint32_t styles = hid_inject_style_set(0);
    assert(styles & 0x01u);  // FullKey
    assert(styles & 0x02u);  // Handheld
    assert(styles & 0x04u);  // JoyDual
    assert(styles & 0x08u);  // JoyLeft
    assert(styles & 0x10u);  // JoyRight
    assert(hid_inject_style_set(1) == 0);
    assert(hid_inject_style_set(8) == 0);
    // Handheld NpadId (0x20) is used by games running in handheld mode.
    uint32_t handheld = hid_inject_style_set(32);
    assert(handheld & 0x01u);
    assert(handheld & 0x02u);

    unsigned char hs[0x28];
    memset(hs, 0xa5, sizeof hs);
    assert(hid_inject_npad_state(32, 11, 100, hs, 0x28) == 1);
    uint64_t expected_hs = 11ull | (11ull << 32);
    memcpy(&sample, hs + 0x00, sizeof sample);
    memcpy(&buttons, hs + 0x08, sizeof buttons);
    memcpy(&attributes, hs + 0x20, sizeof attributes);
    assert(sample == expected_hs);
    assert(buttons == 0x401);
    assert(attributes == 1);

    unsigned char joy[0x28];
    memset(joy, 0xa5, sizeof joy);
    assert(hid_inject_npad_state(0, 9, 100, joy, 0x28) == 1);
    uint64_t expected_joy = 9ull | (9ull << 32);
    memcpy(&sample, joy + 0x00, sizeof sample);
    memcpy(&buttons, joy + 0x08, sizeof buttons);
    memcpy(&attributes, joy + 0x20, sizeof attributes);
    assert(sample == expected_joy);
    assert(buttons == 0x401);
    assert(attributes == 1);
    for (unsigned i = 0x10; i < 0x20; i++) assert(joy[i] == 0);
    for (unsigned i = 0x24; i < 0x28; i++) assert(joy[i] == 0);
    memset(joy, 0xa5, sizeof joy);
    assert(hid_inject_npad_state(1, 9, 100, joy, 0x28) == 0);
    assert(joy[0] == 0xa5);

    puts("test_hid_service: OK");
    return 0;
}
