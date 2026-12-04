/**
 * @file wt_bsp_sdmmc.h
 * @brief Four-bit SDMMC card feature.
 * @author Wireless-Tag
 * @version 0.1
 * @date 2026-11-23
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_SDMMC_H
#define WT_BSP_SDMMC_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Handle to an SDMMC slot object.
 */
typedef struct wt_bsp_sdmmc_obj_t *wt_bsp_sdmmc_t;

/**
 * @brief SDMMC data transfer speeds to request when mounting an SD card.
 */
typedef enum {
    /**
     * @brief Default Speed, up to 20 MHz.
     */
    WT_BSP_SDMMC_SPEED_DEFAULT = 0,
    /**
     * @brief High Speed, up to 40 MHz.
     */
    WT_BSP_SDMMC_SPEED_HIGH,
    /**
     * @brief UHS-I SDR50, up to 100 MHz with 1.8 V signaling.
     */
    WT_BSP_SDMMC_SPEED_SDR50,
    /**
     * @brief UHS-I DDR50, up to 50 MHz with 1.8 V signaling on both clock edges.
     */
    WT_BSP_SDMMC_SPEED_DDR50,
    /**
     * @brief UHS-I SDR104, up to 200 MHz with 1.8 V signaling.
     */
    WT_BSP_SDMMC_SPEED_SDR104,
} wt_bsp_sdmmc_speed_t;

/**
 * @brief Active bus settings reported by the SDK after mounting.
 */
typedef struct {
    /**
     * @brief Actual bus clock in kHz.
     */
    int freq_khz;

    /**
     * @brief Number of data lines used by the card.
     */
    unsigned int width;

    /**
     * @brief Whether the card entered UHS-I signaling.
     */
    bool uhs1;

    /**
     * @brief Whether data transfers use both edges of the clock.
     */
    bool ddr;
} wt_bsp_sdmmc_bus_info_t;

/**
 * @brief Physical wiring for an exclusively used four-bit SDMMC slot.
 */
typedef struct {
    /**
     * @brief SDMMC host slot number.
     */
    int slot;

    /**
     * @brief SDMMC clock GPIO.
     */
    int clk_gpio;

    /**
     * @brief SDMMC command GPIO.
     */
    int cmd_gpio;

    /**
     * @brief Data GPIOs in D0 through D3 order.
     */
    int data_gpio[4];

    /**
     * @brief Card detect GPIO, or -1 if absent.
     */
    int card_detect_gpio;

    /**
     * @brief Write protect GPIO, or -1 if absent.
     */
    int write_protect_gpio;

    /**
     * @brief Voltage of the host I/O pads in millivolts.
     */
    int io_voltage_mv;

    /**
     * @brief On-chip LDO channel, or -1 for externally supplied I/O power.
     */
    int on_chip_ldo_channel;
} wt_bsp_sdmmc_config_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Prepare an unmounted slot without accessing the card.
 *
 * @param[in,out] sdmmc Caller-owned zero-initialized object from wt_bsp_sdmmc_port.h.
 * @param[in] config Physical configuration, copied by the driver.
 *
 * @return ESP_OK on success.
 * @return ESP_ERR_INVALID_ARG if either argument is NULL or the configuration is invalid.
 * @return ESP_ERR_INVALID_STATE if the object is already initialized.
 * @return ESP_ERR_NOT_SUPPORTED if the requested on-chip LDO is unavailable on this SoC.
 */
esp_err_t wt_bsp_sdmmc_init(wt_bsp_sdmmc_t sdmmc, const wt_bsp_sdmmc_config_t *config);

/**
 * @brief Copy the slot wiring and electrical configuration supplied at initialization.
 *
 * @param[in] sdmmc Initialized slot handle.
 * @param[out] out_config Caller-owned storage for the configuration copy, written on success.
 *
 * @return ESP_OK on success.
 * @return ESP_ERR_INVALID_ARG if either argument is NULL.
 * @return ESP_ERR_INVALID_STATE if the slot is uninitialized.
 *
 * @note Available after initialization, including before mount and after unmount.
 *       Serialize this call with initialization and deinitialization.
 */
