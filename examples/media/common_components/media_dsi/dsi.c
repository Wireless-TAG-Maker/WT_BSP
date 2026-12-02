/**
 * @file dsi.c
 * @author Wireless-Tag
 * @brief 让上游写入空闲的第三块缓冲，在 DSI DMA 帧边界交接 RGB888 图像。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "dsi.h"

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_lcd_mipi_dsi.h"
#include "freertos/idf_additions.h"

/* ==================== [Defines] =========================================== */

#define RGB888_BYTES_PER_PIXEL 3U
#define FRAME_HANDOVER_EOFS 2U
#define FRAME_EVENT_TIMEOUT_MS 250U

_Static_assert(__atomic_always_lock_free(sizeof(int), 0), "DMA callback needs lock-free core ID access");

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static bool on_frame_complete(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *context);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_dsi";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_dsi_open(media_dsi_t *node, wt_bsp_dsi_t dsi, const wt_bsp_dsi_open_options_t *options)
{
    if (node == NULL || dsi == NULL || options == NULL || options->num_frame_buffers != MEDIA_DSI_FRAME_BUFFERS) {
        return ESP_ERR_INVALID_ARG;
    }
    if (node->dsi != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    wt_bsp_dsi_info_t screen;
    ESP_RETURN_ON_ERROR(wt_bsp_dsi_get_info(dsi, &screen), TAG, "Read display format");
    ESP_RETURN_ON_FALSE(screen.pixel_format == LCD_COLOR_FMT_RGB888 && screen.bytes_per_pixel == RGB888_BYTES_PER_PIXEL,
                        ESP_ERR_NOT_SUPPORTED, TAG, "Expected an RGB888 display");
    size_t pixel_count = (size_t)screen.width * screen.height;
    ESP_RETURN_ON_FALSE(pixel_count > 0 && pixel_count <= SIZE_MAX / RGB888_BYTES_PER_PIXEL,
                        ESP_ERR_NOT_SUPPORTED, TAG, "Invalid display dimensions");

    esp_err_t ret;
    /* 面板驱动拥有全部缓冲；后续初始化失败时本节点仍须关闭面板。 */
    ESP_RETURN_ON_ERROR(wt_bsp_dsi_open_with_options(dsi, options), TAG, "Open triple-buffered DSI");
    node->dsi = dsi;
    esp_lcd_panel_handle_t panel = wt_bsp_dsi_get_panel(dsi);
    ESP_GOTO_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(panel, MEDIA_DSI_FRAME_BUFFERS,
                                                         &node->framebuffers[0], &node->framebuffers[1],
                                                         &node->framebuffers[2]),
                      fail, TAG, "Borrow DSI frame buffers");

    node->events = xSemaphoreCreateCountingStatic(FRAME_HANDOVER_EOFS, 0, &node->event_storage);
    const esp_lcd_dpi_panel_event_callbacks_t callbacks = { .on_frame_buf_complete = on_frame_complete };
    ESP_GOTO_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(panel, &callbacks, node),
                      fail, TAG, "Register DSI frame callback");
    /* 首个 DMA 帧结束确认面板已开始扫描，并提供实际分配到的中断核。 */
    ESP_GOTO_ON_FALSE(xSemaphoreTake(node->events, pdMS_TO_TICKS(FRAME_EVENT_TIMEOUT_MS)) == pdTRUE,
                      ESP_ERR_TIMEOUT, fail, TAG, "Wait for first DSI scan");
    node->width = screen.width;
    node->height = screen.height;
    node->frame_bytes = pixel_count * RGB888_BYTES_PER_PIXEL;
    /* DPI 打开时正在扫描第 0 块，因此首幅写到第 1 块。 */
    node->back = 1;
    node->ready = true;
    return ESP_OK;

fail:
    if (media_dsi_close(node) != ESP_OK) {
        ESP_LOGE(TAG, "Display resources still require cleanup");
    }
    return ret;
}

