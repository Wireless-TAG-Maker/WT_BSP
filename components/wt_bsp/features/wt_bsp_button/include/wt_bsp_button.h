/**
 * @file wt_bsp_button.h
 * @author Wireless-Tag
 * @brief Polled GPIO button state machine.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 *
 */

#ifndef WT_BSP_BUTTON_H
#define WT_BSP_BUTTON_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Opaque handle to a GPIO button state machine.
 */
typedef struct wt_bsp_button_obj_t *wt_bsp_button_t;

/**
 * @brief Fixed GPIO button wiring.
 */
typedef struct {
    /**
     * @brief GPIO number connected to the button.
     */
    int gpio_num;

    /**
     * @brief Logic level while pressed. Use 0 for active-low or 1 for active-high.
     */
    uint8_t active_level;

    /**
     * @brief Enable the internal pull resistor that holds the input at its inactive level.
     */
    bool enable_pull;
} wt_bsp_button_config_t;

/**
 * @brief Flags reported by a successful button poll.
 */
enum {
    /**
     * @brief The button reached the debounced pressed state.
     */
    WT_BSP_BUTTON_EVENT_PRESS = 1U << 0,

    /**
     * @brief The button reached the debounced released state.
     */
    WT_BSP_BUTTON_EVENT_RELEASE = 1U << 1,

    /**
     * @brief A sequence of one or more short clicks was reported.
     */
    WT_BSP_BUTTON_EVENT_CLICK = 1U << 2,

    /**
     * @brief The button reached the long-press threshold.
     */
    WT_BSP_BUTTON_EVENT_LONG_PRESS = 1U << 3,
};

/**
 * @brief Events reported during one poll and the current debounced state.
 */
typedef struct {
    /**
     * @brief Zero or a combination of WT_BSP_BUTTON_EVENT_* bits.
     */
    uint32_t flags;

    /**
     * @brief Number of short clicks when WT_BSP_BUTTON_EVENT_CLICK is set.
     */
    uint8_t click_count;

    /**
     * @brief Current debounced state. True while pressed.
     */
    bool pressed;
} wt_bsp_button_event_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Configure the GPIO and initialize a button state machine.
 *
 * @param[in,out] button Caller-owned, zero-initialized object from wt_bsp_button_port.h.
 * @param[in] config Fixed button wiring, copied into the object on success.
 *
 * @return ESP_OK on success.
 * @return ESP_ERR_INVALID_ARG if @p button or @p config is NULL or the GPIO or active level is invalid.
 * @return ESP_ERR_INVALID_STATE if the object has already been initialized.
 * @return An error from the GPIO driver if configuration fails.
 */
esp_err_t wt_bsp_button_init(wt_bsp_button_t button, const wt_bsp_button_config_t *config);

/**
 * @brief Copy the GPIO wiring saved at initialization.
 *
 * @param[in] button Initialized button handle. Serialize this call with initialization and deinitialization.
 * @param[out] out_config Caller-owned configuration snapshot, written on success.
 * @return ESP_OK on success.
 * @return ESP_ERR_INVALID_ARG if @p button or @p out_config is NULL.
 * @return ESP_ERR_INVALID_STATE if the button has not been initialized.
 */
esp_err_t wt_bsp_button_get_config(wt_bsp_button_t button, wt_bsp_button_config_t *out_config);

/**
 * @brief Poll from one application task, approximately every 10 ms.
 *
 * @param[in,out] button Initialized button state machine.
 * @param[out] event Events and debounced state for this poll. Flags are zero when no event occurs.
 *
 * @return ESP_OK on success.
 * @return ESP_ERR_INVALID_ARG if @p button or @p event is NULL.
 * @return ESP_ERR_INVALID_STATE if the object has not been initialized.
 *
 * @note The state machine uses 20 ms debounce, a 300 ms click gap and a 1 s long press.
 * A long press is reported once and does not count as a short click.
 */
esp_err_t wt_bsp_button_poll(wt_bsp_button_t button, wt_bsp_button_event_t *event);

/**
 * @brief Release the GPIO and reset the button state machine.
 *
 * Stop polling before calling this function. The caller retains the object storage for reuse.
 *
 * @param[in,out] button Button object to release.
 *
 * @return ESP_OK if the GPIO is released or the object was already uninitialized.
 * @return ESP_ERR_INVALID_ARG if @p button is NULL.
 * @return An error from the GPIO driver if reset fails. The object's state is retained for retry.
 */
esp_err_t wt_bsp_button_deinit(wt_bsp_button_t button);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_BUTTON_H
