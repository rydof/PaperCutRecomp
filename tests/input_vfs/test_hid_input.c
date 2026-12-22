#include "tests/harness/pc_test.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "runtime/compat/settings.h"
#include "runtime/hle.h"
#include "runtime/ipc.h"
#include "runtime/rt.h"
#include "runtime/services/hid.h"

extern Service *hid_service_new(void);
extern int hid_inject_enabled(void);
extern uint64_t hid_inject_buttons(uint64_t now_ms);
extern uint32_t hid_inject_style_set(uint32_t id);
extern int hid_inject_npad_state(uint64_t id, uint64_t sample, uint64_t now_ms, void *state, unsigned size);
extern int hid_inject_fullkey_state(uint64_t id, uint64_t sample, uint64_t now_ms, void *state);
extern void hid_shmem_on_map(KSharedMem *s);
extern void input_handle_event(const SDL_Event *e);

extern const HleImplEntry __start_hle_impls[];
extern const HleImplEntry __stop_hle_impls[];

#define HID_INVALID_CMD MAKE_RESULT(2, 6001)
#define HID_SHMEM_SIZE  0x40000u
#define HID_NPAD_BASE   0x9a00u
#define HID_NPAD_STRIDE 0x5000u
#define HID_LIFO_FULLKEY  0x28u
#define HID_LIFO_HANDHELD 0x378u
#define HID_LIFO_JOYDUAL  0x6C8u
#define HID_LIFO_JOYLEFT  0xA18u
#define HID_LIFO_JOYRIGHT 0xD68u

/* ---- Minimal runtime stubs for hid.c ---- */
static KSharedMem g_stub_shmem;
static uint32_t g_next_handle = 0x2000;
static uint64_t g_stub_now_ns = 123456789ull;
static uint64_t g_fake_sym_addr = 0;
static char g_last_sym_looked_up[128];
static uint64_t g_guest_call_count = 0;
static uint64_t g_last_guest_addr = 0;

int plat_protect(uint64_t addr, uint64_t size, int prot) {
    (void)addr;
    (void)size;
    (void)prot;
    return 0;
}

uint64_t plat_now_ns(void) {
    return g_stub_now_ns;
}

Service *service_new(const char *name, ServiceHandler handler, void *state) {
    Service *s = calloc(1, sizeof *s);
    if (!s) abort();
    s->name = strdup(name ? name : "");
    s->handler = handler;
    s->state = state;
    return s;
}

void ipc_return_object(IpcResp *resp, Service *s) {
    if (resp->nobjects >= 8) abort();
    resp->objects[resp->nobjects++] = s;
}

KSharedMem *kernel_create_shared_memory(uint64_t size, void (*on_map)(KSharedMem *), uint32_t *handle) {
    memset(&g_stub_shmem, 0, sizeof g_stub_shmem);
    g_stub_shmem.obj.type = KOBJ_SHMEM;
    g_stub_shmem.size = size;
    g_stub_shmem.on_map = on_map;
    if (handle) *handle = g_next_handle++;
    return &g_stub_shmem;
}

uint32_t kernel_new_handle(KObject *object) {
    (void)object;
    return g_next_handle++;
}

void kernel_signal(KObject *o) {
    if (o) o->signaled = true;
}

void rt_fatal_trace(void) {
    abort();
}

uint64_t loader_find_symbol_in(const char *module, const char *name) {
    (void)module;
    if (name) snprintf(g_last_sym_looked_up, sizeof g_last_sym_looked_up, "%s", name);
    return g_fake_sym_addr;
}

uint64_t loader_find_symbol(const char *name) {
    if (name) snprintf(g_last_sym_looked_up, sizeof g_last_sym_looked_up, "%s", name);
    return g_fake_sym_addr;
}

void guest_call(Cpu *c, uint64_t addr) {
    g_guest_call_count++;
    g_last_guest_addr = addr;
    if (c) c->x[0] = 0xCAFEu;
}

static HostFn find_hle(const char *sym) {
    const HleImplEntry *start = __start_hle_impls;
    const HleImplEntry *stop = __stop_hle_impls;
    __asm__("" : "+r"(start), "+r"(stop));
    for (const HleImplEntry *e = start; e < stop; e++) {
        if (e->name && strcmp(e->name, sym) == 0) return e->fn;
    }
    return NULL;
}

static void read_lifo_tail(const uint8_t *shmem, unsigned id, unsigned lifo_off,
                           uint64_t *s0_out, uint64_t *s1_out,
                           uint64_t *btns_out, int32_t *lx_out, int32_t *ly_out,
                           int32_t *rx_out, int32_t *ry_out, uint32_t *attr_out,
                           uint64_t *tail_out, uint64_t *count_out) {
    unsigned base = HID_NPAD_BASE + id * HID_NPAD_STRIDE + lifo_off;
    uint64_t tail = 0, count = 0;
    memcpy(&tail, shmem + base + 0x10, 8);
    memcpy(&count, shmem + base + 0x18, 8);
    unsigned eoff = base + 0x20u + (unsigned)tail * 0x30u;
    uint64_t s0 = 0, s1 = 0, btns = 0;
    uint32_t lx = 0, ly = 0, rx = 0, ry = 0, attr = 0;
    memcpy(&s0, shmem + eoff + 0x00, 8);
    memcpy(&s1, shmem + eoff + 0x08, 8);
    memcpy(&btns, shmem + eoff + 0x10, 8);
    memcpy(&lx, shmem + eoff + 0x18, 4);
    memcpy(&ly, shmem + eoff + 0x1c, 4);
    memcpy(&rx, shmem + eoff + 0x20, 4);
    memcpy(&ry, shmem + eoff + 0x24, 4);
    memcpy(&attr, shmem + eoff + 0x28, 4);
    if (s0_out) *s0_out = s0;
    if (s1_out) *s1_out = s1;
    if (btns_out) *btns_out = btns;
    if (lx_out) *lx_out = (int32_t)lx;
    if (ly_out) *ly_out = (int32_t)ly;
    if (rx_out) *rx_out = (int32_t)rx;
    if (ry_out) *ry_out = (int32_t)ry;
    if (attr_out) *attr_out = attr;
    if (tail_out) *tail_out = tail;
    if (count_out) *count_out = count;
}

