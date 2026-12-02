#include "s31/gamepad.h"

#include <string.h>

static s31_gamepad_callback_t callback;
static void *callback_context;

typedef struct {
    uint16_t usage_page;
    int32_t logical_min;
    int32_t logical_max;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t report_id;
} hid_global_state_t;

static uint32_t hid_item_u32(const uint8_t *data, uint8_t size)
{
    uint32_t v = 0;
    for (uint8_t i = 0; i < size; ++i) v |= ((uint32_t)data[i]) << (8u * i);
    return v;
}

static int32_t hid_item_s32(const uint8_t *data, uint8_t size)
{
    uint32_t v = hid_item_u32(data, size);
    if (size == 1 && (v & 0x80u)) v |= 0xffffff00u;
    else if (size == 2 && (v & 0x8000u)) v |= 0xffff0000u;
    return (int32_t)v;
}

static s31_hid_report_layout_t *find_or_add_report(s31_hid_gamepad_map_t *map, uint8_t report_id)
{
    for (uint8_t i = 0; i < map->report_count; ++i) {
        if (map->reports[i].report_id == report_id) return &map->reports[i];
    }
    if (map->report_count >= S31_HID_MAX_REPORTS) return NULL;
    s31_hid_report_layout_t *layout = &map->reports[map->report_count++];
    memset(layout, 0, sizeof(*layout));
    layout->report_id = report_id;
    return layout;
}

static void record_hid_field(s31_hid_field_t *field, uint16_t bit_offset, uint8_t bit_size,
                             int32_t logical_min, int32_t logical_max)
{
    if (field->present) return;
    field->present = true;
    field->bit_offset = bit_offset;
    field->bit_size = bit_size;
    field->logical_min = logical_min;
    field->logical_max = logical_max;
}

