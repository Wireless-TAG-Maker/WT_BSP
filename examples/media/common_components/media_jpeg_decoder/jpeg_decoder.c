/**
 * @file jpeg_decoder.c
 * @author Wireless-Tag
 * @brief 检查 JPEG 帧尺寸，将硬件解码输出直接写入下游借出的 RGB888 缓冲。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "jpeg_decoder.h"

#include <stdbool.h>

#include "esp_check.h"

/* ==================== [Defines] =========================================== */

#define JPEG_MCU_ALIGNMENT     16U
#define DMA2D_MAX_DIMENSION    16383U
#define DMA2D_MAX_INPUT_BYTES  0x0FFFFFFFU  // DMA2D 一维传输长度由两个 14 位字段组成。
#define RGB888_BYTES_PER_PIXEL 3U
#define DECODE_TIMEOUT_MS      250

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static bool supported_dimension(uint16_t pixels);
static bool buffers_overlap(const void *a, size_t a_size, const void *b, size_t b_size);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_jpeg_decoder";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_jpeg_decoder_open(media_jpeg_decoder_t *node, const media_jpeg_decoder_config_t *config)
{
    if (node == NULL || config == NULL || config->get_buffer == NULL ||
            !supported_dimension(config->width) || !supported_dimension(config->height)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->handle != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    const jpeg_decode_engine_cfg_t engine = {.timeout_ms = DECODE_TIMEOUT_MS};
    ESP_RETURN_ON_ERROR(jpeg_new_decoder_engine(&engine, &node->handle), TAG, "Open JPEG decoder");
    node->config = *config;
    return ESP_OK;
}

esp_err_t media_jpeg_decoder_process(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output)
{
    media_jpeg_decoder_t *node = context;
    if (node == NULL || input == NULL || input->data == NULL || output == NULL || input == output) {
        return ESP_ERR_INVALID_ARG;
    }
    *output = (wt_pipeline_data_t){0};
    if (node->handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (input->size == 0 || input->size > DMA2D_MAX_INPUT_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }

    const media_jpeg_decoder_config_t *config = &node->config;
    jpeg_decode_picture_info_t info;
    ESP_RETURN_ON_ERROR(jpeg_decoder_get_info(input->data, input->size, &info), TAG, "Read JPEG header");
    if (info.width != config->width || info.height != config->height) {
        return ESP_ERR_INVALID_SIZE;
    }

    void *pixels = NULL;
    size_t capacity = 0;
    const size_t frame_bytes = (size_t)config->width * config->height * RGB888_BYTES_PER_PIXEL;
    ESP_RETURN_ON_ERROR(config->get_buffer(config->buffer_context, &pixels, &capacity), TAG, "Borrow output frame");
    if (capacity < frame_bytes) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (pixels == NULL || buffers_overlap(pixels, frame_bytes, input->data, input->size)) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 面板按 B、G、R 三字节扫描。同步解码返回后，源节点可以立即收回压缩帧。 */
    const jpeg_decode_cfg_t decode = {
        .output_format = JPEG_DECODE_OUT_FORMAT_RGB888,
        .rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
        .conv_std = JPEG_YUV_RGB_CONV_STD_BT601,
    };
    uint32_t written = 0;
    ESP_RETURN_ON_ERROR(jpeg_decoder_process(node->handle, &decode, input->data, input->size,
                                             pixels, frame_bytes, &written), TAG, "Decode JPEG frame");
    if (written != frame_bytes) {
        return ESP_ERR_INVALID_SIZE;
    }
    *output = (wt_pipeline_data_t){.data = pixels, .size = written};
    return ESP_OK;
}

esp_err_t media_jpeg_decoder_close(media_jpeg_decoder_t *node)
{
    if (node == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->handle != NULL) {
        ESP_RETURN_ON_ERROR(jpeg_del_decoder_engine(node->handle), TAG, "Close JPEG decoder");
    }
    *node = (media_jpeg_decoder_t){0};
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static bool supported_dimension(uint16_t pixels)
{
    /* YUV420 的 MCU 为 16 × 16。两个轴均对齐后，DMA 写出的行长和行数正好与整帧一致。 */
    return pixels > 0 && pixels <= DMA2D_MAX_DIMENSION && pixels % JPEG_MCU_ALIGNMENT == 0;
}

static bool buffers_overlap(const void *a, size_t a_size, const void *b, size_t b_size)
{
    const uintptr_t a_start = (uintptr_t)a;
    const uintptr_t b_start = (uintptr_t)b;
    return a_start <= b_start ? b_start - a_start < a_size : a_start - b_start < b_size;
}
