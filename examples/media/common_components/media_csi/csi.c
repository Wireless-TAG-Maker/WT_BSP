/**
 * @file csi.c
 * @author Wireless-Tag
 * @brief 向媒体管线提供 CSI 采集的紧密排列 UYVY 帧。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "csi.h"

#include "esp_check.h"
#include "esp_log.h"
#include "linux/videodev2.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_csi";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_csi_open(wt_bsp_csi_t csi, i2c_master_bus_handle_t bus, unsigned width, unsigned height)
{
    if (csi == NULL || bus == NULL || width == 0 || height == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(wt_bsp_csi_open(csi, bus), TAG, "open CSI capture");
    ESP_RETURN_ON_ERROR(wt_bsp_csi_set_pixel_format(csi, V4L2_PIX_FMT_UYVY), TAG, "set CSI output to UYVY");
    wt_bsp_csi_format_t format;
    ESP_RETURN_ON_ERROR(wt_bsp_csi_get_format(csi, &format), TAG, "read CSI format");
    /* 下游按每像素 2 字节读取连续数据。驱动返回 0 表示未报告行跨度。 */
    if (format.width != width || format.height != height || format.pixel_format != V4L2_PIX_FMT_UYVY ||
            (format.bytes_per_line != 0 && format.bytes_per_line != width * 2U)) {
        ESP_LOGE(TAG, "CSI must produce packed %ux%u UYVY. Check the sensor mode.", width, height);
        return ESP_ERR_NOT_SUPPORTED;
    }

    return ESP_OK;
}

esp_err_t media_csi_next(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    wt_bsp_csi_t csi = context;
    if (csi == NULL || output == NULL || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    wt_bsp_csi_frame_t frame;
    esp_err_t err = wt_bsp_csi_acquire_frame(csi, &frame, MEDIA_CSI_CAPTURE_TIMEOUT_MS);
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

esp_err_t media_csi_release(void *context, const wt_pipeline_data_t *input)
{
    wt_bsp_csi_t csi = context;
    if (csi == NULL || input == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 驱动内部记录唯一借出的 DMA 缓冲，归还时由驱动找到该缓冲。 */
    return wt_bsp_csi_release_frame(csi);
}

/* ==================== [Static Functions] ================================== */