/* 解析标准 USB HID Report Descriptor，提取所有 Input 报告的十字键、摇杆与按键位偏移 */
bool s31_gamepad_parse_hid_descriptor(const uint8_t *desc, size_t length,
                                      s31_hid_gamepad_map_t *map)
{
    if (!desc || !length || !map) return false;
    memset(map, 0, sizeof(*map));

    hid_global_state_t global = {0};
    hid_global_state_t stack[4];
    uint8_t stack_depth = 0;

    uint32_t usages[32];
    uint8_t usage_count = 0;
    uint32_t usage_min = 0;
    uint32_t usage_max = 0;
    bool has_usage_range = false;

    size_t i = 0;
    while (i < length) {
        uint8_t prefix = desc[i++];
        if (prefix == 0xfeu) {
            /* Long Item：跳过数据长度与标签 */
            if (i + 1 >= length) break;
            uint8_t data_len = desc[i];
            i += 2u + data_len;
            continue;
        }
        uint8_t size_code = prefix & 0x03u;
        uint8_t item_size = size_code == 3u ? 4u : size_code;
        uint8_t item_type = (prefix >> 2) & 0x03u;
        uint8_t item_tag = (prefix >> 4) & 0x0fu;
        if (i + item_size > length) break;
        const uint8_t *item_data = &desc[i];
        i += item_size;

        if (item_type == 1u) {
            /* Global Item */
            switch (item_tag) {
            case 0x0u: global.usage_page = (uint16_t)hid_item_u32(item_data, item_size); break;
            case 0x1u: global.logical_min = hid_item_s32(item_data, item_size); break;
            case 0x2u: global.logical_max = hid_item_s32(item_data, item_size); break;
            case 0x7u: global.report_size = hid_item_u32(item_data, item_size); break;
            case 0x8u:
                global.report_id = (uint8_t)hid_item_u32(item_data, item_size);
                if (global.report_id != 0) map->uses_report_id = true;
                break;
            case 0x9u: global.report_count = hid_item_u32(item_data, item_size); break;
            case 0xau:
                if (stack_depth < 4u) stack[stack_depth++] = global;
                break;
            case 0xbu:
                if (stack_depth > 0u) global = stack[--stack_depth];
                break;
            default: break;
            }
        } else if (item_type == 2u) {
            /* Local Item */
            uint32_t u = hid_item_u32(item_data, item_size);
            if (item_size <= 2u) u |= ((uint32_t)global.usage_page << 16);
            switch (item_tag) {
            case 0x0u:
                if (usage_count < 32u) usages[usage_count++] = u;
                break;
            case 0x1u:
                usage_min = u;
                has_usage_range = true;
                break;
            case 0x2u:
                usage_max = u;
                has_usage_range = true;
                break;
            default: break;
            }
        } else if (item_type == 0u) {
            /* Main Item */
            if (item_tag == 0x8u) {
                /* Input Item */
                uint32_t flags = hid_item_u32(item_data, item_size);
                bool is_const = (flags & 0x01u) != 0;
                bool is_var = (flags & 0x02u) != 0;
                s31_hid_report_layout_t *layout = find_or_add_report(map, global.report_id);
                if (layout && global.report_size > 0 && global.report_size <= 32u && global.report_count > 0) {
                    uint16_t bit_off = layout->bit_length;
                    if (!is_const && is_var) {
                        for (uint32_t n = 0; n < global.report_count; ++n) {
                            uint32_t full_usage = 0;
                            if (usage_count > 0) {
                                full_usage = usages[n < usage_count ? n : (uint32_t)(usage_count - 1u)];
                            } else if (has_usage_range) {
                                uint32_t candidate = usage_min + n;
                                full_usage = candidate <= usage_max ? candidate : usage_max;
                            }
                            uint16_t page = (uint16_t)(full_usage >> 16);
                            uint16_t uid = (uint16_t)(full_usage & 0xffffu);
                            if (page == 0x01u) {
                                /* Generic Desktop: X/Y/Hat/D-Pad */
                                if (uid == 0x30u) {
                                    record_hid_field(&layout->axis_x, bit_off, (uint8_t)global.report_size,
                                                     global.logical_min, global.logical_max);
                                } else if (uid == 0x31u) {
                                    record_hid_field(&layout->axis_y, bit_off, (uint8_t)global.report_size,
                                                     global.logical_min, global.logical_max);
                                } else if (uid == 0x39u) {
                                    record_hid_field(&layout->hat, bit_off, (uint8_t)global.report_size,
                                                     global.logical_min, global.logical_max);
                                } else if (uid == 0x90u) {
                                    record_hid_field(&layout->dpad_up, bit_off, (uint8_t)global.report_size, 0, 1);
                                } else if (uid == 0x91u) {
                                    record_hid_field(&layout->dpad_down, bit_off, (uint8_t)global.report_size, 0, 1);
                                } else if (uid == 0x92u) {
                                    record_hid_field(&layout->dpad_right, bit_off, (uint8_t)global.report_size, 0, 1);
                                } else if (uid == 0x93u) {
                                    record_hid_field(&layout->dpad_left, bit_off, (uint8_t)global.report_size, 0, 1);
                                }
                            } else if (page == 0x09u && uid >= 1u && uid <= S31_HID_MAX_BUTTONS) {
                                /* Button Page: 按 1-based 编号存入对应槽位 */
                                uint8_t idx = (uint8_t)(uid - 1u);
                                layout->button_bits[idx] = (uint16_t)(bit_off + 1u);
                                if (uid > layout->button_count) layout->button_count = (uint8_t)uid;
                            } else if (page == 0x0cu) {
                                /* Consumer Page: 兼容安卓/BFM 手柄的 Back/Home 键 */
                                if (uid == 0x224u) {
                                    record_hid_field(&layout->ac_back, bit_off, (uint8_t)global.report_size, 0, 1);
                                } else if (uid == 0x223u) {
                                    record_hid_field(&layout->ac_home, bit_off, (uint8_t)global.report_size, 0, 1);
                                }
                            }
                            bit_off = (uint16_t)(bit_off + global.report_size);
                        }
                    } else {
                        bit_off = (uint16_t)(bit_off + global.report_size * global.report_count);
                    }
                    layout->bit_length = bit_off;
                }
            }
            /* 每个 Main Item 结束后清空 Local 状态 */
            usage_count = 0;
            usage_min = 0;
            usage_max = 0;
            has_usage_range = false;
        }
    }

    for (uint8_t r = 0; r < map->report_count; ++r) {
        const s31_hid_report_layout_t *l = &map->reports[r];
        if (l->button_count > 0 || l->hat.present || l->axis_x.present || l->axis_y.present || l->dpad_up.present) {
            map->valid = true;
            break;
        }
    }
    return map->valid;
}

