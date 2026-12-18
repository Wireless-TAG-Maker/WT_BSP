/**
 * @file button_events.h
 * @author Wireless-Tag
 * @brief 将消抖后的按键事件分发给节点回调。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_BUTTON_EVENTS_H
#define WT_MEDIA_BUTTON_EVENTS_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>
#include <stdint.h>

#include "wt_bsp_button.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 按键节点逐个分发的事件。
 */
typedef enum {
    /**
     * @brief BSP 连击判定窗口结束后确认的一次短按。
     */
    MEDIA_BUTTON_SINGLE_CLICK = 1U << 0,

    /**
     * @brief BSP 在同一连击判定窗口内确认的两次短按。
     */
    MEDIA_BUTTON_DOUBLE_CLICK = 1U << 1,

    /**
     * @brief 按住时长达到长按阈值，一次持续按住只触发一次。
     */
    MEDIA_BUTTON_LONG_PRESS = 1U << 2,
} media_button_event_t;

/**
 * @brief 接收指定按键事件的同步回调配置。
 */
typedef struct {
    /**
     * @brief 回调订阅的事件掩码，由 MEDIA_BUTTON_* 事件按位或组成。
     */
    uint32_t events;

    /**
     * @brief 调用方持有的回调参数，在本次轮询返回前须保持有效，也可为 NULL。
     */
    void *context;

    /**
     * @brief 在轮询任务中处理一次订阅的按键事件。
     * @param[in,out] context 本配置提供的回调上下文。
     * @param[in] event 本次匹配的按键事件。
     * @return 成功时返回 ESP_OK，出错时返回错误码并中止本次分发。
     */
    esp_err_t (*on_event)(void *context, media_button_event_t event);
} media_button_target_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 轮询一次按键，按顺序将事件交给订阅它的回调。
 *
 * 由同一任务约每 10 ms 调用一次。BSP 负责消抖和按键时序判定。
 * 连续短按三次及以上不会产生事件。已确认的短按与长按同时上报时，先分发短按事件。
 *
 * @param[in,out] button 本次调用借用的 BSP 按键句柄，须已初始化。
 * @param[in] targets 借用的回调配置数组，在本次调用返回前须保持有效且不变。
 *                    target_count 为零时可传 NULL。
 * @param[in] target_count targets 中的配置项数量。
 * @retval ESP_OK 轮询和已触发的事件分发均成功。
 * @retval ESP_ERR_INVALID_ARG 缺少数组或必需的回调，或按键句柄为 NULL。
 * @retval ESP_ERR_INVALID_STATE BSP 按键尚未初始化。
 * @return 首个回调错误。下一次轮询继续处理新事件。
 */
esp_err_t media_button_poll(wt_bsp_button_t button, const media_button_target_t *targets, size_t target_count);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_MEDIA_BUTTON_EVENTS_H
