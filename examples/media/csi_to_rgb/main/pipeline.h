/**
 * @file pipeline.h
 * @author Wireless-Tag
 * @brief 连接 CSI 采集、按键和板载 RGB 输出。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_CSI_TO_RGB_PIPELINE_H
#define WT_CSI_TO_RGB_PIPELINE_H

/* ==================== [Includes] ========================================== */

#include "button_events.h"
#include "color_node.h"
#include "csi.h"
#include "rgb_node.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief SC2336 配置的帧宽，单位为像素。
 */
#define CSI_RGB_FRAME_WIDTH 640U

/**
 * @brief SC2336 配置的帧高，单位为像素。
 */
#define CSI_RGB_FRAME_HEIGHT 480U

/**
 * @brief 一帧紧凑排列的 CSI RGB565 图像所占的字节数。
 */
#define CSI_RGB_FRAME_SIZE (CSI_RGB_FRAME_WIDTH * CSI_RGB_FRAME_HEIGHT * 2U)

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方持有的取色管线及按键路由状态。
 */
typedef struct {
    /**
     * @brief 由应用启动并反初始化的取色管线。
     */
    wt_pipeline_obj_t graph;

    /**
     * @brief 零等待的 CSI 源配置，由管线借用至反初始化。
     */
    media_csi_source_t source;

    /**
     * @brief 管线借用的取色处理节点描述符，须保留到管线反初始化。
     */
    wt_pipeline_processor_t color_processor;

    /**
     * @brief 由调用方持有的取色节点，归 pipeline_connect() 配置。
     */
    media_color_node_t color;

    /**
     * @brief pipeline_connect() 为不同按键事件设置的接收方。
     */
    media_button_target_t button_targets[2];

    /**
     * @brief 从调用方借用的按键句柄，在管线反初始化前须保持有效。
     */
    wt_bsp_button_t button;

    /**
     * @brief 从调用方借用的 RGB 输出节点，在管线反初始化前须保持有效。
     */
    media_rgb_node_t *rgb;
} pipeline_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 连接 CSI 源、取色节点、按键源和 RGB 输出节点。
 *
 * @param[in,out] pipeline 调用方持有的零初始化状态。
 * @param[in,out] csi 已配置的 CSI 实例，借用至管线反初始化。
 * @param[in] format 打开 CSI 后读取的 RGB565 帧布局，仅在调用期间借用。
 * @param[in,out] button 已初始化的板载按键，借用至管线反初始化。
 * @param[in,out] rgb 已初始化的 RGB 节点，借用至管线反初始化。
 * @retval ESP_OK 管线已经就绪，可以启动。
 * @retval ESP_ERR_INVALID_ARG 必需的指针为空。
 * @retval ESP_ERR_NOT_SUPPORTED 采集像素格式不匹配 RGB565 读取函数。
 * @return 取色节点或管线初始化失败时，返回相应错误。
 */
esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_csi_t csi, const wt_bsp_csi_format_t *format,
                           wt_bsp_button_t button, media_rgb_node_t *rgb);

/**
 * @brief 先分发按键事件，再以零超时尝试处理一帧。
 *
 * 由运行管线的同一任务约每 10 ms 调用一次。
 * CSI 暂无新帧时本次推进仍正常返回，按键事件已经处理。
 *
 * @param[in,out] pipeline 已连接并启动的管线状态。
 * @retval ESP_OK 按键处理和管线推进成功。
 * @retval ESP_ERR_INVALID_ARG pipeline 为空。
 * @return 发生失败时，返回按键、节点或管线中的首个错误。
 */
esp_err_t pipeline_step(pipeline_t *pipeline);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_CSI_TO_RGB_PIPELINE_H
