/**
 * @file lvgl9_dsi.c
 * @author Wireless-Tag
 * @brief 使用 LVGL 9 和异步 RGB888 显示运行调光滑条或官方 benchmark。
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

#if defined(CONFIG_LV_USE_DEMO_BENCHMARK) && \
    (!defined(CONFIG_LV_USE_PERF_MONITOR) || !defined(CONFIG_LV_USE_SNAPSHOT))
#error "The official benchmark requires the LVGL performance monitor and snapshot support. See README.md."
#endif

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/semphr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "demos/benchmark/lv_demo_benchmark.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "wt_bsp.h"
#include "wt_bsp_dsi.h"
#include "wt_bsp_i2c.h"
#include "wt_bsp_touch.h"

/* ==================== [Defines] =========================================== */

#define INITIAL_BRIGHTNESS 50
#define MIN_BRIGHTNESS     10
#define SCREEN_WIDTH        480
#if LV_USE_DEMO_BENCHMARK
#define BENCHMARK_REFR_PERIOD_MS 8
#define DRAW_BUFFER_LINES    64
#define SCORE_SNAPSHOT_BYTES (2U * 1024U * 1024U)
#else
#define DRAW_BUFFER_LINES    32
#endif
#define RGB888_PIXEL_BYTES  3
#define TOUCH_ACTIVE_MS     8
#define TOUCH_IDLE_MS       32
#define TOUCH_IDLE_AFTER_MS 500
#define TOUCH_QUEUE_LENGTH  32
#define TOUCH_STACK_BYTES   4096
#define TOUCH_OPEN_ATTEMPTS 21
#define TOUCH_RETRY_MS      50
#define TOUCH_BUS_CLEARS    3

/* ==================== [Typedefs] ========================================== */

typedef struct {
    lv_point_t point;
    bool pressed;
    bool edge;
} touch_sample_t;

/* ==================== [Static Prototypes] ================================= */

static esp_err_t open_touch_when_ready(wt_bsp_touch_t touch, wt_bsp_i2c_t i2c);
static void create_screen(lv_display_t *display);
static void flush_display(lv_display_t *display, const lv_area_t *area, uint8_t *pixels);
static void wait_for_flush(lv_display_t *display);
static bool transfer_done(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context);
static bool on_vsync(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context);
static void align_dirty_area(lv_event_t *event);
static void enable_frame_pacing(lv_display_t *display);
static void pause_refresh_timer(lv_event_t *event);
static void wait_for_frame(lv_event_t *event);
static void touch_task(void *arg);
static void queue_touch(touch_sample_t sample);
static void read_touch(lv_indev_t *input, lv_indev_data_t *data);
#if LV_USE_DEMO_BENCHMARK
static void benchmark_finished(const lv_demo_benchmark_summary_t *summary);
static void cache_score_table(lv_obj_t *table);
static void draw_score_table(lv_event_t *event);
static void release_score_table(lv_event_t *event);
#else
static void add_color_mark(lv_obj_t *screen, int x, lv_color_t color);
static void brightness_changed(lv_event_t *event);
#endif

/* ==================== [Static Variables] ================================== */

static const char *TAG = "lvgl9_dsi";
static wt_bsp_dsi_t s_dsi;
static uint8_t s_draw_pixels[2][SCREEN_WIDTH * DRAW_BUFFER_LINES * RGB888_PIXEL_BYTES]
    __attribute__((aligned(64)));
static StaticSemaphore_t s_transfer_storage;
static StaticSemaphore_t s_frame_storage;
static SemaphoreHandle_t s_transfer_done;
static SemaphoreHandle_t s_frame_tick;
static StaticTask_t s_touch_task_storage;
static StackType_t s_touch_stack[TOUCH_STACK_BYTES / sizeof(StackType_t)];
static touch_sample_t s_touch_queue[TOUCH_QUEUE_LENGTH];
static unsigned s_touch_head;
static unsigned s_touch_count;
static portMUX_TYPE s_touch_lock = portMUX_INITIALIZER_UNLOCKED;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    s_dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    wt_bsp_touch_t touch = wt_bsp_get_handle(WT_BSP_DEVICE_TOUCH);
    ESP_ERROR_CHECK(s_dsi && i2c && touch ? ESP_OK : ESP_ERR_NOT_FOUND);

#if LV_USE_DEMO_BENCHMARK
    /* 压力测试固件使用高速扫描；默认亮度滑条使用厂家推荐的工作时序。 */
    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_120HZ_OPTIONS(1);
