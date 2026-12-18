/**
 * @file wt_bsp_csi.c
 * @author Wireless-Tag
 * @brief Capture MIPI CSI frames using ESP Video and caller-owned buffers.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_ESP_VIDEO_ENABLE_MIPI_CSI_VIDEO_DEVICE)
#error "wt_bsp_csi requires CONFIG_ESP_VIDEO_ENABLE_MIPI_CSI_VIDEO_DEVICE."
#else

#include "wt_bsp_csi_port.h"
#include "wt_bsp_csi_power_port.h"

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <unistd.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "esp_video_ioctl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "linux/videodev2.h"

/* ==================== [Defines] =========================================== */

#define WT_BSP_CSI_MAX_SCCB_FREQ_HZ 400000U
#define WT_BSP_CSI_MIN_BUFFER_COUNT 2U

/* ESP Video attaches the CSI processor to this video device when ISP support is enabled. */
#if defined(CONFIG_ESP_VIDEO_ENABLE_ISP_VIDEO_DEVICE)
#define WT_BSP_CSI_VIDEO_FLAGS (ESP_VIDEO_INIT_FLAGS_MIPI_CSI | ESP_VIDEO_INIT_FLAGS_ISP)
#else
#define WT_BSP_CSI_VIDEO_FLAGS ESP_VIDEO_INIT_FLAGS_MIPI_CSI
#endif

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t video_error(int error);
static esp_err_t video_ioctl(wt_bsp_csi_t csi, int request, void *argument);
static esp_err_t request_buffers(wt_bsp_csi_t csi, uint32_t count);
static esp_err_t query_buffer_size(wt_bsp_csi_t csi, size_t *size);
static esp_err_t validate_buffers(const wt_bsp_csi_buffer_t *buffers, size_t count, size_t size);
static esp_err_t queue_frame(wt_bsp_csi_t csi, uint32_t index);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wt_bsp_csi";

