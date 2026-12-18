/**
 * @file h264_encoder.c
 * @author Wireless-Tag
 * @brief 使用 ESP32-P4 硬件把 OUYY/EVYY 图像编码成 Annex B 访问单元。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "h264_encoder.h"

#include <string.h>

#include "esp_h264_enc_single_hw.h"

/* ==================== [Defines] =========================================== */

#define H264_DMA_ALIGNMENT 128U
#define H264_MACROBLOCK_SIZE 16U
#define H264_MIN_DIMENSION 80U
#define H264_MAX_WIDTH 1920U
#define H264_MAX_HEIGHT 2032U
#define H264_SPS_MAX_BYTES 64U
#define H264_TIMING_VUI_BITS 74U

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t driver_error(esp_h264_err_t status);
static bool set_stream_vui(wt_pipeline_data_t *unit, unsigned fps);
static size_t padded_input_size(const media_h264_encoder_t *encoder);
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

/* ==================== [Global Functions] =================================== */

esp_err_t media_h264_encoder_open(media_h264_encoder_t *encoder)
{
    if (encoder == NULL || encoder->output_buffer == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (encoder->handle != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* 紧密排列的 OUYY/EVYY 跨度必须与硬件实际读取的整宏块宽度相同。 */
    if (encoder->width < H264_MIN_DIMENSION || encoder->width > H264_MAX_WIDTH ||
            encoder->width % H264_MACROBLOCK_SIZE != 0 || encoder->height < H264_MIN_DIMENSION ||
            encoder->height > H264_MAX_HEIGHT || encoder->height % 2 != 0 ||
            encoder->fps == 0 || encoder->fps > UINT8_MAX || encoder->bitrate == 0 ||
            (uintptr_t)encoder->output_buffer % H264_DMA_ALIGNMENT != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (encoder->input_storage_bytes < padded_input_size(encoder) || encoder->output_capacity <= H264_DMA_ALIGNMENT ||
            encoder->output_capacity % H264_DMA_ALIGNMENT != 0 ||
            encoder->output_capacity != (uint32_t)encoder->output_capacity) {
        return ESP_ERR_INVALID_SIZE;
    }

    const esp_h264_enc_cfg_hw_t config = {
        .pic_type = ESP_H264_RAW_FMT_O_UYY_E_VYY,
        .res = { .width = encoder->width, .height = encoder->height },
        .gop = encoder->fps,
        .fps = encoder->fps,
        .rc = { .bitrate = encoder->bitrate, .qp_min = 18, .qp_max = 46 },
    };
    esp_err_t err = driver_error(esp_h264_enc_hw_new(&config, &encoder->handle));
    if (err != ESP_OK) {
        return err;
    }
    err = driver_error(esp_h264_enc_open(encoder->handle));
    if (err != ESP_OK) {
        esp_err_t cleanup = media_h264_encoder_close(encoder);
        return cleanup == ESP_OK ? err : cleanup;
    }
    encoder->opened = true;
    return ESP_OK;
}

esp_err_t media_h264_encoder_close(media_h264_encoder_t *encoder)
{
    if (encoder == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (encoder->handle == NULL) {
        return ESP_OK;
    }
    if (encoder->opened) {
        esp_err_t err = driver_error(esp_h264_enc_close(encoder->handle));
        if (err != ESP_OK) {
            return err;
        }
        encoder->opened = false;
    }
    esp_err_t err = driver_error(esp_h264_enc_del(encoder->handle));
    if (err == ESP_OK) {
        encoder->handle = NULL;
        reset_stream(encoder);
    }
    return err;
}

wt_pipeline_processor_t media_h264_encoder_node(media_h264_encoder_t *encoder)
{
    if (encoder == NULL) {
        return (wt_pipeline_processor_t){0};
    }
    return (wt_pipeline_processor_t){
        .node = { .context = encoder, .open = start_stream, .close = reset_stream },
        .stream = &s_stream_ops,
    };
}

/* ==================== [Static Functions] ================================== */

static esp_err_t driver_error(esp_h264_err_t status)
{
    switch (status) {
    case ESP_H264_ERR_OK:          return ESP_OK;
    case ESP_H264_ERR_ARG:         return ESP_ERR_INVALID_ARG;
    case ESP_H264_ERR_MEM:         return ESP_ERR_NO_MEM;
    case ESP_H264_ERR_UNSUPPORTED: return ESP_ERR_NOT_SUPPORTED;
    case ESP_H264_ERR_TIMEOUT:     return ESP_ERR_TIMEOUT;
    case ESP_H264_ERR_OVERFLOW:    return ESP_ERR_INVALID_SIZE;
    default:                       return ESP_FAIL;
    }
}

static size_t padded_input_size(const media_h264_encoder_t *encoder)
{
    const size_t padded_height = (encoder->height + H264_MACROBLOCK_SIZE - 1) & ~(H264_MACROBLOCK_SIZE - 1);
    return encoder->width * padded_height * 3 / 2;
}

static esp_err_t start_stream(void *context)
{
    media_h264_encoder_t *encoder = context;
    if (!encoder->opened) {
        return ESP_ERR_INVALID_STATE;
    }

    /* 再次录制时，首个访问单元必须能独立解码。驱动会把 SPS/PPS 放在 IDR 之前。 */
    esp_h264_enc_param_hw_handle_t params = NULL;
    esp_err_t err = driver_error(esp_h264_enc_hw_get_param_hd(encoder->handle, &params));
    if (err != ESP_OK) {
        return err;
    }
    reset_stream(encoder);
    return driver_error(esp_h264_enc_force_idr(&params->base));
}

static esp_err_t reset_stream(void *context)
{
    media_h264_encoder_t *encoder = context;
    encoder->pending_output = (wt_pipeline_data_t){0};
    encoder->input_finished = false;
    return ESP_OK;
}

static esp_err_t push_frame(void *context, const wt_pipeline_data_t *input)
{
    media_h264_encoder_t *encoder = context;
    if (!encoder->opened || encoder->input_finished || encoder->pending_output.data != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (input == NULL || input->data == NULL || (uintptr_t)input->data % H264_DMA_ALIGNMENT != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (input->size != (size_t)encoder->width * encoder->height * 3 / 2) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* 接口的原始指针类型为可写；编码 DMA 仅读取调用方提供的整宏块存储。 */
    esp_h264_enc_in_frame_t in = {
        .raw_data = { .buffer = (uint8_t *)input->data, .len = padded_input_size(encoder) },
    };
    esp_h264_enc_out_frame_t out = {
        /* 参数集可能增长，在 DMA 缓冲前留一条缓存行；PPS 和整帧切片始终原地保留。 */
        .raw_data = { .buffer = encoder->output_buffer + H264_DMA_ALIGNMENT,
                      .len = encoder->output_capacity - H264_DMA_ALIGNMENT },
    };
    esp_err_t err = driver_error(esp_h264_enc_process(encoder->handle, &in, &out));
    if (err != ESP_OK) {
        return err;
    }
    if (out.length == 0 || out.length > out.raw_data.len) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* 编码时已消费完原始帧，先让管线归还 CSI，再交给可能等待的写卡或网页节点。 */
    wt_pipeline_data_t unit = { .data = out.raw_data.buffer, .size = out.length };
    if (out.frame_type == ESP_H264_FRAME_TYPE_IDR && !set_stream_vui(&unit, encoder->fps)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    encoder->pending_output = unit;
    return ESP_OK;
}

static esp_err_t pull_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_stream_result_t *result)
{
    media_h264_encoder_t *encoder = context;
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
    media_h264_encoder_t *encoder = context;
    encoder->input_finished = true;
    return ESP_OK;
}

/* 游标单位为位。SPS 的解析范围及待写入长度在进入读写函数前统一检查。 */
static uint32_t read_bits(const uint8_t *buffer, size_t *position, unsigned count)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < count; ++i) {
        size_t bit = (*position)++;
        value = (value << 1) | ((buffer[bit / 8] >> (7 - bit % 8)) & 1);
    }
    return value;
}

static void write_bits(uint8_t *buffer, size_t *position, uint32_t value, unsigned count)
{
    for (unsigned i = count; i > 0; --i) {
        size_t bit = (*position)++;
        uint8_t mask = 1U << (7 - bit % 8);
        if ((value >> (i - 1)) & 1) {
            buffer[bit / 8] |= mask;
        } else {
            buffer[bit / 8] &= ~mask;
        }
    }
}

static void write_ue(uint8_t *buffer, size_t *position, uint32_t value)
{
    const uint32_t code = value + 1;
    const unsigned significant = 32U - __builtin_clz(code);
    write_bits(buffer, position, code, 2 * significant - 1);
}

static bool set_stream_vui(wt_pipeline_data_t *unit, unsigned fps)
{
    /* esp_h264 1.4.1 的每个 IDR 以 SPS、PPS 开头；按固定版本验证已有 VUI，
     * 保留 profile、级别、画幅及裁剪位。只处理数十字节的 SPS，一个 GOP 一次。 */
    uint8_t *au = (uint8_t *)unit->data;
    const uint8_t sps_header[] = { 0, 0, 0, 1, 0x67 };
    const uint8_t pps_header[] = { 0, 0, 0, 1, 0x68 };
    if (unit->size < sizeof(sps_header) || memcmp(au, sps_header, sizeof(sps_header)) != 0) {
        return false;
    }
    size_t pps = sizeof(sps_header);
    while (pps < H264_SPS_MAX_BYTES && pps + sizeof(pps_header) <= unit->size &&
            memcmp(au + pps, pps_header, sizeof(pps_header)) != 0) {
        ++pps;
    }
    if (pps >= H264_SPS_MAX_BYTES || pps + sizeof(pps_header) > unit->size) {
        return false;
    }

    /* Annex B 的防伪起始码字节不计入 SPS 位偏移。 */
    uint8_t rbsp[H264_SPS_MAX_BYTES + 16] = {0};
    size_t count = 0;
    unsigned zeros = 0;
    for (size_t i = sizeof(sps_header); i < pps; ++i) {
        const uint8_t byte = au[i];
        if (zeros == 2 && byte == 3) {
            zeros = 0;
            continue;
        }
        rbsp[count++] = byte;
        zeros = byte == 0 ? zeros + 1 : 0;
    }
    if (count < 16 || rbsp[0] != 66 || rbsp[1] != 0xc0 || rbsp[count - 1] == 0) {
        return false;
    }

    /* 从 rbsp_stop_one_bit 往前数，官方仅含 timing_info 的 VUI 恰好 74 位。
     * 先核对完整结构和帧率，遇到其他格式就拒绝，以免改写错误的语法元素。 */
    size_t stop = count * 8 - 1U - (unsigned)__builtin_ctz((unsigned)rbsp[count - 1]);
    size_t start = stop - H264_TIMING_VUI_BITS;
    size_t bit = start - 1;
    if (read_bits(rbsp, &bit, 1) != 1 || read_bits(rbsp, &bit, 5) != 1 ||
            read_bits(rbsp, &bit, 32) != 1 || read_bits(rbsp, &bit, 32) != fps * 2U ||
            read_bits(rbsp, &bit, 5) != 0x10) {
        return false;
    }

    bit = start;
    write_bits(rbsp, &bit, 1, 3);       /* 无宽高比、无 overscan，有 video_signal_type。 */
    write_bits(rbsp, &bit, 5, 3);       /* 未指定模拟视频制式。 */
    write_bits(rbsp, &bit, 1, 1);       /* 全范围 YUV。 */
    write_bits(rbsp, &bit, 1, 1);       /* 存在颜色描述。 */
    write_bits(rbsp, &bit, 2, 8);       /* 色原及传输特性由源决定。 */
    write_bits(rbsp, &bit, 2, 8);
    write_bits(rbsp, &bit, 6, 8);       /* BT.601 矩阵。 */
    write_bits(rbsp, &bit, 1, 2);       /* 无 chroma_loc，有 timing_info。 */
    write_bits(rbsp, &bit, 1, 32);
    write_bits(rbsp, &bit, fps * 2U, 32);
    write_bits(rbsp, &bit, 1, 1);       /* 固定帧率。 */
    write_bits(rbsp, &bit, 1, 4);       /* 无 HRD/pic_struct，有 bitstream_restriction。 */
    write_bits(rbsp, &bit, 1, 1);       /* 允许边界外运动矢量。 */
    write_ue(rbsp, &bit, 0);            /* max_bytes_per_pic_denom */
    write_ue(rbsp, &bit, 0);            /* max_bits_per_mb_denom */
    write_ue(rbsp, &bit, 16);           /* 水平/垂直运动矢量上限。 */
    write_ue(rbsp, &bit, 16);
    write_ue(rbsp, &bit, 0);            /* I/P 编码顺序即显示顺序。 */
    write_ue(rbsp, &bit, 1);            /* 硬件仅引用前一帧。 */
    write_bits(rbsp, &bit, 1, 1);
    write_bits(rbsp, &bit, 0, (8 - bit % 8) % 8);

    /* 向前利用预留空间重建 EBSP，右边界与原 PPS 的起点完全重合。 */
    uint8_t patched[H264_DMA_ALIGNMENT];
    size_t length = sizeof(sps_header);
    memcpy(patched, sps_header, length);
    zeros = 0;
    for (size_t i = 0; i < bit / 8; ++i) {
        const uint8_t byte = rbsp[i];
        if (zeros == 2 && byte <= 3) {
            patched[length++] = 3;
            zeros = 0;
        }
        patched[length++] = byte;
        zeros = byte == 0 ? zeros + 1 : 0;
    }
    uint8_t *head = au + pps - length;
    memcpy(head, patched, length);
    unit->data = head;
    unit->size = unit->size - pps + length;
    return true;
}
