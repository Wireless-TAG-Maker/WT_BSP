/**
 * @file dsi_benchmark.c
 * @author Wireless-Tag
 * @brief Benchmark full-screen RGB refresh and leave stationary color bars on the DSI display.
 * @version 0.1
 * @date 2026-11-25
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_WT_BSP_ENABLE_DSI)
#error "This example requires CONFIG_WT_BSP_ENABLE_DSI. See README.md for supported boards and settings."
#endif

#include <inttypes.h>
#include <stdatomic.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wt_bsp.h"
#include "wt_bsp_dsi.h"

/* ==================== [Defines] =========================================== */

#define RGB888_BYTES_PER_PIXEL 3
#define RGB_FRAME_COUNT 3
#define BACKLIGHT_PERCENT 50
#define FRAME_EVENT_TIMEOUT_MS 250
#define DSI_PIXEL_CLOCK_MHZ (160.0f / 3.0f)
#define DSI_BENCHMARK_DURATION_US INT64_C(5000000)

/* ==================== [Typedefs] ========================================== */

typedef struct {
    TaskHandle_t task;
    atomic_uint dma_frames;
    atomic_uint scan_frames;
} frame_events_t;

/* ==================== [Static Prototypes] ================================= */

static bool on_frame_complete(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context);
static bool on_vsync(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context);
static bool wait_for_dma_frame(unsigned target);
static void fill_frame(uint8_t *frame, size_t frame_bytes, const uint8_t color[RGB888_BYTES_PER_PIXEL]);
static void render_color_bars(uint8_t *frame, const wt_bsp_dsi_info_t *info);
static esp_err_t measure_refresh(wt_bsp_dsi_t dsi, const wt_bsp_dsi_info_t *info, void *const buffers[RGB_FRAME_COUNT]);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "dsi";
static DRAM_ATTR frame_events_t s_events;

#if CONFIG_ESP_REV_MIN_FULL >= 300
static const char *const s_scan_event_name = "VSYNC";
#else
static const char *const s_scan_event_name = "DMA estimate";
#endif

/* RGB888 pixels use B, G, R byte order in the ESP-IDF frame buffer. */
static const uint8_t s_colors[][RGB888_BYTES_PER_PIXEL] = {
    {0, 0, 255},
    {0, 255, 255},
    {0, 255, 0},
    {255, 255, 0},
    {255, 0, 0},
    {255, 0, 255},
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    ESP_LOGI(TAG, "BSP ready on %s", wt_bsp_board_get_name(wt_bsp_get_board()));

    wt_bsp_dsi_t dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    ESP_ERROR_CHECK(dsi != NULL ? ESP_OK : ESP_ERR_NOT_FOUND);
    const wt_bsp_dsi_open_options_t options = {
        .num_frame_buffers = RGB_FRAME_COUNT,
        .pixel_clock_mhz = DSI_PIXEL_CLOCK_MHZ,
        .pixel_clock_source = MIPI_DSI_DPI_CLK_SRC_PLL_F160M,
    };
    ESP_ERROR_CHECK(wt_bsp_dsi_open_with_options(dsi, &options));

    wt_bsp_dsi_info_t info;
    ESP_ERROR_CHECK(wt_bsp_dsi_get_info(dsi, &info));
    const bool supported = info.pixel_format == LCD_COLOR_FMT_RGB888 &&
                           info.bytes_per_pixel == RGB888_BYTES_PER_PIXEL && info.width > 0 && info.height > 0;
    ESP_ERROR_CHECK(supported ? ESP_OK : ESP_ERR_NOT_SUPPORTED);

    esp_lcd_panel_handle_t panel = wt_bsp_dsi_get_panel(dsi);
    void *buffers[RGB_FRAME_COUNT];
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_get_frame_buffer(panel, RGB_FRAME_COUNT, &buffers[0], &buffers[1], &buffers[2]));

    s_events.task = xTaskGetCurrentTaskHandle();
    const esp_lcd_dpi_panel_event_callbacks_t callbacks = {
        .on_frame_buf_complete = on_frame_complete,
        .on_vsync = on_vsync,
    };
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(panel, &callbacks, &s_events));
    esp_err_t result = measure_refresh(dsi, &info, buffers);
    const esp_lcd_dpi_panel_event_callbacks_t no_callbacks = {0};
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(panel, &no_callbacks, NULL));
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "Refresh measurement failed (%s)", esp_err_to_name(result));
    }
}

/* ==================== [Static Functions] ================================== */

static bool IRAM_ATTR on_frame_complete(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context)
{
    (void)panel;
    (void)event;
    frame_events_t *events = context;
    if (events == NULL) {
        return false;
    }
    atomic_fetch_add_explicit(&events->dma_frames, 1, memory_order_relaxed);
    BaseType_t task_woken = pdFALSE;
    vTaskNotifyGiveFromISR(events->task, &task_woken);
    return task_woken == pdTRUE;
}

static bool IRAM_ATTR on_vsync(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context)
{
    (void)panel;
    (void)event;
    frame_events_t *events = context;
    if (events != NULL) {
        atomic_fetch_add_explicit(&events->scan_frames, 1, memory_order_relaxed);
    }
    return false;
}

static bool wait_for_dma_frame(unsigned target)
{
    while (atomic_load_explicit(&s_events.dma_frames, memory_order_relaxed) < target) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FRAME_EVENT_TIMEOUT_MS)) == 0) {
            return false;
        }
    }
    return true;
}

