/**
 * @file wt_bsp_csi.h
 * @author Wireless-Tag
 * @brief MIPI CSI camera capture on a caller-owned I2C bus.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_CSI_H
#define WT_BSP_CSI_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/** @brief Handle to a CSI object stored by the caller. */
typedef struct wt_bsp_csi_obj_t *wt_bsp_csi_t;

/**
 * @brief Handle to caller-owned storage for a module enable GPIO.
 */
typedef struct wt_bsp_csi_power_obj_t *wt_bsp_csi_power_t;

/**
 * @brief Board-level enable signal and startup timing for a CSI camera connector.
 */
typedef struct {
    /**
     * @brief Dedicated output-capable GPIO connected to the module enable input.
     */
    int enable_gpio;

    /**
     * @brief Drive high to enable the module when true, or low when false.
     */
    bool enable_active_high;

    /**
     * @brief Minimum startup delay in milliseconds before creating the shared bus. Zero skips the delay.
     */
    uint32_t startup_delay_ms;
} wt_bsp_csi_power_config_t;

/** @brief Signals and bus settings used by the camera sensor driver. Use distinct GPIOs when both are present. */
typedef struct {
    uint32_t sccb_freq_hz;  /**< SCCB clock frequency in Hz, from 1 to 400000. */
    int reset_gpio;        /**< Sensor reset GPIO, or -1 when absent. */
    int pwdn_gpio;         /**< Sensor power-down GPIO, or -1 when absent. */
} wt_bsp_csi_config_t;

/** @brief Active video format negotiated with ESP Video. */
typedef struct {
    uint32_t width;           /**< Frame width in pixels. */
    uint32_t height;          /**< Frame height in pixels. */
    uint32_t pixel_format;    /**< V4L2 pixel format FourCC from linux/videodev2.h. */
    uint32_t bytes_per_line;  /**< Stride in bytes, or zero when unreported by the driver. */
} wt_bsp_csi_format_t;

/** @brief Caller-owned static storage for one DMA frame buffer. */
typedef struct {
    void *data;   /**< Writable buffer in the memory region required by the CSI driver. */
    size_t size;  /**< Buffer capacity in bytes. */
} wt_bsp_csi_buffer_t;

/** @brief Read-only view of a captured frame. */
typedef struct {
    const uint8_t *data;  /**< Pixels valid until the frame is successfully released. */
    size_t size;          /**< Number of valid bytes in the frame. */
} wt_bsp_csi_frame_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Drive the CSI module enable GPIO and wait for the board-configured startup time.
 * @param[in,out] power Caller-owned object declared using wt_bsp_csi_power_port.h. Zero-initialize it before use.
 * @param[in] config Enable signal and startup delay, copied on success.
 * @retval ESP_OK The GPIO is active and the startup delay has elapsed.
 * @retval ESP_ERR_INVALID_ARG A required pointer, GPIO or startup delay is invalid.
 * @retval ESP_ERR_INVALID_STATE The object already owns an enabled GPIO.
 * @return Other errors from the GPIO driver.
 * @note Call from a task before creating the shared I2C bus. Keep the GPIO enabled until the bus is released.
 *       Serialize lifecycle calls and dedicate the GPIO to this object for its lifetime.
 */
esp_err_t wt_bsp_csi_power_init(wt_bsp_csi_power_t power, const wt_bsp_csi_power_config_t *config);

/**
 * @brief Copy the board-level power configuration supplied during initialization.
 *
 * @param[in] power Initialized CSI power object.
 * @param[out] out_config Caller-owned destination, written on success.
 * @retval ESP_OK The configuration was copied.
 * @retval ESP_ERR_INVALID_ARG Either pointer is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is not initialized.
 * @note Serialize this query with initialization and deinitialization of the same object.
 */
esp_err_t wt_bsp_csi_power_get_config(wt_bsp_csi_power_t power, wt_bsp_csi_power_config_t *out_config);

/**
 * @brief Release the module enable GPIO and reset the caller-owned object.
 * @param[in,out] power Power object. Keep its storage valid until cleanup succeeds.
 * @retval ESP_OK The GPIO is released or the object was already idle.
 * @retval ESP_ERR_INVALID_ARG The power handle is NULL or the stored GPIO is invalid.
 * @return Other GPIO errors with the object retained for cleanup retry.
 * @note Close the CSI device and release the shared I2C bus before calling this function.
 */
esp_err_t wt_bsp_csi_power_deinit(wt_bsp_csi_power_t power);

/**
 * @brief Save camera configuration in a zero-initialized CSI object.
 * @param[in,out] csi Caller-owned object declared using wt_bsp_csi_port.h.
 * @param[in] config Sensor signals and bus frequency, copied on success.
 * @return ESP_OK, ESP_ERR_INVALID_ARG for invalid arguments or ESP_ERR_INVALID_STATE if already initialized.
 * @note Serialize calls for the same object from one application task or with an application lock.
 */
esp_err_t wt_bsp_csi_init(wt_bsp_csi_t csi, const wt_bsp_csi_config_t *config);

/**
 * @brief Copy the sensor wiring and bus configuration supplied during initialization.
 *
 * Available after initialization, including while the CSI device is closed.
 * @param[in] csi Initialized CSI object.
 * @param[out] out_config Caller-owned destination, written on success.
 * @retval ESP_OK The configuration was copied.
 * @retval ESP_ERR_INVALID_ARG Either pointer is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is not initialized.
 * @note Serialize this query with initialization and deinitialization of the same object.
 */
esp_err_t wt_bsp_csi_get_config(wt_bsp_csi_t csi, wt_bsp_csi_config_t *out_config);

