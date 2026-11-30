/**
 * @file button_events.c
 * @author Wireless-Tag
 * @brief 将 BSP 按键事件同步分发给节点回调。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "button_events.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t dispatch(const media_button_target_t *targets, size_t target_count, media_button_event_t event);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_button_poll(wt_bsp_button_t button, const media_button_target_t *targets, size_t target_count)
{
    if (targets == NULL && target_count != 0) {
        return ESP_ERR_INVALID_ARG;
    }

    wt_bsp_button_event_t event;
    esp_err_t err = wt_bsp_button_poll(button, &event);
    if (err != ESP_OK) {
        return err;
    }

    /* 同一次轮询可能同时确认上一次短按和本次长按，先分发较早的短按事件。 */
    if (event.flags & WT_BSP_BUTTON_EVENT_CLICK) {
        switch (event.click_count) {
        case 1:
            err = dispatch(targets, target_count, MEDIA_BUTTON_SINGLE_CLICK);
            break;
        case 2:
            err = dispatch(targets, target_count, MEDIA_BUTTON_DOUBLE_CLICK);
            break;
        default:
            break;
        }
    }
    if (err == ESP_OK && (event.flags & WT_BSP_BUTTON_EVENT_LONG_PRESS)) {
        return dispatch(targets, target_count, MEDIA_BUTTON_LONG_PRESS);
    }
    return err;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t dispatch(const media_button_target_t *targets, size_t target_count, media_button_event_t event)
{
    for (size_t i = 0; i < target_count; ++i) {
        const media_button_target_t *target = &targets[i];
        if ((target->events & event) == 0) {
            continue;
        }
        if (target->on_event == NULL) {
            return ESP_ERR_INVALID_ARG;
        }
        esp_err_t err = target->on_event(target->context, event);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}
