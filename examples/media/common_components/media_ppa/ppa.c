/**
 * @file ppa.c
 * @author Wireless-Tag
 * @brief 使用 PPA 对 RGB888 裁剪窗口执行一次缩放，直接写入下游缓冲。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "ppa.h"

#include <stdbool.h>

#include "esp_check.h"

/* ==================== [Defines] =========================================== */

#define RGB888_BYTES_PER_PIXEL 3U
#define SCALE_STEPS_PER_UNIT   16U
#define MAX_SCALE_STEPS        4095U  // P4 的系数由 8 位整数和 4 位小数组成。
#define DMA2D_MAX_DIMENSION    16383U // DMA2D 的图像尺寸字段宽 14 位。

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static uint32_t scaled_dimension(uint16_t pixels, uint16_t scale_16ths);
static size_t frame_bytes(uint16_t width, uint16_t height);
static bool buffers_overlap(const void *a, size_t a_size, const void *b, size_t b_size);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_ppa";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_ppa_open(media_ppa_t *node, const media_ppa_config_t *config)
{
    if (node == NULL || config == NULL || config->get_buffer == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->client != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (config->source_width > DMA2D_MAX_DIMENSION || config->source_height > DMA2D_MAX_DIMENSION ||
            config->crop_width == 0 || config->crop_height == 0 ||
            config->crop_x + config->crop_width > config->source_width ||
            config->crop_y + config->crop_height > config->source_height ||
            config->output_width == 0 || config->output_width > DMA2D_MAX_DIMENSION ||
            config->output_height == 0 || config->output_height > DMA2D_MAX_DIMENSION ||
            config->scale_x_16ths == 0 || config->scale_x_16ths > MAX_SCALE_STEPS ||
            config->scale_y_16ths == 0 || config->scale_y_16ths > MAX_SCALE_STEPS) {
        return ESP_ERR_INVALID_ARG;
    }
    /* PPA 使用 1/16 精度的系数，输出尺寸按轴向下取整。 */
    if (scaled_dimension(config->crop_width, config->scale_x_16ths) != config->output_width ||
            scaled_dimension(config->crop_height, config->scale_y_16ths) != config->output_height) {
        return ESP_ERR_INVALID_ARG;
    }

    const ppa_client_config_t client_config = {
        .oper_type = PPA_OPERATION_SRM,
    };
    ESP_RETURN_ON_ERROR(ppa_register_client(&client_config, &node->client), TAG, "Register PPA SRM");
    node->config = *config;
    return ESP_OK;
}

esp_err_t media_ppa_process(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output)
{
    media_ppa_t *node = context;
    if (node == NULL || input == NULL || input->data == NULL || output == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *output = (wt_pipeline_data_t){0};
    if (node->client == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const media_ppa_config_t *config = &node->config;
    if (input->size != frame_bytes(config->source_width, config->source_height)) {
        return ESP_ERR_INVALID_SIZE;
    }
    void *pixels = NULL;
    size_t capacity = 0;
    const size_t output_size = frame_bytes(config->output_width, config->output_height);
    ESP_RETURN_ON_ERROR(config->get_buffer(config->buffer_context, &pixels, &capacity), TAG, "Borrow output frame");
    if (pixels == NULL || buffers_overlap(pixels, capacity, input->data, input->size)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (capacity < output_size) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* 从整帧首地址定位裁剪窗口，保留原始行跨度。阻塞到 DMA 写完整帧后再交给下游。 */
    const ppa_srm_oper_config_t operation = {
        .in = {
            .buffer = input->data,
            .pic_w = config->source_width,
            .pic_h = config->source_height,
            .block_offset_x = config->crop_x,
            .block_offset_y = config->crop_y,
            .block_w = config->crop_width,
            .block_h = config->crop_height,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB888,
        },
        .out = {
            .buffer = pixels,
            .buffer_size = capacity,
            .pic_w = config->output_width,
            .pic_h = config->output_height,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB888,
        },
        .scale_x = (float)config->scale_x_16ths / SCALE_STEPS_PER_UNIT,
        .scale_y = (float)config->scale_y_16ths / SCALE_STEPS_PER_UNIT,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    ESP_RETURN_ON_ERROR(ppa_do_scale_rotate_mirror(node->client, &operation), TAG, "Crop and scale into output frame");
    *output = (wt_pipeline_data_t){.data = pixels, .size = output_size};
    return ESP_OK;
}

esp_err_t media_ppa_close(media_ppa_t *node)
{
    if (node == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->client != NULL) {
        ESP_RETURN_ON_ERROR(ppa_unregister_client(node->client), TAG, "Unregister PPA SRM");
    }
    *node = (media_ppa_t){0};
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static uint32_t scaled_dimension(uint16_t pixels, uint16_t scale_16ths)
{
    return (uint32_t)pixels * scale_16ths / SCALE_STEPS_PER_UNIT;
}

static size_t frame_bytes(uint16_t width, uint16_t height)
{
    return (size_t)width * height * RGB888_BYTES_PER_PIXEL;
}

static bool buffers_overlap(const void *a, size_t a_size, const void *b, size_t b_size)
{
    const uintptr_t a_start = (uintptr_t)a;
    const uintptr_t b_start = (uintptr_t)b;
    return a_start <= b_start ? b_start - a_start < a_size : a_start - b_start < b_size;
}
