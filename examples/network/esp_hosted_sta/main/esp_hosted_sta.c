/**
 * @file esp_hosted_sta.c
 * @author Wireless-Tag
 * @brief 通过板载 ESP-Hosted 协处理器连接 Wi-Fi 并获取 IPv4 地址。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_ESP_HOSTED)
#error "Select a board that supports ESP-Hosted and enable CONFIG_WT_BSP_ENABLE_ESP_HOSTED. See README.md."
#endif

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "wt_bsp.h"
#include "wt_bsp_esp_hosted.h"

/* ==================== [Defines] =========================================== */

/* 将占位值替换为要连接的 WPA2 网络凭据。 */
#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define WIFI_MAX_RETRIES 3U

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t start_station(void);
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *event_data);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "esp_hosted_sta";
static unsigned int s_retry_count;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(nvs_flash_init(), TAG, "Initialize NVS");
    ESP_RETURN_VOID_ON_ERROR(esp_netif_init(), TAG, "Initialize network interfaces");
    ESP_RETURN_VOID_ON_ERROR(esp_event_loop_create_default(), TAG, "Create default event loop");

    /* BSP 根据板卡描述设置 SDIO 和复位线路，并在 Wi-Fi 初始化前接通协处理器。 */
    ESP_LOGI(TAG, "Starting ESP-Hosted through WT BSP");
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP and connect the coprocessor");
    wt_bsp_board_t board = wt_bsp_get_board();
    wt_bsp_esp_hosted_t hosted = wt_bsp_get_handle(WT_BSP_DEVICE_ESP_HOSTED);
    wt_bsp_esp_hosted_config_t hosted_config;
    esp_err_t ret;
    ESP_GOTO_ON_ERROR(wt_bsp_esp_hosted_get_config(hosted, &hosted_config), release_bsp, TAG,
                      "Read board SDIO configuration");

    ESP_LOGI(TAG, "%s %s, SDIO slot %d, %d-bit, %d kHz", wt_bsp_board_get_name(board),
             wt_bsp_board_get_version_str(board), hosted_config.slot, hosted_config.bus_width,
             hosted_config.clock_freq_khz);
    ESP_LOGI(TAG, "ESP-Hosted host version: %s", wt_bsp_esp_hosted_get_host_version());
    char version[16];
    ret = wt_bsp_esp_hosted_get_coprocessor_version(hosted, version, sizeof(version));
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Could not read coprocessor firmware version: %s", esp_err_to_name(ret));
    } else {
        ESP_LOGI(TAG, "%s firmware version: %s", wt_bsp_esp_hosted_get_coprocessor_name(hosted), version);
    }

    ESP_GOTO_ON_ERROR(start_station(), release_bsp, TAG, "Start Wi-Fi station");
    return;

release_bsp:
    ESP_LOGE(TAG, "Station setup failed: %s", esp_err_to_name(ret));
    ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
}

/* ==================== [Static Functions] ================================== */

static esp_err_t start_station(void)
{
    esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();
    ESP_RETURN_ON_FALSE(sta_netif != NULL, ESP_ERR_NO_MEM, TAG, "Create station interface");

    /* P4 的 Wi-Fi Remote 通过 BSP 已接通的 Hosted 链路转发这些标准 Wi-Fi 调用。 */
    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t ret;
    ESP_GOTO_ON_ERROR(esp_wifi_init(&init_config), destroy_netif, TAG, "Initialize Wi-Fi");
    ESP_GOTO_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), deinit_wifi, TAG, "Keep credentials in RAM");
    ESP_GOTO_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), deinit_wifi, TAG, "Set station mode");

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASSWORD,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    ESP_GOTO_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wifi_config), deinit_wifi, TAG, "Set Wi-Fi credentials");
    ESP_GOTO_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL),
                      deinit_wifi, TAG, "Register Wi-Fi events");
    ESP_GOTO_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL),
                      unregister_wifi_events, TAG, "Register IPv4 event");
    ESP_GOTO_ON_ERROR(esp_wifi_start(), unregister_ip_event, TAG, "Start Wi-Fi");
    return ESP_OK;

unregister_ip_event:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler));
unregister_wifi_events:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler));
deinit_wifi:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_deinit());
destroy_netif:
    esp_netif_destroy_default_wifi(sta_netif);
    return ret;
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    if (base == IP_EVENT) {
        const ip_event_got_ip_t *event = event_data;
        s_retry_count = 0;
        ESP_LOGI(TAG, "Connected to %s, IPv4 address: " IPSTR, WIFI_SSID, IP2STR(&event->ip_info.ip));
        return;
    }

    if (id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Connecting to %s", WIFI_SSID);
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = event_data;
        if (s_retry_count == WIFI_MAX_RETRIES) {
            ESP_LOGW(TAG, "Could not connect to %s (reason %u), retries exhausted", WIFI_SSID,
                     (unsigned int)event->reason);
            return;
        }

        ++s_retry_count;
        ESP_LOGI(TAG, "Disconnected (reason %u), retry %u/%u", (unsigned int)event->reason,
                 s_retry_count, WIFI_MAX_RETRIES);
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
    }
}