static uint8_t *alloc_and_map_shmem(void) {
    uint8_t *mem = calloc(1, HID_SHMEM_SIZE);
    PC_ASSERT(mem != NULL, "calloc shmem");
    memset(&g_stub_shmem, 0, sizeof g_stub_shmem);
    g_stub_shmem.size = HID_SHMEM_SIZE;
    g_stub_shmem.guest_addr = (uint64_t)(uintptr_t)mem;
    g_stub_shmem.on_map = hid_shmem_on_map;
    hid_shmem_on_map(&g_stub_shmem);
    return mem;
}

static void send_key_event(SDL_Scancode sc, bool down, bool repeat) {
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = sc;
    ev.key.repeat = repeat;
    input_handle_event(&ev);
}

static void send_gamepad_btn(SDL_JoystickID jid, Uint8 btn, bool down) {
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    ev.gbutton.which = jid;
    ev.gbutton.button = btn;
    ev.gbutton.down = down;
    input_handle_event(&ev);
}

static void send_gamepad_axis(SDL_JoystickID jid, Uint8 axis, Sint16 val) {
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    ev.gaxis.which = jid;
    ev.gaxis.axis = axis;
    ev.gaxis.value = val;
    input_handle_event(&ev);
}

static SDL_JoystickID attach_virtual_pad(uint16_t vendor, uint16_t product, const char *name) {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = 6;
    desc.nbuttons = 16;
    desc.vendor_id = vendor;
    desc.product_id = product;
    desc.name = name;
    SDL_JoystickID jid = SDL_AttachVirtualJoystick(&desc);
    PC_ASSERT(jid != 0, "SDL_AttachVirtualJoystick failed");

    SDL_Event add_ev;
    memset(&add_ev, 0, sizeof add_ev);
    add_ev.type = SDL_EVENT_GAMEPAD_ADDED;
    add_ev.gdevice.which = jid;
    input_handle_event(&add_ev);
    return jid;
}

/* ============================================================================
 * 1. hid.c IPC setup & vibration & error handling
 * ============================================================================ */

PC_TEST_FORK(input_vfs, hid_ipc_full_setup_and_vibration) {
    Service *hid = hid_service_new();
    PC_ASSERT(hid != NULL, "hid_service_new returned NULL");
    PC_EQ_STR(hid->name, "hid", "service name");

    IpcReq req = {.cmd = 1};  /* ActivateDebugPad */
    IpcResp resp = {0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "ActivateDebugPad");

    uint32_t styles[4] = {0x1f, 0, 0, 0};
    req = (IpcReq){.cmd = 100, .data = (const uint8_t *)styles, .data_size = sizeof styles};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "SetSupportedNpadStyleSet");

    uint32_t ids[4] = {0, 1, 2, 32};
    req = (IpcReq){.cmd = 102, .data = (const uint8_t *)ids, .data_size = sizeof ids};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "SetSupportedNpadIdType");

    req = (IpcReq){.cmd = 103};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "ActivateNpad");

    uint8_t hold_args[16] = {0};
    req = (IpcReq){.cmd = 120, .data = hold_args, .data_size = sizeof hold_args};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "SetNpadJoyHoldType");

    /* CreateAppletResource -> GetSharedMemoryHandle */
    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateAppletResource");
    PC_EQ_INT(resp.nobjects, 1, "CreateAppletResource returns object");
    Service *ar = resp.objects[0];
    PC_EQ_STR(ar->name, "IAppletResource", "applet resource name");

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    ar->handler(ar, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetSharedMemoryHandle");
    PC_EQ_INT(resp.ncopy, 1, "shmem handle count");
    PC_EQ_U64(g_stub_shmem.size, HID_SHMEM_SIZE, "shmem size 0x40000");

    /* Unsupported command on IAppletResource */
    req = (IpcReq){.cmd = 99};
    resp = (IpcResp){0};
    ar->handler(ar, &req, &resp);
    PC_EQ_HEX(resp.result, HID_INVALID_CMD, "IAppletResource bad cmd -> HID_INVALID_COMMAND");

    /* Vibration info / actual / list / permit */
    req = (IpcReq){.cmd = 200};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetVibrationDeviceInfo");
    PC_EQ_INT(resp.data_size, 8, "vibration info size");
    uint32_t vtype = 0, vpos = 0;
    memcpy(&vtype, resp.data, 4);
    memcpy(&vpos, resp.data + 4, 4);
    PC_EQ_INT(vtype, 1, "vibration device type");
    PC_EQ_INT(vpos, 1, "vibration position");

    req = (IpcReq){.cmd = 202};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetActualVibrationValue");
    PC_EQ_INT(resp.data_size, 16, "vibration value size");

    req = (IpcReq){.cmd = 203};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "CreateActiveVibrationDeviceList");
    PC_EQ_INT(resp.nobjects, 1, "vibration list object");
    Service *vib = resp.objects[0];
    PC_EQ_STR(vib->name, "IActiveVibrationDeviceList", "vibration list name");
    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    vib->handler(vib, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "ActivateVibrationDevice");

    req = (IpcReq){.cmd = 205};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "IsVibrationPermitted");
    PC_EQ_INT(resp.data_size, 1, "permit size");
    PC_EQ_INT(resp.data[0], 1, "vibration permitted");

    /* Additional setup/query commands (68, 80, 106, 108, 121) */
    req = (IpcReq){.cmd = 68};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "hid cmd 68");
    PC_EQ_INT(resp.data_size, 1, "hid cmd 68 size");

    req = (IpcReq){.cmd = 80};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "hid cmd 80");
    PC_EQ_INT(resp.data_size, 4, "hid cmd 80 size");

    req = (IpcReq){.cmd = 106};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "AcquireNpadStyleSetUpdateEventHandle");
    PC_EQ_INT(resp.ncopy, 1, "cmd 106 returns event copy handle");

    req = (IpcReq){.cmd = 108};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "hid cmd 108");
    uint64_t val108 = 0;
    memcpy(&val108, resp.data, 8);
    PC_EQ_U64(val108, 1, "hid cmd 108 returns 1");

    req = (IpcReq){.cmd = 121};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, 0, "GetNpadJoyHoldType");
    PC_EQ_INT(resp.data_size, 8, "GetNpadJoyHoldType size");

    /* Unknown command on hid -> HID_INVALID_COMMAND */
    req = (IpcReq){.cmd = 9999};
    resp = (IpcResp){0};
    hid->handler(hid, &req, &resp);
    PC_EQ_HEX(resp.result, HID_INVALID_CMD, "unknown hid cmd -> HID_INVALID_COMMAND");

    free((void *)vib->name);
    free(vib);
    free((void *)ar->name);
    free(ar);
    free((void *)hid->name);
    free(hid);
}