esp_err_t media_dsi_acquire(void *context, void **pixels, size_t *size)
{
    media_dsi_t *node = context;
    if (node == NULL || pixels == NULL || size == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!node->ready) {
        return ESP_ERR_INVALID_STATE;
    }

    /* 扫描与待交接最多各占一页。前一次提交已确认更早的页面退出扫描，
     * 三页循环中 back 所指的一页可立即写入，与上一幅的交接并行。 */
    *pixels = node->framebuffers[node->back];
    *size = node->frame_bytes;
    node->borrowed = true;
    return ESP_OK;
}

esp_err_t media_dsi_consume(void *context, const wt_pipeline_data_t *input)
{
    media_dsi_t *node = context;
    if (node == NULL || input == NULL || input->data == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!node->ready || !node->borrowed) {
        return ESP_ERR_INVALID_STATE;
    }
    if (input->data != node->framebuffers[node->back]) {
        return ESP_ERR_INVALID_ARG;
    }
    if (input->size != node->frame_bytes) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* 等上一幅真正交给 DMA 后，才允许本次提交覆盖驱动保存的下一帧地址。
     * 超时保留剩余事件数和当前借用，下次调用可以接着等待。 */
    while (node->pending_eofs > 0) {
        if (xSemaphoreTake(node->events, pdMS_TO_TICKS(FRAME_EVENT_TIMEOUT_MS)) != pdTRUE) {
            return ESP_ERR_TIMEOUT;
        }
        --node->pending_eofs;
    }

    /* 对于面板自有缓冲，IDF 会将缓存中的像素回写到内存并设置下一次 DMA 扫描的地址。 */
    ESP_RETURN_ON_ERROR(wt_bsp_dsi_draw_bitmap(node->dsi, 0, 0, node->width, node->height,
                                              input->data, input->size), TAG, "Present frame buffer");

    /* IDF 在 EOF 中先选定下一块扫描缓冲，再通知节点。固定在中断核的任务与回调
     * 顺序执行；跨核时，已经选好旧缓冲的回调仍可能在本次提交后才发出信号。 */
    const int eof_core = __atomic_load_n(&node->eof_core_plus_one, __ATOMIC_RELAXED) - 1;
    const bool same_core = eof_core >= 0 && xTaskGetCoreID(NULL) == eof_core;
    /* 丢弃至多两个已累积事件，使下次提交只计算本次提交之后的新 EOF。 */
    for (unsigned i = 0; i < FRAME_HANDOVER_EOFS; ++i) {
        xSemaphoreTake(node->events, 0);
    }
    node->pending_eofs = same_core ? 1U : FRAME_HANDOVER_EOFS;
    node->back = (node->back + 1U) % MEDIA_DSI_FRAME_BUFFERS;
    node->borrowed = false;
    return ESP_OK;
}

esp_err_t media_dsi_close(media_dsi_t *node)
{
    if (node == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    node->ready = false;
    if (node->dsi != NULL) {
        /* 面板销毁时停止 DMA 并释放帧缓冲，回调使用的信号量须保留到面板成功关闭。 */
        ESP_RETURN_ON_ERROR(wt_bsp_dsi_close(node->dsi), TAG, "Close display");
    }
    if (node->events != NULL) {
        vSemaphoreDelete(node->events);
    }
    *node = (media_dsi_t){0};
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static bool IRAM_ATTR on_frame_complete(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event,
                                       void *context)
{
    (void)panel;
    (void)event;
    BaseType_t woken = pdFALSE;
    /* IDF 注册回调时面板已开始扫描，安装用户指针前也可能收到一次 EOF。 */
    media_dsi_t *node = context;
    if (node != NULL) {
        __atomic_store_n(&node->eof_core_plus_one, xPortGetCoreID() + 1, __ATOMIC_RELAXED);
        xSemaphoreGiveFromISR(node->events, &woken);
    }
    return woken == pdTRUE;
}
