/**
 * @file color_node.c
 * @author Wireless-Tag
 * @brief 对图像进行稀疏采样，输出画面的代表色。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "color_node.h"

#include <stdlib.h>

#include "esp_log.h"
#include "esp_timer.h"

/* ==================== [Defines] =========================================== */

#define SAMPLE_COLUMNS 16U
#define SAMPLE_ROWS 12U
#define COLOR_BIN_COUNT 64U
#define MIN_COLOR_DISTANCE 64
#define COLOR_SAMPLE_INTERVAL_US INT64_C(200000)
#define LED_CHANNEL_MAX 128U

/* ==================== [Typedefs] ========================================== */

_Static_assert(sizeof(media_color_rgb_t) == 3, "Pipeline RGB output must contain exactly three bytes");

typedef struct {
    unsigned count;
    unsigned red;
    unsigned green;
    unsigned blue;
} color_bin_t;

/* ==================== [Static Prototypes] ================================= */

static void sample_palette(const media_color_config_t *config, const uint8_t *pixels, media_color_rgb_t palette[2]);
static media_color_rgb_t unpack_rgb565(unsigned value);
static media_color_rgb_t average_color(const color_bin_t *bin);
static uint8_t map_led_channel(uint8_t channel);
static void publish_color(media_color_node_t *node, wt_pipeline_data_t *output);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_color";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_color_init(media_color_node_t *node, const media_color_config_t *config)
{
    if (node == NULL || config == NULL || config->read_pixel == NULL || config->width == 0 ||
            config->height == 0 || config->stride == 0 || config->stride > SIZE_MAX / config->height) {
        return ESP_ERR_INVALID_ARG;
    }
    /* 内置的两种 RGB565 解码器每像素读取 2 字节，自定义解码器的行访问范围由调用方保证。 */
    if ((config->read_pixel == media_color_read_rgb565 || config->read_pixel == media_color_read_rgb565_be) &&
            (uint64_t)config->width * 2U > config->stride) {
        return ESP_ERR_INVALID_ARG;
    }

    *node = (media_color_node_t){
        .config = *config,
        .frame_size = config->stride * config->height,
    };
    return ESP_OK;
}

