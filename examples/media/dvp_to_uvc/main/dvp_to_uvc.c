/**
 * @file dvp_to_uvc.c
 * @author Wireless-Tag
 * @brief 启动 DVP 摄像头，将视频经高速 USB 输出。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32S31) || !defined(CONFIG_WT_BSP_ENABLE_DVP) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY)
#error "This example requires an ESP32-S31 board with I2C, DVP and external PSRAM BSS. See README.md."
#endif

#if !defined(CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0)
#error "Pin the main task to CPU0 for DVP lifecycle calls. See README.md."
#endif

#if !defined(CONFIG_TINYUSB_RHPORT_HS) || !defined(CONFIG_FORMAT_MJPEG_CAM1) || \
    !defined(CONFIG_UVC_MODE_ISOC_CAM1) || defined(CONFIG_UVC_CAM1_MULTI_FRAMESIZE) || \
    defined(CONFIG_UVC_SUPPORT_TWO_CAM) || CONFIG_UVC_CAM1_FRAMESIZE_WIDTH != 1280 || \
    CONFIG_UVC_CAM1_FRAMESIZE_HEIGT != 720 || CONFIG_UVC_CAM1_FRAMERATE != 30
#error "Configure a single 1280x720 at 30 FPS high-speed isochronous MJPEG stream. See README.md."
#endif

#include "dvp.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "pipeline.h"
#include "wt_bsp.h"
#include "wt_bsp_dvp_gc2145.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define FRAME_WIDTH WT_BSP_DVP_GC2145_720P_WIDTH
#define FRAME_HEIGHT WT_BSP_DVP_GC2145_720P_HEIGHT
#define FRAME_RATE 30U
#define JPEG_CAPACITY (1024U * 1024U)
#define JPEG_IMAGE_QUALITY 60U
#define JPEG_ENCODING_TIMEOUT_MS 200U
#define DMA_ALIGNMENT 128
#define UVC_FRAME_TIMEOUT_MS (MEDIA_DVP_CAPTURE_TIMEOUT_MS + JPEG_ENCODING_TIMEOUT_MS)
#define RUNNER_STACK_SIZE 4096
#define RUNNER_PRIORITY 4

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

static const char *TAG = "dvp_to_uvc";
static pipeline_t s_pipeline;
static uvc_output_sink_t s_uvc;
static StackType_t s_runner_stack[RUNNER_STACK_SIZE / sizeof(StackType_t)];

/* DVP 和 JPEG 的 DMA 缓冲区在 PSRAM 中按要求对齐，USB 使用独立的传输缓冲区。 */
EXT_RAM_BSS_ATTR static uint8_t s_capture[WT_BSP_DVP_BUFFER_COUNT][WT_BSP_DVP_GC2145_720P_FRAME_BYTES]
    __attribute__((aligned(DMA_ALIGNMENT)));
EXT_RAM_BSS_ATTR static uint8_t s_jpeg[JPEG_CAPACITY] __attribute__((aligned(DMA_ALIGNMENT)));
EXT_RAM_BSS_ATTR static uint8_t s_transfer[sizeof(s_jpeg)] __attribute__((aligned(DMA_ALIGNMENT)));

static const wt_bsp_dvp_buffer_t s_capture_buffers[] = {
    { .data = s_capture[0], .size = sizeof(s_capture[0]) },
    { .data = s_capture[1], .size = sizeof(s_capture[1]) },
};

static media_jpeg_encoder_t s_encoder = {
    .width = FRAME_WIDTH,
    .height = FRAME_HEIGHT,
    .quality = JPEG_IMAGE_QUALITY,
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

    wt_bsp_dvp_t dvp = wt_bsp_get_handle(WT_BSP_DEVICE_DVP);
    wt_bsp_i2c_t sccb = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    ESP_GOTO_ON_ERROR(media_dvp_open(dvp, wt_bsp_i2c_get_handle(sccb), &wt_bsp_dvp_gc2145_720p30,
                                    FRAME_WIDTH, FRAME_HEIGHT, FRAME_RATE),
                      cleanup, TAG, "Open DVP camera");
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
    ESP_GOTO_ON_ERROR(pipeline_connect(&s_pipeline, dvp, &s_encoder, &s_uvc, &worker),
                      cleanup, TAG, "Connect pipeline");
    /* 固定在同一 CPU 打开和启动 DVP，遵守驱动的中断亲和性要求。 */
    ESP_GOTO_ON_ERROR(wt_bsp_dvp_start(dvp, s_capture_buffers,
                                       sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0])),
                      cleanup, TAG, "Start DVP capture");
    ESP_GOTO_ON_ERROR(wt_pipeline_runner_start(&s_pipeline.runner), cleanup, TAG, "Start pipeline runner");
    /* 最后启动 USB，确保主机开流时采集和编码任务已就绪。 */
    ESP_GOTO_ON_ERROR(uvc_output_sink_start(&s_uvc), cleanup, TAG, "Start USB video device");

    ESP_LOGI(TAG, "UVC ready on J1: %ux%u MJPEG at %u FPS", FRAME_WIDTH, FRAME_HEIGHT, FRAME_RATE);
    return;

cleanup:
    ESP_LOGE(TAG, "Webcam initialization failed: %s", esp_err_to_name(ret));
    /* 先停止节点调用并归还借用的帧，再释放设备和缓冲区。 */
    ESP_RETURN_VOID_ON_ERROR(wt_pipeline_runner_deinit(&s_pipeline.runner), TAG, "Release pipeline runner");
    if (dvp != NULL) {
        ESP_RETURN_VOID_ON_ERROR(wt_bsp_dvp_close(dvp), TAG, "Close DVP camera");
    }
    ESP_RETURN_VOID_ON_ERROR(uvc_output_sink_deinit(&s_uvc), TAG, "Release UVC output");
    ESP_RETURN_VOID_ON_ERROR(media_jpeg_encoder_close(&s_encoder), TAG, "Close JPEG encoder");
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */
