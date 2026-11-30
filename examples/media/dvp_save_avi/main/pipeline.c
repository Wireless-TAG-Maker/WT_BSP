/**
 * @file pipeline.c
 * @author Wireless-Tag
 * @brief 按顺序组装 DVP、JPEG 编码、AVI 封装和写卡节点。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "pipeline.h"

#include "dvp.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t next_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);
static esp_err_t release_frame(void *context, const wt_pipeline_data_t *input);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_dvp_t dvp,
                           media_jpeg_encoder_t *encoder, media_avi_muxer_t *muxer,
                           media_sdcard_sink_t *output)
{
    if (pipeline == NULL || dvp == NULL || encoder == NULL || muxer == NULL || output == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    pipeline->dvp = dvp;
    pipeline->end_requested = false;
    /* 摄像头提供借用帧，处理节点按数组顺序把数据交给写卡节点。 */
    pipeline->processors[0] = media_jpeg_encoder_node(encoder);
    pipeline->processors[1] = media_avi_muxer_node(muxer);
    const wt_pipeline_config_t nodes = {
        .source = {
            .node.context = pipeline,
            .next = next_frame,
            .release = release_frame,
        },
        .processors = pipeline->processors,
        .processor_count = sizeof(pipeline->processors) / sizeof(pipeline->processors[0]),
        .sink = media_sdcard_sink_node(output),
    };
    return wt_pipeline_init(&pipeline->graph, &nodes);
}

/* ==================== [Static Functions] ================================== */

static esp_err_t next_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    pipeline_t *pipeline = context;
    if (pipeline->end_requested) {
        /* 报告输入结束，下游收到结束信号后仍可写完已经接收的数据。 */
        *result = WT_PIPELINE_INPUT_END;
        return ESP_OK;
    }
    return media_dvp_next(pipeline->dvp, output, result);
}

static esp_err_t release_frame(void *context, const wt_pipeline_data_t *input)
{
    pipeline_t *pipeline = context;
    return media_dvp_release(pipeline->dvp, input);
}