/**
 * @brief Probe and open the ESP Video MIPI CSI device with an existing master bus.
 * @param[in,out] csi Initialized CSI object.
 * @param[in] bus Borrowed I2C master bus, valid until the object is successfully closed.
 * @return ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE if already owned, ESP_ERR_NOT_FOUND
 *         if the configured sensor is missing, or an ESP Video error.
 * @note Configure the sensor in ESP Video's camera sensor menu. When the connector has
 *       a module enable signal, initialize it before creating the shared I2C bus.
 *       ESP Video has a process-wide lifecycle. Use this CSI component as its sole lifecycle owner.
 *       If opening fails and cleanup could not complete, call wt_bsp_csi_close() before opening again.
 */
esp_err_t wt_bsp_csi_open(wt_bsp_csi_t csi, i2c_master_bus_handle_t bus);

/**
 * @brief Read the current capture format before or during streaming.
 * @param[in] csi Open CSI object.
 * @param[out] format Receives the active capture format on success.
 * @return ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE or an ESP Video error.
 */
esp_err_t wt_bsp_csi_get_format(wt_bsp_csi_t csi, wt_bsp_csi_format_t *format);

/**
 * @brief Select the output pixel format for the sensor's current frame size.
 * @param[in,out] csi Open CSI object that is not streaming or holding a buffer queue.
 * @param[in] pixel_format V4L2 pixel format FourCC from linux/videodev2.h.
 * @return ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_NOT_SUPPORTED if the
 *         output format could not be negotiated, or an ESP Video error.
 * @note Set the format before querying the required buffer size.
 */
esp_err_t wt_bsp_csi_set_pixel_format(wt_bsp_csi_t csi, uint32_t pixel_format);

/**
 * @brief Query the minimum capacity of each frame buffer in the active format.
 * @param[in,out] csi Open CSI object with no streaming session or outstanding buffer queue.
 * @param[out] size Receives the aligned minimum buffer capacity in bytes on success.
 * @return ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE or an ESP Video error.
 * @note If releasing the temporary queue fails, call wt_bsp_csi_stop() to retry cleanup.
 */
esp_err_t wt_bsp_csi_get_buffer_size(wt_bsp_csi_t csi, size_t *size);

/**
 * @brief Queue static frame buffers and start capture.
 * @param[in,out] csi Open CSI object with its capture format configured.
 * @param[in] buffers Array of descriptors for distinct, non-overlapping frame buffers. Use writable,
 *                   DMA-capable memory with the SDK's cache alignment. The array and storage must
 *                   stay valid and unchanged by the caller until wt_bsp_csi_stop() succeeds.
 * @param[in] buffer_count Number of entries in buffers, from 2 to 255.
 * @return ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_SIZE, ESP_ERR_INVALID_STATE or an ESP Video error.
 * @note After a start failure, call wt_bsp_csi_stop() before reusing the supplied buffers.
 */
esp_err_t wt_bsp_csi_start(wt_bsp_csi_t csi, const wt_bsp_csi_buffer_t *buffers, size_t buffer_count);

/**
 * @brief Wait for a captured frame in the calling task. Only one frame can be borrowed at a time.
 * @param[in,out] csi Streaming CSI object.
 * @param[out] frame Receives a read-only view on success. Its pixels remain valid until release.
 * @param[in] timeout_ms Maximum wait in milliseconds, up to INT32_MAX and rounded down to the SDK
 *                       tick resolution. Use 0 to poll.
 * @return ESP_OK, ESP_ERR_TIMEOUT if no frame arrived, ESP_ERR_INVALID_RESPONSE for a bad frame,
 *         ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE or an ESP Video error.
 */
esp_err_t wt_bsp_csi_acquire_frame(wt_bsp_csi_t csi, wt_bsp_csi_frame_t *frame, uint32_t timeout_ms);

/**
 * @brief Return the borrowed frame buffer to the capture queue.
 * @param[in,out] csi Streaming CSI object that has an outstanding borrowed frame.
 * @return ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE or an ESP Video error.
 * @note The frame view is invalid after success. If queueing fails, the frame remains borrowed and release can be retried.
 */
esp_err_t wt_bsp_csi_release_frame(wt_bsp_csi_t csi);

/**
 * @brief Stop capture and release the driver's buffer queue.
 * @param[in,out] csi CSI object. Return any borrowed frame before calling.
 * @return ESP_OK if stopped or already idle, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE if a frame
 *         is still borrowed, or an ESP Video error. Retry a failed stop before changing the buffers.
 */
esp_err_t wt_bsp_csi_stop(wt_bsp_csi_t csi);

/**
 * @brief Stop capture, close the video device and release CSI resources while preserving configuration.
 * @param[in,out] csi CSI object. Return any borrowed frame before calling.
 * @return ESP_OK if closed or already idle, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE if a frame
 *         is still borrowed, or an ESP Video error. The caller can release the borrowed I2C bus on success.
 * @note If POSIX close itself fails, ESP-IDF has already consumed the file descriptor. The CSI instance
 *       retains its exclusive ownership and returns that error on subsequent close attempts.
 */
esp_err_t wt_bsp_csi_close(wt_bsp_csi_t csi);

/**
 * @brief Close the CSI device and reset the caller-owned object.
 * @param[in,out] csi CSI object. Its storage remains owned by the caller.
 * @return ESP_OK if reset, or the corresponding wt_bsp_csi_close() error with the state preserved.
 */
esp_err_t wt_bsp_csi_deinit(wt_bsp_csi_t csi);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_CSI_H
