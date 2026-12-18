/**
 * @file hello_world.c
 * @author Wireless-Tag
 * @brief Print a greeting and read the board identity through WT BSP.
 * @version 0.1
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include <stdio.h>

#include "esp_log.h"
#include "wt_bsp.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());

    wt_bsp_board_t board = wt_bsp_get_board();
    if (board == NULL) {
        ESP_LOGE("hello_world", "BSP board information is unavailable");
        return;
    }

    printf("Hello world! %s %s\n", wt_bsp_board_get_name(board), wt_bsp_board_get_version_str(board));
}

/* ==================== [Static Functions] ================================== */
