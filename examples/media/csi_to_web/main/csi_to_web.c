/**
 * @file csi_to_web.c
 * @author Wireless-Tag
 * @brief 通过本地 Wi-Fi 热点在浏览器中显示 SC2336 摄像头画面。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_CSI) || !defined(CONFIG_WT_BSP_ENABLE_I2C) || \
    !defined(CONFIG_WT_BSP_ENABLE_ESP_HOSTED) || !defined(CONFIG_ESP_WIFI_SOFTAP_SUPPORT) || \
    !defined(CONFIG_LWIP_DHCPS)
#error "Select a board with CSI, I2C and ESP-Hosted. Enable SoftAP and DHCP. See README.md."
#endif
#if !defined(CONFIG_SPIRAM_XIP_FROM_PSRAM) || !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || \
    !defined(CONFIG_CAMERA_SC2336_MIPI_DEFAULT_FMT_RAW8_1920X1080_30FPS) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_VIDEO_DEVICE) || !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_PIPELINE_CONTROLLER)
#error "Enable PSRAM and the SC2336 1920x1080 RAW8 mode with automatic ISP control. See README.md."
#endif

#include <string.h>

#include "linux/videodev2.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_video_isp_pipeline.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "pipeline.h"
#include "wt_bsp.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define WIFI_AP_SSID "WT-CSI-Web"
#define WIFI_AP_PASSWORD "camera123"
#define WIFI_AP_CHANNEL 1
#define WIFI_AP_MAX_CLIENTS 4

#define FRAME_WIDTH 1920U
#define FRAME_HEIGHT 1080U
#define CSI_FRAME_RATE 30U
#define SC2336_MAX_EXPOSURE_US 30000U
#define CAPTURE_BYTES (FRAME_WIDTH * FRAME_HEIGHT * 3U / 2U)
#define CAPTURE_STORAGE (FRAME_WIDTH * ((FRAME_HEIGHT + 15U) & ~15U) * 3U / 2U)
#define H264_BITRATE 8000000U
#define H264_CAPACITY (512U * 1024U)
#define FRAGMENT_CAPACITY (H264_CAPACITY + 1024U)
#define DMA_ALIGNMENT 128
#define RUNNER_STACK_SIZE 4096
#define RUNNER_PRIORITY 4

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t start_access_point(void);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "csi_to_web";
static pipeline_t s_pipeline;
static web_output_sink_t s_web;
extern const uint8_t s_page_start[] asm("_binary_csi_preview_html_start");
extern const uint8_t s_page_end[] asm("_binary_csi_preview_html_end");
static StackType_t s_capture_stack[RUNNER_STACK_SIZE / sizeof(StackType_t)];
static StackType_t s_mux_stack[RUNNER_STACK_SIZE / sizeof(StackType_t)];

/* CSI 写 1080 行，H.264 DMA 按宏块读取到第 1088 行。三块都预留完整尾部。 */
EXT_RAM_BSS_ATTR static uint8_t s_capture[3][CAPTURE_STORAGE] __attribute__((aligned(DMA_ALIGNMENT)));
EXT_RAM_BSS_ATTR static uint8_t s_h264[H264_CAPACITY] __attribute__((aligned(DMA_ALIGNMENT)));
static const wt_bsp_csi_buffer_t s_capture_buffers[] = {
    { .data = s_capture[0], .size = sizeof(s_capture[0]) },
    { .data = s_capture[1], .size = sizeof(s_capture[1]) },
    { .data = s_capture[2], .size = sizeof(s_capture[2]) },
};

/* 一槽供封装任务读取，另一槽接收新编码的完整 Annex B 帧。 */
EXT_RAM_BSS_ATTR static uint8_t s_au_slots[AU_LINK_SLOT_COUNT * H264_CAPACITY];

/* 管线生成完整分片后即可复用封装区；网络任务从静态队列取出分片并独立发送。 */
EXT_RAM_BSS_ATTR static uint8_t s_fragment[FRAGMENT_CAPACITY];
EXT_RAM_BSS_ATTR static uint8_t s_queue[4U * 1024U * 1024U];
EXT_RAM_BSS_ATTR static uint8_t s_send[FRAGMENT_CAPACITY];

static media_fmp4_muxer_t s_muxer = {
    .width = FRAME_WIDTH,
    .height = FRAME_HEIGHT,
    .fps = CSI_FRAME_RATE,
    /* esp_video 的 CSI ISP 输出全范围 BT.601，写入初始化段供播放器还原。 */
    .full_range_bt601 = true,
    .packet = s_fragment,
    .packet_capacity = sizeof(s_fragment),
};