static uint32_t read_bits_u32(const uint8_t *buf, size_t len, uint16_t bit_offset, uint8_t bit_size)
{
    if (!buf || !bit_size || bit_size > 32u) return 0;
    if (((size_t)bit_offset + bit_size + 7u) / 8u > len) return 0;
    uint32_t val = 0;
    for (uint8_t b = 0; b < bit_size; ++b) {
        size_t pos = (size_t)bit_offset + b;
        if ((buf[pos >> 3] >> (pos & 7u)) & 1u) {
            val |= (1u << b);
        }
    }
    return val;
}

static int32_t read_field_value(const uint8_t *buf, size_t len, const s31_hid_field_t *f)
{
    uint32_t raw = read_bits_u32(buf, len, f->bit_offset, f->bit_size);
    if (f->logical_min < 0 && f->bit_size < 32u) {
        uint32_t sign = 1u << (f->bit_size - 1u);
        if (raw & sign) {
            raw |= (~0u << f->bit_size);
        }
        return (int32_t)raw;
    }
    return (int32_t)raw;
}

static bool read_button_idx(const s31_hid_report_layout_t *layout, const uint8_t *buf, size_t len, uint8_t idx)
{
    if (idx >= S31_HID_MAX_BUTTONS || layout->button_bits[idx] == 0) return false;
    return read_bits_u32(buf, len, (uint16_t)(layout->button_bits[idx] - 1u), 1u) != 0;
}

