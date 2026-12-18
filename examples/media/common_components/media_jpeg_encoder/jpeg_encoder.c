/**
 * @file jpeg_encoder.c
 * @author Wireless-Tag
 * @brief 使用 ESP-IDF 的 JPEG 硬件编码器处理紧凑排列的 UYVY 帧。
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 *
 */

/* ==================== [Includes] ========================================== */

#include "jpeg_encoder.h"

/* ==================== [Defines] =========================================== */

#define UYVY_BYTES_PER_PIXEL 2U
#define JPEG_MAX_QUALITY 100U
#define JPEG_DMA_ALIGNMENT 128U
#define JPEG_MIN_CAPACITY 1024U

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t encode_frame(media_jpeg_encoder_t *encoder, const wt_pipeline_data_t *input,
                              wt_pipeline_data_t *output);
static void adjust_quality(media_jpeg_encoder_t *encoder, size_t frame_bytes);
static esp_err_t start_stream(void *context);
static esp_err_t reset_stream(void *context);
static esp_err_t push_frame(void *context, const wt_pipeline_data_t *input);
static esp_err_t pull_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_stream_result_t *result);
static esp_err_t finish_stream(void *context);

/* ==================== [Static Variables] ================================== */

static const wt_pipeline_stream_ops_t s_stream_ops = {
    .push = push_frame,
    .pull = pull_frame,
    .finish = finish_stream,
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_jpeg_encoder_open(void *context)
{
    media_jpeg_encoder_t *encoder = context;
    if (encoder == NULL || encoder->width == 0 || encoder->height == 0 || encoder->output_buffer == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (encoder->handle != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (encoder->quality == 0 || encoder->quality > JPEG_MAX_QUALITY ||
            (encoder->timeout_ms <= 0 && encoder->timeout_ms != -1)) {
        return ESP_ERR_INVALID_ARG;
    }

    const unsigned width = encoder->width;
    const unsigned height = encoder->height;
    if (width > UINT16_MAX || height > UINT16_MAX || width > UINT32_MAX / height / UYVY_BYTES_PER_PIXEL) {
        return ESP_ERR_INVALID_SIZE;
    }
    if ((uintptr_t)encoder->output_buffer % JPEG_DMA_ALIGNMENT != 0) {
        return ESP_ERR_INVALID_ARG;
    }

    /* ESP-IDF 会先写 JPEG 头再检查容量，并按对齐后的范围维护 DMA 缓存。 */
    const size_t capacity = encoder->output_capacity;
    if (capacity != (uint32_t)capacity || capacity < JPEG_MIN_CAPACITY || capacity % JPEG_DMA_ALIGNMENT != 0 ||
            encoder->target_frame_bytes > capacity) {
        return ESP_ERR_INVALID_SIZE;
    }

    const jpeg_encode_engine_cfg_t config = { .timeout_ms = encoder->timeout_ms };
    return jpeg_new_encoder_engine(&config, &encoder->handle);
}

esp_err_t media_jpeg_encoder_close(void *context)
{
    media_jpeg_encoder_t *encoder = context;
    if (encoder == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (encoder->handle == NULL) {
        return ESP_OK;
    }

    esp_err_t err = jpeg_del_encoder_engine(encoder->handle);
    if (err == ESP_OK) {
        encoder->handle = NULL;
    }
    return err;
}

wt_pipeline_processor_t media_jpeg_encoder_node(media_jpeg_encoder_t *encoder)
{
    if (encoder == NULL) {
        return (wt_pipeline_processor_t){0};
    }

    return (wt_pipeline_processor_t){
        .node = {
            .context = encoder,
            .open = start_stream,
            .close = reset_stream,
        },
        .stream = &s_stream_ops,
    };
}

/* ==================== [Static Functions] ================================== */

static esp_err_t encode_frame(media_jpeg_encoder_t *encoder, const wt_pipeline_data_t *input,
                              wt_pipeline_data_t *output)
{
    if (encoder == NULL || input == NULL || input->data == NULL || output == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (encoder->handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    const size_t expected_size = (size_t)encoder->width * encoder->height * UYVY_BYTES_PER_PIXEL;
    if (input->size != expected_size) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* 紧凑排列的 UYVY 帧符合硬件输入布局，可以直接送入编码器。 */
    const jpeg_encode_cfg_t config = {
        .width = encoder->width,
        .height = encoder->height,
        .src_type = JPEG_ENCODE_IN_FORMAT_YUV422,
        .sub_sample = JPEG_DOWN_SAMPLING_YUV422,
        .image_quality = encoder->active_quality,
    };
    uint8_t *const jpeg = encoder->output_buffer;
    const uint32_t output_capacity = (uint32_t)encoder->output_capacity;
    uint32_t size = 0;
    esp_err_t err = jpeg_encoder_process(encoder->handle, &config, input->data, (uint32_t)input->size,
                                         jpeg, output_capacity, &size);
    if (err != ESP_OK) {
        return err;
    }
    if (size < 4 || size > output_capacity || jpeg[0] != 0xff || jpeg[1] != 0xd8 ||
            jpeg[size - 2] != 0xff || jpeg[size - 1] != 0xd9) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    *output = (wt_pipeline_data_t){ .data = jpeg, .size = size };
    adjust_quality(encoder, size);
    return ESP_OK;
}

static void adjust_quality(media_jpeg_encoder_t *encoder, size_t frame_bytes)
{
    const size_t target = encoder->target_frame_bytes;
    if (target == 0) {
        return;
    }
    if (frame_bytes > target) {
        /* 超过目标越多，下一帧质量降得越多，避免对当前帧重复编码。 */
        const uint64_t excess = frame_bytes - target;
        const uint64_t step = 1U + 4U * excess / target;
        encoder->active_quality = step < encoder->active_quality ? encoder->active_quality - (unsigned)step : 1U;
    } else if (frame_bytes < target - target / 8U && encoder->active_quality < encoder->quality) {
        /* 给下一帧留出余量，防止质量在目标值附近来回切换。 */
        ++encoder->active_quality;
    }
}

static esp_err_t start_stream(void *context)
{
    media_jpeg_encoder_t *encoder = context;
    if (encoder->handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    encoder->active_quality = encoder->quality;
    return reset_stream(context);
}

static esp_err_t reset_stream(void *context)
{
    media_jpeg_encoder_t *encoder = context;
    encoder->pending_output = (wt_pipeline_data_t){0};
    encoder->input_finished = false;
    return ESP_OK;
}

static esp_err_t push_frame(void *context, const wt_pipeline_data_t *input)
{
    media_jpeg_encoder_t *encoder = context;
    if (encoder->pending_output.data != NULL || encoder->input_finished) {
        return ESP_ERR_INVALID_STATE;
    }

    /* 同步编码结束后硬件不再读取原始帧，管线此时即可归还它。 */
    return encode_frame(encoder, input, &encoder->pending_output);
}

static esp_err_t pull_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_stream_result_t *result)
{
    media_jpeg_encoder_t *encoder = context;
    if (encoder->pending_output.data != NULL) {
        *output = encoder->pending_output;
        *result = WT_PIPELINE_STREAM_OUTPUT;
        encoder->pending_output = (wt_pipeline_data_t){0};
    } else {
        *result = encoder->input_finished ? WT_PIPELINE_STREAM_DRAINED : WT_PIPELINE_STREAM_NEED_INPUT;
    }
    return ESP_OK;
}

static esp_err_t finish_stream(void *context)
{
    media_jpeg_encoder_t *encoder = context;
    encoder->input_finished = true;
    return ESP_OK;
}
