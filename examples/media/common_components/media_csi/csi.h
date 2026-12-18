/**
 * @file csi.h
 * @author Wireless-Tag
 * @brief 将应用管理的 CSI 设备接入媒体管线的源节点。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_CSI_H
#define WT_MEDIA_CSI_H

/* ==================== [Includes] ========================================== */

#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "wt_bsp_csi.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief 等待一帧采集数据的最长时间，单位为毫秒。
 */
#define MEDIA_CSI_CAPTURE_TIMEOUT_MS 150

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方持有的 CSI 管线源配置，管线使用期间须保持有效且不变。
 */
typedef struct {
    /**
     * @brief 借用的 BSP CSI 句柄。开始取帧前须已启动采集。
     */
    wt_bsp_csi_t csi;

    /**
     * @brief 每次取帧的最长等待时间，单位为毫秒，范围 0 至 INT32_MAX。0 表示立即轮询。
     */
    uint32_t timeout_ms;
} media_csi_source_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 打开 CSI，选择采集像素格式，并查询或核对当前传感器模式的帧布局。
 * @param[in,out] csi 借用的已初始化 BSP CSI 句柄，须保持有效直至关闭成功。
 * @param[in] bus 借用的 SCCB 主总线句柄，须保持有效直至 CSI 关闭成功。
 * @param[in] expected 调用期间有效的预期布局，FourCC 须非零。宽、高可分别设为 0 以接受当前值。
 *                     行跨度为 0 表示接受驱动报告的值。双方行跨度均非零时须相等。
 * @param[out] actual 可为 NULL。成功时接收驱动实际报告的布局副本，其中行跨度为 0 表示驱动未报告。
 * @retval ESP_OK CSI 已打开且输出布局符合预期，可由调用方启动采集。
 * @retval ESP_ERR_INVALID_ARG 必需指针为空，或 FourCC 为零。
 * @retval ESP_ERR_NOT_SUPPORTED 像素格式不受支持，或实际布局与预期不符。
 * @return CSI 驱动返回的其他错误。
 * @note 格式选择或校验失败时，调用方仍须关闭已打开的 CSI，再重试或释放总线。
 */
esp_err_t media_csi_open_format(wt_bsp_csi_t csi, i2c_master_bus_handle_t bus,
                                const wt_bsp_csi_format_t *expected, wt_bsp_csi_format_t *actual);

/**
 * @brief 按预设传感器模式打开 CSI，并校验紧密排列的 UYVY 输出。
 * @param[in,out] csi 借用的 BSP CSI 句柄，须保持有效直至关闭成功。
 * @param[in] bus 借用的 SCCB 主总线句柄，须保持有效直至 CSI 关闭成功。
 * @param[in] width 预期帧宽度，单位为像素。
 * @param[in] height 预期帧高度，单位为像素。
 * @retval ESP_OK CSI 已打开，输出符合预期格式。
 * @retval ESP_ERR_INVALID_ARG 句柄或帧尺寸无效。
 * @retval ESP_ERR_NOT_SUPPORTED 帧尺寸、像素格式或行跨度与预期不符。
 * @return CSI 驱动返回的其他错误。
 * @note 调用方须先用 wt_bsp_csi_close() 关闭 CSI，再释放总线。
 *       若 CSI 已打开但格式配置或校验失败，重试前同样需要关闭 CSI。
 */
esp_err_t media_csi_open(wt_bsp_csi_t csi, i2c_master_bus_handle_t bus, unsigned width, unsigned height);

/**
 * @brief 创建使用调用方指定等待时间的 CSI 源节点描述符。
 * @param[in] source 借用的源配置，须由调用方保存至管线反初始化。应用负责串行管理采集和缓冲区。
 * @return 按值返回节点描述符，source 为 NULL 时返回空描述符。取帧超时报告 WT_PIPELINE_INPUT_IDLE。
 *         取得的只读帧视图有效至该描述符的 release 回调成功，停止采集前须先归还。
 */
wt_pipeline_source_t media_csi_source_node(media_csi_source_t *source);

/**
 * @brief 从正在采集的摄像头借出一帧供管线处理。
 * @param[in,out] context 借用的 wt_bsp_csi_t 句柄，采集已启动且没有尚未归还的帧。
 * @param[out] output 借用的帧视图，有效至 media_csi_release() 成功。超时则返回空视图。
 * @param[out] result 取得帧时为 WT_PIPELINE_INPUT_DATA，超时时为 WT_PIPELINE_INPUT_IDLE。
 * @retval ESP_OK 取得一帧或等待超时。
 * @retval ESP_ERR_INVALID_ARG 必需参数为 NULL。
 * @retval ESP_ERR_INVALID_STATE 采集已停止或已有一帧借出。
 * @return CSI 驱动返回的其他错误。
 * @note 应用管理采集和缓冲区。停止采集或关闭设备前，先让源节点停止取帧并归还已借出的帧。
 */
esp_err_t media_csi_next(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);

/**
 * @brief 将当前借用的帧归还给 CSI。
 * @param[in,out] context 取帧时借用的同一个 wt_bsp_csi_t 句柄。
 * @param[in] input media_csi_next() 返回的原始视图。CSI 驱动在内部跟踪已借出的缓冲区。
 * @retval ESP_OK 帧已归还，原有视图随即失效。
 * @retval ESP_ERR_INVALID_ARG 必需参数为 NULL。
 * @retval ESP_ERR_INVALID_STATE 当前没有借出的帧。
 * @return CSI 驱动返回的其他错误。归还失败时，须保留有效的帧视图和句柄以便重试。
 */
esp_err_t media_csi_release(void *context, const wt_pipeline_data_t *input);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif /* WT_MEDIA_CSI_H */
