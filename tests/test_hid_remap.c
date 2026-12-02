#include <SDL3/SDL.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "compat/settings.h"
#include "rt.h"
#include "services/hid.h"

void input_handle_event(const SDL_Event *e);

static uint64_t g_last_buttons;
static int32_t g_last_lx, g_last_ly, g_last_rx, g_last_ry;

void hid_host_set_state(uint32_t player, uint64_t buttons, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    if (player == 0) {
        g_last_buttons = buttons;
        g_last_lx = lx;
        g_last_ly = ly;
        g_last_rx = rx;
        g_last_ry = ry;
    }
}

void hid_host_set_connected(uint32_t player, int connected) {
    (void)player;
    (void)connected;
}

static void send_key(SDL_Scancode sc, int down) {
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = sc;
    e.key.repeat = false;
    input_handle_event(&e);
}

static void test_default_keybinds(void) {
    settings_default_keybinds(g_settings.keybinds);
    assert(g_settings.keybinds[KA_A] == SDL_SCANCODE_Z);
    assert(g_settings.keybinds[KA_B] == SDL_SCANCODE_X);
    assert(g_settings.keybinds[KA_X] == SDL_SCANCODE_C);
    assert(g_settings.keybinds[KA_Y] == SDL_SCANCODE_V);
    assert(g_settings.keybinds[KA_L] == SDL_SCANCODE_Q);
    assert(g_settings.keybinds[KA_R] == SDL_SCANCODE_E);
    assert(g_settings.keybinds[KA_ZL] == SDL_SCANCODE_1);
    assert(g_settings.keybinds[KA_ZR] == SDL_SCANCODE_3);
    assert(g_settings.keybinds[KA_PLUS] == SDL_SCANCODE_ESCAPE);
    assert(g_settings.keybinds[KA_MINUS] == SDL_SCANCODE_M);
    assert(g_settings.keybinds[KA_DPAD_UP] == SDL_SCANCODE_UP);
    assert(g_settings.keybinds[KA_DPAD_DOWN] == SDL_SCANCODE_DOWN);
    assert(g_settings.keybinds[KA_DPAD_LEFT] == SDL_SCANCODE_LEFT);
    assert(g_settings.keybinds[KA_DPAD_RIGHT] == SDL_SCANCODE_RIGHT);
    assert(g_settings.keybinds[KA_LSTICK_UP] == SDL_SCANCODE_W);
    assert(g_settings.keybinds[KA_LSTICK_DOWN] == SDL_SCANCODE_S);
    assert(g_settings.keybinds[KA_LSTICK_LEFT] == SDL_SCANCODE_A);
    assert(g_settings.keybinds[KA_LSTICK_RIGHT] == SDL_SCANCODE_D);
}

static void test_custom_remap(void) {
    settings_default_keybinds(g_settings.keybinds);
    g_settings.keybinds[KA_A] = SDL_SCANCODE_SPACE;
    g_settings.keybinds[KA_LSTICK_UP] = SDL_SCANCODE_I;

    // Old keys should no longer trigger A or LStick Up
    send_key(SDL_SCANCODE_Z, 1);
    assert((g_last_buttons & HID_BTN_A) == 0);
    send_key(SDL_SCANCODE_Z, 0);

    send_key(SDL_SCANCODE_W, 1);
    assert(g_last_ly == 0);
    send_key(SDL_SCANCODE_W, 0);

    // New keys should trigger A and LStick Up
    send_key(SDL_SCANCODE_SPACE, 1);
    assert((g_last_buttons & HID_BTN_A) != 0);
    send_key(SDL_SCANCODE_SPACE, 0);
    assert((g_last_buttons & HID_BTN_A) == 0);

    send_key(SDL_SCANCODE_I, 1);
    assert(g_last_ly == 32767);
    send_key(SDL_SCANCODE_I, 0);
    assert(g_last_ly == 0);
}

static void test_controller_classification(void) {
    assert(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_PS5, SDL_GAMEPAD_TYPE_UNKNOWN, 0) == CTRL_PLAYSTATION);
    assert(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_XBOXONE, SDL_GAMEPAD_TYPE_UNKNOWN, 0) == CTRL_XBOX);
    assert(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR, SDL_GAMEPAD_TYPE_UNKNOWN, 0) == CTRL_JOYCON);
    assert(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, SDL_GAMEPAD_TYPE_UNKNOWN, 0) == CTRL_SWITCH_PRO);

    // Fallback to vendor ID when type is unknown
    assert(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_UNKNOWN, 0x054c) == CTRL_PLAYSTATION);
    assert(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_UNKNOWN, 0x045e) == CTRL_XBOX);
    assert(input_classify_gamepad_ids(SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_UNKNOWN, 0x057e) == CTRL_SWITCH_PRO);
}

static void test_effective_controller_type(void) {
    settings_default_keybinds(g_settings.keybinds);
    g_settings.button_icons = ICONS_AUTO;
    send_key(SDL_SCANCODE_Z, 1);
    send_key(SDL_SCANCODE_Z, 0);
    assert(input_effective_controller_type() == CTRL_KEYBOARD);

    g_settings.button_icons = ICONS_XBOX;
    assert(input_effective_controller_type() == CTRL_XBOX);
    g_settings.button_icons = ICONS_PLAYSTATION;
    assert(input_effective_controller_type() == CTRL_PLAYSTATION);
    g_settings.button_icons = ICONS_JOYCON;
    assert(input_effective_controller_type() == CTRL_JOYCON);
    g_settings.button_icons = ICONS_SWITCH_PRO;
    assert(input_effective_controller_type() == CTRL_SWITCH_PRO);
    g_settings.button_icons = ICONS_KEYBOARD;
    assert(input_effective_controller_type() == CTRL_KEYBOARD);

    assert(strcmp(input_controller_type_name(CTRL_KEYBOARD), "Keyboard") == 0);
    assert(strcmp(input_controller_type_name(CTRL_SWITCH_PRO), "Switch Pro") == 0);

    uint32_t gen = input_glyph_gen();
    input_bump_glyph_gen();
    assert(input_glyph_gen() == gen + 1);
}

int main(void) {
    test_default_keybinds();
    test_custom_remap();
    test_controller_classification();
    test_effective_controller_type();
    printf("test_hid_remap: all tests passed\n");
    return 0;
}
