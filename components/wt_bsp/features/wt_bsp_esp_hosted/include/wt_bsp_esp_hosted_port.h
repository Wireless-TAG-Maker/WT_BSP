/**
 * @file wt_bsp_esp_hosted_port.h
 * @author Wireless-Tag
 * @brief Caller-owned static storage for the ESP-Hosted feature.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_ESP_HOSTED_PORT_H
#define WT_BSP_ESP_HOSTED_PORT_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include "wt_bsp_esp_hosted.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Static object whose fields are managed by the ESP-Hosted feature.
 *
 * Zero-initialize before first use and retain the storage until deinit succeeds.
 */
typedef struct wt_bsp_esp_hosted_obj_t {
    /**
     * @brief Board configuration copied during initialization.
     */
    wt_bsp_esp_hosted_config_t config;
    /**
     * @brief True when the transport has initialized and connected.
     */
    bool initialized;
} wt_bsp_esp_hosted_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#endif // WT_BSP_ESP_HOSTED_PORT_H
