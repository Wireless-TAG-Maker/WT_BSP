/**
 * @file rgb_node.h
 * @author Wireless-Tag
 * @brief 在已初始化的 BSP 灯带上显示单颗灯珠的 RGB 颜色。
 * @version 0.1
 * @date 2026-11-30
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_RGB_NODE_H
#define WT_MEDIA_RGB_NODE_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "wt_bsp_rgb.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方持有的单颗 RGB 灯珠状态，绑定前须零初始化。
 *
 * 调用方可读取 enabled，并须串行执行对灯带的全部操作。
 * 节点使用期间须让借用的灯带保持初始化状态。
 */
typedef struct {
    /**
     * @brief 借用的 BSP 灯带句柄，初始化前为 NULL。
     */
    wt_bsp_rgb_t rgb;

    /**
     * @brief 本节点绑定的灯珠索引，从零开始。
     */
    uint32_t pixel;

    /**
     * @brief 最近接收的逻辑 RGB 值，熄灯期间仍随输入更新。
     */
    wt_bsp_rgb_color_t color;

    /**
     * @brief 节点是否显示收到的颜色。调用方只能读取。
     */
    bool enabled;
} media_rgb_node_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 将节点绑定到一颗灯珠，并将该灯珠初始化为黑色。
 * @param[in,out] node 调用方持有的零初始化节点。
 * @param[in] rgb 借用的已初始化灯带句柄，须在节点使用期间保持有效。
 * @param[in] pixel 灯珠在灯带中的索引，从零开始。
 * @retval ESP_OK 灯珠为黑色，节点已启用。
 * @retval ESP_ERR_INVALID_ARG 必需指针或灯珠索引无效。
 * @retval ESP_ERR_INVALID_STATE 节点已绑定，或灯带尚未初始化。
 * @return BSP RGB 驱动返回的其他错误。节点仅在初始化成功时完成绑定。
 */
esp_err_t media_rgb_init(media_rgb_node_t *node, wt_bsp_rgb_t rgb, uint32_t pixel);

/**
 * @brief 更新缓存颜色，并在节点启用时显示该颜色。
 * @param[in,out] node 已初始化的节点。
 * @param[in] color 逻辑 RGB 值，各通道范围为 0 到 255。
 * @retval ESP_OK 已接收该颜色。
 * @retval ESP_ERR_INVALID_ARG node 为 NULL。
 * @retval ESP_ERR_INVALID_STATE 节点尚未初始化。
 * @return BSP RGB 驱动返回的其他错误。失败时保留原有缓存颜色。
 */
esp_err_t media_rgb_set_color(media_rgb_node_t *node, wt_bsp_rgb_color_t color);

/**
 * @brief 将绑定灯珠切换为最近接收的颜色或黑色。
 * @param[in,out] node 已初始化的节点。
 * @param[in] enabled 为 true 时显示最近接收的颜色，为 false 时显示黑色。
 * @retval ESP_OK 已设置为请求的状态。
 * @retval ESP_ERR_INVALID_ARG node 为 NULL。
 * @retval ESP_ERR_INVALID_STATE 节点尚未初始化。
 * @return BSP RGB 驱动返回的其他错误。失败时保留原有启用状态。
 */
esp_err_t media_rgb_set_enabled(media_rgb_node_t *node, bool enabled);

/**
 * @brief 作为管线接收节点的回调，接收一组逻辑 RGB 值。
 * @param[in,out] context 指向已初始化的 media_rgb_node_t。
 * @param[in] input 借用的视图，恰好包含一个 wt_bsp_rgb_color_t，仅在本次调用中有效。
 * @retval ESP_OK 已接收该颜色。
 * @retval ESP_ERR_INVALID_ARG 节点、视图或数据指针为 NULL。
 * @retval ESP_ERR_INVALID_SIZE 视图长度与 sizeof(wt_bsp_rgb_color_t) 不符。
 * @retval ESP_ERR_INVALID_STATE 节点尚未初始化。
 * @return BSP RGB 驱动返回的其他错误。
 */
esp_err_t media_rgb_consume(void *context, const wt_pipeline_data_t *input);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_MEDIA_RGB_NODE_H
