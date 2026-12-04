/**
 * @file h264_encoder.h
 * @author Wireless-Tag
 * @brief 将 P4 原生 OUYY/EVYY 图像编码为可供媒体管线借用的 H.264 字节流。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef MEDIA_H264_ENCODER_H
#define MEDIA_H264_ENCODER_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_h264_enc_single.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 单条管线使用的硬件 H.264 编码器。
 *
 * 调用方静态分配并清零对象，填写配置后打开。对象、配置及其缓冲区在成功
 * 关闭前保持有效。硬件生命周期和管线运行均由调用方串行管理。
 */
typedef struct {
    /**
     * @brief 可见图像宽度，单位为像素，80 到 1920，须为 16 的倍数。
     */
    unsigned width;
    /**
     * @brief 可见图像高度，单位为像素，80 到 2032，须为偶数。
     */
    unsigned height;
    /**
     * @brief 标称每秒帧数，1 到 255。关键帧间隔等于此帧数。
     */
    unsigned fps;
    /**
     * @brief 目标码率，单位为 bit/s，须大于零。
     */
    uint32_t bitrate;
    /**
     * @brief 每块输入缓冲区保证可读的实际容量，单位为字节。
     *
     * 硬件按 16 行宏块读取，须为每块对齐的输入分配至少
     * width × 向上对齐到 16 的 height × 3 / 2 字节。所有尾行应由拥有缓冲的
     * 调用方在采集前初始化，编码器仅读取这些字节。可见高度写入 SPS 裁剪信息。
     */
    size_t input_storage_bytes;
    /**
     * @brief 调用方提供的 DMA 编码输出，起始地址按 128 字节对齐，独立于输入。
     */
    uint8_t *output_buffer;
    /**
     * @brief 编码输出容量，单位为字节，须为 128 的整数倍，扣除 128 字节参数集预留后应能容纳最大的访问单元。
     */
    size_t output_capacity;
    /**
     * @brief 由节点管理的编码器句柄，首次打开前为 NULL。
     */
    esp_h264_enc_handle_t handle;
    /**
     * @brief 硬件已打开，关闭失败时用于重试释放。
     */
    bool opened;
    /**
     * @brief 等待交给下游的 Annex B 数据视图，借用 output_buffer。
     */
    wt_pipeline_data_t pending_output;
    /**
     * @brief 管线已报告输入结束，等待提交最后一帧。
     */
    bool input_finished;
} media_h264_encoder_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 为调用方持有的静态对象创建并打开 P4 硬件编码器。
 * @param[in,out] encoder 已填写尺寸、帧率、码率与缓冲区配置的对象。
 * @retval ESP_OK 硬件已就绪，可以交给管线。
 * @retval ESP_ERR_INVALID_ARG 对象、图像格式、帧率、码率或缓冲区地址无效。
 * @retval ESP_ERR_INVALID_SIZE 缓冲区容量不符合 DMA 约束。
 * @retval ESP_ERR_INVALID_STATE 对象已经持有硬件句柄。
 * @return 官方编码器错误映射的 ESP_ERR_NO_MEM、ESP_ERR_NOT_SUPPORTED 或 ESP_FAIL。
 *         若打开后的回滚失败，调用方可用 close 重试释放。
 */
esp_err_t media_h264_encoder_open(media_h264_encoder_t *encoder);

/**
 * @brief 在管线停止后关闭并释放硬件编码器，保留调用方配置和缓冲区。
 * @param[in,out] encoder 调用方持有的对象；清理失败时保留仍待清理的句柄。
 * @retval ESP_OK 已释放，也适用于已经关闭的对象。
 * @retval ESP_ERR_INVALID_ARG 对象为空或驱动拒绝该句柄。
 * @return 底层清理错误映射的 ESP_ERR_NOT_SUPPORTED 或 ESP_FAIL。
 */
esp_err_t media_h264_encoder_close(media_h264_encoder_t *encoder);

/**
 * @brief 为已打开的编码器生成处理节点，每个输入帧产生一个 Annex B 访问单元。
 *
 * 源提供紧密排列、全范围 BT.601 的 OUYY/EVYY YUV420 数据，地址按 128 字节对齐。
 * 视图长度是可见图像的 width × height × 3 / 2 字节，底层存储还须满足
 * input_storage_bytes 契约。编码完成后管线归还源帧，下游在回调期间借用
 * 输出字节。SPS 声明输入的色彩范围、转换矩阵和零重排；每次启动管线从包含 SPS、
 * PPS 的 IDR 开始，适合录制新文件。
 *
 * @param[in,out] encoder 运行期间由单条管线借用的静态编码器对象。
 * @return 处理节点描述，encoder 为空时返回空描述。
 */
wt_pipeline_processor_t media_h264_encoder_node(media_h264_encoder_t *encoder);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* MEDIA_H264_ENCODER_H */
