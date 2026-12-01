#ifndef PAPERCUT_SERVICES_HID_H
#define PAPERCUT_SERVICES_HID_H

#include <stdint.h>

/* Standard nn::hid::NpadButton bit constants. */
#define HID_BTN_A        (1ull << 0)
#define HID_BTN_B        (1ull << 1)
#define HID_BTN_X        (1ull << 2)
#define HID_BTN_Y        (1ull << 3)
#define HID_BTN_STICK_L  (1ull << 4)
#define HID_BTN_STICK_R  (1ull << 5)
#define HID_BTN_L        (1ull << 6)
#define HID_BTN_R        (1ull << 7)
#define HID_BTN_ZL       (1ull << 8)
#define HID_BTN_ZR       (1ull << 9)
#define HID_BTN_PLUS     (1ull << 10)
#define HID_BTN_MINUS    (1ull << 11)
#define HID_BTN_LEFT     (1ull << 12)
#define HID_BTN_UP       (1ull << 13)
#define HID_BTN_RIGHT    (1ull << 14)
#define HID_BTN_DOWN     (1ull << 15)
#define HID_BTN_LEFT_SL  (1ull << 24)
#define HID_BTN_LEFT_SR  (1ull << 25)
#define HID_BTN_RIGHT_SL (1ull << 26)
#define HID_BTN_RIGHT_SR (1ull << 27)

void hid_host_set_state(uint32_t player, uint64_t buttons, int32_t lx, int32_t ly, int32_t rx, int32_t ry);
void hid_host_set_connected(uint32_t player, int connected);
int hid_script_eval(const char *spec, uint64_t frame, uint64_t *buttons_out,
                    int32_t *lx_out, int32_t *ly_out, int32_t *rx_out, int32_t *ry_out);
void input_frame(uint64_t frame);

#endif
