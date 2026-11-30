#include "s31/gamepad.h"

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_log_buffer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include "usb/hid_host.h"

static const char *TAG = "s31_usb_pad";
extern esp_err_t s31_betop_dual_init(void);
static unsigned report_log_count[8];
typedef struct {
    bool active;
    uint8_t addr;
    uint8_t iface;
    s31_buttons_t buttons;
    s31_hid_gamepad_map_t *map;
} interface_state_t;
static interface_state_t interfaces[8];

static interface_state_t *interface_slot(uint8_t addr, uint8_t iface, bool create)
{
    interface_state_t *free_slot = NULL;
    for (size_t i = 0; i < 8; ++i) {
        if (interfaces[i].active && interfaces[i].addr == addr && interfaces[i].iface == iface) return &interfaces[i];
        if (!interfaces[i].active && !free_slot) free_slot = &interfaces[i];
    }
    if (create && free_slot) { *free_slot = (interface_state_t){.active=true,.addr=addr,.iface=iface}; }
    return create ? free_slot : NULL;
}

static void publish_device(uint8_t addr)
{
    s31_gamepad_state_t state = {0};
    for (size_t i = 0; i < 8; ++i) if (interfaces[i].active && interfaces[i].addr == addr) {
        state.connected = true;
        state.buttons |= interfaces[i].buttons;
    }
    s31_gamepad_publish(&state);
}



static void usb_lib_task(void *arg)
{
    TaskHandle_t caller = (TaskHandle_t)arg;
    const usb_host_config_t config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LOWMED,
    };
    ESP_ERROR_CHECK(usb_host_install(&config));
    ESP_LOGI(TAG, "USB host ready; hubs and multiple HID devices enabled (dma_free=%u largest=%u)",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    xTaskNotifyGive(caller);
    for (;;) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
            ESP_ERROR_CHECK(usb_host_device_free_all());
    }
}

static void hid_interface_callback(hid_host_device_handle_t handle,
                                   hid_host_interface_event_t event, void *arg)
{
    (void)arg;
    hid_host_dev_params_t params;
    if (hid_host_device_get_params(handle, &params) != ESP_OK) return;
    if (event == HID_HOST_INTERFACE_EVENT_INPUT_REPORT) {
        uint8_t report[64];
        size_t length = 0;
        if (hid_host_device_get_raw_input_report_data(handle, report, sizeof(report), &length) == ESP_OK) {
            unsigned slot = params.iface_num < 8 ? params.iface_num : 7;
            if (report_log_count[slot]++ < 16) {
                ESP_LOGI(TAG, "HID report addr=%u iface=%u len=%u",
                         params.addr, params.iface_num, (unsigned)length);
                ESP_LOG_BUFFER_HEXDUMP(TAG, report, length, ESP_LOG_INFO);
            }
            s31_gamepad_state_t state = {.connected = true};
            interface_state_t *slot_state = interface_slot(params.addr, params.iface_num, true);
            bool decoded = false;
            if (slot_state && slot_state->map && slot_state->map->valid) {
                decoded = s31_gamepad_decode_with_map(slot_state->map, report, length, &state);
            }
            if (!decoded) {
                decoded = s31_gamepad_decode_report(report, length, &state);
            }
            if (decoded) {
                if (slot_state) slot_state->buttons = state.buttons;
                publish_device(params.addr);
            }
        }
    } else if (event == HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR) {
        ESP_LOGW(TAG, "HID transfer error addr=%u iface=%u", params.addr, params.iface_num);
    } else if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
        hid_host_device_close(handle);
        interface_state_t *slot_state = interface_slot(params.addr, params.iface_num, false);
        if (slot_state) {
            if (slot_state->map) heap_caps_free(slot_state->map);
            *slot_state = (interface_state_t){0};
        }
        publish_device(params.addr);
    }
}

