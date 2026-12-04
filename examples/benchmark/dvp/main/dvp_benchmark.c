/**
 * @file dvp_benchmark.c
 * @author Wireless-Tag
 * @brief Capture GC2145 frames using BSP DVP and caller-owned PSRAM buffers.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_WT_BSP_ENABLE_DVP) || \
    !defined(CONFIG_SPIRAM) || !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || \
    !defined(CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0)
#error "This example requires WT BSP I2C and DVP, PSRAM external BSS, and main task affinity to CPU0. See README.md."
#endif

#include <inttypes.h>

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "wt_bsp.h"
#include "wt_bsp_dvp.h"
#include "wt_bsp_dvp_gc2145.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define FRAME_ALIGNMENT_BYTES 128
#define FRAME_TIMEOUT_MS 2000
#define MEASURED_FRAME_COUNT 31

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t capture_camera(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "dvp_benchmark";

/* Each UYVY frame occupies an integral number of PSRAM cache lines. */
EXT_RAM_BSS_ATTR static uint8_t s_frame_buffers[WT_BSP_DVP_BUFFER_COUNT][WT_BSP_DVP_GC2145_720P_FRAME_BYTES]
    __attribute__((aligned(FRAME_ALIGNMENT_BYTES)));

static const wt_bsp_dvp_buffer_t s_buffers[] = {
    { .data = s_frame_buffers[0], .size = sizeof(s_frame_buffers[0]) },
    { .data = s_frame_buffers[1], .size = sizeof(s_frame_buffers[1]) },
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    /* app_main stays on CPU0 so the DVP lifecycle and GDMA ISR share a CPU. */
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    ESP_LOGI(TAG, "BSP ready on %s", wt_bsp_board_get_name(wt_bsp_get_board()));

    wt_bsp_dvp_t dvp = wt_bsp_get_handle(WT_BSP_DEVICE_DVP);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    esp_err_t result = capture_camera(dvp, wt_bsp_i2c_get_handle(i2c));

    /* Close the sensor before BSP deinitialization releases the borrowed SCCB bus. */
    if (dvp != NULL) {
        ESP_RETURN_VOID_ON_ERROR(wt_bsp_dvp_close(dvp), TAG, "Close camera");
    }
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "DVP capture complete");
    }
}

/* ==================== [Static Functions] ================================== */

static esp_err_t capture_camera(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus)
{
    ESP_RETURN_ON_FALSE(dvp != NULL && bus != NULL, ESP_ERR_INVALID_STATE, TAG, "DVP or I2C0 unavailable");
    ESP_RETURN_ON_ERROR(wt_bsp_dvp_open(dvp, bus, &wt_bsp_dvp_gc2145_720p30), TAG, "Open GC2145");

    wt_bsp_dvp_format_t format;
    ESP_RETURN_ON_ERROR(wt_bsp_dvp_get_format(dvp, &format), TAG, "Read camera format");
    ESP_LOGI(TAG, "GC2145 %" PRIu32 "x%" PRIu32 " UYVY, nominal %" PRIu32 " FPS",
             format.width, format.height, format.fps);

    ESP_RETURN_ON_ERROR(wt_bsp_dvp_start(dvp, s_buffers, WT_BSP_DVP_BUFFER_COUNT), TAG, "Start capture");

    wt_bsp_dvp_frame_t frame;
    ESP_RETURN_ON_ERROR(wt_bsp_dvp_acquire_frame(dvp, &frame, FRAME_TIMEOUT_MS), TAG, "Acquire first frame");
    size_t frame_bytes = frame.size;
    uint32_t crc32 = esp_rom_crc32_le(0, frame.data, (uint32_t)frame_bytes);
    ESP_RETURN_ON_ERROR(wt_bsp_dvp_release_frame(dvp), TAG, "Release first frame");
    ESP_LOGI(TAG, "First frame %zu bytes, CRC32 %08" PRIx32, frame_bytes, crc32);

    /* Measure the span between DMA completion timestamps after inspecting the first frame. */
    int64_t first_timestamp_us = 0;
    int64_t last_timestamp_us = 0;
    for (unsigned i = 0; i < MEASURED_FRAME_COUNT; ++i) {
        ESP_RETURN_ON_ERROR(wt_bsp_dvp_acquire_frame(dvp, &frame, FRAME_TIMEOUT_MS), TAG, "Acquire frame");
        int64_t timestamp_us = frame.timestamp_us;
        ESP_RETURN_ON_ERROR(wt_bsp_dvp_release_frame(dvp), TAG, "Release frame");
        if (i == 0) {
            first_timestamp_us = timestamp_us;
        }
        last_timestamp_us = timestamp_us;
    }

    ESP_RETURN_ON_ERROR(wt_bsp_dvp_stop(dvp), TAG, "Stop capture");
    int64_t elapsed_us = last_timestamp_us - first_timestamp_us;
    ESP_RETURN_ON_FALSE(elapsed_us > 0, ESP_ERR_INVALID_STATE, TAG, "Invalid frame timestamps");
    double fps = (MEASURED_FRAME_COUNT - 1) * 1000000.0 / elapsed_us;
    ESP_LOGI(TAG, "Captured %u frames in %" PRId64 " ms, %.2f FPS",
             (unsigned)MEASURED_FRAME_COUNT, elapsed_us / 1000, fps);
    return ESP_OK;
}
