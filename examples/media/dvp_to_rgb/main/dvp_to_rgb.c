/**
 * @file dvp_to_rgb.c
 * @author Wireless-Tag
 * @brief 从 GC2145 图像取色并显示到板载 RGB 灯珠。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32S31) || !defined(CONFIG_WT_BSP_ENABLE_DVP) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_WT_BSP_ENABLE_RGB) || \
    !defined(CONFIG_WT_BSP_ENABLE_BUTTON) || !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || \
    !defined(CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0)
#error "DVP to RGB requires S31-TINY, DVP, I2C, RGB, button, PSRAM and app_main on CPU0. See README.md."
#endif

#include <inttypes.h>

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pipeline.h"
#include "wt_bsp.h"
#include "wt_bsp_dvp_gc2145.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define DMA_ALIGNMENT 128
#define POLL_INTERVAL_MS 10

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

static const char *TAG = "dvp_to_rgb";
static pipeline_t s_pipeline;
static media_rgb_node_t s_rgb;

/* DVP 在两块对齐的 PSRAM 缓冲之间交替采集，管线只借用已完成的帧。 */
EXT_RAM_BSS_ATTR static uint8_t s_capture[WT_BSP_DVP_BUFFER_COUNT][WT_BSP_DVP_GC2145_720P_FRAME_BYTES]
    __attribute__((aligned(DMA_ALIGNMENT)));

static const wt_bsp_dvp_buffer_t s_capture_buffers[] = {
    { .data = s_capture[0], .size = sizeof(s_capture[0]) },
    { .data = s_capture[1], .size = sizeof(s_capture[1]) },
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");

    wt_bsp_dvp_t dvp = wt_bsp_get_handle(WT_BSP_DEVICE_DVP);
    wt_bsp_i2c_t sccb = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    wt_bsp_button_t button = wt_bsp_get_handle(WT_BSP_DEVICE_BUTTON);
    wt_bsp_rgb_t rgb = wt_bsp_get_handle(WT_BSP_DEVICE_RGB);
    bool rgb_ready = false;
    esp_err_t ret;

    ESP_GOTO_ON_FALSE(dvp != NULL && sccb != NULL && button != NULL && rgb != NULL,
                     ESP_ERR_NOT_FOUND, cleanup, TAG, "Get DVP, I2C, button and RGB");
    ESP_GOTO_ON_ERROR(media_rgb_init(&s_rgb, rgb, 0), cleanup, TAG, "Initialize RGB output");
    rgb_ready = true;

    /* 在 CPU0 打开、启动和释放 DVP，让中断在安装它的核上清理。 */
    const wt_bsp_dvp_format_t expected = { .pixel_format = WT_BSP_DVP_PIX_FMT_RGB565_BE };
    wt_bsp_dvp_format_t actual;
    ESP_GOTO_ON_ERROR(media_dvp_open_format(dvp, wt_bsp_i2c_get_handle(sccb), &wt_bsp_dvp_gc2145_720p30_rgb565,
                                           &expected, &actual),
                     cleanup, TAG, "Open GC2145");
    ESP_GOTO_ON_ERROR(pipeline_connect(&s_pipeline, dvp, &actual, button, &s_rgb), cleanup, TAG, "Connect nodes");
    ESP_GOTO_ON_ERROR(wt_bsp_dvp_start(dvp, s_capture_buffers, WT_BSP_DVP_BUFFER_COUNT),
                     cleanup, TAG, "Start DVP capture");
    ESP_GOTO_ON_ERROR(wt_pipeline_start(&s_pipeline.graph), cleanup, TAG, "Start pipeline");
    ESP_LOGI(TAG, "DVP %" PRIu32 "x%" PRIu32 " RGB565 ready on %s", actual.width, actual.height,
             wt_bsp_board_get_name(wt_bsp_get_board()));

    /* 按键和管线由同一任务驱动，处理缓存颜色时无需跨任务交接。 */
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        ESP_GOTO_ON_ERROR(pipeline_step(&s_pipeline), cleanup, TAG, "Step pipeline");
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(POLL_INTERVAL_MS));
    }

cleanup:
    ESP_LOGE(TAG, "DVP to RGB stopped: %s", esp_err_to_name(ret));
    /* 先归还管线持有的帧，再由 BSP 关闭 DVP 并释放其借用的总线。 */
    ESP_RETURN_VOID_ON_ERROR(wt_pipeline_deinit(&s_pipeline.graph), TAG, "Release pipeline");
    if (rgb_ready) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(media_rgb_set_enabled(&s_rgb, false));
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
}

/* ==================== [Static Functions] ================================== */