/* 基于解析好的 HID 布局通用解码任意标准手柄报告 */
bool s31_gamepad_decode_with_map(const s31_hid_gamepad_map_t *map,
                                 const uint8_t *report, size_t length,
                                 s31_gamepad_state_t *state)
{
    if (!map || !map->valid || !report || !length || !state) return false;

    const uint8_t *payload = report;
    size_t payload_len = length;
    uint8_t report_id = 0;
    if (map->uses_report_id) {
        report_id = report[0];
        payload = report + 1;
        payload_len = length - 1;
    }

    const s31_hid_report_layout_t *layout = NULL;
    for (uint8_t i = 0; i < map->report_count; ++i) {
        if (map->reports[i].report_id == report_id) {
            layout = &map->reports[i];
            break;
        }
    }
    if (!layout) return false;
    if (!layout->button_count && !layout->hat.present && !layout->axis_x.present &&
        !layout->axis_y.present && !layout->dpad_up.present && !layout->ac_back.present) {
        return false;
    }

    state->buttons = 0;
    state->connected = true;

    /* 1. 十字方向键（Hat Switch，兼容 0..7 与 1..8 两种规范） */
    if (layout->hat.present) {
        int32_t hat = read_field_value(payload, payload_len, &layout->hat) - layout->hat.logical_min;
        int32_t span = layout->hat.logical_max - layout->hat.logical_min;
        if (span == 7 && hat >= 0 && hat <= 7) {
            if (hat == 0 || hat == 1 || hat == 7) state->buttons |= S31_BUTTON_UP;
            if (hat == 1 || hat == 2 || hat == 3) state->buttons |= S31_BUTTON_RIGHT;
            if (hat == 3 || hat == 4 || hat == 5) state->buttons |= S31_BUTTON_DOWN;
            if (hat == 5 || hat == 6 || hat == 7) state->buttons |= S31_BUTTON_LEFT;
        } else if (span == 3 && hat >= 0 && hat <= 3) {
            if (hat == 0) state->buttons |= S31_BUTTON_UP;
            if (hat == 1) state->buttons |= S31_BUTTON_RIGHT;
            if (hat == 2) state->buttons |= S31_BUTTON_DOWN;
            if (hat == 3) state->buttons |= S31_BUTTON_LEFT;
        }
    }

    /* 2. 独立 D-Pad 按钮（部分手柄直接上报 0x90..0x93） */
    if (layout->dpad_up.present && read_field_value(payload, payload_len, &layout->dpad_up))
        state->buttons |= S31_BUTTON_UP;
    if (layout->dpad_down.present && read_field_value(payload, payload_len, &layout->dpad_down))
        state->buttons |= S31_BUTTON_DOWN;
    if (layout->dpad_left.present && read_field_value(payload, payload_len, &layout->dpad_left))
        state->buttons |= S31_BUTTON_LEFT;
    if (layout->dpad_right.present && read_field_value(payload, payload_len, &layout->dpad_right))
        state->buttons |= S31_BUTTON_RIGHT;

    /* 3. 左摇杆 X/Y 轴映射方向键（带 45% 死区，兼容 8/10/12/16-bit 及有符号/无符号轴） */
    if (layout->axis_x.present && layout->axis_x.logical_max > layout->axis_x.logical_min) {
        int32_t v = read_field_value(payload, payload_len, &layout->axis_x);
        int32_t mid = (layout->axis_x.logical_min + layout->axis_x.logical_max) / 2;
        int32_t half = (layout->axis_x.logical_max - layout->axis_x.logical_min) / 2;
        int32_t dead = (half * 45) / 100;
        if (half > 0) {
            state->left_x = (int16_t)(((v - mid) * 32767) / half);
            if (v - mid < -dead) state->buttons |= S31_BUTTON_LEFT;
            else if (v - mid > dead) state->buttons |= S31_BUTTON_RIGHT;
        }
    }
    if (layout->axis_y.present && layout->axis_y.logical_max > layout->axis_y.logical_min) {
        int32_t v = read_field_value(payload, payload_len, &layout->axis_y);
        int32_t mid = (layout->axis_y.logical_min + layout->axis_y.logical_max) / 2;
        int32_t half = (layout->axis_y.logical_max - layout->axis_y.logical_min) / 2;
        int32_t dead = (half * 45) / 100;
        if (half > 0) {
            state->left_y = (int16_t)(((v - mid) * 32767) / half);
            if (v - mid < -dead) state->buttons |= S31_BUTTON_UP;
            else if (v - mid > dead) state->buttons |= S31_BUTTON_DOWN;
        }
    }

    /* 4. 通用按键映射：自动区分 Android/现代 12+ 键布局与经典 8~10 键 DInput 布局 */
    if (read_button_idx(layout, payload, payload_len, 0)) state->buttons |= S31_BUTTON_A;
    if (read_button_idx(layout, payload, payload_len, 1)) state->buttons |= S31_BUTTON_B;
    if (layout->button_count >= 15u) {
        if (read_button_idx(layout, payload, payload_len, 3)) state->buttons |= S31_BUTTON_X;
        if (read_button_idx(layout, payload, payload_len, 4)) state->buttons |= S31_BUTTON_Y;
    } else {
        if (read_button_idx(layout, payload, payload_len, 2)) state->buttons |= S31_BUTTON_X;
        if (read_button_idx(layout, payload, payload_len, 3)) state->buttons |= S31_BUTTON_Y;
    }
    if (layout->button_count >= 12u) {
        /* 现代/Android/BFM 标准布局：Btn7/8=LB/RB, Btn11/12=SELECT/START */
        if (read_button_idx(layout, payload, payload_len, 6)) state->buttons |= S31_BUTTON_L;
        if (read_button_idx(layout, payload, payload_len, 7)) state->buttons |= S31_BUTTON_R;
        if (read_button_idx(layout, payload, payload_len, 10)) state->buttons |= S31_BUTTON_SELECT;
        if (read_button_idx(layout, payload, payload_len, 11)) state->buttons |= S31_BUTTON_START;
    } else {
        /* 经典 8~10 键 USB 复古/DInput 手柄：Btn5/6=LB/RB, Btn7/9=SELECT, Btn8/10=START */
        if (read_button_idx(layout, payload, payload_len, 4)) state->buttons |= S31_BUTTON_L;
        if (read_button_idx(layout, payload, payload_len, 5)) state->buttons |= S31_BUTTON_R;
        if (read_button_idx(layout, payload, payload_len, 6) ||
            read_button_idx(layout, payload, payload_len, 8)) state->buttons |= S31_BUTTON_SELECT;
        if (read_button_idx(layout, payload, payload_len, 7) ||
            read_button_idx(layout, payload, payload_len, 9)) state->buttons |= S31_BUTTON_START;
    }
    if (layout->ac_back.present && read_field_value(payload, payload_len, &layout->ac_back))
        state->buttons |= S31_BUTTON_SELECT;

    return true;
}

