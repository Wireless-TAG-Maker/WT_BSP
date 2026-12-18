/**
 * @file wt_bsp_rgb.c
 * @author Wireless-Tag
 * @brief ESP-IDF RMT and SPI driver adapter for addressable RGB LED strips.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "wt_bsp_rgb_port.h"

#include <stddef.h>
#include "driver/gpio.h"
#include "led_strip.h"
#include "soc/soc_caps.h"

#if !SOC_RMT_SUPPORTED && SOC_GPSPI_SUPPORTED
#include "esp_private/spi_common_internal.h"
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_rgb_init(wt_bsp_rgb_t rgb, const wt_bsp_rgb_config_t *config)
{
    if (rgb == NULL || config == NULL || !GPIO_IS_VALID_OUTPUT_GPIO(config->gpio_num) || config->led_count == 0 ||
            config->model != WT_BSP_RGB_MODEL_WS2812 ||
            (config->order != WT_BSP_RGB_ORDER_RGB && config->order != WT_BSP_RGB_ORDER_GRB)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (rgb->strip != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

#if SOC_RMT_SUPPORTED || SOC_GPSPI_SUPPORTED
    const led_strip_config_t strip_config = {
        .strip_gpio_num = config->gpio_num,
        .max_leds = config->led_count,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = config->order == WT_BSP_RGB_ORDER_GRB ?
                                  LED_STRIP_COLOR_COMPONENT_FMT_GRB : LED_STRIP_COLOR_COMPONENT_FMT_RGB,
        .flags.invert_out = config->invert_out,
    };
    led_strip_handle_t strip = NULL;
#if SOC_RMT_SUPPORTED
    const led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10000000,
    };
    esp_err_t ret = led_strip_new_rmt_device(&strip_config, &rmt_config, &strip);
#else
    /* led_strip owns the entire bus and can free it on a failed init.
     * Reject even an idle, already initialized bus before handing it over. */
    if (spi_bus_get_attr(SPI2_HOST) != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const led_strip_spi_config_t spi_config = {
        .clk_src = SPI_CLK_SRC_DEFAULT,
        .spi_bus = SPI2_HOST,
        .flags.with_dma = true,
    };
    esp_err_t ret = led_strip_new_spi_device(&strip_config, &spi_config, &strip);
#endif
    if (ret == ESP_OK) {
        *rgb = (wt_bsp_rgb_obj_t){ .strip = strip, .config = *config };
    }
    return ret;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t wt_bsp_rgb_get_config(wt_bsp_rgb_t rgb, wt_bsp_rgb_config_t *out_config)
{
    if (rgb == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (rgb->strip == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = rgb->config;
    return ESP_OK;
}

esp_err_t wt_bsp_rgb_set_pixel(wt_bsp_rgb_t rgb, uint32_t index, wt_bsp_rgb_color_t color)
{
    if (rgb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (rgb->strip == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (index >= rgb->config.led_count) {
        return ESP_ERR_INVALID_ARG;
    }
    return led_strip_set_pixel(rgb->strip, index, color.r, color.g, color.b);
}

esp_err_t wt_bsp_rgb_refresh(wt_bsp_rgb_t rgb)
{
    if (rgb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return rgb->strip == NULL ? ESP_ERR_INVALID_STATE : led_strip_refresh(rgb->strip);
}

esp_err_t wt_bsp_rgb_clear(wt_bsp_rgb_t rgb)
{
    if (rgb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return rgb->strip == NULL ? ESP_ERR_INVALID_STATE : led_strip_clear(rgb->strip);
}

esp_err_t wt_bsp_rgb_deinit(wt_bsp_rgb_t rgb)
{
    if (rgb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (rgb->strip == NULL) {
        return ESP_OK;
    }
    esp_err_t ret = led_strip_del(rgb->strip);
    if (ret == ESP_OK) {
        *rgb = (wt_bsp_rgb_obj_t){0};
    }
    return ret;
}

/* ==================== [Static Functions] ================================== */
