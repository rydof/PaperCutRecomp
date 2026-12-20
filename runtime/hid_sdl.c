#include <SDL3/SDL.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "compat/settings.h"
#include "services/hid.h"

#define MAX_GAMEPADS 8
#define STICK_MAX 32767
#define STICK_DEADZONE 4000
#define TRIGGER_THRESHOLD 8000

static _Atomic int g_active_controller_type = CTRL_KEYBOARD;
static _Atomic uint32_t g_glyph_gen = 1;

void input_bump_glyph_gen(void) {
    atomic_fetch_add_explicit(&g_glyph_gen, 1, memory_order_relaxed);
}

static void set_active_controller_type(int type) {
    int prev = atomic_exchange_explicit(&g_active_controller_type, type, memory_order_relaxed);
    if (prev != type) {
        input_bump_glyph_gen();
    }
}

uint32_t input_glyph_gen(void) {
    return atomic_load_explicit(&g_glyph_gen, memory_order_relaxed);
}

const char *input_controller_type_name(int type) {
    switch (type) {
    case CTRL_KEYBOARD:    return "Keyboard";
    case CTRL_XBOX:        return "Xbox";
    case CTRL_PLAYSTATION: return "PlayStation";
    case CTRL_JOYCON:      return "Joy-Con";
    case CTRL_SWITCH_PRO:  return "Switch Pro";
    default:               return "Unknown";
    }
}

int input_effective_controller_type(void) {
    switch (g_settings.button_icons) {
    case ICONS_KEYBOARD:    return CTRL_KEYBOARD;
    case ICONS_XBOX:        return CTRL_XBOX;
    case ICONS_PLAYSTATION: return CTRL_PLAYSTATION;
    case ICONS_JOYCON:      return CTRL_JOYCON;
    case ICONS_SWITCH_PRO:  return CTRL_SWITCH_PRO;
    case ICONS_AUTO:
    default:
        return atomic_load_explicit(&g_active_controller_type, memory_order_relaxed);
    }
}

int input_classify_gamepad_ids(int real_type, int type, uint16_t vendor) {
    int t = (real_type != SDL_GAMEPAD_TYPE_UNKNOWN) ? real_type : type;
    switch (t) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return CTRL_PLAYSTATION;
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE:
        return CTRL_XBOX;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return CTRL_JOYCON;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        return CTRL_SWITCH_PRO;
    default:
        break;
    }
    switch (vendor) {
    case 0x054c: return CTRL_PLAYSTATION;
    case 0x045e: return CTRL_XBOX;
    case 0x057e: return CTRL_SWITCH_PRO;
    default:     return CTRL_XBOX;
    }
}

static int classify_gamepad(SDL_Gamepad *pad) {
    if (!pad) return CTRL_XBOX;
    return input_classify_gamepad_ids(
        (int)SDL_GetRealGamepadType(pad),
        (int)SDL_GetGamepadType(pad),
        SDL_GetGamepadVendor(pad));
}

static struct {
    int w, a, s, d;
    uint64_t buttons;
} g_kb;

static struct {
    SDL_Gamepad *pad;
    SDL_JoystickID id;
    uint64_t buttons;
    int32_t lx, ly, rx, ry;
    int zl, zr;
} g_pads[MAX_GAMEPADS];

static int g_pads_scanned;

static int32_t clamp_stick(int32_t v) {
    if (v > STICK_MAX) return STICK_MAX;
    if (v < -STICK_MAX) return -STICK_MAX;
    return v;
}

static int32_t norm_axis(Sint16 v, int negate) {
    int32_t val = (int32_t)v;
    if (negate) val = (val == -32768) ? STICK_MAX : -val;
    if (val > -STICK_DEADZONE && val < STICK_DEADZONE) return 0;
    return clamp_stick(val);
}

