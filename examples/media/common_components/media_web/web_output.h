/**
 * @file web_output.h
 * @author Wireless-Tag
 * @brief 将管线输出的完整媒体分段通过一路 HTTP 会话发送给浏览器。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef MEDIA_WEB_OUTPUT_H
#define MEDIA_WEB_OUTPUT_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

#define MEDIA_WEB_QUEUE_DEPTH 16U
#define MEDIA_WEB_INIT_BYTES 1024U
#define MEDIA_WEB_CODEC_BYTES 64U
#define MEDIA_WEB_STACK_BYTES 4096U

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 在生产者任务中查询上游刚输出的分段是否为可独立起播的位置。
 * @param[in] context 配置中借用的封装节点上下文。
 * @param[out] init 初始化数据的借用地址，缺省为 NULL。
 * @param[out] init_size 初始化数据的有效字节数，最大为 MEDIA_WEB_INIT_BYTES。
 * @param[out] codec 可选的格式描述字符串，含末尾零字节最多 MEDIA_WEB_CODEC_BYTES 字节。
 * @return 当前分段可以独立起播时返回 true，否则返回 false。
 * @note 输出地址至少在本次管线 consume 返回前有效。会话首个起播单元的元数据会被复制，
 *       固定格式的预览可在清空待发队列后从后续起播单元恢复。
 */
typedef bool (*web_output_describe_t)(void *context, const uint8_t **init, size_t *init_size, const char **codec);

/**
 * @brief 单客户端 HTTP 节点配置。所有字符串与静态缓冲均由调用方持有到 deinit 成功。
 */
typedef struct {
    /**
     * @brief 首页 HTML 的起始地址，启动至清理期间保持有效。
     */
    const uint8_t *page;
    /**
     * @brief 首页有效字节数。
     */
    size_t page_size;
    /**
     * @brief 接受预览 GET 请求的 URI 路径，例如 /live。
     */
    const char *stream_uri;
    /**
     * @brief 完整流的 HTTP Content-Type。
     */
    const char *content_type;
    /**
     * @brief 可选的响应头名，值由 describe 提供；NULL 表示省略该响应头。
     */
    const char *codec_header;
    /**
     * @brief 调用方静态提供的待发送流缓冲区。
     */
    uint8_t *queue;
    /**
     * @brief 队列字节容量，至少可容纳一个最大分段。
     */
    size_t queue_capacity;
    /**
     * @brief 与 queue 互不重叠的静态缓冲，发送期间由网络任务独占。
     */
    uint8_t *send_buffer;
    /**
     * @brief 发送缓冲区容量，单位字节；超出容量的分段会被跳过。
     */
    size_t send_capacity;
    /**
     * @brief 为 true 时仅保留最新的可起播分段，适合每个分段都可独立展示的流。
     */
    bool latest_only;
    /**
     * @brief 封装节点借给 describe 的上下文，保持有效直至管线停止。
     */
    void *format_context;
    /**
     * @brief 可选的起播信息查询。NULL 表示每个分段均可独立展示，且无需初始化数据。
     */
    web_output_describe_t describe;
} web_output_sink_config_t;

/**
 * @brief 调用方静态分配并零初始化的节点。运行时字段由组件管理。
 */
