/**
 * @file pipeline.h
 * @author Wireless-Tag
 * @brief 组装 GC2145 采集、JPEG 编码、multipart 封装和 Web 输出管线。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_DVP_TO_WEB_PIPELINE_H
#define WT_DVP_TO_WEB_PIPELINE_H

/* ==================== [Includes] ========================================== */

#include "esp_err.h"
#include "jpeg_encoder.h"
#include "multipart.h"
#include "web_output.h"
#include "wt_bsp_dvp.h"
#include "wt_pipeline_runner.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 由调用方持有的 DVP 到 Web 管线对象。
 */
typedef struct {
    /**
     * @brief 由应用启动和停止的管线任务运行器。
     */
    wt_pipeline_runner_obj_t runner;

    /**
     * @brief 依次保存 JPEG 编码节点和 multipart 封装节点，运行器借用至反初始化。
     */
    wt_pipeline_processor_t processors[2];
} pipeline_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 按顺序连接 DVP 输入、JPEG 编码、multipart 封装和 Web 输出节点。
 *
 * 对零初始化的管线对象调用一次。应用负责启动采集、Web 输出和管线。
 * 所有对象及任务栈在任务运行器反初始化前均须保持有效。
 *
 * @param[in,out] pipeline 保存管线及任务运行器的静态对象。
 * @param[in] dvp 借用的已打开 DVP 设备。
 * @param[in,out] encoder 已打开的静态 JPEG 编码器对象。
 * @param[in,out] mux 已配备分段缓冲区的静态 multipart 对象。
 * @param[in,out] output 已初始化的静态 Web 输出节点。
 * @param[in] config 任务运行器配置，任务栈由调用方静态分配并持有。
 * @retval ESP_OK 管线连接完成，任务运行器处于停止状态。
 * @retval ESP_ERR_INVALID_ARG 必需的对象或任务设置无效。
 * @return 管线任务运行器初始化时返回的其他错误。
 */
esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_dvp_t dvp, media_jpeg_encoder_t *encoder,
                           media_multipart_t *mux, web_output_sink_t *output,
                           const wt_pipeline_runner_config_t *config);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_DVP_TO_WEB_PIPELINE_H
