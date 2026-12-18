/**
 * @file uvc_output.c
 * @author Wireless-Tag
 * @brief 将媒体管线的 MJPEG 帧交给高速 USB 设备驱动。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "uvc_output.h"

#include <limits.h>
#include <stddef.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_private/usb_phy.h"
#include "freertos/task.h"
#include "usb_device_uvc.h"

/* ==================== [Defines] =========================================== */

#define FRAME_AVAILABLE (1U << 0)
#define FRAME_RETURNED (1U << 1)

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

esp_err_t __real_usb_new_phy(const usb_phy_config_t *config, usb_phy_handle_t *handle);
esp_err_t __wrap_usb_new_phy(const usb_phy_config_t *config, usb_phy_handle_t *handle);

static bool valid_mode(unsigned width, unsigned height, unsigned fps);
static bool ranges_overlap(const void *first, size_t first_size, const void *second, size_t second_size);
static esp_err_t consume_frame(void *context, const wt_pipeline_data_t *input);
static esp_err_t start_sink_stream(uvc_format_t format, int width, int height, int fps, void *context);
static void stop_sink_stream(void *context);
static uvc_fb_t *get_sink_frame(void *context);
static void return_sink_frame(uvc_fb_t *frame, void *context);
static void set_streaming(uvc_output_sink_t *sink, bool streaming);
static TickType_t timeout_ticks(uint32_t timeout_ms);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_uvc";
static uvc_fb_t s_frame;
static bool s_usb_started;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t __wrap_usb_new_phy(const usb_phy_config_t *config, usb_phy_handle_t *handle)
{
    /* usb_device_uvc 1.3.1 在高速模式请求旧的内部 PHY，这里改用 UTMI PHY。 */
    if (config != NULL && config->controller == USB_PHY_CTRL_OTG && config->otg_mode == USB_OTG_MODE_DEVICE &&
            config->otg_speed == USB_PHY_SPEED_HIGH && config->target == USB_PHY_TARGET_INT) {
        usb_phy_config_t high_speed = *config;
        high_speed.target = USB_PHY_TARGET_UTMI;
        return __real_usb_new_phy(&high_speed, handle);
    }
    return __real_usb_new_phy(config, handle);
}

