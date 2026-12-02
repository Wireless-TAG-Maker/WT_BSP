/**
 * @file dsi.c
 * @author Wireless-Tag
 * @brief Display stationary color bars with the board's default DSI settings.
 * @version 0.1
 * @date 2026-11-25
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_DSI)
#error "This example requires CONFIG_WT_BSP_ENABLE_DSI. See README.md for supported boards and settings."
#endif

#include <string.h>
#include "esp_log.h"
#include "wt_bsp.h"
#include "wt_bsp_dsi.h"

/* ==================== [Defines] =========================================== */

#define ST7102_WIDTH 480
#define RGB888_BYTES_PER_PIXEL 3
#define BACKLIGHT_PERCENT 50

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

static const char *TAG = "dsi";
static uint8_t s_scanline[ST7102_WIDTH * RGB888_BYTES_PER_PIXEL];

/* The ST7102 RGB888 frame buffer stores pixels in B, G, R byte order. */
static const uint8_t s_colors[][RGB888_BYTES_PER_PIXEL] = {
    {0, 0, 255},
    {0, 255, 255},
    {0, 255, 0},
    {255, 255, 0},
    {255, 0, 0},
    {255, 0, 255},
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    ESP_LOGI(TAG, "BSP ready on %s", wt_bsp_board_get_name(wt_bsp_get_board()));

    wt_bsp_dsi_t dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    ESP_ERROR_CHECK(dsi != NULL ? ESP_OK : ESP_ERR_NOT_FOUND);
    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_120HZ_OPTIONS(1);
    ESP_ERROR_CHECK(wt_bsp_dsi_open_with_options(dsi, &options));

    wt_bsp_dsi_info_t info;
    ESP_ERROR_CHECK(wt_bsp_dsi_get_info(dsi, &info));
    const bool supported = info.pixel_format == LCD_COLOR_FMT_RGB888 &&
                           info.bytes_per_pixel == RGB888_BYTES_PER_PIXEL &&
                           info.width == ST7102_WIDTH && info.height > 0;
    ESP_ERROR_CHECK(supported ? ESP_OK : ESP_ERR_NOT_SUPPORTED);

    const size_t color_count = sizeof(s_colors) / sizeof(s_colors[0]);
    for (size_t x = 0; x < info.width; ++x) {
        memcpy(s_scanline + x * RGB888_BYTES_PER_PIXEL, s_colors[x * color_count / info.width], RGB888_BYTES_PER_PIXEL);
    }

    // Each draw copies one row to the framebuffer before returning, so all rows share one source.
    for (int y = 0; y < info.height; ++y) {
        ESP_ERROR_CHECK(wt_bsp_dsi_draw_bitmap(dsi, 0, y, info.width, y + 1, s_scanline, sizeof(s_scanline)));
    }
    // Keep the backlight off until the entire image is ready.
    ESP_ERROR_CHECK(wt_bsp_dsi_set_brightness(dsi, BACKLIGHT_PERCENT));
    ESP_LOGI(TAG, "Displaying color bars at %u x %u RGB888", (unsigned)info.width, (unsigned)info.height);
}

/* ==================== [Static Functions] ================================== */
