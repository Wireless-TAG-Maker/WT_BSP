/**
 * @file esp_gsp_dsi.c
 * @author Wireless-Tag
 * @brief 通过 ESP-GSP 场景中的触摸滑条调节 ST7102 背光。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_DSI) || !defined(CONFIG_WT_BSP_ENABLE_I2C) || \
    !defined(CONFIG_WT_BSP_ENABLE_TOUCH) || !defined(CONFIG_SPIRAM)
#error "ESP-GSP requires DSI, I2C, touch and PSRAM. See README.md for supported boards and settings."
#endif

#include "bundle_gsp.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_gsp_esp_lcd.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wt_bsp.h"
#include "wt_bsp_dsi.h"
#include "wt_bsp_i2c.h"
#include "wt_bsp_touch.h"

/* ==================== [Defines] =========================================== */

#define INITIAL_BRIGHTNESS_PERCENT 50U
#define TOUCH_PROBE_ATTEMPTS       21U
#define TOUCH_PROBE_INTERVAL_MS    50U
#define TOUCH_STABLE_MS            20U
#define TOUCH_PROBE_TIMEOUT_MS     200U
#define TOUCH_MAX_BUS_CLEARS       3U

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static void on_ui_event(esp_gsp_handle_t ui, const esp_gsp_event_t *event, void *context);
static esp_err_t open_touch_when_ready(wt_bsp_touch_t touch, wt_bsp_i2c_t i2c);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "esp_gsp_dsi";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    wt_bsp_dsi_t dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    wt_bsp_touch_t touch = wt_bsp_get_handle(WT_BSP_DEVICE_TOUCH);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    esp_gsp_handle_t ui = NULL;
    esp_err_t ret;
    ESP_GOTO_ON_FALSE(dsi && touch && i2c, ESP_ERR_NOT_FOUND, cleanup, TAG, "Get DSI, touch and I2C");

    /* GSP 的 AUTO 模式在 DSI 上轮换三块面板自有缓冲；场景与物理面板采用相同的 RGB888。 */
    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_60HZ_OPTIONS(3);
    ESP_GOTO_ON_ERROR(wt_bsp_dsi_open_with_options(dsi, &options), cleanup, TAG, "Open display");
    ESP_GOTO_ON_ERROR(open_touch_when_ready(touch, i2c), cleanup, TAG, "Open touch");
    const esp_gsp_config_t app = gsp_bundle_config();
    esp_gsp_esp_lcd_config_t lcd = ESP_GSP_ESP_LCD_CONFIG_INIT();
    lcd.display.hw.panel = wt_bsp_dsi_get_panel(dsi);
    lcd.display.hw.panel_type = ESP_DISPLAY_PRESENT_PANEL_MIPI_DSI;
    lcd.display.hw.input_pixel_format = ESP_DISPLAY_PRESENT_PIXEL_FORMAT_RGB888;
    lcd.display.fb.mode = ESP_DISPLAY_PRESENT_MODE_AUTO;
    lcd.touch = wt_bsp_touch_get_handle(touch);

    ESP_GOTO_ON_ERROR(esp_gsp_esp_lcd_start(&app, &lcd, &ui), cleanup, TAG, "Start brightness scene");
    ESP_GOTO_ON_ERROR(wt_bsp_dsi_set_brightness(dsi, INITIAL_BRIGHTNESS_PERCENT), cleanup, TAG, "Set backlight");
    ESP_GOTO_ON_ERROR(esp_gsp_on_event(ui, on_ui_event, dsi), cleanup, TAG, "Connect slider events");
    ESP_LOGI(TAG, "Brightness %u%% on %s", INITIAL_BRIGHTNESS_PERCENT, wt_bsp_board_get_name(wt_bsp_get_board()));
    /* GSP 任务继续读取触点和绘制界面，借用面板与触摸句柄直至应用停止。 */
    return;

cleanup:
    ESP_LOGE(TAG, "Setup stopped (%s)", esp_err_to_name(ret));
    if (ui) {
        ESP_RETURN_VOID_ON_ERROR(esp_gsp_stop(ui), TAG, "Stop UI before releasing panel and touch");
    }
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

static esp_err_t open_touch_when_ready(wt_bsp_touch_t touch, wt_bsp_i2c_t i2c)
{
    wt_bsp_i2c_config_t wire;
    wt_bsp_touch_config_t config;
    ESP_RETURN_ON_ERROR(wt_bsp_i2c_get_config(i2c, &wire), TAG, "Read I2C wiring");
    ESP_RETURN_ON_ERROR(wt_bsp_touch_get_config(touch, &config), TAG, "Read touch configuration");
    i2c_master_bus_handle_t bus = wt_bsp_i2c_get_handle(i2c);
    esp_err_t err = ESP_ERR_TIMEOUT;
    unsigned clears = 0;

    for (unsigned attempt = 0; attempt < TOUCH_PROBE_ATTEMPTS; ++attempt) {
        if (attempt) {
            vTaskDelay(pdMS_TO_TICKS(TOUCH_PROBE_INTERVAL_MS));
        }
        /* 复位可能打断上次传输。SCL 被外设拉低时先等待。仅 SDA 卡低时发送总线清除脉冲。 */
        if (gpio_get_level(wire.scl_gpio) && !gpio_get_level(wire.sda_gpio) && clears < TOUCH_MAX_BUS_CLEARS) {
            ESP_RETURN_ON_ERROR(i2c_master_bus_reset(bus), TAG, "Clear I2C bus");
            ++clears;
        }
        if (!gpio_get_level(wire.scl_gpio) || !gpio_get_level(wire.sda_gpio)) {
            err = ESP_ERR_TIMEOUT;
            continue;
        }
        err = i2c_master_probe(bus, config.i2c_address, TOUCH_PROBE_TIMEOUT_MS);
        if (err == ESP_ERR_NOT_FOUND) {
            continue;
        }
        ESP_RETURN_ON_ERROR(err, TAG, "Probe touch address");
        /* 两次应答间隔 20 ms，确保控制器已稳定，再由 BSP 打开设备并读取版本。 */
        vTaskDelay(pdMS_TO_TICKS(TOUCH_STABLE_MS));
        if (!gpio_get_level(wire.scl_gpio) || !gpio_get_level(wire.sda_gpio)) {
            err = ESP_ERR_TIMEOUT;
            continue;
        }
        err = wt_bsp_touch_open(touch, bus);
        if (err == ESP_OK && (clears || attempt)) {
            ESP_LOGI(TAG, "Touch ready on attempt %u, bus clears %u", attempt + 1, clears);
        }
        if (err != ESP_ERR_NOT_FOUND) {
            return err;
        }
    }
    return err;
}

static void on_ui_event(esp_gsp_handle_t ui, const esp_gsp_event_t *event, void *context)
{
    (void)ui;
    if (gsp_brightness_event_is_set_brightness(event)) {
        /* 对于滑条，GSP 将本次触摸提交的值放在事件的 arg 中。 */
        unsigned percent = event->arg;
        ESP_RETURN_VOID_ON_ERROR(wt_bsp_dsi_set_brightness(context, percent), TAG, "Update backlight");
        ESP_LOGI(TAG, "Brightness %u%%", percent);
    }
}
