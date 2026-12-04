/**
 * @file pipeline.c
 * @author Wireless-Tag
 * @brief 串联 DVP 采集、JPEG 编码、multipart 封装和 Web 输出。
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

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_dvp_t dvp, media_jpeg_encoder_t *encoder,
                           media_multipart_t *mux, web_output_sink_t *output,
                           const wt_pipeline_runner_config_t *config)
{
    if (pipeline == NULL || dvp == NULL || encoder == NULL || mux == NULL || output == NULL || config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 运行器持续借用处理节点描述符，节点由应用提供的对象保存。 */
    pipeline->processors[0] = media_jpeg_encoder_node(encoder);
    pipeline->processors[1] = media_multipart_node(mux);
    const wt_pipeline_config_t nodes = {
        .source = {
            .node.context = dvp,
            .next = media_dvp_next,
            .release = media_dvp_release,
        },
        .processors = pipeline->processors,
        .processor_count = sizeof(pipeline->processors) / sizeof(pipeline->processors[0]),
        .sink = web_output_sink_node(output),
    };
    return wt_pipeline_runner_init(&pipeline->runner, &nodes, config);
}

/* ==================== [Static Functions] ================================== */
