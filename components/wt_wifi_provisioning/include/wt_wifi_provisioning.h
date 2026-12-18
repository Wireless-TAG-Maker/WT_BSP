/**
 * @file wt_wifi_provisioning.h
 * @brief 网页配网、自动连接和配网重置公共接口。
 */

/* ==================== [Includes] ========================================== */

#ifndef WT_WIFI_PROVISIONING_H
#define WT_WIFI_PROVISIONING_H

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 调用方持有的配网对象句柄。
 *
 * 对象须静态分配，类型定义在 wt_wifi_provisioning_port.h。
 */
typedef struct wt_wifi_provisioning_obj_t *wt_wifi_provisioning_t;

/**
 * @brief 配网首次启动时的默认配置与板级显示信息。
 *
 * 字符串由调用方持有，须保持有效直至 wt_wifi_provisioning_stop() 返回成功。
 */
typedef struct {
    /**
     * @brief 设备管理页显示的板型名称。
     */
    const char *board_name;

    /**
     * @brief 设备管理页显示的 PCB 版本，如 V1.1。
     */
    const char *board_version;

    /**
     * @brief 默认 DHCP 主机名，长度为 1 到 32 字节。
     */
    const char *device_name;

    /**
     * @brief 默认配网热点名称，长度为 1 到 32 字节。
     */
    const char *ap_ssid;

    /**
     * @brief 默认 WPA2 配网热点密码，长度为 8 到 63 个 ASCII 字符。
     */
    const char *ap_password;

    /**
     * @brief 独立的 NVS 命名空间，长度为 1 到 15 字节，NULL 使用 wt_wifi_prov。
     */
    const char *nvs_namespace;

    /**
     * @brief 应用挂载的可选配置文件绝对路径，NULL 表示没有文件系统后端。
     */
    const char *fs_path;

    /**
     * @brief 用于显示的重置按键 GPIO，-1 表示应用未接入按键。
     */
    int reset_gpio;

    /**
     * @brief Wi-Fi 协处理器名称，例如 ESP32-C61，原生 Wi-Fi 使用 NULL。
     */
    const char *radio_name;

    /**
     * @brief 主机的 ESP-Hosted 组件版本，原生 Wi-Fi 使用 NULL。
     */
    const char *hosted_version;

    /**
     * @brief 可选回调，读取无线协处理器固件版本。
     *
     * 回调把以空字符结尾的版本写入 output，capacity 是缓冲区字节数。
     * 返回 ESP_OK 时网页显示版本，其他错误表示暂时不可用。
     */
    esp_err_t (*read_radio_version)(char *output, size_t capacity);

    /**
     * @brief 首次使用的自动连接总尝试次数，0 使用默认值 3。
     */
    uint8_t max_attempts;

    /**
     * @brief 首次使用的每次连接超时，单位秒，0 使用默认值 10。
     */
    uint8_t timeout_seconds;

    /**
     * @brief 首次使用的按键持续按住阈值，单位秒，0 使用默认值 3。
     */
    uint8_t reset_hold_seconds;
} wt_wifi_provisioning_config_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 启动配网和网络连接任务。支持原生 Wi-Fi 与应用集成的 Wi-Fi Remote。
 *
 * 应用先初始化 NVS、esp-netif 和默认事件循环，并独占提供 Wi-Fi 驱动给本组件。
 * 完成后异步尝试已保存的网络。进入配网模式时才开启热点和 HTTP 服务。
 * 网页提交的凭据通过连通性检查并持久化后，设备会软件重启。
 * 调用方串行管理对象生命周期。
 *
 * @param[in,out] provisioning 零初始化的静态配网对象。
 * @param[in] config 配网配置。结构内容复制，字符串由调用方借出。
 * @retval ESP_OK 成功启动。
 * @retval ESP_ERR_INVALID_ARG 句柄或配置无效。
 * @retval ESP_ERR_INVALID_STATE 对象已启动。
 * @return SDK 初始化失败时返回相应错误。
 */
esp_err_t wt_wifi_provisioning_start(wt_wifi_provisioning_t provisioning,
                                     const wt_wifi_provisioning_config_t *config);

/**
 * @brief 停止任务和网页服务并释放本对象获取的 Wi-Fi 资源。
 *
 * @param[in,out] provisioning 调用方持有的配网对象。
 * @retval ESP_OK 成功停止，或对象已经停止。
 * @retval ESP_ERR_INVALID_ARG 空对象。
 * @return 释放底层资源时返回的其他错误。
 */
esp_err_t wt_wifi_provisioning_stop(wt_wifi_provisioning_t provisioning);

/**
 * @brief 从应用任务请求重启并在下次启动时开启配网热点，保留 Wi-Fi 凭据。
 *
 * 可由按键回调调用。工作任务提交一次性启动标记后重启。
 * @param[in] provisioning 已启动的配网对象。
 * @retval ESP_OK 请求已投递。
 * @retval ESP_ERR_INVALID_ARG 空对象。
 * @retval ESP_ERR_INVALID_STATE 对象尚未启动。
 */
esp_err_t wt_wifi_provisioning_request_setup(wt_wifi_provisioning_t provisioning);

/**
 * @brief 从应用任务请求清空已保存的 Wi-Fi 网络，成功后重启进入配网。
 *
 * 该函数返回请求的投递结果。设置与管理员密码保留。
 *
 * @param[in] provisioning 已启动的配网对象。
 * @retval ESP_OK 请求已投递。
 * @retval ESP_ERR_INVALID_ARG 空对象。
 * @retval ESP_ERR_INVALID_STATE 对象尚未启动。
 */
esp_err_t wt_wifi_provisioning_request_reset(wt_wifi_provisioning_t provisioning);

/**
 * @brief 读取当前重置按键的持续按住阈值。
 *
 * @param[in] provisioning 已启动的配网对象。
 * @return 以秒为单位的阈值。对象不可用时返回 0。
 */
uint8_t wt_wifi_provisioning_get_reset_hold_seconds(wt_wifi_provisioning_t provisioning);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif
