// Minimal HID setup needed to initialize the guest's Npad service.
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdio.h>
#include <pthread.h>
#include "../platform.h"

#include "hid.h"
#include "../hle.h"
#include "../ipc.h"
#include "../kernel.h"
#include "../trace.h"

void hid_shmem_on_map(KSharedMem *s);
static uint64_t hid_frame_now_ms(void);
static void hid_shmem_update_locked(uint64_t frame, uint64_t now_ms);

#define HID_INVALID_COMMAND MAKE_RESULT(2, 6001)

#define HID_STATE_SIZE        0x28u
#define HID_STYLE_FULLKEY     (1u << 0)
#define HID_STYLE_HANDHELD    (1u << 1)
#define HID_STYLE_JOYDUAL     (1u << 2)
#define HID_STYLE_JOYLEFT     (1u << 3)
#define HID_STYLE_JOYRIGHT    (1u << 4)
#define HID_ATTR_CONNECTED    1u
#define HID_BUTTON_A          (1ull << 0)
#define HID_BUTTON_PLUS       (1ull << 10)
#define HID_BUTTON_DOWN       (1ull << 15)
#define HID_BUTTON_UP         (1ull << 13)

static KSharedMem *g_hid_shared_memory;
static uint32_t g_hid_shared_memory_handle;
static uint64_t g_hid_sample;
static uint8_t *g_hid_shmem;
static uint64_t g_hid_shmem_sample;
static uint64_t g_hid_frame;
static int g_hid_explicit_frame;
static uint64_t g_hid_last_buttons;
static uint32_t g_hid_supported_styles;
static uint64_t g_hid_joy_hold_type;
static int g_hid_joy_assign_single;
static KEvent *g_hid_style_event;
static uint32_t g_hid_style_event_r;

typedef struct {
    int connected;
    uint64_t buttons;
    int32_t lx, ly, rx, ry;
} HostNpadState;

static HostNpadState g_host_npad[8];
static pthread_mutex_t g_host_npad_mu = PTHREAD_MUTEX_INITIALIZER;

RT_ON_RESET(hid_reset) {
    g_hid_shared_memory = NULL;
    g_hid_shared_memory_handle = 0;
    g_hid_sample = 0;
    g_hid_shmem = NULL;
    g_hid_shmem_sample = 0;
    g_hid_frame = 0;
    g_hid_explicit_frame = 0;
    g_hid_last_buttons = 0;
    g_hid_supported_styles = 0;
    g_hid_joy_hold_type = 0;
    g_hid_joy_assign_single = 0;
    g_hid_style_event = NULL;
    g_hid_style_event_r = 0;
    pthread_mutex_lock(&g_host_npad_mu);
    memset(g_host_npad, 0, sizeof g_host_npad);
    g_host_npad[0].connected = 1;
    pthread_mutex_unlock(&g_host_npad_mu);
}

void hid_host_set_state(uint32_t player, uint64_t buttons, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    if (player >= 8) return;
    pthread_mutex_lock(&g_host_npad_mu);
    g_host_npad[player].connected = 1;
    g_host_npad[player].buttons = buttons;
    g_host_npad[player].lx = lx;
    g_host_npad[player].ly = ly;
    g_host_npad[player].rx = rx;
    g_host_npad[player].ry = ry;
    pthread_mutex_unlock(&g_host_npad_mu);
}

void hid_host_set_connected(uint32_t player, int connected) {
    if (player >= 8) return;
    pthread_mutex_lock(&g_host_npad_mu);
    g_host_npad[player].connected = connected ? 1 : 0;
    if (!connected) {
        g_host_npad[player].buttons = 0;
        g_host_npad[player].lx = g_host_npad[player].ly = 0;
        g_host_npad[player].rx = g_host_npad[player].ry = 0;
    }
    pthread_mutex_unlock(&g_host_npad_mu);
}

