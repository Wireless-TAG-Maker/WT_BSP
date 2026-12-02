/**
 * @file au_link.c
 * @author Wireless-Tag
 * @brief 通过静态双槽将编码帧从采集管线交接给封装管线。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "au_link.h"

#include <string.h>

#include "esp_timer.h"

/* ==================== [Defines] =========================================== */

#define AU_LINK_WAIT_MS 10U

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t publish_frame(void *context, const wt_pipeline_data_t *input);
static esp_err_t borrow_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);
static esp_err_t return_frame(void *context, const wt_pipeline_data_t *input);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t au_link_init(au_link_t *link, uint8_t *storage, size_t slot_capacity)
{
    if (link == NULL || storage == NULL || slot_capacity == 0 || slot_capacity > SIZE_MAX / AU_LINK_SLOT_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (link->free_queue != NULL || link->ready_queue != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    link->borrowed_index = AU_LINK_SLOT_COUNT;
    link->free_queue = xQueueCreateStatic(AU_LINK_SLOT_COUNT, sizeof(uint8_t), link->free_indices,
                                          &link->free_control);
    link->ready_queue = xQueueCreateStatic(AU_LINK_SLOT_COUNT, sizeof(uint8_t), link->ready_indices,
                                           &link->ready_control);
    if (link->free_queue == NULL || link->ready_queue == NULL) {
        au_link_deinit(link);
        return ESP_ERR_NO_MEM;
    }
    link->storage = storage;
    link->slot_capacity = slot_capacity;
    link->next_sequence = 1;
    for (uint8_t index = 0; index < AU_LINK_SLOT_COUNT; ++index) {
        xQueueSend(link->free_queue, &index, 0);
    }
    return ESP_OK;
}

bool au_link_can_accept(const au_link_t *link)
{
    /* 只有生产任务会取空槽。查询成功后，空槽会保留到该任务发布本帧。 */
    return link != NULL && link->free_queue != NULL && uxQueueMessagesWaiting(link->free_queue) > 0;
}

wt_pipeline_sink_t au_link_sink(au_link_t *link)
{
    if (link == NULL) {
        return (wt_pipeline_sink_t){0};
    }
    return (wt_pipeline_sink_t){
        .node.context = link,
        .consume = publish_frame,
    };
}

wt_pipeline_source_t au_link_source(au_link_t *link)
{
    if (link == NULL) {
        return (wt_pipeline_source_t){0};
    }
    return (wt_pipeline_source_t){
        .node.context = link,
        .next = borrow_frame,
        .release = return_frame,
    };
}

esp_err_t au_link_deinit(au_link_t *link)
{
    if (link == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (link->ready_queue != NULL && link->borrowed_index < AU_LINK_SLOT_COUNT) {
        return ESP_ERR_INVALID_STATE;
    }
    if (link->ready_queue != NULL) {
        vQueueDelete(link->ready_queue);
    }
    if (link->free_queue != NULL) {
        vQueueDelete(link->free_queue);
    }
    *link = (au_link_t){0};
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t publish_frame(void *context, const wt_pipeline_data_t *input)
{
    au_link_t *link = context;
    if (link == NULL || input == NULL || input->data == NULL || input->size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (link->free_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (input->size > link->slot_capacity) {
        return ESP_ERR_INVALID_SIZE;
    }
    uint8_t index;
    if (xQueueReceive(link->free_queue, &index, 0) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }

    /* 保留生产时刻。另一任务处理此帧时，已经可能开始编码下一帧。 */
    link->frames[index] = (au_link_frame_t){
        .size = input->size,
        .time_us = esp_timer_get_time(),
        .sequence = link->next_sequence,
    };
    memcpy(link->storage + index * link->slot_capacity, input->data, input->size);
    /* 先写完帧和元数据，再发布槽号；消费侧在 release 前独占此槽。 */
    if (xQueueSend(link->ready_queue, &index, 0) != pdTRUE) {
        xQueueSend(link->free_queue, &index, 0);
        return ESP_ERR_INVALID_STATE;
    }
    ++link->next_sequence;
    return ESP_OK;
}

static esp_err_t borrow_frame(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result)
{
    au_link_t *link = context;
    if (link == NULL || output == NULL || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (link->ready_queue == NULL || link->borrowed_index != AU_LINK_SLOT_COUNT) {
        return ESP_ERR_INVALID_STATE;
    }

    /* 新帧到达会立即唤醒。有限等待让没有画面时的运行器也能响应停止。 */
    uint8_t index;
    if (xQueueReceive(link->ready_queue, &index, pdMS_TO_TICKS(AU_LINK_WAIT_MS)) != pdTRUE) {
        *output = (wt_pipeline_data_t){0};
        *result = WT_PIPELINE_INPUT_IDLE;
        return ESP_OK;
    }
    link->borrowed_index = index;
    link->current_time_us = link->frames[index].time_us;
    link->current_sequence = link->frames[index].sequence;
    *output = (wt_pipeline_data_t){
        .data = link->storage + index * link->slot_capacity,
        .size = link->frames[index].size,
    };
    *result = WT_PIPELINE_INPUT_DATA;
    return ESP_OK;
}

static esp_err_t return_frame(void *context, const wt_pipeline_data_t *input)
{
    au_link_t *link = context;
    if (link == NULL || input == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t index = link->borrowed_index;
    if (link->free_queue == NULL || index >= AU_LINK_SLOT_COUNT) {
        return ESP_ERR_INVALID_STATE;
    }
    if (input->data != link->storage + index * link->slot_capacity || input->size != link->frames[index].size) {
        return ESP_ERR_INVALID_ARG;
    }
    if (xQueueSend(link->free_queue, &index, 0) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }
    link->borrowed_index = AU_LINK_SLOT_COUNT;
    link->current_time_us = 0;
    link->current_sequence = 0;
    return ESP_OK;
}
