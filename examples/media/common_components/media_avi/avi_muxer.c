/**
 * @file avi_muxer.c
 * @author Wireless-Tag
 * @brief 将完整的 JPEG 帧封装成 MJPEG AVI 字节流。
 * @version 0.1
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "avi_muxer.h"

#include <stdbool.h>
#include <string.h>

#include "esp_timer.h"

/* ==================== [Defines] =========================================== */

#define AVI_MOVI_TYPE_OFFSET 220U
#define AVI_CHUNK_HEADER_SIZE 8U
#define AVI_INDEX_ENTRY_SIZE 16U
#define AVI_MAX_NOMINAL_FPS 1000U
#define US_PER_SECOND 1000000U

/* ==================== [Typedefs] ========================================== */

enum {
    AVI_STREAM_CLOSED,
    AVI_STREAM_HEADER,
    AVI_STREAM_FRAMES,
    AVI_STREAM_INDEX_HEADER,
    AVI_STREAM_INDEX_ENTRIES,
    AVI_STREAM_DRAINED,
};

/* ==================== [Static Prototypes] ================================= */

static esp_err_t open_stream(void *context);
static esp_err_t close_stream(void *context);
static esp_err_t push_frame(void *context, const wt_pipeline_data_t *input);
static esp_err_t pull_stream(void *context, wt_pipeline_data_t *output, wt_pipeline_stream_result_t *result);
static esp_err_t finish_stream(void *context);
static esp_err_t build_header(media_avi_muxer_t *muxer, bool final);
static size_t build_index_entries(media_avi_muxer_t *muxer);
static void put_le16(uint8_t *output, uint16_t value);
static void put_le32(uint8_t *output, uint32_t value);

/* ==================== [Static Variables] ================================== */