static uint64_t hid_parse_button_token(const char *tok, size_t len) {
    if (!tok || !len) return 0;
    if (len > 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X')) {
        char buf[32];
        if (len >= sizeof buf) return 0;
        memcpy(buf, tok, len);
        buf[len] = '\0';
        return (uint64_t)strtoull(buf, NULL, 16);
    }
    static const struct { const char *name; uint64_t bit; } map[] = {
        {"A", HID_BTN_A}, {"B", HID_BTN_B}, {"X", HID_BTN_X}, {"Y", HID_BTN_Y},
        {"STICKL", HID_BTN_STICK_L}, {"STICKR", HID_BTN_STICK_R},
        {"L", HID_BTN_L}, {"R", HID_BTN_R}, {"ZL", HID_BTN_ZL}, {"ZR", HID_BTN_ZR},
        {"PLUS", HID_BTN_PLUS}, {"MINUS", HID_BTN_MINUS},
        {"LEFT", HID_BTN_LEFT}, {"UP", HID_BTN_UP}, {"RIGHT", HID_BTN_RIGHT}, {"DOWN", HID_BTN_DOWN},
        {"SL", HID_BTN_LEFT_SL | HID_BTN_RIGHT_SL}, {"SR", HID_BTN_LEFT_SR | HID_BTN_RIGHT_SR},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
        if (strlen(map[i].name) == len && strncasecmp(tok, map[i].name, len) == 0)
            return map[i].bit;
    }
    return 0;
}

