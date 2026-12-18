/**
 * @file wt_bsp_csi_port.h
 * @author Wireless-Tag
 * @brief Caller-owned storage for a MIPI CSI capture object.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_CSI_PORT_H
#define WT_BSP_CSI_PORT_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>

#include "wt_bsp_csi.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Zero-initialize this object before wt_bsp_csi_init().
 * @note The driver manages these fields. Frame storage and the I2C bus belong to the caller.
 */
typedef struct wt_bsp_csi_obj_t {
    wt_bsp_csi_config_t config;          /**< Saved configuration for opening the device. */
    const wt_bsp_csi_buffer_t *buffers;  /**< Descriptors borrowed until buffer-queue release. */
    size_t buffer_count;                 /**< Number of descriptors borrowed by capture. */
    size_t frame_capacity;               /**< Exact aligned transfer size reported by ESP Video. */
    uint32_t acquired_index;             /**< Index of the frame currently borrowed by the caller. */
    int fd;                              /**< Video file descriptor, or -1 after initialization and when closed. */
    esp_err_t close_error;               /**< Terminal error if VFS consumed the descriptor but failed to close the device. */
    bool initialized;                    /**< True after the configuration has been saved. */
    bool buffers_requested;              /**< True while the driver holds USERPTR queue metadata. */
    bool streaming;                      /**< True after successful stream-on. */
    bool frame_acquired;                 /**< True while the caller holds a frame. */
} wt_bsp_csi_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#endif // WT_BSP_CSI_PORT_H
