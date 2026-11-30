/**
 * @file wt_bsp_button_port.h
 * @author Wireless-Tag
 * @brief Caller-owned storage for a GPIO button.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 *
 */

#ifndef WT_BSP_BUTTON_PORT_H
#define WT_BSP_BUTTON_PORT_H

/* ==================== [Includes] ========================================== */

#include "wt_bsp_button.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Caller-owned storage for the button configuration and state machine.
 *
 * Zero-initialize before the first call to wt_bsp_button_init().
 */
typedef struct wt_bsp_button_obj_t {
    /**
     * @brief Copy of the GPIO wiring supplied during initialization.
     */
    wt_bsp_button_config_t config;

    /**
     * @brief Time in microseconds when the current raw GPIO sample began.
     */
    int64_t sample_changed_at;

    /**
     * @brief Sample timestamp in microseconds for the last debounced press.
     */
    int64_t pressed_at;

    /**
     * @brief End of the click gap in microseconds after the last short release.
     */
    int64_t click_deadline;

    /**
     * @brief Number of accumulated short clicks awaiting reporting.
     */
    uint8_t pending_clicks;

    /**
     * @brief Pressed state of the most recent raw GPIO sample.
     */
    bool sample_pressed;

    /**
     * @brief Current debounced pressed state.
     */
    bool pressed;

    /**
     * @brief Whether the long-press event has been reported for the current press.
     */
    bool long_reported;

    /**
     * @brief Whether the GPIO and state machine are initialized.
     */
    bool initialized;
} wt_bsp_button_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_BUTTON_PORT_H
