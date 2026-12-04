/**
 * @file au_link.h
 * @author Wireless-Tag
 * @brief 在采集任务和封装任务之间传递完整的 H.264 访问单元。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_CSI_TO_WEB_AU_LINK_H
#define WT_CSI_TO_WEB_AU_LINK_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief 一槽可供消费任务封装，同时另一槽可接收新编码的访问单元。
 */
#define AU_LINK_SLOT_COUNT 2U

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 随槽号一起交给消费任务的帧信息。
 */
typedef struct {
    /**
     * @brief 此访问单元的有效字节数，包含 Annex B 起始码。
     */
    size_t size;
    /**
     * @brief 编码输出到达生产侧 sink 的单调时刻，单位为微秒。
     */
    int64_t time_us;
    /**
     * @brief 按生产顺序分配的帧序号，从 1 开始，达到 UINT32_MAX 后回绕。
     */
    uint32_t sequence;
} au_link_frame_t;

/**
 * @brief 调用方静态持有的双槽链路，只支持一个生产任务和一个消费任务。
 *
 * 首次使用前置零。除当前借用帧的时间和序号外，其余状态仅由链路维护。
 */
typedef struct {
    /**
     * @brief 连续存放两槽帧数据的外部缓冲区，所有权归调用方。
     */
    uint8_t *storage;
    /**
     * @brief 每槽容量，单位为字节。
     */
    size_t slot_capacity;
    /**
     * @brief 两槽的有效长度和生产时间，消费侧在取得对应槽号后读取。
     */
    au_link_frame_t frames[AU_LINK_SLOT_COUNT];
    /**
     * @brief 空槽队列及其静态控制块和槽号存储。
     */
    QueueHandle_t free_queue;
    /**
     * @brief 空槽队列的静态控制块。
     */
    StaticQueue_t free_control;
    /**
     * @brief 空槽队列存放的单字节槽号。
     */
    uint8_t free_indices[AU_LINK_SLOT_COUNT];
    /**
     * @brief 按发布时间排列的就绪槽队列。
     */
    QueueHandle_t ready_queue;
    /**
     * @brief 就绪槽队列的静态控制块。
     */
    StaticQueue_t ready_control;
    /**
     * @brief 就绪槽队列存放的单字节槽号。
     */
    uint8_t ready_indices[AU_LINK_SLOT_COUNT];
    /**
     * @brief 生产任务分配给下一帧的序号。
     */
    uint32_t next_sequence;
    /**
     * @brief 消费任务当前持有的槽号，等于 AU_LINK_SLOT_COUNT 表示未借用。
     */
    uint8_t borrowed_index;
    /**
     * @brief 当前借用帧的生产时间，单位为微秒；仅消费任务在借用期间读取。
     */
    int64_t current_time_us;
    /**
     * @brief 当前借用帧的生产序号，仅消费任务在借用期间读取。
     */
    uint32_t current_sequence;
} au_link_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 建立两个静态槽队列，供生产任务和消费任务交接帧。
 * @param[in,out] link 调用方提供的零初始化对象，在反初始化前保持有效。
 * @param[in] storage 可写连续缓冲区，至少有 AU_LINK_SLOT_COUNT × slot_capacity
 *            字节，与编码输入输出及封装缓冲分开，由调用方保留到反初始化成功。
 * @param[in] slot_capacity 单槽容量，单位为字节，应容纳最大编码帧。
 * @retval ESP_OK 链路可用，所有槽均为空闲。
 * @retval ESP_ERR_INVALID_ARG 对象或缓冲区为空，或单槽容量无效。
 * @retval ESP_ERR_INVALID_STATE 对象已初始化。
 * @retval ESP_ERR_NO_MEM 静态队列创建失败。
 */
esp_err_t au_link_init(au_link_t *link, uint8_t *storage, size_t slot_capacity);

/**
 * @brief 供唯一的生产任务在借用下一幅 CSI 图像前查询是否有空槽。
 * @param[in] link 已初始化的链路，查询期间保持有效。
 * @return 有可写槽时返回 true；满载、空指针或未初始化时返回 false。
 */
bool au_link_can_accept(const au_link_t *link);

/**
 * @brief 创建生产侧输出节点。节点在 consume 返回前将编码器借出的帧复制进槽。
 * @param[in,out] link 生产任务独占写入的链路，保留到两个运行器均已停止。
 * @return 输出节点描述符；传入空指针时返回零初始化描述符。
 */
wt_pipeline_sink_t au_link_sink(au_link_t *link);

/**
 * @brief 创建消费侧输入节点。next 借出整帧，release 后槽才重新可写。
 * @param[in,out] link 消费任务独占读取的链路，保留到两个运行器均已停止。
 * @return 输入节点描述符；传入空指针时返回零初始化描述符。
 */
wt_pipeline_source_t au_link_source(au_link_t *link);

/**
 * @brief 两个运行器均已停止后释放队列，丢弃尚未借出的帧，复位对象。
 * @param[in,out] link 链路对象。成功后调用方可复用对象和外部缓冲区。
 * @retval ESP_OK 已释放，或传入的是零初始化对象。
 * @retval ESP_ERR_INVALID_ARG 对象为空。
 * @retval ESP_ERR_INVALID_STATE 消费任务仍有未归还的帧，请先停止运行器再重试。
 */
esp_err_t au_link_deinit(au_link_t *link);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_CSI_TO_WEB_AU_LINK_H