/* ============================================================================
 * 2. Multi-player shmem, stick direction bits, LIFO ring wraparound
 * ============================================================================ */

PC_TEST_FORK(input_vfs, hid_multiplayer_shmem_sticks_and_lifo_wrap) {
    unsetenv("PAPERCUT_HID_SCRIPT");
    unsetenv("PAPERCUT_HID_INJECT");
    unsetenv("PAPERCUT_HID_STYLE");

    uint8_t *shmem = alloc_and_map_shmem();

    /* Connect players 0..3 with distinct buttons & stick tilts */
    hid_host_set_state(0, HID_BTN_A, 20000, 0, 0, 0);          /* +X stick bit 18 */
    hid_host_set_state(1, HID_BTN_B, -20000, 0, 0, 0);         /* -X stick bit 16 */
    hid_host_set_state(2, HID_BTN_X, 0, 20000, 0, -20000);     /* +LY bit 17, -RY bit 23 */
    hid_host_set_state(3, HID_BTN_Y, 16384, -16384, 16385, 16385); /* 16384 boundary (off) vs 16385 (on) */
    input_frame(1);

    /* Check slot 0 + handheld slot 8 mirror P0 */
    uint32_t style0 = 0, style8 = 0;
    memcpy(&style0, shmem + HID_NPAD_BASE + 0 * HID_NPAD_STRIDE, 4);
    memcpy(&style8, shmem + HID_NPAD_BASE + 8 * HID_NPAD_STRIDE, 4);
    PC_EQ_HEX(style0, 4u, "P0 style JoyDual");
    PC_EQ_HEX(style8, 2u, "slot 8 style Handheld");

    uint64_t s0 = 0, s1 = 0, btns = 0;
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, &s0, &s1, &btns, &lx, &ly, &rx, &ry, NULL, NULL, NULL);
    PC_EQ_U64(s0, s1, "P0 s0 == s1");
    PC_EQ_HEX(btns, HID_BTN_A | (1ull << 18), "P0 A + StickLRight");
    PC_EQ_INT(lx, 20000, "P0 lx");

    uint64_t h_btns = 0;
    read_lifo_tail(shmem, 8, HID_LIFO_HANDHELD, NULL, NULL, &h_btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(h_btns, HID_BTN_A | (1ull << 18), "handheld mirrors P0");

    /* Check players 1..3 */
    uint32_t style1 = 0, style2 = 0, style3 = 0;
    memcpy(&style1, shmem + HID_NPAD_BASE + 1 * HID_NPAD_STRIDE, 4);
    memcpy(&style2, shmem + HID_NPAD_BASE + 2 * HID_NPAD_STRIDE, 4);
    memcpy(&style3, shmem + HID_NPAD_BASE + 3 * HID_NPAD_STRIDE, 4);
    PC_EQ_HEX(style1, 4u, "P1 connected");
    PC_EQ_HEX(style2, 4u, "P2 connected");
    PC_EQ_HEX(style3, 4u, "P3 connected");

    read_lifo_tail(shmem, 1, HID_LIFO_JOYDUAL, NULL, NULL, &btns, &lx, &ly, &rx, &ry, NULL, NULL, NULL);
    PC_EQ_HEX(btns, HID_BTN_B | (1ull << 16), "P1 B + StickLLeft");

    read_lifo_tail(shmem, 2, HID_LIFO_JOYDUAL, NULL, NULL, &btns, &lx, &ly, &rx, &ry, NULL, NULL, NULL);
    PC_EQ_HEX(btns, HID_BTN_X | (1ull << 17) | (1ull << 23), "P2 X + StickLUp + StickRDown");

    read_lifo_tail(shmem, 3, HID_LIFO_JOYDUAL, NULL, NULL, &btns, &lx, &ly, &rx, &ry, NULL, NULL, NULL);
    PC_EQ_HEX(btns, HID_BTN_Y | (1ull << 21) | (1ull << 22), "P3 boundary 16384 clear, 16385 sets RX+/RY+");

    /* Disconnect player 2 clears style and state */
    hid_host_set_connected(2, 0);
    input_frame(2);
    memcpy(&style2, shmem + HID_NPAD_BASE + 2 * HID_NPAD_STRIDE, 4);
    PC_EQ_HEX(style2, 0u, "P2 disconnected style 0");
    read_lifo_tail(shmem, 2, HID_LIFO_JOYDUAL, NULL, NULL, &btns, &lx, &ly, &rx, &ry, NULL, NULL, NULL);
    PC_EQ_HEX(btns, 0ull, "P2 disconnected buttons cleared");

    /* Check remaining virtual stick directions: -LY (19), -RX (20) */
    hid_host_set_state(0, 0, 0, -20000, -20000, 0);
    input_frame(3);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns, (1ull << 19) | (1ull << 20), "StickLDown (19) and StickRLeft (20)");

    /* 17-entry LIFO ring wraparound + strictly monotonic samples */
    for (uint64_t f = 4; f <= 30; f++) {
        hid_host_set_state(0, (f & 1) ? HID_BTN_A : HID_BTN_B, (int32_t)f, 0, 0, 0);
        input_frame(f);
    }
    uint64_t tail = 0, count = 0;
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, &s0, &s1, &btns, &lx, NULL, NULL, NULL, NULL, &tail, &count);
    PC_EQ_U64(count, 17, "LIFO count capped at 17");
    PC_EQ_U64(tail, (31 - 1) % 17, "LIFO tail wrapped mod 17"); /* 1 on_map + 30 frames = 31 writes -> idx 30%17 = 13 */
    PC_EQ_INT(lx, 30, "LIFO tail holds newest frame");

    unsigned base = HID_NPAD_BASE + HID_LIFO_FULLKEY;
    uint64_t prev_s = 0;
    for (uint64_t i = 0; i < count; i++) {
        uint64_t idx = (tail + 17 - (count - 1 - i)) % 17;
        unsigned eoff = base + 0x20u + (unsigned)idx * 0x30u;
        uint64_t es0 = 0, es1 = 0;
        memcpy(&es0, shmem + eoff + 0x00, 8);
        memcpy(&es1, shmem + eoff + 0x08, 8);
        PC_EQ_U64(es0, es1, "ring entry atomic sample match");
        PC_ASSERT(es0 > prev_s, "ring entries strictly monotonic");
        prev_s = es0;
    }

    free(shmem);
}

/* ============================================================================
 * 3. hid_script_eval
 * ============================================================================ */

PC_TEST(input_vfs, hid_script_eval_tokens_and_boundaries) {
    uint64_t btns = 0xdeadbeefull;
    int32_t lx = 1, ly = 1, rx = 1, ry = 1;

    PC_EQ_INT(hid_script_eval(NULL, 10, &btns, &lx, &ly, &rx, &ry), 0, "NULL spec");
    PC_EQ_U64(btns, 0, "NULL resets btns");
    PC_EQ_INT(lx, 0, "NULL resets lx");
    PC_EQ_INT(hid_script_eval("", 10, &btns, &lx, &ly, &rx, &ry), 0, "empty spec");

    const char *spec =
        "A:10:5; "
        "L+R+SL+SR:20:3, "
        "0x401:30:2, "
        "LX=12345+LY=-23456+RX=-5000+RY=32767:40:4, "
        "MALFORMED_NO_COLON, "
        "UNKNOWN_BTN:50:2, "
        "0x1111111111111111111111111111111111:50:2";

    /* Frame boundaries: start-1, start, start+hold-1, start+hold */
    PC_EQ_INT(hid_script_eval(spec, 9, &btns, &lx, &ly, &rx, &ry), 1, "frame 9");
    PC_EQ_HEX(btns, 0, "start-1 inactive");
    PC_EQ_INT(hid_script_eval(spec, 10, &btns, &lx, &ly, &rx, &ry), 1, "frame 10");
    PC_EQ_HEX(btns, HID_BTN_A, "start active");
    PC_EQ_INT(hid_script_eval(spec, 14, &btns, &lx, &ly, &rx, &ry), 1, "frame 14");
    PC_EQ_HEX(btns, HID_BTN_A, "start+hold-1 active");
    PC_EQ_INT(hid_script_eval(spec, 15, &btns, &lx, &ly, &rx, &ry), 1, "frame 15");
    PC_EQ_HEX(btns, 0, "start+hold inactive");

    /* Combo including SL/SR mapping both L+R sides */
    hid_script_eval(spec, 21, &btns, &lx, &ly, &rx, &ry);
    PC_EQ_HEX(btns, HID_BTN_L | HID_BTN_R | HID_BTN_LEFT_SL | HID_BTN_RIGHT_SL | HID_BTN_LEFT_SR | HID_BTN_RIGHT_SR,
              "L+R+SL+SR combo");

    /* Hex mask */
    hid_script_eval(spec, 30, &btns, &lx, &ly, &rx, &ry);
    PC_EQ_HEX(btns, 0x401ull, "hex button mask");

    /* Sticks LX/LY/RX/RY */
    hid_script_eval(spec, 42, &btns, &lx, &ly, &rx, &ry);
    PC_EQ_INT(lx, 12345, "LX");
    PC_EQ_INT(ly, -23456, "LY");
    PC_EQ_INT(rx, -5000, "RX");
    PC_EQ_INT(ry, 32767, "RY");

    /* Malformed / unknown / oversized hex tokens ignored cleanly */
    hid_script_eval(spec, 50, &btns, &lx, &ly, &rx, &ry);
    PC_EQ_HEX(btns, 0, "malformed tokens yield 0");
}

/* ============================================================================
 * 4. hid_inject_* and HLE hooks
 * ============================================================================ */

