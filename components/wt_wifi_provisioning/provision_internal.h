/**
 * @file provision_internal.h
 * @brief 配网任务、持久化和 HTTP 服务的内部接口。
 */

#ifndef WT_WIFI_PROVISIONING_INTERNAL_H
#define WT_WIFI_PROVISIONING_INTERNAL_H

/* ==================== [Includes] ========================================== */

#include "wt_wifi_provisioning_port.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 加载当前后端中已提交的配置。
 *
 * @param[in] provisioning 拥有 NVS 命名空间和可选 FS 路径的对象。
 * @param[out] settings 成功时收到配置。记录缺失时保持调用方设置。
 * @retval ESP_OK 成功读取。
 * @retval ESP_ERR_NOT_FOUND 尚未创建配置。
 * @return 配置无效或底层读写失败的错误。
 */
esp_err_t wt_prov_store_load(wt_wifi_provisioning_t provisioning, wt_prov_settings_t *settings);

/**
 * @brief 保存完整 JSON，后端切换成功后才提交 NVS 选择标记。
 *
 * @param[in] provisioning 配网对象。调用方持有对象互斥锁，或在启动期独占。
 * @param[in] settings 本次提交的完整设置。
 * @retval ESP_OK 持久化成功。
 * @return 后端不可写、配置无效或其他实际错误。
 */
esp_err_t wt_prov_store_save(wt_wifi_provisioning_t provisioning, const wt_prov_settings_t *settings);

/**
 * @brief 提交下次启动进入配网的一次性标记。已保存的配置独立保留。
 *
 * @param[in] provisioning 提供 NVS 命名空间的对象。由配网任务串行调用。
 * @retval ESP_OK 标记已持久化，可以重启。
 * @retval ESP_ERR_INVALID_ARG 对象为空。
 * @return NVS 打开、写入或提交失败的错误。
 */
esp_err_t wt_prov_store_request_setup(wt_wifi_provisioning_t provisioning);

/**
 * @brief 在启动时读取并清除一次性配网标记。
 *
 * @param[in] provisioning 提供 NVS 命名空间的对象。由配网任务串行调用。
 * @param[out] requested 读到有效请求时为 true，即使清除或提交失败。没有标记时为 false。
 * @retval ESP_OK 标记不存在或已成功清除。
 * @retval ESP_ERR_INVALID_ARG 对象或输出指针为空。
 * @return NVS 打开、读取、清除或提交失败的错误。
 */
esp_err_t wt_prov_store_consume_setup(wt_wifi_provisioning_t provisioning, bool *requested);

/**
 * @brief 检测目标 FS 路径所在文件系统是否允许写入文件。
 *
 * @param[in] provisioning 已配置 FS 路径的对象。
 * @retval ESP_OK 目标文件系统可写。
 * @return 未提供路径、未挂载或写探测失败的错误。
 */
esp_err_t wt_prov_store_probe_fs(wt_wifi_provisioning_t provisioning);

/**
 * @brief 启动内置网页和 JSON API。
 *
 * @param[in,out] provisioning 已初始化网络与互斥锁的配网对象。
 * @retval ESP_OK 服务可用。
 * @return ESP-IDF HTTP Server 返回的错误。
 */
esp_err_t wt_prov_http_start(wt_wifi_provisioning_t provisioning);

/**
 * @brief 停止内置网页和 JSON API，并等待请求退出。
 *
 * @param[in,out] provisioning 调用方持有的对象。
 * @retval ESP_OK 服务已停止。
 * @return ESP-IDF HTTP Server 返回的错误。
 */
esp_err_t wt_prov_http_stop(wt_wifi_provisioning_t provisioning);

/**
 * @brief 异步请求重新扫描热点。
 *
 * @param[in] provisioning 正在运行的对象。
 * @return 请求的投递结果。
 */
esp_err_t wt_prov_scan(wt_wifi_provisioning_t provisioning);

/**
 * @brief 异步请求重新开启热点以添加网络，保留原凭据。
 *
 * @param[in] provisioning 正在运行的对象。
 * @return 请求的投递结果。
 */
esp_err_t wt_prov_setup(wt_wifi_provisioning_t provisioning);

/**
 * @brief 向配网任务提交候选凭据。
 *
 * @param[in] provisioning 正在运行的对象。
 * @param[in] request 调用方持有的请求，组件在返回前复制。
 * @return 请求的投递结果。
 */
esp_err_t wt_prov_connect(wt_wifi_provisioning_t provisioning, const wt_prov_connect_t *request);

/**
 * @brief 请求普通软重启，保留持久化配置。
 *
 * @param[in] provisioning 正在运行的对象。
 * @return 请求的投递结果。
 */
esp_err_t wt_prov_restart(wt_wifi_provisioning_t provisioning);

/* ==================== [Macros] ============================================ */

#endif
