/**
 * @file multipart.c
 * @author Wireless-Tag
 * @brief 为每张 JPEG 写入 MIME 边界、内容长度及尾部换行。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "multipart.h"

#include <stdio.h>
#include <string.h>

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t format_part(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

wt_pipeline_processor_t media_multipart_node(media_multipart_t *mux)
{
    return (wt_pipeline_processor_t) {
        .node.context = mux,
        .process = format_part,
    };
}

/* ==================== [Static Functions] ================================== */

static esp_err_t format_part(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output)
{
    media_multipart_t *mux = context;
    if (mux == NULL || mux->buffer == NULL || input == NULL || input->data == NULL ||
            input->size == 0 || output == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const size_t overhead = MEDIA_MULTIPART_HEADROOM + MEDIA_MULTIPART_TAILROOM;
    if (mux->capacity < overhead || input->size > mux->capacity - overhead) {
        return ESP_ERR_INVALID_SIZE;
    }

    char header[MEDIA_MULTIPART_HEADROOM];
    int length = snprintf(header, sizeof(header), "--" MEDIA_MULTIPART_BOUNDARY
                          "\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n", input->size);
    if (length <= 0 || (size_t)length >= sizeof(header)) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* 编码器可直接写入预留头部后的空间；来自其他存储的 JPEG 也可作为输入。 */
    uint8_t *jpeg = mux->buffer + MEDIA_MULTIPART_HEADROOM;
    if (input->data != jpeg) {
        memmove(jpeg, input->data, input->size);
    }
    uint8_t *part = jpeg - (size_t)length;
    memcpy(part, header, (size_t)length);
    memcpy(jpeg + input->size, "\r\n", MEDIA_MULTIPART_TAILROOM);
    *output = (wt_pipeline_data_t) {
        .data = part,
        .size = (size_t)length + input->size + MEDIA_MULTIPART_TAILROOM,
    };
    return ESP_OK;
}
