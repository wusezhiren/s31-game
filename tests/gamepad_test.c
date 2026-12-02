#include "s31/gamepad.h"

#include <assert.h>
#include <string.h>

int main(void)
{
    s31_gamepad_state_t state;
    uint8_t report[11] = {3, 0, 8, 0, 0, 128, 128, 128, 128, 0, 0};

    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_report(report, sizeof(report), &state));
    assert(state.buttons == 0);

    report[2] = 4;
    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_report(report, sizeof(report), &state));
    assert(state.buttons == S31_BUTTON_DOWN);

    report[2] = 8;
    report[3] = 1;
    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_report(report, sizeof(report), &state));
    assert(state.buttons == S31_BUTTON_A);

    report[3] = (1u << 3) | (1u << 4);
    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_report(report, sizeof(report), &state));
    assert(state.buttons == (S31_BUTTON_X | S31_BUTTON_Y));

    /* 验证通用 HID 报告描述符解析器：标准 12 键 + Hat + 8位 X/Y 摇杆（无 Report ID） */
    static const uint8_t generic_desc[] = {
        0x05, 0x01,       /* Usage Page (Generic Desktop) */
        0x09, 0x05,       /* Usage (Game Pad) */
        0xa1, 0x01,       /* Collection (Application) */
        0x05, 0x09,       /*   Usage Page (Button) */
        0x19, 0x01,       /*   Usage Minimum (1) */
        0x29, 0x0c,       /*   Usage Maximum (12) */
        0x15, 0x00,       /*   Logical Minimum (0) */
        0x25, 0x01,       /*   Logical Maximum (1) */
        0x75, 0x01,       /*   Report Size (1) */
        0x95, 0x0c,       /*   Report Count (12) */
        0x81, 0x02,       /*   Input (Data, Var, Abs) */
        0x05, 0x01,       /*   Usage Page (Generic Desktop) */
        0x09, 0x39,       /*   Usage (Hat switch) */
        0x15, 0x00,       /*   Logical Minimum (0) */
        0x25, 0x07,       /*   Logical Maximum (7) */
        0x75, 0x04,       /*   Report Size (4) */
        0x95, 0x01,       /*   Report Count (1) */
        0x81, 0x42,       /*   Input (Data, Var, Abs, Null) */
        0x09, 0x30,       /*   Usage (X) */
        0x09, 0x31,       /*   Usage (Y) */
        0x15, 0x00,       /*   Logical Minimum (0) */
        0x26, 0xff, 0x00, /*   Logical Maximum (255) */
        0x75, 0x08,       /*   Report Size (8) */
        0x95, 0x02,       /*   Report Count (2) */
        0x81, 0x02,       /*   Input (Data, Var, Abs) */
        0xc0              /* End Collection */
    };
    s31_hid_gamepad_map_t map;
    assert(s31_gamepad_parse_hid_descriptor(generic_desc, sizeof(generic_desc), &map));
    assert(map.valid && !map.uses_report_id && map.report_count == 1);
    assert(map.reports[0].button_count == 12);
    assert(map.reports[0].hat.present && map.reports[0].axis_x.present && map.reports[0].axis_y.present);

    /* 按钮1(A)+按钮7(LB)+按钮8(RB)+按钮12(START) + Hat=2(右) + 摇杆居中 */
    uint8_t gen_report[4] = {0xc1, 0x28, 0x80, 0x80};
    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_with_map(&map, gen_report, sizeof(gen_report), &state));
    assert(state.buttons == (S31_BUTTON_A | S31_BUTTON_L | S31_BUTTON_R | S31_BUTTON_START | S31_BUTTON_RIGHT));

    /* 摇杆推向左上方，无按钮无 Hat */
    uint8_t stick_report[4] = {0x00, 0x80, 0x10, 0x10};
    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_with_map(&map, stick_report, sizeof(stick_report), &state));
    assert(state.buttons == (S31_BUTTON_LEFT | S31_BUTTON_UP));
    /* 十二键布局与十五键布局的 X/Y 槽位不同，分别验证。 */
    uint8_t xy_report[4] = {0x0c, 0x80, 0x80, 0x80};
    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_with_map(&map, xy_report, sizeof(xy_report), &state));
    assert(state.buttons == (S31_BUTTON_X | S31_BUTTON_Y));
    map.reports[0].button_count = 15;
    xy_report[0] = 0x18;
    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_with_map(&map, xy_report, sizeof(xy_report), &state));
    assert(state.buttons == (S31_BUTTON_X | S31_BUTTON_Y));
    xy_report[0] = 0x04;
    memset(&state, 0, sizeof(state));
    assert(s31_gamepad_decode_with_map(&map, xy_report, sizeof(xy_report), &state));
    assert(state.buttons == 0);
    return 0;
}