#else
    const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_60HZ_OPTIONS(1);
#endif
    ESP_ERROR_CHECK(wt_bsp_dsi_open_with_options(s_dsi, &options));
    esp_err_t err = open_touch_when_ready(touch, i2c);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open touch: %s", esp_err_to_name(err));
        ESP_ERROR_CHECK_WITHOUT_ABORT(wt_bsp_deinit());
        return;
    }
    wt_bsp_dsi_info_t info;
    ESP_ERROR_CHECK(wt_bsp_dsi_get_info(s_dsi, &info));

    ESP_ERROR_CHECK(info.width == SCREEN_WIDTH && info.pixel_format == LCD_COLOR_FMT_RGB888
                    ? ESP_OK : ESP_ERR_NOT_SUPPORTED);
    esp_lcd_panel_handle_t panel = wt_bsp_dsi_get_panel(s_dsi);
    s_transfer_done = xSemaphoreCreateBinaryStatic(&s_transfer_storage);
    s_frame_tick = xSemaphoreCreateBinaryStatic(&s_frame_storage);
    const esp_lcd_dpi_panel_event_callbacks_t callbacks = {
        .on_color_trans_done = transfer_done,
        .on_vsync = on_vsync,
    };
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(panel, &callbacks, NULL));
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_enable_dma2d(panel));

    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.task_affinity = 0;
    port.timer_period_ms = 1;
    ESP_ERROR_CHECK(lvgl_port_init(&port));
    /* 持锁到场景和输入设备就绪，避免 LVGL 任务读取半初始化的界面。 */
    ESP_ERROR_CHECK(lvgl_port_lock(0) ? ESP_OK : ESP_ERR_TIMEOUT);
    lv_display_t *display = lv_display_create(info.width, info.height);
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_ERR_NO_MEM);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(display, s_draw_pixels[0], s_draw_pixels[1],
                           sizeof(s_draw_pixels[0]), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush_display);
    lv_display_set_flush_wait_cb(display, wait_for_flush);
    lv_display_add_event_cb(display, align_dirty_area, LV_EVENT_INVALIDATE_AREA, NULL);

    lv_indev_t *input = lv_indev_create();
    ESP_ERROR_CHECK(input ? ESP_OK : ESP_ERR_NO_MEM);
    lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input, display);
    lv_indev_set_read_cb(input, read_touch);
    /* 采样任务按需唤醒 port 的输入读取，保持 TIMER 模式以便一次消费多个边沿。 */
    lv_timer_pause(lv_indev_get_read_timer(input));
    TaskHandle_t sampler = xTaskCreateStaticPinnedToCore(touch_task, "touch", TOUCH_STACK_BYTES,
                                                         touch, 4, s_touch_stack, &s_touch_task_storage, 1);
    ESP_ERROR_CHECK(sampler ? ESP_OK : ESP_ERR_NO_MEM);

    create_screen(display);
    ESP_ERROR_CHECK(wt_bsp_dsi_set_brightness(s_dsi, INITIAL_BRIGHTNESS));
    ESP_LOGI(TAG, "LVGL 9 ready on %s, brightness %d%%",
             wt_bsp_board_get_name(wt_bsp_get_board()), INITIAL_BRIGHTNESS);
    lvgl_port_unlock();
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

static void align_dirty_area(lv_event_t *event)
{
    /* ESP32-P4 向加密 PSRAM 做二维 DMA 写入时，每行地址和长度需按 16 字节对齐。
     * 横向扩展到 16 个 RGB888 像素的倍数，LVGL 会重画完整的目标区域。 */
    lv_area_t *area = lv_event_get_invalidated_area(event);
    area->x1 &= ~15;
    area->x2 |= 15;
}

static void flush_display(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    (void)display;
    /* 两个条带均为紧密排列的原生 RGB888。DMA2D 复制本条带时，LVGL 可以绘制下一条。 */
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(wt_bsp_dsi_get_panel(s_dsi),
                                              area->x1, area->y1, area->x2 + 1, area->y2 + 1, pixels));
}

static bool IRAM_ATTR transfer_done(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context)
{
    (void)panel;
    (void)event;
    (void)context;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_transfer_done, &woken);
    return woken == pdTRUE;
}

static void wait_for_flush(lv_display_t *display)
{
    (void)display;
    /* LVGL 9 在 wait_cb 返回后自行释放上次提交的绘图缓冲。 */
    xSemaphoreTake(s_transfer_done, portMAX_DELAY);
}

