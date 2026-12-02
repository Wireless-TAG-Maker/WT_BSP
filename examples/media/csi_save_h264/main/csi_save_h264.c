/**
 * @file csi_save_h264.c
 * @author Wireless-Tag
 * @brief 将 SC2336 画面编码为H.264 Annex B 码流并写入 microSD。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32P4) || !defined(CONFIG_WT_BSP_ENABLE_CSI) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_WT_BSP_ENABLE_SDMMC) || \
    !defined(CONFIG_SPIRAM_XIP_FROM_PSRAM) || !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_MIPI_CSI_VIDEO_DEVICE) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_VIDEO_DEVICE) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_PIPELINE_CONTROLLER) || \
    !defined(CONFIG_CAMERA_SC2336_MIPI_DEFAULT_FMT_RAW8_1920X1080_30FPS) || defined(CONFIG_FATFS_LFN_NONE)
#error "H.264 recording requires a supported ESP32-P4 board, SDMMC, CSI, ISP, PSRAM XIP and SC2336 1080p30. See README.md."
#endif

#if defined(CONFIG_FREERTOS_UNICORE) || \
    (!defined(CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0) && !defined(CONFIG_ESP_MAIN_TASK_AFFINITY_CPU1))
#error "This example requires dual-core FreeRTOS and app_main pinned to one core. See README.md."
#endif

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "linux/videodev2.h"
#include "esp_video_isp_pipeline.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "pipeline.h"
#include "wt_bsp.h"
#include "wt_bsp_i2c.h"
#include "wt_bsp_sdmmc.h"

/* ==================== [Defines] =========================================== */

#define MOUNT_PATH "/sdcard"
#define RECORDING_PATH_SIZE sizeof(MOUNT_PATH "/VID00000.h264")
#define MAX_RECORDING_NUMBER 99999U
#define FRAME_WIDTH 1920U
#define FRAME_HEIGHT 1080U
#define FRAME_RATE 30U
#define RECORDING_SECONDS 10U
#define RECORDING_DURATION_US (INT64_C(1000000) * RECORDING_SECONDS)
#define FRAME_TIMEOUT_US INT64_C(3000000)
#define SC2336_MAX_EXPOSURE_US 30000U
#define FRAME_BYTES (FRAME_WIDTH * FRAME_HEIGHT * 3U / 2U)
#define PADDED_HEIGHT ((FRAME_HEIGHT + 15U) & ~15U)
#define CAPTURE_CAPACITY (FRAME_WIDTH * PADDED_HEIGHT * 3U / 2U)
#define H264_BITRATE 8000000U
#define H264_CAPACITY (512U * 1024U)
#define DMA_ALIGNMENT 128
#define SD_STREAM_CAPACITY (512U * 1024U)
#define SD_TASK_STACK_BYTES 6144U
#define SD_TASK_PRIORITY 4U
/* 采集和编码由 app_main 所在的核处理，写卡任务使用另一个核。 */
#define SD_TASK_CORE (1 - CONFIG_ESP_MAIN_TASK_AFFINITY)

/* ==================== [Typedefs] ========================================== */

typedef struct {
    uint32_t frames;
    int64_t first_frame_us;
    int64_t last_frame_us;
} recording_stats_t;

/* ==================== [Static Prototypes] ================================= */

static esp_err_t open_recording(char *temporary, char *completed);
static esp_err_t record_frames(recording_stats_t *stats);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "csi_save_h264";
static pipeline_t s_pipeline;
static media_sdcard_sink_t s_output;

/* 写卡任务借用内部 DMA 缓冲，按扇区向 SDMMC 提交数据。 */
DMA_ATTR static uint8_t s_sd_buffer[MEDIA_SDCARD_SINK_SECTOR_BYTES] __attribute__((aligned(DMA_ALIGNMENT)));
static StackType_t s_sd_task_stack[SD_TASK_STACK_BYTES / sizeof(StackType_t)];

/* 给静态 StreamBuffer 多留 1 字节，供 FreeRTOS 区分缓冲为空或写满。 */
EXT_RAM_BSS_ATTR static uint8_t s_sd_stream[SD_STREAM_CAPACITY + 1U];

static const media_sdcard_sink_config_t s_sd_config = {
    .staging = s_sd_buffer,
    .staging_capacity = sizeof(s_sd_buffer),
    .stream_storage = s_sd_stream,
    .stream_storage_size = sizeof(s_sd_stream),
    .task_stack = s_sd_task_stack,
    .task_stack_size = sizeof(s_sd_task_stack),
    .task_priority = SD_TASK_PRIORITY,
    .pin_task = true,
    .task_core_id = SD_TASK_CORE,
};

/* 采集器只写入可见的 1080 行，编码器还会读到最后一个 16 行宏块的末尾。 */
EXT_RAM_BSS_ATTR static uint8_t s_capture[3][CAPTURE_CAPACITY] __attribute__((aligned(DMA_ALIGNMENT)));
EXT_RAM_BSS_ATTR static uint8_t s_h264[H264_CAPACITY] __attribute__((aligned(DMA_ALIGNMENT)));

