/**
 * @file wt_bsp_touch.c
 * @author Wireless-Tag
 * @brief Poll the ST7123 touch controller on a shared I2C bus.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "wt_bsp_touch_port.h"

#include <stddef.h>
#include "driver/i2c_master.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch_st7123.h"
#include "esp_log.h"

/* ==================== [Defines] =========================================== */

#define WT_BSP_TOUCH_I2C_TIMEOUT_MS 200
#define ST7123_MAX_TOUCHES_REG 0x0009
#define ST7123_ADVANCED_INFO_REG 0x0010
#define ST7123_FIRST_COORD_REG 0x0014
#define ST7123_COORDINATES_READY (1U << 3)
#define ST7123_COORDINATE_VALID (1U << 7)
#define ST7123_COORDINATE_HIGH_MASK 0x3f
#define ST7123_REPORT_BYTES 7
#define ST7123_MAX_REPORTS 10
#define ST7123_FALLBACK_REPORTS 5

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t read_st7123_register(esp_lcd_panel_io_handle_t io, uint16_t reg, void *data, size_t size);
static esp_err_t read_st7123_data(esp_lcd_touch_handle_t handle);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wt_bsp_touch";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_touch_init(wt_bsp_touch_t touch, const wt_bsp_touch_config_t *config)
{
    if (touch == NULL || config == NULL || config->model != WT_BSP_TOUCH_MODEL_ST7123 ||
        config->i2c_address < 0x08 || config->i2c_address > 0x77 ||
        config->width == 0 || config->height == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (touch->initialized || touch->handle != NULL || touch->io != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    touch->config = *config;
    touch->initialized = true;
    return ESP_OK;
}

esp_err_t wt_bsp_touch_get_config(wt_bsp_touch_t touch, wt_bsp_touch_config_t *out_config)
{
    if (touch == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!touch->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = touch->config;
    return ESP_OK;
}

esp_err_t wt_bsp_touch_open(wt_bsp_touch_t touch, i2c_master_bus_handle_t bus)
{
    if (touch == NULL || bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!touch->initialized || touch->handle != NULL || touch->io != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    const wt_bsp_touch_config_t *config = &touch->config;
    esp_err_t ret = i2c_master_probe(bus, config->i2c_address, WT_BSP_TOUCH_I2C_TIMEOUT_MS);
    if (ret != ESP_OK) {
        return ret;
    }

    /* Keep the controller's 16-bit register format and bound each transfer. */
    esp_lcd_panel_io_i2c_config_t io_config = ESP_LCD_TOUCH_IO_I2C_ST7123_CONFIG();
    io_config.dev_addr = config->i2c_address;
    io_config.transaction_timeout_ms = WT_BSP_TOUCH_I2C_TIMEOUT_MS;
    ret = esp_lcd_new_panel_io_i2c(bus, &io_config, &touch->io);
    if (ret != ESP_OK) {
        return ret;
    }

    /* The module is powered by the caller and read in polling mode. */
    const esp_lcd_touch_config_t controller_config = {
        .x_max = config->width,
        .y_max = config->height,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,
        .flags = {
            .swap_xy = config->swap_xy,
            .mirror_x = config->mirror_x,
            .mirror_y = config->mirror_y,
        },
    };
    ret = esp_lcd_touch_new_i2c_st7123(touch->io, &controller_config, &touch->handle);
    if (ret != ESP_OK) {
        esp_err_t cleanup_ret = wt_bsp_touch_close(touch);
        if (cleanup_ret != ESP_OK) {
            ESP_LOGE(TAG, "Touch open rollback failed: %s", esp_err_to_name(cleanup_ret));
        }
        return ret;
    }

    // Bound device-reported lengths before exposing the native SDK handle.
    touch->handle->read_data = read_st7123_data;
    touch->opened = true;
    return ESP_OK;
}

esp_err_t wt_bsp_touch_close(wt_bsp_touch_t touch)
{
    if (touch == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Release the controller before its IO and preserve any failed release for retry. */
    touch->opened = false;
    if (touch->handle != NULL) {
        esp_err_t ret = esp_lcd_touch_del(touch->handle);
        if (ret != ESP_OK) {
            return ret;
        }
        touch->handle = NULL;
    }
    if (touch->io != NULL) {
        esp_err_t ret = esp_lcd_panel_io_del(touch->io);
        if (ret != ESP_OK) {
            return ret;
        }
        touch->io = NULL;
    }
    return ESP_OK;
}

esp_err_t wt_bsp_touch_read_points(wt_bsp_touch_t touch, wt_bsp_touch_point_t *points,
                                  uint8_t capacity, uint8_t *count)
{
    if (count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *count = 0;
    if (touch == NULL || points == NULL || capacity == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!touch->opened) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = esp_lcd_touch_read_data(touch->handle);
    if (ret != ESP_OK) {
        return ret;
    }

    /* The SDK uses the requested capacity to size its temporary arrays. */
    uint8_t limit = CONFIG_ESP_LCD_TOUCH_MAX_POINTS;
    uint8_t max_points = capacity < limit ? capacity : limit;
    uint8_t point_count = 0;
    ret = esp_lcd_touch_get_data(touch->handle, points, &point_count, max_points);
    if (ret == ESP_OK) {
        *count = point_count;
    }
    return ret;
}

esp_lcd_touch_handle_t wt_bsp_touch_get_handle(wt_bsp_touch_t touch)
{
    return touch != NULL && touch->opened ? touch->handle : NULL;
}

esp_err_t wt_bsp_touch_deinit(wt_bsp_touch_t touch)
{
    esp_err_t ret = wt_bsp_touch_close(touch);
    if (ret == ESP_OK) {
        *touch = (wt_bsp_touch_obj_t){0};
    }
    return ret;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t read_st7123_register(esp_lcd_panel_io_handle_t io, uint16_t reg, void *data, size_t size)
{
    esp_err_t ret = esp_lcd_panel_io_rx_param(io, reg, data, size);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ST7123 register 0x%04x read failed: %s", (unsigned int)reg, esp_err_to_name(ret));
    }
    return ret;
}

static esp_err_t read_st7123_data(esp_lcd_touch_handle_t handle)
{
    uint8_t status = 0;
    uint8_t report_count = 0;
    uint8_t reports[ST7123_MAX_REPORTS][ST7123_REPORT_BYTES];

    esp_err_t ret = read_st7123_register(handle->io, ST7123_ADVANCED_INFO_REG, &status, sizeof(status));
    if (ret == ESP_OK && (status & ST7123_COORDINATES_READY)) {
        ret = read_st7123_register(handle->io, ST7123_MAX_TOUCHES_REG, &report_count, sizeof(report_count));
        if (ret == ESP_OK) {
            /* Fall back to five report slots when the controller reports an invalid limit. */
            if (report_count == 0 || report_count > ST7123_MAX_REPORTS) {
                report_count = ST7123_FALLBACK_REPORTS;
            }
            ret = read_st7123_register(handle->io, ST7123_FIRST_COORD_REG,
                                       reports, report_count * sizeof(reports[0]));
        }
    }
    if (ret != ESP_OK) {
        report_count = 0;
    }

    portENTER_CRITICAL(&handle->data.lock);
    uint8_t points = 0;
    for (uint8_t i = 0; i < report_count && points < CONFIG_ESP_LCD_TOUCH_MAX_POINTS; ++i) {
        const uint8_t *report = reports[i];
        if (!(report[0] & ST7123_COORDINATE_VALID)) {
            continue;
        }

        uint16_t x = ((report[0] & ST7123_COORDINATE_HIGH_MASK) << 8) | report[1];
        uint16_t y = ((report[2] & ST7123_COORDINATE_HIGH_MASK) << 8) | report[3];
        if (x >= handle->config.x_max || y >= handle->config.y_max) {
            continue;
        }
        handle->data.coords[points++] = (esp_lcd_touch_point_data_t){
            .x = x,
            .y = y,
            .strength = report[4],
        };
    }
    handle->data.points = points;
    portEXIT_CRITICAL(&handle->data.lock);

    return ret;
}
