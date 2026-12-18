/**
 * @file csi_benchmark.c
 * @author Wireless-Tag
 * @brief Measure SC2336 capture frame rates with different ISP output formats.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32P4) || !defined(CONFIG_WT_BSP_ENABLE_CSI) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_MIPI_CSI_VIDEO_DEVICE) || !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_VIDEO_DEVICE) || \
    !defined(CONFIG_CAMERA_SC2336_MIPI_RAW8_1280X720_30FPS) || !defined(CONFIG_CAMERA_SC2336_MIPI_RAW8_1920X1080_30FPS)
#error "The CSI benchmark requires a supported ESP32-P4 board, CSI, I2C, ISP, PSRAM and both SC2336 RAW8 modes. See README.md."
#endif

#include <fcntl.h>
#include <inttypes.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_video_device.h"
#include "esp_video_ioctl.h"
#include "linux/videodev2.h"
#include "wt_bsp.h"
#include "wt_bsp_csi.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define SENSOR_FPS 30U
#define MAX_FRAME_WIDTH 1920U
#define MAX_FRAME_HEIGHT 1080U
#define FRAME_BUFFER_CAPACITY (MAX_FRAME_WIDTH * MAX_FRAME_HEIGHT * 3U)
#define DMA_ALIGNMENT 128
#define FRAME_TIMEOUT_MS 1000
#define BENCHMARK_DURATION_US 5000000

/* ==================== [Typedefs] ========================================== */

typedef struct {
    uint16_t width;
    uint16_t height;
} capture_resolution_t;

typedef struct {
    const char *name;
    uint32_t fourcc;
    uint8_t bytes_per_pixel;
} capture_format_t;

/* ==================== [Static Prototypes] ================================= */

static esp_err_t run_benchmark(wt_bsp_csi_t csi);
static esp_err_t select_sensor_mode(const capture_resolution_t *resolution);
static esp_err_t measure_capture(wt_bsp_csi_t csi, const capture_resolution_t *resolution,
                                const capture_format_t *output);
static esp_err_t count_frames(wt_bsp_csi_t csi, size_t expected_size, double *fps);
static esp_err_t capture_frame(wt_bsp_csi_t csi, size_t expected_size);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "csi_benchmark";

static const capture_resolution_t s_resolutions[] = {
    { .width = 1280, .height = 720 },
    { .width = MAX_FRAME_WIDTH, .height = MAX_FRAME_HEIGHT },
};
static const capture_format_t s_formats[] = {
    { .name = "RGB565", .fourcc = V4L2_PIX_FMT_RGB565, .bytes_per_pixel = 2 },
    { .name = "RGB888", .fourcc = V4L2_PIX_FMT_RGB24, .bytes_per_pixel = 3 },
    { .name = "YUV422 (UYVY)", .fourcc = V4L2_PIX_FMT_UYVY, .bytes_per_pixel = 2 },
};

/* Use the same two aligned PSRAM buffers for every mode. Size them for 1080p RGB888. */
EXT_RAM_BSS_ATTR static uint8_t s_frame_data[2][FRAME_BUFFER_CAPACITY] __attribute__((aligned(DMA_ALIGNMENT)));
static const wt_bsp_csi_buffer_t s_buffers[] = {
    { .data = s_frame_data[0], .size = sizeof(s_frame_data[0]) },
    { .data = s_frame_data[1], .size = sizeof(s_frame_data[1]) },
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    const esp_err_t init_err = wt_bsp_init();
    esp_err_t err = init_err;
    if (err == ESP_OK) {
        wt_bsp_csi_t csi = wt_bsp_get_handle(WT_BSP_DEVICE_CSI);
        wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
        err = wt_bsp_csi_open(csi, wt_bsp_i2c_get_handle(i2c));
        if (err == ESP_OK) {
            err = run_benchmark(csi);
        }
        /* Roll back even if opening the camera failed partway. */
        if (csi != NULL) {
            esp_err_t close_err = wt_bsp_csi_close(csi);
            if (close_err != ESP_OK) {
                ESP_LOGE(TAG, "Could not close CSI: %s", esp_err_to_name(close_err));
            }
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "CSI benchmark failed: %s", esp_err_to_name(err));
    }

    /* Retry any incomplete BSP rollback. Camera power is released after I2C0. */
    const esp_err_t cleanup = wt_bsp_deinit();
    if (cleanup != ESP_OK && (init_err == ESP_OK || cleanup != ESP_ERR_INVALID_ARG)) {
        ESP_LOGE(TAG, "Could not release camera resources: %s", esp_err_to_name(cleanup));
    }
}

/* ==================== [Static Functions] ================================== */

