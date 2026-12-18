/**
 * @file imx_fmp4.h
 * @brief 将一帧 Annex B H.264 包装为浏览器可追加的 fMP4 分片。
 *
 * SPDX-FileCopyrightText: 2026 esp_cam_sensor_imx contributors
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef IMX_FMP4_H
#define IMX_FMP4_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief 板载编码器常见 SPS、PPS 的初始化段建议容量，单位为字节。
 */
#define IMX_FMP4_INIT_MAX 1024

/**
 * @brief 板载单切片编码器每帧封装的建议额外容量，单位为字节。
 */
#define IMX_FMP4_FRAG_OVERHEAD 256

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 单条 H.264 视频轨的初始化参数。参数集由调用方持有至初始化段写入完毕。
 */
typedef struct {
    /**
     * @brief 可见宽度，单位为像素，范围为 1 至 65535。
     */
    uint32_t width;
    /**
     * @brief 可见高度，单位为像素，范围为 1 至 65535。
     */
    uint32_t height;
    /**
     * @brief 每秒时间戳刻度数，须大于零。
     */
    uint32_t timescale;
    /**
     * @brief SPS 的 NAL 头及载荷，不含 Annex B 起始码。
     */
    const uint8_t *sps;
    /**
     * @brief SPS 长度，单位为字节。
     */
    size_t sps_len;
    /**
     * @brief PPS 的 NAL 头及载荷，不含 Annex B 起始码。
     */
    const uint8_t *pps;
    /**
     * @brief PPS 长度，单位为字节。
     */
    size_t pps_len;
    /**
     * @brief 输入使用全范围 BT.601 矩阵时，写入对应的 nclx 颜色声明。
     */
    bool full_range_bt601;
} imx_fmp4_cfg_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 检查一个访问单元是否携带 IDR 图像切片。
 * @param[in] annexb 含起始码的借用帧数据。
 * @param[in] len 数据长度，单位为字节。
 * @return 找到 IDR 时为 true，空输入或其他帧返回 false。
 */
bool imx_fmp4_is_idr(const uint8_t *annexb, size_t len);

/**
 * @brief 从同一访问单元中定位可写入 avcC 的 SPS 和 PPS。
 * @param[in] annexb 借用的 Annex B 帧。返回的视图与此缓冲区同寿命。
 * @param[in] len 数据长度，单位为字节。
 * @param[out] sps 成功时指向 SPS 的 NAL 头。
 * @param[out] sps_len 成功时得到去除起始码的 SPS 字节数。
 * @param[out] pps 成功时指向 PPS 的 NAL 头。
 * @param[out] pps_len 成功时得到去除起始码的 PPS 字节数。
 * @return 两个参数集均存在且长度适用时返回 true，否则返回 false。
 */
bool imx_fmp4_find_param_sets(const uint8_t *annexb, size_t len,
                              const uint8_t **sps, size_t *sps_len,
                              const uint8_t **pps, size_t *pps_len);

/**
 * @brief 从 SPS 的 profile、约束位和 level 生成浏览器所需的 avc1 标识。
 * @param[in] sps 借用的 SPS，起始于 NAL 头。
 * @param[in] sps_len SPS 字节数。
 * @param[out] buf 接收字符串的调用方缓冲区。
 * @param[in] buf_len 缓冲区字节数，至少 12 字节可容纳完整标识和结束符。
 * @return 无返回值。输入无效且缓冲区可写时生成空字符串。
 */
void imx_fmp4_codec_string(const uint8_t *sps, size_t sps_len, char *buf, size_t buf_len);

/**
 * @brief 写入声明视频轨和编解码参数的 ftyp 与 moov，供每个新客户端启动。
 * @param[in] cfg 借用的轨道配置和参数集。
 * @param[out] out 调用方提供的独立输出缓冲区。
 * @param[in] cap 输出容量，单位为字节。
 * @return 有效输出的字节数。配置无效或空间不足时返回 0。
 */
size_t imx_fmp4_init_segment(const imx_fmp4_cfg_t *cfg, uint8_t *out, size_t cap);

/**
 * @brief 将一幅 H.264 图像写入 moof 与 mdat，NAL 以长度为前缀。
 * @param[in] annexb 单个完整访问单元，在调用期间保持有效。
 * @param[in] len 输入字节数。
 * @param[in] seq 当前会话的分片序号，从 1 开始。
 * @param[in] decode_time 会话起点至当前帧的解码时间，单位为轨道刻度。
 * @param[in] duration 当前样本持续时间，单位为轨道刻度，须大于零。
 * @param[out] out 调用方提供的输出缓冲区，须与输入分开。
 * @param[in] cap 输出容量，单位为字节。
 * @return 有效输出的字节数。输入无效、缺少图像切片或空间不足时返回 0。
 */
size_t imx_fmp4_fragment(const uint8_t *annexb, size_t len, uint32_t seq,
                         uint64_t decode_time, uint32_t duration, uint8_t *out, size_t cap);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif /* IMX_FMP4_H */
