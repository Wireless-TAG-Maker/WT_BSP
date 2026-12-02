/**
 * @file ppa.h
 * @author Wireless-Tag
 * @brief 使用 ESP32-P4 的 PPA 裁剪 RGB888 帧，在同一次操作中按两个轴的系数缩放并写入下游缓冲。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_PPA_H
#define WT_MEDIA_PPA_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>
#include <stdint.h>

#include "driver/ppa.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 从下游借用一块可覆盖写入的整帧 RGB888 缓冲。
 * @param[in,out] context 调用方提供的下游上下文，可以为空。
 * @param[out] pixels 成功时写入可供 PPA DMA 写入的首地址，按缓存行对齐。
 * @param[out] size 成功时写入实际可写容量，单位为字节，包含缓存行对齐填充。
 * @return ESP_OK 表示已经借到缓冲，其他错误由调用方回传。
 * @note 下游持有缓冲并保证它在整帧提交前可重复借用。处理失败后，下一帧会重新覆盖该缓冲。
 */
typedef esp_err_t (*media_ppa_get_buffer_t)(void *context, void **pixels, size_t *size);

/**
 * @brief 连续 RGB888 帧的裁剪窗口、横纵缩放系数和输出布局。
 */
typedef struct {
    /**
     * @brief 输入整帧每行的像素数，也是 PPA 从一行跳至下一行的跨度。
     */
    uint16_t source_width;
    /**
     * @brief 输入整帧的高度，单位为像素。
     */
    uint16_t source_height;
    /**
     * @brief 裁剪区域左边缘在完整输入中的列号，从零开始。
     */
    uint16_t crop_x;
    /**
     * @brief 裁剪区域上边缘在完整输入中的行号，从零开始。
     */
    uint16_t crop_y;
    /**
     * @brief 裁剪区域的宽度，单位为像素。
     */
    uint16_t crop_width;
    /**
     * @brief 裁剪区域的高度，单位为像素。
     */
    uint16_t crop_height;
    /**
     * @brief 下游整帧宽度，等于 crop_width × scale_x_16ths / 16 向下取整。
     */
    uint16_t output_width;
    /**
     * @brief 下游整帧高度，等于 crop_height × scale_y_16ths / 16 向下取整。
     */
    uint16_t output_height;
    /**
     * @brief 水平缩放系数，单位为 1/16，有效范围 1 至 4095。
     */
    uint16_t scale_x_16ths;
    /**
     * @brief 垂直缩放系数，单位为 1/16，有效范围 1 至 4095。
     */
    uint16_t scale_y_16ths;
    /**
     * @brief 取得下游整帧输出缓冲的回调。
     */
    media_ppa_get_buffer_t get_buffer;
    /**
     * @brief 原样交给 get_buffer 的借用上下文，有效至关闭节点。
     */
    void *buffer_context;
} media_ppa_config_t;

/**
 * @brief 调用方静态分配并零初始化的节点。各成员由节点维护。
 */
typedef struct {
    /**
     * @brief 打开时保存的配置副本，回调上下文归调用方。
     */
    media_ppa_config_t config;
    /**
     * @brief 节点持有的 SRM 客户端，关闭成功后清空。
     */
    ppa_client_handle_t client;
} media_ppa_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 校验裁剪窗口和两个轴的实际输出尺寸，注册 PPA 客户端。
 * @param[in,out] node 调用方的零初始化节点，所有接口须串行调用。
 * @param[in] config 图像布局及缓冲提供者，配置按值复制，引用的资源须保持至关闭成功。
 * @retval ESP_OK 配置已生效。
 * @retval ESP_ERR_INVALID_ARG 指针、区域、尺寸、缩放系数或输出几何关系无效。
 * @retval ESP_ERR_INVALID_STATE 节点已经打开。
 * @return 注册硬件客户端时的其他 ESP-IDF 错误。
 */
esp_err_t media_ppa_open(media_ppa_t *node, const media_ppa_config_t *config);

/**
 * @brief 裁剪并缩放一帧。每帧借用一次下游缓冲，一次阻塞 DMA 完成后将整帧交给下游。
 * @param[in,out] context 已打开的 media_ppa_t 对象。
 * @param[in] input 借用的完整 RGB888 输入帧。其缓冲在调用期间保持有效，并与下游缓冲分离。
 * @param[out] output 成功时指向下游缓冲的数据区，有效至下游消费完成，长度为有效像素字节数。
 * @retval ESP_OK 整帧写入完成，可以交给下游。
 * @retval ESP_ERR_INVALID_STATE 节点尚未打开。
 * @retval ESP_ERR_INVALID_ARG 指针无效、缓冲重叠或未满足硬件 DMA 对齐要求。
 * @retval ESP_ERR_INVALID_SIZE 输入长度与配置不符或下游缓冲容量不足。
 * @return 缓冲获取回调或 PPA 事务的其他错误；失败时不发布部分成像的数据。
 */
esp_err_t media_ppa_process(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output);

/**
 * @brief 注销 SRM 客户端，解除对配置中各资源的借用。
 * @param[in,out] node 已停止使用的节点，可重复关闭。
 * @retval ESP_OK 节点已关闭，可重新配置和打开。
 * @retval ESP_ERR_INVALID_ARG 节点指针为空。
 * @return 底层注销错误。失败时节点保留客户端句柄，可稍后重试。
 */
esp_err_t media_ppa_close(media_ppa_t *node);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_MEDIA_PPA_H
