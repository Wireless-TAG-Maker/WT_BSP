/**
 * @file touch_draw.c
 * @author Wireless-Tag
 * @brief Draw on a MIPI DSI display with an I2C touch controller.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_DSI) || !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_WT_BSP_ENABLE_TOUCH)
#error "This example requires CONFIG_WT_BSP_ENABLE_DSI, CONFIG_WT_BSP_ENABLE_I2C and CONFIG_WT_BSP_ENABLE_TOUCH. See README.md for supported boards and settings."
#endif

#include "wt_bsp.h"

#include "esp_check.h"
#include "esp_log.h"

#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wt_bsp_dsi.h"
#include "wt_bsp_i2c.h"
#include "wt_bsp_touch.h"

/* ==================== [Defines] =========================================== */

#define CANVAS_WIDTH 480
#define CANVAS_HEIGHT 640
#define RGB888_BYTES_PER_PIXEL 3
#define BRUSH_RADIUS 4
#define BRUSH_WIDTH (2 * BRUSH_RADIUS + 1)
#define POLL_INTERVAL_MS 20
#define BACKLIGHT_PERCENT 50

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static void run_canvas(void);
static esp_err_t clear_canvas(wt_bsp_dsi_t dsi, const wt_bsp_dsi_info_t *info);
static esp_err_t draw_brush(wt_bsp_dsi_t dsi, const wt_bsp_dsi_info_t *info, int x, int y);
static esp_err_t draw_stroke(wt_bsp_dsi_t dsi, const wt_bsp_dsi_info_t *info,
                            int from_x, int from_y, int to_x, int to_y);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "touch_draw";

static uint8_t s_scanline[CANVAS_WIDTH * RGB888_BYTES_PER_PIXEL];
static uint8_t s_brush[BRUSH_WIDTH * BRUSH_WIDTH * RGB888_BYTES_PER_PIXEL];

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    ESP_LOGI(TAG, "BSP ready on %s", wt_bsp_board_get_name(wt_bsp_get_board()));

    run_canvas();

    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

static void run_canvas(void)
{
    wt_bsp_dsi_t dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    wt_bsp_touch_t touch = wt_bsp_get_handle(WT_BSP_DEVICE_TOUCH);
    if (dsi == NULL || i2c == NULL || touch == NULL) {
        ESP_LOGE(TAG, "DSI, I2C or touch is unavailable");
        return;
    }

    i2c_master_bus_handle_t bus = wt_bsp_i2c_get_handle(i2c);
    if (bus == NULL) {
        ESP_LOGE(TAG, "I2C bus is unavailable");
        return;
    }

    wt_bsp_dsi_info_t info;
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_dsi_get_info(dsi, &info), TAG, "Read display information");
    if (info.width != CANVAS_WIDTH || info.height != CANVAS_HEIGHT ||
            info.pixel_format != LCD_COLOR_FMT_RGB888 || info.bytes_per_pixel != RGB888_BYTES_PER_PIXEL) {
        ESP_LOGE(TAG, "Expected a 480 x 640 RGB888 canvas");
        return;
    }

    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_120HZ_OPTIONS(1);
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_dsi_open_with_options(dsi, &options), TAG, "Open display");
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_touch_open(touch, bus), TAG, "Open touch");
    memset(s_brush, 0xff, sizeof(s_brush));
    ESP_RETURN_VOID_ON_ERROR(clear_canvas(dsi, &info), TAG, "Clear canvas");
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_dsi_set_brightness(dsi, BACKLIGHT_PERCENT), TAG, "Set backlight");
    ESP_LOGI(TAG, "Canvas ready (%u x %u)", (unsigned int)info.width, (unsigned int)info.height);

    bool drawing = false;
    int previous_x = 0;
    int previous_y = 0;
    while (true) {
        wt_bsp_touch_point_t point;
        uint8_t count;
        ESP_RETURN_VOID_ON_ERROR(wt_bsp_touch_read_points(touch, &point, 1, &count), TAG, "Read touch");
        if (count == 0 || point.x >= info.width || point.y >= info.height) {
            drawing = false;
        } else if (!drawing) {
            ESP_RETURN_VOID_ON_ERROR(draw_brush(dsi, &info, point.x, point.y), TAG, "Draw touch point");
            ESP_LOGI(TAG, "Stroke started at (%u, %u)", (unsigned int)point.x, (unsigned int)point.y);
            previous_x = point.x;
            previous_y = point.y;
            drawing = true;
        } else if (point.x != previous_x || point.y != previous_y) {
            ESP_RETURN_VOID_ON_ERROR(draw_stroke(dsi, &info, previous_x, previous_y, point.x, point.y),
                                     TAG, "Draw stroke");
            previous_x = point.x;
            previous_y = point.y;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
    }
}

static esp_err_t clear_canvas(wt_bsp_dsi_t dsi, const wt_bsp_dsi_info_t *info)
{
    // The synchronous draw copies each black scanline into the panel buffer.
    for (int y = 0; y < info->height; ++y) {
        esp_err_t ret = wt_bsp_dsi_draw_bitmap(dsi, 0, y, info->width, y + 1,
                                               s_scanline, sizeof(s_scanline));
        if (ret != ESP_OK) {
            return ret;
        }
    }
    return ESP_OK;
}

static esp_err_t draw_brush(wt_bsp_dsi_t dsi, const wt_bsp_dsi_info_t *info, int x, int y)
{
    const int x_start = x > BRUSH_RADIUS ? x - BRUSH_RADIUS : 0;
    const int y_start = y > BRUSH_RADIUS ? y - BRUSH_RADIUS : 0;
    const int right = x + BRUSH_RADIUS + 1;
    const int bottom = y + BRUSH_RADIUS + 1;
    const int x_end = right < info->width ? right : info->width;
    const int y_end = bottom < info->height ? bottom : info->height;

    // Every pixel is white, so a clipped region can reuse the same packed buffer.
    return wt_bsp_dsi_draw_bitmap(dsi, x_start, y_start, x_end, y_end, s_brush, sizeof(s_brush));
}

static esp_err_t draw_stroke(wt_bsp_dsi_t dsi, const wt_bsp_dsi_info_t *info,
                            int from_x, int from_y, int to_x, int to_y)
{
    const int dx = to_x - from_x;
    const int dy = to_y - from_y;
    const int span = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    const int segments = (span + BRUSH_RADIUS - 1) / BRUSH_RADIUS;

    // Skip the previously drawn point and keep the new brush stamps overlapping.
    for (int i = 1; i <= segments; ++i) {
        const int x = from_x + dx * i / segments;
        const int y = from_y + dy * i / segments;
        esp_err_t ret = draw_brush(dsi, info, x, y);
        if (ret != ESP_OK) {
            return ret;
        }
    }
    return ESP_OK;
}