static bool IRAM_ATTR on_vsync(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context)
{
    (void)panel;
    (void)event;
    (void)context;
    BaseType_t woken = pdFALSE;
    /* 界面空闲时 GUI 没有等待此信号，持续扫描仅保留一个可用节拍。 */
    xSemaphoreGiveFromISR(s_frame_tick, &woken);
    return woken == pdTRUE;
}

static void enable_frame_pacing(lv_display_t *display)
{
    lv_display_add_event_cb(display, pause_refresh_timer, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(display, wait_for_frame, LV_EVENT_RENDER_START, NULL);
}

static void pause_refresh_timer(lv_event_t *event)
{
    /* 官方监视器通常让刷新定时器保持运行。暂停后，新的脏区会由 LVGL 自行唤醒。 */
    lv_timer_pause(lv_display_get_refr_timer(lv_event_get_target(event)));
}

static void wait_for_frame(lv_event_t *event)
{
    (void)event;
    /* 有脏区才进入 RENDER_START。界面空闲时扫描节拍不会唤醒 GUI 任务。 */
    xSemaphoreTake(s_frame_tick, portMAX_DELAY);
}

static void queue_touch(touch_sample_t sample)
{
    for (;;) {
        portENTER_CRITICAL(&s_touch_lock);
        unsigned tail = (s_touch_head + s_touch_count) % TOUCH_QUEUE_LENGTH;
        unsigned previous = (tail + TOUCH_QUEUE_LENGTH - 1) % TOUCH_QUEUE_LENGTH;
        /* 合并连续移动；按下的位置及随后的松开各保留一条。 */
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
        ESP_ERROR_CHECK(lvgl_port_task_wake(LVGL_PORT_EVENT_TOUCH, NULL));
        return;
    }
}

static void touch_task(void *arg)
{
    wt_bsp_touch_t touch = arg;
    touch_sample_t sample = {0};
    TickType_t last_contact = xTaskGetTickCount();
    for (;;) {
        TickType_t start = xTaskGetTickCount();
        wt_bsp_touch_point_t point;
        uint8_t count;
        ESP_ERROR_CHECK(wt_bsp_touch_read_points(touch, &point, 1, &count));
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
        bool active = start - last_contact < pdMS_TO_TICKS(TOUCH_IDLE_AFTER_MS);
        vTaskDelayUntil(&start, pdMS_TO_TICKS(active ? TOUCH_ACTIVE_MS : TOUCH_IDLE_MS));
    }
}

static void read_touch(lv_indev_t *input, lv_indev_data_t *data)
{
    (void)input;
    static touch_sample_t last;
    portENTER_CRITICAL(&s_touch_lock);
    if (s_touch_count) {
        last = s_touch_queue[s_touch_head];
        s_touch_head = (s_touch_head + 1) % TOUCH_QUEUE_LENGTH;
        --s_touch_count;
    }
    data->continue_reading = s_touch_count != 0;
    portEXIT_CRITICAL(&s_touch_lock);
    data->point = last.point;
    data->state = last.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

#if LV_USE_DEMO_BENCHMARK
static void benchmark_finished(const lv_demo_benchmark_summary_t *summary)
{
    /* 注册完成回调后，LVGL 9 将成绩页的创建交给应用。继续使用官方可滚动表格。 */
    lv_demo_benchmark_summary_display(summary);
    lv_obj_t *table = lv_obj_get_child_by_type(lv_screen_active(), 0, &lv_table_class);
    if (table) {
        cache_score_table(table);
    }
    enable_frame_pacing(lv_display_get_default());
    if (summary->valid_scene_cnt > 0) {
        ESP_LOGI(TAG, "Benchmark complete: %ld scenes, average %ld FPS, render %ld ms, flush %ld ms",
                 (long)summary->valid_scene_cnt, (long)(summary->total_avg_fps / summary->valid_scene_cnt),
                 (long)(summary->total_avg_render_time / summary->valid_scene_cnt),
                 (long)(summary->total_avg_flush_time / summary->valid_scene_cnt));
    }
}

static void cache_score_table(lv_obj_t *table)
{
    /* 官方成绩生成后数据已经固定。暂时展开表格，保留全部行的排版和字体。 */
    int32_t max_height = lv_obj_get_style_max_height(table, LV_PART_MAIN);
    lv_scrollbar_mode_t scrollbar = lv_obj_get_scrollbar_mode(table);
    lv_obj_set_style_max_height(table, LV_COORD_MAX, LV_PART_MAIN);
    lv_obj_set_scrollbar_mode(table, LV_SCROLLBAR_MODE_OFF);
    lv_obj_update_layout(table);

    int32_t width = lv_obj_get_width(table);
    int32_t height = lv_obj_get_height(table);
    int32_t margin = 0;
    lv_obj_send_event(table, LV_EVENT_REFR_EXT_DRAW_SIZE, &margin);
    lv_draw_buf_t *pixels = NULL;
    if (width == SCREEN_WIDTH && height > 0 && margin == 0) {
        uint32_t stride = lv_draw_buf_width_to_stride(width, LV_COLOR_FORMAT_RGB888);
        if (stride && (uint32_t)height <= SCORE_SNAPSHOT_BYTES / stride) {
            pixels = lv_snapshot_take(table, LV_COLOR_FORMAT_RGB888);
        }
    }

    /* 恢复控件的可视高度和滚动条。内存不足或表格超过 2 MiB 时仍使用原生绘制。 */
    lv_obj_set_style_max_height(table, max_height, LV_PART_MAIN);
    lv_obj_set_scrollbar_mode(table, scrollbar);
    lv_obj_update_layout(table);
    if (!pixels) {
        return;
    }
    lv_event_dsc_t *release = lv_obj_add_event_cb(table, release_score_table, LV_EVENT_DELETE, pixels);
    if (!release || !lv_obj_add_event_cb(table, draw_score_table,
                                         LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS, pixels)) {
        if (release) {
            lv_obj_remove_event_dsc(table, release);
        }
        lv_draw_buf_destroy(pixels);
        return;
    }
    ESP_LOGI(TAG, "Score table snapshot %u x %u RGB888, %.1f KiB",
             (unsigned)pixels->header.w, (unsigned)pixels->header.h, pixels->data_size / 1024.0);
}

static void draw_score_table(lv_event_t *event)
{
    lv_obj_t *table = lv_event_get_current_target(event);
    const lv_draw_buf_t *pixels = lv_event_get_user_data(event);
    lv_state_t state = lv_obj_get_state(table);
    uint32_t row, column;
    lv_table_get_selected_cell(table, &row, &column);
    /* 点击选中、键盘焦点和编辑态需要绘制当前样式，此时继续走原表的绘制事件。 */
    if ((state & (LV_STATE_FOCUS_KEY | LV_STATE_EDITED)) ||
        (row != LV_TABLE_CELL_NONE && (state & LV_STATE_PRESSED) && !(state & LV_STATE_SCROLLED))) {
        return;
    }

    lv_area_t viewport;
    lv_obj_get_coords(table, &viewport);
    int32_t y = lv_obj_get_scroll_y(table);
    if (lv_obj_get_scroll_x(table) != 0 || y < 0 ||
        y + lv_area_get_height(&viewport) > pixels->header.h ||
        lv_area_get_width(&viewport) != pixels->header.w) {
        return;
    }
    /* 根据原生滚动偏移绘制图像。LVGL 负责裁剪，滚动条及监视器仍由各自图层处理。 */
    lv_draw_image_dsc_t image;
    lv_draw_image_dsc_init(&image);
    image.src = pixels;
    viewport.y1 -= y;
    lv_area_set_height(&viewport, pixels->header.h);
    lv_draw_image(lv_event_get_layer(event), &image, &viewport);
    lv_event_stop_processing(event);
}

static void release_score_table(lv_event_t *event)
{
    lv_draw_buf_t *pixels = lv_event_get_user_data(event);
    /* 图像解码器可能保留此地址，先撤销缓存索引，再释放表格拥有的快照。 */
    lv_image_cache_drop(pixels);
    lv_draw_buf_destroy(pixels);
}

static void create_screen(lv_display_t *display)
{
    /* 压力测试的动画和重绘都使用高速节拍，普通控件沿用工程的 16 ms 默认值。 */
    lv_timer_set_period(lv_display_get_refr_timer(display), BENCHMARK_REFR_PERIOD_MS);
    lv_timer_set_period(lv_anim_get_timer(), BENCHMARK_REFR_PERIOD_MS);
    lv_demo_benchmark_set_end_cb(benchmark_finished);
    lv_demo_benchmark();
}
#else
static void create_screen(lv_display_t *display)
{
    enable_frame_pacing(display);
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
#endif
