/**
 * @file jpeg_decoder.h
 * @author Wireless-Tag
 * @brief 将一张基线 JPEG 解码为 RGB888，写入下游提供的整帧缓冲。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_JPEG_DECODER_H
#define WT_MEDIA_JPEG_DECODER_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>
#include <stdint.h>

#include "driver/jpeg_decode.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 向下游借用一块可由 JPEG DMA 写入的整帧缓冲。
 * @param[in,out] context 调用方提供的下游上下文，可以为空。
 * @param[out] pixels 成功时写入可覆盖写的、按缓存行对齐的缓冲首地址。
 * @param[out] size 成功时写入该缓冲可用的字节数。
 * @return ESP_OK 表示已获得缓冲，其他错误由解码节点原样返回。
 * @note 缓冲归下游持有。提交成功前允许重复借用同一页，解码失败后由下一帧完整覆盖。
 */
typedef esp_err_t (*media_jpeg_decoder_get_buffer_t)(void *context, void **pixels, size_t *size);

/**
 * @brief JPEG 的固定画面尺寸和 RGB888 输出缓冲提供者。
 */
typedef struct {
    /**
     * @brief 宽度，单位为像素，取 16 的正整数倍，最大 16368。
     */
    uint16_t width;
    /**
     * @brief 高度，单位为像素，取 16 的正整数倍，最大 16368。
     */
    uint16_t height;
    /**
     * @brief 每次解码前调用，取得一块至少可容纳宽 × 高 × 3 字节的输出缓冲。
     */
    media_jpeg_decoder_get_buffer_t get_buffer;
    /**
     * @brief 原样传给 get_buffer 的下游上下文，有效至节点关闭成功。
     */
    void *buffer_context;
} media_jpeg_decoder_config_t;

/**
 * @brief 调用方静态分配并零初始化的节点。各接口串行调用。
 */
typedef struct {
    /**
     * @brief 打开时按值保存的配置，缓冲提供者仍由调用方持有。
     */
    media_jpeg_decoder_config_t config;
    /**
     * @brief 节点持有的 ESP-IDF 解码引擎，关闭成功后清空。
     */
    jpeg_decoder_handle_t handle;
} media_jpeg_decoder_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 校验整帧布局并打开 ESP32-P4 硬件 JPEG 解码器。
 * @param[in,out] node 调用方持有的静态节点，初次打开前清零。
 * @param[in] config 本次调用借用的配置，所引用的下游对象须保持有效至关闭成功。
 * @retval ESP_OK 可以开始逐帧解码。
 * @retval ESP_ERR_INVALID_ARG 指针为空或尺寸超出支持范围。
 * @retval ESP_ERR_INVALID_STATE 节点已经打开。
 * @return ESP-IDF 创建解码引擎时的其他错误。
 */
esp_err_t media_jpeg_decoder_open(media_jpeg_decoder_t *node, const media_jpeg_decoder_config_t *config);

/**
 * @brief 同步解码一帧基线 JPEG，生成按行紧密排列的 RGB888，每像素按 B、G、R 存放。
 * @param[in,out] context 已打开且独占使用的 media_jpeg_decoder_t。
 * @param[in] input 一张完整 JPEG 的只读视图，保持至函数返回。输入与输出须分离且可由 DMA
 *                  访问。默认未启用 Flash 加密时，输入可直接引用嵌入固件的素材。
 * @param[out] output 成功时借用下游缓冲，有效至下游消费完成。失败时不发布部分画面。
 * @retval ESP_OK 已写完整帧，output 的长度为宽 × 高 × 3 字节。
 * @retval ESP_ERR_INVALID_ARG 参数无效、输入和输出重叠或不符合驱动的 DMA 要求。
 * @retval ESP_ERR_INVALID_STATE 节点尚未打开。
 * @retval ESP_ERR_INVALID_SIZE JPEG 长度、画面尺寸、输出容量或实际解码长度不符合要求。
 * @return 下游借用缓冲或 ESP-IDF 解析、解码 JPEG 返回的其他错误。
 */
esp_err_t media_jpeg_decoder_process(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output);

/**
 * @brief 释放硬件解码引擎并清空配置。
 * @param[in,out] node 已停止解码的节点，可重复关闭。
 * @retval ESP_OK 节点已关闭，可用新配置再次打开。
 * @retval ESP_ERR_INVALID_ARG 节点指针为空。
 * @return ESP-IDF 释放引擎时的其他错误，失败时保留句柄供重试。
 */
esp_err_t media_jpeg_decoder_close(media_jpeg_decoder_t *node);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_MEDIA_JPEG_DECODER_H
