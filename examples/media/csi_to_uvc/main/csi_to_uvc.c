/**
 * @file csi_to_uvc.c
 * @author Wireless-Tag
 * @brief 启动 SC2336 CSI 摄像头，将视频经高速 USB 输出。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32P4) || !defined(CONFIG_WT_BSP_ENABLE_CSI) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_SPIRAM_XIP_FROM_PSRAM) || \
    !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_VIDEO_DEVICE) || \
    !defined(CONFIG_TINYUSB_RHPORT_HS) || !defined(CONFIG_FORMAT_MJPEG_CAM1) || \
    !defined(CONFIG_UVC_MODE_ISOC_CAM1) || defined(CONFIG_UVC_CAM1_MULTI_FRAMESIZE) || \
    defined(CONFIG_UVC_SUPPORT_TWO_CAM)
#error "USB UVC requires a supported ESP32-P4 board, ISP, PSRAM XIP and one high-speed MJPEG camera. See README.md."
#endif

#if !defined(CONFIG_CAMERA_SC2336_MIPI_DEFAULT_FMT_RAW8_1920X1080_30FPS) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_PIPELINE_CONTROLLER) || \
    CONFIG_UVC_CAM1_FRAMESIZE_WIDTH != 1920 || CONFIG_UVC_CAM1_FRAMESIZE_HEIGT != 1080 || \
    CONFIG_UVC_CAM1_FRAMERATE != 30
#error "Use SC2336 RAW8 with automatic ISP control and 1920x1080 MJPEG at 30 FPS. See README.md."
#endif

#include "csi.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "pipeline.h"
#include "wt_bsp.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define FRAME_WIDTH CONFIG_UVC_CAM1_FRAMESIZE_WIDTH
#define FRAME_HEIGHT CONFIG_UVC_CAM1_FRAMESIZE_HEIGT
#define FRAME_RATE CONFIG_UVC_CAM1_FRAMERATE
#define UYVY_FRAME_SIZE (FRAME_WIDTH * FRAME_HEIGHT * 2U)
#define JPEG_CAPACITY (1024U * 1024U)
#define JPEG_IMAGE_QUALITY 80
/* 控制 JPEG 的目标大小，使传输能在约 33.3 ms 的帧周期内完成，并为 USB 调度留出余量。 */
#define JPEG_TARGET_FRAME_BYTES (224U * 1024U)
#define JPEG_ENCODING_TIMEOUT_MS 250
#define DMA_ALIGNMENT 128
#define UVC_FRAME_TIMEOUT_MS (MEDIA_CSI_CAPTURE_TIMEOUT_MS + JPEG_ENCODING_TIMEOUT_MS)
#define RUNNER_STACK_SIZE 4096
#define RUNNER_PRIORITY 4

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

static const char *TAG = "usb_uvc";
static pipeline_t s_pipeline;
static uvc_output_sink_t s_uvc;
static StackType_t s_runner_stack[RUNNER_STACK_SIZE / sizeof(StackType_t)];

/* 采集、JPEG 和 USB 传输缓冲区按 ESP32-P4 的缓存行大小对齐。 */
EXT_RAM_BSS_ATTR static uint8_t s_capture_a[UYVY_FRAME_SIZE] __attribute__((aligned(DMA_ALIGNMENT)));
EXT_RAM_BSS_ATTR static uint8_t s_capture_b[UYVY_FRAME_SIZE] __attribute__((aligned(DMA_ALIGNMENT)));
EXT_RAM_BSS_ATTR static uint8_t s_jpeg[JPEG_CAPACITY] __attribute__((aligned(DMA_ALIGNMENT)));

/* USB 复制后即可归还借用的 JPEG，后续从独立缓冲区发送。 */
EXT_RAM_BSS_ATTR static uint8_t s_transfer[sizeof(s_jpeg)] __attribute__((aligned(DMA_ALIGNMENT)));