PC_TEST_FORK(input_vfs, hid_inject_env_and_hle_hooks) {
    unsetenv("PAPERCUT_HID_INJECT");
    unsetenv("PAPERCUT_HID_INJECT_HOLD");
    unsetenv("PAPERCUT_HID_BUTTONS");
    unsetenv("PAPERCUT_HID_PULSE_MS");
    unsetenv("PAPERCUT_HID_DELAY_MS");
    unsetenv("PAPERCUT_HID_DURATION_MS");
    unsetenv("PAPERCUT_HID_LX");
    unsetenv("PAPERCUT_HID_LY");
    unsetenv("PAPERCUT_HID_RX");
    unsetenv("PAPERCUT_HID_RY");

    PC_EQ_INT(hid_inject_enabled(), 0, "unset inject disabled");
    setenv("PAPERCUT_HID_INJECT", "0", 1);
    PC_EQ_INT(hid_inject_enabled(), 0, "inject=0 disabled");
    setenv("PAPERCUT_HID_INJECT", "off", 1);
    PC_EQ_INT(hid_inject_enabled(), 0, "inject=off disabled");
    setenv("PAPERCUT_HID_INJECT", "1", 1);
    PC_EQ_INT(hid_inject_enabled(), 1, "inject=1 enabled");

    /* Default pulse pattern */
    PC_EQ_HEX(hid_inject_buttons(0), HID_BTN_A | HID_BTN_PLUS, "phase 0");
    PC_EQ_HEX(hid_inject_buttons(250), 0, "phase 1");
    PC_EQ_HEX(hid_inject_buttons(500), HID_BTN_DOWN, "phase 2");
    PC_EQ_HEX(hid_inject_buttons(750), 0, "phase 3");

    /* HOLD mode */
    setenv("PAPERCUT_HID_INJECT_HOLD", "1", 1);
    PC_EQ_HEX(hid_inject_buttons(250), HID_BTN_A | HID_BTN_PLUS | HID_BTN_DOWN, "HOLD mode");
    unsetenv("PAPERCUT_HID_INJECT_HOLD");

    /* BUTTONS=1 -> A, PULSE_MS, DELAY_MS, DURATION_MS */
    setenv("PAPERCUT_HID_BUTTONS", "1", 1);
    PC_EQ_HEX(hid_inject_buttons(10), HID_BTN_A, "BUTTONS=1 maps to A");

    setenv("PAPERCUT_HID_BUTTONS", "0x4c1", 1);
    setenv("PAPERCUT_HID_PULSE_MS", "200", 1);
    PC_EQ_HEX(hid_inject_buttons(199), 0, "pulse off half");
    PC_EQ_HEX(hid_inject_buttons(200), 0x4c1ull, "pulse on half");

    setenv("PAPERCUT_HID_DELAY_MS", "100", 1);
    setenv("PAPERCUT_HID_DURATION_MS", "500", 1);
    unsetenv("PAPERCUT_HID_PULSE_MS");
    PC_EQ_HEX(hid_inject_buttons(99), 0, "before delay");
    PC_EQ_HEX(hid_inject_buttons(100), 0x4c1ull, "at delay");
    PC_EQ_HEX(hid_inject_buttons(600), 0x4c1ull, "at delay+duration");
    PC_EQ_HEX(hid_inject_buttons(601), 0, "after delay+duration");

    /* hid_inject_npad_state sticks & validation */
    setenv("PAPERCUT_HID_LX", "111", 1);
    setenv("PAPERCUT_HID_LY", "-222", 1);
    setenv("PAPERCUT_HID_RX", "333", 1);
    setenv("PAPERCUT_HID_RY", "-444", 1);
    uint8_t st[0x28];
    PC_EQ_INT(hid_inject_npad_state(1, 5, 200, st, sizeof st), 0, "player 1 rejected");
    PC_EQ_INT(hid_inject_npad_state(0, 5, 200, NULL, sizeof st), 0, "NULL state rejected");
    PC_EQ_INT(hid_inject_npad_state(0, 5, 200, st, 0x20), 0, "undersized state rejected");
    PC_EQ_INT(hid_inject_fullkey_state(0, 9, 200, st), 1, "player 0 fullkey accepted");
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    memcpy(&lx, st + 0x10, 4);
    memcpy(&ly, st + 0x14, 4);
    memcpy(&rx, st + 0x18, 4);
    memcpy(&ry, st + 0x1c, 4);
    PC_EQ_INT(lx, 111, "inject LX");
    PC_EQ_INT(ly, -222, "inject LY");
    PC_EQ_INT(rx, 333, "inject RX");
    PC_EQ_INT(ry, -444, "inject RY");

    /* HLE hooks: PAPERCUT_HID_HLE unset -> forwards to guest_call; set -> injects */
    HostFn fn_style = find_hle("_ZN2nn3hid15GetNpadStyleSetERKj");
    HostFn fn_fullkey = find_hle("_ZN2nn3hid13GetNpadStatesEPNS0_16NpadFullKeyStateEiRKj");
    HostFn fn_handheld = find_hle("_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj");
    PC_ASSERT(fn_style && fn_fullkey && fn_handheld, "HLE hooks registered");

    uint32_t id = 0;
    Cpu cpu = {0};
    unsetenv("PAPERCUT_HID_HLE");
    g_fake_sym_addr = 0;
    g_guest_call_count = 0;
    cpu.x[0] = (uint64_t)(uintptr_t)&id;
    find_hle("_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj")(&cpu);
    PC_EQ_U64(g_guest_call_count, 0, "missing SDK symbol skips guest_call");
    PC_EQ_U64(cpu.x[0], 0, "missing SDK symbol clears x[0]");

    g_fake_sym_addr = 0x70001234ull;
    g_guest_call_count = 0;
    cpu.x[0] = (uint64_t)(uintptr_t)&id;
    fn_style(&cpu);
    PC_EQ_U64(g_guest_call_count, 1, "HLE off forwards to SDK");
    PC_EQ_U64(g_last_guest_addr, g_fake_sym_addr, "guest_call received resolved SDK addr");
    PC_EQ_U64(cpu.x[0], 0xCAFEu, "guest_call return value preserved");

    setenv("PAPERCUT_HID_HLE", "1", 1);
    cpu.x[0] = (uint64_t)(uintptr_t)&id;
    fn_style(&cpu);
    PC_EQ_U64(g_guest_call_count, 1, "HLE on does not call SDK");
    PC_EQ_HEX(cpu.x[0], hid_inject_style_set(0), "HLE on returns injected style set");

    uint8_t states_buf[0x28 * 2];
    memset(states_buf, 0, sizeof states_buf);
    cpu.x[0] = (uint64_t)(uintptr_t)states_buf;
    cpu.x[1] = 2;
    cpu.x[2] = (uint64_t)(uintptr_t)&id;
    fn_fullkey(&cpu);
    PC_EQ_U64(cpu.x[0], 1, "GetNpadStates returns 1 sample");
    uint64_t got_btns = 0;
    memcpy(&got_btns, states_buf + 0x08, 8);
    PC_EQ_HEX(got_btns, 0x4c1ull, "GetNpadStates injects buttons");

    uint32_t hh_id = 32;
    memset(states_buf, 0, 0x28);
    cpu.x[0] = (uint64_t)(uintptr_t)states_buf;
    cpu.x[1] = (uint64_t)(uintptr_t)&hh_id;
    fn_handheld(&cpu);
    memcpy(&got_btns, states_buf + 0x08, 8);
    PC_EQ_HEX(got_btns, 0x4c1ull, "GetNpadState(Handheld) injects buttons");
}

/* ============================================================================
 * 5. hid_sdl.c classification, events, deadzones, triggers, button layouts
 * ============================================================================ */

PC_TEST(input_vfs, hid_sdl_classification_and_overrides) {
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_PS3, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_PLAYSTATION, "PS3");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_PS4, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_PLAYSTATION, "PS4");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_PS5, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_PLAYSTATION, "PS5");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_XBOX360, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_XBOX, "Xbox 360");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_XBOXONE, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_XBOX, "Xbox One");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_JOYCON, "JoyCon L");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_JOYCON, "JoyCon R");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_JOYCON, "JoyCon Pair");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, SDL_GAMEPAD_TYPE_UNKNOWN, 0), CTRL_SWITCH_PRO, "Switch Pro");

    /* Fallback to type when real_type is unknown */
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_PS4, 0x045e), CTRL_PLAYSTATION, "type fallback overrides vendor");

    /* Fallback to vendor when both types unknown */
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_UNKNOWN, 0x054c), CTRL_PLAYSTATION, "Sony vendor");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_UNKNOWN, 0x045e), CTRL_XBOX, "Microsoft vendor");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_UNKNOWN, 0x057e), CTRL_SWITCH_PRO, "Nintendo vendor");
    PC_EQ_INT(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_UNKNOWN, 0x1234), CTRL_XBOX, "unknown vendor -> Xbox");

    /* Effective controller type overrides */
    settings_set_defaults();
    g_settings.button_icons = ICONS_XBOX;
    PC_EQ_INT(input_effective_controller_type(), CTRL_XBOX, "ICONS_XBOX");
    g_settings.button_icons = ICONS_PLAYSTATION;
    PC_EQ_INT(input_effective_controller_type(), CTRL_PLAYSTATION, "ICONS_PLAYSTATION");
    g_settings.button_icons = ICONS_JOYCON;
    PC_EQ_INT(input_effective_controller_type(), CTRL_JOYCON, "ICONS_JOYCON");
    g_settings.button_icons = ICONS_SWITCH_PRO;
    PC_EQ_INT(input_effective_controller_type(), CTRL_SWITCH_PRO, "ICONS_SWITCH_PRO");
    g_settings.button_icons = ICONS_KEYBOARD;
    PC_EQ_INT(input_effective_controller_type(), CTRL_KEYBOARD, "ICONS_KEYBOARD");

    PC_EQ_STR(input_controller_type_name(CTRL_KEYBOARD), "Keyboard", "name keyboard");
    PC_EQ_STR(input_controller_type_name(CTRL_XBOX), "Xbox", "name xbox");
    PC_EQ_STR(input_controller_type_name(CTRL_PLAYSTATION), "PlayStation", "name ps");
    PC_EQ_STR(input_controller_type_name(CTRL_JOYCON), "Joy-Con", "name joycon");
    PC_EQ_STR(input_controller_type_name(CTRL_SWITCH_PRO), "Switch Pro", "name switch pro");
    PC_EQ_STR(input_controller_type_name(999), "Unknown", "name unknown");

    uint32_t gen0 = input_glyph_gen();
    input_bump_glyph_gen();
    PC_EQ_U64(input_glyph_gen(), gen0 + 1, "glyph gen bumped");
}

