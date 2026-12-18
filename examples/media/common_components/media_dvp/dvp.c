/**
 * @file dvp.c
 * @author Wireless-Tag
 * @brief 打开 DVP 采集，并将借出的帧接入媒体管线。
 * @version 0.1
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "dvp.h"

#include <inttypes.h>

#include "esp_check.h"
#include "esp_log.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t source_next(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);
static esp_err_t source_release(void *context, const wt_pipeline_data_t *input);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_dvp";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_dvp_open_format(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus,
                                const wt_bsp_dvp_sensor_t *sensor, const wt_bsp_dvp_format_t *expected,
                                wt_bsp_dvp_format_t *actual)
{
    if (dvp == NULL || bus == NULL || sensor == NULL || expected == NULL || expected->pixel_format == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(wt_bsp_dvp_open(dvp, bus, sensor), TAG, "open DVP capture");
    wt_bsp_dvp_format_t format;
    ESP_RETURN_ON_ERROR(wt_bsp_dvp_get_format(dvp, &format), TAG, "read DVP format");
    if (format.pixel_format != expected->pixel_format || (expected->width && format.width != expected->width) ||
            (expected->height && format.height != expected->height) || (expected->fps && format.fps != expected->fps)) {
        ESP_LOGE(TAG, "Expected %" PRIu32 "x%" PRIu32 " at %" PRIu32 " FPS with FourCC 0x%08" PRIx32
                 ", got %" PRIu32 "x%" PRIu32 " at %" PRIu32 " FPS with FourCC 0x%08" PRIx32,
                 expected->width, expected->height, expected->fps, expected->pixel_format,
                 format.width, format.height, format.fps, format.pixel_format);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (actual != NULL) {
        *actual = format;
    }
    return ESP_OK;
}

esp_err_t media_dvp_open(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus,
                         const wt_bsp_dvp_sensor_t *sensor, uint32_t width, uint32_t height, uint32_t fps)
{
    if (width == 0 || height == 0 || fps == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    const wt_bsp_dvp_format_t expected = {
        .width = width, .height = height, .fps = fps, .pixel_format = WT_BSP_DVP_PIX_FMT_UYVY,
    };
    return media_dvp_open_format(dvp, bus, sensor, &expected, NULL);
}

wt_pipeline_source_t media_dvp_source_node(media_dvp_source_t *source)
{
    if (source == NULL) {
        return (wt_pipeline_source_t){0};
    }
    return (wt_pipeline_source_t){
        .node.context = source,
        .next = source_next,
        .release = source_release,
    };
}

esp_err_t media_dvp_next(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    media_dvp_source_t source = { .dvp = context, .timeout_ms = MEDIA_DVP_CAPTURE_TIMEOUT_MS };
    return source_next(&source, output, result);
}

esp_err_t media_dvp_release(void *context, const wt_pipeline_data_t *input)
{
    wt_bsp_dvp_t dvp = context;
    if (dvp == NULL || input == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 驱动内部记录唯一借出的 DMA 缓冲，归还时由驱动找到该缓冲。 */
    return wt_bsp_dvp_release_frame(dvp);
}

/* ==================== [Static Functions] ================================== */

static esp_err_t source_next(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    const media_dvp_source_t *source = context;
    if (source == NULL || output == NULL || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    wt_bsp_dvp_frame_t frame;
    esp_err_t err = wt_bsp_dvp_acquire_frame(source->dvp, &frame, source->timeout_ms);
    /* 等待超时只表示本轮没有帧，管线可在下一轮继续取帧。 */
    if (err == ESP_ERR_TIMEOUT) {
        *output = (wt_pipeline_data_t){0};
        *result = WT_PIPELINE_INPUT_IDLE;
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }

    *output = (wt_pipeline_data_t){ .data = frame.data, .size = frame.size };
    *result = WT_PIPELINE_INPUT_DATA;
    return ESP_OK;
}

static esp_err_t source_release(void *context, const wt_pipeline_data_t *input)
{
    const media_dvp_source_t *source = context;
    return media_dvp_release(source == NULL ? NULL : source->dvp, input);
}
