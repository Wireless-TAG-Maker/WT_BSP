/**
 * @file ppa.h
 * @author Wireless-Tag
 * @brief 裁剪、缩放并旋转 RGB 或 YUV 图像，输出连续的 RGB888 帧。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_PPA_H
#define WT_MEDIA_PPA_H

/* ==================== [Includes] ========================================== */

#include <stddef.h>
#include <stdint.h>

#include "driver/ppa.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 从下游借用一块可覆盖写入的整帧 RGB888 缓冲。
 * @param[in,out] context 调用方提供的下游上下文，可以为空。
 * @param[out] pixels 成功时写入可供 PPA DMA 写入的首地址，按缓存行对齐。
 * @param[out] size 成功时写入实际可写容量，单位为字节，包含缓存行对齐填充。
 * @return ESP_OK 表示已经借到缓冲，其他错误由调用方回传。
 * @note 下游持有缓冲并保证它在整帧提交前可重复借用。处理失败后，下一帧会重新覆盖该缓冲。
 */
typedef esp_err_t (*media_ppa_get_buffer_t)(void *context, void **pixels, size_t *size);

/**
 * @brief 连续输入帧的内存像素格式。
 */
typedef enum {
    /**
     * @brief 蓝、绿、红各一个字节，对应 PPA RGB888 和 V4L2 BGR24。
     */
    MEDIA_PPA_RGB888,
    /**
     * @brief 小端 RGB565，每个像素高五位为红色，对应 PPA RGB565。
     */
    MEDIA_PPA_RGB565,
    /**
     * @brief P4 的 OUYY/EVYY 打包 YUV420，按两个像素、两行对齐。
     */
    MEDIA_PPA_YUV420,
} media_ppa_color_t;

/**
 * @brief 连续输入帧的裁剪窗口、旋转方向和 RGB888 输出布局。
 */
typedef struct {
    /**
     * @brief 输入整帧每行的像素数，也是 PPA 从一行跳至下一行的跨度。
     */
    uint16_t source_width;
    /**
     * @brief 输入整帧的高度，单位为像素。
     */
    uint16_t source_height;
    /**
     * @brief 裁剪区域左边缘在完整输入中的列号，从零开始。
     */
    uint16_t crop_x;
    /**
     * @brief 裁剪区域上边缘在完整输入中的行号，从零开始。
     */
    uint16_t crop_y;
    /**
     * @brief 裁剪区域的宽度，单位为像素。
     */
    uint16_t crop_width;
    /**
     * @brief 裁剪区域的高度，单位为像素。
     */
    uint16_t crop_height;
    /**
     * @brief 旋转后下游整帧的宽度，单位为像素。
     */
    uint16_t output_width;
    /**
     * @brief 旋转后下游整帧的高度，单位为像素。
     */
    uint16_t output_height;
    /**
     * @brief 水平缩放系数，单位为 1/16，有效范围 1 至 4095。
     */
    uint16_t scale_x_16ths;
    /**
     * @brief 垂直缩放系数，单位为 1/16，有效范围 1 至 4095。
     */
    uint16_t scale_y_16ths;
    /**
     * @brief 取得下游整帧输出缓冲的回调。
     */
    media_ppa_get_buffer_t get_buffer;
    /**
     * @brief 原样交给 get_buffer 的借用上下文，有效至关闭节点。
     */
    void *buffer_context;
    /**
     * @brief 逆时针旋转角度，默认 0；顺时针 90° 使用 PPA_SRM_ROTATION_ANGLE_270。
     */
    ppa_srm_rotation_angle_t rotation;
    /**
     * @brief 输入缓冲的像素格式，默认 RGB888。
     */
    media_ppa_color_t input_color;
    /**
     * @brief YUV 输入的量化范围，RGB 输入忽略。
     */
    ppa_color_range_t input_yuv_range;
    /**
     * @brief YUV 与 RGB 之间的颜色转换标准，RGB 输入忽略。
     */
    ppa_color_conv_std_rgb_yuv_t input_yuv_std;
    /**
     * @brief 尺寸模式的中间条带。调用方提供可供 CPU 写入和 PPA DMA 读取、按缓存行对齐的独占缓冲，持有至关闭。
     * @note PPA 能精确完成整帧时可为空；分条时用于保存采样表和两块交替使用的输入条带。
     */
    void *scratch;
    /**
     * @brief scratch 的可写字节数，按 DMA 缓存行大小向上对齐。较大的缓冲减少每帧的 PPA 事务数。
     */
    size_t scratch_size;
} media_ppa_config_t;

/**
 * @brief 调用方静态分配并零初始化的节点。各成员由节点维护。
 */
