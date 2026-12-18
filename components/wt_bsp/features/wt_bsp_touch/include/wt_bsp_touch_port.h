/**
 * @file wt_bsp_touch_port.h
 * @author Wireless-Tag
 * @brief Caller-owned storage for an I2C touch controller.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_TOUCH_PORT_H
#define WT_BSP_TOUCH_PORT_H

/* ==================== [Includes] ========================================== */

#include "wt_bsp_touch.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Static storage for one touch controller object.
 *
 * Define a zero-initialized static object. The driver manages its fields from
 * initialization until deinitialization succeeds.
 */
typedef struct wt_bsp_touch_obj_t {
    /**
     * @brief Configuration copied by wt_bsp_touch_init().
     */
    wt_bsp_touch_config_t config;

    /**
     * @brief Owned panel IO registered on the caller's I2C bus.
     */
    esp_lcd_panel_io_handle_t io;

    /**
     * @brief Owned controller handle used for polling and native integration.
     */
    esp_lcd_touch_handle_t handle;

    /**
     * @brief Whether the configuration is ready for opening the controller.
     */
    bool initialized;

    /**
     * @brief Whether the controller is open and can serve reads.
     */
    bool opened;
} wt_bsp_touch_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#endif // WT_BSP_TOUCH_PORT_H