static const wt_pipeline_stream_ops_t s_stream_ops = {
    .push = push_frame,
    .pull = pull_stream,
    .finish = finish_stream,
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

wt_pipeline_processor_t media_avi_muxer_node(media_avi_muxer_t *muxer)
{
    if (muxer == NULL) {
        return (wt_pipeline_processor_t){0};
    }

    return (wt_pipeline_processor_t){
        .node = {
            .context = muxer,
            .open = open_stream,
            .close = close_stream,
        },
        .stream = &s_stream_ops,
    };
}

esp_err_t media_avi_muxer_get_header(const media_avi_muxer_t *muxer, wt_pipeline_data_t *header)
{
    if (muxer == NULL || header == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (muxer->state != AVI_STREAM_DRAINED) {
        return ESP_ERR_INVALID_STATE;
    }

    *header = (wt_pipeline_data_t){ .data = muxer->header, .size = sizeof(muxer->header) };
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t open_stream(void *context)
{
    media_avi_muxer_t *muxer = context;
    if (muxer->state != AVI_STREAM_CLOSED) {
        return ESP_ERR_INVALID_STATE;
    }
    if (muxer->width == 0 || muxer->width > INT16_MAX || muxer->height == 0 || muxer->height > INT16_MAX ||
            muxer->nominal_fps == 0 || muxer->nominal_fps > AVI_MAX_NOMINAL_FPS || muxer->index == NULL ||
            muxer->index_capacity == 0 || muxer->chunk_buffer == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (muxer->chunk_capacity < AVI_INDEX_ENTRY_SIZE) {
        return ESP_ERR_INVALID_SIZE;
    }

    muxer->frames = 0;
    muxer->bytes = 0;
    muxer->first_timestamp_us = 0;
    muxer->last_timestamp_us = 0;
    muxer->movi_bytes = 0;
    muxer->largest_frame = 0;
    muxer->pending_chunk_size = 0;
    muxer->index_position = 0;

    esp_err_t ret = build_header(muxer, false);
    if (ret == ESP_OK) {
        muxer->state = AVI_STREAM_HEADER;
    }
    return ret;
}

static esp_err_t close_stream(void *context)
{
    media_avi_muxer_t *muxer = context;
    muxer->pending_chunk_size = 0;
    muxer->state = AVI_STREAM_CLOSED;
    return ESP_OK;
}

static esp_err_t push_frame(void *context, const wt_pipeline_data_t *input)
{
    media_avi_muxer_t *muxer = context;
    if (muxer->state != AVI_STREAM_FRAMES || muxer->pending_chunk_size != 0) {
        return ESP_ERR_INVALID_STATE;
    }

    const uint8_t *jpeg = input->data;
    size_t length = input->size;
    if (jpeg == NULL || length < 4) {
        return ESP_ERR_INVALID_ARG;
    }
    if (length > INT32_MAX || muxer->frames == muxer->index_capacity) {
        return ESP_ERR_INVALID_SIZE;
    }
    /* RIFF 数据块按 2 字节对齐，补齐字节单独计入块占用空间。 */
    const uint32_t padded = (uint32_t)length + (length & 1U);
    const size_t chunk_size = AVI_CHUNK_HEADER_SIZE + padded;
    /* 同时限制 RIFF 长度和写入节点使用的有符号文件偏移。 */
    const uint64_t final_size = MEDIA_AVI_HEADER_SIZE + (uint64_t)muxer->movi_bytes + chunk_size +
                                AVI_CHUNK_HEADER_SIZE + ((uint64_t)muxer->frames + 1) * AVI_INDEX_ENTRY_SIZE;
    if (chunk_size > muxer->chunk_capacity || final_size > INT32_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }
    const int64_t timestamp_us = esp_timer_get_time();
    if (jpeg[0] != 0xff || jpeg[1] != 0xd8 || jpeg[length - 2] != 0xff || jpeg[length - 1] != 0xd9 ||
            timestamp_us < 0 || (muxer->frames != 0 && timestamp_us <= muxer->last_timestamp_us)) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 上游的 JPEG 数据只在本次 push 中有效，复制后才能由后续 pull 输出。 */
    uint8_t *chunk = muxer->chunk_buffer;
    memcpy(chunk, "00dc", 4);
    put_le32(chunk + 4, (uint32_t)length);
    memcpy(chunk + AVI_CHUNK_HEADER_SIZE, jpeg, length);
    if (length != padded) {
        chunk[chunk_size - 1] = 0;
    }
    muxer->pending_chunk_size = chunk_size;

    /* 索引以 movi 类型字段为基准，第一帧的块头偏移为 4 字节。 */
    muxer->index[muxer->frames] = (media_avi_index_t){
        .offset = MEDIA_AVI_HEADER_SIZE - AVI_MOVI_TYPE_OFFSET + muxer->movi_bytes,
        .length = (uint32_t)length,
    };
    if (muxer->frames == 0) {
        muxer->first_timestamp_us = timestamp_us;
    }
    muxer->last_timestamp_us = timestamp_us;
    ++muxer->frames;
    muxer->bytes += (uint32_t)length;
    muxer->movi_bytes += (uint32_t)chunk_size;
    if (length > muxer->largest_frame) {
        muxer->largest_frame = (uint32_t)length;
    }
    return ESP_OK;
}

static esp_err_t pull_stream(void *context, wt_pipeline_data_t *output, wt_pipeline_stream_result_t *result)
{
    media_avi_muxer_t *muxer = context;
    const uint8_t *data = muxer->chunk_buffer;
    size_t size;

    switch (muxer->state) {
    case AVI_STREAM_HEADER:
        data = muxer->header;
        size = sizeof(muxer->header);
        muxer->state = AVI_STREAM_FRAMES;
        break;
    case AVI_STREAM_FRAMES:
        size = muxer->pending_chunk_size;
        if (size == 0) {
            *result = WT_PIPELINE_STREAM_NEED_INPUT;
            return ESP_OK;
        }
        muxer->pending_chunk_size = 0;
        break;
    case AVI_STREAM_INDEX_HEADER:
        memcpy(muxer->chunk_buffer, "idx1", 4);
        put_le32(muxer->chunk_buffer + 4, muxer->frames * AVI_INDEX_ENTRY_SIZE);
        size = AVI_CHUNK_HEADER_SIZE;
        muxer->state = AVI_STREAM_INDEX_ENTRIES;
        break;
    case AVI_STREAM_INDEX_ENTRIES:
        if (muxer->index_position != muxer->frames) {
            size = build_index_entries(muxer);
            break;
        }
        muxer->state = AVI_STREAM_DRAINED;
        *result = WT_PIPELINE_STREAM_DRAINED;
        return ESP_OK;
    case AVI_STREAM_DRAINED:
        *result = WT_PIPELINE_STREAM_DRAINED;
        return ESP_OK;
    default:
        return ESP_ERR_INVALID_STATE;
    }

    *output = (wt_pipeline_data_t){ .data = data, .size = size };
    *result = WT_PIPELINE_STREAM_OUTPUT;
    return ESP_OK;
}

static esp_err_t finish_stream(void *context)
{
    media_avi_muxer_t *muxer = context;
    if (muxer->state != AVI_STREAM_FRAMES || muxer->pending_chunk_size != 0) {
        return ESP_ERR_INVALID_STATE;
    }

    /* 输入结束后帧数和索引长度才确定，此时生成供文件开头回写的头部。 */
    esp_err_t ret = build_header(muxer, true);
    if (ret == ESP_OK) {
        muxer->state = AVI_STREAM_INDEX_HEADER;
    }
    return ret;
}

static size_t build_index_entries(media_avi_muxer_t *muxer)
{
    uint32_t count = muxer->frames - muxer->index_position;
    /* 分批输出索引条目，复用帧块缓冲区。 */
    const size_t capacity = muxer->chunk_capacity / AVI_INDEX_ENTRY_SIZE;
    if (count > capacity) {
        count = (uint32_t)capacity;
    }

    uint8_t *entry = muxer->chunk_buffer;
    for (uint32_t i = 0; i < count; ++i) {
        const media_avi_index_t *frame = &muxer->index[muxer->index_position + i];
        memcpy(entry, "00dc", 4);
        put_le32(entry + 4, 0x10); /* 每帧 JPEG 都可以独立解码，因此标记为关键帧。 */
        put_le32(entry + 8, frame->offset);
        put_le32(entry + 12, frame->length);
        entry += AVI_INDEX_ENTRY_SIZE;
    }
    muxer->index_position += count;
    return (size_t)count * AVI_INDEX_ENTRY_SIZE;
}

static esp_err_t build_header(media_avi_muxer_t *muxer, bool final)
{
    uint64_t interval = US_PER_SECOND / muxer->nominal_fps;
    if (muxer->frames > 1) {
        interval = (uint64_t)(muxer->last_timestamp_us - muxer->first_timestamp_us) / (muxer->frames - 1);
    }
    if (interval == 0 || interval > UINT32_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }
    uint64_t bytes_per_second = (uint64_t)muxer->largest_frame * US_PER_SECOND / interval;
    uint32_t index_bytes = final ? AVI_CHUNK_HEADER_SIZE + muxer->frames * AVI_INDEX_ENTRY_SIZE : 0;

    /* 显式按 RIFF 的小端序写入长度和时间基准等字段，保证各 CPU 的文件布局一致。 */
    uint8_t *header = muxer->header;
    memset(header, 0, MEDIA_AVI_HEADER_SIZE);
    memcpy(header, "RIFF", 4);
    put_le32(header + 4, MEDIA_AVI_HEADER_SIZE - 8 + muxer->movi_bytes + index_bytes);
    memcpy(header + 8, "AVI LIST", 8);
    put_le32(header + 16, 192);
    memcpy(header + 20, "hdrlavih", 8);
    put_le32(header + 28, 56);
    put_le32(header + 32, (uint32_t)interval);
    put_le32(header + 36, bytes_per_second > UINT32_MAX ? UINT32_MAX : (uint32_t)bytes_per_second);
    put_le32(header + 44, final ? 0x10 : 0); /* 最终头部设置 AVIF_HASINDEX。 */
    put_le32(header + 48, muxer->frames);
    put_le32(header + 56, 1);
    put_le32(header + 60, muxer->largest_frame);
    put_le32(header + 64, muxer->width);
    put_le32(header + 68, muxer->height);

    memcpy(header + 88, "LIST", 4);
    put_le32(header + 92, 116);
    memcpy(header + 96, "strlstrh", 8);
    put_le32(header + 104, 56);
    memcpy(header + 108, "vidsMJPG", 8);
    put_le32(header + 128, (uint32_t)interval);
    put_le32(header + 132, US_PER_SECOND);
    put_le32(header + 140, muxer->frames);
    put_le32(header + 144, muxer->largest_frame);
    put_le32(header + 148, UINT32_MAX);
    put_le16(header + 160, (uint16_t)muxer->width);
    put_le16(header + 162, (uint16_t)muxer->height);
    memcpy(header + 164, "strf", 4);
    put_le32(header + 168, 40);
    put_le32(header + 172, 40);
    put_le32(header + 176, muxer->width);
    put_le32(header + 180, muxer->height);
    put_le16(header + 184, 1);
    put_le16(header + 186, 24);
    memcpy(header + 188, "MJPG", 4);
    put_le32(header + 192, muxer->largest_frame);

    memcpy(header + 212, "LIST", 4);
    put_le32(header + 216, 4 + muxer->movi_bytes);
    memcpy(header + AVI_MOVI_TYPE_OFFSET, "movi", 4);
    return ESP_OK;
}

static void put_le16(uint8_t *output, uint16_t value)
{
    for (size_t i = 0; i < sizeof(value); ++i) {
        output[i] = (uint8_t)(value >> (i * 8));
    }
}

static void put_le32(uint8_t *output, uint32_t value)
{
    for (size_t i = 0; i < sizeof(value); ++i) {
        output[i] = (uint8_t)(value >> (i * 8));
    }
}
