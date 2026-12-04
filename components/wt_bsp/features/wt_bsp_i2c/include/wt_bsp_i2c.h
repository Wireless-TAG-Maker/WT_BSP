/**
 * @file wt_bsp_i2c.h
 * @author Wireless-Tag
 * @brief Own an ESP-IDF I2C master bus and lend its handle to devices.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_I2C_H
#define WT_BSP_I2C_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include "driver/i2c_types.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Opaque handle to a caller-owned I2C master bus object.
 *
 * The caller serializes initialization, handle access and cleanup. Stop all
 * borrowers before releasing the bus.
 */
typedef struct wt_bsp_i2c_obj_t *wt_bsp_i2c_t;

/**
 * @brief Main-peripheral I2C master port and fixed bus wiring.
 */
typedef struct {
    /**
     * @brief Hardware master port index, or -1 to select a free main port.
     */
    int port;

    /**
     * @brief Output-capable GPIO wired to the open-drain SDA signal.
     */
    int sda_gpio;

    /**
     * @brief Output-capable GPIO wired to the open-drain SCL signal.
     */
    int scl_gpio;

    /**
     * @brief Whether to enable the internal pull-up on both lines.
     */
    bool enable_internal_pullup;
} wt_bsp_i2c_config_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Create and own an ESP-IDF I2C master bus using the default clock.
 *
 * Each attached device chooses its own link speed. The caller can reuse the
 * configuration storage after return.
 *
 * @param[in,out] i2c Caller-owned, zero-initialized @ref wt_bsp_i2c_obj_t object.
 * @param[in] config Master port and pin configuration. SDA and SCL must differ.
 * @retval ESP_OK The bus is ready to lend to device drivers.
 * @retval ESP_ERR_INVALID_ARG A parameter, port, or GPIO assignment is invalid.
 * @retval ESP_ERR_INVALID_STATE The object already owns a bus.
 * @return Other errors are propagated from the ESP-IDF I2C driver.
 */
esp_err_t wt_bsp_i2c_init(wt_bsp_i2c_t i2c, const wt_bsp_i2c_config_t *config);

/**
 * @brief Copy the master bus configuration supplied during initialization.
 *
 * A port value of -1 represents the original request for automatic port selection.
 * The caller serializes this query with initialization and deinitialization.
 *
 * @param[in] i2c Initialized bus object.
 * @param[out] out_config Caller-owned configuration copy, written on success.
 * @retval ESP_OK The configuration was copied.
 * @retval ESP_ERR_INVALID_ARG The handle or output pointer is NULL.
 * @retval ESP_ERR_INVALID_STATE The object has no initialized bus.
 */
esp_err_t wt_bsp_i2c_get_config(wt_bsp_i2c_t i2c, wt_bsp_i2c_config_t *out_config);

/**
 * @brief Borrow the native ESP-IDF master bus handle.
 *
 * The bus object owns the handle. Borrowers release their attached devices and
 * stop using the handle before the owner calls wt_bsp_i2c_deinit().
 *
 * @param[in] i2c Initialized bus object.
 * @return Borrowed bus handle, or NULL if the object has no bus.
 */
i2c_master_bus_handle_t wt_bsp_i2c_get_handle(wt_bsp_i2c_t i2c);

/**
 * @brief Release the owned bus and make the static object reusable.
 *
 * Release all attached devices and finish transfers before calling. If bus
 * removal fails, the object retains the handle so cleanup can be retried.
 *
 * @param[in,out] i2c Bus object to release.
 * @retval ESP_OK The bus is released or the object already has no bus.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE An I2C device is still attached to the bus.
 * @return Other errors are propagated from the ESP-IDF I2C driver.
 */
esp_err_t wt_bsp_i2c_deinit(wt_bsp_i2c_t i2c);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_I2C_H
