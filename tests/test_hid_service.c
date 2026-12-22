#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/hle.h"
#include "runtime/ipc.h"
#include "runtime/services/hid.h"

extern Service *hid_service_new(void);
extern int hid_inject_enabled(void);
extern uint64_t hid_inject_buttons(uint64_t now_ms);
extern int hid_inject_fullkey_state(uint64_t id, uint64_t sample, uint64_t now_ms, void *state);
extern uint32_t hid_inject_style_set(uint32_t id);
extern int hid_inject_npad_state(uint64_t id, uint64_t sample, uint64_t now_ms, void *state, unsigned size);
extern void hid_shmem_on_map(KSharedMem *s);

static KSharedMem shared_memory;
static uint32_t next_handle = 0x1234;

int plat_protect(uint64_t addr, uint64_t size, int prot) {
    (void)addr;
    (void)size;
    (void)prot;
    return 0;
}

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

void kernel_signal(KObject *o) {
    if (o) o->signaled = true;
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

    uint32_t styles_in = 0x1fu;
    req = (IpcReq){.cmd = 100, .data = (const uint8_t *)&styles_in, .data_size = sizeof styles_in};  // SetSupportedNpadStyleSet
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 101};  // GetSupportedNpadStyleSet
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0 && resp.data_size == 4);
    uint32_t styles_out = 0;
    memcpy(&styles_out, resp.data, sizeof styles_out);
    assert(styles_out == 0x1fu);

    req = (IpcReq){.cmd = 102, .data_size = 16};  // SetSupportedNpadIdType
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 103};  // ActivateNpad in this SDK
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    // SetNpadJoyHoldType (cmd 120) takes (u64 aruid, s64 hold_type); GetNpadJoyHoldType (cmd 121) must
    // return hold_type (0 or 1), NOT the ARUID at offset 0.
    uint64_t hold_args[2] = {0x1234ull, 1ull};
    req = (IpcReq){.cmd = 120, .data = (const uint8_t *)hold_args, .data_size = sizeof hold_args};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.nobjects == 0);

    req = (IpcReq){.cmd = 121};  // GetNpadJoyHoldType
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0 && resp.data_size == 8);
    uint64_t hold_out = 0;
    memcpy(&hold_out, resp.data, sizeof hold_out);
    assert(hold_out == 1ull);

    hold_args[1] = 0ull;
    req = (IpcReq){.cmd = 120, .data = (const uint8_t *)hold_args, .data_size = sizeof hold_args};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    assert(resp.result == 0);

    req = (IpcReq){.cmd = 121};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    memcpy(&hold_out, resp.data, sizeof hold_out);
    assert(hold_out == 0ull);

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

    // Shared-memory Npad: the guest reads nn::hid state from the mapped IAppletResource shared memory.
    // Layout (Switchbrew HID Shared Memory): Npad section at 0x9A00, 10 entries * 0x5000.
    // NpadInternalState: StyleSet@+0x00, FullKeyLifo@+0x28, HandheldLifo@+0x378, JoyDualLifo@+0x6C8,
    // JoyLeftLifo@+0xA18, JoyRightLifo@+0xD68. Each LIFO: vptr(8)+BufferCount(8)+Tail(8)+Count(8)+17*0x30.
    // Entry: SamplingNumber(8)+State{Sampling(8)+Buttons(8)+StickL(8)+StickR(8)+Attributes(4)+Reserved(4)}.
    {
        unsigned char *shmem = calloc(1, 0x40000);
        assert(shmem);
        shared_memory.guest_addr = (uint64_t)(uintptr_t)shmem;
        shared_memory.size = 0x40000;
        assert(shared_memory.on_map == hid_shmem_on_map);
        hid_shmem_on_map(&shared_memory);

        for (unsigned id = 0; id < 10; id++) {
            uint32_t style = 0;
            unsigned npad = 0x9A00u + id * 0x5000u;
            memcpy(&style, shmem + npad, 4);
            if (id == 0) {
                assert(style == 0x04u); // JoyDual
                uint32_t batt = 0;
                memcpy(&batt, shmem + npad + 0x420cu, 4);
                assert(batt == 4u);
            } else if (id == 8) {
                assert(style == 0x02u); // Handheld
            } else {
                assert(style == 0);
            }

            if (id != 0) continue; // detailed LIFO checks on player 1
            static const unsigned lifo_off[] = { 0x28u, 0x378u, 0x6C8u, 0xA18u, 0xD68u };
            for (unsigned li = 0; li < 5; li++) {
                unsigned base = npad + lifo_off[li];
                uint64_t bufcount = 0, tail = 0, count = 0;
                memcpy(&bufcount, shmem + base + 0x08, 8);
                memcpy(&tail, shmem + base + 0x10, 8);
                memcpy(&count, shmem + base + 0x18, 8);
                assert(bufcount == 17);
                assert(count >= 1 && count <= 17);
                assert(tail < 17);
                uint64_t prev = 0;
                for (uint64_t i = 0; i < count; i++) {
                    uint64_t idx = (tail + 17 - (count - 1 - i)) % 17;
                    unsigned eoff = base + 0x20 + (unsigned)idx * 0x30u;
                    uint64_t s0 = 0, s1 = 0;
                    uint32_t attr = 0;
                    memcpy(&s0, shmem + eoff + 0x00, 8);
                    memcpy(&s1, shmem + eoff + 0x08, 8);
                    memcpy(&attr, shmem + eoff + 0x28, 4);
                    assert(s0 == s1);           // no half-written entry
                    assert(s0 > prev);          // strictly increasing
                    assert(attr & 1u);          // connected
                    prev = s0;
                }
            }
        }
        free(shmem);
    }

    {
        Service *hid = hid_service_new();
        assert(hid != NULL);
        const uint32_t cmds[] = { 121, 124, 200, 201, 204, 205 };
        for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
            IpcReq req = { .cmd = cmds[i] };
            IpcResp resp = { 0 };
            hid->handler(hid, &req, &resp);
            assert(resp.result == 0);
        }
        IpcReq req203 = { .cmd = 203 };
        IpcResp resp203 = { 0 };
        hid->handler(hid, &req203, &resp203);
        assert(resp203.result == 0);
        assert(resp203.nobjects == 1 && resp203.objects[0] != NULL);
        Service *vib = resp203.objects[0];
        IpcReq req_act = { .cmd = 0 };
        IpcResp resp_act = { 0 };
        vib->handler(vib, &req_act, &resp_act);
        assert(resp_act.result == 0);
    }

    {
        setenv("PAPERCUT_HID_BUTTONS", "0x4c1", 1);
        setenv("PAPERCUT_HID_PULSE_MS", "250", 1);
        assert(hid_inject_buttons(0) == 0ull);
        assert(hid_inject_buttons(250) == 0x4c1ull);
        assert(hid_inject_buttons(500) == 0ull);
        unsetenv("PAPERCUT_HID_PULSE_MS");
        unsetenv("PAPERCUT_HID_BUTTONS");
    }

    // Scripted input sequence: BUTTON:START_FRAME:HOLD_FRAMES
    {
        uint64_t btns = 0;
        int32_t lx = 0, ly = 0, rx = 0, ry = 0;
        assert(hid_script_eval(NULL, 100, &btns, &lx, &ly, &rx, &ry) == 0);
        assert(hid_script_eval("", 100, &btns, &lx, &ly, &rx, &ry) == 0);

        const char *spec = "A:100:15,DOWN:110:10;L+R:140:5,0x401:200:2,LX=24000:300:10,LY=-24000:300:10";
        assert(hid_script_eval(spec, 99, &btns, &lx, &ly, &rx, &ry) == 1);
        assert(btns == 0 && lx == 0 && ly == 0);
        assert(hid_script_eval(spec, 100, &btns, &lx, &ly, &rx, &ry) == 1);
        assert(btns == HID_BTN_A);
        assert(hid_script_eval(spec, 112, &btns, &lx, &ly, &rx, &ry) == 1);
        assert(btns == (HID_BTN_A | HID_BTN_DOWN));
        assert(hid_script_eval(spec, 115, &btns, &lx, &ly, &rx, &ry) == 1);
        assert(btns == HID_BTN_DOWN);
        assert(hid_script_eval(spec, 120, &btns, &lx, &ly, &rx, &ry) == 1);
        assert(btns == 0);
        assert(hid_script_eval(spec, 142, &btns, &lx, &ly, &rx, &ry) == 1);
        assert(btns == (HID_BTN_L | HID_BTN_R));
        assert(hid_script_eval(spec, 201, &btns, &lx, &ly, &rx, &ry) == 1);
        assert(btns == 0x401ull);
        assert(hid_script_eval(spec, 305, &btns, &lx, &ly, &rx, &ry) == 1);
        assert(lx == 24000 && ly == -24000 && rx == 0 && ry == 0);
    }

    // Host input + PAPERCUT_HID_SCRIPT + explicit frame tracking in shared memory
    {
        unsigned char *shmem = calloc(1, 0x40000);
        assert(shmem);
        shared_memory.guest_addr = (uint64_t)(uintptr_t)shmem;
        shared_memory.size = 0x40000;
        hid_shmem_on_map(&shared_memory);

        hid_host_set_state(0, HID_BTN_B, 1000, -2000, 0, 0);
        input_frame(50);
        unsigned npad0 = 0x9A00u;
        unsigned lifo0 = npad0 + 0x28u;
        uint64_t tail = 0;
        memcpy(&tail, shmem + lifo0 + 0x10, 8);
        unsigned eoff = lifo0 + 0x20 + (unsigned)tail * 0x30u;
        uint64_t btns = 0;
        int32_t lx = 0, ly = 0;
        memcpy(&btns, shmem + eoff + 0x10, 8);
        memcpy(&lx, shmem + eoff + 0x18, 4);
        memcpy(&ly, shmem + eoff + 0x1c, 4);
        assert(btns == HID_BTN_B);
        assert(lx == 1000 && ly == -2000);

        hid_host_set_state(0, 0, 0, 0, 0, 0);
        setenv("PAPERCUT_HID_SCRIPT", "A:60:5", 1);
        input_frame(60);
        memcpy(&tail, shmem + lifo0 + 0x10, 8);
        eoff = lifo0 + 0x20 + (unsigned)tail * 0x30u;
        memcpy(&btns, shmem + eoff + 0x10, 8);
        assert(btns == HID_BTN_A);
        // Explicit frame tracking: input_frame(0) must not advance past frame 60
        input_frame(0);
        memcpy(&tail, shmem + lifo0 + 0x10, 8);
        eoff = lifo0 + 0x20 + (unsigned)tail * 0x30u;
        memcpy(&btns, shmem + eoff + 0x10, 8);
        assert(btns == HID_BTN_A);

        // Virtual stick-direction bits: LY=-32767 sets StickLDown (bit 19)
        setenv("PAPERCUT_HID_SCRIPT", "LY=-32767:70:5", 1);
        input_frame(70);
        memcpy(&tail, shmem + lifo0 + 0x10, 8);
        eoff = lifo0 + 0x20 + (unsigned)tail * 0x30u;
        memcpy(&btns, shmem + eoff + 0x10, 8);
        assert((btns & (1ull << 19)) != 0);
        unsetenv("PAPERCUT_HID_SCRIPT");
        free(shmem);
    }

    puts("test_hid_service: OK");
    return 0;
}
