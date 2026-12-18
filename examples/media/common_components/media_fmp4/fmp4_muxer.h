/**
 * @file fmp4_muxer.h
 * @author Wireless-Tag
 * @brief 将单视频轨的 Annex B H.264 访问单元封装为 fMP4 分片。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef MEDIA_FMP4_MUXER_H
#define MEDIA_FMP4_MUXER_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方静态持有的单视频轨封装器。运行期间保持轨道格式固定。
 *
 * 初始化配置字段，其余字段置零。管线串行处理每个访问单元，输出数据及
 * 对应的解码参数供下游在同一步中借用。可在管线下一次启动时复用本对象。
 */
typedef struct {
    /**
     * @brief 画面可见宽度，单位为像素，须大于零。
     */
    uint16_t width;
    /**
     * @brief 画面可见高度，单位为像素，须大于零。
     */
    uint16_t height;
    /**
     * @brief 标称帧率，单位为帧/秒，须大于零。用于首帧及采集间断后的样本时长。
     */
    uint8_t fps;
    /**
     * @brief 输入采用全范围 BT.601 矩阵时置为 true，以写入对应颜色声明。
     */
    bool full_range_bt601;
    /**
     * @brief 调用方独立提供的静态分片区，与输入分离，保持有效直至管线反初始化。
     */
    uint8_t *packet;
    /**
     * @brief 分片区字节数，应容纳最大的访问单元及 moof、mdat 和 NAL 长度字段。
     */
    size_t packet_capacity;
    /**
     * @brief 从 SPS/PPS 生成的 ftyp 与 moov，供中途开始播放的下游初始化解码器。
     */
    uint8_t init_segment[1024];
    /**
     * @brief 初始化段当前的有效字节数，零表示正在等待带有参数集的关键帧。
     */
    size_t init_size;
    /**
     * @brief SPS 对应的 avc1 标识，包含字符串结束符。
     */
    char codec[12];
    /**
     * @brief 当前输出分片包含带参数集的 IDR，可作为独立起播点。
     */
    bool random_access;
    /**
     * @brief 下一个 moof 的序号，从 1 开始。
     */
    uint32_t sequence;
    /**
     * @brief 下一个样本的解码时间，以 90 kHz 轨道时钟计数。
     */
    uint64_t decode_time;
    /**
     * @brief 前一个已封装访问单元的单调时刻，单位为微秒；轨道尚无样本时为 -1。
     */
    int64_t previous_us;
    /**
     * @brief 可选的当前访问单元生产时间，单位为微秒，采用从零开始的单调时钟。
     *
     * 调用方持有该变量直到节点停止，由消费任务在取得每帧时更新，并在
     * 本次处理期间保持有效。置为 NULL 时，封装器在处理帧时读取系统时钟。
     */
    const int64_t *input_time_us;
} media_fmp4_muxer_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 创建将 H.264 访问单元封装成独立 moof/mdat 分片的处理节点。
 *
 * 首个带 SPS/PPS 的 IDR 建立轨道。节点沿用无 B 帧的输入解码顺序，
 * 对后续每个访问单元输出一个分片。需要从输出流中途起播的下游同时使用
 * media_fmp4_describe()，在可独立起播的分片之前发送初始化段。
 *
 * @param[in,out] muxer 已配置的静态对象。管线在整个运行期间借用该对象及分片区。
 * @return 处理节点描述符。muxer 为空时返回零初始化描述符。
 */
wt_pipeline_processor_t media_fmp4_muxer_node(media_fmp4_muxer_t *muxer);

/**
 * @brief 查询当前分片是否可独立起播，并返回配套初始化段和 avc1 标识。
 *
 * 由下游在同一管线步骤消费分片时同步调用。异步使用者应在本步返回前复制所需数据。
 *
 * @param[in] context 上游的 media_fmp4_muxer_t 对象。
 * @param[out] init 成功时借用的 ftyp/moov 字节，当前步骤内有效。
 * @param[out] init_size 成功时得到初始化段字节数。
 * @param[out] codec 成功时借用的以零结尾的 avc1 标识，当前步骤内有效。
 * @return 当前分片可独立起播且各参数有效时为 true，其余情况为 false。
 */
bool media_fmp4_describe(void *context, const uint8_t **init, size_t *init_size, const char **codec);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif /* MEDIA_FMP4_MUXER_H */