static void hid_device_callback(hid_host_device_handle_t handle,
                                hid_host_driver_event_t event, void *arg)
{
    (void)arg;
    if (event != HID_HOST_DRIVER_EVENT_CONNECTED) return;
    hid_host_dev_params_t params;
    if (hid_host_device_get_params(handle, &params) != ESP_OK) return;
    if (params.proto == HID_PROTOCOL_KEYBOARD || params.proto == HID_PROTOCOL_MOUSE) return;
    hid_host_dev_info_t info = {0};
    esp_err_t info_error = hid_host_get_device_info(handle, &info);
    if (info_error == ESP_OK && info.VID == 0x20bc && info.PID == 0x507f) {
        ESP_LOGI(TAG, "BETOP interface %u delegated to dedicated driver", params.iface_num);
        return;
    }
    const hid_host_device_config_t config = {
        .callback = hid_interface_callback,
        .callback_arg = NULL,
    };
    /* 多接口手柄或 Hub 场景下端点/通道不足时记录警告并跳过该接口，避免整机重启 */
    esp_err_t err = hid_host_device_open(handle, &config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB HID open failed addr=%u iface=%u VID=%04x PID=%04x: %s",
                 params.addr, params.iface_num, info.VID, info.PID, esp_err_to_name(err));
        return;
    }
    if (params.sub_class == HID_SUBCLASS_BOOT_INTERFACE) {
        err = hid_class_request_set_protocol(handle, HID_REPORT_PROTOCOL_REPORT);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "USB HID set_protocol failed addr=%u iface=%u: %s",
                     params.addr, params.iface_num, esp_err_to_name(err));
        }
    }
    /* 先在启动中断传输前读取并解析 HID 报告描述符，映射表放在 PSRAM 节省内部 DMA RAM */
    size_t desc_len = 0;
    const uint8_t *desc = hid_host_get_report_descriptor(handle, &desc_len);
    interface_state_t *slot_state = interface_slot(params.addr, params.iface_num, true);
    if (desc && desc_len && slot_state) {
        if (!slot_state->map) {
            slot_state->map = heap_caps_calloc(1, sizeof(*slot_state->map),
                                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        }
        if (slot_state->map && s31_gamepad_parse_hid_descriptor(desc, desc_len, slot_state->map)) {
            const s31_hid_report_layout_t *r0 = &slot_state->map->reports[0];
            ESP_LOGI(TAG, "USB HID map addr=%u iface=%u desc=%u reports=%u id=%u hat=%u xy=%u/%u btns=%u",
                     params.addr, params.iface_num, (unsigned)desc_len,
                     slot_state->map->report_count, slot_state->map->uses_report_id ? 1u : 0u,
                     r0->hat.present ? 1u : 0u, r0->axis_x.present ? 1u : 0u,
                     r0->axis_y.present ? 1u : 0u, r0->button_count);
        }
    }
    err = hid_host_device_start(handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB HID start failed addr=%u iface=%u: %s",
                 params.addr, params.iface_num, esp_err_to_name(err));
        hid_host_device_close(handle);
        return;
    }
    ESP_LOGI(TAG, "USB HID connected addr=%u iface=%u subclass=%u proto=%u VID=%04x PID=%04x info=%s",
             params.addr, params.iface_num, params.sub_class, params.proto,
             info.VID, info.PID, esp_err_to_name(info_error));
}

esp_err_t s31_usb_gamepad_init(void)
{
    TaskHandle_t caller = xTaskGetCurrentTaskHandle();
    /* USB 事件任务栈放入 PSRAM，为 USB-DWC 硬件保留内部 DMA RAM */
    if (xTaskCreatePinnedToCoreWithCaps(usb_lib_task, "usb_events", 4096, caller, 2, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        return ESP_ERR_NO_MEM;
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000)) == 0) return ESP_ERR_TIMEOUT;
    esp_err_t err = s31_betop_dual_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "BETOP dedicated driver unavailable: %s", esp_err_to_name(err));
    }
    const hid_host_driver_config_t config = {
        .create_background_task = true,
        .task_priority = 5,
        .stack_size = 4096,
        .core_id = 0,
        .callback = hid_device_callback,
        .callback_arg = NULL,
    };
    return hid_host_install(&config);
}
