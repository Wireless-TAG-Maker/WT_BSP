/**
 * @file fmp4_muxer.c
 * @author Wireless-Tag
 * @brief 建立 H.264 视频轨，按访问单元生成 fMP4 分片。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "fmp4_muxer.h"

#include "esp_timer.h"
#include "imx_fmp4.h"

/* ==================== [Defines] =========================================== */

#define TRACK_TIMESCALE 90000U
#define US_PER_SECOND 1000000U
#define FRAME_GAP_US 100000

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t open_track(void *context);
static esp_err_t process_frame(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output);
static bool is_idr_picture(const uint8_t *data, size_t size);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

wt_pipeline_processor_t media_fmp4_muxer_node(media_fmp4_muxer_t *muxer)
{
    if (muxer == NULL) {
        return (wt_pipeline_processor_t){0};
    }
    return (wt_pipeline_processor_t){
        .node = { .context = muxer, .open = open_track },
        .process = process_frame,
    };
}

bool media_fmp4_describe(void *context, const uint8_t **init, size_t *init_size, const char **codec)
{
    const media_fmp4_muxer_t *muxer = context;
    if (muxer == NULL || init == NULL || init_size == NULL || codec == NULL || !muxer->random_access) {
        return false;
    }
    *init = muxer->init_segment;
    *init_size = muxer->init_size;
    *codec = muxer->codec;
    return true;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t open_track(void *context)
{
    media_fmp4_muxer_t *muxer = context;
    if (muxer->width == 0 || muxer->height == 0 || muxer->fps == 0 || muxer->packet == NULL ||
            muxer->packet_capacity < IMX_FMP4_FRAG_OVERHEAD) {
        return ESP_ERR_INVALID_ARG;
    }
    muxer->sequence = 1;
    muxer->decode_time = 0;
    muxer->previous_us = -1;
    muxer->init_size = 0;
    muxer->random_access = false;
    return ESP_OK;
}

static esp_err_t process_frame(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output)
{
    media_fmp4_muxer_t *muxer = context;
    if (input == NULL || input->data == NULL || input->size == 0 || output == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* 异步输入使用编码端记录的时刻，避免把队列等待时间写入媒体时间轴。 */
    const int64_t now = muxer->input_time_us != NULL ? *muxer->input_time_us : esp_timer_get_time();
    if (now < 0) {
        return ESP_ERR_INVALID_ARG;
    }
    muxer->random_access = false;
    if (is_idr_picture(input->data, input->size)) {
        imx_fmp4_cfg_t config = {
            .width = muxer->width, .height = muxer->height,
            .timescale = TRACK_TIMESCALE, .full_range_bt601 = muxer->full_range_bt601,
        };
        /* 每个可起播分片都配套同一访问单元的参数集。 */
        if (imx_fmp4_find_param_sets(input->data, input->size, &config.sps, &config.sps_len,
                                     &config.pps, &config.pps_len)) {
            muxer->init_size = imx_fmp4_init_segment(&config, muxer->init_segment, sizeof(muxer->init_segment));
            if (muxer->init_size == 0) {
                return ESP_ERR_INVALID_SIZE;
            }
            imx_fmp4_codec_string(config.sps, config.sps_len, muxer->codec, sizeof(muxer->codec));
            muxer->random_access = true;
        }
    }
    if (muxer->init_size == 0) {
        *output = (wt_pipeline_data_t){0};
        return ESP_OK;
    }

    /* 正常帧跟随生产时刻。采集有长间断时，从下个样本恢复标称帧间隔。 */
    uint32_t duration = TRACK_TIMESCALE / muxer->fps;
    const int64_t interval = muxer->previous_us >= 0 ? now - muxer->previous_us : 0;
    if (interval > 0 && interval < FRAME_GAP_US) {
        duration = (uint32_t)((interval * TRACK_TIMESCALE + US_PER_SECOND / 2) / US_PER_SECOND);
        if (duration == 0) {
            duration = 1;
        }
    }
    const size_t size = imx_fmp4_fragment(input->data, input->size, muxer->sequence, muxer->decode_time,
                                          duration, muxer->packet, muxer->packet_capacity);
    if (size == 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    ++muxer->sequence;
    muxer->decode_time += duration;
    muxer->previous_us = now;
    *output = (wt_pipeline_data_t){ .data = muxer->packet, .size = size };
    return ESP_OK;
}

static bool is_idr_picture(const uint8_t *data, size_t size)
{
    /* 一个访问单元内各切片属于同一幅画面。板载编码器的预测帧直接以
     * 非 IDR 切片开始，识别起始码后即可跳过整帧扫描。AUD、SPS、SEI
     * 等位于首部时，仍交由 Annex B 解析器查找后续切片。 */
    if (size >= 4 && data[0] == 0 && data[1] == 0) {
        const size_t marker = data[2] == 0 ? 3 : 2;
        if (marker + 1 < size && data[marker] == 1 && (data[marker + 1] & 0x1f) == 1) {
            return false;
        }
    }
    return imx_fmp4_is_idr(data, size);
}