int hid_script_eval(const char *spec, uint64_t frame, uint64_t *buttons_out,
                    int32_t *lx_out, int32_t *ly_out, int32_t *rx_out, int32_t *ry_out) {
    if (buttons_out) *buttons_out = 0;
    if (lx_out) *lx_out = 0;
    if (ly_out) *ly_out = 0;
    if (rx_out) *rx_out = 0;
    if (ry_out) *ry_out = 0;
    if (!spec || !*spec) return 0;

    uint64_t btns = 0;
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    const char *p = spec;
    while (*p) {
        while (*p == ',' || *p == ';' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *end = p;
        while (*end && *end != ',' && *end != ';') end++;
        const char *c1 = memchr(p, ':', (size_t)(end - p));
        const char *c2 = c1 ? memchr(c1 + 1, ':', (size_t)(end - (c1 + 1))) : NULL;
        if (c1 && c2) {
            uint64_t start = strtoull(c1 + 1, NULL, 0);
            uint64_t hold = strtoull(c2 + 1, NULL, 0);
            if (frame >= start && frame < start + hold) {
                const char *tp = p;
                while (tp < c1) {
                    const char *plus = memchr(tp, '+', (size_t)(c1 - tp));
                    const char *tend = plus ? plus : c1;
                    size_t tlen = (size_t)(tend - tp);
                    if (tlen > 3 && strncasecmp(tp, "LX=", 3) == 0) lx = atoi(tp + 3);
                    else if (tlen > 3 && strncasecmp(tp, "LY=", 3) == 0) ly = atoi(tp + 3);
                    else if (tlen > 3 && strncasecmp(tp, "RX=", 3) == 0) rx = atoi(tp + 3);
                    else if (tlen > 3 && strncasecmp(tp, "RY=", 3) == 0) ry = atoi(tp + 3);
                    else btns |= hid_parse_button_token(tp, tlen);
                    tp = plus ? plus + 1 : c1;
                }
            }
        }
        p = end;
    }
    if (buttons_out) *buttons_out = btns;
    if (lx_out) *lx_out = lx;
    if (ly_out) *ly_out = ly;
    if (rx_out) *rx_out = rx;
    if (ry_out) *ry_out = ry;
    return 1;
}

int hid_inject_enabled(void) {
    const char *v = getenv("PAPERCUT_HID_INJECT");
    return v && *v && strcmp(v, "0") && strcmp(v, "off");
}

uint64_t hid_inject_buttons(uint64_t now_ms) {
    const char *delay = getenv("PAPERCUT_HID_DELAY_MS");
    if (delay && *delay) {
        unsigned long long d = strtoull(delay, NULL, 0);
        if (now_ms < d) return 0;
    }
    const char *dur = getenv("PAPERCUT_HID_DURATION_MS");
    if (dur && *dur) {
        unsigned long long d0 = delay && *delay ? strtoull(delay, NULL, 0) : 0;
        unsigned long long d1 = strtoull(dur, NULL, 0);
        if (now_ms > d0 + d1) return 0;
    }
    const char *btns = getenv("PAPERCUT_HID_BUTTONS");
    if (btns && *btns) {
        char *end = NULL;
        unsigned long long v = strtoull(btns, &end, 0);
        if (end && *end == 0) {
            if (v == 1) v = HID_BUTTON_A;  // env "1" means the A button
            const char *pulse = getenv("PAPERCUT_HID_PULSE_MS");
            if (pulse && *pulse) {
                unsigned long long p = strtoull(pulse, NULL, 0);
                if (p > 0) return ((now_ms / p) % 2) ? (uint64_t)v : 0ull;
            }
            return (uint64_t)v;
        }
    }
    const char *hold = getenv("PAPERCUT_HID_INJECT_HOLD");
    if (hold && *hold && strcmp(hold, "0") && strcmp(hold, "off"))
        return HID_BUTTON_A | HID_BUTTON_PLUS | HID_BUTTON_DOWN;
    uint64_t phase = (now_ms / 250u) % 4u;
    if (phase == 0) return HID_BUTTON_A | HID_BUTTON_PLUS;
    if (phase == 2) return HID_BUTTON_DOWN;
    return 0;
}

uint32_t hid_inject_style_set(uint32_t id) {
    if (id == 0) return HID_STYLE_FULLKEY | HID_STYLE_HANDHELD | HID_STYLE_JOYDUAL | HID_STYLE_JOYLEFT | HID_STYLE_JOYRIGHT;
    if (id == 32) return HID_STYLE_FULLKEY | HID_STYLE_HANDHELD;
    return 0;
}

int hid_inject_npad_state(uint64_t id, uint64_t sample, uint64_t now_ms, void *state, unsigned size) {
    if ((id != 0 && id != 32) || !state || size < HID_STATE_SIZE) return 0;
    unsigned char *s = state;
    memset(s, 0, size);
    uint64_t sval = sample | (sample << 32);
    memcpy(s + 0x00, &sval, sizeof sval);
    uint64_t buttons = hid_inject_buttons(now_ms);
    memcpy(s + 0x08, &buttons, sizeof buttons);
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    const char *ev;
    if ((ev = getenv("PAPERCUT_HID_LX"))) lx = atoi(ev);
    if ((ev = getenv("PAPERCUT_HID_LY"))) ly = atoi(ev);
    if ((ev = getenv("PAPERCUT_HID_RX"))) rx = atoi(ev);
    if ((ev = getenv("PAPERCUT_HID_RY"))) ry = atoi(ev);
    memcpy(s + 0x10, &lx, sizeof lx);
    memcpy(s + 0x14, &ly, sizeof ly);
    memcpy(s + 0x18, &rx, sizeof rx);
    memcpy(s + 0x1c, &ry, sizeof ry);
    uint32_t attributes = HID_ATTR_CONNECTED;
    memcpy(s + 0x20, &attributes, sizeof attributes);
    static char g_hid_state_dbg[32];
    snprintf(g_hid_state_dbg, sizeof g_hid_state_dbg, "btns=%llx", (unsigned long long)buttons);
    trace_note("hid-npad-state", sample, id, g_hid_state_dbg);
    // Keep shared memory in sync with HLE polling so the game's shared-memory
    // read path sees strictly increasing samples and current buttons.
    if (g_hid_shmem && (id == 0 || id == 8 || id == 32)) {
        hid_shmem_update_locked(g_hid_frame ? g_hid_frame : 1, hid_frame_now_ms());
    }
    return 1;
}

int hid_inject_fullkey_state(uint64_t id, uint64_t sample, uint64_t now_ms, void *state) {
    return hid_inject_npad_state(id, sample, now_ms, state, HID_STATE_SIZE);
}

static void hid_inject_log(const char *what, uint32_t id, uint64_t buttons, uint64_t lr) {
    static int on = -1;
    static unsigned seen;
    if (on < 0) on = getenv("PAPERCUT_HID_INJECT_LOG") != NULL;
    seen++;
    if (on && (seen <= 16 || seen % 500 == 0)) LOG("[hid] inject %s id=%u buttons=%llx lr=%llx (n=%u)\n", what, id,
                               (unsigned long long)buttons, (unsigned long long)lr, seen);
}

static void hid_call_real(Cpu *c, const char *name) {
    static struct { const char *name; uint64_t addr; } cache[16];
    static int ncache;
    uint64_t addr = 0;
    for (int i = 0; i < ncache; i++) {
        if (cache[i].name == name || !strcmp(cache[i].name, name)) {
            addr = cache[i].addr;
            break;
        }
    }
    if (!addr) {
        addr = loader_find_symbol_in("sdk", name);
        if (!addr) addr = loader_find_symbol(name);
        if (addr && ncache < 16) {
            cache[ncache].name = name;
            cache[ncache].addr = addr;
            ncache++;
        }
    }
    if (addr) guest_call(c, addr);
    else { LOG("[hid] missing SDK symbol %s\n", name); c->x[0] = 0; }
}

#define HID_SHMEM_SIZE        0x40000u
#define HID_NPAD_BASE         0x9a00u
#define HID_NPAD_STRIDE       0x5000u
#define HID_NPAD_LIFO_COUNT   17u
#define HID_NPAD_ENTRY_SIZE   0x30u
#define HID_NPAD_LIFO_SIZE    0x350u

static const unsigned g_hid_npad_lifo_off[] = { 0x28u, 0x378u, 0x6C8u, 0xA18u, 0xD68u };
static uint64_t hid_frame_now_ms(void) {
    if (g_hid_frame) return g_hid_frame * 1000ull / 60ull;
    return plat_now_ns() / 1000000ull;
}

static void hid_shmem_write_lifo(uint8_t *lifo, uint64_t sample, uint64_t buttons, int32_t lx, int32_t ly,
                                 int32_t rx, int32_t ry, uint32_t attributes) {
    uint64_t bufcount = 0, tail = 0, count = 0;
    memcpy(&bufcount, lifo + 0x08, 8);
    memcpy(&tail, lifo + 0x10, 8);
    memcpy(&count, lifo + 0x18, 8);
    if (bufcount != HID_NPAD_LIFO_COUNT) bufcount = HID_NPAD_LIFO_COUNT;
    uint64_t idx = (count == 0) ? 0 : ((tail + 1) % bufcount);
    uint8_t *e = lifo + 0x20 + (unsigned)idx * HID_NPAD_ENTRY_SIZE;
    uint64_t s = sample;
    uint64_t stick_l = (uint32_t)lx | ((uint64_t)(uint32_t)ly << 32);
    uint64_t stick_r = (uint32_t)rx | ((uint64_t)(uint32_t)ry << 32);
    uint32_t reserved = 0;
    // Write state first, sampling last to avoid half-written entries.
    __atomic_store_n((uint64_t *)(e + 0x00), 0ull, __ATOMIC_RELEASE);
    memcpy(e + 0x08, &s, 8);
    memcpy(e + 0x10, &buttons, 8);
    memcpy(e + 0x18, &stick_l, 8);
    memcpy(e + 0x20, &stick_r, 8);
    memcpy(e + 0x28, &attributes, 4);
    memcpy(e + 0x2c, &reserved, 4);
    __atomic_store_n((uint64_t *)(e + 0x00), s, __ATOMIC_RELEASE);
    __atomic_store_n((uint64_t *)(lifo + 0x08), bufcount, __ATOMIC_RELEASE);
    __atomic_store_n((uint64_t *)(lifo + 0x10), idx, __ATOMIC_RELEASE);
    uint64_t new_count = count < bufcount ? count + 1 : bufcount;
    __atomic_store_n((uint64_t *)(lifo + 0x18), new_count, __ATOMIC_RELEASE);
}

static void hid_shmem_write_npad(uint8_t *npad, uint32_t style, uint64_t sample, uint64_t buttons,
                                 int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    if (lx < -16384) buttons |= (1ull << 16);
    if (ly >  16384) buttons |= (1ull << 17);
    if (lx >  16384) buttons |= (1ull << 18);
    if (ly < -16384) buttons |= (1ull << 19);
    if (rx < -16384) buttons |= (1ull << 20);
    if (ry >  16384) buttons |= (1ull << 21);
    if (rx >  16384) buttons |= (1ull << 22);
    if (ry < -16384) buttons |= (1ull << 23);
    memcpy(npad + 0x00, &style, sizeof style);
    uint32_t connected = style ? HID_ATTR_CONNECTED : 0;
    for (unsigned li = 0; li < 5; li++) {
        uint8_t *lifo = npad + g_hid_npad_lifo_off[li];
        uint32_t attr = connected;
        if (style && li == 2) attr |= (1u << 2) | (1u << 4); // JoyDual: left+right connected
        hid_shmem_write_lifo(lifo, sample, buttons, lx, ly, rx, ry, attr);
    }
    uint32_t batt = style ? 4 : 0;
    memcpy(npad + 0x420cu, &batt, sizeof batt);
    memcpy(npad + 0x4210u, &batt, sizeof batt);
    memcpy(npad + 0x4214u, &batt, sizeof batt);
}

static void hid_shmem_update_locked(uint64_t frame, uint64_t now_ms) {
    if (!g_hid_shmem) return;
    int rw = getenv("PAPERCUT_HID_READ_WATCH") != NULL;
    if (rw) plat_protect((uint64_t)(uintptr_t)g_hid_shmem, HID_SHMEM_SIZE, PLAT_PROT_RW);
    uint64_t sample = ++g_hid_shmem_sample;
    uint64_t buttons = 0;
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    const char *script = getenv("PAPERCUT_HID_SCRIPT");
    if (script && *script) {
        hid_script_eval(script, frame, &buttons, &lx, &ly, &rx, &ry);
    } else if (hid_inject_enabled()) {
        buttons = hid_inject_buttons(now_ms);
        const char *ev;
        if ((ev = getenv("PAPERCUT_HID_LX"))) lx = atoi(ev);
        if ((ev = getenv("PAPERCUT_HID_LY"))) ly = atoi(ev);
        if ((ev = getenv("PAPERCUT_HID_RX"))) rx = atoi(ev);
        if ((ev = getenv("PAPERCUT_HID_RY"))) ry = atoi(ev);
    }
    HostNpadState host[8];
    pthread_mutex_lock(&g_host_npad_mu);
    memcpy(host, g_host_npad, sizeof host);
    pthread_mutex_unlock(&g_host_npad_mu);

    uint64_t p0_btns = buttons | host[0].buttons;
    g_hid_last_buttons = p0_btns;
    int32_t p0_lx = host[0].lx ? host[0].lx : lx;
    int32_t p0_ly = host[0].ly ? host[0].ly : ly;
    int32_t p0_rx = host[0].rx ? host[0].rx : rx;
    int32_t p0_ry = host[0].ry ? host[0].ry : ry;

    for (unsigned id = 0; id < 10; id++) {
        uint8_t *npad = g_hid_shmem + HID_NPAD_BASE + id * HID_NPAD_STRIDE;
        uint32_t style = 0;
        uint64_t b = 0;
        int32_t nlx = 0, nly = 0, nrx = 0, nry = 0;
        if (id == 0) {
            const char *se = getenv("PAPERCUT_HID_STYLE");
            if (se && *se) {
                style = (uint32_t)strtoul(se, NULL, 0);
            } else {
                uint32_t supported = g_hid_supported_styles & 0x1fu;
                if (!supported) {
                    style = HID_STYLE_JOYDUAL;
                } else if (g_hid_joy_assign_single && (supported & HID_STYLE_JOYLEFT)) {
                    style = HID_STYLE_JOYLEFT;
                } else if (g_hid_joy_assign_single && (supported & HID_STYLE_JOYRIGHT)) {
                    style = HID_STYLE_JOYRIGHT;
                } else if ((supported & (supported - 1)) == 0) {
                    style = supported;
                } else if (supported & HID_STYLE_JOYDUAL) {
                    style = HID_STYLE_JOYDUAL;
                } else if (supported & HID_STYLE_FULLKEY) {
                    style = HID_STYLE_FULLKEY;
                } else if (supported & HID_STYLE_HANDHELD) {
                    style = HID_STYLE_HANDHELD;
                } else {
                    style = supported & (~supported + 1u);
                }
            }
            b = p0_btns; nlx = p0_lx; nly = p0_ly; nrx = p0_rx; nry = p0_ry;
        } else if (id == 8) {
            style = HID_STYLE_HANDHELD;
            b = p0_btns; nlx = p0_lx; nly = p0_ly; nrx = p0_rx; nry = p0_ry;
        } else if (id < 8 && host[id].connected) {
            style = HID_STYLE_JOYDUAL;
            b = host[id].buttons;
            nlx = host[id].lx; nly = host[id].ly; nrx = host[id].rx; nry = host[id].ry;
        }
        hid_shmem_write_npad(npad, style, sample, b, nlx, nly, nrx, nry);
    }
    (void)frame;
    (void)buttons;
    if (rw) {
        int rc = plat_protect((uint64_t)(uintptr_t)g_hid_shmem, HID_SHMEM_SIZE, PLAT_PROT_NONE);
        static int logged;
        if (!logged++) fprintf(stderr, "[hid-watch] mprotect(%p, 0x%x, PROT_NONE) -> %d\n", (void *)g_hid_shmem, HID_SHMEM_SIZE, rc);
    }
}

bool rt_fault_watch(uint64_t fault_addr, uint64_t host_pc) {
    (void)host_pc;
    if (!g_hid_shmem || !getenv("PAPERCUT_HID_READ_WATCH")) return false;
    uintptr_t base = (uintptr_t)g_hid_shmem;
    if (fault_addr < base || fault_addr >= base + HID_SHMEM_SIZE) return false;
    uintptr_t page = (uintptr_t)fault_addr & ~(uintptr_t)0xfff;
    plat_protect((uint64_t)page, 0x1000, PLAT_PROT_RW);
    uint64_t off = fault_addr - base;
    if (off >= HID_NPAD_BASE) {
        static unsigned npad_hits;
        if (npad_hits++ < 30 || (npad_hits % 200 == 0)) {
            uint64_t val = *(const volatile uint64_t *)(uintptr_t)(fault_addr & ~7ull);
            fprintf(stderr, "[hid-watch-npad] hit #%u off=0x%llx val=0x%llx btns=0x%llx sample=%llu frame=%llu\n",
                    npad_hits, (unsigned long long)off, (unsigned long long)val, (unsigned long long)g_hid_last_buttons,
                    (unsigned long long)g_hid_shmem_sample, (unsigned long long)g_hid_frame);
        }
    } else {
        static unsigned hdr_hits;
        if (hdr_hits++ < 5) {
            fprintf(stderr, "[hid-watch-hdr] hit #%u off=0x%llx sample=%llu frame=%llu\n",
                    hdr_hits, (unsigned long long)off,
                    (unsigned long long)g_hid_shmem_sample, (unsigned long long)g_hid_frame);
        }
    }
    return true;
}

void hid_shmem_on_map(KSharedMem *s) {
    trace_note("hid-shmem-onmap", s->guest_addr, s->size, NULL);
    uint8_t *mem = (uint8_t *)(uintptr_t)s->guest_addr;
    if (!mem) return;
    uint64_t size = s->size < HID_SHMEM_SIZE ? s->size : HID_SHMEM_SIZE;
    memset(mem, 0, (size_t)size);
    g_hid_shmem = mem;
    trace_note("hid-shmem-map", s->guest_addr, size, NULL);
    if (!g_hid_shmem_sample) g_hid_shmem_sample = 0;
    if (!g_hid_frame) g_hid_frame = 0;
    hid_shmem_update_locked(g_hid_frame, hid_frame_now_ms());

}

void input_frame(uint64_t frame) {
    trace_note("hid-frame", frame, 0, NULL);
    if (frame) {
        g_hid_explicit_frame = 1;
        g_hid_frame = frame;
    } else if (!g_hid_explicit_frame) {
        g_hid_frame++;
    } else {
        return;
    }
    hid_shmem_update_locked(g_hid_frame, hid_frame_now_ms());
}

static void applet_resource_handler(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    if (req->cmd != 0) {
        LOG("[hid] IAppletResource cmd %u unsupported\n", req->cmd);
        resp->result = HID_INVALID_COMMAND;
        return;
    }
    if (!g_hid_shared_memory) {
        g_hid_shared_memory = kernel_create_shared_memory(0x40000, hid_shmem_on_map, &g_hid_shared_memory_handle);
        if (!g_hid_shared_memory) { resp->result = MAKE_RESULT(2, 2); return; }
        trace_note("hid-shmem-create", 0x40000u, g_hid_shared_memory_handle, NULL);
    }
    resp->copy_handles[resp->ncopy++] = g_hid_shared_memory_handle;
}

__attribute__((weak)) KEvent *kernel_create_event_pair(uint32_t *w, uint32_t *r) {
    if (w) *w = 0;
    if (r) *r = 0;
    return NULL;
}

static uint8_t g_hid_vibration_permitted = 1;
static uint8_t g_hid_vibration_value[16];
static uint64_t g_hid_comm_mode;

static void active_vibration_device_list_handler(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    (void)req;
    resp->result = 0;
}

static void hid_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    if (req->cmd == 0) {
        ipc_return_object(resp, service_new("IAppletResource", applet_resource_handler, NULL));
        return;
    }
    if (req->cmd == 1) {  // ActivateDebugPad; no debug-pad input backend is exposed.
        return;
    }
    if (req->cmd == 100) {  // SetSupportedNpadStyleSet
        uint32_t styles = 0;
        if (req->data && req->data_size >= 4) {
            memcpy(&styles, req->data, 4);
            g_hid_supported_styles = styles & 0x1fu;
            if (g_hid_style_event) kernel_signal(g_hid_style_event);
        }
        LOG("[hid] cmd 100 supported styles -> 0x%x\n", g_hid_supported_styles);
        return;
    }
    if (req->cmd == 101) {  // GetSupportedNpadStyleSet
        OUT(uint32_t, 0) = g_hid_supported_styles;
        resp_size(resp, 4);
        return;
    }
    if (req->cmd == 102) {  // SetSupportedNpadIdType
        return;
    }
    if (req->cmd == 103) {  // ActivateNpad: initialization succeeds; input state remains empty.
        LOG("[hid] ActivateNpad accepted (no host input backend)\n");
        return;
    }
    if (req->cmd == 120) {  // SetNpadJoyHoldType(u64 aruid, s64 hold_type)
        if (req->data && req->data_size >= 16) {
            uint64_t hold = 0;
            memcpy(&hold, req->data + 8, 8);
            if (hold <= 1) g_hid_joy_hold_type = hold;
        } else if (req->data && req->data_size >= 8) {
            uint64_t hold = 0;
            memcpy(&hold, req->data, 8);
            if (hold <= 1) g_hid_joy_hold_type = hold;
        }
        if (g_hid_style_event) kernel_signal(g_hid_style_event);
        return;
    }
    if (req->cmd == 122 || req->cmd == 123 || req->cmd == 124) {
        g_hid_joy_assign_single = (req->cmd != 124);
        if (g_hid_style_event) kernel_signal(g_hid_style_event);
        return;
    }
    switch (req->cmd) {
    case 66: case 67: case 69: case 70: case 72: case 79: case 81:
        return;
    case 68:
        OUT(uint8_t, 0) = 0;
        resp_size(resp, 1);
        return;
    case 80:
        OUT(uint32_t, 0) = 0;
        resp_size(resp, 4);
        return;
    case 106: {  // AcquireNpadStyleSetUpdateEventHandle
        if (!g_hid_style_event) {
            uint32_t w = 0, r = 0;
            g_hid_style_event = kernel_create_event_pair(&w, &r);
            g_hid_style_event_r = r;
        }
        resp->copy_handles[resp->ncopy++] = g_hid_style_event_r;
        return;
    }
    case 128:  // SetNpadCommunicationMode
        if (req->data && req->data_size >= 8) g_hid_comm_mode = IN(uint64_t, 0);
        return;
    case 107: case 125: case 126: case 127: case 130: case 1000:
        return;
    case 108:
        OUT(uint64_t, 0) = 1;
        resp_size(resp, 8);
        return;
    case 121:  // GetNpadJoyHoldType
        OUT(uint64_t, 0) = g_hid_joy_hold_type;
        resp_size(resp, 8);
        return;
    case 129:  // GetNpadCommunicationMode
        OUT(uint64_t, 0) = g_hid_comm_mode;
        resp_size(resp, 8);
        return;
    case 1001:
        OUT(int64_t, 0) = 0;
        resp_size(resp, 8);
        return;
    case 200:  // GetVibrationDeviceInfo
        OUT(uint32_t, 0) = 1;
        OUT(uint32_t, 4) = 1;
        resp_size(resp, 8);
        return;
    case 201:  // SendVibrationValue
        if (req->data && req->data_size >= 24) memcpy(g_hid_vibration_value, req->data + 8, 16);
        return;
    case 202:  // GetActualVibrationValue
        memcpy(resp->data, g_hid_vibration_value, 16);
        resp_size(resp, 16);
        return;
    case 203:  // CreateActiveVibrationDeviceList
        ipc_return_object(resp, service_new("IActiveVibrationDeviceList", active_vibration_device_list_handler, NULL));
        return;
    case 204:  // PermitVibration
        if (req->data && req->data_size >= 1) g_hid_vibration_permitted = req->data[0] ? 1 : 0;
        return;
    case 205:  // IsVibrationPermitted
        OUT(uint8_t, 0) = g_hid_vibration_permitted;
        resp_size(resp, 1);
        return;
    case 206: case 207: case 208: case 209: case 210:
        return;
    }
    LOG("[hid] cmd %u unsupported\n", req->cmd);
    resp->result = HID_INVALID_COMMAND;
}

