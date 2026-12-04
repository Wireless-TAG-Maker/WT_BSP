/**
 * @file ppa.c
 * @author Wireless-Tag
 * @brief 通过 PPA 裁剪、缩放并旋转 RGB 或 YUV 图像，写入下游的 RGB888 帧。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "ppa.h"

#include <stdbool.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_check.h"

/* ==================== [Defines] =========================================== */

#define RGB888_BYTES_PER_PIXEL 3U
#define SCALE_STEPS_PER_UNIT   16U
#define MAX_SCALE_STEPS        4095U  // P4 的系数由 8 位整数和 4 位小数组成。
#define DMA2D_MAX_DIMENSION    16383U // DMA2D 的图像尺寸字段宽 14 位。

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static bool swaps_axes(ppa_srm_rotation_angle_t angle);
static esp_err_t open_node(media_ppa_t *node, const media_ppa_config_t *config, bool resize);
static uint16_t decimation(uint16_t source, uint16_t target);
static esp_err_t prepare_sampling(media_ppa_t *node, const media_ppa_config_t *config,
                                  uint16_t width, uint16_t height, uint16_t dx, uint16_t dy);
static esp_err_t process_strips(media_ppa_t *node, const uint8_t *input, ppa_srm_oper_config_t *operation);
static void prepare_strip(const media_ppa_t *node, const uint8_t *input, uint8_t *strip, uint16_t top, uint16_t rows);
static uint16_t sample_index(uint16_t output, uint16_t source_size, uint16_t target_size);
static uint16_t build_runs(uint16_t *runs, uint16_t source, uint16_t target, uint16_t bytes);
static bool on_done(ppa_client_handle_t client, ppa_event_data_t *event, void *context);
static uint32_t scaled_dimension(uint16_t pixels, uint16_t scale_16ths);
static size_t frame_bytes(uint16_t width, uint16_t height);
static bool buffers_overlap(const void *a, size_t a_size, const void *b, size_t b_size);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_ppa";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_ppa_open(media_ppa_t *node, const media_ppa_config_t *config)
{
    return open_node(node, config, false);
}

esp_err_t media_ppa_open_resize(media_ppa_t *node, const media_ppa_config_t *config)
{
    return open_node(node, config, true);
}

