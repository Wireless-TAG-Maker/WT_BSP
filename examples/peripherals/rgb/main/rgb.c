/**
 * @file rgb.c
 * @author Wireless-Tag
 * @brief Cycle the board's RGB LED through red, green and blue.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_RGB)
#error "This example requires CONFIG_WT_BSP_ENABLE_RGB. See README.md for supported boards and settings."
#endif

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wt_bsp.h"
#include "wt_bsp_rgb.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

static const char *TAG = "rgb";

static const struct {
    const char *name;
    wt_bsp_rgb_color_t color;
} s_colors[] = {
    { .name = "red", .color = { .r = 16 } },
    { .name = "green", .color = { .g = 16 } },
    { .name = "blue", .color = { .b = 16 } },
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    ESP_LOGI(TAG, "BSP ready on %s", wt_bsp_board_get_name(wt_bsp_get_board()));

    wt_bsp_rgb_t rgb = wt_bsp_get_handle(WT_BSP_DEVICE_RGB);
    ESP_ERROR_CHECK(rgb != NULL ? ESP_OK : ESP_ERR_NOT_FOUND);
    for (;;) {
        for (size_t i = 0; i < sizeof(s_colors) / sizeof(s_colors[0]); ++i) {
            ESP_ERROR_CHECK(wt_bsp_rgb_set_pixel(rgb, 0, s_colors[i].color));
            ESP_ERROR_CHECK(wt_bsp_rgb_refresh(rgb));
            ESP_LOGI(TAG, "RGB color: %s", s_colors[i].name);
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
}

/* ==================== [Static Functions] ================================== */
