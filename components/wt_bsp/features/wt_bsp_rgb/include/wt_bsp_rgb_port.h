/**
 * @file wt_bsp_rgb_port.h
 * @author Wireless-Tag
 * @brief Caller-owned storage for an addressable RGB strip.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_RGB_PORT_H
#define WT_BSP_RGB_PORT_H

/* ==================== [Includes] ========================================== */

#include "wt_bsp_rgb.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

struct led_strip_t;

/**
 * @brief RGB strip object allocated by the BSP or an independent application.
 *
 * Zero-initialize the object before the first wt_bsp_rgb_init() call.
 */
typedef struct wt_bsp_rgb_obj_t {
    /**
     * @brief ESP-IDF LED strip handle acquired during initialization.
     */
    struct led_strip_t *strip;

    /**
     * @brief Copy of the strip configuration supplied during initialization.
     */
    wt_bsp_rgb_config_t config;
} wt_bsp_rgb_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#endif // WT_BSP_RGB_PORT_H
