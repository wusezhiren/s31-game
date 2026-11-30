#ifndef S31_GAMEPAD_H
#define S31_GAMEPAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"

typedef struct {
    s31_buttons_t buttons;
    int16_t left_x;
    int16_t left_y;
    int16_t right_x;
    int16_t right_y;
    uint8_t left_trigger;
    uint8_t right_trigger;
    bool connected;
} s31_gamepad_state_t;

typedef void (*s31_gamepad_callback_t)(const s31_gamepad_state_t *state, void *context);

#define S31_HID_MAX_REPORTS 4u
#define S31_HID_MAX_BUTTONS 20u

typedef struct {
    bool present;
    uint16_t bit_offset;
    uint8_t bit_size;
    int32_t logical_min;
    int32_t logical_max;
} s31_hid_field_t;

typedef struct {
    uint8_t report_id;
    uint16_t bit_length;
    s31_hid_field_t hat;
    s31_hid_field_t axis_x;
    s31_hid_field_t axis_y;
    s31_hid_field_t dpad_up;
    s31_hid_field_t dpad_down;
    s31_hid_field_t dpad_left;
    s31_hid_field_t dpad_right;
    s31_hid_field_t ac_back;
    s31_hid_field_t ac_home;
    uint8_t button_count;
    uint16_t button_bits[S31_HID_MAX_BUTTONS];
} s31_hid_report_layout_t;

typedef struct {
    bool valid;
    bool uses_report_id;
    uint8_t report_count;
    s31_hid_report_layout_t reports[S31_HID_MAX_REPORTS];
} s31_hid_gamepad_map_t;

bool s31_gamepad_parse_hid_descriptor(const uint8_t *desc, size_t length,
                                      s31_hid_gamepad_map_t *map);
bool s31_gamepad_decode_with_map(const s31_hid_gamepad_map_t *map,
                                 const uint8_t *report, size_t length,
                                 s31_gamepad_state_t *state);
bool s31_gamepad_decode_report(const uint8_t *report, size_t length,
                               s31_gamepad_state_t *state);
void s31_gamepad_set_callback(s31_gamepad_callback_t callback, void *context);
void s31_gamepad_publish(const s31_gamepad_state_t *state);

#endif