PC_TEST_FORK(input_vfs, hid_sdl_keyboard_events_repeat_and_focus_lost) {
    unsetenv("PAPERCUT_HID_SCRIPT");
    unsetenv("PAPERCUT_HID_INJECT");
    settings_set_defaults();
    uint8_t *shmem = alloc_and_map_shmem();

    /* WASD -> stick +/-32767 */
    send_key_event(SDL_SCANCODE_W, true, false);
    send_key_event(SDL_SCANCODE_D, true, false);
    input_frame(1);
    int32_t lx = 0, ly = 0;
    uint64_t btns = 0;
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, &lx, &ly, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_INT(lx, 32767, "D -> +32767");
    PC_EQ_INT(ly, 32767, "W -> +32767");

    send_key_event(SDL_SCANCODE_W, false, false);
    send_key_event(SDL_SCANCODE_S, true, false);
    send_key_event(SDL_SCANCODE_D, false, false);
    send_key_event(SDL_SCANCODE_A, true, false);
    input_frame(2);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, &lx, &ly, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_INT(lx, -32767, "A -> -32767");
    PC_EQ_INT(ly, -32767, "S -> -32767");

    /* Key repeat must be ignored */
    send_key_event(SDL_SCANCODE_Z, true, true);
    input_frame(3);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & HID_BTN_A, 0ull, "key repeat ignored");

    /* Normal press sets A */
    send_key_event(SDL_SCANCODE_Z, true, false);
    input_frame(4);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & HID_BTN_A, HID_BTN_A, "Z press sets A");

    /* Window focus lost clears held keys and sticks */
    SDL_Event fl;
    memset(&fl, 0, sizeof fl);
    fl.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    input_handle_event(&fl);
    input_frame(5);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, &lx, &ly, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns, 0ull, "focus lost clears buttons");
    PC_EQ_INT(lx, 0, "focus lost clears lx");
    PC_EQ_INT(ly, 0, "focus lost clears ly");

    free(shmem);
}

PC_TEST_FORK(input_vfs, hid_sdl_virtual_gamepad_layouts_deadzone_and_triggers) {
    unsetenv("PAPERCUT_HID_SCRIPT");
    unsetenv("PAPERCUT_HID_INJECT");
    settings_set_defaults();
    uint8_t *shmem = alloc_and_map_shmem();

    PC_ASSERT(SDL_Init(SDL_INIT_GAMEPAD), "SDL_Init(SDL_INIT_GAMEPAD)");
    uint32_t gen_before = input_glyph_gen();
    SDL_JoystickID jid = attach_virtual_pad(0x054c, 0x0ce6, "TestSonyPad");
    PC_EQ_INT(input_effective_controller_type(), CTRL_PLAYSTATION, "Sony vendor classified as PlayStation");
    PC_ASSERT(input_glyph_gen() > gen_before, "glyph gen bumped on gamepad attach");

    /* Button layout: Nintendo (SOUTH=A, EAST=B, WEST=Y, NORTH=X) */
    g_settings.button_layout = BUTTON_LAYOUT_NINTENDO;
    uint64_t btns = 0;
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_SOUTH, true);
    input_frame(1);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & (HID_BTN_A | HID_BTN_B), HID_BTN_A, "Nintendo SOUTH -> A");
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_SOUTH, false);

    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_WEST, true);
    input_frame(2);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & (HID_BTN_X | HID_BTN_Y), HID_BTN_Y, "Nintendo WEST -> Y");
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_WEST, false);

    /* Button layout: Xbox (swaps A/B AND X/Y) */
    g_settings.button_layout = BUTTON_LAYOUT_XBOX;
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_SOUTH, true);
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_WEST, true);
    input_frame(3);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & (HID_BTN_A | HID_BTN_B | HID_BTN_X | HID_BTN_Y), HID_BTN_B | HID_BTN_X,
              "Xbox SOUTH->B, WEST->X");
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_SOUTH, false);
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_WEST, false);

    /* Button layout: SWAP_AB only */
    g_settings.button_layout = BUTTON_LAYOUT_SWAP_AB;
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_EAST, true);
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_NORTH, true);
    input_frame(4);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & (HID_BTN_A | HID_BTN_B | HID_BTN_X | HID_BTN_Y), HID_BTN_A | HID_BTN_X,
              "SWAP_AB EAST->A, NORTH->X");
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_EAST, false);
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_NORTH, false);

    /* Button layout: SWAP_XY only */
    g_settings.button_layout = BUTTON_LAYOUT_SWAP_XY;
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_EAST, true);
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_NORTH, true);
    input_frame(5);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & (HID_BTN_A | HID_BTN_B | HID_BTN_X | HID_BTN_Y), HID_BTN_B | HID_BTN_Y,
              "SWAP_XY EAST->B, NORTH->Y");
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_EAST, false);
    send_gamepad_btn(jid, SDL_GAMEPAD_BUTTON_NORTH, false);

    /* Stick deadzone: 3999 -> 0, 4000 -> 4000, -32768 negation on Y -> +32767 */
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_LEFTX, 3999);
    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_LEFTY, -3999);
    input_frame(6);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, NULL, &lx, &ly, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_INT(lx, 0, "LX=3999 inside deadzone -> 0");
    PC_EQ_INT(ly, 0, "LY=-3999 inside deadzone -> 0");

    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_LEFTX, 4000);
    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_LEFTY, -32768);
    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_RIGHTX, -4000);
    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_RIGHTY, 32767);
    input_frame(7);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, NULL, &lx, &ly, &rx, &ry, NULL, NULL, NULL);
    PC_EQ_INT(lx, 4000, "LX=4000 outside deadzone -> 4000");
    PC_EQ_INT(ly, 32767, "LY=-32768 negated & clamped to +32767");
    PC_EQ_INT(rx, -4000, "RX=-4000 -> -4000");
    PC_EQ_INT(ry, -32767, "RY=32767 negated to -32767");

    /* ZL/ZR trigger threshold: 8000 -> off, 8001 -> on */
    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 8000);
    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 8000);
    input_frame(8);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & (HID_BTN_ZL | HID_BTN_ZR), 0ull, "triggers at 8000 off");

    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 8001);
    send_gamepad_axis(jid, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 8001);
    input_frame(9);
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & (HID_BTN_ZL | HID_BTN_ZR), HID_BTN_ZL | HID_BTN_ZR, "triggers at 8001 on");

    SDL_DetachVirtualJoystick(jid);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    free(shmem);
}

