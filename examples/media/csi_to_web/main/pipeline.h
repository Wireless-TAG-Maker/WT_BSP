/**
 * @file pipeline.h
 * @author Wireless-Tag
 * @brief 组装 CSI 采集、H.264 编码、fMP4 封装和网页输出管线。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_CSI_TO_WEB_PIPELINE_H
#define WT_CSI_TO_WEB_PIPELINE_H

/* ==================== [Includes] ========================================== */

#include "au_link.h"
#include "esp_err.h"
#include "fmp4_muxer.h"
#include "h264_encoder.h"
#include "web_output.h"
#include "wt_bsp_csi.h"
#include "wt_pipeline_runner.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 应用提供的静态任务栈和 H.264 帧存储。
 */
typedef struct {
    /**
     * @brief CSI 采集与 H.264 编码任务的栈和优先级。
     */
    wt_pipeline_runner_config_t capture_task;
    /**
     * @brief fMP4 封装与网页入队任务的栈和优先级。
     */
    wt_pipeline_runner_config_t mux_task;
    /**
     * @brief 连续 AU_LINK_SLOT_COUNT 个槽的首地址，两个任务运行期间保持有效。
     */
    uint8_t *au_storage;
    /**
     * @brief 单槽可存放的最大编码帧大小，单位为字节。
     */
    size_t au_capacity;
} pipeline_config_t;

/**
 * @brief 调用方静态持有并在首次使用前置零的管线。
 */
typedef struct {
    /**
     * @brief 采集与编码运行器，由应用在封装运行器就绪后启动。
     */
    wt_pipeline_runner_obj_t capture_runner;
    /**
     * @brief 封装与网页入队运行器，通过链路借用每帧的码流和生产时间。
     */
    wt_pipeline_runner_obj_t mux_runner;
    /**
     * @brief 两运行器之间的静态帧链路。
     */
    au_link_t link;
    /**
     * @brief 取帧时使用的板载 CSI 借用句柄，断开管线后释放引用。
     */
    wt_bsp_csi_t csi;
    /**
     * @brief 采集运行器借用的编码节点描述。
     */
    wt_pipeline_processor_t encoder;
    /**
     * @brief 封装运行器借用的 fMP4 节点描述。
     */
    wt_pipeline_processor_t muxer;
} pipeline_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 建立由完整 H.264 帧连接的采集、封装两段管线，运行器初始均停止。
 * @param[in,out] pipeline 首次使用前置零的静态管线，启动和清理操作由应用串行执行。
 * @param[in,out] csi 借用的已打开 CSI 设备，保持到断开成功。
 * @param[in,out] encoder 已打开的 H.264 编码器，保持到断开成功。
 * @param[in,out] muxer 已配置的 fMP4 封装器。连接期间由本管线独占其输入时间源，断开成功后解除绑定。
 * @param[in,out] output 已初始化的网页输出节点，保持到断开成功。
 * @param[in] config 应用提供的配置，任务栈和槽存储保持到断开成功。
 * @retval ESP_OK 管线已连接，可先启动封装运行器，再启动采集运行器。
 * @retval ESP_ERR_INVALID_ARG 对象、缓冲或任务参数无效。
 * @retval ESP_ERR_INVALID_STATE 管线已经连接，或上一次清理尚未完成。
 * @return 创建链路或任务时的其他错误；回滚失败时返回清理错误，可再次调用 pipeline_disconnect()。
 */
esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_csi_t csi, media_h264_encoder_t *encoder,
                           media_fmp4_muxer_t *muxer, web_output_sink_t *output, const pipeline_config_t *config);

/**
 * @brief 依次停止并释放采集与封装运行器，再回收两个任务共用的帧槽。
 * @param[in,out] pipeline 静态管线，零初始化或已断开时可安全调用。清理失败时保留状态供重试。
 * @retval ESP_OK 所有运行器和帧槽均已释放，外设及外部缓冲仍由调用方持有。
 * @retval ESP_ERR_INVALID_ARG 管线指针为空。
 * @return 运行器或帧槽清理失败时返回对应错误。
 */
esp_err_t pipeline_disconnect(pipeline_t *pipeline);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_CSI_TO_WEB_PIPELINE_H