void s31_gamepad_set_callback(s31_gamepad_callback_t cb, void *context)
{
    callback = cb;
    callback_context = context;
}

void s31_gamepad_publish(const s31_gamepad_state_t *state)
{
    if (callback && state) callback(state, callback_context);
}

bool s31_gamepad_decode_report(const uint8_t *report, size_t length,
                               s31_gamepad_state_t *state)
{
    /* Common 8-byte HID gamepad layout used by many Xbox-compatible pads:
     * buttons[0:2], axes[2:6], triggers[6:8]. Device-specific reports are
     * intentionally not guessed here; the HID descriptor should select a
     * mapper before enabling a production whitelist. */
    if (!report || !state || length < 4) return false;
    if (report[0] == 3 && length >= 11) {
        uint8_t hat = report[2] & 0x0f;
        uint16_t buttons = (uint16_t)report[3] | ((uint16_t)report[4] << 8);
        state->buttons = 0;
        if (hat == 0 || hat == 1 || hat == 7) state->buttons |= S31_BUTTON_UP;
        if (hat == 1 || hat == 2 || hat == 3) state->buttons |= S31_BUTTON_RIGHT;
        if (hat == 3 || hat == 4 || hat == 5) state->buttons |= S31_BUTTON_DOWN;
        if (hat == 5 || hat == 6 || hat == 7) state->buttons |= S31_BUTTON_LEFT;
        if (buttons & (1u << 0)) state->buttons |= S31_BUTTON_A;
        if (buttons & (1u << 1)) state->buttons |= S31_BUTTON_B;
        if (buttons & (1u << 3)) state->buttons |= S31_BUTTON_X;
        if (buttons & (1u << 4)) state->buttons |= S31_BUTTON_Y;
        if (buttons & (1u << 6)) state->buttons |= S31_BUTTON_L;
        if (buttons & (1u << 7)) state->buttons |= S31_BUTTON_R;
        if (buttons & (1u << 10)) state->buttons |= S31_BUTTON_SELECT;
        if (buttons & (1u << 11)) state->buttons |= S31_BUTTON_START;
        state->left_x = ((int16_t)report[5] - 128) * 256;
        state->left_y = ((int16_t)report[6] - 128) * 256;
        state->right_x = ((int16_t)report[7] - 128) * 256;
        state->right_y = ((int16_t)report[8] - 128) * 256;
        state->left_trigger = report[9];
        state->right_trigger = report[10];
        return true;
    }
    size_t offset = length >= 9 && report[0] > 0 && report[0] < 16 ? 1 : 0;
    if (length - offset < 4) return false;
    report += offset;
    length -= offset;
    state->buttons = 0;
    if (report[0] & 0x01) state->buttons |= S31_BUTTON_A;
    if (report[0] & 0x02) state->buttons |= S31_BUTTON_B;
    if (report[0] & 0x04) state->buttons |= S31_BUTTON_SELECT;
    if (report[0] & 0x08) state->buttons |= S31_BUTTON_START;
    if (report[0] & 0x10) state->buttons |= S31_BUTTON_UP;
    if (report[0] & 0x20) state->buttons |= S31_BUTTON_DOWN;
    if (report[0] & 0x40) state->buttons |= S31_BUTTON_LEFT;
    if (report[0] & 0x80) state->buttons |= S31_BUTTON_RIGHT;
    if (length >= 8) {
        state->left_x = (int16_t)((uint16_t)report[2] | ((uint16_t)report[3] << 8));
        state->left_y = (int16_t)((uint16_t)report[4] | ((uint16_t)report[5] << 8));
        state->left_trigger = report[6];
        state->right_trigger = report[7];
    }
    return true;
}