static const wt_bsp_csi_buffer_t s_capture_buffers[] = {
    { .data = s_capture[0], .size = sizeof(s_capture[0]) },
    { .data = s_capture[1], .size = sizeof(s_capture[1]) },
    { .data = s_capture[2], .size = sizeof(s_capture[2]) },
};

static media_h264_encoder_t s_encoder = {
    .width = FRAME_WIDTH,
    .height = FRAME_HEIGHT,
    .fps = FRAME_RATE,
    .bitrate = H264_BITRATE,
    .input_storage_bytes = sizeof(s_capture[0]),
    .output_buffer = s_h264,
    .output_capacity = sizeof(s_h264),
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    ESP_LOGI(TAG, "Capture/H.264 on CPU%d, SD writer on CPU%d",
             (int)CONFIG_ESP_MAIN_TASK_AFFINITY, (int)SD_TASK_CORE);

    /* 外设句柄由 BSP 持有，应用借用它们完成本次录制。 */
    wt_bsp_sdmmc_t sdmmc = wt_bsp_get_handle(WT_BSP_DEVICE_SDMMC);
    wt_bsp_csi_t csi = wt_bsp_get_handle(WT_BSP_DEVICE_CSI);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    char temporary[RECORDING_PATH_SIZE];
    char completed[RECORDING_PATH_SIZE];
    bool mounted = false;
    esp_err_t ret = ESP_OK;
    ESP_GOTO_ON_FALSE(sdmmc != NULL && csi != NULL && i2c != NULL, ESP_ERR_NOT_FOUND, cleanup, TAG,
                      "Get SDMMC, CSI and I2C");

    /* 先挂载 SD 卡，挂载失败时就可以直接退出。 */
    ESP_GOTO_ON_ERROR(wt_bsp_sdmmc_mount_with_speed(sdmmc, MOUNT_PATH, WT_BSP_SDMMC_SPEED_HIGH),
                      cleanup, TAG, "Mount SD card");
    mounted = true;
    wt_bsp_sdmmc_bus_info_t bus;
    ESP_GOTO_ON_ERROR(wt_bsp_sdmmc_get_bus_info(sdmmc, &bus), cleanup, TAG, "Read SD bus information");
    ESP_LOGI(TAG, "SD bus: %u-bit, %d kHz", bus.width, bus.freq_khz);

    ESP_GOTO_ON_ERROR(wt_bsp_csi_open(csi, wt_bsp_i2c_get_handle(i2c)), cleanup, TAG, "Open SC2336");
    ESP_GOTO_ON_ERROR(wt_bsp_csi_set_pixel_format(csi, V4L2_PIX_FMT_YUV420), cleanup, TAG, "Set YUV420");
    wt_bsp_csi_format_t format;
    ESP_GOTO_ON_ERROR(wt_bsp_csi_get_format(csi, &format), cleanup, TAG, "Read CSI format");
    /* P4 ISP 的 YUV420 交替输出 UYY 和 VYY 行，正好作为硬件编码器输入。 */
    ESP_GOTO_ON_FALSE(format.width == FRAME_WIDTH && format.height == FRAME_HEIGHT &&
                      format.pixel_format == V4L2_PIX_FMT_YUV420 &&
                      (format.bytes_per_line == 0 || format.bytes_per_line == FRAME_WIDTH * 3U / 2U),
                      ESP_ERR_NOT_SUPPORTED, cleanup, TAG, "Expected packed 1920x1080 CSI YUV420");
    ESP_GOTO_ON_ERROR(media_h264_encoder_open(&s_encoder), cleanup, TAG, "Open H.264 encoder");
    ESP_GOTO_ON_ERROR(open_recording(temporary, completed), cleanup, TAG, "Prepare H.264 recording");
    ESP_GOTO_ON_ERROR(pipeline_connect(&s_pipeline, csi, &s_encoder, &s_output),
                      cleanup, TAG, "Connect pipeline");
    for (size_t i = 0; i < sizeof(s_capture) / sizeof(s_capture[0]); ++i) {
        memset(s_capture[i] + FRAME_BYTES, 0x80, CAPTURE_CAPACITY - FRAME_BYTES);
    }
    ESP_GOTO_ON_ERROR(wt_bsp_csi_start(csi, s_capture_buffers,
                                       sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0])),
                      cleanup, TAG, "Start CSI capture");
    /* 给传感器曝光留出行读出时间，避免暗处自动曝光跨越一帧。 */
    ESP_GOTO_ON_ERROR(esp_video_isp_pipeline_set_agc_max_exposure(SC2336_MAX_EXPOSURE_US),
                      cleanup, TAG, "Limit SC2336 exposure for 30 FPS");
    ESP_GOTO_ON_ERROR(wt_pipeline_start(&s_pipeline.graph), cleanup, TAG, "Start pipeline");

    ESP_LOGI(TAG, "Recording %s: %ux%u at %u FPS", completed, FRAME_WIDTH, FRAME_HEIGHT, FRAME_RATE);
    recording_stats_t stats = {0};
    ESP_GOTO_ON_ERROR(record_frames(&stats), cleanup, TAG, "Record frames");
    ESP_GOTO_ON_ERROR(wt_bsp_csi_stop(csi), cleanup, TAG, "Stop CSI capture");
    /* 等待写卡并同步文件后，再将临时文件改名为成品。 */
    ESP_GOTO_ON_ERROR(media_sdcard_sink_finish(&s_output), cleanup, TAG, "Save %s: %s", completed, strerror(errno));

    const media_sdcard_sink_stats_t sd_stats = media_sdcard_sink_get_stats(&s_output);
    const double seconds = (double)(stats.last_frame_us - stats.first_frame_us) / 1000000.0;
    const uint32_t frames = stats.frames;
    /* 首帧到末帧之间共有 frames - 1 个帧间隔。 */
    const double fps = seconds > 0 ? (frames - 1) / seconds : 0;
    ESP_LOGI(TAG, "Saved %s: %" PRIu32 " frames, %.2f s, %zu H.264 bytes, %.2f FPS",
             completed, frames, seconds, sd_stats.bytes_written, fps);
    ESP_LOGI(TAG, "SD buffer peak: %zu bytes, producer wait: %.2f ms, drain: %.2f ms",
             sd_stats.peak_buffered_bytes, sd_stats.producer_wait_us / 1000.0, sd_stats.drain_us / 1000.0);