static void fill_frame(uint8_t *frame, size_t frame_bytes, const uint8_t color[RGB888_BYTES_PER_PIXEL])
{
    for (size_t offset = 0; offset < frame_bytes; offset += RGB888_BYTES_PER_PIXEL) {
        memcpy(frame + offset, color, RGB888_BYTES_PER_PIXEL);
    }
}

static void render_color_bars(uint8_t *frame, const wt_bsp_dsi_info_t *info)
{
    const size_t color_count = sizeof(s_colors) / sizeof(s_colors[0]);
    const size_t line_bytes = (size_t)info->width * RGB888_BYTES_PER_PIXEL;
    for (size_t x = 0; x < info->width; ++x) {
        memcpy(frame + x * RGB888_BYTES_PER_PIXEL, s_colors[x * color_count / info->width], RGB888_BYTES_PER_PIXEL);
    }
    for (size_t y = 1; y < info->height; ++y) {
        memcpy(frame + y * line_bytes, frame, line_bytes);
    }
}

static esp_err_t measure_refresh(wt_bsp_dsi_t dsi, const wt_bsp_dsi_info_t *info, void *const buffers[RGB_FRAME_COUNT])
{
    const size_t frame_bytes = (size_t)info->width * info->height * RGB888_BYTES_PER_PIXEL;
    const TickType_t event_timeout = pdMS_TO_TICKS(FRAME_EVENT_TIMEOUT_MS);

    // DPI starts by scanning buffer 0. Move to green before preparing red there.
    fill_frame(buffers[1], frame_bytes, s_colors[2]);
    fill_frame(buffers[2], frame_bytes, s_colors[4]);
    ESP_RETURN_ON_ERROR(wt_bsp_dsi_draw_bitmap(dsi, 0, 0, info->width, info->height, buffers[1], frame_bytes),
                        TAG, "Draw initial green frame");
    const unsigned ready_at = atomic_load_explicit(&s_events.dma_frames, memory_order_relaxed) + 2;
    if (!wait_for_dma_frame(ready_at)) {
        return ESP_ERR_TIMEOUT;
    }
    fill_frame(buffers[0], frame_bytes, s_colors[0]);
    ESP_RETURN_ON_ERROR(wt_bsp_dsi_set_brightness(dsi, BACKLIGHT_PERCENT), TAG, "Set display brightness");

    unsigned completion_frame[2];
    size_t pending = 0;
    size_t next_buffer = 0;
    unsigned swaps = 0;
    const unsigned scan_start = atomic_load_explicit(&s_events.scan_frames, memory_order_relaxed);
    const int64_t start_us = esp_timer_get_time();
    int64_t elapsed_us;
    while (true) {
        if (ulTaskNotifyTake(pdTRUE, event_timeout) == 0) {
            return ESP_ERR_TIMEOUT;
        }
        const unsigned dma_frames = atomic_load_explicit(&s_events.dma_frames, memory_order_relaxed);
        while (pending > 0 && dma_frames >= completion_frame[0]) {
            ++swaps;
            if (--pending > 0) {
                completion_frame[0] = completion_frame[1];
            }
        }

        elapsed_us = esp_timer_get_time() - start_us;
        if (elapsed_us >= DSI_BENCHMARK_DURATION_US) {
            break;
        }

        // The SDK selects the next framebuffer at DMA EOF, before calling our callback.
        // One EOF after submission guarantees selection, and two guarantee completion.
        // Wait for selection before replacing a request, including when IRQs coalesce.
        if (pending == 0 || dma_frames >= completion_frame[pending - 1] - 1) {
            ESP_RETURN_ON_ERROR(wt_bsp_dsi_draw_bitmap(dsi, 0, 0, info->width, info->height,
                                                      buffers[next_buffer], frame_bytes), TAG, "Submit RGB frame");
            completion_frame[pending++] = atomic_load_explicit(&s_events.dma_frames, memory_order_relaxed) + 2;
            next_buffer = (next_buffer + 1) % RGB_FRAME_COUNT;
        }
    }

    const unsigned scan_frames = atomic_load_explicit(&s_events.scan_frames, memory_order_relaxed) - scan_start;
    if (scan_frames == 0 || swaps == 0) {
        return ESP_ERR_TIMEOUT;
    }

    // Settle on the latest RGB frame before overwriting an inactive buffer with color bars.
    if (pending > 0 && !wait_for_dma_frame(completion_frame[pending - 1])) {
        return ESP_ERR_TIMEOUT;
    }
    render_color_bars(buffers[next_buffer], info);
    ESP_RETURN_ON_ERROR(wt_bsp_dsi_draw_bitmap(dsi, 0, 0, info->width, info->height,
                                              buffers[next_buffer], frame_bytes), TAG, "Draw color bars");
    const unsigned bars_ready_at = atomic_load_explicit(&s_events.dma_frames, memory_order_relaxed) + 2;
    if (!wait_for_dma_frame(bars_ready_at)) {
        return ESP_ERR_TIMEOUT;
    }

    const double elapsed_s = elapsed_us / 1000000.0;
    ESP_LOGI(TAG, "%u x %u RGB888 in %.3f s, scan %.2f FPS (%u frames, %s), completed swaps %.2f FPS (%u frames)",
             (unsigned)info->width, (unsigned)info->height, elapsed_s, scan_frames / elapsed_s, scan_frames,
             s_scan_event_name, swaps / elapsed_s, swaps);
    return ESP_OK;
}
