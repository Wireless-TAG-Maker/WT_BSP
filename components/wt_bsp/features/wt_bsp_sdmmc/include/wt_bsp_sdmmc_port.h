/**
 * @file wt_bsp_sdmmc_port.h
 * @brief Caller-owned storage for a four-bit SDMMC slot.
 * @author Wireless-Tag
 * @version 0.1
 * @date 2026-11-23
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_SDMMC_PORT_H
#define WT_BSP_SDMMC_PORT_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include "wt_bsp_sdmmc.h"
#include "esp_vfs.h"
#include "sd_protocol_types.h"
#include "sd_pwr_ctrl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Caller-owned storage for an SDMMC slot.
 *
 * @note Zero-initialize this object before its first wt_bsp_sdmmc_init() call.
 */
typedef struct wt_bsp_sdmmc_obj_t {
    /**
     * @brief Physical configuration copied during initialization.
     */
    wt_bsp_sdmmc_config_t config;

    /**
     * @brief Mounted card owned by the SDK, or NULL when unavailable.
     */
    sdmmc_card_t *card;

    /**
     * @brief On-chip LDO power-control handle held until cleanup succeeds.
     */
    sd_pwr_ctrl_handle_t power;

    /**
     * @brief Stored VFS mount path.
     */
    char path[ESP_VFS_PATH_MAX + 1];

    /**
     * @brief Whether the slot object has been initialized.
     */
    bool initialized;

    /**
     * @brief Whether cleanup still needs to reset the D3 GPIO.
     */
    bool d3_reset_pending;
} wt_bsp_sdmmc_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_SDMMC_PORT_H