esp_err_t media_ppa_process(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output)
{
    media_ppa_t *node = context;
    if (node == NULL || input == NULL || input->data == NULL || output == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *output = (wt_pipeline_data_t){0};
    if (node->client == NULL || node->config.get_buffer == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const media_ppa_config_t *config = &node->config;
    const size_t count = (size_t)config->source_width * config->source_height;
    size_t input_size = count * RGB888_BYTES_PER_PIXEL;
    ppa_srm_color_mode_t color = PPA_SRM_COLOR_MODE_RGB888;
    if (config->input_color == MEDIA_PPA_RGB565) {
        color = PPA_SRM_COLOR_MODE_RGB565;
        input_size = count * 2;
    } else if (config->input_color == MEDIA_PPA_YUV420) {
        color = PPA_SRM_COLOR_MODE_YUV420;
        input_size = count * 3 / 2;
    }
    if (input->size != input_size) {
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
    ppa_srm_oper_config_t operation = {
        .in = {
            .buffer = input->data,
            .pic_w = config->source_width,
            .pic_h = config->source_height,
            .block_offset_x = config->crop_x,
            .block_offset_y = config->crop_y,
            .block_w = config->crop_width,
            .block_h = config->crop_height,
            .srm_cm = color,
            .yuv_range = color == PPA_SRM_COLOR_MODE_YUV420 ? config->input_yuv_range : PPA_COLOR_RANGE_LIMIT,
            .yuv_std = color == PPA_SRM_COLOR_MODE_YUV420 ? config->input_yuv_std : PPA_COLOR_CONV_STD_RGB_YUV_BT601,
        },
        .out = {
            .buffer = pixels,
            .buffer_size = capacity,
            .pic_w = config->output_width,
            .pic_h = config->output_height,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB888,
        },
        .rotation_angle = config->rotation,
        .scale_x = (float)config->scale_x_16ths / SCALE_STEPS_PER_UNIT,
        .scale_y = (float)config->scale_y_16ths / SCALE_STEPS_PER_UNIT,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    if (node->strip_rows != 0) {
        if (buffers_overlap(config->scratch, config->scratch_size, input->data, input->size) ||
                buffers_overlap(config->scratch, config->scratch_size, pixels, capacity)) {
            return ESP_ERR_INVALID_ARG;
        }
        ESP_RETURN_ON_ERROR(process_strips(node, input->data, &operation), TAG, "Resize rotated strips");
    } else {
        ESP_RETURN_ON_ERROR(ppa_do_scale_rotate_mirror(node->client, &operation), TAG, "Transform output frame");
    }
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
    if (node->event != NULL) {
        vSemaphoreDelete(node->event);
    }
    *node = (media_ppa_t){0};
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static bool swaps_axes(ppa_srm_rotation_angle_t angle)
{
    return angle == PPA_SRM_ROTATION_ANGLE_90 || angle == PPA_SRM_ROTATION_ANGLE_270;
}

static esp_err_t open_node(media_ppa_t *node, const media_ppa_config_t *config, bool resize)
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
            (unsigned)config->rotation > PPA_SRM_ROTATION_ANGLE_270 ||
            (unsigned)config->input_color > MEDIA_PPA_YUV420) {
        return ESP_ERR_INVALID_ARG;
    }
    if (config->input_color == MEDIA_PPA_YUV420) {
        if (((config->source_width | config->source_height | config->crop_x | config->crop_y |
              config->crop_width | config->crop_height) & 1U) ||
                (config->input_yuv_range != PPA_COLOR_RANGE_LIMIT && config->input_yuv_range != PPA_COLOR_RANGE_FULL) ||
                (config->input_yuv_std != PPA_COLOR_CONV_STD_RGB_YUV_BT601 &&
                 config->input_yuv_std != PPA_COLOR_CONV_STD_RGB_YUV_BT709)) {
            return ESP_ERR_INVALID_ARG;
        }
    }
    const bool rotated = swaps_axes(config->rotation);
    const uint16_t width = rotated ? config->output_height : config->output_width;
    const uint16_t height = rotated ? config->output_width : config->output_height;
    media_ppa_config_t effective = *config;
    node->strip_rows = 0;
    if (resize) {
        const uint32_t sx = width * SCALE_STEPS_PER_UNIT;
        const uint32_t sy = height * SCALE_STEPS_PER_UNIT;
        if (sx % config->crop_width == 0 && sy % config->crop_height == 0 &&
                sx / config->crop_width <= MAX_SCALE_STEPS && sy / config->crop_height <= MAX_SCALE_STEPS) {
            effective.scale_x_16ths = sx / config->crop_width;
            effective.scale_y_16ths = sy / config->crop_height;
        } else {
            if (config->scratch == NULL) {
                return ESP_ERR_INVALID_ARG;
            }
            uint16_t dx = decimation(config->crop_width, width);
            uint16_t dy = decimation(config->crop_height, height);
            /* 目标可以为奇数；先保留一对色度像素，再由硬件作最后一级二分。 */
            if (config->input_color == MEDIA_PPA_YUV420) {
                if ((width * dx) & 1U) {
                    dx = 2;
                }
                if ((height * dy) & 1U) {
                    dy = 2;
                }
            }
            effective.scale_x_16ths = SCALE_STEPS_PER_UNIT / dx;
            effective.scale_y_16ths = SCALE_STEPS_PER_UNIT / dy;
            ESP_RETURN_ON_ERROR(prepare_sampling(node, config, width, height, dx, dy), TAG, "Plan input strips");
        }
    } else if (!config->scale_x_16ths || config->scale_x_16ths > MAX_SCALE_STEPS ||
            !config->scale_y_16ths || config->scale_y_16ths > MAX_SCALE_STEPS ||
            scaled_dimension(config->crop_width, config->scale_x_16ths) != width ||
            scaled_dimension(config->crop_height, config->scale_y_16ths) != height) {
        return ESP_ERR_INVALID_ARG;
    }
    const ppa_client_config_t client_config = {.oper_type = PPA_OPERATION_SRM};
    ESP_RETURN_ON_ERROR(ppa_register_client(&client_config, &node->client), TAG, "Register PPA SRM");
    if (node->strip_rows > 0) {
        node->event = xSemaphoreCreateBinaryStatic(&node->event_storage);
        const ppa_event_callbacks_t callbacks = {.on_trans_done = on_done};
        esp_err_t ret = ppa_client_register_event_callbacks(node->client, &callbacks);
        if (ret != ESP_OK) {
            /* 注销若失败，保留句柄供 close 重试；此时不允许 process 发布缓冲。 */
            esp_err_t cleanup = media_ppa_close(node);
            return cleanup == ESP_OK ? ret : cleanup;
        }
    }
    node->config = effective;
    return ESP_OK;
}

static uint16_t decimation(uint16_t source, uint16_t target)
{
    /* 两个轴分别先做可整除的硬件降采样，保留完整视场及目标所需的分辨率。 */
    uint16_t step = 1;
    while (step < SCALE_STEPS_PER_UNIT && source % (step * 2) == 0 && source / (step * 2) >= target) {
        step *= 2;
    }
    return step;
}

static uint16_t sample_index(uint16_t output, uint16_t source_size, uint16_t target_size)
{
    /* 14 位图像尺寸使像素中心坐标的乘积可以用 uint32_t 精确表示。 */
    return ((2U * output + 1U) * source_size) / (2U * target_size);
}

static uint16_t build_runs(uint16_t *runs, uint16_t source, uint16_t target, uint16_t bytes)
{
    uint16_t count = 0;
    for (uint16_t dest = 0; dest < target;) {
        const uint16_t first = sample_index(dest++, source, target);
        uint16_t length = 1;
        while (dest < target && sample_index(dest, source, target) == first + length) {
            ++length;
            ++dest;
        }
        if (runs != NULL) {
            runs[2 * count] = first * bytes;
            runs[2 * count + 1] = length * bytes;
        }
        ++count;
    }
    return count;
}

static esp_err_t prepare_sampling(media_ppa_t *node, const media_ppa_config_t *config,
                                  uint16_t width, uint16_t height, uint16_t dx, uint16_t dy)
{
    const uint16_t group = config->input_color == MEDIA_PPA_YUV420 ? 2 : 1;
    const uint16_t bytes = config->input_color == MEDIA_PPA_RGB565 ? 2 : 3;
    if (width * dx > DMA2D_MAX_DIMENSION || height * dy > DMA2D_MAX_DIMENSION ||
            (uintptr_t)config->scratch % _Alignof(uint16_t) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    node->sample_width = width * dx;
    node->sample_height = height * dy;
    const uint16_t columns = node->sample_width / group, lines = node->sample_height / group;
    node->run_count = build_runs(NULL, config->crop_width / group, columns, bytes);
    const size_t table_size = (2U * node->run_count + lines) * sizeof(uint16_t);
    /* 128 字节兼容 P4 各缓存行配置；两个条带互不共享缓存行。 */
    const size_t alignment = 128;
    const size_t padding = (0U - ((uintptr_t)config->scratch + table_size)) & (alignment - 1);
    if (table_size + padding > config->scratch_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    const size_t plane_offset = table_size + padding;
    const size_t plane_size = ((config->scratch_size - plane_offset) / 2) & ~(alignment - 1);
    const uint16_t row_unit = dy > group ? dy : group;
    size_t rows = plane_size / (columns * bytes);
    if (rows > node->sample_height) {
        rows = node->sample_height;
    }
    node->strip_rows = rows / row_unit * row_unit;
    if (node->strip_rows == 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    node->runs = config->scratch;
    node->source_rows = node->runs + 2 * node->run_count;
    node->strips[0] = (uint8_t *)config->scratch + plane_offset;
    node->strips[1] = node->strips[0] + plane_size;
    build_runs(node->runs, config->crop_width / group, columns, bytes);
    for (uint16_t i = 0; i < lines; ++i) {
        node->source_rows[i] = config->crop_y + group * sample_index(i, config->crop_height / group, lines);
    }
    return ESP_OK;
}

static void prepare_strip(const media_ppa_t *node, const uint8_t *input, uint8_t *strip, uint16_t top, uint16_t rows)
{
    const media_ppa_config_t *config = &node->config;
    const uint16_t group = config->input_color == MEDIA_PPA_YUV420 ? 2 : 1;
    const uint16_t bytes = config->input_color == MEDIA_PPA_RGB565 ? 2 : 3;
    const size_t pitch = config->source_width / group * bytes;
    const uint8_t *left = input + config->crop_x / group * bytes;
    for (uint16_t y = top; y < top + rows; y += group) {
        const uint8_t *row = left + node->source_rows[y / group] * pitch;
        /* OUYY 与下一行的 EVYY 成对读取，共用色度的四个像素始终一起取样。 */
        for (unsigned i = 0; i < group; ++i, row += pitch) {
            for (unsigned k = 0; k < node->run_count; ++k) {
                const size_t length = node->runs[2 * k + 1];
                const uint8_t *source = row + node->runs[2 * k];
                /* 四个或八个三字节 RGB 像素或色度组可以内联复制，其他连续段按实际字节数复制。 */
                if (length == 24) {
                    __builtin_memcpy(strip, source, 24);
                } else if (length == 12) {
                    __builtin_memcpy(strip, source, 12);
                } else {
                    memcpy(strip, source, length);
                }
                strip += length;
            }
        }
    }
}

static esp_err_t process_strips(media_ppa_t *node, const uint8_t *input, ppa_srm_oper_config_t *operation)
{
    const media_ppa_config_t *config = &node->config;
    const uint16_t dy = SCALE_STEPS_PER_UNIT / config->scale_y_16ths;
    const bool rotated = swaps_axes(config->rotation);
    const bool reversed = config->rotation == PPA_SRM_ROTATION_ANGLE_270 ||
                          config->rotation == PPA_SRM_ROTATION_ANGLE_180;
    operation->in.block_offset_x = 0;
    operation->in.block_offset_y = 0;
    operation->in.pic_w = operation->in.block_w = node->sample_width;
    operation->mode = PPA_TRANS_MODE_NON_BLOCKING;
    operation->user_data = node->event;
    unsigned plane = 0;
    for (uint16_t top = 0; top < node->sample_height; top += node->strip_rows, plane ^= 1U) {
        uint16_t rows = node->sample_height - top;
        if (rows > node->strip_rows) {
            rows = node->strip_rows;
        }
        /* CPU 填另一块条带时，PPA 仍在读取上一块。下一次提交前先收齐上一事务的完成通知。 */
        prepare_strip(node, input, node->strips[plane], top, rows);
        if (top != 0) {
            xSemaphoreTake(node->event, portMAX_DELAY);
        }
        operation->in.buffer = node->strips[plane];
        operation->in.pic_h = operation->in.block_h = rows;
        const uint16_t begin = (reversed ? node->sample_height - top - rows : top) / dy;
        operation->out.block_offset_x = rotated ? begin : 0;
        operation->out.block_offset_y = rotated ? 0 : begin;
        ESP_RETURN_ON_ERROR(ppa_do_scale_rotate_mirror(node->client, operation), TAG, "Submit input strip");
    }
    xSemaphoreTake(node->event, portMAX_DELAY);
    return ESP_OK;
}

static bool IRAM_ATTR on_done(ppa_client_handle_t client, ppa_event_data_t *event, void *context)
{
    (void)client;
    (void)event;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)context, &woken);
    return woken == pdTRUE;
}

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
