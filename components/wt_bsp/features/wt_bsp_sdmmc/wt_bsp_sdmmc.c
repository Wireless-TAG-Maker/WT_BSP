/**
 * @file wt_bsp_sdmmc.c
 * @brief Four-bit SDMMC card and filesystem operations.
 * @author Wireless-Tag
 * @version 0.1
 * @date 2026-11-23
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include <string.h>
#include "wt_bsp_sdmmc_port.h"
#include "wt_bsp_sdmmc_write_stop.h"
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "hal/sdmmc_ll.h"
#include "hal/sdmmc_periph.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "soc/soc_caps.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t release_mount_resources(wt_bsp_sdmmc_t sdmmc);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wt_bsp_sdmmc";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_sdmmc_init(wt_bsp_sdmmc_t sdmmc, const wt_bsp_sdmmc_config_t *config)
{
    if (sdmmc == NULL || config == NULL || config->slot < 0 || config->slot >= SOC_SDMMC_NUM_SLOTS ||
            config->on_chip_ldo_channel < -1 ||
            (config->io_voltage_mv != 1800 && config->io_voltage_mv != 3300)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sdmmc->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

#if !SOC_GP_LDO_SUPPORTED
    if (config->on_chip_ldo_channel >= 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
#elif SOC_SDMMC_IO_UHS_POWER_EXTERNAL
    if (config->on_chip_ldo_channel >= 0 && config->io_voltage_mv != 1800) {
        return ESP_ERR_INVALID_ARG;
    }
#endif

    if (!SDMMC_LL_SLOT_SUPPORT_GPIO_MATRIX(config->slot)) {
        const sdmmc_slot_io_info_t *pins = &sdmmc_slot_gpio_num[config->slot];
        if (config->clk_gpio != pins->clk || config->cmd_gpio != pins->cmd ||
                config->data_gpio[0] != pins->d0 || config->data_gpio[1] != pins->d1 ||
                config->data_gpio[2] != pins->d2 || config->data_gpio[3] != pins->d3) {
            return ESP_ERR_INVALID_ARG;
        }
    }

    *sdmmc = (wt_bsp_sdmmc_obj_t){ .config = *config, .initialized = true };
    return ESP_OK;
}

esp_err_t wt_bsp_sdmmc_get_config(wt_bsp_sdmmc_t sdmmc, wt_bsp_sdmmc_config_t *out_config)
{
    if (sdmmc == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!sdmmc->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = sdmmc->config;
    return ESP_OK;
}

esp_err_t wt_bsp_sdmmc_mount(wt_bsp_sdmmc_t sdmmc, const char *path)
{
    return wt_bsp_sdmmc_mount_with_speed(sdmmc, path, WT_BSP_SDMMC_SPEED_DEFAULT);
}

esp_err_t wt_bsp_sdmmc_mount_with_speed(wt_bsp_sdmmc_t sdmmc, const char *path, wt_bsp_sdmmc_speed_t speed)
{
    if (sdmmc == NULL || path == NULL || path[0] != '/') {
        return ESP_ERR_INVALID_ARG;
    }
    if (!sdmmc->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    size_t path_len = strlen(path);
    if (path_len < 2 || path_len > ESP_VFS_PATH_MAX || path[path_len - 1] == '/') {
        return ESP_ERR_INVALID_ARG;
    }
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    switch (speed) {
    case WT_BSP_SDMMC_SPEED_DEFAULT:
        break;
    case WT_BSP_SDMMC_SPEED_HIGH:
        host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
        break;
    case WT_BSP_SDMMC_SPEED_SDR50:
        host.max_freq_khz = SDMMC_FREQ_SDR50;
        host.flags &= ~SDMMC_HOST_FLAG_DDR;
        break;
    case WT_BSP_SDMMC_SPEED_DDR50:
        host.max_freq_khz = SDMMC_FREQ_DDR50;
        break;
    case WT_BSP_SDMMC_SPEED_SDR104:
        host.max_freq_khz = SDMMC_FREQ_SDR104;
        host.flags &= ~SDMMC_HOST_FLAG_DDR;
        break;
    default:
        return ESP_ERR_INVALID_ARG;
    }

    const wt_bsp_sdmmc_config_t *config = &sdmmc->config;
    bool uhs1 = host.max_freq_khz > SDMMC_FREQ_HIGHSPEED;
    if (uhs1) {
#if SOC_SDMMC_UHS_I_SUPPORTED
        if (config->slot != SDMMC_HOST_SLOT_0 || config->on_chip_ldo_channel < 0) {
            return ESP_ERR_NOT_SUPPORTED;
        }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    if (sdmmc->card != NULL) {
        if (strcmp(sdmmc->path, path) == 0 && sdmmc->card->host.max_freq_khz == host.max_freq_khz) {
            return ESP_OK;
        }
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = release_mount_resources(sdmmc);
    if (ret != ESP_OK) {
        return ret;
    }

    host.slot = config->slot;
    host.io_voltage = config->io_voltage_mv / 1000.0f;
#if SOC_GP_LDO_SUPPORTED
    if (config->on_chip_ldo_channel >= 0) {
        const sd_pwr_ctrl_ldo_config_t ldo = { .ldo_chan_id = config->on_chip_ldo_channel };
        ret = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &sdmmc->power);
        if (ret != ESP_OK) {
            return ret;
        }
        host.pwr_ctrl_handle = sdmmc->power;
    }
#endif

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.cd = config->card_detect_gpio;
    slot.wp = config->write_protect_gpio;
    if (uhs1) {
        // The SDK negotiates CMD11 and tunes the sampling delay for the selected SDR mode.
        slot.flags |= SDMMC_SLOT_FLAG_UHS1;
    }
#if SOC_SDMMC_USE_GPIO_MATRIX
    if (SDMMC_LL_SLOT_SUPPORT_GPIO_MATRIX(config->slot)) {
        slot.clk = config->clk_gpio;
        slot.cmd = config->cmd_gpio;
        slot.d0 = config->data_gpio[0];
        slot.d1 = config->data_gpio[1];
        slot.d2 = config->data_gpio[2];
        slot.d3 = config->data_gpio[3];
    }
#endif

    const esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = 5,
    };
    sdmmc_card_t *card = NULL;
    // The SDK drives D3 high for card initialization. IOMUX slot removal leaves that GPIO reservation behind.
    sdmmc->d3_reset_pending = !SDMMC_LL_SLOT_SUPPORT_GPIO_MATRIX(config->slot);
    ret = esp_vfs_fat_sdmmc_mount(path, &host, &slot, &mount, &card);
    if (ret != ESP_OK) {
        esp_err_t cleanup = release_mount_resources(sdmmc);
        if (cleanup != ESP_OK) {
            ESP_LOGE(TAG, "Failed to release SD resources after mount error: %s", esp_err_to_name(cleanup));
        }
        return ret;
    }

    // Install the write handler before publishing the mounted card to callers.
    wt_bsp_sdmmc_enable_explicit_write_stop(card);
    sdmmc->card = card;
    memcpy(sdmmc->path, path, path_len + 1);
    return ESP_OK;
}

esp_err_t wt_bsp_sdmmc_get_bus_info(wt_bsp_sdmmc_t sdmmc, wt_bsp_sdmmc_bus_info_t *info)
{
    if (sdmmc == NULL || info == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const sdmmc_card_t *card = sdmmc->card;
    if (card == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    *info = (wt_bsp_sdmmc_bus_info_t){
        .freq_khz = card->real_freq_khz,
        .width = 1U << card->log_bus_width,
        .uhs1 = card->is_uhs1,
        .ddr = card->is_ddr,
    };
    return ESP_OK;
}

esp_err_t wt_bsp_sdmmc_unmount(wt_bsp_sdmmc_t sdmmc)
{
    if (sdmmc == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = ESP_OK;
    if (sdmmc->card != NULL) {
        // ESP-IDF can dispose of the card before reporting a VFS unregister error.
        ret = esp_vfs_fat_sdcard_unmount(sdmmc->path, sdmmc->card);
        sdmmc->card = NULL;
        sdmmc->path[0] = '\0';
    }
    esp_err_t cleanup = release_mount_resources(sdmmc);
    return ret != ESP_OK ? ret : cleanup;
}

esp_err_t wt_bsp_sdmmc_deinit(wt_bsp_sdmmc_t sdmmc)
{
    esp_err_t ret = wt_bsp_sdmmc_unmount(sdmmc);
    if (ret == ESP_OK) {
        *sdmmc = (wt_bsp_sdmmc_obj_t){0};
    }
    return ret;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t release_mount_resources(wt_bsp_sdmmc_t sdmmc)
{
    if (sdmmc->d3_reset_pending) {
        esp_err_t ret = gpio_reset_pin(sdmmc->config.data_gpio[3]);
        if (ret != ESP_OK) {
            return ret;
        }
        sdmmc->d3_reset_pending = false;
    }
#if SOC_GP_LDO_SUPPORTED
    if (sdmmc->power != NULL) {
        esp_err_t ret = sd_pwr_ctrl_del_on_chip_ldo(sdmmc->power);
        if (ret != ESP_OK) {
            return ret;
        }
        sdmmc->power = NULL;
    }
#endif
    return ESP_OK;
}
