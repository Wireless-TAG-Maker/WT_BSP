/**
 * @file lvgl8_dsi.c
 * @author Wireless-Tag
 * @brief 在 ST7102 触摸屏上运行 LVGL 8 调光滑条或官方 benchmark 成绩列表。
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

#if defined(CONFIG_LV_USE_DEMO_BENCHMARK) && \
    (!defined(CONFIG_LV_COLOR_SCREEN_TRANSP) || !defined(CONFIG_LV_USE_FONT_COMPRESSED))
#error "The benchmark requires LV_COLOR_SCREEN_TRANSP and LV_USE_FONT_COMPRESSED. See README.md."
#endif

#include <stdatomic.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/ppa.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lv_demos.h"
#include "wt_bsp.h"
#include "wt_bsp_dsi.h"
#include "wt_bsp_i2c.h"
#include "wt_bsp_touch.h"

/* ==================== [Defines] =========================================== */

#define BENCHMARK_REFR_PERIOD_MS 8
#define SCREEN_WIDTH 480
#define SCREEN_HEIGHT 640
#define STRIP_ROWS 32
#define RGB888_BYTES_PER_PIXEL 3
#define FLUSH_ALIGNMENT_PIXELS 16
#define INITIAL_BRIGHTNESS 50
#define TOUCH_OPEN_ATTEMPTS 21
#define TOUCH_RETRY_MS 50
#define TOUCH_BUS_CLEARS 3
#define TOUCH_STABLE_MS 20
#define TOUCH_PROBE_TIMEOUT_MS 200
#define TOUCH_IDLE_DELAY_MS 500
#define TOUCH_IDLE_POLL_MS 32
#define TOUCH_QUEUE_LENGTH 32
#define TOUCH_TASK_STACK_BYTES 4096

/* ==================== [Typedefs] ========================================== */

typedef struct {
    lv_point_t point;
    bool pressed;
    bool edge;
} touch_sample_t;

/* ==================== [Static Prototypes] ================================= */

