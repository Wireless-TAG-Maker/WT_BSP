/**
 * @file wt_bsp_dvp.h
 * @author Wireless-Tag
 * @brief Native DVP capture with caller-owned frame storage and SCCB bus.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_DVP_H
#define WT_BSP_DVP_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_types.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief Number of caller-owned DMA frame buffers used by capture.
 */
#define WT_BSP_DVP_BUFFER_COUNT 2U

/**
 * @brief Packed YUV422 with bytes ordered U, Y0, V, Y1 (FourCC UYVY).
 */
#define WT_BSP_DVP_PIX_FMT_UYVY UINT32_C(0x59565955)

/**
 * @brief Packed RGB565 with the high byte first (FourCC RGBR).
 */
#define WT_BSP_DVP_PIX_FMT_RGB565_BE UINT32_C(0x52424752)

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Handle to a caller-owned DVP object declared in the port header.
 *
 * Serialize public calls for the same object. Call them in task context.
 * Call open, start, stop, close, and deinit from tasks pinned to the same
 * CPU so the GDMA interrupt and capture lifecycle are serialized.
 */
typedef struct wt_bsp_dvp_obj_t *wt_bsp_dvp_t;

/**
 * @brief Constant sensor mode and its SCCB operations.
 */
typedef struct wt_bsp_dvp_sensor_t wt_bsp_dvp_sensor_t;

/**
 * @brief Fixed wiring and SCCB settings for an eight-bit DVP connection.
 */
typedef struct {
    /**
     * @brief Data input GPIOs in D0 through D7 order.
     */
    int data_gpio[8];
    /**
     * @brief Pixel clock input GPIO.
     */
    int pclk_gpio;
    /**
     * @brief Master clock output GPIO.
     */
    int xclk_gpio;
    /**
     * @brief Vertical sync input GPIO.
     */
    int vsync_gpio;
    /**
     * @brief Data-enable or HREF input GPIO.
     */
    int de_gpio;
    /**
     * @brief Sensor reset GPIO, or -1 for a fixed level. Use -1 for the supplied mode.
     */
    int reset_gpio;
    /**
     * @brief Sensor power-down GPIO, or -1 for a fixed level. Use -1 for the supplied mode.
     */
    int pwdn_gpio;
    /**
     * @brief SCCB clock in Hz, from 1 to 400000.
     */
    uint32_t sccb_freq_hz;
} wt_bsp_dvp_config_t;

/**
 * @brief Frame format set by the selected sensor mode.
 */
typedef struct {
    /**
     * @brief Frame width in pixels.
     */
    uint32_t width;
    /**
     * @brief Frame height in pixels.
     */
    uint32_t height;
    /**
     * @brief Nominal sensor frame rate in frames per second.
     */
    uint32_t fps;
    /**
     * @brief Pixel format as a FourCC. Supported values are WT_BSP_DVP_PIX_FMT_UYVY
     *        and WT_BSP_DVP_PIX_FMT_RGB565_BE.
     */
    uint32_t pixel_format;
} wt_bsp_dvp_format_t;

/**
 * @brief Descriptor for one caller-owned DMA frame buffer.
 */
typedef struct {
    /**
     * @brief Writable, DMA-capable PSRAM storage aligned as required in wt_bsp_dvp_start().
     */
    void *data;
    /**
     * @brief Capacity in bytes.
     */
    size_t size;
} wt_bsp_dvp_buffer_t;

/**
 * @brief Read-only view of a borrowed frame.
 */
typedef struct {
    /**
     * @brief Pixels in the layout returned by wt_bsp_dvp_get_format().
     */
    const uint8_t *data;
    /**
     * @brief Number of frame bytes.
     */
    size_t size;
    /**
     * @brief Time of completion in microseconds on the ESP timer clock.
     */
    int64_t timestamp_us;
} wt_bsp_dvp_frame_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Copy the wiring into a zero-initialized object.
 * @param[in,out] dvp Caller-owned object stored in internal RAM.
 * @param[in] config Wiring and SCCB configuration to copy.
 * @retval ESP_OK The object is configured.
 * @retval ESP_ERR_INVALID_ARG An argument, GPIO assignment, or bus speed is invalid.
 * @retval ESP_ERR_INVALID_STATE The object is already initialized.
 */
esp_err_t wt_bsp_dvp_init(wt_bsp_dvp_t dvp, const wt_bsp_dvp_config_t *config);

/**
 * @brief Copy the wiring and SCCB configuration supplied at initialization.
 *
 * @param[in] dvp Initialized DVP object.
 * @param[out] out_config Caller-owned storage for the configuration copy, written on success.
 * @retval ESP_OK The configuration was copied.
 * @retval ESP_ERR_INVALID_ARG An argument is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is uninitialized.
 *
 * @note Available after initialization, including before open and after close.
 *       Serialize this call with initialization and deinitialization.
 */
esp_err_t wt_bsp_dvp_get_config(wt_bsp_dvp_t dvp, wt_bsp_dvp_config_t *out_config);

/**
 * @brief Configure the controller, start XCLK, and probe the selected sensor.
 *
 * Keep the borrowed SCCB bus and the constant sensor descriptor valid until
 * close succeeds. A failed rollback can be retried with close.
 * The ESP-IDF controller reserves an additional frame-sized PSRAM buffer
 * to receive data when neither application buffer is available.
 *
 * @param[in,out] dvp Initialized DVP object.
 * @param[in] bus Borrowed I2C master bus handle.
 * @param[in] sensor Static sensor mode descriptor selected by the caller.
 * @retval ESP_OK The sensor is configured with capture stopped.
 * @retval ESP_ERR_INVALID_ARG A handle or mode descriptor is invalid.
 * @retval ESP_ERR_INVALID_STATE The object is uninitialized, the calling task can
 *                              migrate, or the DVP controller or LCD_CAM clock is in use.
 * @retval ESP_ERR_NOT_FOUND The selected sensor did not acknowledge or its ID did not match.
 * @retval ESP_ERR_NOT_SUPPORTED The sensor mode or reset and power-down wiring is unsupported.
 * @return Other errors from the controller, clock, bus, or sensor driver.
 */
