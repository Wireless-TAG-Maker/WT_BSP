/**
 * @file csi_to_rgb.c
 * @author Wireless-Tag
 * @brief 从 SC2336 图像取色并显示到板载 RGB 灯珠。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32P4) || !defined(CONFIG_WT_BSP_ENABLE_CSI) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_WT_BSP_ENABLE_RGB) || \
    !defined(CONFIG_WT_BSP_ENABLE_BUTTON) || !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_MIPI_CSI_VIDEO_DEVICE) || !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_VIDEO_DEVICE) || \
    !defined(CONFIG_CAMERA_SC2336_MIPI_DEFAULT_FMT_RAW10_640X480_50FPS)
#error "CSI to RGB requires a supported ESP32-P4 board, CSI, I2C, RGB, button, ISP, PSRAM and SC2336 VGA RAW10. See README.md."
#endif

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "linux/videodev2.h"
#include "pipeline.h"
#include "wt_bsp.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define DMA_ALIGNMENT 128
#define POLL_INTERVAL_MS 10

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

static const char *TAG = "csi_to_rgb";
static pipeline_t s_pipeline;
static media_rgb_node_t s_rgb;

/* 两块采集缓冲的起始地址都满足 CSI DMA 的缓存行对齐要求。 */
EXT_RAM_BSS_ATTR static uint8_t s_frame_data[2][CSI_RGB_FRAME_SIZE] __attribute__((aligned(DMA_ALIGNMENT)));
static const wt_bsp_csi_buffer_t s_capture_buffers[] = {
    { .data = s_frame_data[0], .size = sizeof(s_frame_data[0]) },
    { .data = s_frame_data[1], .size = sizeof(s_frame_data[1]) },
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");

    wt_bsp_csi_t csi = wt_bsp_get_handle(WT_BSP_DEVICE_CSI);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    wt_bsp_button_t button = wt_bsp_get_handle(WT_BSP_DEVICE_BUTTON);
    wt_bsp_rgb_t rgb = wt_bsp_get_handle(WT_BSP_DEVICE_RGB);
    bool rgb_ready = false;
    esp_err_t ret;

    ESP_GOTO_ON_FALSE(csi != NULL && i2c != NULL && button != NULL && rgb != NULL,
                     ESP_ERR_NOT_FOUND, cleanup, TAG, "Get CSI, I2C, button and RGB");
    ESP_GOTO_ON_ERROR(media_rgb_init(&s_rgb, rgb, 0), cleanup, TAG, "Initialize RGB output");
    rgb_ready = true;

    ESP_GOTO_ON_ERROR(wt_bsp_csi_open(csi, wt_bsp_i2c_get_handle(i2c)), cleanup, TAG, "Open SC2336");
    /* ISP 直接输出 RGB565，取色节点可以从原帧按坐标读取像素。 */
    ESP_GOTO_ON_ERROR(wt_bsp_csi_set_pixel_format(csi, V4L2_PIX_FMT_RGB565),
                      cleanup, TAG, "Set ISP output to RGB565");
    wt_bsp_csi_format_t format;
    ESP_GOTO_ON_ERROR(wt_bsp_csi_get_format(csi, &format), cleanup, TAG, "Read CSI format");
    /* 校验实际帧尺寸和行跨度，保证 DMA 缓冲和像素读取配置匹配。 */
    ESP_GOTO_ON_FALSE(format.width == CSI_RGB_FRAME_WIDTH && format.height == CSI_RGB_FRAME_HEIGHT &&
                      format.pixel_format == V4L2_PIX_FMT_RGB565 &&
                      (format.bytes_per_line == 0 || format.bytes_per_line == CSI_RGB_FRAME_WIDTH * 2U),
                      ESP_ERR_NOT_SUPPORTED, cleanup, TAG, "Expected packed %ux%u RGB565",
                      CSI_RGB_FRAME_WIDTH, CSI_RGB_FRAME_HEIGHT);

    ESP_GOTO_ON_ERROR(pipeline_connect(&s_pipeline, csi, button, &s_rgb), cleanup, TAG, "Connect nodes");
    ESP_GOTO_ON_ERROR(wt_bsp_csi_start(csi, s_capture_buffers, sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0])),
                     cleanup, TAG, "Start CSI capture");
    ESP_GOTO_ON_ERROR(wt_pipeline_start(&s_pipeline.graph), cleanup, TAG, "Start pipeline");
    ESP_LOGI(TAG, "CSI %ux%u RGB565 ready on %s", CSI_RGB_FRAME_WIDTH, CSI_RGB_FRAME_HEIGHT,
             wt_bsp_board_get_name(wt_bsp_get_board()));

    /* 用同一任务驱动按键和管线，按固定周期轮询。 */
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        ESP_GOTO_ON_ERROR(pipeline_step(&s_pipeline), cleanup, TAG, "Step pipeline");
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(POLL_INTERVAL_MS));
    }

cleanup:
    ESP_LOGE(TAG, "CSI to RGB stopped: %s", esp_err_to_name(ret));
    /* 先释放管线持有的帧，再让 BSP 释放 CSI 的 DMA 缓冲。 */
    ESP_ERROR_CHECK_WITHOUT_ABORT(wt_pipeline_deinit(&s_pipeline.graph));
    if (rgb_ready) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(media_rgb_set_enabled(&s_rgb, false));
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
}

/* ==================== [Static Functions] ================================== */