static void round_display_area(lv_disp_drv_t *driver, lv_area_t *area);
static void flush_display(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *pixels);
static void wait_for_flush(lv_disp_drv_t *driver);
static bool on_ppa_done(ppa_client_handle_t client, ppa_event_data_t *event, void *context);
static bool on_vsync(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context);
static void enable_frame_pacing(void);
static void read_touch(lv_indev_drv_t *driver, lv_indev_data_t *data);
static void touch_task(void *arg);
static void queue_touch(touch_sample_t sample);
static void update_tick(void *context);
static void create_ui(void);
static esp_err_t open_display_and_touch(wt_bsp_i2c_t i2c);
static esp_err_t wait_idle(i2c_master_bus_handle_t bus, const wt_bsp_i2c_config_t *wire);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "lvgl8_dsi";
static wt_bsp_dsi_t s_dsi;
static wt_bsp_touch_t s_touch;
static StaticTask_t s_touch_task_storage;
static StackType_t s_touch_stack[TOUCH_TASK_STACK_BYTES / sizeof(StackType_t)];
static TaskHandle_t s_touch_task;
static atomic_bool s_gui_active = true;
static portMUX_TYPE s_touch_lock = portMUX_INITIALIZER_UNLOCKED;
static touch_sample_t s_touch_queue[TOUCH_QUEUE_LENGTH];
static unsigned s_touch_head;
static unsigned s_touch_count;
static int64_t s_previous_ms;
/* LVGL 8 持有注册时传入的驱动描述和绘图缓冲，整个界面运行期间都要有效。 */
static lv_disp_drv_t s_display_driver;
static lv_indev_drv_t s_input_driver;
static lv_disp_draw_buf_t s_draw_buffer;
static ppa_client_handle_t s_ppa;
static _Alignas(128) lv_color_t s_pixels[2][SCREEN_WIDTH * STRIP_ROWS];
static StaticSemaphore_t s_transfer_done_storage;
static SemaphoreHandle_t s_transfer_done;
static StaticSemaphore_t s_frame_tick_storage;
static SemaphoreHandle_t s_frame_tick;
/* 面板拥有这块扫描缓冲，地址在 DSI 关闭前有效。 */
static uint8_t *s_framebuffer;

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

    /* 两个条带轮流绘制和转换。LVGL 同时只会提交一个 PPA 事务。 */
    const ppa_client_config_t ppa = { .oper_type = PPA_OPERATION_SRM };
    err = ppa_register_client(&ppa, &s_ppa);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Register PPA (%s)", esp_err_to_name(err));
        ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
        return;
    }
    s_transfer_done = xSemaphoreCreateBinaryStatic(&s_transfer_done_storage);
    const ppa_event_callbacks_t ppa_events = { .on_trans_done = on_ppa_done };
    ESP_ERROR_CHECK(ppa_client_register_event_callbacks(s_ppa, &ppa_events));
    lv_init();
    /* 独立于 GUI 任务更新毫秒时钟，绘制或触摸读取期间经过的时间也会计入。 */
    const esp_timer_create_args_t tick_args = {
        .callback = update_tick, .name = "lv_tick", .skip_unhandled_events = true,
    };
    esp_timer_handle_t tick_timer;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
    s_previous_ms = esp_timer_get_time() / 1000;
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 1000));
    lv_disp_draw_buf_init(&s_draw_buffer, s_pixels[0], s_pixels[1], SCREEN_WIDTH * STRIP_ROWS);
    lv_disp_drv_init(&s_display_driver);
    s_display_driver.hor_res = SCREEN_WIDTH;
    s_display_driver.ver_res = SCREEN_HEIGHT;
    s_display_driver.draw_buf = &s_draw_buffer;
    s_display_driver.rounder_cb = round_display_area;
    s_display_driver.flush_cb = flush_display;
    s_display_driver.wait_cb = wait_for_flush;
    lv_disp_t *display = lv_disp_drv_register(&s_display_driver);
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_ERR_NO_MEM);

    lv_indev_drv_init(&s_input_driver);
    s_input_driver.type = LV_INDEV_TYPE_POINTER;
    s_input_driver.read_cb = read_touch;
    s_input_driver.disp = display;
    ESP_ERROR_CHECK(lv_indev_drv_register(&s_input_driver) ? ESP_OK : ESP_ERR_NO_MEM);
    /* 两核 P4 让 CPU1 独占触摸采样，GUI 任务只消费已经读好的坐标。 */
    s_touch_task = xTaskCreateStaticPinnedToCore(touch_task, "lv_touch", sizeof(s_touch_stack),
                                                 NULL, 3, s_touch_stack, &s_touch_task_storage,
                                                 configNUMBER_OF_CORES - 1);
    ESP_ERROR_CHECK(s_touch_task ? ESP_OK : ESP_ERR_NO_MEM);

    create_ui();
    lv_refr_now(display);
    ESP_ERROR_CHECK(wt_bsp_dsi_set_brightness(s_dsi, INITIAL_BRIGHTNESS));
    ESP_LOGI(TAG, "Brightness %u%%", (unsigned)INITIAL_BRIGHTNESS);

    while (true) {
        if (s_frame_tick) {
            /* 只检查待刷区域。二值信号会合并繁忙期间错过的节拍。 */
            xSemaphoreTake(s_frame_tick, portMAX_DELAY);
            lv_timer_ready(display->refr_timer);
        }
        uint32_t wait_ms = lv_timer_handler();
        if (!s_frame_tick) {
            /* 官方 benchmark 计分期间按 LVGL 自身的定时器调度。 */
            TickType_t wait_ticks = pdMS_TO_TICKS(wait_ms);
            vTaskDelay(wait_ticks ? wait_ticks : 1);
        }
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

static void round_display_area(lv_disp_drv_t *driver, lv_area_t *area)
{
    (void)driver;
    /* RGB888 在加密 PSRAM 上要求每行的起点和长度按 16 字节对齐。
     * 480 是 16 的倍数，LVGL 重画这整个区间后，PPA 可以直接写入。 */
    area->x1 &= ~(FLUSH_ALIGNMENT_PIXELS - 1);
    area->x2 |= FLUSH_ALIGNMENT_PIXELS - 1;
}

static void flush_display(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *pixels)
{
    const int width = lv_area_get_width(area);
    const int height = lv_area_get_height(area);
    /* 输入是紧密排列的局部 BGRA 条带。输出从整块面板缓冲的基址、行宽和偏移定位。 */
    const ppa_srm_oper_config_t convert = {
        .in = {
            .buffer = pixels, .pic_w = width, .pic_h = height,
            .block_w = width, .block_h = height,
            .srm_cm = PPA_SRM_COLOR_MODE_ARGB8888,
        },
        .out = {
            .buffer = s_framebuffer,
            .buffer_size = SCREEN_WIDTH * SCREEN_HEIGHT * RGB888_BYTES_PER_PIXEL,
            .pic_w = SCREEN_WIDTH, .pic_h = SCREEN_HEIGHT,
            .block_offset_x = area->x1, .block_offset_y = area->y1,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB888,
        },
        .scale_x = 1.0f, .scale_y = 1.0f,
        .mode = PPA_TRANS_MODE_NON_BLOCKING,
        .user_data = s_transfer_done,
    };
    /* 提交后 LVGL 立即在另一条带上绘制，驱动负责 DMA 缓存同步。 */
    ESP_ERROR_CHECK(ppa_do_scale_rotate_mirror(s_ppa, &convert));
}

static bool IRAM_ATTR on_ppa_done(ppa_client_handle_t client, ppa_event_data_t *event, void *context)
{
    (void)client;
    (void)event;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(context, &woken);
    return woken == pdTRUE;
}

static void wait_for_flush(lv_disp_drv_t *driver)
{
    /* LVGL 准备提交下一条带时调用，只在上一次 DMA 完成后归还条带。 */
    xSemaphoreTake(s_transfer_done, portMAX_DELAY);
    lv_disp_flush_ready(driver);
}

static bool IRAM_ATTR on_vsync(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context)
{
    (void)panel;
    (void)event;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(context, &woken);
    return woken == pdTRUE;
}

static void enable_frame_pacing(void)
{
    /* 滑条及成绩页都按面板当前时序，在每次 VSYNC 后处理输入、动画和待刷区域。 */
    s_frame_tick = xSemaphoreCreateBinaryStatic(&s_frame_tick_storage);
    const esp_lcd_dpi_panel_event_callbacks_t events = { .on_vsync = on_vsync };
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(wt_bsp_dsi_get_panel(s_dsi), &events, s_frame_tick));
}

static void queue_touch(touch_sample_t sample)
{
    for (;;) {
        portENTER_CRITICAL(&s_touch_lock);
        unsigned tail = (s_touch_head + s_touch_count) % TOUCH_QUEUE_LENGTH;
        unsigned previous = (tail + TOUCH_QUEUE_LENGTH - 1) % TOUCH_QUEUE_LENGTH;
        /* 拖动只需要最近坐标。保留按下时的坐标和松开事件，避免 GUI 下一次
         * 取样前已经结束的短按被合并掉。 */
        if (s_touch_count && !sample.edge && !s_touch_queue[previous].edge) {
            s_touch_queue[previous] = sample;
        } else if (s_touch_count < TOUCH_QUEUE_LENGTH) {
            s_touch_queue[tail] = sample;
            ++s_touch_count;
        } else {
            portEXIT_CRITICAL(&s_touch_lock);
            vTaskDelay(1);
            continue;
        }
        portEXIT_CRITICAL(&s_touch_lock);
        return;
    }
}

static void touch_task(void *arg)
{
    (void)arg;
    touch_sample_t sample = {0};
    TickType_t last_contact = xTaskGetTickCount();
    for (;;) {
        TickType_t start = xTaskGetTickCount();
        wt_bsp_touch_point_t point;
        uint8_t count;
        ESP_ERROR_CHECK(wt_bsp_touch_read_points(s_touch, &point, 1, &count));
        sample.edge = sample.pressed != (count != 0);
        sample.pressed = count != 0;
        if (sample.pressed) {
            sample.point.x = point.x;
            sample.point.y = point.y;
            last_contact = start;
        }
        if (sample.pressed || sample.edge) {
            queue_touch(sample);
        }

        /* 从本轮开始算周期，I²C 传输时间已包含在 8/32 ms 之内。 */
        bool fast = atomic_load(&s_gui_active) || start - last_contact < pdMS_TO_TICKS(TOUCH_IDLE_DELAY_MS);
        TickType_t period = pdMS_TO_TICKS(fast ? LV_INDEV_DEF_READ_PERIOD : TOUCH_IDLE_POLL_MS);
        TickType_t elapsed = xTaskGetTickCount() - start;
        if (elapsed < period) {
            ulTaskNotifyTake(pdTRUE, period - elapsed);
        }
    }
}

