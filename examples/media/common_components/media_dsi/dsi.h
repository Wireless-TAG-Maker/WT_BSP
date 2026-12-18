/**
 * @file dsi.h
 * @author Wireless-Tag
 * @brief 向上游借出 DSI 的空闲扫描缓冲，并将写好的整帧提交给屏幕。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_DSI_H
#define WT_MEDIA_DSI_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "wt_bsp_dsi.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief 三块面板缓冲分别供 DMA 扫描、等待交接和上游写入。
 */
#define MEDIA_DSI_FRAME_BUFFERS 3U

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方在内部 RAM 中静态分配并零初始化的显示节点。
 *
 * 成员由节点维护。调用方串行打开、借用、提交和关闭，保证同一时刻只有一个写入者。
 */
typedef struct {
    /**
     * @brief 独占借用的 BSP 显示对象，关闭成功后归还。
     */
    wt_bsp_dsi_t dsi;
    /**
     * @brief 面板有效显示区域的宽度，单位为像素。
     */
    uint16_t width;
    /**
     * @brief 面板有效显示区域的高度，单位为像素。
     */
    uint16_t height;
    /**
     * @brief 一整屏紧密排列的 RGB888 像素所占字节数。
     */
    size_t frame_bytes;
    /**
     * @brief 面板驱动分配并持有的三块整屏扫描缓冲。
     */
    void *framebuffers[MEDIA_DSI_FRAME_BUFFERS];
    /**
     * @brief 下次可借给上游的缓冲索引，在三页间依次轮转。
     */
    unsigned back;
    /**
     * @brief 提交下一幅画面前，确认上一幅已开始扫描仍需等待的 DMA 帧结束次数。
     */
    unsigned pending_eofs;
    /**
     * @brief 实际执行 DMA 帧结束回调的 CPU 编号加一。零表示尚未观测到回调。
     *        中断与提交任务通过原子读写共享此字段。
     */
    int eof_core_plus_one;
    /**
     * @brief DMA 帧结束信号量的静态存储，供中断访问。
     */
    StaticSemaphore_t event_storage;
    /**
     * @brief 记录提交画面后收到的 DMA 帧结束事件。
     */
    SemaphoreHandle_t events;
    /**
     * @brief 已借到三块缓冲并收到首个帧结束回调，可以接收画面。
     */
    bool ready;
    /**
     * @brief 上游已取得当前可写缓冲，尚未提交。
     */
    bool borrowed;
} media_dsi_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 打开 RGB888 三缓冲面板，等到首次 DMA 帧结束后开始接收画面。
 * @param[in,out] node 内部 RAM 中静态分配并零初始化的节点，有效至关闭成功。
 * @param[in,out] dsi 已初始化且尚未打开的 BSP 显示句柄，节点独占至关闭成功。
 * @param[in] options 仅在本次调用期间借用的面板配置。num_frame_buffers 须为
 *                    MEDIA_DSI_FRAME_BUFFERS；像素时钟及其时钟源按 BSP 约定填写。
 * @retval ESP_OK 三块缓冲和帧结束回调均已就绪，应用可通过 BSP 调节屏幕亮度。
 * @retval ESP_ERR_INVALID_ARG 指针为空、缓冲数量不匹配或时钟参数无效。
 * @retval ESP_ERR_INVALID_STATE 面板或节点已经打开，或 BSP 句柄尚未初始化。
 * @retval ESP_ERR_NOT_SUPPORTED 面板无法提供有效的整屏 RGB888 缓冲。
 * @retval ESP_ERR_TIMEOUT 等待首次 DMA 帧结束超时。
 * @return 底层驱动返回的其他错误。打开失败时回滚本次获取的资源，清理失败可重试关闭。
 */
esp_err_t media_dsi_open(media_dsi_t *node, wt_bsp_dsi_t dsi, const wt_bsp_dsi_open_options_t *options);

/**
 * @brief 向上游借出一块可以安全写入的整屏缓冲。
 * @param[in,out] context 已打开的 media_dsi_t 对象。
 * @param[out] pixels 成功时取得可写首地址，按行连续排列，每个像素为 B、G、R 三字节。
 *                    缓冲始终归面板所有。提交成功前重复借用返回同一地址。
 * @param[out] size 成功时取得整屏字节数。写入者应在提交或关闭前完成写入并停止使用此地址。
 * @retval ESP_OK 缓冲可用于写入完整的下一帧。
 * @retval ESP_ERR_INVALID_ARG 节点、pixels 或 size 为空。
 * @retval ESP_ERR_INVALID_STATE 节点尚未打开或正在关闭。
 */
esp_err_t media_dsi_acquire(void *context, void **pixels, size_t *size);

/**
 * @brief 将已借出的整屏缓冲提交给显示 DMA，供管线作为输出节点回调。
 * @param[in,out] context 已打开的 media_dsi_t 对象。
 * @param[in] input 上游已写好的一整帧，地址和长度必须与最近一次借用一致。
 *                  成功提交后写入权归还给面板，后续写入前须再次借用。
 * @retval ESP_OK 驱动已接收这块缓冲，将在帧边界切换画面。
 * @retval ESP_ERR_INVALID_ARG 节点、帧或数据为空，或地址并非借出的缓冲首地址。
 * @retval ESP_ERR_INVALID_STATE 节点未打开或当前没有借出的缓冲。
 * @retval ESP_ERR_INVALID_SIZE 数据长度与整屏字节数不符。
 * @retval ESP_ERR_TIMEOUT 上一幅的 DMA 交接未在时限内完成，可按原帧重试。
 * @return 底层显示驱动返回的其他错误。提交失败时仍可重试当前缓冲。
 * @note 写第三块缓冲可以与前一幅交接并行。固定在 DMA 中断核的提交任务等待一个
 *       新的帧结束事件即可确认交接；跨核或未绑核时等待两个。提交期间保持任务亲和性。
 */
esp_err_t media_dsi_consume(void *context, const wt_pipeline_data_t *input);

/**
 * @brief 停止显示、释放三块扫描缓冲，并归还 BSP 显示句柄。
 * @param[in,out] node 已停止写入与提交的静态节点，可重复关闭。
 *                     尚未提交的画面随节点关闭而丢弃，借出的指针随之失效。
 * @retval ESP_OK 资源已全部释放，节点可再次打开。
 * @retval ESP_ERR_INVALID_ARG node 为空。
 * @return 底层驱动的释放错误。失败时保留剩余句柄，供调用方重试。
 */
esp_err_t media_dsi_close(media_dsi_t *node);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_MEDIA_DSI_H