esp_err_t uvc_output_sink_init(uvc_output_sink_t *sink, const uvc_output_sink_config_t *config)
{
    if (sink == NULL || config == NULL || !valid_mode(config->width, config->height, config->fps) ||
            config->transfer_buffer == NULL || config->transfer_capacity == 0 || config->frame_timeout_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->lock != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    sink->lock = xSemaphoreCreateMutexStatic(&sink->lock_storage);
    if (sink->lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    sink->events = xEventGroupCreateStatic(&sink->events_storage);
    if (sink->events == NULL) {
        vSemaphoreDelete(sink->lock);
        *sink = (uvc_output_sink_t){0};
        return ESP_ERR_NO_MEM;
    }
    sink->config = *config;
    return ESP_OK;
}

wt_pipeline_sink_t uvc_output_sink_node(uvc_output_sink_t *sink)
{
    return (wt_pipeline_sink_t){
        .node = { .context = sink },
        .consume = consume_frame,
    };
}

esp_err_t uvc_output_sink_start(uvc_output_sink_t *sink)
{
    if (sink == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->lock == NULL || s_usb_started) {
        return ESP_ERR_INVALID_STATE;
    }

    /* USB 回调会长期访问节点和传输缓冲区，以静态对象作为回调上下文。 */
    uvc_device_config_t driver_config = {
        .uvc_buffer = sink->config.transfer_buffer,
        .uvc_buffer_size = sink->config.transfer_capacity,
        .start_cb = start_sink_stream,
        .stop_cb = stop_sink_stream,
        .fb_get_cb = get_sink_frame,
        .fb_return_cb = return_sink_frame,
        .cb_ctx = sink,
    };
    ESP_RETURN_ON_ERROR(uvc_device_config(0, &driver_config), TAG, "configure UVC device");
    ESP_RETURN_ON_ERROR(uvc_device_init(), TAG, "initialize UVC device");
    s_usb_started = true;
    sink->started = true;
    return ESP_OK;
}

esp_err_t uvc_output_sink_deinit(uvc_output_sink_t *sink)
{
    if (sink == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->started || sink->frame.data != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (sink->lock != NULL) {
        vEventGroupDelete(sink->events);
        vSemaphoreDelete(sink->lock);
        *sink = (uvc_output_sink_t){0};
    }
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static bool valid_mode(unsigned width, unsigned height, unsigned fps)
{
    return width > 0 && width <= INT_MAX && height > 0 && height <= INT_MAX &&
           fps > 0 && fps <= INT_MAX;
}

static bool ranges_overlap(const void *first, size_t first_size, const void *second, size_t second_size)
{
    const uintptr_t a = (uintptr_t)first;
    const uintptr_t b = (uintptr_t)second;
    return a <= b ? b - a < first_size : a - b < second_size;
}

static esp_err_t consume_frame(void *context, const wt_pipeline_data_t *input)
{
    uvc_output_sink_t *sink = context;
    if (sink == NULL || input == NULL || input->data == NULL || input->size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (input->size > sink->config.transfer_capacity) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (ranges_overlap(input->data, input->size, sink->config.transfer_buffer, sink->config.transfer_capacity)) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(sink->lock, portMAX_DELAY);
    if (sink->frame.data != NULL) {
        xSemaphoreGive(sink->lock);
        return ESP_ERR_INVALID_STATE;
    }
    if (!sink->first_frame_seen) {
        sink->first_frame_seen = true;
        ESP_LOGI(TAG, "First JPEG frame: %ux%u, %zu bytes",
                 sink->config.width, sink->config.height, input->size);
    }
    if (!sink->streaming) {
        xSemaphoreGive(sink->lock);
        return ESP_OK;
    }

    TimeOut_t deadline;
    TickType_t remaining = timeout_ticks(sink->config.frame_timeout_ms);
    vTaskSetTimeOutState(&deadline);
    sink->frame = *input;
    xEventGroupSetBits(sink->events, FRAME_AVAILABLE);
    while (sink->frame.data != NULL) {
        if (!sink->borrowed && xTaskCheckForTimeOut(&deadline, &remaining) != pdFALSE) {
            sink->frame = (wt_pipeline_data_t){0};
            break;
        }
        /* 驱动借走帧后必须等其复制并归还，避免编码器提前覆盖原缓冲区。 */
        TickType_t wait = sink->borrowed ? portMAX_DELAY : remaining;
        /* 等待时释放互斥锁，让 USB 回调能够取得锁并归还帧。 */
        xSemaphoreGive(sink->lock);
        xEventGroupWaitBits(sink->events, FRAME_RETURNED, pdTRUE, pdTRUE, wait);
        xSemaphoreTake(sink->lock, portMAX_DELAY);
    }
    xSemaphoreGive(sink->lock);
    return ESP_OK;
}

static esp_err_t start_sink_stream(uvc_format_t format, int width, int height, int fps, void *context)
{
    uvc_output_sink_t *sink = context;
    if (format != UVC_FORMAT_JPEG || width != (int)sink->config.width ||
            height != (int)sink->config.height || fps != (int)sink->config.fps) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    set_streaming(sink, true);
    return ESP_OK;
}

static void stop_sink_stream(void *context)
{
    set_streaming(context, false);
}

static uvc_fb_t *get_sink_frame(void *context)
{
    uvc_output_sink_t *sink = context;
    TimeOut_t deadline;
    TickType_t remaining = timeout_ticks(sink->config.frame_timeout_ms);
    vTaskSetTimeOutState(&deadline);

    xSemaphoreTake(sink->lock, portMAX_DELAY);
    /* 因重新配置而唤醒时，旧视频流的回调不能取走新视频流中的帧。 */
    const uint32_t generation = sink->stream_generation;
    uvc_fb_t *frame = NULL;
    while (sink->streaming && generation == sink->stream_generation) {
        if (sink->frame.data != NULL && !sink->borrowed) {
            sink->borrowed = true;
            s_frame = (uvc_fb_t){
                /* 驱动接口要求可写指针，实际仅从借用缓冲区读取 JPEG。 */
                .buf = (uint8_t *)sink->frame.data,
                .len = sink->frame.size,
                .width = sink->config.width,
                .height = sink->config.height,
                .format = UVC_FORMAT_JPEG,
            };
            frame = &s_frame;
            break;
        }
        if (xTaskCheckForTimeOut(&deadline, &remaining) != pdFALSE) {
            break;
        }
        xSemaphoreGive(sink->lock);
        xEventGroupWaitBits(sink->events, FRAME_AVAILABLE, pdTRUE, pdTRUE, remaining);
        xSemaphoreTake(sink->lock, portMAX_DELAY);
    }
    xSemaphoreGive(sink->lock);
    return frame;
}

static void return_sink_frame(uvc_fb_t *frame, void *context)
{
    uvc_output_sink_t *sink = context;
    xSemaphoreTake(sink->lock, portMAX_DELAY);
    if (frame == &s_frame && sink->borrowed) {
        /* JPEG 已复制到 USB 的传输缓冲区，通知生产端可以复用原缓冲区。 */
        sink->borrowed = false;
        sink->frame = (wt_pipeline_data_t){0};
        xEventGroupSetBits(sink->events, FRAME_RETURNED);
    }
    xSemaphoreGive(sink->lock);
}

static void set_streaming(uvc_output_sink_t *sink, bool streaming)
{
    xSemaphoreTake(sink->lock, portMAX_DELAY);
    sink->streaming = streaming;
    ++sink->stream_generation;
    EventBits_t events = FRAME_AVAILABLE;
    if (sink->frame.data != NULL && !sink->borrowed) {
        sink->frame = (wt_pipeline_data_t){0};
        events |= FRAME_RETURNED;
    }
    xEventGroupSetBits(sink->events, events);
    xSemaphoreGive(sink->lock);
}

static TickType_t timeout_ticks(uint32_t timeout_ms)
{
    const uint64_t ticks = ((uint64_t)timeout_ms * configTICK_RATE_HZ + 999U) / 1000U;
    return ticks < portMAX_DELAY ? (TickType_t)ticks : portMAX_DELAY - 1;
}
