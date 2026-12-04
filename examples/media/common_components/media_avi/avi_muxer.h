/**
 * @file avi_muxer.h
 * @author Wireless-Tag
 * @brief 将完整的 JPEG 帧封装成 MJPEG AVI 字节流。
 * @version 0.1
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_AVI_MUXER_H
#define WT_MEDIA_AVI_MUXER_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>
#include <stdint.h>

#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief AVI 初始头部和最终头部的长度，单位为字节。
 */
#define MEDIA_AVI_HEADER_SIZE 224U

/**
 * @brief 每帧 JPEG 占用的额外字节数上限，包含块头和补齐字节。
 */
#define MEDIA_AVI_CHUNK_OVERHEAD 9U

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方提供的 AVI 索引数组中的一帧记录。
 */
typedef struct {
    /**
     * @brief 帧块头相对于 movi 类型字段的偏移，单位为字节。
     */
    uint32_t offset;

    /**
     * @brief JPEG 数据的字节数，块头和补齐字节单独计算。
     */
    uint32_t length;
} media_avi_index_t;

/**
 * @brief 由调用方持有的 MJPEG AVI 封装器，包含配置、统计和运行状态。
 * @note 首次使用前填写配置并将其余字段清零。每次打开节点时，
 *       封装器都会重置运行状态和统计。
 */
typedef struct {
    /**
     * @brief 视频宽度，单位为像素，范围为 1 到 INT16_MAX。
     */
    uint32_t width;

    /**
     * @brief 视频高度，单位为像素，范围为 1 到 INT16_MAX。
     */
    uint32_t height;

    /**
     * @brief 视频不足两帧时使用的播放帧率，范围为 1 到 1000 FPS。
     */
    uint32_t nominal_fps;

    /**
     * @brief 节点打开期间借用的帧索引数组，由调用方持有。
     */
    media_avi_index_t *index;

    /**
     * @brief 索引数组的条目数，也是每段视频容纳的最大帧数。
     */
    uint32_t index_capacity;

    /**
     * @brief 节点打开期间借用的块缓冲区，由调用方持有。
     *        该缓冲区须与索引数组和上游 JPEG 缓冲区各自独立。
     */
    uint8_t *chunk_buffer;

    /**
     * @brief 块缓冲区容量，单位为字节，至少为 16 字节。
     *        同时应能容纳最大 JPEG 帧和 MEDIA_AVI_CHUNK_OVERHEAD 字节的额外开销。
     */
    size_t chunk_capacity;

    /**
     * @brief 当前或最近一段视频已接收的 JPEG 帧数。
     */
    uint32_t frames;

    /**
     * @brief 已接收的 JPEG 数据总字节数，块头和补齐字节单独计算。
     */
    uint32_t bytes;

    /**
     * @brief 接收首帧的时间，单位为微秒，frames 大于 0 时有效。
     */
    int64_t first_timestamp_us;

    /**
     * @brief 接收最近一帧的时间，单位为微秒，frames 大于 0 时有效。
     */
    int64_t last_timestamp_us;

    /**
     * @brief 封装器存放初始头部或最终头部的缓冲区。
     */
    uint8_t header[MEDIA_AVI_HEADER_SIZE];

    /**
     * @brief movi 列表内各帧块的总字节数，包含帧块头和补齐字节。
     */
    uint32_t movi_bytes;

    /**
     * @brief 已接收的最大 JPEG 帧的有效数据长度，单位为字节。
     */
    uint32_t largest_frame;

    /**
     * @brief 下次 pull 可输出的完整帧块长度，单位为字节。没有待输出块时为 0。
     */
    size_t pending_chunk_size;

    /**
     * @brief 输入结束后已输出的帧索引条目数。
     */
    uint32_t index_position;

    /**
     * @brief 由封装器维护的内部流状态。
     */
    unsigned state;
} media_avi_muxer_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 生成用于输出 MJPEG AVI 字节流的处理节点描述。
 *
 * 节点依次输出初始头部、帧块和索引。结束源节点输入后，继续推进管线，
 * 直到返回 WT_PIPELINE_STEP_END，再获取最终头部。
 *
 * @param[in,out] muxer 已配置的封装器，由调用方持有，借用至管线反初始化完成。
 * @return 流式处理节点描述。muxer 为 NULL 时返回零初始化的描述。
 */
wt_pipeline_processor_t media_avi_muxer_node(media_avi_muxer_t *muxer);

/**
 * @brief 借用最终头部，用于回写到字节流的起始位置。
 * @param[in] muxer 管线已正常运行至 WT_PIPELINE_STEP_END 时使用的封装器。
 * @param[out] header 最终头部的数据视图，有效期至封装节点关闭。
 * @retval ESP_OK 最终头部已生成并可读取。
 * @retval ESP_ERR_INVALID_ARG 参数为 NULL。
 * @retval ESP_ERR_INVALID_STATE 封装器尚未排空或已经关闭。
 */
esp_err_t media_avi_muxer_get_header(const media_avi_muxer_t *muxer, wt_pipeline_data_t *header);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_MEDIA_AVI_MUXER_H