static esp_err_t run_benchmark(wt_bsp_csi_t csi)
{
    for (size_t i = 0; i < sizeof(s_resolutions) / sizeof(s_resolutions[0]); ++i) {
        const capture_resolution_t *resolution = &s_resolutions[i];
        ESP_RETURN_ON_ERROR(select_sensor_mode(resolution), TAG, "Could not select %ux%u on SC2336",
                            (unsigned)resolution->width, (unsigned)resolution->height);
        for (size_t j = 0; j < sizeof(s_formats) / sizeof(s_formats[0]); ++j) {
            const capture_format_t *output = &s_formats[j];
            ESP_RETURN_ON_ERROR(measure_capture(csi, resolution, output), TAG, "Could not measure %ux%u %s",
                                (unsigned)resolution->width, (unsigned)resolution->height, output->name);
        }
    }
    return ESP_OK;
}

static esp_err_t select_sensor_mode(const capture_resolution_t *resolution)
{
    /* Use a second ESP Video descriptor only for sensor controls while the BSP owns capture. */
    const int fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
    if (fd < 0) {
        return ESP_FAIL;
    }

    struct v4l2_sensor_format_enum mode = {0};
    esp_err_t err = ESP_ERR_NOT_SUPPORTED;
    /* Sensor table indices change with Kconfig, so match the mode's properties. */
    while (ioctl(fd, VIDIOC_ENUM_SENSOR_FMT, &mode) == 0) {
        if (mode.format.width == resolution->width && mode.format.height == resolution->height &&
                mode.format.format == ESP_CAM_SENSOR_PIXFORMAT_RAW8 && mode.format.fps == SENSOR_FPS) {
            err = ioctl(fd, VIDIOC_S_SENSOR_FMT, &mode.format) == 0 ? ESP_OK : ESP_FAIL;
            break;
        }
        ++mode.index;
    }
    if (close(fd) != 0 && err == ESP_OK) {
        err = ESP_FAIL;
    }
    return err;
}

static esp_err_t measure_capture(wt_bsp_csi_t csi, const capture_resolution_t *resolution,
                                const capture_format_t *output)
{
    ESP_RETURN_ON_ERROR(wt_bsp_csi_set_pixel_format(csi, output->fourcc), TAG, "Set CSI pixel format");
    wt_bsp_csi_format_t format;
    ESP_RETURN_ON_ERROR(wt_bsp_csi_get_format(csi, &format), TAG, "Read CSI format");
    const uint32_t expected_stride = (uint32_t)resolution->width * output->bytes_per_pixel;
    if (format.width != resolution->width || format.height != resolution->height || format.pixel_format != output->fourcc ||
            (format.bytes_per_line != 0 && format.bytes_per_line != expected_stride)) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    double fps;
    esp_err_t err = wt_bsp_csi_start(csi, s_buffers, sizeof(s_buffers) / sizeof(s_buffers[0]));
    if (err == ESP_OK) {
        err = count_frames(csi, (size_t)expected_stride * format.height, &fps);
    }
    /* Release the DMA queue before changing the ISP output or the sensor mode. */
    esp_err_t stop_err = wt_bsp_csi_stop(csi);
    if (stop_err != ESP_OK) {
        ESP_LOGE(TAG, "Could not stop capture: %s", esp_err_to_name(stop_err));
    }
    if (err != ESP_OK || stop_err != ESP_OK) {
        return err == ESP_OK ? stop_err : err;
    }
    ESP_LOGI(TAG, "%" PRIu32 "x%" PRIu32 " %s, %.2f FPS", format.width, format.height, output->name, fps);
    return ESP_OK;
}

static esp_err_t count_frames(wt_bsp_csi_t csi, size_t expected_size, double *fps)
{
    esp_err_t err = capture_frame(csi, expected_size);
    if (err != ESP_OK) {
        return err;
    }

    /* Start after the first frame so the measured interval excludes stream startup. */
    const int64_t start_us = esp_timer_get_time();
    int64_t elapsed_us;
    uint32_t frame_count = 0;
    do {
        err = capture_frame(csi, expected_size);
        if (err != ESP_OK) {
            return err;
        }
        ++frame_count;
        elapsed_us = esp_timer_get_time() - start_us;
    } while (elapsed_us < BENCHMARK_DURATION_US);

    *fps = frame_count / ((double)elapsed_us / 1000000.0);
    return ESP_OK;
}

static esp_err_t capture_frame(wt_bsp_csi_t csi, size_t expected_size)
{
    wt_bsp_csi_frame_t frame;
    esp_err_t err = wt_bsp_csi_acquire_frame(csi, &frame, FRAME_TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    const size_t frame_size = frame.size;

    /* A failed requeue leaves the frame borrowed, so retry before stopping the stream. */
    err = wt_bsp_csi_release_frame(csi);
    if (err != ESP_OK) {
        esp_err_t retry = wt_bsp_csi_release_frame(csi);
        if (retry != ESP_OK) {
            ESP_LOGE(TAG, "Could not return the frame buffer: %s", esp_err_to_name(retry));
        }
        return err;
    }
    return frame_size == expected_size ? ESP_OK : ESP_ERR_INVALID_SIZE;
}
