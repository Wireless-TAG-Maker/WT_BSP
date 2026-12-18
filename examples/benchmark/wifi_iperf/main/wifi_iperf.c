/**
 * @file wifi_iperf.c
 * @author Wireless-Tag
 * @brief 通过串口运行 iPerf，测量板卡在 Wi-Fi 热点或站点模式下的吞吐量。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_SOC_WIFI_SUPPORTED) && !defined(CONFIG_WT_BSP_ENABLE_ESP_HOSTED)
#error "Select a board with native Wi-Fi or enable its ESP-Hosted radio. See README.md."
#endif
#if !defined(CONFIG_ESP_WIFI_SOFTAP_SUPPORT) || !defined(CONFIG_LWIP_DHCPS)
#error "Enable Wi-Fi SoftAP and the DHCP server for this benchmark. See README.md."
#endif
#if !defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG) && !defined(CONFIG_ESP_CONSOLE_UART_DEFAULT) && \
    !defined(CONFIG_ESP_CONSOLE_UART_CUSTOM)
#error "Select UART or USB Serial/JTAG as the primary console for the iPerf prompt. See README.md."
#endif

#include "esp_check.h"
#include "esp_console.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "iperf_cmd.h"
#include "nvs_flash.h"
#include "wt_bsp.h"

/* ==================== [Defines] =========================================== */

/* AP 创建此热点，STA 连接此热点。两块板对测时，把其中一块改为 WIFI_MODE_STA。 */
#define BENCH_WIFI_MODE WIFI_MODE_AP
#define WIFI_SSID "WT-iPerf"
#define WIFI_PASSWORD "12345678"
#define WIFI_AP_CHANNEL 1

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t start_benchmark(void);
static void on_network_event(void *arg, esp_event_base_t base, int32_t id, void *event_data);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wifi_iperf";

/* ==================== [Macros] ============================================ */

/* WIFI_MODE_AP 和 WIFI_MODE_STA 是 C 枚举，在编译期按枚举值检查模式。 */
_Static_assert(BENCH_WIFI_MODE == WIFI_MODE_AP || BENCH_WIFI_MODE == WIFI_MODE_STA,
               "Set BENCH_WIFI_MODE to WIFI_MODE_AP or WIFI_MODE_STA");
_Static_assert(sizeof(WIFI_SSID) > 1 && sizeof(WIFI_SSID) <= 33, "Use a 1 to 32 byte SSID");
_Static_assert(sizeof(WIFI_PASSWORD) >= 9 && sizeof(WIFI_PASSWORD) <= 64, "Use an 8 to 63 byte WPA2 password");

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(nvs_flash_init(), TAG, "Initialize NVS");
    ESP_RETURN_VOID_ON_ERROR(esp_netif_init(), TAG, "Initialize network interfaces");
    ESP_RETURN_VOID_ON_ERROR(esp_event_loop_create_default(), TAG, "Create default event loop");

    /* 使用 ESP-Hosted 时，BSP 在此按板卡清单配置 SDIO 并连接协处理器。 */
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    ESP_LOGI(TAG, "Board %s, Wi-Fi role %s", wt_bsp_board_get_name(wt_bsp_get_board()),
             BENCH_WIFI_MODE == WIFI_MODE_AP ? "AP" : "STA");
    if (start_benchmark() != ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
    }
}

/* ==================== [Static Functions] ================================== */

static esp_err_t start_benchmark(void)
{
    const bool ap = BENCH_WIFI_MODE == WIFI_MODE_AP;
    esp_netif_t *netif = ap ? esp_netif_create_default_wifi_ap() : esp_netif_create_default_wifi_sta();
    ESP_RETURN_ON_FALSE(netif != NULL, ESP_ERR_NO_MEM, TAG, "Create Wi-Fi interface");

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t ret;
    ESP_GOTO_ON_ERROR(esp_wifi_init(&init), destroy_netif, TAG, "Initialize Wi-Fi");
    /* 两个后端都使用本次构建的参数，测速不会覆盖已保存在 NVS 中的配网信息。 */
    ESP_GOTO_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), deinit_wifi, TAG, "Use RAM for Wi-Fi credentials");
    ESP_GOTO_ON_ERROR(esp_wifi_set_mode(BENCH_WIFI_MODE), deinit_wifi, TAG, "Set Wi-Fi mode");
    wifi_config_t config;
    if (ap) {
        config = (wifi_config_t){ .ap = {
            .ssid = WIFI_SSID, .ssid_len = sizeof(WIFI_SSID) - 1, .password = WIFI_PASSWORD,
            .channel = WIFI_AP_CHANNEL, .authmode = WIFI_AUTH_WPA2_PSK, .max_connection = 4,
        } };
    } else {
        config = (wifi_config_t){ .sta = {
            .ssid = WIFI_SSID, .password = WIFI_PASSWORD, .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        } };
    }
    ESP_GOTO_ON_ERROR(esp_wifi_set_config(ap ? WIFI_IF_AP : WIFI_IF_STA, &config), deinit_wifi, TAG, "Set Wi-Fi credentials");
    ESP_GOTO_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_network_event, netif),
                      deinit_wifi, TAG, "Register Wi-Fi events");
    ESP_GOTO_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_network_event, netif),
                      unregister_wifi, TAG, "Register IPv4 event");

    /* 先注册 iPerf 命令再启动 REPL，首个提示符出现时即可输入测试命令。 */
    esp_console_repl_t *repl;
    esp_console_repl_config_t console = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    console.prompt = "iperf>";
#if defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG)
    esp_console_dev_usb_serial_jtag_config_t usb = ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    ESP_GOTO_ON_ERROR(esp_console_new_repl_usb_serial_jtag(&usb, &console, &repl), unregister_ip, TAG, "Create USB console");
#else
    /* 外接 USB 转串口芯片的板卡通过主控制台 UART 收发命令。 */
    esp_console_dev_uart_config_t uart = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    ESP_GOTO_ON_ERROR(esp_console_new_repl_uart(&uart, &console, &repl), unregister_ip, TAG, "Create UART console");
#endif
    ESP_GOTO_ON_ERROR(iperf_cmd_register_iperf(), delete_console, TAG, "Register iPerf command");
    ESP_GOTO_ON_ERROR(esp_wifi_start(), delete_console, TAG, "Start Wi-Fi");
    ESP_GOTO_ON_ERROR(esp_console_start_repl(repl), stop_wifi, TAG, "Start iPerf console");
    return ESP_OK;

stop_wifi:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_stop());
delete_console:
    ESP_ERROR_CHECK_WITHOUT_ABORT(repl->del(repl));
unregister_ip:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_network_event));
unregister_wifi:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_network_event));
deinit_wifi:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_deinit());
destroy_netif:
    esp_netif_destroy_default_wifi(netif);
    return ret;
}

static void on_network_event(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = event_data;
        ESP_LOGI(TAG, "STA connected to %s, IPv4 " IPSTR, WIFI_SSID, IP2STR(&event->ip_info.ip));
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        esp_netif_ip_info_t info;
        ESP_RETURN_VOID_ON_ERROR(esp_netif_get_ip_info(arg, &info), TAG, "Read AP address");
        ESP_LOGI(TAG, "AP %s on channel %u, IPv4 " IPSTR, WIFI_SSID, (unsigned)WIFI_AP_CHANNEL, IP2STR(&info.ip));
    } else if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        /* 对端晚开机或中途重启时，后续断线事件会触发重新关联。 */
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_connect());
    }
}
