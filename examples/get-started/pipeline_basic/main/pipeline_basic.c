/**
 * @file pipeline_basic.c
 * @author Wireless-Tag
 * @brief 用三个同步节点演示整数从产生、翻倍到打印的过程。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include <stdio.h>

#include "esp_err.h"
#include "wt_pipeline.h"

/* ==================== [Defines] =========================================== */

#define LAST_NUMBER 8U

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t next_number(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);
static esp_err_t double_number(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output);
static esp_err_t print_number(void *context, const wt_pipeline_data_t *input);

/* ==================== [Static Variables] ================================== */

static wt_pipeline_obj_t s_pipeline;
static unsigned s_number;
static unsigned s_doubled;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    static const wt_pipeline_processor_t processor = { .node.context = &s_doubled, .process = double_number };
    static const wt_pipeline_config_t config = {
        .source = { .next = next_number, .node.context = &s_number },
        .processors = &processor,
        .processor_count = 1,
        .sink = { .consume = print_number },
    };

    ESP_ERROR_CHECK(wt_pipeline_init(&s_pipeline, &config));
    ESP_ERROR_CHECK(wt_pipeline_start(&s_pipeline));

    wt_pipeline_step_result_t result;
    do {
        ESP_ERROR_CHECK(wt_pipeline_step(&s_pipeline, &result));
    } while (result != WT_PIPELINE_STEP_END);

    ESP_ERROR_CHECK(wt_pipeline_deinit(&s_pipeline));
}

/* ==================== [Static Functions] ================================== */

static esp_err_t next_number(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    unsigned *number = context;
    if (*number == LAST_NUMBER) {
        /* output 在调用前已清空，END 告诉管线所有整数都已送出。 */
        *result = WT_PIPELINE_INPUT_END;
        return ESP_OK;
    }

    ++(*number);
    *output = (wt_pipeline_data_t){ .data = number, .size = sizeof(*number) };
    *result = WT_PIPELINE_INPUT_DATA;
    return ESP_OK;
}

static esp_err_t double_number(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output)
{
    const unsigned *number = input->data;
    unsigned *doubled = context;
    /* 输入只读。把结果写入处理节点自己的静态变量，供下游在本步中读取。 */
    *doubled = *number * 2U;
    *output = (wt_pipeline_data_t){ .data = doubled, .size = sizeof(*doubled) };
    return ESP_OK;
}

static esp_err_t print_number(void *context, const wt_pipeline_data_t *input)
{
    (void)context;
    const unsigned *number = input->data;
    printf("%u\n", *number);
    return ESP_OK;
}