Service *hid_service_new(void) { return service_new("hid", hid_impl, NULL); }

SERVICE("hid", hid_service_handler) {
    hid_impl(s, req, resp);
}

// The game polls these SDK imports directly. When no controller backend exists, the returned state is empty and the
// title screen never accepts input. Supply one connected FullKey controller under the env gate; otherwise forward to
// the SDK exactly as before.
HLE_FUNC("_ZN2nn3hid15GetNpadStyleSetERKj", hle_get_npad_style_set) {
    if (!getenv("PAPERCUT_HID_HLE")) {
        hid_call_real(c, "_ZN2nn3hid15GetNpadStyleSetERKj");
        return;
    }
    uint64_t idp = c->x[0];
    uint32_t id = idp ? *(const volatile uint32_t *)(uintptr_t)idp : 0;
    c->x[0] = hid_inject_style_set(id);
    hid_inject_log("style", id, c->x[0], c->x[30]);
    trace_note("hid-npad-style", hid_inject_style_set(id), id, NULL);
}

HLE_FUNC("_ZN2nn3hid13GetNpadStatesEPNS0_16NpadFullKeyStateEiRKj", hle_get_npad_states_fullkey) {
    if (!getenv("PAPERCUT_HID_HLE")) {
        hid_call_real(c, "_ZN2nn3hid13GetNpadStatesEPNS0_16NpadFullKeyStateEiRKj");
        return;
    }
    uint64_t states = c->x[0];
    int32_t count = (int32_t)c->x[1];
    uint64_t idp = c->x[2];
    c->x[0] = 0;
    if (!states || count <= 0 || !idp) return;
    uint32_t id = *(const volatile uint32_t *)(uintptr_t)idp;
    uint64_t now_ms = hid_frame_now_ms();
    if (hid_inject_fullkey_state(id, ++g_hid_sample, now_ms, (void *)(uintptr_t)states)) c->x[0] = 1;
    hid_inject_log("states", id, hid_inject_buttons(now_ms), c->x[30]);
}

