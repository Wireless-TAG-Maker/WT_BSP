/**
 * @file button.c
 * @author Wireless-Tag
 * @brief Poll the registered board button and report its debounced events.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 *
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_BUTTON)
#error "This example requires CONFIG_WT_BSP_ENABLE_BUTTON. See README.md for supported boards and settings."
#endif

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wt_bsp.h"
#include "wt_bsp_button.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

static const char *TAG = "button";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    ESP_LOGI(TAG, "BSP ready on %s", wt_bsp_board_get_name(wt_bsp_get_board()));

    wt_bsp_button_t button = wt_bsp_get_handle(WT_BSP_DEVICE_BUTTON);
    ESP_ERROR_CHECK(button != NULL ? ESP_OK : ESP_ERR_NOT_FOUND);
    ESP_LOGI(TAG, "Polling board button");

    while (true) {
        wt_bsp_button_event_t event;
        ESP_ERROR_CHECK(wt_bsp_button_poll(button, &event));
        if (event.flags & WT_BSP_BUTTON_EVENT_PRESS) {
            ESP_LOGI(TAG, "Button pressed");
        }
        if (event.flags & WT_BSP_BUTTON_EVENT_RELEASE) {
            ESP_LOGI(TAG, "Button released");
        }
        if (event.flags & WT_BSP_BUTTON_EVENT_CLICK) {
            ESP_LOGI(TAG, "Button clicks: %u", (unsigned int)event.click_count);
        }
        if (event.flags & WT_BSP_BUTTON_EVENT_LONG_PRESS) {
            ESP_LOGI(TAG, "Button long press");
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* ==================== [Static Functions] ================================== */
