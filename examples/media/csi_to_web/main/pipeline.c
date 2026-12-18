/**
 * @file pipeline.c
 * @author Wireless-Tag
 * @brief 将 CSI 采集、H.264 编码、fMP4 封装和网页输出串联成管线。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "pipeline.h"

#include "csi.h"
#include "esp_check.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t next_csi(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);
static esp_err_t release_csi(void *context, const wt_pipeline_data_t *input);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "csi_web_pipeline";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_csi_t csi, media_h264_encoder_t *encoder,
                           media_fmp4_muxer_t *muxer, web_output_sink_t *output, const pipeline_config_t *config)
{
    if (pipeline == NULL || csi == NULL || encoder == NULL || muxer == NULL || output == NULL || config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pipeline->csi != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    ESP_RETURN_ON_ERROR(au_link_init(&pipeline->link, config->au_storage, config->au_capacity), TAG, "Create AU link");
    pipeline->csi = csi;
    pipeline->encoder = media_h264_encoder_node(encoder);
    pipeline->muxer = media_fmp4_muxer_node(muxer);
    const wt_pipeline_config_t capture = {
        .source = { .node.context = pipeline, .next = next_csi, .release = release_csi },
        .processors = &pipeline->encoder, .processor_count = 1,
        .sink = au_link_sink(&pipeline->link),
    };
    const wt_pipeline_config_t mux = {
        .source = au_link_source(&pipeline->link),
        .processors = &pipeline->muxer, .processor_count = 1,
        .sink = web_output_sink_node(output),
    };

    esp_err_t ret;
    ESP_GOTO_ON_ERROR(wt_pipeline_runner_init(&pipeline->mux_runner, &mux, &config->mux_task),
                      cleanup, TAG, "Create mux runner");
    ESP_GOTO_ON_ERROR(wt_pipeline_runner_init(&pipeline->capture_runner, &capture, &config->capture_task),
                      cleanup, TAG, "Create capture runner");
    /* 消费者持槽时读取与本帧对应的生产时刻。两个运行器均未启动。 */
    muxer->input_time_us = &pipeline->link.current_time_us;
    return ESP_OK;

cleanup:
    ESP_RETURN_ON_ERROR(pipeline_disconnect(pipeline), TAG, "Release partially connected pipeline");
    return ret;
}

esp_err_t pipeline_disconnect(pipeline_t *pipeline)
{
    if (pipeline == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* 先停止交付新帧，再等消费任务归还正在封装的槽。两个任务都退出后才可释放链路。 */
    ESP_RETURN_ON_ERROR(wt_pipeline_runner_deinit(&pipeline->capture_runner), TAG, "Release capture runner");
    ESP_RETURN_ON_ERROR(wt_pipeline_runner_deinit(&pipeline->mux_runner), TAG, "Release mux runner");
    ESP_RETURN_ON_ERROR(au_link_deinit(&pipeline->link), TAG, "Release AU link");
    media_fmp4_muxer_t *muxer = pipeline->muxer.node.context;
    if (muxer != NULL && muxer->input_time_us == &pipeline->link.current_time_us) {
        muxer->input_time_us = NULL;
    }
    *pipeline = (pipeline_t){0};
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t next_csi(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    pipeline_t *pipeline = context;
    /* 只有本任务占用空槽。两个槽都忙时延后取帧，防止已编码的参考帧在交接时丢失。 */
    if (!au_link_can_accept(&pipeline->link)) {
        *output = (wt_pipeline_data_t){0};
        *result = WT_PIPELINE_INPUT_IDLE;
        return ESP_OK;
    }
    return media_csi_next(pipeline->csi, output, result);
}

static esp_err_t release_csi(void *context, const wt_pipeline_data_t *input)
{
    pipeline_t *pipeline = context;
    return media_csi_release(pipeline->csi, input);
}
