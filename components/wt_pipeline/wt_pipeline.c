/**
 * @file wt_pipeline.c
 * @author Wireless-Tag
 * @brief Synchronous node execution and retryable pipeline cleanup.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include <stdint.h>

#include "wt_pipeline.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static const wt_pipeline_node_t *node_at(const wt_pipeline_config_t *config, size_t index);
static esp_err_t close_nodes(wt_pipeline_t pipeline);
static esp_err_t release_input(wt_pipeline_t pipeline);
static esp_err_t advance_pipeline(wt_pipeline_t pipeline, wt_pipeline_step_result_t *result);
static esp_err_t drain_stream(wt_pipeline_t pipeline, wt_pipeline_step_result_t *result);
static esp_err_t pull_stream(const wt_pipeline_processor_t *processor, bool finished,
                             wt_pipeline_data_t *output, wt_pipeline_stream_result_t *status);
static esp_err_t read_and_process(wt_pipeline_t pipeline, wt_pipeline_step_result_t *result);
static esp_err_t process_input(const wt_pipeline_config_t *config, size_t start_index,
                               const wt_pipeline_data_t *input, wt_pipeline_step_result_t *result);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_pipeline_init(wt_pipeline_t pipeline, const wt_pipeline_config_t *config)
{
    if (pipeline == NULL || config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pipeline->state != WT_PIPELINE_STATE_UNINITIALIZED) {
        return ESP_ERR_INVALID_STATE;
    }
    if (config->source.next == NULL || config->sink.consume == NULL ||
            config->processor_count > SIZE_MAX - 2 ||
            (config->processor_count != 0 && config->processors == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t first_stream = config->processor_count;
    for (size_t i = 0; i < config->processor_count; ++i) {
        const wt_pipeline_processor_t *processor = &config->processors[i];
        const wt_pipeline_stream_ops_t *stream = processor->stream;
        if (stream == NULL) {
            if (processor->process == NULL) {
                return ESP_ERR_INVALID_ARG;
            }
            continue;
        }
        if (processor->process != NULL || stream->push == NULL || stream->pull == NULL || stream->finish == NULL) {
            return ESP_ERR_INVALID_ARG;
        }
        if (first_stream == config->processor_count) {
            first_stream = i;
        }
    }

    pipeline->config = *config;
    pipeline->first_stream = first_stream;
    pipeline->state = WT_PIPELINE_STATE_READY;
    return ESP_OK;
}

esp_err_t wt_pipeline_start(wt_pipeline_t pipeline)
{
    if (pipeline == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pipeline->state != WT_PIPELINE_STATE_READY) {
        return ESP_ERR_INVALID_STATE;
    }

    pipeline->state = WT_PIPELINE_STATE_STARTING;
    /* The source and sink are always present, even with no processors. */
    const size_t node_count = pipeline->config.processor_count + 2;
    while (pipeline->open_count < node_count) {
        const wt_pipeline_node_t *node = node_at(&pipeline->config, pipeline->open_count);
        if (node->open != NULL) {
            esp_err_t err = node->open(node->context);
            if (err != ESP_OK) {
                /* The failed open owns its rollback. Close only the active prefix. */
                pipeline->state = close_nodes(pipeline) == ESP_OK ?
                                  WT_PIPELINE_STATE_READY : WT_PIPELINE_STATE_STOP_REQUIRED;
                return err;
            }
        }
        ++pipeline->open_count;
    }

    pipeline->drain_index = pipeline->config.processor_count;
    pipeline->drain_started = false;
    pipeline->state = WT_PIPELINE_STATE_RUNNING;
    return ESP_OK;
}

esp_err_t wt_pipeline_step(wt_pipeline_t pipeline, wt_pipeline_step_result_t *result)
{
    if (pipeline == NULL || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pipeline->state == WT_PIPELINE_STATE_ENDED) {
        *result = WT_PIPELINE_STEP_END;
        return ESP_OK;
    }
    if (pipeline->state != WT_PIPELINE_STATE_RUNNING) {
        return ESP_ERR_INVALID_STATE;
    }

    pipeline->state = WT_PIPELINE_STATE_STEPPING;
    wt_pipeline_step_result_t outcome;
    esp_err_t err = advance_pipeline(pipeline, &outcome);
    if (err != ESP_OK) {
        pipeline->state = WT_PIPELINE_STATE_STOP_REQUIRED;
        return err;
    }

    pipeline->state = outcome == WT_PIPELINE_STEP_END ? WT_PIPELINE_STATE_ENDED : WT_PIPELINE_STATE_RUNNING;
    *result = outcome;
    return ESP_OK;
}

