/**
 * @file wt_bsp_csi_power_port.h
 * @author Wireless-Tag
 * @brief Caller-owned storage for a CSI module enable GPIO.
 * @version 0.1
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_CSI_POWER_PORT_H
#define WT_BSP_CSI_POWER_PORT_H

/* ==================== [Includes] ========================================== */

#include "wt_bsp_csi.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Static object that owns the configured CSI module enable GPIO.
 * @note Zero-initialize the object before calling wt_bsp_csi_power_init().
 *       The driver manages these fields until wt_bsp_csi_power_deinit() succeeds.
 */
typedef struct wt_bsp_csi_power_obj_t {
    /**
     * @brief Enable GPIO, active level and startup timing saved during initialization.
     */
    wt_bsp_csi_power_config_t config;

    /**
     * @brief True when the GPIO is configured and the module startup delay has elapsed.
     */
    bool initialized;
} wt_bsp_csi_power_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#endif // WT_BSP_CSI_POWER_PORT_H
