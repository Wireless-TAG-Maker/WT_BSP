/**
 * @file sdmmc.c
 * @brief Mount and unmount a four-bit SDMMC card.
 * @author Wireless-Tag
 * @version 0.1
 * @date 2026-11-23
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_SDMMC)
#error "This example requires CONFIG_WT_BSP_ENABLE_SDMMC. See README.md for supported boards and settings."
#endif

#include "esp_check.h"
#include "esp_log.h"
#include "wt_bsp.h"
#include "wt_bsp_sdmmc.h"

/* ==================== [Defines] =========================================== */

#define MOUNT_PATH "/sdcard"

#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_EXAMPLE_SDMMC_SPEED_HIGH)
#define REQUESTED_SPEED WT_BSP_SDMMC_SPEED_HIGH
#else
#define REQUESTED_SPEED WT_BSP_SDMMC_SPEED_DEFAULT
#endif

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static void try_sdcard(wt_bsp_sdmmc_t sdmmc);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "sdmmc_example";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    ESP_LOGI(TAG, "BSP ready on %s", wt_bsp_board_get_name(wt_bsp_get_board()));

    try_sdcard(wt_bsp_get_handle(WT_BSP_DEVICE_SDMMC));

    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

static void try_sdcard(wt_bsp_sdmmc_t sdmmc)
{
    if (sdmmc == NULL) {
        ESP_LOGW(TAG, "SDMMC device unavailable");
        return;
    }

    esp_err_t ret = wt_bsp_sdmmc_mount_with_speed(sdmmc, MOUNT_PATH, REQUESTED_SPEED);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SD card mount: %s", esp_err_to_name(ret));
        return;
    }
    ESP_LOGI(TAG, "SD card mounted at %s", MOUNT_PATH);

    wt_bsp_sdmmc_bus_info_t bus;
    ret = wt_bsp_sdmmc_get_bus_info(sdmmc, &bus);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "SD bus: %u-bit, %d kHz (UHS-I: %s, DDR: %s)",
                 bus.width, bus.freq_khz, bus.uhs1 ? "yes" : "no", bus.ddr ? "yes" : "no");
    } else {
        ESP_LOGE(TAG, "Read SD bus information: %s", esp_err_to_name(ret));
    }

    ret = wt_bsp_sdmmc_unmount(sdmmc);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "SD card unmounted");
    } else {
        ESP_LOGW(TAG, "SD card unmount: %s", esp_err_to_name(ret));
    }
}
