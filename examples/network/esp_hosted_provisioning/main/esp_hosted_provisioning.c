/**
 * @file esp_hosted_provisioning.c
 * @author Wireless-Tag
 * @brief 通过板载 ESP-Hosted 协处理器配网，长按 BOOT 可保留凭据并重启进入配网。
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_ESP_HOSTED) || !defined(CONFIG_WT_BSP_ENABLE_BUTTON)
#error "Select a board with ESP-Hosted and enable the ESP-Hosted and button features. See README.md."
#endif

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "wt_bsp.h"
#include "wt_bsp_button.h"
#include "wt_bsp_esp_hosted.h"
#include "wt_wifi_provisioning_port.h"

/* ==================== [Defines] =========================================== */

#define DEFAULT_DEVICE_NAME "wt-p4c61"
#define POLL_INTERVAL_MS 10
#define BOOT_RELEASE_GUARD_MS 50
#define MICROSECONDS_PER_SECOND 1000000LL

/* ==================== [Typedefs] =========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t read_radio_version(char *output, size_t capacity);
static void poll_setup_button(wt_bsp_button_t button);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wifi_provision";
static wt_wifi_provisioning_obj_t s_provisioning;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    /* BSP 建立 Hosted 链路时需要默认事件循环。 */
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(wt_bsp_init());

    wt_bsp_board_t board = wt_bsp_get_board();
    wt_bsp_button_t button = wt_bsp_get_handle(WT_BSP_DEVICE_BUTTON);
    wt_bsp_esp_hosted_t hosted = wt_bsp_get_handle(WT_BSP_DEVICE_ESP_HOSTED);
    ESP_ERROR_CHECK(button == NULL || hosted == NULL ? ESP_ERR_NOT_FOUND : ESP_OK);
    wt_bsp_button_config_t button_config;
    ESP_ERROR_CHECK(wt_bsp_button_get_config(button, &button_config));

    const wt_wifi_provisioning_config_t config = {
        .board_name = wt_bsp_board_get_name(board),
        .board_version = wt_bsp_board_get_version_str(board),
        .device_name = DEFAULT_DEVICE_NAME,
        .ap_ssid = CONFIG_WT_WIFI_PROV_EXAMPLE_HOTSPOT_NAME,
        .ap_password = CONFIG_WT_WIFI_PROV_EXAMPLE_HOTSPOT_PASSWORD,
        .reset_gpio = button_config.gpio_num,
        .radio_name = wt_bsp_esp_hosted_get_coprocessor_name(hosted),
        .hosted_version = wt_bsp_esp_hosted_get_host_version(),
        .read_radio_version = read_radio_version,
    };

    ESP_ERROR_CHECK(wt_wifi_provisioning_start(&s_provisioning, &config));
    ESP_LOGI(TAG, "Wi-Fi provisioning ready on %s, reset button GPIO%d",
             config.board_name, config.reset_gpio);
    poll_setup_button(button);
}

/* ==================== [Static Functions] ================================== */

static esp_err_t read_radio_version(char *output, size_t capacity)
{
    wt_bsp_esp_hosted_t hosted = wt_bsp_get_handle(WT_BSP_DEVICE_ESP_HOSTED);
    return wt_bsp_esp_hosted_get_coprocessor_version(hosted, output, capacity);
}

static void poll_setup_button(wt_bsp_button_t button)
{
    int64_t pressed_at = 0;
    bool was_pressed = false;
    bool setup_requested = false;
    bool released_after_boot = false;

    /* 首次读取前留出去抖时间，使启动时已按住的 BOOT 能被识别。 */
    vTaskDelay(pdMS_TO_TICKS(BOOT_RELEASE_GUARD_MS));
    while (true) {
        wt_bsp_button_event_t event;
        ESP_ERROR_CHECK(wt_bsp_button_poll(button, &event));

        /* 跨重启持续按住 BOOT 时，先等待释放再受理下一次长按。 */
        if (!released_after_boot) {
            released_after_boot = !event.pressed;
            vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
            continue;
        }

        if (event.pressed && !was_pressed) {
            pressed_at = esp_timer_get_time();
            setup_requested = false;
        }
        if (event.pressed && !setup_requested) {
            /* 网页可独立设置重置时长，因此这里使用按键消抖后的电平。 */
            uint8_t hold = wt_wifi_provisioning_get_reset_hold_seconds(&s_provisioning);
            int64_t elapsed = esp_timer_get_time() - pressed_at;
            if (hold != 0 && elapsed >= hold * MICROSECONDS_PER_SECOND) {
                setup_requested = true;
                esp_err_t err = wt_wifi_provisioning_request_setup(&s_provisioning);
                if (err == ESP_OK) {
                    ESP_LOGI(TAG, "BOOT: requested provisioning restart");
                } else {
                    ESP_LOGW(TAG, "BOOT: provisioning request failed: %s", esp_err_to_name(err));
                }
            }
        }
        was_pressed = event.pressed;
        vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
    }
}
