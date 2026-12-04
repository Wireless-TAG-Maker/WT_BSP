/**
 * @file wt_bsp_touch.h
 * @author Wireless-Tag
 * @brief Poll an I2C touch controller and borrow its native handle.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_TOUCH_H
#define WT_BSP_TOUCH_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_types.h"
#include "esp_err.h"
#include "esp_lcd_touch.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Opaque I2C touch controller handle.
 *
 * The caller owns the object and serializes access to it and to its native
 * handle. Read and lifecycle operations belong in task context.
 */
typedef struct wt_bsp_touch_obj_t *wt_bsp_touch_t;

/**
 * @brief Touch controller selection.
 */
typedef enum {
    /**
     * @brief Sitronix ST7123 operated by polling over I2C.
     */
    WT_BSP_TOUCH_MODEL_ST7123,
} wt_bsp_touch_model_t;

/**
 * @brief Controller model, address, touch area, and coordinate transforms.
 */
typedef struct {
    /**
     * @brief Controller model matching the attached touch module.
     */
    wt_bsp_touch_model_t model;

    /**
     * @brief Unshifted 7-bit I2C address in the range 0x08 through 0x77.
     * The standard ST7123 address is 0x55.
     */
    uint8_t i2c_address;

    /**
     * @brief Native touch area width in pixels, used for X mirroring.
     */
    uint16_t width;

    /**
     * @brief Native touch area height in pixels, used for Y mirroring.
     */
    uint16_t height;

    /**
     * @brief Exchange the reported X and Y axes after mirroring.
     */
    bool swap_xy;

    /**
     * @brief Mirror the native X coordinate around the configured X extent.
     */
    bool mirror_x;

    /**
     * @brief Mirror the native Y coordinate around the configured Y extent.
     */
    bool mirror_y;
} wt_bsp_touch_config_t;

/**
 * @brief One native touch sample with coordinates and strength.
 *
 * Strength is reported in controller units. A tracking ID is available when
 * the underlying controller driver implements tracking.
 */
typedef esp_lcd_touch_point_data_t wt_bsp_touch_point_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Validate and copy a touch configuration without accessing hardware.
 *
 * @param[in,out] touch Caller-owned, zero-initialized @ref wt_bsp_touch_obj_t object.
 * @param[in] config Controller configuration to copy. The area must be nonzero.
 * @retval ESP_OK The touch object is configured.
 * @retval ESP_ERR_INVALID_ARG The handle, model, address, or area is invalid.
 * @retval ESP_ERR_INVALID_STATE The object is already configured or needs cleanup.
 */
esp_err_t wt_bsp_touch_init(wt_bsp_touch_t touch, const wt_bsp_touch_config_t *config);

/**
 * @brief Copy the controller and coordinate configuration supplied at initialization.
 *
 * @param[in] touch Initialized touch object.
 * @param[out] out_config Caller-owned storage for the configuration copy, written on success.
 * @retval ESP_OK The configuration was copied.
 * @retval ESP_ERR_INVALID_ARG An argument is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is uninitialized.
 *
 * @note Available after initialization, including before open and after close.
 *       Serialize this call with initialization and deinitialization.
 */
esp_err_t wt_bsp_touch_get_config(wt_bsp_touch_t touch, wt_bsp_touch_config_t *out_config);

/**
 * @brief Probe the configured controller and open it on a borrowed I2C bus.
 *
 * The caller supplies a powered module and a live I2C master bus. The driver
 * acquires the panel IO and touch controller. Keep the bus live until close
 * succeeds. If rollback fails during open, retry cleanup with close before
 * opening again or releasing the bus.
 *
 * @param[in,out] touch Configured touch object.
 * @param[in] bus Borrowed ESP-IDF I2C master bus handle.
 * @retval ESP_OK The controller is ready for polling.
 * @retval ESP_ERR_INVALID_ARG Either handle is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is unconfigured, open, or needs cleanup.
 * @retval ESP_ERR_NOT_FOUND The configured I2C address did not acknowledge the probe.
 * @return Other errors are propagated from the I2C and touch drivers.
 */
esp_err_t wt_bsp_touch_open(wt_bsp_touch_t touch, i2c_master_bus_handle_t bus);

/**
 * @brief Release the touch controller and its panel IO, keeping the configuration.
 *
 * Stop polling and detach any native handle consumer, including an LVGL input
 * device, before closing. If cleanup fails, retry with the same object and
 * keep the borrowed I2C bus live. The caller manages the bus lifetime.
 *
 * @param[in,out] touch Touch object whose resources will be released.
 * @retval ESP_OK The owned resources are released or were already released.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @return Other errors are propagated from the touch and panel IO drivers.
 */
esp_err_t wt_bsp_touch_close(wt_bsp_touch_t touch);

/**
 * @brief Read one sample and copy the current touch points to the caller's array.
 *
 * The array is valid through the returned point count. Read through a single
 * consumer because fetching points consumes the controller driver's sample.
 * When LVGL owns polling, read touches from that input device.
 *
 * @param[in,out] touch Open touch object.
 * @param[out] points Caller-owned array of at least capacity elements.
 * @param[in] capacity Array capacity in points, greater than zero.
 * @param[out] count Number of points returned, set to zero on error or idle.
 * The returned count is limited by the array and SDK touch point capacities.
 * @retval ESP_OK The read completed. A zero count means no touch is reported.
 * @retval ESP_ERR_INVALID_ARG A handle or output pointer is NULL, or capacity is zero.
 * @retval ESP_ERR_INVALID_STATE The controller is closed or unavailable.
 * @return Other errors are propagated from the touch driver.
 */
esp_err_t wt_bsp_touch_read_points(wt_bsp_touch_t touch, wt_bsp_touch_point_t *points,
                                  uint8_t capacity, uint8_t *count);

/**
 * @brief Borrow the native touch handle for integration with an input consumer.
 *
 * The feature owns the handle. The borrower may use it between a successful
 * open and the beginning of close or deinit. Detach the consumer before either
 * operation, and give it exclusive polling access while attached.
 *
 * @param[in] touch Open touch object.
 * @return The borrowed touch handle, or NULL if touch is unavailable.
 */
esp_lcd_touch_handle_t wt_bsp_touch_get_handle(wt_bsp_touch_t touch);

/**
 * @brief Close the touch controller and clear its configuration for reuse.
 *
 * Follow the resource lifetime requirements of wt_bsp_touch_close(). If
 * cleanup fails, retry with the same object. The caller retains the storage.
 *
 * @param[in,out] touch Touch object to deinitialize.
 * @retval ESP_OK The object is ready to be configured again.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @return Other errors are propagated from the touch and panel IO drivers.
 */
esp_err_t wt_bsp_touch_deinit(wt_bsp_touch_t touch);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_TOUCH_H