/* The SDK exposes one CSI video node and uses process-wide initialization state. */
static _Atomic(wt_bsp_csi_t) s_owner;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_csi_power_init(wt_bsp_csi_power_t power, const wt_bsp_csi_power_config_t *config)
{
    if (power == NULL || config == NULL || !GPIO_IS_VALID_OUTPUT_GPIO(config->enable_gpio)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (power->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    const uint64_t delay_ticks = ((uint64_t)config->startup_delay_ms * configTICK_RATE_HZ + 999U) / 1000U;
    if (delay_ticks + 1U >= portMAX_DELAY) {
        return ESP_ERR_INVALID_ARG;
    }

    const gpio_num_t enable_gpio = (gpio_num_t)config->enable_gpio;
    /* Preload the latch so turning on the output cannot briefly disable the module. */
    esp_err_t ret = gpio_set_level(enable_gpio, config->enable_active_high);
    if (ret != ESP_OK) {
        return ret;
    }
    const gpio_config_t output = {
        .pin_bit_mask = 1ULL << enable_gpio,
        .mode = GPIO_MODE_OUTPUT,
    };
    ret = gpio_config(&output);
    if (ret != ESP_OK) {
        (void)gpio_reset_pin(enable_gpio);
        return ret;
    }
    if (delay_ticks != 0) {
        /* A partial first tick must not shorten the configured power-up delay. */
        vTaskDelay((TickType_t)(delay_ticks + 1U));
    }

    *power = (wt_bsp_csi_power_obj_t){ .config = *config, .initialized = true };
    return ESP_OK;
}

esp_err_t wt_bsp_csi_power_get_config(wt_bsp_csi_power_t power, wt_bsp_csi_power_config_t *out_config)
{
    if (power == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!power->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = power->config;
    return ESP_OK;
}

esp_err_t wt_bsp_csi_power_deinit(wt_bsp_csi_power_t power)
{
    if (power == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!power->initialized) {
        return ESP_OK;
    }

    /* The BSP releases CSI and the shared I2C bus before this GPIO. */
    esp_err_t ret = gpio_reset_pin((gpio_num_t)power->config.enable_gpio);
    if (ret == ESP_OK) {
        *power = (wt_bsp_csi_power_obj_t){0};
    }
    return ret;
}

esp_err_t wt_bsp_csi_init(wt_bsp_csi_t csi, const wt_bsp_csi_config_t *config)
{
    if (csi == NULL || config == NULL || config->sccb_freq_hz == 0 ||
            config->sccb_freq_hz > WT_BSP_CSI_MAX_SCCB_FREQ_HZ ||
            (config->reset_gpio != -1 && !GPIO_IS_VALID_OUTPUT_GPIO(config->reset_gpio)) ||
            (config->pwdn_gpio != -1 && !GPIO_IS_VALID_OUTPUT_GPIO(config->pwdn_gpio)) ||
            (config->reset_gpio >= 0 && config->reset_gpio == config->pwdn_gpio)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (csi->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    *csi = (wt_bsp_csi_obj_t){
        .config = *config,
        .fd = -1,
        .initialized = true,
    };
    return ESP_OK;
}

esp_err_t wt_bsp_csi_get_config(wt_bsp_csi_t csi, wt_bsp_csi_config_t *out_config)
{
    if (csi == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!csi->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = csi->config;
    return ESP_OK;
}

esp_err_t wt_bsp_csi_open(wt_bsp_csi_t csi, i2c_master_bus_handle_t bus)
{
    if (csi == NULL || bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!csi->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    wt_bsp_csi_t owner = NULL;
    if (!atomic_compare_exchange_strong(&s_owner, &owner, csi)) {
        return ESP_ERR_INVALID_STATE;
    }

    const esp_video_init_csi_config_t camera = {
        .sccb_config = {
            .init_sccb = false,
            .i2c_handle = bus,
            .freq = csi->config.sccb_freq_hz,
        },
        .reset_pin = (gpio_num_t)csi->config.reset_gpio,
        .pwdn_pin = (gpio_num_t)csi->config.pwdn_gpio,
    };
    const esp_video_init_config_t video = { .csi = &camera };
    esp_err_t ret = esp_video_init_with_flags(&video, WT_BSP_CSI_VIDEO_FLAGS);
    if (ret == ESP_OK) {
        /* ESP Video may initialize successfully even when no sensor was found. */
        csi->fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
        if (csi->fd >= 0) {
            return ESP_OK;
        }
        ret = video_error(errno);
    }

    esp_err_t cleanup = wt_bsp_csi_close(csi);
    if (cleanup != ESP_OK) {
        ESP_LOGE(TAG, "CSI open rollback failed: %s", esp_err_to_name(cleanup));
    }
    return ret;
}

esp_err_t wt_bsp_csi_get_format(wt_bsp_csi_t csi, wt_bsp_csi_format_t *format)
{
    if (csi == NULL || format == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!csi->initialized || csi->fd < 0) {
        return ESP_ERR_INVALID_STATE;
    }

    struct v4l2_format native = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
    esp_err_t ret = video_ioctl(csi, VIDIOC_G_FMT, &native);
    if (ret == ESP_OK) {
        *format = (wt_bsp_csi_format_t){
            .width = native.fmt.pix.width,
            .height = native.fmt.pix.height,
            .pixel_format = native.fmt.pix.pixelformat,
            .bytes_per_line = native.fmt.pix.bytesperline,
        };
    }
    return ret;
}

esp_err_t wt_bsp_csi_set_pixel_format(wt_bsp_csi_t csi, uint32_t pixel_format)
{
    if (csi == NULL || pixel_format == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!csi->initialized || csi->fd < 0 || csi->buffers_requested) {
        return ESP_ERR_INVALID_STATE;
    }

    wt_bsp_csi_format_t current;
    esp_err_t ret = wt_bsp_csi_get_format(csi, &current);
    if (ret != ESP_OK || current.pixel_format == pixel_format) {
        return ret;
    }

    struct v4l2_format native = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .fmt.pix = {
            .width = current.width,
            .height = current.height,
            .pixelformat = pixel_format,
        },
    };
    ret = video_ioctl(csi, VIDIOC_S_FMT, &native);
    if (ret != ESP_OK) {
        return ret;
    }

    wt_bsp_csi_format_t actual;
    ret = wt_bsp_csi_get_format(csi, &actual);
    if (ret == ESP_OK && (actual.pixel_format != pixel_format || actual.width != current.width ||
                         actual.height != current.height)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return ret;
}

esp_err_t wt_bsp_csi_get_buffer_size(wt_bsp_csi_t csi, size_t *size)
{
    if (csi == NULL || size == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!csi->initialized || csi->fd < 0 || csi->buffers_requested) {
        return ESP_ERR_INVALID_STATE;
    }

    /* USERPTR reserves only queue metadata. QUERYBUF gives the aligned size even when G_FMT omits it. */
    size_t capacity = 0;
    esp_err_t ret = request_buffers(csi, WT_BSP_CSI_MIN_BUFFER_COUNT);
    if (ret == ESP_OK) {
        ret = query_buffer_size(csi, &capacity);
    }
    esp_err_t cleanup = wt_bsp_csi_stop(csi);
    if (cleanup != ESP_OK) {
        return cleanup;
    }
    if (ret == ESP_OK) {
        *size = capacity;
    }
    return ret;
}

esp_err_t wt_bsp_csi_start(wt_bsp_csi_t csi, const wt_bsp_csi_buffer_t *buffers, size_t buffer_count)
{
    if (csi == NULL || buffers == NULL || buffer_count < WT_BSP_CSI_MIN_BUFFER_COUNT ||
            buffer_count > UINT8_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!csi->initialized || csi->fd < 0 || csi->buffers_requested) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = request_buffers(csi, (uint32_t)buffer_count);
    if (ret == ESP_OK) {
        ret = query_buffer_size(csi, &csi->frame_capacity);
    }
    if (ret == ESP_OK) {
        ret = validate_buffers(buffers, buffer_count, csi->frame_capacity);
    }
    if (ret == ESP_OK) {
        csi->buffers = buffers;
        csi->buffer_count = buffer_count;
        for (uint32_t i = 0; i < buffer_count && ret == ESP_OK; ++i) {
            ret = queue_frame(csi, i);
        }
    }
    if (ret == ESP_OK) {
        enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        ret = video_ioctl(csi, VIDIOC_STREAMON, &type);
    }
    if (ret == ESP_OK) {
        csi->streaming = true;
    } else {
        esp_err_t cleanup = wt_bsp_csi_stop(csi);
        if (cleanup != ESP_OK) {
            ESP_LOGE(TAG, "CSI start rollback failed: %s", esp_err_to_name(cleanup));
        }
    }
    return ret;
}

esp_err_t wt_bsp_csi_acquire_frame(wt_bsp_csi_t csi, wt_bsp_csi_frame_t *frame, uint32_t timeout_ms)
{
    if (csi == NULL || frame == NULL || timeout_ms > INT32_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!csi->streaming || csi->frame_acquired) {
        return ESP_ERR_INVALID_STATE;
    }

    struct timeval timeout = {
        .tv_sec = timeout_ms / 1000U,
        .tv_usec = (timeout_ms % 1000U) * 1000U,
    };
    esp_err_t ret = video_ioctl(csi, VIDIOC_S_DQBUF_TIMEOUT, &timeout);
    if (ret != ESP_OK) {
        return ret;
    }

    struct v4l2_buffer buffer = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_USERPTR,
    };
    ret = video_ioctl(csi, VIDIOC_DQBUF, &buffer);
    if (ret != ESP_OK) {
        return ret;
    }

    /* USERPTR dequeue reports an index and length. The data pointer stays in the caller's descriptors. */
    if (buffer.index >= csi->buffer_count) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    if ((buffer.flags & V4L2_BUF_FLAG_ERROR) || buffer.bytesused == 0 || buffer.bytesused > csi->frame_capacity) {
        ret = queue_frame(csi, buffer.index);
        return ret == ESP_OK ? ESP_ERR_INVALID_RESPONSE : ret;
    }

    csi->acquired_index = buffer.index;
    csi->frame_acquired = true;
    *frame = (wt_bsp_csi_frame_t){
        .data = csi->buffers[buffer.index].data,
        .size = buffer.bytesused,
    };
    return ESP_OK;
}

esp_err_t wt_bsp_csi_release_frame(wt_bsp_csi_t csi)
{
    if (csi == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!csi->frame_acquired) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = queue_frame(csi, csi->acquired_index);
    if (ret == ESP_OK) {
        csi->frame_acquired = false;
    }
    return ret;
}

esp_err_t wt_bsp_csi_stop(wt_bsp_csi_t csi)
{
    if (csi == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (csi->frame_acquired) {
        return ESP_ERR_INVALID_STATE;
    }

    /* The driver must stop DMA before releasing its references to caller-owned storage. */
    if (csi->streaming) {
        enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        esp_err_t ret = video_ioctl(csi, VIDIOC_STREAMOFF, &type);
        if (ret != ESP_OK) {
            return ret;
        }
        csi->streaming = false;
    }
    if (csi->buffers_requested) {
        esp_err_t ret = request_buffers(csi, 0);
        if (ret != ESP_OK) {
            return ret;
        }
    }
    csi->buffers = NULL;
    csi->buffer_count = 0;
    csi->frame_capacity = 0;
    return ESP_OK;
}

esp_err_t wt_bsp_csi_close(wt_bsp_csi_t csi)
{
    if (csi == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (atomic_load(&s_owner) != csi) {
        return ESP_OK;
    }
    if (csi->close_error != ESP_OK) {
        return csi->close_error;
    }

    esp_err_t ret = wt_bsp_csi_stop(csi);
    if (ret != ESP_OK) {
        return ret;
    }
    if (csi->fd >= 0) {
        const int fd = csi->fd;
        csi->fd = -1;
        if (close(fd) != 0) {
            /* IDF VFS consumes the descriptor even on failure. Keep ownership of the SDK device. */
            csi->close_error = video_error(errno);
            return csi->close_error;
        }
    }

    ret = esp_video_deinit_with_flags(WT_BSP_CSI_VIDEO_FLAGS);
    if (ret == ESP_OK) {
        atomic_store(&s_owner, NULL);
    }
    return ret;
}

esp_err_t wt_bsp_csi_deinit(wt_bsp_csi_t csi)
{
    esp_err_t ret = wt_bsp_csi_close(csi);
    if (ret == ESP_OK) {
        *csi = (wt_bsp_csi_obj_t){ .fd = -1 };
    }
    return ret;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t video_error(int error)
{
    switch (error) {
    case ENOENT:
    case ENODEV:
        return ESP_ERR_NOT_FOUND;
    case ENOMEM:
        return ESP_ERR_NO_MEM;
    case EINVAL:
        return ESP_ERR_INVALID_ARG;
    case EBUSY:
        return ESP_ERR_INVALID_STATE;
    case ESRCH:
    case ENOTSUP:
        return ESP_ERR_NOT_SUPPORTED;
    case ETIMEDOUT:
    case EAGAIN:
        return ESP_ERR_TIMEOUT;
    default:
        return ESP_FAIL;
    }
}

static esp_err_t video_ioctl(wt_bsp_csi_t csi, int request, void *argument)
{
    return ioctl(csi->fd, request, argument) == 0 ? ESP_OK : video_error(errno);
}

static esp_err_t request_buffers(wt_bsp_csi_t csi, uint32_t count)
{
    struct v4l2_requestbuffers request = {
        .count = count,
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_USERPTR,
    };
    esp_err_t ret = video_ioctl(csi, VIDIOC_REQBUFS, &request);
    if (ret == ESP_OK) {
        csi->buffers_requested = request.count != 0;
        if (request.count != count) {
            return ESP_ERR_INVALID_RESPONSE;
        }
    }
    return ret;
}

static esp_err_t query_buffer_size(wt_bsp_csi_t csi, size_t *size)
{
    struct v4l2_buffer buffer = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_USERPTR,
        .index = 0,
    };
    esp_err_t ret = video_ioctl(csi, VIDIOC_QUERYBUF, &buffer);
    if (ret == ESP_OK) {
        if (buffer.length == 0) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        *size = buffer.length;
    }
    return ret;
}

static esp_err_t validate_buffers(const wt_bsp_csi_buffer_t *buffers, size_t count, size_t size)
{
    for (size_t i = 0; i < count; ++i) {
        const uintptr_t begin = (uintptr_t)buffers[i].data;
        if (buffers[i].size < size) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (begin == 0 || size > UINTPTR_MAX - begin) {
            return ESP_ERR_INVALID_ARG;
        }

        const uintptr_t end = begin + size;
        const void *last = (const void *)(end - 1);
        const bool internal = esp_ptr_dma_capable(buffers[i].data) && esp_ptr_dma_capable(last);
        const bool external = esp_ptr_dma_ext_capable(buffers[i].data) && esp_ptr_dma_ext_capable(last);
        if (!internal && !external) {
            return ESP_ERR_INVALID_ARG;
        }
        for (size_t j = 0; j < i; ++j) {
            const uintptr_t other_begin = (uintptr_t)buffers[j].data;
            if (begin < other_begin + size && other_begin < end) {
                return ESP_ERR_INVALID_ARG;
            }
        }
    }
    return ESP_OK;
}

static esp_err_t queue_frame(wt_bsp_csi_t csi, uint32_t index)
{
    struct v4l2_buffer buffer = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_USERPTR,
        .index = index,
        /* DMA cache maintenance needs the driver's aligned length, even for larger buffers. */
        .length = (uint32_t)csi->frame_capacity,
        .m.userptr = (unsigned long)(uintptr_t)csi->buffers[index].data,
    };
    return video_ioctl(csi, VIDIOC_QBUF, &buffer);
}

#endif
