/**
 * @file wt_bsp.c
 * @author cangyu (sky.kirto@qq.com)
 * @brief Bind the selected board's devices and manage borrowed handles.
 * @version 0.1
 * @date 2026-05-11
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "wt_bsp.h"
#include "wt_bsp_board_desc.h"
#include "wt_bsp_board_port.h"

#include <stdbool.h>
#include "esp_log.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static bool board_is_valid(const wt_bsp_board_desc_t *board);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wt_bsp";
static const wt_bsp_board_desc_t *s_board;
static size_t s_initialized_devices;
static bool s_ready;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    if (s_board != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    const wt_bsp_board_desc_t *board = &wt_bsp_selected_board;
    if (!board_is_valid(board)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t ret = wt_bsp_board_init(board->board_info, &board->info);
    if (ret != ESP_OK) {
        return ret;
    }
    s_board = board;
    for (size_t i = 0; i < board->device_count; ++i) {
        const wt_bsp_device_desc_t *device = &board->devices[i];
        ret = device->init((wt_bsp_device_id_t)i, device->driver);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize device %u: %s", (unsigned int)i, esp_err_to_name(ret));
            (void)wt_bsp_deinit();
            return ret;
        }
        ++s_initialized_devices;
    }
    s_ready = true;
    return ESP_OK;
}

esp_err_t wt_bsp_deinit(void)
{
    if (s_board == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    s_ready = false;
    while (s_initialized_devices != 0) {
        size_t i = s_initialized_devices - 1;
        const wt_bsp_device_desc_t *device = &s_board->devices[i];
        esp_err_t ret = device->deinit((wt_bsp_device_id_t)i, device->driver);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to release device %u: %s", (unsigned int)i, esp_err_to_name(ret));
            return ret;
        }
        --s_initialized_devices;
    }
    s_board = NULL;
    return ESP_OK;
}

wt_bsp_board_t wt_bsp_get_board(void)
{
    return s_ready ? s_board->board_info : NULL;
}

void *wt_bsp_get_handle(wt_bsp_device_id_t id)
{
    if (!s_ready || id < 0 || id >= WT_BSP_DEVICE_ID_COUNT) {
        return NULL;
    }
    return s_board->devices[id].object;
}

/* ==================== [Static Functions] ================================== */

static bool board_is_valid(const wt_bsp_board_desc_t *board)
{
    if (board == NULL || board->info.name == NULL || board->board_info == NULL ||
            board->device_count != WT_BSP_DEVICE_ID_COUNT ||
            (board->device_count != 0 && board->devices == NULL)) {
        return false;
    }
    for (size_t i = 0; i < board->device_count; ++i) {
        const wt_bsp_device_desc_t *device = &board->devices[i];
        if (device->driver < 0 || device->driver >= WT_BSP_DRIVER_COUNT ||
                device->object == NULL || device->init == NULL || device->deinit == NULL) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            if (board->devices[j].object == device->object) {
                return false;
            }
        }
    }
    return true;
}
