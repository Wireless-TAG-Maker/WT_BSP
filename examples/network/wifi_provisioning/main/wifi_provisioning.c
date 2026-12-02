/**
 * @file wifi_provisioning.c
 * @author Wireless-Tag
 * @brief 通过原生 Wi-Fi 配网，长按 BOOT 可保留凭据并重启进入配网。
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_SOC_WIFI_SUPPORTED)
#error "Select a board with native Wi-Fi. See README.md."
#endif
#if !defined(CONFIG_WT_BSP_ENABLE_BUTTON)
#error "This example requires CONFIG_WT_BSP_ENABLE_BUTTON. See README.md."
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
#include "wt_wifi_provisioning_port.h"

#if defined(CONFIG_WT_WIFI_PROV_EXAMPLE_SD_STORAGE)
#include "wt_bsp_sdmmc.h"
#endif

/* ==================== [Defines] =========================================== */

#define POLL_INTERVAL_MS 10
#define BOOT_RELEASE_GUARD_MS 50
#define MICROSECONDS_PER_SECOND 1000000LL
#define SD_MOUNT_PATH "/data"
#define SETTINGS_PATH SD_MOUNT_PATH "/wifi_provisioning.json"

#define DEFAULT_DEVICE_NAME "wt-s31"

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

#if defined(CONFIG_WT_WIFI_PROV_EXAMPLE_SD_STORAGE)
static const char *mount_settings_card(void);
#endif
static void poll_setup_button(wt_bsp_button_t button);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wifi_provision";
static wt_wifi_provisioning_obj_t s_provisioning;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    /* 配网组件负责 Wi-Fi 的初始化，应用先创建网络基础设施。 */
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(wt_bsp_init());
    wt_bsp_board_t board = wt_bsp_get_board();
    wt_bsp_button_t button = wt_bsp_get_handle(WT_BSP_DEVICE_BUTTON);
    ESP_ERROR_CHECK(button == NULL ? ESP_ERR_NOT_FOUND : ESP_OK);
    wt_bsp_button_config_t button_config;
    ESP_ERROR_CHECK(wt_bsp_button_get_config(button, &button_config));

    const char *fs_path = NULL;
#if defined(CONFIG_WT_WIFI_PROV_EXAMPLE_SD_STORAGE)
    fs_path = mount_settings_card();
#endif

    const wt_wifi_provisioning_config_t config = {
        .board_name = wt_bsp_board_get_name(board),
        .board_version = wt_bsp_board_get_version_str(board),
        .device_name = DEFAULT_DEVICE_NAME,
        .ap_ssid = CONFIG_WT_WIFI_PROV_EXAMPLE_HOTSPOT_NAME,
        .ap_password = CONFIG_WT_WIFI_PROV_EXAMPLE_HOTSPOT_PASSWORD,
        .fs_path = fs_path,
        .reset_gpio = button_config.gpio_num,
    };

    ESP_ERROR_CHECK(wt_wifi_provisioning_start(&s_provisioning, &config));
    ESP_LOGI(TAG, "Wi-Fi provisioning ready on %s, reset button GPIO%d",
             config.board_name, config.reset_gpio);
    poll_setup_button(button);
}

/* ==================== [Static Functions] ================================== */

#if defined(CONFIG_WT_WIFI_PROV_EXAMPLE_SD_STORAGE)
static const char *mount_settings_card(void)
{
    wt_bsp_sdmmc_t card = wt_bsp_get_handle(WT_BSP_DEVICE_SDMMC);
    ESP_ERROR_CHECK(card == NULL ? ESP_ERR_NOT_FOUND : ESP_OK);

    esp_err_t err = wt_bsp_sdmmc_mount_with_speed(card, SD_MOUNT_PATH, WT_BSP_SDMMC_SPEED_DEFAULT);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "File storage unavailable: %s", esp_err_to_name(err));
        return NULL;
    }
    ESP_LOGI(TAG, "File storage mounted at %s", SD_MOUNT_PATH);
    return SETTINGS_PATH;
}
#endif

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
            /* Reuse the debounced level. The webpage configures this threshold independently
             * of the button driver's generic one-second long-press event. */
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