cleanup:
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Recording ended with %s", esp_err_to_name(ret));
    }
    /* 先停止节点间的数据交接，再关闭文件并卸载 SD 卡。 */
    const esp_err_t graph_status = wt_pipeline_deinit(&s_pipeline.graph);
    const esp_err_t file_status = media_sdcard_sink_abort(&s_output);
    if (file_status != ESP_OK) {
        ESP_LOGE(TAG, "Close incomplete recording: %s", esp_err_to_name(file_status));
    }
    if (mounted) {
        const esp_err_t card_status = wt_bsp_sdmmc_unmount(sdmmc);
        if (card_status == ESP_OK) {
            ESP_LOGI(TAG, "SD card unmounted");
        } else {
            ESP_LOGE(TAG, "Unmount SD card: %s", esp_err_to_name(card_status));
        }
    }
    /* 管线清理失败时，相机帧可能尚未归还，须保留相机和编码器供后续清理。 */
    ESP_RETURN_VOID_ON_ERROR(graph_status, TAG, "Release pipeline");
    const esp_err_t encoder_status = media_h264_encoder_close(&s_encoder);
    const esp_err_t bsp_status = wt_bsp_deinit();
    ESP_RETURN_VOID_ON_ERROR(encoder_status, TAG, "Close H.264 encoder");
    ESP_RETURN_VOID_ON_ERROR(bsp_status, TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

static esp_err_t open_recording(char *temporary, char *completed)
{
    for (unsigned number = 1; number <= MAX_RECORDING_NUMBER; ++number) {
        snprintf(temporary, RECORDING_PATH_SIZE, MOUNT_PATH "/VID%05u.TMP", number);
        snprintf(completed, RECORDING_PATH_SIZE, MOUNT_PATH "/VID%05u.h264", number);
        const esp_err_t ret = media_sdcard_sink_open(&s_output, temporary, completed, &s_sd_config);
        /* 成品或临时文件已占用此编号时，尝试下一个编号。 */
        if (ret == ESP_FAIL && errno == EEXIST) {
            continue;
        }
        return ret;
    }
    return ESP_ERR_NOT_FOUND;
}

static esp_err_t record_frames(recording_stats_t *stats)
{
    const int64_t started = esp_timer_get_time();
    wt_pipeline_step_result_t result;
    do {
        const int64_t now = esp_timer_get_time();
        /* 达到录制时限时，通知源结束，继续推进管线直到排空。 */
        if (now - started >= RECORDING_DURATION_US) {
            s_pipeline.end_requested = true;
        }
        const int64_t last_frame = stats->frames > 0 ? stats->last_frame_us : started;
        /* 仍在录制时检查断流。主动收尾时允许下游继续排空。 */
        ESP_RETURN_ON_FALSE(s_pipeline.end_requested || now - last_frame < FRAME_TIMEOUT_US,
                            ESP_ERR_TIMEOUT, TAG, "No recorded frame for 3 seconds");
        ESP_RETURN_ON_ERROR(wt_pipeline_step(&s_pipeline.graph, &result), TAG, "Process recording frame");
        /* 写卡节点完整接收一个 H.264 访问单元后计数，实际落盘由写卡任务完成。 */
        if (result == WT_PIPELINE_STEP_OUTPUT) {
            const int64_t saved_at = esp_timer_get_time();
            if (stats->frames == 0) {
                stats->first_frame_us = saved_at;
            }
            stats->last_frame_us = saved_at;
            ++stats->frames;
        }
    } while (result != WT_PIPELINE_STEP_END);
    ESP_RETURN_ON_FALSE(stats->frames > 0, ESP_ERR_NOT_FOUND, TAG, "No recorded frames");
    return ESP_OK;
}
