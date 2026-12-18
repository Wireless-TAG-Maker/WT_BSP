/**
 * @file rgb_node.c
 * @author Wireless-Tag
 * @brief 为 BSP 灯带上的一颗灯珠显示或缓存逻辑 RGB 值。
 * @version 0.1
 * @date 2026-11-30
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "rgb_node.h"

#include <string.h>

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t show_color(wt_bsp_rgb_t rgb, uint32_t pixel, wt_bsp_rgb_color_t color);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_rgb_init(media_rgb_node_t *node, wt_bsp_rgb_t rgb, uint32_t pixel)
{
    if (node == NULL || rgb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->rgb != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = show_color(rgb, pixel, (wt_bsp_rgb_color_t){0});
    if (ret == ESP_OK) {
        *node = (media_rgb_node_t){ .rgb = rgb, .pixel = pixel, .enabled = true };
    }
    return ret;
}

esp_err_t media_rgb_set_color(media_rgb_node_t *node, wt_bsp_rgb_color_t color)
{
    if (node == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->rgb == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (node->enabled) {
        esp_err_t ret = show_color(node->rgb, node->pixel, color);
        if (ret != ESP_OK) {
            return ret;
        }
    }
    node->color = color;
    return ESP_OK;
}

esp_err_t media_rgb_set_enabled(media_rgb_node_t *node, bool enabled)
{
    if (node == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->rgb == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (node->enabled == enabled) {
        return ESP_OK;
    }

    /* 熄灯时保留缓存颜色，重新点亮时即可恢复。 */
    const wt_bsp_rgb_color_t color = enabled ? node->color : (wt_bsp_rgb_color_t){0};
    esp_err_t ret = show_color(node->rgb, node->pixel, color);
    if (ret == ESP_OK) {
        node->enabled = enabled;
    }
    return ret;
}

esp_err_t media_rgb_consume(void *context, const wt_pipeline_data_t *input)
{
    if (context == NULL || input == NULL || input->data == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    wt_bsp_rgb_color_t color;
    if (input->size != sizeof(color)) {
        return ESP_ERR_INVALID_SIZE;
    }
    /* 借用的视图只保证字节可读，复制到本地变量后再按 RGB 类型访问。 */
    memcpy(&color, input->data, sizeof(color));
    return media_rgb_set_color(context, color);
}

/* ==================== [Static Functions] ================================== */

static esp_err_t show_color(wt_bsp_rgb_t rgb, uint32_t pixel, wt_bsp_rgb_color_t color)
{
    /* 只更新绑定灯珠的缓存，刷新时保留灯带上其余灯珠的颜色。 */
    esp_err_t ret = wt_bsp_rgb_set_pixel(rgb, pixel, color);
    return ret == ESP_OK ? wt_bsp_rgb_refresh(rgb) : ret;
}
