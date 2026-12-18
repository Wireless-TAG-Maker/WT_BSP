/**
 * @file dvp_to_web.c
 * @author Wireless-Tag
 * @brief 通过 WT9932S31-TINY 的原生 Wi-Fi 热点预览 DVP 摄像头。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32S31) || !defined(CONFIG_WT_BSP_ENABLE_DVP) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || \
    !defined(CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0) || !defined(CONFIG_ESP_WIFI_SOFTAP_SUPPORT)
#error "DVP Web preview requires ESP32-S31, DVP, I2C, external PSRAM BSS, CPU0 main task and SoftAP. See README.md."
#endif

#include "dvp.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "pipeline.h"
#include "wt_bsp.h"
#include "wt_bsp_dvp_gc2145.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define WIFI_AP_SSID "WT-DVP-Web"
#define WIFI_AP_PASSWORD "camera123"
#define WIFI_AP_CHANNEL 1
#define WIFI_AP_MAX_CLIENTS 4

#define FRAME_WIDTH WT_BSP_DVP_GC2145_720P_WIDTH
#define FRAME_HEIGHT WT_BSP_DVP_GC2145_720P_HEIGHT
#define FRAME_RATE 30U
#define JPEG_CAPACITY (1024U * 1024U)
#define JPEG_IMAGE_QUALITY 60U
#define JPEG_ENCODING_TIMEOUT_MS 200
#define DMA_ALIGNMENT 128
#define RUNNER_STACK_SIZE 4096
#define RUNNER_PRIORITY 4

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t start_access_point(void);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "dvp_to_web";
extern const uint8_t dvp_preview_start[] asm("_binary_dvp_preview_html_start");
extern const uint8_t dvp_preview_end[] asm("_binary_dvp_preview_html_end");
static pipeline_t s_pipeline;
static web_output_sink_t s_web;
static StackType_t s_runner_stack[RUNNER_STACK_SIZE / sizeof(StackType_t)];

/* DMA 写入预留头部后的 JPEG 区域，multipart 可原地补齐分段头与行尾。 */
EXT_RAM_BSS_ATTR static uint8_t s_capture[WT_BSP_DVP_BUFFER_COUNT][WT_BSP_DVP_GC2145_720P_FRAME_BYTES]
    __attribute__((aligned(DMA_ALIGNMENT)));
EXT_RAM_BSS_ATTR static uint8_t s_part[MEDIA_MULTIPART_HEADROOM + JPEG_CAPACITY + MEDIA_MULTIPART_TAILROOM]
    __attribute__((aligned(DMA_ALIGNMENT)));
/* 一块等待发送，一块由 HTTP 任务独占，慢客户端不会占用下一帧 JPEG 的缓冲。 */
EXT_RAM_BSS_ATTR static uint8_t s_web_frames[2][sizeof(s_part)];

static const wt_bsp_dvp_buffer_t s_capture_buffers[] = {
    { .data = s_capture[0], .size = sizeof(s_capture[0]) },
    { .data = s_capture[1], .size = sizeof(s_capture[1]) },
};

static media_jpeg_encoder_t s_encoder = {
    .width = FRAME_WIDTH,
    .height = FRAME_HEIGHT,
    .quality = JPEG_IMAGE_QUALITY,
    .timeout_ms = JPEG_ENCODING_TIMEOUT_MS,
    .output_buffer = s_part + MEDIA_MULTIPART_HEADROOM,
    .output_capacity = JPEG_CAPACITY,
};