static void push_player_state(uint32_t player) {
    if (player >= MAX_GAMEPADS) return;
    uint64_t btns = g_pads[player].buttons;
    if (g_pads[player].zl) btns |= HID_BTN_ZL;
    if (g_pads[player].zr) btns |= HID_BTN_ZR;
    int32_t lx = g_pads[player].lx;
    int32_t ly = g_pads[player].ly;
    int32_t rx = g_pads[player].rx;
    int32_t ry = g_pads[player].ry;

    if (player == 0) {
        btns |= g_kb.buttons;
        int32_t klx = (g_kb.d ? STICK_MAX : 0) - (g_kb.a ? STICK_MAX : 0);
        int32_t kly = (g_kb.w ? STICK_MAX : 0) - (g_kb.s ? STICK_MAX : 0);
        if (klx) lx = klx;
        if (kly) ly = kly;
    }
    hid_host_set_state(player, btns, lx, ly, rx, ry);
}

static int find_pad_slot(SDL_JoystickID id) {
    for (int i = 0; i < MAX_GAMEPADS; i++) {
        if (g_pads[i].pad && g_pads[i].id == id) return i;
    }
    return -1;
}

static void open_gamepad(SDL_JoystickID id) {
    if (find_pad_slot(id) >= 0) return;
    for (int i = 0; i < MAX_GAMEPADS; i++) {
        if (!g_pads[i].pad) {
            SDL_Gamepad *pad = SDL_OpenGamepad(id);
            if (!pad) return;
            g_pads[i].pad = pad;
            g_pads[i].id = id;
            set_active_controller_type(classify_gamepad(pad));
            hid_host_set_connected((uint32_t)i, 1);
            push_player_state((uint32_t)i);
            return;
        }
    }
}

static void close_gamepad(SDL_JoystickID id) {
    int slot = find_pad_slot(id);
    if (slot < 0) return;
    SDL_CloseGamepad(g_pads[slot].pad);
    memset(&g_pads[slot], 0, sizeof g_pads[slot]);
    if (slot > 0) {
        hid_host_set_connected((uint32_t)slot, 0);
    } else {
        push_player_state(0);
        int next = -1;
        for (int i = 0; i < MAX_GAMEPADS; i++) {
            if (g_pads[i].pad) {
                next = i;
                break;
            }
        }
        set_active_controller_type(next >= 0 ? classify_gamepad(g_pads[next].pad) : CTRL_KEYBOARD);
    }
}

static void clear_keyboard(void) {
    memset(&g_kb, 0, sizeof g_kb);
    push_player_state(0);
}

void input_focus_update(SDL_Window *w) {
    if (!g_pads_scanned) {
        g_pads_scanned = 1;
        int count = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        if (ids) {
            for (int i = 0; i < count; i++) open_gamepad(ids[i]);
            SDL_free(ids);
        }
    }
    if (w && !(SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS)) {
        clear_keyboard();
    }
}

static uint64_t action_to_hid_btn(int action) {
    switch (action) {
    case KA_A:            return HID_BTN_A;
    case KA_B:            return HID_BTN_B;
    case KA_X:            return HID_BTN_X;
    case KA_Y:            return HID_BTN_Y;
    case KA_L:            return HID_BTN_L;
    case KA_R:            return HID_BTN_R;
    case KA_ZL:           return HID_BTN_ZL;
    case KA_ZR:           return HID_BTN_ZR;
    case KA_SL:           return HID_BTN_LEFT_SL | HID_BTN_RIGHT_SL;
    case KA_SR:           return HID_BTN_LEFT_SR | HID_BTN_RIGHT_SR;
    case KA_PLUS:         return HID_BTN_PLUS;
    case KA_MINUS:        return HID_BTN_MINUS;
    case KA_DPAD_UP:      return HID_BTN_UP;
    case KA_DPAD_DOWN:    return HID_BTN_DOWN;
    case KA_DPAD_LEFT:    return HID_BTN_LEFT;
    case KA_DPAD_RIGHT:   return HID_BTN_RIGHT;
    case KA_LSTICK_CLICK: return HID_BTN_STICK_L;
    case KA_RSTICK_CLICK: return HID_BTN_STICK_R;
    default:              return 0;
    }
}

