/**
 * @file dvp_save_mjpeg.c
 * @author Wireless-Tag
 * @brief 将 GC2145 画面编码为连续的 JPEG 帧并写入 microSD。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32S31) || !defined(CONFIG_WT_BSP_ENABLE_DVP) || \
    !defined(CONFIG_WT_BSP_ENABLE_I2C) || !defined(CONFIG_WT_BSP_ENABLE_SDMMC) || \
    !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY)
#error "This example requires an ESP32-S31 board with DVP, I2C, SDMMC and external PSRAM BSS. See README.md."
#endif

#if defined(CONFIG_FREERTOS_UNICORE) || !defined(CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0)
#error "Use dual-core FreeRTOS and pin app_main to CPU0 for DVP lifecycle calls. See README.md."
#endif

#if defined(CONFIG_FATFS_LFN_NONE)
#error "Enable FAT long file names for the .MJPEG extension. See README.md."
#endif

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "dvp.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "pipeline.h"
#include "wt_bsp.h"
#include "wt_bsp_dvp_gc2145.h"
#include "wt_bsp_i2c.h"
#include "wt_bsp_sdmmc.h"

/* ==================== [Defines] =========================================== */

#define MOUNT_PATH "/sdcard"
#define RECORDING_PATH_SIZE sizeof(MOUNT_PATH "/MJP00000.MJPEG")
#define MAX_RECORDING_NUMBER 99999U
#define FRAME_WIDTH WT_BSP_DVP_GC2145_720P_WIDTH
#define FRAME_HEIGHT WT_BSP_DVP_GC2145_720P_HEIGHT
#define FRAME_RATE 30U
#define RECORDING_SECONDS 10U
#define FRAME_LIMIT (RECORDING_SECONDS * FRAME_RATE)
#define RECORDING_DURATION_US (INT64_C(1000000) * RECORDING_SECONDS)
#define FRAME_TIMEOUT_US INT64_C(3000000)
#define JPEG_CAPACITY (1024U * 1024U)
#define JPEG_IMAGE_QUALITY 75U
#define JPEG_TARGET_FRAME_BYTES 0U
#define JPEG_ENCODING_TIMEOUT_MS 200U
#define DMA_ALIGNMENT 128
/* 16 KiB 对应 32 个扇区，减少逐扇区提交的开销。 */
#define SD_WRITE_BATCH_BYTES (16U * 1024U)
#define SD_STREAM_CAPACITY (2U * 1024U * 1024U)
#define SD_TASK_STACK_BYTES 6144U
#define SD_TASK_PRIORITY 4U
/* 采集和编码由 app_main 所在的核处理，写卡任务使用另一个核。 */
#define SD_TASK_CORE 1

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

static const char *TAG = "dvp_save_mjpeg";
static pipeline_t s_pipeline;
static media_sdcard_sink_t s_output;

/* DMA 暂存位于片内 RAM，独立于 PSRAM 字节流缓冲。 */
DMA_ATTR static uint8_t s_sd_buffer[SD_WRITE_BATCH_BYTES] __attribute__((aligned(DMA_ALIGNMENT)));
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
    .write_batch_bytes = sizeof(s_sd_buffer),
};

/* DVP 在应用提供的两块对齐 PSRAM 缓冲之间交替采集。 */
EXT_RAM_BSS_ATTR static uint8_t s_capture[WT_BSP_DVP_BUFFER_COUNT][WT_BSP_DVP_GC2145_720P_FRAME_BYTES]
    __attribute__((aligned(DMA_ALIGNMENT)));
EXT_RAM_BSS_ATTR static uint8_t s_jpeg[JPEG_CAPACITY] __attribute__((aligned(DMA_ALIGNMENT)));

static const wt_bsp_dvp_buffer_t s_capture_buffers[] = {
    { .data = s_capture[0], .size = sizeof(s_capture[0]) },
    { .data = s_capture[1], .size = sizeof(s_capture[1]) },
};

