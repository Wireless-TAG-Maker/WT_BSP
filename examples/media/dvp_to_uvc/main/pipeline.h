/**
 * @file pipeline.h
 * @author Wireless-Tag
 * @brief 组装 GC2145 采集、JPEG 编码和 UVC 输出管线。
 * @version 0.1
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_DVP_TO_UVC_PIPELINE_H
#define WT_DVP_TO_UVC_PIPELINE_H

/* ==================== [Includes] ========================================== */

#include "esp_err.h"
#include "jpeg_encoder.h"
#include "uvc_output.h"
#include "wt_bsp_dvp.h"
#include "wt_pipeline_runner.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 由调用方持有的 DVP 到 UVC 管线对象。
 */
typedef struct {
    /**
     * @brief 由应用启动和停止的管线任务运行器。
     */
    wt_pipeline_runner_obj_t runner;

    /**
     * @brief 任务运行器借用的处理节点描述符，反初始化前保持有效。
     */
    wt_pipeline_processor_t jpeg_node;
} pipeline_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 按顺序连接 DVP 输入、JPEG 处理和 UVC 输出节点。
 *
 * 对零初始化的管线对象调用一次。应用持有各设备对象，并依次启动采集、
 * 管线任务和 USB。所有对象和任务栈在任务运行器反初始化前均须保持有效。
 *
 * @param[in,out] pipeline 保存管线及任务运行器的静态对象。
 * @param[in] dvp 借用的已打开 DVP 设备。
 * @param[in,out] encoder 已打开的静态 JPEG 编码器对象。
 * @param[in,out] output 已初始化的静态 UVC 输出节点。
 * @param[in] config 任务运行器配置，任务栈由调用方静态分配并持有。
 * @retval ESP_OK 管线连接完成，任务运行器处于停止状态。
 * @retval ESP_ERR_INVALID_ARG 必需的对象或任务设置无效。
 * @return 管线任务运行器初始化时返回的其他错误。
 */
esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_dvp_t dvp, media_jpeg_encoder_t *encoder,
                           uvc_output_sink_t *output, const wt_pipeline_runner_config_t *config);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_DVP_TO_UVC_PIPELINE_H
