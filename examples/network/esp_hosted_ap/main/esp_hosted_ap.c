/**
 * @file esp_hosted_ap.c
 * @author Wireless-Tag
 * @brief 通过板载 ESP-Hosted 协处理器启动 Wi-Fi 热点并观察客户端 DHCP。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_ESP_HOSTED) || !defined(CONFIG_ESP_WIFI_SOFTAP_SUPPORT)
#error "Select a board that supports ESP-Hosted and enable the ESP-Hosted and SoftAP options. See README.md."
#endif

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "wt_bsp.h"
#include "wt_bsp_esp_hosted.h"

/* ==================== [Defines] =========================================== */

/* 修改这些值可设置热点名称、WPA2 密码、信道和最大客户端数。 */
#define WIFI_AP_SSID "WT-Hosted-AP"
#define WIFI_AP_PASSWORD "hosted123"
#define WIFI_AP_CHANNEL 1
#define WIFI_AP_MAX_CLIENTS 4

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t start_access_point(void);
static void ap_event_handler(void *arg, esp_event_base_t base, int32_t id, void *event_data);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "esp_hosted_ap";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(nvs_flash_init(), TAG, "Initialize NVS");
    ESP_RETURN_VOID_ON_ERROR(esp_netif_init(), TAG, "Initialize network interfaces");
    ESP_RETURN_VOID_ON_ERROR(esp_event_loop_create_default(), TAG, "Create default event loop");

    /* BSP 根据板卡配置接通协处理器，之后应用使用标准 Wi-Fi 接口。 */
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

    ESP_GOTO_ON_ERROR(start_access_point(), release_bsp, TAG, "Start Wi-Fi access point");
    return;

release_bsp:
    ESP_LOGE(TAG, "Access point setup failed: %s", esp_err_to_name(ret));
    ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
}

/* ==================== [Static Functions] ================================== */

static esp_err_t start_access_point(void)
{
    /* 默认 AP 接口会在热点启动时启用 DHCP，并为客户端分配地址。 */
    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();
    ESP_RETURN_ON_FALSE(ap_netif != NULL, ESP_ERR_NO_MEM, TAG, "Create access point interface");

    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t ret;
    ESP_GOTO_ON_ERROR(esp_wifi_init(&init_config), destroy_netif, TAG, "Initialize Wi-Fi");
    ESP_GOTO_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), deinit_wifi, TAG, "Keep credentials in RAM");
    ESP_GOTO_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), deinit_wifi, TAG, "Set access point mode");

    wifi_config_t wifi_config = {
        .ap = {
            .ssid = WIFI_AP_SSID,
            .ssid_len = sizeof(WIFI_AP_SSID) - 1,
            .password = WIFI_AP_PASSWORD,
            .channel = WIFI_AP_CHANNEL,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .max_connection = WIFI_AP_MAX_CLIENTS,
        },
    };
    ESP_GOTO_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &wifi_config), deinit_wifi, TAG, "Set access point parameters");
    ESP_GOTO_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, ap_event_handler, ap_netif),
                      deinit_wifi, TAG, "Register Wi-Fi events");
    ESP_GOTO_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_ASSIGNED_IP_TO_CLIENT, ap_event_handler, ap_netif),
                      unregister_wifi_events, TAG, "Register DHCP lease event");
    ESP_GOTO_ON_ERROR(esp_wifi_start(), unregister_ip_event, TAG, "Start Wi-Fi");
    return ESP_OK;

unregister_ip_event:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_event_handler_unregister(IP_EVENT, IP_EVENT_ASSIGNED_IP_TO_CLIENT,
                                                               ap_event_handler));
unregister_wifi_events:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, ap_event_handler));
deinit_wifi:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_deinit());
destroy_netif:
    esp_netif_destroy_default_wifi(ap_netif);
    return ret;
}

static void ap_event_handler(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    esp_netif_t *ap_netif = arg;
    if (base == IP_EVENT) {
        const ip_event_assigned_ip_to_client_t *event = event_data;
        if (event->esp_netif == ap_netif) {
            ESP_LOGI(TAG, "DHCP assigned " IPSTR " to " MACSTR, IP2STR(&event->ip), MAC2STR(event->mac));
        }
        return;
    }

    switch (id) {
    case WIFI_EVENT_AP_START: {
        esp_netif_ip_info_t ip_info;
        ESP_RETURN_VOID_ON_ERROR(esp_netif_get_ip_info(ap_netif, &ip_info), TAG, "Read access point address");
        ESP_LOGI(TAG, "Access point %s ready on channel %d, IPv4 address: " IPSTR,
                 WIFI_AP_SSID, WIFI_AP_CHANNEL, IP2STR(&ip_info.ip));
        break;
    }
    case WIFI_EVENT_AP_STACONNECTED: {
        const wifi_event_ap_staconnected_t *event = event_data;
        ESP_LOGI(TAG, "Client " MACSTR " joined (AID %u)", MAC2STR(event->mac), (unsigned int)event->aid);
        break;
    }
    case WIFI_EVENT_AP_STADISCONNECTED: {
        const wifi_event_ap_stadisconnected_t *event = event_data;
        ESP_LOGI(TAG, "Client " MACSTR " left (AID %u)", MAC2STR(event->mac), (unsigned int)event->aid);
        break;
    }
    default:
        break;
    }
}