typedef struct {
    /**
     * @brief 打开时保存的配置副本，回调上下文归调用方。
     */
    media_ppa_config_t config;
    /**
     * @brief 节点持有的 SRM 客户端，关闭成功后清空。
     */
    ppa_client_handle_t client;
    /**
     * @brief 每条预采样缓冲可容纳的输入行数；零表示整帧直接由 PPA 处理。
     */
    uint16_t strip_rows;
    /**
     * @brief 送入 PPA 前的图像宽度，单位为像素。
     */
    uint16_t sample_width;
    /**
     * @brief 送入 PPA 前的图像高度，单位为像素。
     */
    uint16_t sample_height;
    /**
     * @brief 预计算的横向连续复制段数。
     */
    uint16_t run_count;
    /**
     * @brief 保存在 scratch 内的源字节偏移与复制长度，每段两个 uint16_t。
     */
    uint16_t *runs;
    /**
     * @brief 保存在 scratch 内的源行号，每个独立像素行或色度行组一项。
     */
    uint16_t *source_rows;
    /**
     * @brief 交替供 CPU 写入和 PPA 读取的两块 DMA 条带，均位于调用方的 scratch 中。
     */
    uint8_t *strips[2];
    /**
     * @brief 节点持有的静态 DMA 完成信号量存储，节点应位于内部可访问 RAM。
     */
    StaticSemaphore_t event_storage;
    /**
     * @brief ISR 通知调用任务条带读取完成的信号量，仅在分条模式使用。
     */
    SemaphoreHandle_t event;
} media_ppa_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 校验裁剪窗口和两个轴的实际输出尺寸，注册 PPA 客户端。
 * @param[in,out] node 调用方的零初始化节点，所有接口须串行调用。
 * @param[in] config 图像布局及缓冲提供者，配置按值复制，引用的资源须保持至关闭成功。
 * @retval ESP_OK 配置已生效。
 * @retval ESP_ERR_INVALID_ARG 指针、区域、尺寸、缩放系数或输出几何关系无效。
 * @retval ESP_ERR_INVALID_STATE 节点已经打开。
 * @return 注册硬件客户端时的其他 ESP-IDF 错误。
 */
esp_err_t media_ppa_open(media_ppa_t *node, const media_ppa_config_t *config);

/**
 * @brief 以完整裁剪窗口和旋转后的目标尺寸配置节点，横纵像素间距可独立调整。
 * @param[in,out] node 调用方的零初始化节点，所有接口须串行调用。
 * @param[in] config 图像布局、输出缓冲提供者和可选的 DMA 条带缓冲，引用的资源须保持至关闭成功。
 * @retval ESP_OK 配置已复制。单次 PPA 无法精确匹配目标比例时，先按整幅像素中心取最近邻输入组，
 *                同时由 PPA 对上一条带降采样、旋转并转换为 RGB888。YUV420 每组为共享色度的 2×2 像素。
 * @retval ESP_ERR_INVALID_ARG 指针、尺寸、旋转或输入格式无效，或分条所需的缓冲为空。
 * @retval ESP_ERR_INVALID_SIZE scratch 装不下采样表和两个满足输入行对齐的条带。
 * @retval ESP_ERR_INVALID_STATE 节点已经打开。
 * @return 注册硬件客户端时的其他 ESP-IDF 错误。
 * @note 此入口根据尺寸推导倍率，忽略 scale_x_16ths、scale_y_16ths。
 */
esp_err_t media_ppa_open_resize(media_ppa_t *node, const media_ppa_config_t *config);

/**
 * @brief 裁剪、缩放并旋转一帧。借用下游缓冲一次，完整生成后才交给下游。
 * @param[in,out] context 已打开的 media_ppa_t 对象。
 * @param[in] input 借用的完整输入帧，像素格式与配置一致。其缓冲在调用期间保持有效，并与下游缓冲分离。
 * @param[out] output 成功时指向下游缓冲的数据区，有效至下游消费完成，长度为有效 RGB888 像素字节数。接入 DMA 的消费者按其驱动要求回写缓存。
 * @retval ESP_OK 整帧写入完成，可以交给下游。
 * @retval ESP_ERR_INVALID_STATE 节点尚未打开。
 * @retval ESP_ERR_INVALID_ARG 指针无效、缓冲重叠或未满足硬件 DMA 对齐要求。
 * @retval ESP_ERR_INVALID_SIZE 输入长度与配置不符或下游缓冲容量不足。
 * @return 缓冲获取回调或 PPA 事务的其他错误；失败时不发布部分成像的数据。
 */
esp_err_t media_ppa_process(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output);

/**
 * @brief 注销 SRM 客户端，解除对配置中各资源的借用。
 * @param[in,out] node 已停止使用的节点，可重复关闭。
 * @retval ESP_OK 节点已关闭，可重新配置和打开。
 * @retval ESP_ERR_INVALID_ARG 节点指针为空。
 * @return 底层注销错误。失败时节点保留客户端句柄，可稍后重试。
 */
esp_err_t media_ppa_close(media_ppa_t *node);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_MEDIA_PPA_H
