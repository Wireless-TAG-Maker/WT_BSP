/**
 * @file color_node.h
 * @author Wireless-Tag
 * @brief 从固定格式的图像帧中采样并提取画面代表色。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_COLOR_NODE_H
#define WT_MEDIA_COLOR_NODE_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 按红、绿、蓝顺序排列的三个连续 8 位通道。
 */
typedef struct {
    /**
     * @brief 红色通道，范围为 0 到 255。
     */
    uint8_t r;

    /**
     * @brief 绿色通道，范围为 0 到 255。
     */
    uint8_t g;

    /**
     * @brief 蓝色通道，范围为 0 到 255。
     */
    uint8_t b;
} media_color_rgb_t;

/**
 * @brief 从指定帧布局中解码一个采样像素。
 * @param[in] row 只读像素行的起始地址，仅在本次调用中借用。
 * @param[in] x 从零开始的像素列号，小于配置的帧宽度。
 * @return 解码后的 RGB 通道值，各通道范围为 0 到 255。
 * @note 调用方须确保解码器的读取范围在配置的行跨度内，包括解码时可能需要的相邻字节。
 */
typedef media_color_rgb_t (*media_color_read_pixel_t)(const uint8_t *row, uint32_t x);

/**
 * @brief 取色节点在本次配置下使用的图像布局。
 */
typedef struct {
    /**
     * @brief 每行像素数，须大于零。
     */
    uint32_t width;

    /**
     * @brief 每帧行数，须大于零。
     */
    uint32_t height;

    /**
     * @brief 每行所占字节数，包含行尾填充，须大于零。
     */
    size_t stride;

    /**
     * @brief 必须提供的解码器，须与帧布局和行跨度匹配。
     */
    media_color_read_pixel_t read_pixel;
} media_color_config_t;

/**
 * @brief 调用方持有的取色节点存储。调用方可读取字段，字段由节点接口更新。
 */
typedef struct {
    /**
     * @brief 初始化时复制到节点的帧布局。
     */
    media_color_config_t config;

    /**
     * @brief 预期帧大小，单位为字节。未初始化时为零。
     */
    size_t frame_size;

    /**
     * @brief 上次采样的时间戳，以启动后的微秒数表示。
     */
    int64_t sampled_at_us;

    /**
     * @brief 是否已经从至少一帧更新主色和次色。
     */
    bool has_sample;

    /**
     * @brief 当前是否选中次色。
     */
    bool show_secondary;

    /**
     * @brief 最近一次采样得到的主色和次色，尚未进行亮度映射。
     */
    media_color_rgb_t palette[2];

    /**
     * @brief 由节点保存、供下游借用的输出字节。
     */
    media_color_rgb_t output;
} media_color_node_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 按指定图像布局初始化取色节点。
 * @param[out] node 调用方持有的节点存储，管线使用期间须保持有效。
 * @param[in] config 图像布局，初始化成功后复制到节点。
 * @retval ESP_OK 节点已就绪，初始颜色为黑色。
 * @retval ESP_ERR_INVALID_ARG 指针、帧尺寸、行跨度或解码器无效，或帧大小超出可表示范围。
 * @note 接入管线前先初始化。在推进管线的任务中串行调用取色和选色接口。节点无需释放底层资源。
 */
esp_err_t media_color_init(media_color_node_t *node, const media_color_config_t *config);

/**
 * @brief 每隔至少 200 ms 采样一帧，并输出当前选中的颜色。
 * @param[in,out] context 用作处理节点上下文的已初始化 media_color_node_t。
 * @param[in] input 借用的只读图像帧，长度须等于行跨度乘以帧高度。
 * @param[out] output 借用的三字节 RGB 视图，跳过采样时为空。
 *                    数据有效至下一次取色或选色调用。
 * @retval ESP_OK 已输出选中的颜色，或本轮跳过采样。
 * @retval ESP_ERR_INVALID_ARG 必需指针为 NULL。
 * @retval ESP_ERR_INVALID_STATE 节点尚未初始化。
 * @retval ESP_ERR_INVALID_SIZE 帧大小与配置不符。
 */
esp_err_t media_color_process(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output);

/**
 * @brief 在主色和次色之间切换，立即输出新选中的颜色。
 * @param[in,out] node 已初始化的节点。本接口须与帧处理串行调用。
 * @param[out] output 新选中颜色的借用视图，首次采样前为黑色。
 *                    数据有效至下一次取色或选色调用。
 * @retval ESP_OK 已切换并输出新选中的颜色。
 * @retval ESP_ERR_INVALID_ARG 必需指针为 NULL。
 * @retval ESP_ERR_INVALID_STATE 节点尚未初始化。
 */
esp_err_t media_color_select_next(media_color_node_t *node, wt_pipeline_data_t *output);

/**
 * @brief 从紧密排列的小端 RGB565 行中解码一个像素。
 * @param[in] row 只读像素行，须为配置的每个像素提供两个字节。
 * @param[in] x 像素在行内的索引。
 * @return 扩展至 0 到 255 范围的 RGB 通道值。
 */
media_color_rgb_t media_color_read_rgb565(const uint8_t *row, uint32_t x);

/**
 * @brief 从高字节在前的大端 RGB565 行中解码一个像素。
 * @param[in] row 借用的只读像素行，须为配置的每个像素提供两个字节。
 * @param[in] x 像素在行内的索引，小于配置的帧宽度。
 * @return 扩展至 0 到 255 范围的 RGB 通道值。
 */
media_color_rgb_t media_color_read_rgb565_be(const uint8_t *row, uint32_t x);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif /* WT_MEDIA_COLOR_NODE_H */
