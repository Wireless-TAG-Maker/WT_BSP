/**
 * @file wt_bsp_dvp_port.h
 * @author Wireless-Tag
 * @brief Static object storage and sensor operations for DVP integrations.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_DVP_PORT_H
#define WT_BSP_DVP_PORT_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>

#include "esp_cam_ctlr.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "wt_bsp_dvp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Constant capture mode and its sensor-specific SCCB operations.
 *
 * Hooks run in task context with XCLK running, borrow the SCCB device for
 * each call, and return ESP_OK or propagate an appropriate esp_err_t.
 */
struct wt_bsp_dvp_sensor_t {
    /**
     * @brief Active frame geometry, pixel format, and nominal FPS.
     */
    wt_bsp_dvp_format_t format;
    /**
     * @brief Required master clock frequency in Hz.
     */
    uint32_t xclk_hz;
    /**
     * @brief Unshifted seven-bit SCCB address.
     */
    uint8_t sccb_address;
    /**
     * @brief Number of complete startup frames to discard before returning frames.
     */
    uint8_t startup_discard;
    /**
     * @brief Probe and configure the sensor, leaving its stream disabled.
     */
    esp_err_t (*configure)(i2c_master_dev_handle_t device);
    /**
     * @brief Set the sensor output state. Disabling must be safe to retry.
     */
    esp_err_t (*set_stream)(i2c_master_dev_handle_t device, bool enable);
    /**
     * @brief Invert the receiver's PCLK input for this mode. False keeps the default sampling edge.
     */
    bool invert_pclk;
};

/**
 * @brief Internal queue entry describing a completed application buffer.
 */
typedef struct {
    /**
     * @brief Index into the application's DMA buffer array.
     */
    uint32_t index;
    /**
     * @brief Time of frame completion on the ESP timer clock in microseconds.
     */
    int64_t timestamp_us;
} wt_bsp_dvp_completed_t;

/**
 * @brief Caller-owned DVP storage. Declare a zero-initialized static object.
 *
 * The implementation owns all members between init and deinit. Keep the
 * object in internal RAM since it is also used from the DMA interrupt.
 */
struct wt_bsp_dvp_obj_t {
    /**
     * @brief Copied wiring and borrowed constant sensor mode.
     */
    wt_bsp_dvp_config_t config;
    const wt_bsp_dvp_sensor_t *sensor;

    /**
     * @brief Resources owned from open until close, retained on cleanup failure.
     */
    esp_cam_ctlr_handle_t controller;
    i2c_master_dev_handle_t sccb;
    esp_pm_lock_handle_t pm_lock;
    BaseType_t controller_core;
    uint32_t saved_core_clock;
    uint64_t routed_gpios;
    bool pm_lock_held;
    bool owns_core_clock;
    bool owns_pll_f120m;
    bool owns_apll;
    bool owns_module;
    bool xclk_enabled;

    /**
     * @brief Borrowed DMA buffers and queues for available and completed entries.
     */
    void *buffers[WT_BSP_DVP_BUFFER_COUNT];
    size_t frame_size;
    size_t buffer_size;
    size_t alignment;
    StaticQueue_t free_queue_storage;
    StaticQueue_t ready_queue_storage;
    uint8_t free_entries[WT_BSP_DVP_BUFFER_COUNT * sizeof(uint32_t)];
    uint8_t ready_entries[WT_BSP_DVP_BUFFER_COUNT * sizeof(wt_bsp_dvp_completed_t)];
    QueueHandle_t free_queue;
    QueueHandle_t ready_queue;
    uint32_t borrowed_index;
    uint8_t startup_remaining;

    /**
     * @brief Lifecycle state and interrupt-side frame admission flag.
     */
    bool initialized;
    bool is_open;
    bool controller_enabled;
    bool dma_started;
    bool sensor_streaming;
    bool accepts_frames;
};

/**
 * @brief Static storage type for a DVP capture object.
 */
typedef struct wt_bsp_dvp_obj_t wt_bsp_dvp_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_BSP_DVP_PORT_H
