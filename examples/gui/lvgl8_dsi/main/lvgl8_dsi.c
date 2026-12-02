/**
 * @file lvgl8_dsi.c
 * @author Wireless-Tag
 * @brief 使用 LVGL 8 的显示与输入驱动在 ST7102 上通过触摸滑条调节背光。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_DSI) || !defined(CONFIG_WT_BSP_ENABLE_I2C) || \
    !defined(CONFIG_WT_BSP_ENABLE_TOUCH) || !defined(CONFIG_LV_COLOR_DEPTH_32)
#error "This example requires DSI, I2C, touch and LVGL 8 at 32-bit color depth. See README.md."
#endif

#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "wt_bsp.h"
#include "wt_bsp_dsi.h"
#include "wt_bsp_i2c.h"
#include "wt_bsp_touch.h"

/* ==================== [Defines] =========================================== */

#define SCREEN_WIDTH 480
#define SCREEN_HEIGHT 640
#define STRIP_ROWS 16
#define INITIAL_BRIGHTNESS 50
#define TOUCH_OPEN_ATTEMPTS 21
#define TOUCH_RETRY_MS 50
#define TOUCH_BUS_CLEARS 3
#define TOUCH_STABLE_MS 20
#define TOUCH_PROBE_TIMEOUT_MS 200

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static void flush_display(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *pixels);
static void read_touch(lv_indev_drv_t *driver, lv_indev_data_t *data);
static void update_tick(void *context);
static void change_brightness(lv_event_t *event);
static void create_slider(void);
static esp_err_t open_display_and_touch(wt_bsp_i2c_t i2c);
static esp_err_t wait_idle(i2c_master_bus_handle_t bus, const wt_bsp_i2c_config_t *wire);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "lvgl8_dsi";
static wt_bsp_dsi_t s_dsi;
static wt_bsp_touch_t s_touch;
static lv_obj_t *s_label;
static int64_t s_previous_ms;
/* LVGL 8 持有注册时传入的驱动描述和绘图缓冲，整个界面运行期间都要有效。 */
static lv_disp_drv_t s_display_driver;
static lv_indev_drv_t s_input_driver;
static lv_disp_draw_buf_t s_draw_buffer;
static lv_color_t s_pixels[SCREEN_WIDTH * STRIP_ROWS];
static uint8_t s_bgr[SCREEN_WIDTH * STRIP_ROWS * 3];

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    s_dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    s_touch = wt_bsp_get_handle(WT_BSP_DEVICE_TOUCH);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    ESP_ERROR_CHECK(s_dsi && s_touch && i2c ? ESP_OK : ESP_ERR_NOT_FOUND);

    esp_err_t err = open_display_and_touch(i2c);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Display/touch startup failed: %s", esp_err_to_name(err));
        ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
        return;
    }

    lv_init();
    /* 独立于 GUI 任务更新毫秒时钟，绘制或触摸读取期间经过的时间也会计入。 */
    const esp_timer_create_args_t tick_args = {
        .callback = update_tick, .name = "lv_tick", .skip_unhandled_events = true,
    };
    esp_timer_handle_t tick_timer;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
    s_previous_ms = esp_timer_get_time() / 1000;
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 1000));
    lv_disp_draw_buf_init(&s_draw_buffer, s_pixels, NULL, SCREEN_WIDTH * STRIP_ROWS);
    lv_disp_drv_init(&s_display_driver);
    s_display_driver.hor_res = SCREEN_WIDTH;
    s_display_driver.ver_res = SCREEN_HEIGHT;
    s_display_driver.draw_buf = &s_draw_buffer;
    s_display_driver.flush_cb = flush_display;
    lv_disp_t *display = lv_disp_drv_register(&s_display_driver);
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_ERR_NO_MEM);

    lv_indev_drv_init(&s_input_driver);
    s_input_driver.type = LV_INDEV_TYPE_POINTER;
    s_input_driver.read_cb = read_touch;
    s_input_driver.disp = display;
    ESP_ERROR_CHECK(lv_indev_drv_register(&s_input_driver) ? ESP_OK : ESP_ERR_NO_MEM);

    create_slider();
    lv_refr_now(display);
    ESP_ERROR_CHECK(wt_bsp_dsi_set_brightness(s_dsi, INITIAL_BRIGHTNESS));
    ESP_LOGI(TAG, "Brightness %u%%", (unsigned)INITIAL_BRIGHTNESS);

    /* 显示、触摸和事件在同一任务中处理，睡到 LVGL 下次需要运行的时刻。 */
    while (true) {
        TickType_t wait_ticks = pdMS_TO_TICKS(lv_timer_handler());
        vTaskDelay(wait_ticks ? wait_ticks : 1);
    }
}

/* ==================== [Static Functions] ================================== */

static void update_tick(void *context)
{
    (void)context;
    int64_t now_ms = esp_timer_get_time() / 1000;
    lv_tick_inc((uint32_t)(now_ms - s_previous_ms));
    s_previous_ms = now_ms;
}

static void flush_display(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *pixels)
{
    /* LVGL 8 的每个像素占 4 字节。ST7102 帧缓冲按 B、G、R 紧密排列，每像素 3 字节。 */
    size_t count = (size_t)lv_area_get_width(area) * lv_area_get_height(area);
    for (size_t i = 0; i < count; ++i) {
        s_bgr[i * 3] = pixels[i].ch.blue;
        s_bgr[i * 3 + 1] = pixels[i].ch.green;
        s_bgr[i * 3 + 2] = pixels[i].ch.red;
    }
    /* LVGL 区域含末行末列，ESP LCD 右下坐标为开区间。同步复制后才能复用条带。 */
    ESP_ERROR_CHECK(wt_bsp_dsi_draw_bitmap(s_dsi, area->x1, area->y1, area->x2 + 1, area->y2 + 1,
                                          s_bgr, count * 3));
    lv_disp_flush_ready(driver);
}

