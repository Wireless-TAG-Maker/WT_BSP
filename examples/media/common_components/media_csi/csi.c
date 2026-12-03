/**
 * @file csi.c
 * @author Wireless-Tag
 * @brief 按应用指定的布局打开 CSI，并将借出的采集帧提供给媒体管线。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "csi.h"

#include <inttypes.h>

#include "esp_check.h"
#include "esp_log.h"
#include "linux/videodev2.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t next_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);
static esp_err_t release_frame(void *context, const wt_pipeline_data_t *input);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_csi";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_csi_open_format(wt_bsp_csi_t csi, i2c_master_bus_handle_t bus,
                                const wt_bsp_csi_format_t *expected, wt_bsp_csi_format_t *actual)
{
    if (csi == NULL || bus == NULL || expected == NULL || expected->pixel_format == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(wt_bsp_csi_open(csi, bus), TAG, "open CSI capture");
    ESP_RETURN_ON_ERROR(wt_bsp_csi_set_pixel_format(csi, expected->pixel_format), TAG, "set CSI pixel format");
    wt_bsp_csi_format_t format;
    ESP_RETURN_ON_ERROR(wt_bsp_csi_get_format(csi, &format), TAG, "read CSI format");
    /* 部分 ISP 格式不报告行跨度，此时保留原始返回值供应用按所选格式解释。 */
    if ((expected->width != 0 && format.width != expected->width) ||
            (expected->height != 0 && format.height != expected->height) ||
            format.pixel_format != expected->pixel_format ||
            (expected->bytes_per_line != 0 && format.bytes_per_line != 0 &&
             format.bytes_per_line != expected->bytes_per_line)) {
        ESP_LOGE(TAG, "Unexpected CSI format: %" PRIu32 "x%" PRIu32 ", FourCC 0x%08" PRIx32 ", stride %" PRIu32,
                 format.width, format.height, format.pixel_format, format.bytes_per_line);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (actual != NULL) {
        *actual = format;
    }
    return ESP_OK;
}

esp_err_t media_csi_open(wt_bsp_csi_t csi, i2c_master_bus_handle_t bus, unsigned width, unsigned height)
{
    if (width == 0 || height == 0 || width > UINT32_MAX / 2U) {
        return ESP_ERR_INVALID_ARG;
    }
    const wt_bsp_csi_format_t packed = {
        .width = width, .height = height, .pixel_format = V4L2_PIX_FMT_UYVY, .bytes_per_line = width * 2U,
    };
    return media_csi_open_format(csi, bus, &packed, NULL);
}

wt_pipeline_source_t media_csi_source_node(media_csi_source_t *source)
{
    if (source == NULL) {
        return (wt_pipeline_source_t){0};
    }
    return (wt_pipeline_source_t){
        .node.context = source,
        .next = next_frame,
        .release = release_frame,
    };
}

esp_err_t media_csi_next(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    media_csi_source_t source = { .csi = context, .timeout_ms = MEDIA_CSI_CAPTURE_TIMEOUT_MS };
    return next_frame(&source, output, result);
}

esp_err_t media_csi_release(void *context, const wt_pipeline_data_t *input)
{
    if (context == NULL || input == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 驱动内部记录唯一借出的 DMA 缓冲，归还时由驱动找到该缓冲。 */
    return wt_bsp_csi_release_frame(context);
}

/* ==================== [Static Functions] ================================== */

static esp_err_t next_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    const media_csi_source_t *source = context;
    if (source == NULL || output == NULL || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    wt_bsp_csi_frame_t frame;
    esp_err_t err = wt_bsp_csi_acquire_frame(source->csi, &frame, source->timeout_ms);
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

static esp_err_t release_frame(void *context, const wt_pipeline_data_t *input)
{
    const media_csi_source_t *source = context;
    if (source == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return media_csi_release(source->csi, input);
}