HLE_FUNC("_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj", hle_get_npad_state_fullkey) {
    if (!getenv("PAPERCUT_HID_HLE")) {
        hid_call_real(c, "_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj");
        return;
    }
    uint64_t state = c->x[0];
    uint64_t idp = c->x[1];
    if (!state || !idp) return;
    uint32_t id = *(const volatile uint32_t *)(uintptr_t)idp;
    uint64_t now_ms = hid_frame_now_ms();
    hid_inject_npad_state(id, ++g_hid_sample, now_ms, (void *)(uintptr_t)state, HID_STATE_SIZE);
    hid_inject_log("state-full", id, hid_inject_buttons(now_ms), c->x[30]);
}

static void hid_inject_states(Cpu *c, const char *real_name, const char *label) {
    if (!getenv("PAPERCUT_HID_HLE")) {
        hid_call_real(c, real_name);
        return;
    }
    uint64_t states = c->x[0];
    int32_t count = (int32_t)c->x[1];
    uint64_t idp = c->x[2];
    c->x[0] = 0;
    if (!states || count <= 0 || !idp) return;
    uint32_t id = *(const volatile uint32_t *)(uintptr_t)idp;
    uint64_t now_ms = hid_frame_now_ms();
    if (hid_inject_npad_state(id, ++g_hid_sample, now_ms, (void *)(uintptr_t)states, HID_STATE_SIZE)) c->x[0] = 1;
    hid_inject_log(label, id, hid_inject_buttons(now_ms), c->x[30]);
}

