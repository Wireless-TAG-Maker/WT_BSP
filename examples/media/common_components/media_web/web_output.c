/**
 * @file web_output.c
 * @author Wireless-Tag
 * @brief 将管线已封装的完整分段通过独立 HTTP 发送任务发布给浏览器。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "web_output.h"

#include <errno.h>
#include <string.h>
#include "esp_log.h"
#include "lwip/sockets.h"

/* ==================== [Defines] =========================================== */

#define FRAME_WAIT_MS 2500U
#define SEND_TIMEOUT_S 2U
#define STREAM_PRIORITY 4U

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t consume_frame(void *context, const wt_pipeline_data_t *input);
static void reset_queue(web_output_sink_t *sink);
static esp_err_t enqueue_packet(web_output_sink_t *sink, const uint8_t *bytes, size_t size);
static esp_err_t save_start_info(web_output_sink_t *sink, const uint8_t *init, size_t init_size, const char *codec);
static esp_err_t serve_page(httpd_req_t *request);
static esp_err_t serve_favicon(httpd_req_t *request);
static esp_err_t serve_stream(httpd_req_t *request);
static esp_err_t stop_stream(httpd_req_t *request);
static void read_viewer(httpd_req_t *request, char *viewer, size_t capacity);
static int send_stream_data(httpd_handle_t server, int socket, const char *data, size_t size, int flags);
static void stream_task(void *context);
static void send_stream(web_output_sink_t *sink, httpd_req_t *request);
static size_t dequeue_packet(web_output_sink_t *sink, bool *stopping);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "media_web";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t web_output_sink_init(web_output_sink_t *sink, const web_output_sink_config_t *config)
{
    if (sink == NULL || config == NULL || config->page == NULL || config->page_size == 0 ||
            config->stream_uri == NULL || config->stream_uri[0] != '/' ||
            config->content_type == NULL || config->content_type[0] == '\0' ||
            config->queue == NULL || config->send_buffer == NULL || config->send_capacity == 0 ||
            config->queue_capacity < config->send_capacity ||
            (config->codec_header != NULL && (config->codec_header[0] == '\0' || config->describe == NULL))) {
        return ESP_ERR_INVALID_ARG;
    }
    const uintptr_t queue = (uintptr_t)config->queue;
    const uintptr_t send = (uintptr_t)config->send_buffer;
    if ((queue <= send && send - queue < config->queue_capacity) ||
            (send < queue && queue - send < config->send_capacity)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->lock != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    sink->config = *config;
    sink->wait_for_sync = true;
    sink->lock = xSemaphoreCreateMutexStatic(&sink->lock_storage);
    sink->exited = xSemaphoreCreateBinaryStatic(&sink->exited_storage);
    sink->released = xSemaphoreCreateBinaryStatic(&sink->released_storage);
    return ESP_OK;
}

wt_pipeline_sink_t web_output_sink_node(web_output_sink_t *sink)
{
    if (sink == NULL) {
        return (wt_pipeline_sink_t){0};
    }
    return (wt_pipeline_sink_t){
        .node.context = sink,
        .consume = consume_frame,
    };
}

esp_err_t web_output_sink_start(web_output_sink_t *sink)
{
    if (sink == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->lock == NULL || sink->task != NULL || sink->server != NULL || sink->stopping) {
        return ESP_ERR_INVALID_STATE;
    }

    sink->task = xTaskCreateStatic(stream_task, "media_web", MEDIA_WEB_STACK_BYTES, sink,
                                   STREAM_PRIORITY, sink->stack, &sink->task_storage);
    if (sink->task == NULL) {
        return ESP_ERR_NO_MEM;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable = true;
    config.send_wait_timeout = SEND_TIMEOUT_S;
    esp_err_t ret = httpd_start(&sink->server, &config);
    if (ret != ESP_OK) {
        return ret;
    }

    const httpd_uri_t routes[] = {
        { .uri = "/", .method = HTTP_GET, .handler = serve_page, .user_ctx = sink },
        { .uri = "/favicon.ico", .method = HTTP_GET, .handler = serve_favicon },
        { .uri = sink->config.stream_uri, .method = HTTP_GET, .handler = serve_stream, .user_ctx = sink },
        { .uri = "/stream/stop", .method = HTTP_POST, .handler = stop_stream, .user_ctx = sink },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        ret = httpd_register_uri_handler(sink->server, &routes[i]);
        if (ret != ESP_OK) {
            return ret;
        }
    }
    return ESP_OK;
}

esp_err_t web_output_sink_deinit(web_output_sink_t *sink)
{
    if (sink == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->lock == NULL) {
        return ESP_OK;
    }

    xSemaphoreTake(sink->lock, portMAX_DELAY);
    sink->stopping = true;
    xSemaphoreGive(sink->lock);
    /* 异步请求在关闭 HTTP 服务器之前交还，避免工作任务持有已销毁的会话。 */
    if (sink->task != NULL) {
        xTaskNotifyGive(sink->task);
        xSemaphoreTake(sink->exited, portMAX_DELAY);
        /* 双核上等任务真正挂起后，再删除任务并复用调用方的静态任务内存。 */
        while (eTaskGetState(sink->task) != eSuspended) {
            vTaskDelay(1);
        }
        vTaskDelete(sink->task);
        sink->task = NULL;
    }
    if (sink->server != NULL) {
        esp_err_t ret = httpd_stop(sink->server);
        if (ret != ESP_OK) {
            return ret;
        }
    }

    vSemaphoreDelete(sink->released);
    vSemaphoreDelete(sink->exited);
    vSemaphoreDelete(sink->lock);
    memset(sink, 0, sizeof(*sink));
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

/* 调用方持锁。清除积压单元后，从上游标记的下一个可起播分段恢复。 */
static void reset_queue(web_output_sink_t *sink)
{
    sink->head = 0;
    sink->count = 0;
    sink->read_offset = 0;
    sink->queued_bytes = 0;
    sink->wait_for_sync = true;
}

/* 会话一旦取得元数据，直到发送任务主动归还请求前均可在锁外读取。 */
static esp_err_t save_start_info(web_output_sink_t *sink, const uint8_t *init, size_t init_size, const char *codec)
{
    size_t codec_length = codec == NULL ? 0 : strnlen(codec, sizeof(sink->codec));
    if (init_size > sizeof(sink->init) || codec_length == sizeof(sink->codec)) {
        return ESP_ERR_INVALID_SIZE;
    }
    if ((init_size != 0 && init == NULL) || (sink->config.codec_header != NULL && !codec_length)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (init_size != 0) {
        memcpy(sink->init, init, init_size);
    }
    if (codec_length != 0) {
        memcpy(sink->codec, codec, codec_length);
    }
    sink->codec[codec_length] = '\0';
    sink->init_size = init_size;
    sink->have_start_info = true;
    return ESP_OK;
}

/* 生产者串行调用。下游仅在本次回调内借用分段和附加信息。 */
static esp_err_t enqueue_packet(web_output_sink_t *sink, const uint8_t *bytes, size_t size)
{
    const web_output_sink_config_t *config = &sink->config;
    const uint8_t *init = NULL;
    const char *codec = NULL;
    size_t init_size = 0;
    bool sync = config->describe == NULL || config->describe(config->format_context, &init, &init_size, &codec);
    if ((config->latest_only && sink->count != 0) || sink->count == MEDIA_WEB_QUEUE_DEPTH ||
            size > config->queue_capacity - sink->queued_bytes || size > config->send_capacity) {
        reset_queue(sink);
    }
    if (size > config->send_capacity || (sink->wait_for_sync && !sync)) {
        return ESP_OK;
    }
    if (!sink->have_start_info) {
        esp_err_t ret = save_start_info(sink, init, init_size, codec);
        if (ret != ESP_OK) {
            return ret;
        }
    }

    /* 上游下一次 process 会复用输出缓冲，整段在 consume 返回前复制完毕。 */
    const size_t capacity = config->queue_capacity;
    const size_t offset = (sink->read_offset + sink->queued_bytes) % capacity;
    const size_t first = size < capacity - offset ? size : capacity - offset;
    memcpy(config->queue + offset, bytes, first);
    memcpy(config->queue, bytes + first, size - first);
    const size_t tail = (sink->head + sink->count) % MEDIA_WEB_QUEUE_DEPTH;
    sink->lengths[tail] = size;
    sink->queued_bytes += size;
    ++sink->count;
    sink->wait_for_sync = false;
    xTaskNotifyGive(sink->task);
    return ESP_OK;
}

static esp_err_t consume_frame(void *context, const wt_pipeline_data_t *input)
{
    web_output_sink_t *sink = context;
    if (sink == NULL || sink->lock == NULL || input == NULL || input->data == NULL || input->size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t ret = ESP_OK;
    xSemaphoreTake(sink->lock, portMAX_DELAY);
    if (sink->request != NULL && !sink->cancel_requested && !sink->stopping) {
        ret = enqueue_packet(sink, input->data, input->size);
    }
    xSemaphoreGive(sink->lock);
    return ret;
}

static esp_err_t serve_page(httpd_req_t *request)
{
    const web_output_sink_t *sink = request->user_ctx;
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, (const char *)sink->config.page, sink->config.page_size);
}

static esp_err_t serve_favicon(httpd_req_t *request)
{
    httpd_resp_set_status(request, "204 No Content");
    return httpd_resp_send(request, NULL, 0);
}

static esp_err_t serve_stream(httpd_req_t *request)
{
    web_output_sink_t *sink = request->user_ctx;
    xSemaphoreTake(sink->lock, portMAX_DELAY);
    if (sink->stopping || sink->request != NULL) {
        xSemaphoreGive(sink->lock);
        httpd_resp_set_status(request, "503 Service Unavailable");
        return httpd_resp_sendstr(request, "Preview in use");
    }

    esp_err_t ret = httpd_sess_set_send_override(request->handle, httpd_req_to_sockfd(request), send_stream_data);
    if (ret == ESP_OK) {
        /* 交接请求后让 HTTP 任务继续服务首页，慢速浏览器由发送任务独立处理。 */
        ret = httpd_req_async_handler_begin(request, &sink->request);
    }
    if (ret == ESP_OK) {
        xSemaphoreTake(sink->released, 0);
        read_viewer(request, sink->viewer, sizeof(sink->viewer));
        sink->cancel_requested = false;
        sink->have_start_info = false;
        reset_queue(sink);
        xTaskNotifyGive(sink->task);
    }
    xSemaphoreGive(sink->lock);
    return ret;
}

static esp_err_t stop_stream(httpd_req_t *request)
{
    web_output_sink_t *sink = request->user_ctx;
    char viewer[sizeof(sink->viewer)];
    read_viewer(request, viewer, sizeof(viewer));

    xSemaphoreTake(sink->lock, portMAX_DELAY);
    const bool cancel = sink->request != NULL && viewer[0] != '\0' && strcmp(viewer, sink->viewer) == 0;
    if (cancel) {
        sink->cancel_requested = true;
        /* 等待下一个起播分段时，停止请求也需要能立即唤醒发送任务。 */
        xTaskNotifyGive(sink->task);
    }
    xSemaphoreGive(sink->lock);

    if (cancel && xSemaphoreTake(sink->released, pdMS_TO_TICKS(FRAME_WAIT_MS)) != pdTRUE) {
        httpd_resp_set_status(request, "503 Service Unavailable");
        return httpd_resp_sendstr(request, "Preview stopping");
    }
    httpd_resp_set_status(request, "204 No Content");
    return httpd_resp_send(request, NULL, 0);
}

static void read_viewer(httpd_req_t *request, char *viewer, size_t capacity)
{
    char query[128];
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
            httpd_query_key_value(query, "viewer", viewer, capacity) != ESP_OK) {
        viewer[0] = '\0';
    }
}

static int send_stream_data(httpd_handle_t server, int socket, const char *data, size_t size, int flags)
{
    (void)server;
    const int sent = send(socket, data, size, flags);
    if (sent >= 0) {
        return sent;
    }

    /* 浏览器停止预览时可能直接关闭仍在发送数据的连接。 */
    const int error = errno;
    if (error != ECONNRESET && error != EPIPE && error != ENOTCONN) {
        ESP_LOGW(TAG, "Preview send failed, errno=%d", error);
    }
    return error == EAGAIN || error == EINTR ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
}

static void stream_task(void *context)
{
    web_output_sink_t *sink = context;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        xSemaphoreTake(sink->lock, portMAX_DELAY);
        httpd_req_t *request = sink->request;
        bool stopping = sink->stopping;
        xSemaphoreGive(sink->lock);

        if (request != NULL) {
            const int socket = httpd_req_to_sockfd(request);
            if (!stopping) {
                send_stream(sink, request);
            }
            /* 在异步请求仍持有会话时发出 FIN，再由 HTTP 服务器回收连接。 */
            if (socket >= 0) {
                shutdown(socket, SHUT_WR);
            }
            httpd_req_async_handler_complete(request);
            xSemaphoreTake(sink->lock, portMAX_DELAY);
            sink->request = NULL;
            reset_queue(sink);
            stopping = sink->stopping;
            xSemaphoreGive(sink->released);
            xSemaphoreGive(sink->lock);
        }
        if (stopping) {
            break;
        }
    }

    xSemaphoreGive(sink->exited);
    vTaskSuspend(NULL);
}

/* 发送任务在锁内独占一份完整分段，然后在锁外访问套接字。 */
static size_t dequeue_packet(web_output_sink_t *sink, bool *stopping)
{
    xSemaphoreTake(sink->lock, portMAX_DELAY);
    *stopping = sink->stopping || sink->cancel_requested;
    size_t size = 0;
    if (sink->count != 0 && !*stopping) {
        web_output_sink_config_t *config = &sink->config;
        size = sink->lengths[sink->head];
        if (config->latest_only && config->queue_capacity == config->send_capacity) {
            /* 最新分段始终从偏移零排队，发送期间生产者可立即使用交换后的另一块缓冲。 */
            uint8_t *packet = config->queue;
            config->queue = config->send_buffer;
            config->send_buffer = packet;
        } else {
            const size_t remaining = config->queue_capacity - sink->read_offset;
            const size_t first = size < remaining ? size : remaining;
            memcpy(config->send_buffer, config->queue + sink->read_offset, first);
            memcpy(config->send_buffer + first, config->queue, size - first);
        }
        sink->queued_bytes -= size;
        sink->head = (sink->head + 1U) % MEDIA_WEB_QUEUE_DEPTH;
        --sink->count;
        sink->read_offset = sink->count == 0 ? 0 : (sink->read_offset + size) % config->queue_capacity;
    }
    xSemaphoreGive(sink->lock);
    return size;
}

static void send_stream(web_output_sink_t *sink, httpd_req_t *request)
{
    const web_output_sink_config_t *config = &sink->config;
    httpd_resp_set_type(request, config->content_type);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "Connection", "close");
    bool first = true;
    for (;;) {
        bool stopping;
        const size_t size = dequeue_packet(sink, &stopping);
        if (size == 0) {
            if (stopping || ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FRAME_WAIT_MS)) == 0) {
                httpd_resp_send_chunk(request, NULL, 0);
                return;
            }
            continue;
        }
        if (first) {
            /* 响应头须在第一次 HTTP 分块写入之前设置。每个新连接单独发送初始化段。 */
            if (config->codec_header != NULL &&
                    httpd_resp_set_hdr(request, config->codec_header, sink->codec) != ESP_OK) {
                return;
            }
            if (sink->init_size != 0 &&
                    httpd_resp_send_chunk(request, (const char *)sink->init, sink->init_size) != ESP_OK) {
                return;
            }
            first = false;
        }
        if (httpd_resp_send_chunk(request, (const char *)config->send_buffer, size) != ESP_OK) {
            return;
        }
    }
}