esp_err_t media_color_process(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output)
{
    media_color_node_t *node = context;
    if (node == NULL || input == NULL || input->data == NULL || output == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->frame_size == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (input->size != node->frame_size) {
        return ESP_ERR_INVALID_SIZE;
    }

    const int64_t now = esp_timer_get_time();
    if (node->has_sample && now - node->sampled_at_us < COLOR_SAMPLE_INTERVAL_US) {
        /* 空输出跳过下游节点，管线仍会将帧归还给源节点。 */
        *output = (wt_pipeline_data_t){0};
        return ESP_OK;
    }

    sample_palette(&node->config, input->data, node->palette);
    if (!node->has_sample) {
        const media_color_rgb_t primary = node->palette[0];
        const media_color_rgb_t secondary = node->palette[1];
        ESP_LOGI(TAG, "Scene colors primary=#%02X%02X%02X secondary=#%02X%02X%02X",
                 (unsigned)primary.r, (unsigned)primary.g, (unsigned)primary.b,
                 (unsigned)secondary.r, (unsigned)secondary.g, (unsigned)secondary.b);
    }

    node->sampled_at_us = now;
    node->has_sample = true;
    publish_color(node, output);
    return ESP_OK;
}

esp_err_t media_color_select_next(media_color_node_t *node, wt_pipeline_data_t *output)
{
    if (node == NULL || output == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->frame_size == 0) {
        return ESP_ERR_INVALID_STATE;
    }

    node->show_secondary = !node->show_secondary;
    publish_color(node, output);
    return ESP_OK;
}

media_color_rgb_t media_color_read_rgb565(const uint8_t *row, uint32_t x)
{
    const uint8_t *pixel = row + (size_t)x * 2U;
    return unpack_rgb565(pixel[0] | ((unsigned)pixel[1] << 8));
}

media_color_rgb_t media_color_read_rgb565_be(const uint8_t *row, uint32_t x)
{
    const uint8_t *pixel = row + (size_t)x * 2U;
    return unpack_rgb565(((unsigned)pixel[0] << 8) | pixel[1]);
}

/* ==================== [Static Functions] ================================== */

static media_color_rgb_t unpack_rgb565(unsigned value)
{
    return (media_color_rgb_t){
        .r = (value >> 11) * 255U / 31U,
        .g = ((value >> 5) & 0x3FU) * 255U / 63U,
        .b = (value & 0x1FU) * 255U / 31U,
    };
}

static void sample_palette(const media_color_config_t *config, const uint8_t *pixels, media_color_rgb_t palette[2])
{
    color_bin_t bins[COLOR_BIN_COUNT] = {0};

    /* 直接计算每个网格的中心，图像小于网格数量时允许重复采样同一像素。 */
    for (uint32_t i = 0; i < SAMPLE_ROWS; ++i) {
        const uint32_t y = ((2U * i + 1U) * (uint64_t)config->height) / (2U * SAMPLE_ROWS);
        const uint8_t *row = pixels + (size_t)y * config->stride;
        for (uint32_t j = 0; j < SAMPLE_COLUMNS; ++j) {
            const uint32_t x = ((2U * j + 1U) * (uint64_t)config->width) / (2U * SAMPLE_COLUMNS);
            const media_color_rgb_t pixel = config->read_pixel(row, x);
            color_bin_t *bin = &bins[((pixel.r >> 6) << 4) | ((pixel.g >> 6) << 2) | (pixel.b >> 6)];

            ++bin->count;
            bin->red += pixel.r;
            bin->green += pixel.g;
            bin->blue += pixel.b;
        }
    }

    const color_bin_t *primary = &bins[0];
    for (unsigned i = 1; i < COLOR_BIN_COUNT; ++i) {
        if (bins[i].count > primary->count) {
            primary = &bins[i];
        }
    }
    palette[0] = average_color(primary);
    palette[1] = palette[0];

    /* 相邻色区间可能只差一点。次色至少有一个通道须与主色达到可见差异。 */
    unsigned secondary_count = 0;
    for (unsigned i = 0; i < COLOR_BIN_COUNT; ++i) {
        if (bins[i].count <= secondary_count || &bins[i] == primary) {
            continue;
        }
        const media_color_rgb_t color = average_color(&bins[i]);
        if (abs((int)color.r - palette[0].r) >= MIN_COLOR_DISTANCE ||
                abs((int)color.g - palette[0].g) >= MIN_COLOR_DISTANCE ||
                abs((int)color.b - palette[0].b) >= MIN_COLOR_DISTANCE) {
            palette[1] = color;
            secondary_count = bins[i].count;
        }
    }
}

static media_color_rgb_t average_color(const color_bin_t *bin)
{
    return (media_color_rgb_t){
        .r = bin->red / bin->count,
        .g = bin->green / bin->count,
        .b = bin->blue / bin->count,
    };
}

static uint8_t map_led_channel(uint8_t channel)
{
    /* 用平方映射降低暗部的灯珠驱动值，并限制峰值亮度。 */
    return (unsigned)channel * channel * LED_CHANNEL_MAX / (UINT8_MAX * UINT8_MAX);
}

static void publish_color(media_color_node_t *node, wt_pipeline_data_t *output)
{
    const media_color_rgb_t color = node->palette[node->show_secondary];
    node->output = (media_color_rgb_t){
        .r = map_led_channel(color.r),
        .g = map_led_channel(color.g),
        .b = map_led_channel(color.b),
    };
    /* 下游在本轮管线处理中借用节点的输出，原始帧缓冲无需继续保留。 */
    *output = (wt_pipeline_data_t){ .data = &node->output, .size = sizeof(node->output) };
}
