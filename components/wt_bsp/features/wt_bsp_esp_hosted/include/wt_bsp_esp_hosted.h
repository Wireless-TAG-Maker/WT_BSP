/**
 * @file wt_bsp_esp_hosted.h
 * @author Wireless-Tag
 * @brief Board configuration and lifecycle of an ESP-Hosted SDIO coprocessor.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_ESP_HOSTED_H
#define WT_BSP_ESP_HOSTED_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>
#include "esp_err.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Borrowed handle or address of a caller-owned static object.
 */
typedef struct wt_bsp_esp_hosted_obj_t *wt_bsp_esp_hosted_t;

/**
 * @brief Supported radio coprocessors.
 */
typedef enum {
    /**
     * @brief ESP32-C61 radio coprocessor.
     */
    WT_BSP_ESP_HOSTED_COPROCESSOR_ESP32C61,
} wt_bsp_esp_hosted_coprocessor_t;

/**
 * @brief Board wiring and operation limits for an ESP-Hosted SDIO link.
 */
typedef struct {
    /**
     * @brief Coprocessor installed on the board. The SDK target must match.
     */
    wt_bsp_esp_hosted_coprocessor_t coprocessor;
    /**
     * @brief SDMMC host slot, 0 or 1.
     */
    int slot;
    /**
     * @brief SDIO bus width, 1 or 4 data lines.
     */
    int bus_width;
    /**
     * @brief Requested SDIO clock in kHz, from 400 to 50000.
     */
    int clock_freq_khz;
    /**
     * @brief Host GPIO for SDIO CLK.
     */
    int clk_gpio;
    /**
     * @brief Host GPIO for SDIO CMD.
     */
    int cmd_gpio;
    /**
     * @brief Host GPIOs in D0 to D3 order. Use -1 for D2 and D3 on a one-bit bus.
     * D1 carries the SDIO interrupt even in one-bit mode.
     */
    int data_gpio[4];
    /**
     * @brief Host GPIO wired to the coprocessor EN input.
     */
    int reset_gpio;
} wt_bsp_esp_hosted_config_t;

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Configure SDIO and start the ESP-Hosted transport.
 *
 * Call from a task before initializing Wi-Fi Remote. Keep the default event
 * loop alive while Hosted is in use. ESP-Hosted provides a single transport
 * per firmware. Serialize lifecycle calls for all objects.
 * @param[in,out] hosted Zero-initialized static object from wt_bsp_esp_hosted_port.h.
 * @param[in] config Board configuration, copied by the feature.
 * @retval ESP_OK Transport initialized and coprocessor link started.
 * @retval ESP_ERR_INVALID_ARG A pointer, clock, slot, bus width or GPIO is invalid.
 * @retval ESP_ERR_INVALID_STATE Another object owns the transport or it was already initialized.
 * @retval ESP_ERR_NOT_SUPPORTED The coprocessor differs from the build configuration.
 * @return A transport error if setup or the coprocessor handshake fails.
 */
esp_err_t wt_bsp_esp_hosted_init(wt_bsp_esp_hosted_t hosted, const wt_bsp_esp_hosted_config_t *config);

/**
 * @brief Copy the board configuration supplied during initialization.
 * @param[in] hosted Initialized ESP-Hosted object.
 * @param[out] out_config Caller-owned destination, written on success.
 * @retval ESP_OK The configuration was copied.
 * @retval ESP_ERR_INVALID_ARG Either pointer is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is not initialized.
 * @note Serialize this query with initialization and deinitialization.
 */
esp_err_t wt_bsp_esp_hosted_get_config(wt_bsp_esp_hosted_t hosted, wt_bsp_esp_hosted_config_t *out_config);

/**
 * @brief Get the display name of the configured coprocessor.
 * @param[in] hosted Initialized ESP-Hosted object. Serialize with lifecycle calls.
 * @return A static, read-only name valid for the life of the firmware, or NULL if unavailable.
 */
const char *wt_bsp_esp_hosted_get_coprocessor_name(wt_bsp_esp_hosted_t hosted);

/**
 * @brief Get the linked ESP-Hosted host component version.
 * @return A static, read-only version string valid for the life of the firmware.
 */
const char *wt_bsp_esp_hosted_get_host_version(void);

/**
 * @brief Read the version of the firmware running on the coprocessor over the link.
 * @param[in] hosted Initialized ESP-Hosted object. Serialize with lifecycle calls.
 * @param[out] output Caller-owned buffer for a NUL-terminated version string.
 * @param[in] capacity Size of the output buffer in bytes.
 * @retval ESP_OK The running firmware version was copied.
 * @retval ESP_ERR_INVALID_ARG An argument is NULL or capacity is zero.
 * @retval ESP_ERR_INVALID_STATE The object is not initialized.
 * @retval ESP_ERR_INVALID_SIZE The version string does not fit in the buffer.
 * @return The ESP-Hosted error if the version query fails.
 */
esp_err_t wt_bsp_esp_hosted_get_coprocessor_version(wt_bsp_esp_hosted_t hosted, char *output, size_t capacity);

/**
 * @brief Release the ESP-Hosted transport and clear the caller-owned object.
 *
 * Stop consumers and deinitialize remote Wi-Fi before calling. Keep the
 * object and default event loop alive until cleanup succeeds.
 * @param[in,out] hosted ESP-Hosted object.
 * @retval ESP_OK The object no longer owns the transport.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @return A transport error if cleanup fails. The caller may retry.
 */
esp_err_t wt_bsp_esp_hosted_deinit(wt_bsp_esp_hosted_t hosted);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_BSP_ESP_HOSTED_H
