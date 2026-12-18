/**
 * @file wt_bsp_dvp_gc2145.h
 * @author Wireless-Tag
 * @brief GC2145 720p30 sensor profiles for native DVP capture.
 * @version 0.1
 * @date 2026-11-26
 *
 * SPDX-FileCopyrightText: 2026 Wireless-Tag
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef WT_BSP_DVP_GC2145_H
#define WT_BSP_DVP_GC2145_H

/* ==================== [Includes] ========================================== */

#include "wt_bsp_dvp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief Active width of the GC2145 720p mode, in pixels.
 */
#define WT_BSP_DVP_GC2145_720P_WIDTH 1280U

/**
 * @brief Active height of the GC2145 720p mode, in pixels.
 */
#define WT_BSP_DVP_GC2145_720P_HEIGHT 720U

/**
 * @brief Minimum capacity of each packed 720p UYVY or RGB565 frame buffer, in bytes.
 * @note Follow the DVP capture API for DMA memory and alignment requirements.
 */
#define WT_BSP_DVP_GC2145_720P_FRAME_BYTES \
    (WT_BSP_DVP_GC2145_720P_WIDTH * WT_BSP_DVP_GC2145_720P_HEIGHT * 2U)

/* ==================== [Typedefs] ========================================== */

/* ==================== [Global Variables] ================================== */

/**
 * @brief Static GC2145 profile for 1280 by 720 UYVY at a nominal 30 fps.
 *
 * Requires a continuous 24 MHz XCLK. Use its address when opening a DVP
 * object. The profile remains valid for the lifetime of the program.
 */
extern const wt_bsp_dvp_sensor_t wt_bsp_dvp_gc2145_720p30;

/**
 * @brief Static GC2145 profile for 1280 by 720 big-endian RGB565 at a nominal 30 fps.
 *
 * Requires a continuous 24 MHz XCLK. Use its address when opening a DVP
 * object. The profile remains valid for the lifetime of the program.
 * The captured bytes store the high byte of each pixel first.
 */
extern const wt_bsp_dvp_sensor_t wt_bsp_dvp_gc2145_720p30_rgb565;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_BSP_DVP_GC2145_H
