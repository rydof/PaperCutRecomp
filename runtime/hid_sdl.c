#include <SDL3/SDL.h>
#include <stdint.h>
#include <string.h>

#include "services/hid.h"

#define MAX_GAMEPADS 8
#define STICK_MAX 32767
#define STICK_DEADZONE 4000
#define TRIGGER_THRESHOLD 8000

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
    if (slot > 0) hid_host_set_connected((uint32_t)slot, 0);
    else push_player_state(0);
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

static uint64_t map_scancode_btn(SDL_Scancode sc) {
    switch (sc) {
    case SDL_SCANCODE_Z:
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_SPACE:     return HID_BTN_A;
    case SDL_SCANCODE_X:
    case SDL_SCANCODE_BACKSPACE: return HID_BTN_B;
    case SDL_SCANCODE_C:         return HID_BTN_X;
    case SDL_SCANCODE_V:         return HID_BTN_Y;
    case SDL_SCANCODE_Q:         return HID_BTN_L;
    case SDL_SCANCODE_E:         return HID_BTN_R;
    case SDL_SCANCODE_1:         return HID_BTN_ZL;
    case SDL_SCANCODE_3:         return HID_BTN_ZR;
    case SDL_SCANCODE_ESCAPE:
    case SDL_SCANCODE_TAB:       return HID_BTN_PLUS;
    case SDL_SCANCODE_M:         return HID_BTN_MINUS;
    case SDL_SCANCODE_UP:        return HID_BTN_UP;
    case SDL_SCANCODE_DOWN:      return HID_BTN_DOWN;
    case SDL_SCANCODE_LEFT:      return HID_BTN_LEFT;
    case SDL_SCANCODE_RIGHT:     return HID_BTN_RIGHT;
    default:                     return 0;
    }
}

static uint64_t map_gamepad_btn(Uint8 b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH:          return HID_BTN_A;
    case SDL_GAMEPAD_BUTTON_EAST:           return HID_BTN_B;
    case SDL_GAMEPAD_BUTTON_WEST:           return HID_BTN_Y;
    case SDL_GAMEPAD_BUTTON_NORTH:          return HID_BTN_X;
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
        switch (e->key.scancode) {
        case SDL_SCANCODE_W: g_kb.w = down; break;
        case SDL_SCANCODE_A: g_kb.a = down; break;
        case SDL_SCANCODE_S: g_kb.s = down; break;
        case SDL_SCANCODE_D: g_kb.d = down; break;
        default: {
            uint64_t bit = map_scancode_btn(e->key.scancode);
            if (bit) {
                if (down) g_kb.buttons |= bit;
                else g_kb.buttons &= ~bit;
            }
            break;
        }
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
        switch (e->gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX:  g_pads[slot].lx = norm_axis(e->gaxis.value, 0); break;
        case SDL_GAMEPAD_AXIS_LEFTY:  g_pads[slot].ly = norm_axis(e->gaxis.value, 1); break;
        case SDL_GAMEPAD_AXIS_RIGHTX: g_pads[slot].rx = norm_axis(e->gaxis.value, 0); break;
        case SDL_GAMEPAD_AXIS_RIGHTY: g_pads[slot].ry = norm_axis(e->gaxis.value, 1); break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:  g_pads[slot].zl = (e->gaxis.value > TRIGGER_THRESHOLD); break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: g_pads[slot].zr = (e->gaxis.value > TRIGGER_THRESHOLD); break;
        default: break;
        }
        push_player_state((uint32_t)slot);
        break;
    }
    default:
        break;
    }
}