esp_err_t wt_bsp_sdmmc_get_config(wt_bsp_sdmmc_t sdmmc, wt_bsp_sdmmc_config_t *out_config);

/**
 * @brief Mount the card at Default Speed without formatting it.
 *
 * @param[in,out] sdmmc Initialized slot handle.
 * @param[in] path VFS mount path. Start with '/' and include a nonempty name without a trailing '/'.
 *
 * @return ESP_OK on success or when the card is already mounted at the given path at Default Speed.
 * @return ESP_ERR_INVALID_ARG if either argument is NULL or the path is invalid.
 * @return ESP_ERR_INVALID_STATE if the slot is uninitialized or the current mount uses different settings.
 * @return The mount or resource error otherwise.
 *
 * @note Serialize mount and unmount calls. The driver stores a copy of the mount path.
 */
esp_err_t wt_bsp_sdmmc_mount(wt_bsp_sdmmc_t sdmmc, const char *path);

/**
 * @brief Request a bus speed when mounting the card without formatting it.
 *
 * @param[in,out] sdmmc Initialized slot handle.
 * @param[in] path VFS mount path. Start with '/' and include a nonempty name without a trailing '/'.
 * @param[in] speed Transfer speed to request. The SDK negotiates with the card.
 *
 * @return ESP_OK on success or when the existing mount matches the requested path and speed.
 * @return ESP_ERR_INVALID_ARG if the handle, path, or speed is invalid.
 * @return ESP_ERR_INVALID_STATE if the slot is uninitialized or the current mount uses different settings.
 * @return ESP_ERR_NOT_SUPPORTED if the requested UHS-I speed lacks a UHS-I slot or I/O power control.
 * @return The mount or resource error otherwise.
 * @note UHS-I requires independent 3.3 V card power and I/O power capable of 1.8 V signaling.
 *       Power-cycle the card before reinitializing it after a UHS-I attempt that may have switched voltage.
 *       Serialize mount, unmount and status queries. The driver stores a copy of the mount path.
 */
esp_err_t wt_bsp_sdmmc_mount_with_speed(wt_bsp_sdmmc_t sdmmc, const char *path, wt_bsp_sdmmc_speed_t speed);

/**
 * @brief Copy the negotiated bus settings of the mounted card.
 *
 * @param[in] sdmmc Initialized slot handle.
 * @param[out] info Caller-owned output, filled on success.
 *
 * @return ESP_OK on success.
 * @return ESP_ERR_INVALID_ARG if either argument is NULL.
 * @return ESP_ERR_INVALID_STATE if the slot has no mounted card.
 * @note Serialize this call with mount and unmount. The copy holds no card resources.
 */
esp_err_t wt_bsp_sdmmc_get_bus_info(wt_bsp_sdmmc_t sdmmc, wt_bsp_sdmmc_bus_info_t *info);

/**
 * @brief Unmount the card and release its mount resources.
 *
 * @param[in,out] sdmmc Slot handle.
 *
 * @return ESP_OK when the card is unmounted and all mount resources are released.
 * @return ESP_ERR_INVALID_ARG if @p sdmmc is NULL.
 * @return The unmount or resource cleanup error otherwise.
 *
 * @note Close open files before unmounting. Pending GPIO or LDO cleanup can be retried.
 */
esp_err_t wt_bsp_sdmmc_unmount(wt_bsp_sdmmc_t sdmmc);

/**
 * @brief Release slot resources and reset the object on success.
 *
 * @param[in,out] sdmmc Caller-owned slot object.
 *
 * @return ESP_OK when all resources are released.
 * @return ESP_ERR_INVALID_ARG if @p sdmmc is NULL.
 * @return The unmount or resource cleanup error otherwise.
 *
 * @note Close open files first. The caller retains the object for reuse or cleanup retry.
 */
esp_err_t wt_bsp_sdmmc_deinit(wt_bsp_sdmmc_t sdmmc);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_SDMMC_H