static media_h264_encoder_t s_encoder = {
    .width = FRAME_WIDTH,
    .height = FRAME_HEIGHT,
    .fps = CSI_FRAME_RATE,
    .bitrate = H264_BITRATE,
    .input_storage_bytes = sizeof(s_capture[0]),
    .output_buffer = s_h264,
    .output_capacity = sizeof(s_h264),
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    /* BSP 建立 Hosted 链路时需要默认事件循环。 */
    ESP_RETURN_VOID_ON_ERROR(nvs_flash_init(), TAG, "Initialize NVS");
    ESP_RETURN_VOID_ON_ERROR(esp_netif_init(), TAG, "Initialize network interfaces");
    ESP_RETURN_VOID_ON_ERROR(esp_event_loop_create_default(), TAG, "Create default event loop");
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");

    wt_bsp_csi_t csi = wt_bsp_get_handle(WT_BSP_DEVICE_CSI);
    wt_bsp_i2c_t sccb = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    esp_err_t ret;
    ESP_GOTO_ON_ERROR(wt_bsp_csi_open(csi, wt_bsp_i2c_get_handle(sccb)), cleanup, TAG, "Open CSI camera");
    ESP_GOTO_ON_ERROR(wt_bsp_csi_set_pixel_format(csi, V4L2_PIX_FMT_YUV420), cleanup, TAG, "Select CSI YUV420");
    wt_bsp_csi_format_t format;
    ESP_GOTO_ON_ERROR(wt_bsp_csi_get_format(csi, &format), cleanup, TAG, "Read CSI format");
    ESP_GOTO_ON_FALSE(format.width == FRAME_WIDTH && format.height == FRAME_HEIGHT &&
                      format.pixel_format == V4L2_PIX_FMT_YUV420 &&
                      (format.bytes_per_line == 0 || format.bytes_per_line == FRAME_WIDTH * 3U / 2U),
                      ESP_ERR_NOT_SUPPORTED, cleanup, TAG, "SC2336 must supply packed 1920x1080 YUV420");
    for (size_t i = 0; i < sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0]); ++i) {
        memset(s_capture[i] + CAPTURE_BYTES, 0x80, CAPTURE_STORAGE - CAPTURE_BYTES);
    }
    ESP_GOTO_ON_ERROR(media_h264_encoder_open(&s_encoder), cleanup, TAG, "Open H.264 encoder");

    const web_output_sink_config_t web_config = {
        .page = s_page_start, .page_size = s_page_end - s_page_start,
        .stream_uri = "/stream.mp4", .content_type = "video/mp4", .codec_header = "X-Video-Codec",
        .queue = s_queue, .queue_capacity = sizeof(s_queue),
        .send_buffer = s_send, .send_capacity = sizeof(s_send),
        .format_context = &s_muxer, .describe = media_fmp4_describe,
    };
    ESP_GOTO_ON_ERROR(web_output_sink_init(&s_web, &web_config), cleanup, TAG, "Initialize web output");

    const pipeline_config_t workers = {
        .capture_task = { .stack = s_capture_stack, .stack_size = sizeof(s_capture_stack), .priority = RUNNER_PRIORITY },
        .mux_task = { .stack = s_mux_stack, .stack_size = sizeof(s_mux_stack), .priority = RUNNER_PRIORITY },
        .au_storage = s_au_slots, .au_capacity = H264_CAPACITY,
    };
    ESP_GOTO_ON_ERROR(pipeline_connect(&s_pipeline, csi, &s_encoder, &s_muxer, &s_web, &workers),
                      cleanup, TAG, "Connect pipeline");
    ESP_GOTO_ON_ERROR(wt_bsp_csi_start(csi, s_capture_buffers,
                                       sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0])),
                      cleanup, TAG, "Start CSI capture");
    /* 自动曝光保持在 33.3 ms 的帧周期以内，避免暗处延长帧间隔。 */
    ESP_GOTO_ON_ERROR(esp_video_isp_pipeline_set_agc_max_exposure(SC2336_MAX_EXPOSURE_US),
                      cleanup, TAG, "Limit SC2336 exposure for 30 FPS");
    /* 网页发送和封装任务依次就绪后，生产者才开始交付编码帧。 */
    ESP_GOTO_ON_ERROR(web_output_sink_start(&s_web), cleanup, TAG, "Start web output");
    ESP_GOTO_ON_ERROR(wt_pipeline_runner_start(&s_pipeline.mux_runner), cleanup, TAG, "Start mux runner");
    ESP_GOTO_ON_ERROR(wt_pipeline_runner_start(&s_pipeline.capture_runner), cleanup, TAG, "Start capture runner");

    /* 采集和网页都就绪后再开放热点，客户端连入即可访问。 */
    ESP_GOTO_ON_ERROR(start_access_point(), cleanup, TAG, "Start Wi-Fi access point");
    ESP_LOGI(TAG, "CSI capture: %ux%u YUV420 at up to %u FPS, H.264 target %u bps",
             FRAME_WIDTH, FRAME_HEIGHT, CSI_FRAME_RATE, H264_BITRATE);
    ESP_LOGI(TAG, "Connect to %s and open http://192.168.4.1/", WIFI_AP_SSID);
    return;

cleanup:
    ESP_LOGE(TAG, "Camera preview initialization failed: %s", esp_err_to_name(ret));
    /* 运行器先归还借用的帧，网页再停止发送，最后释放设备。 */
    ESP_RETURN_VOID_ON_ERROR(pipeline_disconnect(&s_pipeline), TAG, "Disconnect pipeline");
    ESP_RETURN_VOID_ON_ERROR(web_output_sink_deinit(&s_web), TAG, "Release web output");
    ESP_RETURN_VOID_ON_ERROR(media_h264_encoder_close(&s_encoder), TAG, "Close H.264 encoder");
    if (csi != NULL) {
        ESP_RETURN_VOID_ON_ERROR(wt_bsp_csi_close(csi), TAG, "Close CSI camera");
    }
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

static esp_err_t start_access_point(void)
{
    /* 默认 AP 网络接口提供 192.168.4.1 和 DHCP。 */
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    ESP_RETURN_ON_FALSE(ap != NULL, ESP_ERR_NO_MEM, TAG, "Create access point interface");

    const wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t ret;
    ESP_GOTO_ON_ERROR(esp_wifi_init(&init_config), destroy_netif, TAG, "Initialize Wi-Fi");
    ESP_GOTO_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), deinit_wifi, TAG, "Keep AP settings in RAM");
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
    ESP_GOTO_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &wifi_config), deinit_wifi, TAG, "Configure access point");
    ESP_GOTO_ON_ERROR(esp_wifi_start(), deinit_wifi, TAG, "Start Wi-Fi");
    return ESP_OK;

deinit_wifi:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_deinit());
destroy_netif:
    esp_netif_destroy_default_wifi(ap);
    return ret;
}