/* ============================================================================
 * 6. settings.c defaults, round-trip, keybind conflict swap, clamping
 * ============================================================================ */

PC_TEST_FORK(input_vfs, settings_roundtrip_keybind_swap_and_clamping) {
    char path[256];
    snprintf(path, sizeof path, "/tmp/pc_test_settings_%ld.ini", (long)getpid());
    unlink(path);
    setenv("PAPERCUT_INI", path, 1);

    /* Defaults */
    settings_load();
    PC_EQ_INT(g_settings.window_w, 1280, "default window_w");
    PC_EQ_INT(g_settings.window_h, 720, "default window_h");
    PC_NEAR_F(g_settings.volume, 1.0f, 1e-4, "default volume");
    PC_EQ_INT(g_settings.sharpening, 0, "default sharpening");
    PC_EQ_INT(g_settings.keybinds[KA_A], SDL_SCANCODE_Z, "default KA_A");
    PC_EQ_INT(g_settings.keybinds[KA_B], SDL_SCANCODE_X, "default KA_B");

    /* Round-trip + conflict swap persistence (swap KA_A and KA_B scancodes) */
    g_settings.fullscreen = true;
    g_settings.window_w = 1920;
    g_settings.window_h = 1080;
    g_settings.volume = 0.42f;
    g_settings.sharpening = 6;
    g_settings.button_icons = ICONS_SWITCH_PRO;
    g_settings.button_layout = BUTTON_LAYOUT_SWAP_AB;
    int old_a = g_settings.keybinds[KA_A];
    int old_b = g_settings.keybinds[KA_B];
    g_settings.keybinds[KA_A] = old_b;
    g_settings.keybinds[KA_B] = old_a;
    g_settings.keybinds[KA_SL] = SDL_SCANCODE_J;
    g_settings.keybinds[KA_SR] = SDL_SCANCODE_K;
    settings_save();

    memset(&g_settings, 0, sizeof g_settings);
    settings_load();
    PC_ASSERT(g_settings.fullscreen, "fullscreen persisted");
    PC_EQ_INT(g_settings.window_w, 1920, "window_w persisted");
    PC_EQ_INT(g_settings.window_h, 1080, "window_h persisted");
    PC_NEAR_F(g_settings.volume, 0.42f, 1e-3, "volume persisted");
    PC_EQ_INT(g_settings.sharpening, 6, "sharpening persisted");
    PC_EQ_INT(g_settings.button_icons, ICONS_SWITCH_PRO, "button_icons persisted");
    PC_EQ_INT(g_settings.button_layout, BUTTON_LAYOUT_SWAP_AB, "button_layout persisted");
    PC_EQ_INT(g_settings.keybinds[KA_A], old_b, "swapped KA_A persisted");
    PC_EQ_INT(g_settings.keybinds[KA_B], old_a, "swapped KA_B persisted");
    PC_EQ_INT(g_settings.keybinds[KA_SL], SDL_SCANCODE_J, "KA_SL persisted");
    PC_EQ_INT(g_settings.keybinds[KA_SR], SDL_SCANCODE_K, "KA_SR persisted");

    /* Verify hid_sdl applies swapped keybinds after reload */
    uint8_t *shmem = alloc_and_map_shmem();
    send_key_event((SDL_Scancode)old_b, true, false);
    input_frame(1);
    uint64_t btns = 0;
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    PC_EQ_HEX(btns & (HID_BTN_A | HID_BTN_B), HID_BTN_A, "old B key now fires A after swap");
    send_key_event((SDL_Scancode)old_b, false, false);

    /* Out-of-range and corrupt INI clamping */
    FILE *f = fopen(path, "w");
    PC_ASSERT(f != NULL, "fopen corrupt ini");
    fprintf(f, "# comment\n; semicolon\n[Section]\ngarbage_no_eq\n=noname\n");
    fprintf(f, "volume=-5.0\nsharpening=-10\nwindow_w=-100\nwindow_h=-1\ndisplay=-3\n");
    fprintf(f, "button_icons=999\nbutton_layout=-4\nkeybind_a=-7\n");
    fclose(f);
    settings_load();
    PC_NEAR_F(g_settings.volume, 0.0f, 1e-6, "volume clamped >= 0");
    PC_EQ_INT(g_settings.sharpening, 0, "sharpening clamped >= 0");
    PC_EQ_INT(g_settings.window_w, 1280, "negative window_w ignored");
    PC_EQ_INT(g_settings.window_h, 720, "negative window_h ignored");
    PC_EQ_INT(g_settings.display, 0, "negative display ignored");
    PC_EQ_INT(g_settings.button_icons, ICONS_AUTO, "out-of-range icons ignored");
    PC_EQ_INT(g_settings.button_layout, BUTTON_LAYOUT_AUTO, "out-of-range layout ignored");
    PC_EQ_INT(g_settings.keybinds[KA_A], 0, "negative keybind clamped to 0");

    f = fopen(path, "w");
    PC_ASSERT(f != NULL, "fopen upper clamp ini");
    fprintf(f, "volume=9.5\nsharpening=42\n");
    fclose(f);
    settings_load();
    PC_NEAR_F(g_settings.volume, 1.0f, 1e-6, "volume clamped <= 1");
    PC_EQ_INT(g_settings.sharpening, 10, "sharpening clamped <= 10");

    free(shmem);
    unlink(path);
}

