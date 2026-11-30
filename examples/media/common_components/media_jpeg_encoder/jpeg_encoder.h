/**
 * @file jpeg_encoder.h
 * @author Wireless-Tag
 * @brief 为媒体管线提供紧凑排列的 UYVY 帧到 JPEG 的硬件编码。
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 *
 */

#ifndef MEDIA_JPEG_ENCODER_H
#define MEDIA_JPEG_ENCODER_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/jpeg_encode.h"
#include "esp_err.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 由调用方持有的 JPEG 编码节点状态和配置。
 *
 * 打开前将句柄初始化为 NULL，并填好配置。
 * 调用方应串行访问对象，并保持配置和缓冲区有效，直至成功关闭。
 */
typedef struct {
    /**
     * @brief 打开后由本对象持有的硬件编码器句柄。
     */
    jpeg_encoder_handle_t handle;

    /**
     * @brief 输入帧宽度，单位为像素，须大于 0。
     */
    unsigned width;

    /**
     * @brief 输入帧高度，单位为像素，须大于 0。
     */
    unsigned height;

    /**
     * @brief JPEG 质量上限，取值为 1 到 100。
     */
    unsigned quality;

    /**
     * @brief JPEG 大小目标，单位为字节，通过调整后续帧的质量逐步接近。
     *        设为 0 时使用固定质量，非零目标值不得超过 output_capacity。
     */
    size_t target_frame_bytes;

    /**
     * @brief 单帧硬件编码超时，单位为毫秒。取正值，或设为 -1 表示无限等待。
     */
    int timeout_ms;

    /**
     * @brief 调用方持有的 DMA 输出缓冲区，起始地址须按 128 字节对齐。
     */
    uint8_t *output_buffer;

    /**
     * @brief 输出缓冲区容量，至少 1024 字节，且须为 128 字节的整数倍。
     */
    size_t output_capacity;

    /**
     * @brief 下一帧的编码质量，由管线节点维护。
     */
    unsigned active_quality;

    /**
     * @brief 待交给下游的 JPEG 数据视图，由管线节点维护。
     */
    wt_pipeline_data_t pending_output;

    /**
     * @brief 输入是否结束，由管线节点维护。
     */
    bool input_finished;
} media_jpeg_encoder_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 打开硬件编码器，将紧凑排列的 UYVY 输入编码为采用 YUV422 采样的 JPEG。
 *
 * @param[in,out] context 调用方持有的 media_jpeg_encoder_t，须预先将句柄设为 NULL 并填好配置。
 * @retval ESP_OK 成功打开编码器。
 * @retval ESP_ERR_INVALID_ARG 对象、图像尺寸、质量、超时或输出缓冲区对齐无效。
 * @retval ESP_ERR_INVALID_SIZE 图像尺寸、输出容量或目标帧大小不符合要求。
 * @retval ESP_ERR_INVALID_STATE 编码器已打开。
 * @return 打开硬件编码器时 ESP-IDF JPEG 驱动返回的其他错误。
 */
esp_err_t media_jpeg_encoder_open(void *context);

/**
 * @brief 关闭硬件编码器，保留调用方填写的配置。
 *
 * @param[in,out] context 调用方持有的 media_jpeg_encoder_t。关闭失败时保留句柄以便重试。
 * @retval ESP_OK 编码器成功关闭或此前已关闭。
 * @retval ESP_ERR_INVALID_ARG 对象指针为 NULL。
 * @return 关闭硬件编码器时 ESP-IDF JPEG 驱动返回的其他错误。
 */
esp_err_t media_jpeg_encoder_close(void *context);

/**
 * @brief 为已打开的硬件 JPEG 编码器构建处理节点。
 *
 * 输入是可供 DMA 访问且对齐的 UYVY 帧，大小为宽 × 高 × 2 字节。
 * 节点同步编码整帧，管线可先归还源帧，再向下游传递 JPEG 数据视图。
 * 该视图指向编码器配置的输出缓冲区，在下游处理期间保持有效。
 * 启动节点时重置编码质量和缓冲状态。应用在启动管线前打开硬件编码器，
 * 并在管线停止后关闭它。
 *
 * @param[in,out] encoder 调用方持有的编码器，管线使用节点期间借用此对象。
 * @return 处理节点描述符。@p encoder 为 NULL 时返回空描述符。
 */
wt_pipeline_processor_t media_jpeg_encoder_node(media_jpeg_encoder_t *encoder);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // MEDIA_JPEG_ENCODER_H
