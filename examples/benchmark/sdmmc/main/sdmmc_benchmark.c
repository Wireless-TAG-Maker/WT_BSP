/**
 * @file sdmmc_benchmark.c
 * @brief Measure sequential file throughput on a four-bit SDMMC card.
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

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wt_bsp.h"
#include "wt_bsp_sdmmc.h"

/* ==================== [Defines] =========================================== */

#define MOUNT_PATH                "/sdcard"
#define BENCHMARK_BUFFER_SIZE     (64U * 1024U)
#define BENCHMARK_SIZE            (64U * 1024U * 1024U)
#define BENCHMARK_YIELD_BYTES      (4U * 1024U * 1024U)

#if defined(CONFIG_EXAMPLE_SDMMC_BENCHMARK_SMALL_WRITES)
#define BENCHMARK_WRITE_SIZE      (4U * 1024U)
#else
#define BENCHMARK_WRITE_SIZE      BENCHMARK_BUFFER_SIZE
#endif

#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_EXAMPLE_SDMMC_SPEED_HIGH)
#define REQUESTED_SPEED WT_BSP_SDMMC_SPEED_HIGH
#else
#define REQUESTED_SPEED WT_BSP_SDMMC_SPEED_DEFAULT
#endif

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static void try_sdcard(wt_bsp_sdmmc_t sdmmc);
static void benchmark_sdcard(void);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "sdmmc_example";

// Keep the sector-multiple buffer in internal RAM for direct DMA transfers.
DMA_ATTR static uint32_t s_benchmark_data[BENCHMARK_BUFFER_SIZE / sizeof(uint32_t)]
        __attribute__((aligned(64)));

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
        benchmark_sdcard();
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

static void benchmark_sdcard(void)
{
    // A unique word identifies each transfer, and the remaining words have a fixed CRC.
    const size_t words_per_write = BENCHMARK_WRITE_SIZE / sizeof(s_benchmark_data[0]);
    const size_t payload_size = BENCHMARK_WRITE_SIZE - sizeof(s_benchmark_data[0]);
    const uint32_t writes_per_read = BENCHMARK_BUFFER_SIZE / BENCHMARK_WRITE_SIZE;
    uint32_t word = 1;
    for (size_t i = 1; i < words_per_write; ++i) {
        word = word * 1664525U + 1013904223U;
        s_benchmark_data[i] = word;
    }
    const uint32_t expected_crc = esp_rom_crc32_le(0, (const uint8_t *)&s_benchmark_data[1], payload_size);

    // Use an 8.3 name so that a stale file from an interrupted run does not block the next run.
    char path[sizeof(MOUNT_PATH "/WT000000.TMP")];
    int fd;
    do {
        snprintf(path, sizeof(path), MOUNT_PATH "/WT%06" PRIX32 ".TMP", esp_random() & UINT32_C(0xFFFFFF));
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    } while (fd < 0 && errno == EEXIST);
    if (fd < 0) {
        ESP_LOGE(TAG, "Create %s: %s", path, strerror(errno));
        return;
    }

    bool verified = false;
    int64_t write_us = 0;
    int64_t read_us = 0;
    int64_t write_pause_us = 0;
    int64_t start_us = esp_timer_get_time();
    for (uint32_t i = 0; i < BENCHMARK_SIZE / BENCHMARK_WRITE_SIZE; ++i) {
        if (i != 0 && i % (BENCHMARK_YIELD_BYTES / BENCHMARK_WRITE_SIZE) == 0) {
            // Let the idle task run during long transfers without timing the scheduler pause.
            int64_t pause_start_us = esp_timer_get_time();
            vTaskDelay(1);
            write_pause_us += esp_timer_get_time() - pause_start_us;
        }
        s_benchmark_data[0] = i;
        ssize_t written = write(fd, s_benchmark_data, BENCHMARK_WRITE_SIZE);
        if (written != (ssize_t)BENCHMARK_WRITE_SIZE) {
            ESP_LOGE(TAG, "Write transfer %" PRIu32 ": %zd bytes", i, written);
            goto cleanup;
        }
    }
    if (fsync(fd) < 0) {
        ESP_LOGE(TAG, "Sync test file: %s", strerror(errno));
        goto cleanup;
    }
    write_us = esp_timer_get_time() - start_us - write_pause_us;

    int close_status = close(fd);
    fd = -1;
    if (close_status < 0) {
        ESP_LOGE(TAG, "Close test file: %s", strerror(errno));
        goto cleanup;
    }
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        ESP_LOGE(TAG, "Reopen test file: %s", strerror(errno));
        goto cleanup;
    }

    for (uint32_t i = 0; i < BENCHMARK_SIZE / BENCHMARK_BUFFER_SIZE; ++i) {
        if (i != 0 && i % (BENCHMARK_YIELD_BYTES / BENCHMARK_BUFFER_SIZE) == 0) {
            vTaskDelay(1);
        }
        start_us = esp_timer_get_time();
        ssize_t bytes_read = read(fd, s_benchmark_data, sizeof(s_benchmark_data));
        read_us += esp_timer_get_time() - start_us;
        if (bytes_read != (ssize_t)sizeof(s_benchmark_data)) {
            ESP_LOGE(TAG, "Read transfer %" PRIu32 ": %zd bytes", i, bytes_read);
            goto cleanup;
        }
        // A read can contain several write blocks. Verify each outside the read timing window.
        for (uint32_t j = 0; j < writes_per_read; ++j) {
            uint32_t block_index = i * writes_per_read + j;
            const uint32_t *block = &s_benchmark_data[j * words_per_write];
            if (block[0] != block_index || esp_rom_crc32_le(0, (const uint8_t *)&block[1], payload_size) != expected_crc) {
                ESP_LOGE(TAG, "Data mismatch in write block %" PRIu32, block_index);
                goto cleanup;
            }
        }
    }
    verified = true;

cleanup:
    if (fd >= 0 && close(fd) < 0) {
        ESP_LOGE(TAG, "Close test file: %s", strerror(errno));
        verified = false;
    }
    // This path is reached only after successfully creating the file exclusively.
    if (unlink(path) < 0) {
        ESP_LOGE(TAG, "Remove %s: %s", path, strerror(errno));
        verified = false;
    }
    if (verified) {
        if (write_us <= 0 || read_us <= 0) {
            ESP_LOGE(TAG, "Invalid benchmark timing");
            return;
        }
        ESP_LOGI(TAG, "64 MiB sequential write: %.2f MB/s (with fsync)", (double)BENCHMARK_SIZE / write_us);
        ESP_LOGI(TAG, "64 MiB sequential read: %.2f MB/s (CRC verified)", (double)BENCHMARK_SIZE / read_us);
    }
}