static void read_touch(lv_indev_drv_t *driver, lv_indev_data_t *data)
{
    (void)driver;
    wt_bsp_touch_point_t point;
    uint8_t count;
    ESP_ERROR_CHECK(wt_bsp_touch_read_points(s_touch, &point, 1, &count));
    data->state = count ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (count) {
        data->point.x = point.x;
        data->point.y = point.y;
    }
}

static void change_brightness(lv_event_t *event)
{
    unsigned value = (unsigned)lv_slider_get_value(lv_event_get_target(event));
    ESP_ERROR_CHECK(wt_bsp_dsi_set_brightness(s_dsi, value));
    lv_label_set_text_fmt(s_label, "Backlight %u%%", value);
    ESP_LOGI(TAG, "Brightness %u%%", value);
}

static void create_slider(void)
{
    lv_obj_t *screen = lv_scr_act();
    lv_obj_t *slider = lv_slider_create(screen);
    lv_obj_set_size(slider, 360, 20);
    lv_obj_center(slider);
    lv_slider_set_range(slider, 10, 100);
    lv_slider_set_value(slider, INITIAL_BRIGHTNESS, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0x2354cf), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0xd52f42), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0xd52f42), LV_PART_KNOB);

    s_label = lv_label_create(screen);
    lv_label_set_text_fmt(s_label, "Backlight %u%%", (unsigned)INITIAL_BRIGHTNESS);
    lv_obj_align(s_label, LV_ALIGN_CENTER, 0, -48);
    lv_obj_add_event_cb(slider, change_brightness, LV_EVENT_VALUE_CHANGED, NULL);
}

static esp_err_t wait_idle(i2c_master_bus_handle_t bus, const wt_bsp_i2c_config_t *wire)
{
    unsigned clears = 0;
    for (unsigned attempt = 0; attempt < TOUCH_OPEN_ATTEMPTS; ++attempt) {
        if (attempt) {
            vTaskDelay(pdMS_TO_TICKS(TOUCH_RETRY_MS));
        }
        /* 应用此时独占总线。SCL 被外设拉低时先等待，SDA 卡低才通知主控发清除脉冲。 */
        if (!gpio_get_level(wire->scl_gpio)) {
            continue;
        }
        if (!gpio_get_level(wire->sda_gpio) && clears < TOUCH_BUS_CLEARS) {
            ESP_RETURN_ON_ERROR(i2c_master_bus_reset(bus), TAG, "Clear I2C bus");
            ++clears;
        }
        if (gpio_get_level(wire->scl_gpio) && gpio_get_level(wire->sda_gpio)) {
            if (attempt || clears) {
                ESP_LOGI(TAG, "Bus idle on check %u, bus clears %u", attempt + 1, clears);
            }
            return ESP_OK;
        }
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t open_display_and_touch(wt_bsp_i2c_t i2c)
{
    wt_bsp_i2c_config_t wire;
    wt_bsp_touch_config_t config;
    ESP_RETURN_ON_ERROR(wt_bsp_i2c_get_config(i2c, &wire), TAG, "Read I2C wiring");
    ESP_RETURN_ON_ERROR(wt_bsp_touch_get_config(s_touch, &config), TAG, "Read touch address");
    i2c_master_bus_handle_t bus = wt_bsp_i2c_get_handle(i2c);

    /* 先清除前一次复位留下的半次传输。两次地址应答之间利用屏幕自身的初始化时间。 */
    ESP_RETURN_ON_ERROR(wait_idle(bus, &wire), TAG, "Wait for idle I2C");
    esp_err_t ret = i2c_master_probe(bus, config.i2c_address, TOUCH_PROBE_TIMEOUT_MS);
    if (ret != ESP_OK && ret != ESP_ERR_NOT_FOUND) {
        return ret;
    }
    bool acknowledged = ret == ESP_OK;
    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_120HZ_OPTIONS(1);
    ESP_RETURN_ON_ERROR(wt_bsp_dsi_open_with_options(s_dsi, &options), TAG, "Open DSI");

    for (unsigned attempt = 1; attempt <= TOUCH_OPEN_ATTEMPTS; ++attempt) {
        if (!gpio_get_level(wire.scl_gpio) || !gpio_get_level(wire.sda_gpio)) {
            acknowledged = false;
            ret = ESP_ERR_TIMEOUT;
        } else if (acknowledged) {
            /* BSP 会再次探测地址，再读取版本寄存器。驱动的读取错误直接返回。 */
            ret = wt_bsp_touch_open(s_touch, bus);
            if (ret != ESP_ERR_NOT_FOUND) {
                if (ret == ESP_OK && attempt > 1) {
                    ESP_LOGI(TAG, "Touch ready on attempt %u", attempt);
                }
                return ret;
            }
            acknowledged = false;
        } else {
            ret = i2c_master_probe(bus, config.i2c_address, TOUCH_PROBE_TIMEOUT_MS);
            if (ret != ESP_OK && ret != ESP_ERR_NOT_FOUND) {
                return ret;
            }
            acknowledged = ret == ESP_OK;
        }
        if (attempt < TOUCH_OPEN_ATTEMPTS) {
            vTaskDelay(pdMS_TO_TICKS(acknowledged ? TOUCH_STABLE_MS : TOUCH_RETRY_MS));
        }
    }
    /* 最后一轮只收到第一次 ACK 时尚未完成启动。 */
    return ret == ESP_OK ? ESP_ERR_TIMEOUT : ret;
}
