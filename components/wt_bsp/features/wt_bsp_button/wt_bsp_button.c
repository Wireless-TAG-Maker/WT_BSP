/**
 * @file wt_bsp_button.c
 * @author Wireless-Tag
 * @brief Debounced GPIO button events.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 *
 */

/* ==================== [Includes] ========================================== */

#include "wt_bsp_button_port.h"

#include <stddef.h>
#include "driver/gpio.h"
#include "esp_timer.h"

/* ==================== [Defines] =========================================== */

#define BUTTON_DEBOUNCE_US 20000
#define BUTTON_CLICK_GAP_US 300000
#define BUTTON_LONG_PRESS_US 1000000

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static void report_clicks(wt_bsp_button_t button, wt_bsp_button_event_t *event);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_button_init(wt_bsp_button_t button, const wt_bsp_button_config_t *config)
{
    if (button == NULL || config == NULL || !GPIO_IS_VALID_GPIO(config->gpio_num) || config->active_level > 1) {
        return ESP_ERR_INVALID_ARG;
    }
    if (button->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    const gpio_config_t gpio = {
        .pin_bit_mask = UINT64_C(1) << config->gpio_num,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = config->enable_pull && config->active_level == 0,
        .pull_down_en = config->enable_pull && config->active_level == 1,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&gpio);
    if (ret != ESP_OK) {
        return ret;
    }
    *button = (wt_bsp_button_obj_t){
        .config = *config,
        .sample_pressed = gpio_get_level(config->gpio_num) == config->active_level,
        .sample_changed_at = esp_timer_get_time(),
        .initialized = true,
    };
    return ESP_OK;
}

esp_err_t wt_bsp_button_get_config(wt_bsp_button_t button, wt_bsp_button_config_t *out_config)
{
    if (button == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!button->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    *out_config = button->config;
    return ESP_OK;
}

esp_err_t wt_bsp_button_poll(wt_bsp_button_t button, wt_bsp_button_event_t *event)
{
    if (button == NULL || event == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *event = (wt_bsp_button_event_t){0};
    if (!button->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    int64_t now = esp_timer_get_time();
    bool sample = gpio_get_level(button->config.gpio_num) == button->config.active_level;
    if (sample != button->sample_pressed) {
        button->sample_pressed = sample;
        button->sample_changed_at = now;
    }

    int64_t held_until = sample ? now : button->sample_changed_at;
    if (button->pressed && !button->long_reported && held_until - button->pressed_at >= BUTTON_LONG_PRESS_US) {
        report_clicks(button, event);
        event->flags |= WT_BSP_BUTTON_EVENT_LONG_PRESS;
        button->long_reported = true;
    }

    if (sample != button->pressed && now - button->sample_changed_at >= BUTTON_DEBOUNCE_US) {
        button->pressed = sample;
        if (sample) {
            if (button->sample_changed_at >= button->click_deadline) {
                report_clicks(button, event);
            }
            button->pressed_at = button->sample_changed_at;
            button->long_reported = false;
            event->flags |= WT_BSP_BUTTON_EVENT_PRESS;
        } else {
            event->flags |= WT_BSP_BUTTON_EVENT_RELEASE;
            if (!button->long_reported) {
                if (button->pending_clicks < UINT8_MAX) {
                    ++button->pending_clicks;
                }
                button->click_deadline = button->sample_changed_at + BUTTON_CLICK_GAP_US;
            }
        }
    }

    if (!button->pressed && !sample && now >= button->click_deadline) {
        report_clicks(button, event);
    }
    event->pressed = button->pressed;
    return ESP_OK;
}

esp_err_t wt_bsp_button_deinit(wt_bsp_button_t button)
{
    if (button == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!button->initialized) {
        return ESP_OK;
    }
    esp_err_t ret = gpio_reset_pin(button->config.gpio_num);
    if (ret == ESP_OK) {
        *button = (wt_bsp_button_obj_t){0};
    }
    return ret;
}

/* ==================== [Static Functions] ================================== */

static void report_clicks(wt_bsp_button_t button, wt_bsp_button_event_t *event)
{
    if (button->pending_clicks != 0) {
        event->flags |= WT_BSP_BUTTON_EVENT_CLICK;
        event->click_count = button->pending_clicks;
        button->pending_clicks = 0;
    }
}
