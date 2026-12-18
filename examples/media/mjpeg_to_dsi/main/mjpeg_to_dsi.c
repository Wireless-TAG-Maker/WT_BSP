/**
 * @file mjpeg_to_dsi.c
 * @author Wireless-Tag
 * @brief 从固件逐帧读取内嵌动画，经 JPEG 硬件解码后在 ST7102 上循环播放。
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32P4) || !defined(CONFIG_WT_BSP_ENABLE_DSI) || !defined(CONFIG_SPIRAM)
#error "MJPEG playback needs ESP32-P4, MIPI DSI and PSRAM. See the example README.md for supported boards."
#endif

#include <stdint.h>
#include "animation_frames.h"
#include "dsi.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "jpeg_decoder.h"
#include "wt_bsp.h"

#if CONFIG_FREERTOS_HZ * 1ULL * ANIMATION_FPS_DEN < ANIMATION_FPS_NUM
#error "Set the FreeRTOS tick rate to at least the animation frame rate. See README.md."
#endif

/* ==================== [Defines] =========================================== */

#define BACKLIGHT_PERCENT 50
#define FRAME_TICK_NUM ((uint64_t)configTICK_RATE_HZ * ANIMATION_FPS_DEN)

_Static_assert((FRAME_TICK_NUM + ANIMATION_FPS_NUM - 1U) / ANIMATION_FPS_NUM <= portMAX_DELAY,
               "Animation frame interval exceeds the FreeRTOS tick range.");

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t read_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);
static esp_err_t play_animation(void);

/* ==================== [Static Variables] ================================== */

extern const uint8_t animation_start[] asm("_binary_animation_mjpeg_start");
extern const uint8_t animation_end[] asm("_binary_animation_mjpeg_end");

static const char *TAG = "mjpeg_to_dsi";
static unsigned s_next_frame;
static media_dsi_t s_display;
static media_jpeg_decoder_t s_decoder;
static wt_pipeline_obj_t s_pipeline;
static const wt_pipeline_processor_t s_decode_node = {
    .node.context = &s_decoder,
    .process = media_jpeg_decoder_process,
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    esp_err_t ret;
    wt_bsp_dsi_t dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    ESP_GOTO_ON_FALSE(dsi, ESP_ERR_NOT_FOUND, cleanup, TAG, "Get DSI handle");
    wt_bsp_dsi_info_t screen;
    ESP_GOTO_ON_ERROR(wt_bsp_dsi_get_info(dsi, &screen), cleanup, TAG, "Read display dimensions");
    ESP_GOTO_ON_FALSE(screen.width == ANIMATION_WIDTH && screen.height == ANIMATION_HEIGHT,
                      ESP_ERR_NOT_SUPPORTED, cleanup, TAG, "Animation and display dimensions differ");
    ESP_GOTO_ON_FALSE(animation_frame_offsets[ANIMATION_FRAME_COUNT] == (size_t)(animation_end - animation_start),
                      ESP_ERR_INVALID_SIZE, cleanup, TAG, "Animation index and data sizes differ");

    const wt_bsp_dsi_open_options_t display = WT_BSP_DSI_ST7102_60HZ_OPTIONS(MEDIA_DSI_FRAME_BUFFERS);
    ESP_GOTO_ON_ERROR(media_dsi_open(&s_display, dsi, &display), cleanup, TAG, "Open display");
    const media_jpeg_decoder_config_t decode = {
        .width = screen.width,
        .height = screen.height,
        .get_buffer = media_dsi_acquire,
        .buffer_context = &s_display,
    };
    ESP_GOTO_ON_ERROR(media_jpeg_decoder_open(&s_decoder, &decode), cleanup, TAG, "Open JPEG decoder");
    const wt_pipeline_config_t playback = {
        .source = { .node.context = &s_next_frame, .next = read_frame },
        .processors = &s_decode_node,
        .processor_count = 1,
        .sink = { .node.context = &s_display, .consume = media_dsi_consume },
    };
    ESP_GOTO_ON_ERROR(wt_pipeline_init(&s_pipeline, &playback), cleanup, TAG, "Connect animation to display");
    ESP_GOTO_ON_ERROR(wt_pipeline_start(&s_pipeline), cleanup, TAG, "Start playback");
    ESP_GOTO_ON_ERROR(wt_bsp_dsi_set_brightness(dsi, BACKLIGHT_PERCENT), cleanup, TAG, "Set display brightness");
    ESP_LOGI(TAG, "%s: %u frames at %s FPS, %ux%u RGB888", wt_bsp_board_get_name(wt_bsp_get_board()),
             (unsigned)ANIMATION_FRAME_COUNT, ANIMATION_FPS_TEXT, (unsigned)screen.width, (unsigned)screen.height);
    ret = play_animation();

cleanup:
    ESP_LOGE(TAG, "Playback stopped: %s", esp_err_to_name(ret));
    ESP_RETURN_VOID_ON_ERROR(wt_pipeline_deinit(&s_pipeline), TAG, "Release pipeline");
    ESP_RETURN_VOID_ON_ERROR(media_jpeg_decoder_close(&s_decoder), TAG, "Close JPEG decoder");
    ESP_RETURN_VOID_ON_ERROR(media_dsi_close(&s_display), TAG, "Close display");
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

static esp_err_t read_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    unsigned *index = context;
    const uint32_t begin = animation_frame_offsets[*index];
    const uint32_t end = animation_frame_offsets[*index + 1U];

    /* 索引在构建时生成。Flash 中的 JPEG 在整个播放期间有效，可以按地址借给下游。 */
    *output = (wt_pipeline_data_t){ .data = animation_start + begin, .size = end - begin };
    *result = WT_PIPELINE_INPUT_DATA;
    *index = (*index + 1U) % ANIMATION_FRAME_COUNT;
    return ESP_OK;
}

static esp_err_t play_animation(void)
{
    TickType_t deadline = xTaskGetTickCount();
    uint64_t remainder = 0;
    for (;;) {
        wt_pipeline_step_result_t result;
        ESP_RETURN_ON_ERROR(wt_pipeline_step(&s_pipeline, &result), TAG, "Decode and present frame");
        ESP_RETURN_ON_FALSE(result == WT_PIPELINE_STEP_OUTPUT, ESP_ERR_INVALID_STATE, TAG, "Expected a displayed frame");
        if (s_next_frame == 0) {
            ESP_LOGI(TAG, "Loop complete (%u frames)", (unsigned)ANIMATION_FRAME_COUNT);
        }

        /* 每帧周期为 tick 频率 × 帧率分母 / 帧率分子。余数跨循环保留，避免取整累积漂移。 */
        remainder += FRAME_TICK_NUM;
        const TickType_t interval = (TickType_t)(remainder / ANIMATION_FPS_NUM);
        remainder %= ANIMATION_FPS_NUM;
        if (xTaskDelayUntil(&deadline, interval) == pdFALSE) {
            deadline = xTaskGetTickCount();
        }
    }
}