esp_err_t wt_pipeline_stop(wt_pipeline_t pipeline)
{
    if (pipeline == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    switch (pipeline->state) {
    case WT_PIPELINE_STATE_UNINITIALIZED:
    case WT_PIPELINE_STATE_READY:
        return ESP_OK;
    case WT_PIPELINE_STATE_RUNNING:
    case WT_PIPELINE_STATE_ENDED:
    case WT_PIPELINE_STATE_STOP_REQUIRED:
        break;
    default:
        return ESP_ERR_INVALID_STATE;
    }

    pipeline->state = WT_PIPELINE_STATE_STOPPING;
    /* Keep all nodes open until the source accepts its outstanding view. */
    esp_err_t err = release_input(pipeline);
    if (err == ESP_OK) {
        err = close_nodes(pipeline);
    }
    pipeline->state = err == ESP_OK ? WT_PIPELINE_STATE_READY : WT_PIPELINE_STATE_STOP_REQUIRED;
    return err;
}

esp_err_t wt_pipeline_deinit(wt_pipeline_t pipeline)
{
    esp_err_t err = wt_pipeline_stop(pipeline);
    if (err == ESP_OK) {
        *pipeline = (wt_pipeline_obj_t){0};
    }
    return err;
}

/* ==================== [Static Functions] ================================== */

static const wt_pipeline_node_t *node_at(const wt_pipeline_config_t *config, size_t index)
{
    if (index == 0) {
        return &config->source.node;
    }
    if (index <= config->processor_count) {
        return &config->processors[index - 1].node;
    }
    return &config->sink.node;
}

static esp_err_t close_nodes(wt_pipeline_t pipeline)
{
    while (pipeline->open_count != 0) {
        const wt_pipeline_node_t *node = node_at(&pipeline->config, pipeline->open_count - 1);
        if (node->close != NULL) {
            esp_err_t err = node->close(node->context);
            if (err != ESP_OK) {
                /* Leave the failed node and its dependencies open for a retry. */
                return err;
            }
        }
        --pipeline->open_count;
    }
    return ESP_OK;
}

static esp_err_t release_input(wt_pipeline_t pipeline)
{
    const wt_pipeline_source_t *source = &pipeline->config.source;
    if (!pipeline->input_pending || source->release == NULL) {
        return ESP_OK;
    }

    esp_err_t err = source->release(source->node.context, &pipeline->pending_input);
    if (err == ESP_OK) {
        pipeline->pending_input = (wt_pipeline_data_t){0};
        pipeline->input_pending = false;
    }
    return err;
}

static esp_err_t advance_pipeline(wt_pipeline_t pipeline, wt_pipeline_step_result_t *result)
{
    const wt_pipeline_config_t *config = &pipeline->config;
    const bool draining = pipeline->drain_index < config->processor_count;
    const size_t first = draining ? pipeline->drain_index + 1 : pipeline->first_stream;

    /* Pull downstream first so a stream only receives input after it asked for it. */
    for (size_t i = config->processor_count; i > first; --i) {
        const wt_pipeline_processor_t *processor = &config->processors[i - 1];
        if (processor->stream == NULL) {
            continue;
        }

        wt_pipeline_data_t output;
        wt_pipeline_stream_result_t status;
        esp_err_t err = pull_stream(processor, false, &output, &status);
        if (err != ESP_OK) {
            return err;
        }
        if (status == WT_PIPELINE_STREAM_OUTPUT) {
            return process_input(config, i, &output, result);
        }
    }

    return draining ? drain_stream(pipeline, result) : read_and_process(pipeline, result);
}

static esp_err_t drain_stream(wt_pipeline_t pipeline, wt_pipeline_step_result_t *result)
{
    const wt_pipeline_config_t *config = &pipeline->config;
    const wt_pipeline_processor_t *processor = &config->processors[pipeline->drain_index];
    if (!pipeline->drain_started) {
        esp_err_t err = processor->stream->finish(processor->node.context);
        if (err != ESP_OK) {
            return err;
        }
        pipeline->drain_started = true;
    }

    wt_pipeline_data_t output;
    wt_pipeline_stream_result_t status;
    esp_err_t err = pull_stream(processor, true, &output, &status);
    if (err != ESP_OK) {
        return err;
    }
    if (status == WT_PIPELINE_STREAM_OUTPUT) {
        return process_input(config, pipeline->drain_index + 1, &output, result);
    }

    /* Finish the next stream only after all output from this stream was routed. */
    do {
        ++pipeline->drain_index;
    } while (pipeline->drain_index < config->processor_count &&
             config->processors[pipeline->drain_index].stream == NULL);
    pipeline->drain_started = false;
    *result = pipeline->drain_index == config->processor_count ? WT_PIPELINE_STEP_END : WT_PIPELINE_STEP_PROGRESS;
    return ESP_OK;
}

static esp_err_t pull_stream(const wt_pipeline_processor_t *processor, bool finished,
                             wt_pipeline_data_t *output, wt_pipeline_stream_result_t *status)
{
    *output = (wt_pipeline_data_t){0};
    *status = (wt_pipeline_stream_result_t)-1;
    esp_err_t err = processor->stream->pull(processor->node.context, output, status);
    if (err != ESP_OK) {
        return err;
    }
    if (*status == WT_PIPELINE_STREAM_OUTPUT) {
        return output->data != NULL && output->size != 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
    }

    const wt_pipeline_stream_result_t expected = finished ? WT_PIPELINE_STREAM_DRAINED : WT_PIPELINE_STREAM_NEED_INPUT;
    return *status == expected && output->data == NULL && output->size == 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t read_and_process(wt_pipeline_t pipeline, wt_pipeline_step_result_t *result)
{
    const wt_pipeline_source_t *source = &pipeline->config.source;
    wt_pipeline_data_t input = {0};
    wt_pipeline_input_result_t status = (wt_pipeline_input_result_t)-1;
    esp_err_t err = source->next(source->node.context, &input, &status);
    if (err != ESP_OK) {
        return err;
    }

    if (status != WT_PIPELINE_INPUT_DATA) {
        if (input.data != NULL || input.size != 0) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        switch (status) {
        case WT_PIPELINE_INPUT_IDLE:
            *result = WT_PIPELINE_STEP_IDLE;
            return ESP_OK;
        case WT_PIPELINE_INPUT_END:
            pipeline->drain_index = pipeline->first_stream;
            *result = pipeline->drain_index == pipeline->config.processor_count ?
                      WT_PIPELINE_STEP_END : WT_PIPELINE_STEP_PROGRESS;
            return ESP_OK;
        default:
            return ESP_ERR_INVALID_RESPONSE;
        }
    }

    /* A successful DATA read transfers the borrow even if its view is malformed. */
    if (source->release != NULL) {
        pipeline->pending_input = input;
        pipeline->input_pending = true;
    }
    if (input.data == NULL || input.size == 0) {
        err = ESP_ERR_INVALID_RESPONSE;
    } else {
        err = process_input(&pipeline->config, 0, &input, result);
    }

    esp_err_t release_err = release_input(pipeline);
    return release_err == ESP_OK ? err : release_err;
}

static esp_err_t process_input(const wt_pipeline_config_t *config, size_t start_index,
                               const wt_pipeline_data_t *input, wt_pipeline_step_result_t *result)
{
    wt_pipeline_data_t current = *input;
    for (size_t i = start_index; i < config->processor_count; ++i) {
        const wt_pipeline_processor_t *processor = &config->processors[i];
        if (processor->stream != NULL) {
            esp_err_t err = processor->stream->push(processor->node.context, &current);
            if (err == ESP_OK) {
                *result = WT_PIPELINE_STEP_PROGRESS;
            }
            return err;
        }

        wt_pipeline_data_t output = {0};
        esp_err_t err = processor->process(processor->node.context, &current, &output);
        if (err != ESP_OK) {
            return err;
        }
        if (output.data == NULL && output.size == 0) {
            *result = WT_PIPELINE_STEP_DROPPED;
            return ESP_OK;
        }
        if (output.data == NULL || output.size == 0) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        current = output;
    }

    esp_err_t err = config->sink.consume(config->sink.node.context, &current);
    if (err == ESP_OK) {
        *result = WT_PIPELINE_STEP_OUTPUT;
    }
    return err;
}