static uint64_t map_gamepad_btn(Uint8 b) {
    int layout = g_settings.button_layout;
    int swap_ab = (layout == BUTTON_LAYOUT_XBOX || layout == BUTTON_LAYOUT_SWAP_AB);
    int swap_xy = (layout == BUTTON_LAYOUT_XBOX || layout == BUTTON_LAYOUT_SWAP_XY);
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH:          return swap_ab ? HID_BTN_B : HID_BTN_A;
    case SDL_GAMEPAD_BUTTON_EAST:           return swap_ab ? HID_BTN_A : HID_BTN_B;
    case SDL_GAMEPAD_BUTTON_WEST:           return swap_xy ? HID_BTN_X : HID_BTN_Y;
    case SDL_GAMEPAD_BUTTON_NORTH:          return swap_xy ? HID_BTN_Y : HID_BTN_X;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  return HID_BTN_L;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return HID_BTN_R;
    case SDL_GAMEPAD_BUTTON_START:          return HID_BTN_PLUS;
    case SDL_GAMEPAD_BUTTON_BACK:           return HID_BTN_MINUS;
    case SDL_GAMEPAD_BUTTON_DPAD_UP:        return HID_BTN_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:      return HID_BTN_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:      return HID_BTN_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:     return HID_BTN_RIGHT;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:     return HID_BTN_STICK_L;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:    return HID_BTN_STICK_R;
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1:   return HID_BTN_LEFT_SL;
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2:   return HID_BTN_LEFT_SR;
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1:  return HID_BTN_RIGHT_SR;
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2:  return HID_BTN_RIGHT_SL;
    default:                                return 0;
    }
}

void input_handle_event(const SDL_Event *e) {
    if (!e) return;
    switch (e->type) {
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        clear_keyboard();
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        if (e->key.repeat) break;
        int down = (e->type == SDL_EVENT_KEY_DOWN);
        int sc = (int)e->key.scancode;
        int matched = 0;
        for (int i = 0; i < KA_COUNT; i++) {
            if (g_settings.keybinds[i] == 0 || g_settings.keybinds[i] != sc) continue;
            matched = 1;
            switch (i) {
            case KA_LSTICK_UP:    g_kb.w = down; break;
            case KA_LSTICK_DOWN:  g_kb.s = down; break;
            case KA_LSTICK_LEFT:  g_kb.a = down; break;
            case KA_LSTICK_RIGHT: g_kb.d = down; break;
            default: {
                uint64_t bit = action_to_hid_btn(i);
                if (bit) {
                    if (down) g_kb.buttons |= bit;
                    else g_kb.buttons &= ~bit;
                }
                break;
            }
            }
        }
        if (matched && down) {
            set_active_controller_type(CTRL_KEYBOARD);
        }
        push_player_state(0);
        break;
    }
    case SDL_EVENT_GAMEPAD_ADDED:
        open_gamepad(e->gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        close_gamepad(e->gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        int slot = find_pad_slot(e->gbutton.which);
        if (slot < 0) break;
        if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            set_active_controller_type(classify_gamepad(g_pads[slot].pad));
        }
        uint64_t bit = map_gamepad_btn(e->gbutton.button);
        if (bit) {
            if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) g_pads[slot].buttons |= bit;
            else g_pads[slot].buttons &= ~bit;
            push_player_state((uint32_t)slot);
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int slot = find_pad_slot(e->gaxis.which);
        if (slot < 0) break;
        int active = 0;
        switch (e->gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX:
            g_pads[slot].lx = norm_axis(e->gaxis.value, 0);
            active = (g_pads[slot].lx != 0);
            break;
        case SDL_GAMEPAD_AXIS_LEFTY:
            g_pads[slot].ly = norm_axis(e->gaxis.value, 1);
            active = (g_pads[slot].ly != 0);
            break;
        case SDL_GAMEPAD_AXIS_RIGHTX:
            g_pads[slot].rx = norm_axis(e->gaxis.value, 0);
            active = (g_pads[slot].rx != 0);
            break;
        case SDL_GAMEPAD_AXIS_RIGHTY:
            g_pads[slot].ry = norm_axis(e->gaxis.value, 1);
            active = (g_pads[slot].ry != 0);
            break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
            g_pads[slot].zl = (e->gaxis.value > TRIGGER_THRESHOLD);
            active = g_pads[slot].zl;
            break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
            g_pads[slot].zr = (e->gaxis.value > TRIGGER_THRESHOLD);
            active = g_pads[slot].zr;
            break;
        default: break;
        }
        if (active) {
            set_active_controller_type(classify_gamepad(g_pads[slot].pad));
        }
        push_player_state((uint32_t)slot);
        break;
    }
    default:
        break;
    }
}
