/**
 * @file dvp.h
 * @author Wireless-Tag
 * @brief 打开 DVP 采集并向媒体管线借出帧。
 * @version 0.1
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_DVP_H
#define WT_MEDIA_DVP_H

/* ==================== [Includes] ========================================== */

#include "esp_err.h"
#include "wt_bsp_dvp.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief 等待一帧采集数据的最长时间，单位为毫秒。
 */
#define MEDIA_DVP_CAPTURE_TIMEOUT_MS 150U

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方持有的 DVP 源节点配置，有效期覆盖管线运行和借出帧的归还。
 */
typedef struct {
    /**
     * @brief 从 BSP 借用的 DVP 句柄，管线取帧前须已启动采集。
     */
    wt_bsp_dvp_t dvp;
    /**
     * @brief 单次取帧等待的毫秒数，范围为 0 至 INT32_MAX，0 表示立即查询。
     */
    uint32_t timeout_ms;
} media_dvp_source_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 按传感器模式打开 DVP，核对指定的像素 FourCC 和可选的帧尺寸、帧率。
 * @param[in,out] dvp 借用的已初始化 BSP DVP 句柄。
 * @param[in] bus 借用的 SCCB 主总线句柄，须保持有效直至 DVP 关闭。
 * @param[in] sensor 选择输出布局的静态传感器模式，须保持有效直至 DVP 关闭。
 * @param[in] expected 预期格式，仅在调用期间借用。pixel_format 须非零；
 *            width、height、fps 分别可设为 0，以接受模式实报的对应值。
 * @param[out] actual 成功时写入驱动报告的格式副本，归调用方所有，可传 NULL。
 * @retval ESP_OK DVP 已打开，输出符合预期，尚未启动采集。
 * @retval ESP_ERR_INVALID_ARG 必需指针为空，或预期 FourCC 为零。
 * @retval ESP_ERR_NOT_SUPPORTED 模式、接线不受支持或实报格式与预期不符。
 * @return DVP 驱动返回的其他错误。
 * @note 打开、启动和关闭 DVP 须在同一 CPU 上执行。打开后格式查询或核对失败时，
 *       调用方仍须关闭 DVP 后再重试或释放总线。
 */
esp_err_t media_dvp_open_format(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus,
                                const wt_bsp_dvp_sensor_t *sensor, const wt_bsp_dvp_format_t *expected,
                                wt_bsp_dvp_format_t *actual);

/**
 * @brief 按指定传感器模式打开 DVP，并校验紧密排列的 UYVY 输出。
 * @param[in,out] dvp 借用的 BSP DVP 句柄，须已初始化。
 * @param[in] bus 借用的 SCCB 主总线句柄，须保持有效直至 DVP 关闭。
 * @param[in] sensor 静态传感器模式描述，须保持有效直至 DVP 关闭。
 * @param[in] width 预期帧宽度，单位为像素。
 * @param[in] height 预期帧高度，单位为像素。
 * @param[in] fps 预期标称帧率，单位为帧每秒。
 * @retval ESP_OK DVP 已按预期格式打开，此时尚未启动采集。
 * @retval ESP_ERR_INVALID_ARG 句柄、传感器描述或预期格式无效。
 * @retval ESP_ERR_NOT_SUPPORTED 传感器模式、接线或采集格式不受支持。
 * @return DVP 驱动返回的其他错误。
 * @note DVP 生命周期操作须在同一 CPU 上执行。释放总线前先关闭 DVP，格式校验失败时也如此。
 */
esp_err_t media_dvp_open(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus,
                         const wt_bsp_dvp_sensor_t *sensor, uint32_t width, uint32_t height, uint32_t fps);

/**
 * @brief 创建按指定等待时间借出 DVP 帧的源节点，超时向管线报告空闲。
 * @param[in,out] source 调用方持有的配置，须保持有效直至管线停止并归还全部帧。
 * @return 借用 source 的管线源描述符。source 为空时返回全零描述符。
 */
wt_pipeline_source_t media_dvp_source_node(media_dvp_source_t *source);

/**
 * @brief 最多等待 MEDIA_DVP_CAPTURE_TIMEOUT_MS 毫秒，借出下一帧 DVP 图像。
 * @param[in,out] context 借用的 wt_bsp_dvp_t 句柄，采集已启动且没有尚未归还的帧。
 * @param[out] output 只读帧视图，有效至 media_dvp_release() 成功。超时则返回空视图。
 * @param[out] result 取得帧时为 WT_PIPELINE_INPUT_DATA，超时时为 WT_PIPELINE_INPUT_IDLE。
 * @retval ESP_OK 借出一帧或等待超时。
 * @retval ESP_ERR_INVALID_ARG 必需参数为 NULL。
 * @retval ESP_ERR_INVALID_STATE 采集已停止或已有一帧借出。
 * @return DVP 驱动返回的其他错误。
 * @note 应用管理 DVP 生命周期和采集缓冲区。停止采集或释放句柄前，先让源节点停止取帧并归还已借出的帧。
 */
esp_err_t media_dvp_next(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);

/**
 * @brief 将当前借用的 DVP 帧归还到 DMA 缓冲池。
 * @param[in,out] context 取帧时借用的同一个 wt_bsp_dvp_t 句柄。
 * @param[in] input media_dvp_next() 返回的原始视图。
 * @retval ESP_OK 帧已归还，原有视图随即失效。
 * @retval ESP_ERR_INVALID_ARG 必需参数为 NULL。
 * @retval ESP_ERR_INVALID_STATE 当前没有借出的帧，或帧无法归还。
 * @note 归还失败时保留帧视图和句柄，以便重试。
 */
esp_err_t media_dvp_release(void *context, const wt_pipeline_data_t *input);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif /* WT_MEDIA_DVP_H */