typedef struct {
    /**
     * @brief 借用调用方资源的配置副本；等容量的最新分段模式可交换两个缓冲地址。
     */
    web_output_sink_config_t config;
    /**
     * @brief 每个待发送分段的完整字节数。
     */
    size_t lengths[MEDIA_WEB_QUEUE_DEPTH];
    /**
     * @brief 环形描述表中最早待发分段的索引。
     */
    size_t head;
    /**
     * @brief 待发送的完整分段个数。
     */
    size_t count;
    /**
     * @brief 待发数据在环形字节缓冲区中的起始偏移。
     */
    size_t read_offset;
    /**
     * @brief 队列已占用的总字节数。
     */
    size_t queued_bytes;
    /**
     * @brief 连接建立或队列溢出后，等待上游给出可独立起播的分段。
     */
    bool wait_for_sync;
    /**
     * @brief 当前会话的响应头和初始化数据已保存，直至会话结束保持有效。
     */
    bool have_start_info;
    /**
     * @brief 复制的会话初始化段，由发送任务先于首个媒体分段发出。
     */
    uint8_t init[MEDIA_WEB_INIT_BYTES];
    /**
     * @brief 当前会话初始化段的字节数，零表示空。
     */
    size_t init_size;
    /**
     * @brief 描述本会话流格式的可选 HTTP 响应头值。
     */
    char codec[MEDIA_WEB_CODEC_BYTES];
    /**
     * @brief 队列和会话状态的互斥锁存储。
     */
    StaticSemaphore_t lock_storage;
    /**
     * @brief 初始化到清理期间使用的互斥锁。
     */
    SemaphoreHandle_t lock;
    /**
     * @brief 等待发送任务退出的信号量存储。
     */
    StaticSemaphore_t exited_storage;
    /**
     * @brief 任务退出信号。
     */
    SemaphoreHandle_t exited;
    /**
     * @brief 等待当前会话释放的信号量存储。
     */
    StaticSemaphore_t released_storage;
    /**
     * @brief 会话结束信号。
     */
    SemaphoreHandle_t released;
    /**
     * @brief 独立于采集管线的发送任务控制块。
     */
    StaticTask_t task_storage;
    /**
     * @brief 内部 RAM 中的静态发送栈。
     */
    StackType_t stack[MEDIA_WEB_STACK_BYTES / sizeof(StackType_t)];
    /**
     * @brief 正在运行的任务，清理后为 NULL。
     */
    TaskHandle_t task;
    /**
     * @brief 服务首页和流控制请求的 HTTP 服务。
     */
    httpd_handle_t server;
    /**
     * @brief 当前交由发送任务完成的异步 HTTP 请求。
     */
    httpd_req_t *request;
    /**
     * @brief 当前页面的会话标识，用于匹配停止请求。
     */
    char viewer[24];
    /**
     * @brief 当前页面已请求结束预览。
     */
    bool cancel_requested;
    /**
     * @brief 节点正在清理，拒绝新请求。
     */
    bool stopping;
} web_output_sink_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 初始化供单个管线生产者与一个 HTTP 客户端使用的节点。
 * @param[in,out] sink 调用方持有的零初始化节点。
 * @param[in] config 页面、传输参数及互不重叠的静态缓冲区，节点复制配置并借用缓冲区。
 * @retval ESP_OK 初始化成功。
 * @retval ESP_ERR_INVALID_ARG 对象、页面、流配置、缓冲地址或容量无效。
 * @retval ESP_ERR_INVALID_STATE 节点已初始化。
 */
esp_err_t web_output_sink_init(web_output_sink_t *sink, const web_output_sink_config_t *config);

/**
 * @brief 取得管线接收节点，每次 consume 输入一个完整封装分段。
 * @param[in,out] sink 初始化成功的节点，应用须在管线停止后再清理它。
 * @return 按值返回的接收节点，传入 NULL 时返回空描述。
 */
wt_pipeline_sink_t web_output_sink_node(web_output_sink_t *sink);

/**
 * @brief 在已初始化的网络接口上启动 HTTP 服务和独立发送任务。
 * @param[in,out] sink 已初始化的节点，调用方串行管理其生命周期。
 * @retval ESP_OK 服务运行中。
 * @retval ESP_ERR_INVALID_ARG 对象为空。
 * @retval ESP_ERR_INVALID_STATE 节点未初始化、已启动或正在清理。
 * @retval ESP_ERR_NO_MEM 发送任务创建失败。
 * @return HTTP 服务报告的其他错误。启动失败后可调用 deinit 清理。
 */
esp_err_t web_output_sink_start(web_output_sink_t *sink);

/**
 * @brief 结束客户端会话、等待发送任务退出并释放 HTTP 服务。
 * @param[in,out] sink 调用方持有的节点。先停止管线生产者，再串行执行清理。
 * @retval ESP_OK 对象已清零，可复用其存储及借用的缓冲区。
 * @retval ESP_ERR_INVALID_ARG 对象为空。
 * @return HTTP 清理错误，保留其句柄供重试。
 */
esp_err_t web_output_sink_deinit(web_output_sink_t *sink);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif /* MEDIA_WEB_OUTPUT_H */
