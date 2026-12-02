/**
 * @file lvgl9_dsi.c
 * @author Wireless-Tag
 * @brief 使用 LVGL 9 的显示、触摸和滑条事件调节 ST7102 背光。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32P4) || !defined(CONFIG_WT_BSP_ENABLE_DSI) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_WT_BSP_ENABLE_TOUCH) || \
    !defined(CONFIG_SPIRAM) || !defined(CONFIG_LV_COLOR_DEPTH_24)
#error "LVGL 9 DSI requires ESP32-P4, DSI, I2C, touch, PSRAM and RGB888. See README.md."
#endif

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_lvgl_port_touch.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "wt_bsp.h"
#include "wt_bsp_dsi.h"
#include "wt_bsp_i2c.h"
#include "wt_bsp_touch.h"

/* ==================== [Defines] =========================================== */

#define INITIAL_BRIGHTNESS 50
#define MIN_BRIGHTNESS     10
#define DRAW_BUFFER_LINES  32
#define TOUCH_OPEN_ATTEMPTS 21
#define TOUCH_RETRY_MS      50
#define TOUCH_BUS_CLEARS    3

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t open_touch_when_ready(wt_bsp_touch_t touch, wt_bsp_i2c_t i2c);
static void create_screen(lv_display_t *display);
static void add_color_mark(lv_obj_t *screen, int x, lv_color_t color);
static void brightness_changed(lv_event_t *event);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "lvgl9_dsi";
static wt_bsp_dsi_t s_dsi;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    s_dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    wt_bsp_touch_t touch = wt_bsp_get_handle(WT_BSP_DEVICE_TOUCH);
    ESP_ERROR_CHECK(s_dsi && i2c && touch ? ESP_OK : ESP_ERR_NOT_FOUND);

    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_120HZ_OPTIONS(1);
    ESP_ERROR_CHECK(wt_bsp_dsi_open_with_options(s_dsi, &options));
    esp_err_t err = open_touch_when_ready(touch, i2c);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open touch: %s", esp_err_to_name(err));
        ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
        return;
    }
    wt_bsp_dsi_info_t info;
    ESP_ERROR_CHECK(wt_bsp_dsi_get_info(s_dsi, &info));

    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.timer_period_ms = 1;
    ESP_ERROR_CHECK(lvgl_port_init(&port));
    /* 持锁到场景和输入设备就绪，避免 LVGL 任务读取半初始化的界面。 */
    ESP_ERROR_CHECK(lvgl_port_lock(0) ? ESP_OK : ESP_ERR_TIMEOUT);
    const lvgl_port_display_cfg_t display_config = {
        .panel_handle = wt_bsp_dsi_get_panel(s_dsi),
        .hres = info.width,
        .vres = info.height,
        .buffer_size = info.width * DRAW_BUFFER_LINES,
        .color_format = LV_COLOR_FORMAT_RGB888,
        /* ST7102 保持竖屏原向。由 port 处理方向可避免向面板发送不支持的交换轴操作。 */
        .flags = { .buff_spiram = true, .sw_rotate = true },
    };
    const lvgl_port_display_dsi_cfg_t dsi_config = {0};
    lv_display_t *display = lvgl_port_add_disp_dsi(&display_config, &dsi_config);
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_FAIL);
    const lvgl_port_touch_cfg_t input = {
        .disp = display,
        .handle = wt_bsp_touch_get_handle(touch),
    };
    ESP_ERROR_CHECK(lvgl_port_add_touch(&input) ? ESP_OK : ESP_FAIL);

    create_screen(display);
    ESP_ERROR_CHECK(wt_bsp_dsi_set_brightness(s_dsi, INITIAL_BRIGHTNESS));
    ESP_LOGI(TAG, "LVGL 9 ready on %s, brightness %d%%",
             wt_bsp_board_get_name(wt_bsp_get_board()), INITIAL_BRIGHTNESS);
    lvgl_port_unlock();
    /* port 的任务继续刷新并读取触摸；BSP 持有的两个句柄在整个界面运行期间有效。 */
}

/* ==================== [Static Functions] ================================== */

static esp_err_t open_touch_when_ready(wt_bsp_touch_t touch, wt_bsp_i2c_t i2c)
{
    wt_bsp_i2c_config_t wire;
    ESP_RETURN_ON_ERROR(wt_bsp_i2c_get_config(i2c, &wire), TAG, "Read I2C wiring");
    i2c_master_bus_handle_t bus = wt_bsp_i2c_get_handle(i2c);
    unsigned clears = 0;
    esp_err_t err = ESP_ERR_TIMEOUT;

    for (unsigned attempt = 1; attempt <= TOUCH_OPEN_ATTEMPTS; ++attempt) {
        if (attempt > 1) {
            vTaskDelay(pdMS_TO_TICKS(TOUCH_RETRY_MS));
        }
        /* 此时应用独占 I²C。软复位可能留下半次传输，IDF 用时钟脉冲协助从机释放 SDA。 */
        if (gpio_get_level(wire.scl_gpio) && !gpio_get_level(wire.sda_gpio) && clears < TOUCH_BUS_CLEARS) {
            ++clears;
            ESP_RETURN_ON_ERROR(i2c_master_bus_reset(bus), TAG, "Clear I2C bus");
        }
        if (!gpio_get_level(wire.scl_gpio) || !gpio_get_level(wire.sda_gpio)) {
            err = ESP_ERR_TIMEOUT;
            continue;
        }
        /* 两线空闲仍可能暂未应答。BSP 在地址 NACK 时返回，此时还没有创建触摸设备。 */
        err = wt_bsp_touch_open(touch, bus);
        if (err != ESP_ERR_NOT_FOUND) {
            if (err == ESP_OK && (attempt > 1 || clears > 0)) {
                ESP_LOGI(TAG, "Touch ready on attempt %u, bus clears %u", attempt, clears);
            }
            break;
        }
    }
    return err;
}

static void create_screen(lv_display_t *display)
{
    lv_obj_t *screen = lv_display_get_screen_active(display);
    lv_obj_t *label = lv_label_create(screen);
    lv_label_set_text_fmt(label, "Brightness %d%%", INITIAL_BRIGHTNESS);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, -50);

    lv_obj_t *slider = lv_slider_create(screen);
    lv_obj_set_size(slider, 360, 24);
    lv_obj_center(slider);
    lv_slider_set_range(slider, MIN_BRIGHTNESS, 100);
    lv_slider_set_value(slider, INITIAL_BRIGHTNESS, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, brightness_changed, LV_EVENT_VALUE_CHANGED, label);

    /* 两个色标也用于检查 RGB888 到 DSI 的红蓝通道顺序。 */
    add_color_mark(screen, -161, lv_color_hex(0xFF0000));
    add_color_mark(screen,  161, lv_color_hex(0x0000FF));
}

static void add_color_mark(lv_obj_t *screen, int x, lv_color_t color)
{
    lv_obj_t *mark = lv_obj_create(screen);
    lv_obj_remove_style_all(mark);
    lv_obj_set_size(mark, 34, 24);
    lv_obj_align(mark, LV_ALIGN_CENTER, x, 48);
    lv_obj_set_style_bg_color(mark, color, 0);
    lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
}

static void brightness_changed(lv_event_t *event)
{
    const int value = lv_slider_get_value(lv_event_get_target_obj(event));
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_dsi_set_brightness(s_dsi, value), TAG, "Set display brightness");
    lv_label_set_text_fmt(lv_event_get_user_data(event), "Brightness %d%%", value);
    ESP_LOGI(TAG, "Brightness %d%%", value);
}