static media_multipart_t s_multipart = {
    .buffer = s_part,
    .capacity = sizeof(s_part),
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(nvs_flash_init(), TAG, "Initialize NVS");
    ESP_RETURN_VOID_ON_ERROR(esp_netif_init(), TAG, "Initialize network interfaces");
    ESP_RETURN_VOID_ON_ERROR(esp_event_loop_create_default(), TAG, "Create default event loop");
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");

    wt_bsp_dvp_t dvp = wt_bsp_get_handle(WT_BSP_DEVICE_DVP);
    wt_bsp_i2c_t sccb = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    esp_err_t ret;
    ESP_GOTO_ON_ERROR(media_dvp_open(dvp, wt_bsp_i2c_get_handle(sccb), &wt_bsp_dvp_gc2145_720p30,
                                    FRAME_WIDTH, FRAME_HEIGHT, FRAME_RATE),
                      cleanup, TAG, "Open DVP camera");
    ESP_GOTO_ON_ERROR(media_jpeg_encoder_open(&s_encoder), cleanup, TAG, "Open JPEG encoder");

    const web_output_sink_config_t output = {
        .page = dvp_preview_start,
        .page_size = (size_t)(dvp_preview_end - dvp_preview_start),
        .stream_uri = "/stream.mjpg",
        .content_type = MEDIA_MULTIPART_CONTENT_TYPE,
        .queue = s_web_frames[0],
        .queue_capacity = sizeof(s_web_frames[0]),
        .send_buffer = s_web_frames[1],
        .send_capacity = sizeof(s_web_frames[1]),
        .latest_only = true,
    };
    ESP_GOTO_ON_ERROR(web_output_sink_init(&s_web, &output), cleanup, TAG, "Initialize Web output");

    const wt_pipeline_runner_config_t worker = {
        .stack = s_runner_stack,
        .stack_size = sizeof(s_runner_stack),
        .priority = RUNNER_PRIORITY,
    };
    ESP_GOTO_ON_ERROR(pipeline_connect(&s_pipeline, dvp, &s_encoder, &s_multipart, &s_web, &worker),
                      cleanup, TAG, "Connect pipeline");
    /* 打开、启动和关闭 DVP 都在 CPU0 执行，以满足采集中断的亲和性要求。 */
    ESP_GOTO_ON_ERROR(wt_bsp_dvp_start(dvp, s_capture_buffers,
                                      sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0])),
                      cleanup, TAG, "Start DVP capture");
    ESP_GOTO_ON_ERROR(web_output_sink_start(&s_web), cleanup, TAG, "Start Web output");
    ESP_GOTO_ON_ERROR(wt_pipeline_runner_start(&s_pipeline.runner), cleanup, TAG, "Start pipeline runner");
    /* 摄像头和 HTTP 均就绪后开启热点，客户端连接后即可访问页面。 */
    ESP_GOTO_ON_ERROR(start_access_point(), cleanup, TAG, "Start Wi-Fi access point");

    ESP_LOGI(TAG, "%ux%u DVP capture at %u FPS. Join %s and open http://192.168.4.1/",
             FRAME_WIDTH, FRAME_HEIGHT, FRAME_RATE, WIFI_AP_SSID);
    return;

cleanup:
    ESP_LOGE(TAG, "DVP Web initialization failed: %s", esp_err_to_name(ret));
    /* 先停止管线写入，再关闭 HTTP 和设备，确保缓冲区的借用已结束。 */
    ESP_RETURN_VOID_ON_ERROR(wt_pipeline_runner_deinit(&s_pipeline.runner), TAG, "Release pipeline runner");
    ESP_RETURN_VOID_ON_ERROR(web_output_sink_deinit(&s_web), TAG, "Release Web output");
    ESP_RETURN_VOID_ON_ERROR(media_jpeg_encoder_close(&s_encoder), TAG, "Close JPEG encoder");
    /* BSP 逆序清理，先关闭 DVP，再释放 SCCB 总线。 */
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

static esp_err_t start_access_point(void)
{
    /* ESP-NETIF 根据默认 AP 配置启动 DHCP，网关地址为 192.168.4.1。 */
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    ESP_RETURN_ON_FALSE(ap != NULL, ESP_ERR_NO_MEM, TAG, "Create AP network interface");

    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t ret;
    ESP_GOTO_ON_ERROR(esp_wifi_init(&init_config), destroy_netif, TAG, "Initialize Wi-Fi");
    ESP_GOTO_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), deinit_wifi, TAG, "Use RAM for hotspot settings");
    ESP_GOTO_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), deinit_wifi, TAG, "Set AP mode");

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
    ESP_GOTO_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &wifi_config), deinit_wifi, TAG, "Set hotspot parameters");
    ESP_GOTO_ON_ERROR(esp_wifi_start(), deinit_wifi, TAG, "Start Wi-Fi");
    return ESP_OK;

deinit_wifi:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_deinit());
destroy_netif:
    esp_netif_destroy_default_wifi(ap);
    return ret;
}
