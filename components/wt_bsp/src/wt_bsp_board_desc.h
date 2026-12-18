/**
 * @file wt_bsp_board_desc.h
 * @author cangyu (sky.kirto@qq.com)
 * @brief Private descriptor shared by the BSP and the generated board source.
 * @version 0.1
 * @date 2026-06-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_BOARD_DESC_H
#define WT_BSP_BOARD_DESC_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>

#include "wt_bsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Lifecycle binding and board-owned storage for a named device.
 */
typedef struct {
    wt_bsp_driver_kind_t driver;

    /**
     * @brief Pointer to the feature's zero-initialized static object.
     */
    void *object;

    esp_err_t (*init)(wt_bsp_device_id_t id, wt_bsp_driver_kind_t driver);
    esp_err_t (*deinit)(wt_bsp_device_id_t id, wt_bsp_driver_kind_t driver);
} wt_bsp_device_desc_t;

/**
 * @brief Immutable description of the selected board and its enabled devices.
 */
typedef struct {
    wt_bsp_board_info_t info;

    /**
     * @brief Zero-initialized, statically stored board info object.
     */
    wt_bsp_board_t board_info;

    /**
     * @brief Device descriptors indexed by device ID. NULL when no devices are enabled.
     */
    const wt_bsp_device_desc_t *devices;

    size_t device_count;
} wt_bsp_board_desc_t;

/* ==================== [Global Variables] ================================== */

/**
 * @brief Static descriptor of the selected board, defined in generated C.
 */
extern const wt_bsp_board_desc_t wt_bsp_selected_board;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_BOARD_DESC_H
