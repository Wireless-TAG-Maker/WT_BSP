/**
 * @file wt_bsp_dsi_port.h
 * @author Wireless-Tag
 * @brief Caller-owned storage for a MIPI DSI display.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_DSI_PORT_H
#define WT_BSP_DSI_PORT_H

/* ==================== [Includes] ========================================== */

#include "wt_bsp_dsi.h"

#include "esp_lcd_mipi_dsi.h"
#include "esp_ldo_regulator.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief DSI display object allocated by the caller.
 *
 * Define a zero-initialized static object and use the public functions to
 * manage its resources. The driver owns the fields during its lifetime.
 */
typedef struct wt_bsp_dsi_obj_t {
    /**
     * @brief Copy of the configuration used to acquire and release resources.
     */
    wt_bsp_dsi_config_t config;

    /**
     * @brief Acquired LDO channel powering the DSI PHY, when configured.
     */
    esp_ldo_channel_handle_t phy_ldo;

    /**
     * @brief Acquired DSI bus handle.
     */
    esp_lcd_dsi_bus_handle_t bus;

    /**
     * @brief Acquired DBI command interface handle.
     */
    esp_lcd_panel_io_handle_t io;

    /**
     * @brief Acquired ST7102 display panel handle.
     */
    esp_lcd_panel_handle_t panel;

    /**
     * @brief Whether the driver configured the panel reset GPIO.
     */
    bool reset_configured;

    /**
     * @brief Whether the backlight LEDC timer needs to be released.
     */
    bool backlight_timer_configured;

    /**
     * @brief Whether the backlight LEDC channel needs to be released.
     */
    bool backlight_channel_configured;

    /**
     * @brief Whether the object holds a valid panel and wiring configuration.
     */
    bool initialized;

    /**
     * @brief Whether the display is open and operations can use its resources.
     */
    bool opened;
} wt_bsp_dsi_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#endif // WT_BSP_DSI_PORT_H