esp_err_t wt_bsp_dvp_open(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus, const wt_bsp_dvp_sensor_t *sensor);

/**
 * @brief Read the sensor's configured capture format.
 * @param[in] dvp Open DVP object.
 * @param[out] format Receives the active mode format on success.
 * @retval ESP_OK The format was returned.
 * @retval ESP_ERR_INVALID_ARG An argument is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is not open.
 */
esp_err_t wt_bsp_dvp_get_format(wt_bsp_dvp_t dvp, wt_bsp_dvp_format_t *format);

/**
 * @brief Read the minimum capacity of each caller-provided DMA buffer.
 * @param[in] dvp Open DVP object.
 * @param[out] size Receives the required capacity in bytes.
 * @retval ESP_OK The capacity was returned.
 * @retval ESP_ERR_INVALID_ARG An argument is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is not open.
 */
esp_err_t wt_bsp_dvp_get_buffer_size(wt_bsp_dvp_t dvp, size_t *size);

/**
 * @brief Start the controller and sensor using two caller-owned buffers.
 *
 * Descriptors are copied. Keep the non-overlapping memory regions private
 * to the driver until stop succeeds. Use DMA-capable PSRAM aligned to its
 * cache line size and at least 64 bytes. Call stop after a start failure
 * before reusing the supplied buffers.
 * Startup returns after enabling output. Use acquire_frame to wait for
 * the first frame after the sensor's startup discard period.
 *
 * @param[in,out] dvp Open DVP object.
 * @param[in] buffers Array of descriptors for the two writable buffers.
 * @param[in] buffer_count Number of descriptors, exactly WT_BSP_DVP_BUFFER_COUNT.
 * @retval ESP_OK Capture started.
 * @retval ESP_ERR_INVALID_ARG A buffer pointer, alignment, or argument is invalid.
 * @retval ESP_ERR_INVALID_SIZE A buffer is too small.
 * @retval ESP_ERR_INVALID_STATE The object requires cleanup, is not ready to
 *                              start, or the task is not pinned to the opening CPU.
 * @return Other errors from the sensor or DVP controller.
 */
esp_err_t wt_bsp_dvp_start(wt_bsp_dvp_t dvp, const wt_bsp_dvp_buffer_t *buffers, size_t buffer_count);

/**
 * @brief Borrow one captured frame, waiting up to the provided timeout.
 *
 * Only one frame can be borrowed at a time. Its storage remains valid until
 * release succeeds. Slow consumers may miss frames waiting in the driver.
 *
 * @param[in,out] dvp Streaming DVP object.
 * @param[out] frame Receives the borrowed frame on success.
 * @param[in] timeout_ms Maximum wait in milliseconds, rounded up to an RTOS tick.
 *                      Use 0 to poll and values up to INT32_MAX to wait.
 * @retval ESP_OK A frame was borrowed.
 * @retval ESP_ERR_TIMEOUT No frame was ready within the timeout.
 * @retval ESP_ERR_INVALID_ARG An argument or the timeout is invalid.
 * @retval ESP_ERR_INVALID_STATE Capture is stopped or a frame is already borrowed.
 */
esp_err_t wt_bsp_dvp_acquire_frame(wt_bsp_dvp_t dvp, wt_bsp_dvp_frame_t *frame, uint32_t timeout_ms);

/**
 * @brief Return the single borrowed frame to the DMA buffer pool.
 * @param[in,out] dvp DVP object with an outstanding frame.
 * @retval ESP_OK The frame was returned and its view is now invalid.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE No frame is borrowed or it could not be returned.
 */
esp_err_t wt_bsp_dvp_release_frame(wt_bsp_dvp_t dvp);

/**
 * @brief Stop capture and release the caller's buffers, keeping the sensor open.
 * @param[in,out] dvp DVP object with any outstanding frame already returned.
 * @retval ESP_OK Capture is stopped or was already idle.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE A frame is still borrowed, the controller operation
 *                              failed, or the task is not pinned to the opening CPU.
 * @return Other errors from the sensor or controller. Retry before reusing the buffers.
 */
esp_err_t wt_bsp_dvp_stop(wt_bsp_dvp_t dvp);

/**
 * @brief Stop capture and release camera resources, keeping the wiring configuration.
 * @param[in,out] dvp DVP object with any outstanding frame already returned.
 * @retval ESP_OK Resources are released or were already released.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE A frame is still borrowed, cleanup failed, or
 *                              the task is not pinned to the opening CPU.
 * @return Other cleanup errors. Keep the borrowed SCCB bus live and retry on failure.
 */
esp_err_t wt_bsp_dvp_close(wt_bsp_dvp_t dvp);

/**
 * @brief Close the device and reset the caller-owned object.
 * @param[in,out] dvp DVP object with any outstanding frame already returned.
 * @retval ESP_OK The object has been reset.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @return Other errors from wt_bsp_dvp_close(). Retry cleanup on failure.
 */
esp_err_t wt_bsp_dvp_deinit(wt_bsp_dvp_t dvp);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_BSP_DVP_H