static media_jpeg_encoder_t s_encoder = {
    .width = FRAME_WIDTH,
    .height = FRAME_HEIGHT,
    .quality = JPEG_IMAGE_QUALITY,
    .target_frame_bytes = JPEG_TARGET_FRAME_BYTES,
    .timeout_ms = JPEG_ENCODING_TIMEOUT_MS,
    .output_buffer = s_jpeg,
    .output_capacity = sizeof(s_jpeg),
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    ESP_LOGI(TAG, "Capture/JPEG on CPU%d, SD writer on CPU%d",
             (int)CONFIG_ESP_MAIN_TASK_AFFINITY, (int)SD_TASK_CORE);

    /* 外设句柄由 BSP 持有，应用借用它们完成本次录制。 */
    wt_bsp_sdmmc_t sdmmc = wt_bsp_get_handle(WT_BSP_DEVICE_SDMMC);
    wt_bsp_dvp_t dvp = wt_bsp_get_handle(WT_BSP_DEVICE_DVP);
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    char temporary[RECORDING_PATH_SIZE];
    char completed[RECORDING_PATH_SIZE];
    bool mounted = false;
    esp_err_t ret = ESP_OK;
    ESP_GOTO_ON_FALSE(sdmmc != NULL && dvp != NULL && i2c != NULL, ESP_ERR_NOT_FOUND, cleanup, TAG,
                      "Get SDMMC, DVP and I2C");

    /* 先挂载 SD 卡，挂载失败时就可以直接退出。 */
    ESP_GOTO_ON_ERROR(wt_bsp_sdmmc_mount_with_speed(sdmmc, MOUNT_PATH, WT_BSP_SDMMC_SPEED_HIGH),
                      cleanup, TAG, "Mount SD card");
    mounted = true;
    wt_bsp_sdmmc_bus_info_t bus;
    ESP_GOTO_ON_ERROR(wt_bsp_sdmmc_get_bus_info(sdmmc, &bus), cleanup, TAG, "Read SD bus information");
    ESP_LOGI(TAG, "SD bus: %u-bit, %d kHz", bus.width, bus.freq_khz);

    ESP_GOTO_ON_ERROR(media_dvp_open(dvp, wt_bsp_i2c_get_handle(i2c), &wt_bsp_dvp_gc2145_720p30,
                                    FRAME_WIDTH, FRAME_HEIGHT, FRAME_RATE),
                      cleanup, TAG, "Open DVP camera");
    ESP_GOTO_ON_ERROR(media_jpeg_encoder_open(&s_encoder), cleanup, TAG, "Open JPEG encoder");
    ESP_GOTO_ON_ERROR(open_recording(temporary, completed), cleanup, TAG, "Prepare MJPEG recording");
    ESP_GOTO_ON_ERROR(pipeline_connect(&s_pipeline, dvp, &s_encoder, &s_output),
                      cleanup, TAG, "Connect pipeline");
    /* DVP 的打开、启动、停止和关闭固定在 CPU0 执行。 */
    ESP_GOTO_ON_ERROR(wt_bsp_dvp_start(dvp, s_capture_buffers, WT_BSP_DVP_BUFFER_COUNT),
                      cleanup, TAG, "Start DVP capture");
    ESP_GOTO_ON_ERROR(wt_pipeline_start(&s_pipeline.graph), cleanup, TAG, "Start pipeline");

    ESP_LOGI(TAG, "Recording %s: %ux%u at %u FPS", completed, FRAME_WIDTH, FRAME_HEIGHT, FRAME_RATE);
    recording_stats_t stats = {0};
    ESP_GOTO_ON_ERROR(record_frames(&stats), cleanup, TAG, "Record frames");
    ESP_GOTO_ON_ERROR(wt_bsp_dvp_stop(dvp), cleanup, TAG, "Stop DVP capture");
    /* 等待写卡并同步文件后，再将临时文件改名为成品。 */
    ESP_GOTO_ON_ERROR(media_sdcard_sink_finish(&s_output), cleanup, TAG, "Save %s: %s", completed, strerror(errno));

    const media_sdcard_sink_stats_t sd_stats = media_sdcard_sink_get_stats(&s_output);
    const double seconds = (double)(stats.last_frame_us - stats.first_frame_us) / 1000000.0;
    const uint32_t frames = stats.frames;
    /* 首帧到末帧之间共有 frames - 1 个帧间隔。 */
    const double fps = seconds > 0 ? (frames - 1) / seconds : 0;
    ESP_LOGI(TAG, "Saved %s: %" PRIu32 " frames, %.2f s, %zu JPEG bytes, %.2f FPS",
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
    const esp_err_t encoder_status = media_jpeg_encoder_close(&s_encoder);
    const esp_err_t bsp_status = wt_bsp_deinit();
    ESP_RETURN_VOID_ON_ERROR(encoder_status, TAG, "Close JPEG encoder");
    ESP_RETURN_VOID_ON_ERROR(bsp_status, TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

static esp_err_t open_recording(char *temporary, char *completed)
{
    for (unsigned number = 1; number <= MAX_RECORDING_NUMBER; ++number) {
        snprintf(temporary, RECORDING_PATH_SIZE, MOUNT_PATH "/MJP%05u.TMP", number);
        snprintf(completed, RECORDING_PATH_SIZE, MOUNT_PATH "/MJP%05u.MJPEG", number);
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
        /* 达到录制时长或帧数上限时，通知源结束，继续推进管线直到排空。 */
        if (now - started >= RECORDING_DURATION_US || stats->frames >= FRAME_LIMIT) {
            s_pipeline.end_requested = true;
        }
        const int64_t last_frame = stats->frames > 0 ? stats->last_frame_us : started;
        /* 仍在录制时检查断流。主动收尾时允许下游继续排空。 */
        ESP_RETURN_ON_FALSE(s_pipeline.end_requested || now - last_frame < FRAME_TIMEOUT_US,
                            ESP_ERR_TIMEOUT, TAG, "No recorded frame for 3 seconds");
        ESP_RETURN_ON_ERROR(wt_pipeline_step(&s_pipeline.graph, &result), TAG, "Process recording frame");
        /* 写卡节点完整接收一帧 JPEG 后计数，实际落盘由写卡任务完成。 */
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