static void hid_inject_state(Cpu *c, const char *real_name, const char *label) {
    if (!getenv("PAPERCUT_HID_HLE")) {
        hid_call_real(c, real_name);
        return;
    }
    uint64_t state = c->x[0];
    uint64_t idp = c->x[1];
    if (!state || !idp) return;
    uint32_t id = *(const volatile uint32_t *)(uintptr_t)idp;
    uint64_t now_ms = hid_frame_now_ms();
    hid_inject_npad_state(id, ++g_hid_sample, now_ms, (void *)(uintptr_t)state, HID_STATE_SIZE);
    hid_inject_log(label, id, hid_inject_buttons(now_ms), c->x[30]);
}

HLE_FUNC("_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj", hle_get_npad_states_handheld) {
    hid_inject_states(c, "_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj", "states-handheld");
}
HLE_FUNC("_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj", hle_get_npad_state_handheld) {
    hid_inject_state(c, "_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj", "state-handheld");
}
HLE_FUNC("_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj", hle_get_npad_states_joydual) {
    hid_inject_states(c, "_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj", "states-joydual");
}
HLE_FUNC("_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj", hle_get_npad_state_joydual) {
    hid_inject_state(c, "_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj", "state-joydual");
}
HLE_FUNC("_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj", hle_get_npad_states_joyleft) {
    hid_inject_states(c, "_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj", "states-joyleft");
}
HLE_FUNC("_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj", hle_get_npad_state_joyleft) {
    hid_inject_state(c, "_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj", "state-joyleft");
}
HLE_FUNC("_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj", hle_get_npad_states_joyright) {
    hid_inject_states(c, "_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj", "states-joyright");
}
HLE_FUNC("_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj", hle_get_npad_state_joyright) {
    hid_inject_state(c, "_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj", "state-joyright");
}
