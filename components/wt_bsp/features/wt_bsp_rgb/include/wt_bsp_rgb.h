/**
 * @file wt_bsp_rgb.h
 * @author Wireless-Tag
 * @brief Control addressable RGB LED strips.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_RGB_H
#define WT_BSP_RGB_H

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
 * @brief Opaque RGB strip handle.
 *
 * The BSP or the application that allocates the object owns it. Handles
 * obtained from the BSP are borrowed until BSP deinitialization. Serialize
 * operations on each handle.
 */
typedef struct wt_bsp_rgb_obj_t *wt_bsp_rgb_t;

/**
 * @brief LED models supported by the driver.
 */
typedef enum {
    /**
     * @brief WS2812 addressable RGB LED.
     */
    WT_BSP_RGB_MODEL_WS2812,
} wt_bsp_rgb_model_t;

/**
 * @brief Color channel order on the strip's data wire.
 */
typedef enum {
    /**
     * @brief Red, green, blue.
     */
    WT_BSP_RGB_ORDER_RGB,
    /**
     * @brief Green, red, blue.
     */
    WT_BSP_RGB_ORDER_GRB,
} wt_bsp_rgb_order_t;

/**
 * @brief Fixed RGB strip wiring and protocol.
 */
typedef struct {
    /**
     * @brief Output GPIO connected to the strip's data input.
     */
    int gpio_num;

    /**
     * @brief Number of addressable LEDs on the strip.
     */
    uint32_t led_count;

    /**
     * @brief LED model that defines the data protocol.
     */
    wt_bsp_rgb_model_t model;

    /**
     * @brief Color channel order expected by the strip.
     */
    wt_bsp_rgb_order_t order;

    /**
     * @brief Whether to invert the output signal.
     */
    bool invert_out;
} wt_bsp_rgb_config_t;

/**
 * @brief Pixel color in logical RGB order.
 */
typedef struct {
    /**
     * @brief Red channel intensity (0 to 255).
     */
    uint8_t r;

    /**
     * @brief Green channel intensity (0 to 255).
     */
    uint8_t g;

    /**
     * @brief Blue channel intensity (0 to 255).
     */
    uint8_t b;
} wt_bsp_rgb_color_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Initialize a strip driver with a blank pixel buffer.
 *
 * The strip uses RMT when available. On targets without RMT it owns
 * SPI2 exclusively until wt_bsp_rgb_deinit() succeeds. Serialize SPI2
 * setup and teardown with the lifetime of the strip on those targets.
 *
 * @param[in,out] rgb Caller-owned, zero-initialized @ref wt_bsp_rgb_obj_t object.
 * @param[in] config Fixed strip configuration used during initialization.
 *
 * @retval ESP_OK The strip is ready for use.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL or the configuration is invalid.
 * @retval ESP_ERR_INVALID_STATE The object is initialized or the required SPI2 bus is in use.
 * @retval ESP_ERR_NOT_SUPPORTED No supported LED transport is available.
 * @return Other errors are propagated from the LED strip driver.
 */
esp_err_t wt_bsp_rgb_init(wt_bsp_rgb_t rgb, const wt_bsp_rgb_config_t *config);

/**
 * @brief Copy the strip configuration supplied during initialization.
 *
 * The caller serializes this query with initialization and deinitialization.
 *
 * @param[in] rgb Initialized RGB strip handle.
 * @param[out] out_config Caller-owned configuration copy, written on success.
 * @retval ESP_OK The configuration was copied.
 * @retval ESP_ERR_INVALID_ARG The handle or output pointer is NULL.
 * @retval ESP_ERR_INVALID_STATE The strip is not initialized.
 */
esp_err_t wt_bsp_rgb_get_config(wt_bsp_rgb_t rgb, wt_bsp_rgb_config_t *out_config);

/**
 * @brief Update a buffered pixel. Call wt_bsp_rgb_refresh() to display it.
 *
 * @param[in,out] rgb Initialized RGB strip handle.
 * @param[in] index Zero-based pixel index.
 * @param[in] color Logical RGB color.
 *
 * @retval ESP_OK The pixel buffer was updated.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL or the pixel index is out of range.
 * @retval ESP_ERR_INVALID_STATE The object is not initialized.
 * @return Other errors are propagated from the LED strip driver.
 */
esp_err_t wt_bsp_rgb_set_pixel(wt_bsp_rgb_t rgb, uint32_t index, wt_bsp_rgb_color_t color);

/**
 * @brief Send the buffered pixels to the strip.
 *
 * @param[in] rgb Initialized RGB strip handle.
 *
 * @retval ESP_OK The pixel data was sent.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is not initialized.
 * @return Other errors are propagated from the LED strip driver.
 */
esp_err_t wt_bsp_rgb_refresh(wt_bsp_rgb_t rgb);

/**
 * @brief Turn the strip off and clear the pixel buffer.
 *
 * @param[in,out] rgb Initialized RGB strip handle.
 *
 * @retval ESP_OK The pixel buffer was cleared and sent to the strip.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is not initialized.
 * @return Other errors are propagated from the LED strip driver.
 */
esp_err_t wt_bsp_rgb_clear(wt_bsp_rgb_t rgb);

/**
 * @brief Release SDK resources held by an RGB strip object.
 *
 * The caller retains the object. A successful call resets an initialized
 * object for reuse. On failure, the caller can retry cleanup with the same
 * object. Release BSP-owned strips through BSP deinitialization.
 *
 * @param[in,out] rgb RGB strip object to deinitialize.
 *
 * @retval ESP_OK The object has no resources left to release.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @return Other errors are propagated from the LED strip driver.
 */
esp_err_t wt_bsp_rgb_deinit(wt_bsp_rgb_t rgb);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_RGB_H
