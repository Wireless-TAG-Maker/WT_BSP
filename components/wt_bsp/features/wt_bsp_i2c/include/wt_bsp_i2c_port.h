/**
 * @file wt_bsp_i2c_port.h
 * @author Wireless-Tag
 * @brief Caller-owned storage for an I2C master bus.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_I2C_PORT_H
#define WT_BSP_I2C_PORT_H

/* ==================== [Includes] ========================================== */

#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Static object that owns one ESP-IDF I2C master bus.
 *
 * Zero-initialize the object before the first call to wt_bsp_i2c_init().
 * The component manages its fields until wt_bsp_i2c_deinit() succeeds.
 */
typedef struct wt_bsp_i2c_obj_t {
    /**
     * @brief Owned master bus handle, or NULL when the bus is released.
     */
    i2c_master_bus_handle_t bus;

    /**
     * @brief Copy of the master bus configuration supplied during initialization.
     */
    wt_bsp_i2c_config_t config;
} wt_bsp_i2c_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#endif // WT_BSP_I2C_PORT_H
