/**
 * @file uvc_output.h
 * @author Wireless-Tag
 * @brief 借用 MJPEG 帧的通用高速 UVC 输出节点。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_UVC_OUTPUT_H
#define WT_MEDIA_UVC_OUTPUT_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief MJPEG 模式及调用方持有的 USB 传输缓冲配置。
 */
typedef struct {
    /**
     * @brief 向 USB 主机声明的帧宽，单位为像素。
     */
    unsigned width;

    /**
     * @brief 向 USB 主机声明的帧高，单位为像素。
     */
    unsigned height;

    /**
     * @brief 向 USB 主机声明的帧率，单位为帧每秒。
     */
    unsigned fps;

    /**
     * @brief 调用方持有的静态缓冲区，专供 USB 传输使用。
     */
    uint8_t *transfer_buffer;

    /**
     * @brief USB 传输缓冲容量，也是允许的单帧 JPEG 字节数上限。
     */
    uint32_t transfer_capacity;

    /**
     * @brief 等待 JPEG 就绪或等待 USB 借走帧的超时，单位为毫秒。
     *
     * 取值须为正数。USB 借走 JPEG 后，即使超时或视频流已结束，
     * 节点也须等待 USB 完成复制并归还帧。
     */
    uint32_t frame_timeout_ms;
} uvc_output_sink_config_t;

/**
 * @brief 调用方为一个 MJPEG 输出节点提供的静态存储。
 *
 * 首次使用前须清零，所有字段由组件实现维护。
 */
typedef struct {
    /**
     * @brief 已复制到对象内的模式和传输配置。
     */
    uvc_output_sink_config_t config;
    /**
     * @brief 帧交接互斥锁的静态存储。
     */
    StaticSemaphore_t lock_storage;
    /**
     * @brief 帧交接通知事件组的静态存储。
     */
    StaticEventGroup_t events_storage;
    /**
     * @brief 帧交接互斥锁句柄，初始化前为 NULL。
     */
    SemaphoreHandle_t lock;
    /**
     * @brief 帧交接通知事件组句柄。
     */
    EventGroupHandle_t events;
    /**
     * @brief 等待交接的 JPEG 数据视图，没有待交接帧时为空。
     */
    wt_pipeline_data_t frame;
    /**
     * @brief 视频流变更序号，用于终止上一次流配置下的取帧等待。
     */
    uint32_t stream_generation;
    /**
     * @brief 节点是否已记录收到的第一帧 JPEG。
     */
    bool first_frame_seen;
    /**
     * @brief 当前 USB 视频流是否允许借用帧。
     */
    bool streaming;
    /**
     * @brief USB 驱动是否已借用当前 JPEG 进行复制。
     */
    bool borrowed;
    /**
     * @brief USB 设备是否已使用本节点启动。
     */
    bool started;
} uvc_output_sink_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 初始化 MJPEG 输出节点的静态同步对象。
 *
 * 应用持有节点对象和传输缓冲区。初始化、启动 USB 和反初始化应与其他生命周期操作串行执行。
 *
 * @param[in,out] sink 调用方持有的静态对象，首次使用前须清零。
 * @param[in] config 配置内容复制到 @p sink。传输缓冲区须保持有效直至节点反初始化，
 *                   USB 启动成功后则须在应用的整个运行期间保持有效。
 * @retval ESP_OK 输出节点已就绪，可以接入管线。
 * @retval ESP_ERR_INVALID_ARG 必需的参数或配置值无效。
 * @retval ESP_ERR_INVALID_STATE 输出节点已初始化。
 * @retval ESP_ERR_NO_MEM 静态同步对象初始化失败。
 */
esp_err_t uvc_output_sink_init(uvc_output_sink_t *sink, const uvc_output_sink_config_t *config);

/**
 * @brief 为单生产者管线提供输出节点描述符。
 *
 * 节点从生产任务接收完整的 JPEG 数据视图，并记录收到的第一帧。USB 未开流时丢弃帧。
 * 开流后，消费调用可能阻塞，直至 USB 驱动完成复制或不再接收该帧。
 * JPEG 缓冲区由生产者持有，须保持有效直至消费调用返回。
 *
 * @param[in,out] sink 已初始化的输出节点，管线在其生命周期内借用此对象。
 * @return 指定输出节点的描述符。
 */
wt_pipeline_sink_t uvc_output_sink_node(uvc_output_sink_t *sink);

/**
 * @brief 使用该节点启动唯一的高速 USB 设备。
 *
 * 从应用的启动任务调用。启动成功后节点和传输缓冲区须在应用的整个运行期间保持有效。
 *
 * @param[in,out] sink 已初始化且能够提供完整 JPEG 帧的输出节点。
 * @retval ESP_OK USB 输出已初始化。
 * @retval ESP_ERR_INVALID_ARG 输出节点指针为 NULL。
 * @retval ESP_ERR_INVALID_STATE 输出节点未初始化或 UVC 已启动。
 * @return USB 设备配置或初始化时返回的其他错误。
 */
esp_err_t uvc_output_sink_start(uvc_output_sink_t *sink);

/**
 * @brief USB 启动前发生回滚时，释放已配置的输出节点资源。
 *
 * 调用前须停止管线。节点对象和缓冲区仍由调用方持有。
 *
 * @param[in,out] sink 静态输出节点对象，成功后复位。
 * @retval ESP_OK 输出节点已复位或此前尚未初始化。
 * @retval ESP_ERR_INVALID_ARG 输出节点指针为 NULL。
 * @retval ESP_ERR_INVALID_STATE USB 已启动或仍有帧在使用中。
 */
esp_err_t uvc_output_sink_deinit(uvc_output_sink_t *sink);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif /* WT_MEDIA_UVC_OUTPUT_H */