static const wt_bsp_csi_buffer_t s_capture_buffers[] = {
    { .data = s_capture_a, .size = sizeof(s_capture_a) },
    { .data = s_capture_b, .size = sizeof(s_capture_b) },
};

static media_jpeg_encoder_t s_encoder = {
    .width = FRAME_WIDTH,
    .height = FRAME_HEIGHT,
    .quality = JPEG_IMAGE_QUALITY,
    .target_frame_bytes = JPEG_TARGET_FRAME_BYTES,
    .timeout_ms = JPEG_ENCODING_TIMEOUT_MS,
    .output_buffer = s_jpeg,
    .output_capacity = sizeof(s_jpeg),
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    esp_err_t ret = wt_bsp_init();
    ESP_RETURN_VOID_ON_ERROR(ret, TAG, "Initialize BSP: %s", esp_err_to_name(ret));

    wt_bsp_csi_t csi = wt_bsp_get_handle(WT_BSP_DEVICE_CSI);
    wt_bsp_i2c_t sccb = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    ESP_GOTO_ON_ERROR(media_csi_open(csi, wt_bsp_i2c_get_handle(sccb), FRAME_WIDTH, FRAME_HEIGHT),
                      cleanup, TAG, "Open CSI camera");
    ESP_GOTO_ON_ERROR(media_jpeg_encoder_open(&s_encoder), cleanup, TAG, "Open JPEG encoder");

    const uvc_output_sink_config_t output = {
        .width = FRAME_WIDTH,
        .height = FRAME_HEIGHT,
        .fps = FRAME_RATE,
        .transfer_buffer = s_transfer,
        .transfer_capacity = sizeof(s_transfer),
        .frame_timeout_ms = UVC_FRAME_TIMEOUT_MS,
    };
    ESP_GOTO_ON_ERROR(uvc_output_sink_init(&s_uvc, &output), cleanup, TAG, "Initialize UVC output");

    const wt_pipeline_runner_config_t worker = {
        .stack = s_runner_stack,
        .stack_size = sizeof(s_runner_stack),
        .priority = RUNNER_PRIORITY,
    };
    ESP_GOTO_ON_ERROR(pipeline_connect(&s_pipeline, csi, &s_encoder, &s_uvc, &worker),
                      cleanup, TAG, "Connect pipeline");
    ESP_GOTO_ON_ERROR(wt_bsp_csi_start(csi, s_capture_buffers,
                                       sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0])),
                      cleanup, TAG, "Start CSI capture");
    ESP_GOTO_ON_ERROR(wt_pipeline_runner_start(&s_pipeline.runner), cleanup, TAG, "Start pipeline runner");
    /* 最后启动 USB，确保主机开流时采集和编码任务已就绪。 */
    ESP_GOTO_ON_ERROR(uvc_output_sink_start(&s_uvc), cleanup, TAG, "Start USB video device");

    ESP_LOGI(TAG, "UVC ready on HUSB: %dx%d MJPEG at %d FPS", FRAME_WIDTH, FRAME_HEIGHT, FRAME_RATE);
    return;

cleanup:
    ESP_LOGE(TAG, "Webcam initialization failed: %s", esp_err_to_name(ret));
    /* 先停止管线并归还借用的 DMA 帧，再关闭 CSI。 */
    ESP_RETURN_VOID_ON_ERROR(wt_pipeline_runner_deinit(&s_pipeline.runner), TAG, "Release pipeline runner");
    if (csi != NULL) {
        ESP_RETURN_VOID_ON_ERROR(wt_bsp_csi_close(csi), TAG, "Close CSI camera");
    }
    ESP_RETURN_VOID_ON_ERROR(uvc_output_sink_deinit(&s_uvc), TAG, "Release UVC output");
    ESP_RETURN_VOID_ON_ERROR(media_jpeg_encoder_close(&s_encoder), TAG, "Close JPEG encoder");
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */
