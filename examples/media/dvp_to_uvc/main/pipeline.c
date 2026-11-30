/**
 * @file pipeline.c
 * @author Wireless-Tag
 * @brief 将 DVP 采集、JPEG 编码和 UVC 输出串联成管线。
 * @version 0.1
 * @date 2026-11-27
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
                           uvc_output_sink_t *output, const wt_pipeline_runner_config_t *config)
{
    if (pipeline == NULL || dvp == NULL || encoder == NULL || output == NULL || config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 任务运行器会持续借用该描述符，将它保存在调用方持有的对象中。 */
    pipeline->jpeg_node = media_jpeg_encoder_node(encoder);
    const wt_pipeline_config_t nodes = {
        .source = {
            .node.context = dvp,
            .next = media_dvp_next,
            .release = media_dvp_release,
        },
        .processors = &pipeline->jpeg_node,
        .processor_count = 1,
        .sink = uvc_output_sink_node(output),
    };
    return wt_pipeline_runner_init(&pipeline->runner, &nodes, config);
}

/* ==================== [Static Functions] ================================== */
