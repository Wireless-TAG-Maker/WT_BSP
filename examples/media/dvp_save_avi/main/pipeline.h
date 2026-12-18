/**
 * @file pipeline.h
 * @author Wireless-Tag
 * @brief 按顺序组装 DVP、JPEG 编码、AVI 封装和写卡节点。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_DVP_SAVE_AVI_PIPELINE_H
#define WT_DVP_SAVE_AVI_PIPELINE_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>

#include "avi_muxer.h"
#include "jpeg_encoder.h"
#include "sdcard_sink.h"
#include "wt_bsp_dvp.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 由调用方持有的 DVP 转 AVI 录制管线状态。
 */
typedef struct {
    /**
     * @brief 由应用负责启动、逐步推进和释放的管线。
     */
    wt_pipeline_obj_t graph;

    /**
     * @brief 处理节点描述符。管线借用这些描述符，直到反初始化完成。
     */
    wt_pipeline_processor_t processors[2];

    /**
     * @brief 管线借用的 DVP 句柄，在管线反初始化前需要保持有效。
     */
    wt_bsp_dvp_t dvp;

    /**
     * @brief 应用置位后，源节点报告输入结束，管线继续排空下游已接收的数据。
     */
    bool end_requested;
} pipeline_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 按顺序连接采集、图像处理和文件输出节点。
 *
 * @param[in,out] pipeline 调用方持有的状态，传入时其中的管线须尚未初始化。
 * @param[in,out] dvp 已打开的 DVP 句柄，借用至管线反初始化。
 * @param[in,out] encoder 已打开的 JPEG 编码器，借用至管线反初始化。
 * @param[in,out] muxer 已配置的 AVI 封装器，借用至管线反初始化。
 * @param[in,out] output 已打开文件的写卡节点，借用至管线反初始化。
 * @retval ESP_OK 管线已连接，可以启动。
 * @return 参数无效或管线初始化失败时，返回对应错误。
 */
esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_dvp_t dvp,
                           media_jpeg_encoder_t *encoder, media_avi_muxer_t *muxer,
                           media_sdcard_sink_t *output);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_DVP_SAVE_AVI_PIPELINE_H
