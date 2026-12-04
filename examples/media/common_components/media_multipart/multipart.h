/**
 * @file multipart.h
 * @author Wireless-Tag
 * @brief 将完整 JPEG 图像逐帧封装成 MIME multipart 分段。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef MEDIA_MULTIPART_H
#define MEDIA_MULTIPART_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>
#include <stdint.h>
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief MIME 边界标记。响应头与分段起始行共用此值。
 */
#define MEDIA_MULTIPART_BOUNDARY "wt-frame"

/**
 * @brief 连续发布 JPEG 分段时传给接收端的完整 MIME 类型。
 */
#define MEDIA_MULTIPART_CONTENT_TYPE "multipart/x-mixed-replace; boundary=" MEDIA_MULTIPART_BOUNDARY

/**
 * @brief 分段缓冲头部预留的字节数；128 字节偏移可保持编码器 DMA 对齐。
 */
#define MEDIA_MULTIPART_HEADROOM 128U

/**
 * @brief JPEG 内容后为分隔下一条边界行而预留的 CRLF 字节数。
 */
#define MEDIA_MULTIPART_TAILROOM 2U

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方静态提供的 JPEG multipart 封装对象。
 */
typedef struct {
    /**
     * @brief 可写分段存储，调用方持有到管线停止。若 JPEG 编码器直接输出到
     *        buffer + MEDIA_MULTIPART_HEADROOM，节点只填充分段头和行尾。
     */
    uint8_t *buffer;
    /**
     * @brief 整块存储的字节数，须容纳头部预留、最大 JPEG 和尾部预留。
     */
    size_t capacity;
} media_multipart_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 创建将一张完整 JPEG 转成一个 multipart 分段的同步处理节点。
 *
 * @param[in,out] mux 封装对象及其静态缓冲，由调用方持有至管线反初始化。
 * @return 按值返回处理节点描述符。处理时若输入或缓冲为空则返回
 *         ESP_ERR_INVALID_ARG，缓冲容量不足返回 ESP_ERR_INVALID_SIZE。
 *         成功时下游借用分段至本次管线步进结束。
 */
wt_pipeline_processor_t media_multipart_node(media_multipart_t *mux);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // MEDIA_MULTIPART_H
