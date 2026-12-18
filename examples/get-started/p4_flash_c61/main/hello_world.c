/**
 * @file hello_world.c
 * @author Wireless-Tag
 * @brief 通过 P4 串口桥输出板载 ESP32-C61 的问候语。
 * @version 0.1
 * @date 2026-12-01
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

/* ==================== [Defines] =========================================== */

#if !defined(CONFIG_IDF_TARGET_ESP32C61) || !defined(CONFIG_ESP_CONSOLE_UART_DEFAULT)
#error "Select ESP32-C61 and the default UART0 console for the P4 bridge. See README.md."
#endif

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    /* 定期输出，方便在 C61 启动后再打开 HUSB 串口监视器。 */
    while (true) {
        puts("Hello World");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ==================== [Static Functions] ================================== */