/* ============================================================================
 * 7. Known HID bugs captured as PC_XFAIL
 * ============================================================================ */

PC_TEST_FORK(input_vfs, bug_hid_001_disconnected_player_attr_and_battery) {
    uint8_t *shmem = alloc_and_map_shmem();
    hid_host_set_connected(1, 0);
    input_frame(1);

    uint32_t style1 = 0;
    memcpy(&style1, shmem + HID_NPAD_BASE + 1 * HID_NPAD_STRIDE, 4);
    PC_EQ_HEX(style1, 0u, "player 1 disconnected style is 0");

    uint32_t attr = 0;
    read_lifo_tail(shmem, 1, HID_LIFO_FULLKEY, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &attr, NULL, NULL);
    uint32_t batt = 0;
    memcpy(&batt, shmem + HID_NPAD_BASE + 1 * HID_NPAD_STRIDE + 0x420cu, 4);
    free(shmem);

    PC_EQ_HEX(attr & 1u, 0u, "disconnected player must not set HID_ATTR_CONNECTED");
    PC_EQ_INT(batt, 0, "disconnected player must have battery=0");
}

PC_TEST_FORK(input_vfs, bug_hid_002_handheld_inject_skips_shmem_sync) {
    setenv("PAPERCUT_HID_INJECT", "1", 1);
    setenv("PAPERCUT_HID_BUTTONS", "1", 1);
    uint8_t *shmem = alloc_and_map_shmem();

    uint64_t s_before = 0;
    read_lifo_tail(shmem, 8, HID_LIFO_HANDHELD, &s_before, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);

    uint8_t st[0x28];
    int ok = hid_inject_npad_state(32, 77, 100, st, sizeof st);
    PC_EQ_INT(ok, 1, "id 32 accepted");

    uint64_t s_after = 0;
    read_lifo_tail(shmem, 8, HID_LIFO_HANDHELD, &s_after, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    free(shmem);

    PC_ASSERT(s_after > s_before, "handheld shmem sample should advance after hid_inject_npad_state(32, ...)");
}

PC_TEST_FORK(input_vfs, bug_hid_003_sl_sr_incomplete_mapping) {
    unsetenv("PAPERCUT_HID_SCRIPT");
    unsetenv("PAPERCUT_HID_INJECT");
    settings_set_defaults();
    g_settings.keybinds[KA_SL] = SDL_SCANCODE_J;
    g_settings.keybinds[KA_SR] = SDL_SCANCODE_K;
    uint8_t *shmem = alloc_and_map_shmem();

    send_key_event(SDL_SCANCODE_J, true, false);
    send_key_event(SDL_SCANCODE_K, true, false);
    input_frame(1);

    uint64_t btns = 0;
    read_lifo_tail(shmem, 0, HID_LIFO_FULLKEY, NULL, NULL, &btns, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    free(shmem);

    PC_EQ_HEX(btns & (HID_BTN_LEFT_SL | HID_BTN_RIGHT_SL | HID_BTN_LEFT_SR | HID_BTN_RIGHT_SR),
              HID_BTN_LEFT_SL | HID_BTN_RIGHT_SL | HID_BTN_LEFT_SR | HID_BTN_RIGHT_SR,
              "KA_SL/KA_SR must set both LEFT and RIGHT SL/SR like hid.c");
}

PC_TEST_FORK(input_vfs, bug_hid_004_unplug_p0_keeps_gamepad_controller_type) {
    settings_set_defaults();
    g_settings.button_icons = ICONS_AUTO;
    PC_ASSERT(SDL_Init(SDL_INIT_GAMEPAD), "SDL_Init(SDL_INIT_GAMEPAD)");

    SDL_JoystickID jid = attach_virtual_pad(0x054c, 0x0ce6, "UnplugTestPad");
    PC_EQ_INT(input_effective_controller_type(), CTRL_PLAYSTATION, "attached pad active");

    SDL_Event rem_ev;
    memset(&rem_ev, 0, sizeof rem_ev);
    rem_ev.type = SDL_EVENT_GAMEPAD_REMOVED;
    rem_ev.gdevice.which = jid;
    input_handle_event(&rem_ev);

    int after = input_effective_controller_type();
    SDL_DetachVirtualJoystick(jid);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);

    PC_EQ_INT(after, CTRL_KEYBOARD, "unplugging sole P0 gamepad should revert controller type to Keyboard");
}

PC_TEST_FORK(input_vfs, hid_vibration_and_comm_mode_state) {
    Service *hid = hid_service_new();
    PC_ASSERT(hid != NULL, "hid_service_new");

    uint8_t permit = 0;
    IpcReq r204 = {.cmd = 204, .data = &permit, .data_size = 1};
    IpcResp p204 = {0};
    hid->handler(hid, &r204, &p204);
    PC_EQ_HEX(p204.result, 0, "PermitVibration(0) succeeds");

    IpcReq r205 = {.cmd = 205};
    IpcResp p205 = {0};
    hid->handler(hid, &r205, &p205);
    PC_EQ_U64(p205.data[0], 0, "IsVibrationPermitted returns 0");

    uint8_t vib_in[24] = {0};
    vib_in[8] = 0x5A;
    vib_in[23] = 0xC3;
    IpcReq r201 = {.cmd = 201, .data = vib_in, .data_size = sizeof vib_in};
    IpcResp p201 = {0};
    hid->handler(hid, &r201, &p201);
    PC_EQ_HEX(p201.result, 0, "SendVibrationValue succeeds");

    IpcReq r202 = {.cmd = 202};
    IpcResp p202 = {0};
    hid->handler(hid, &r202, &p202);
    PC_EQ_HEX(p202.data[0], 0x5Au, "GetActualVibrationValue returns sent value[0]");
    PC_EQ_HEX(p202.data[15], 0xC3u, "GetActualVibrationValue returns sent value[15]");

    uint64_t mode = 2;
    IpcReq r128 = {.cmd = 128, .data = (const uint8_t *)&mode, .data_size = 8};
    IpcResp p128 = {0};
    hid->handler(hid, &r128, &p128);
    IpcReq r129 = {.cmd = 129};
    IpcResp p129 = {0};
    hid->handler(hid, &r129, &p129);
    uint64_t got_mode = 0;
    memcpy(&got_mode, p129.data, 8);
    PC_EQ_U64(got_mode, 2, "GetNpadCommunicationMode returns 2");

    free((void *)hid->name);
    free(hid);
}

PC_MAIN()