static void read_touch(lv_indev_drv_t *driver, lv_indev_data_t *data)
{
    static touch_sample_t last;
    portENTER_CRITICAL(&s_touch_lock);
    if (s_touch_count) {
        last = s_touch_queue[s_touch_head];
        s_touch_head = (s_touch_head + 1) % TOUCH_QUEUE_LENGTH;
        --s_touch_count;
    }
    data->continue_reading = s_touch_count != 0;
    portEXIT_CRITICAL(&s_touch_lock);
    data->state = last.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->point = last.point;

    /* 滚动对象和动画只在 GUI 线程查询。活动恢复时唤醒可能正等 32 ms 的采样任务。 */
    bool active = last.pressed || lv_disp_get_inactive_time(driver->disp) < TOUCH_IDLE_DELAY_MS ||
                  lv_indev_get_scroll_obj(lv_indev_get_act()) || lv_anim_count_running();
    bool was_active = atomic_exchange(&s_gui_active, active);
    if (active && !was_active) {
        xTaskNotifyGive(s_touch_task);
    }
}

#if LV_USE_DEMO_BENCHMARK
static void benchmark_finished(void)
{
    /* 官方跑分已恢复显示和动画定时器。成绩页随后由 LVGL 创建并处理手势。 */
    enable_frame_pacing();
    ESP_LOGI(TAG, "Benchmark complete. Swipe the results list up or down.");
}

static void create_ui(void)
{
    /* 官方计分期间临时改用 1 ms，结束后恢复这里设置的成绩页周期。 */
    lv_timer_set_period(lv_disp_get_default()->refr_timer, BENCHMARK_REFR_PERIOD_MS);
    lv_timer_set_period(lv_anim_get_timer(), BENCHMARK_REFR_PERIOD_MS);
    lv_demo_benchmark_set_finished_cb(benchmark_finished);
    lv_demo_benchmark_set_max_speed(true);
    lv_demo_benchmark();
}
#else
static void change_brightness(lv_event_t *event)
{
    unsigned value = (unsigned)lv_slider_get_value(lv_event_get_target(event));
    ESP_ERROR_CHECK(wt_bsp_dsi_set_brightness(s_dsi, value));
    lv_label_set_text_fmt(lv_event_get_user_data(event), "Backlight %u%%", value);
    ESP_LOGI(TAG, "Brightness %u%%", value);
}

static void create_ui(void)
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

    lv_obj_t *label = lv_label_create(screen);
    lv_label_set_text_fmt(label, "Backlight %u%%", (unsigned)INITIAL_BRIGHTNESS);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, -48);
    lv_obj_add_event_cb(slider, change_brightness, LV_EVENT_VALUE_CHANGED, label);
    enable_frame_pacing();
}
#endif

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
#if LV_USE_DEMO_BENCHMARK
    /* 压力测试固件使用高速扫描；默认亮度滑条使用厂家推荐的工作时序。 */
    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_120HZ_OPTIONS(1);
#else
    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_60HZ_OPTIONS(1);
#endif
    ESP_RETURN_ON_ERROR(wt_bsp_dsi_open_with_options(s_dsi, &options), TAG, "Open DSI");
    void *framebuffer = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(wt_bsp_dsi_get_panel(s_dsi), 1, &framebuffer),
                        TAG, "Get DSI frame buffer");
    s_framebuffer = framebuffer;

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
