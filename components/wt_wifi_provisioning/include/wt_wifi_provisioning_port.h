/**
 * @file wt_wifi_provisioning_port.h
 * @brief 调用方静态分配配网对象时使用的完整类型。
 */

#ifndef WT_WIFI_PROVISIONING_PORT_H
#define WT_WIFI_PROVISIONING_PORT_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "wt_wifi_provisioning.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief 最多保存的 Wi-Fi 网络数。
 */
#define WT_PROV_NETWORK_LIMIT 5
/**
 * @brief 网页保留的扫描结果数。
 */
#define WT_PROV_SCAN_LIMIT 24
/**
 * @brief SSID 缓冲容量，含结尾空字符。
 */
#define WT_PROV_SSID_SIZE 33
/**
 * @brief 密码缓冲容量，含结尾空字符。
 */
#define WT_PROV_PASSWORD_SIZE 65
/**
 * @brief 管理员密码校验盐的字节数。
 */
#define WT_PROV_SALT_SIZE 16
/**
 * @brief 管理员密码校验值的字节数。
 */
#define WT_PROV_HASH_SIZE 32
/**
 * @brief 管理任务的栈容量，单位字节。
 */
#define WT_PROV_STACK_SIZE 8192

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 一条持久化的网络凭据。
 */
typedef struct {
    /**
     * @brief 网络名称与结尾空字符。
     */
    char ssid[WT_PROV_SSID_SIZE];
    /**
     * @brief WPA 密码，开放网络使用空字符串。
     */
    char password[WT_PROV_PASSWORD_SIZE];
} wt_prov_network_t;

/**
 * @brief 由组件存储的配网配置。
 */
typedef struct {
    /**
     * @brief 设备的 DHCP 主机名。
     */
    char device_name[WT_PROV_SSID_SIZE];
    /**
     * @brief 配网热点名称。
     */
    char ap_ssid[WT_PROV_SSID_SIZE];
    /**
     * @brief 配网热点的 WPA2 密码。
     */
    char ap_password[WT_PROV_PASSWORD_SIZE];
    /**
     * @brief 自动连接一轮的总尝试次数。
     */
    uint8_t attempts;
    /**
     * @brief 单次连接等待 IP 的超时秒数。
     */
    uint8_t timeout_seconds;
    /**
     * @brief 重置按键连续按住的阈值秒数。
     */
    uint8_t reset_hold_seconds;
    /**
     * @brief 是否使用 FS 后端。
     */
    bool use_fs;
    /**
     * @brief 是否保存了管理员口令校验信息。
     */
    bool admin_set;
    /**
     * @brief 网页管理是否需要登录。
     */
    bool admin_enabled;
    /**
     * @brief 管理员口令校验盐。
     */
    uint8_t admin_salt[WT_PROV_SALT_SIZE];
    /**
     * @brief 管理员口令校验值。
     */
    uint8_t admin_hash[WT_PROV_HASH_SIZE];
    /**
     * @brief 已保存的网络数量。
     */
    size_t network_count;
    /**
     * @brief 按 SSID 唯一的静态凭据表。
     */
    wt_prov_network_t networks[WT_PROV_NETWORK_LIMIT];
} wt_prov_settings_t;

/**
 * @brief 网页提交的待试连网络。密码随请求由组件复制。
 */
typedef struct {
    /**
     * @brief 候选凭据。
     */
    wt_prov_network_t network;
    /**
     * @brief 扫描列表中选中的 BSSID，手工输入可保持为零。
     */
    uint8_t bssid[6];
    /**
     * @brief 是否使用指定 BSSID。
     */
    bool bssid_set;
    /**
     * @brief 满额时由用户明确指定要替换的 SSID。
     */
    char replace_ssid[WT_PROV_SSID_SIZE];
} wt_prov_connect_t;

/**
 * @brief 管理页面可显示的连接阶段。
 */
typedef enum {
    /**
     * @brief 检索已保存网络。
     */
    WT_PROV_STATE_STARTING,
    /**
     * @brief 配网热点已开启。
     */
    WT_PROV_STATE_SETUP,
    /**
     * @brief 正在连接待选网络并等待 IP。
     */
    WT_PROV_STATE_CONNECTING,
    /**
     * @brief 设备已取得 STA 地址。
     */
    WT_PROV_STATE_ONLINE,
    /**
     * @brief 配网操作已保存，正在等待软件重启。
     */
    WT_PROV_STATE_RESTARTING,
} wt_prov_state_t;

/**
 * @brief 静态配网对象，内部字段仅供组件实现访问。
 */
typedef struct wt_wifi_provisioning_obj_t {
    /**
     * @brief 启动参数和借用的配置字符串。
     */
    wt_wifi_provisioning_config_t config;
    /**
     * @brief 已持久化的设置。读写由 mutex 串行化。
     */
    wt_prov_settings_t settings;
    /**
     * @brief 已选的持久化配置在启动时无法读取。
     */
    bool storage_unavailable;
    /**
     * @brief 组件互斥锁。
     */
    SemaphoreHandle_t mutex;
    /**
     * @brief 互斥锁存储。
     */
    StaticSemaphore_t mutex_memory;
    /**
     * @brief 命令与 Wi-Fi 事件标志。
     */
    EventGroupHandle_t events;
    /**
     * @brief 事件组存储。
     */
    StaticEventGroup_t events_memory;
    /**
     * @brief ESP-IDF 网页服务句柄。
     */
    httpd_handle_t server;
    /**
     * @brief HTTP 服务已注册全部处理器，可以接收配网请求。
     */
    bool server_ready;
    /**
     * @brief STA 网络接口。
     */
    esp_netif_t *sta;
    /**
     * @brief SoftAP 网络接口。
     */
    esp_netif_t *ap;
    /**
     * @brief Wi-Fi 事件订阅。
     */
    esp_event_handler_instance_t wifi_events;
    /**
     * @brief STA IPv4 事件订阅。
     */
    esp_event_handler_instance_t ip_events;
    /**
     * @brief 配网任务句柄。
     */
    TaskHandle_t task;
    /**
     * @brief 配网任务控制块。
     */
    StaticTask_t task_memory;
    /**
     * @brief 配网任务栈。
     */
    StackType_t stack[WT_PROV_STACK_SIZE / sizeof(StackType_t)];
    /**
     * @brief 已初始化 ESP-IDF Wi-Fi。
     */
    bool wifi_initialized;
    /**
     * @brief 已启动 ESP-IDF Wi-Fi。
     */
    bool wifi_started;
    /**
     * @brief 待处理的网页连接请求。
     */
    wt_prov_connect_t pending;
    /**
     * @brief 是否已接受一个待处理的连接请求。
     */
    bool request_pending;
    /**
     * @brief 当前阶段。
     */
    wt_prov_state_t state;
    /**
     * @brief 当前提供服务的热点名称。
     */
    char active_ap_ssid[WT_PROV_SSID_SIZE];
    /**
     * @brief 最新的连接或存储错误，空字符串表示无错误。
     */
    char error[96];
    /**
     * @brief 在热点关闭前告知页面 STA 地址的时间窗口。
     */
    bool ap_active;
    /**
     * @brief 最近一次扫描的有界结果集。
     */
    wifi_ap_record_t scan[WT_PROV_SCAN_LIMIT];
    /**
     * @brief 持久化使用的有界 JSON 缓冲，随互斥锁借用。
     */
    char storage_json[4000];
    /**
     * @brief 扫描运行中。
     */
    bool scanning;
    /**
     * @brief 当前网页扫描记录数。
     */
    size_t scan_count;
    /**
     * @brief 已关联网络的最近状态，联网时由组件填充。
     */
    wifi_ap_record_t connected_ap;
    /**
     * @brief 最近一次管理操作完成的递增序号。
     */
    uint32_t revision;
    /**
     * @brief 当前网页登录会话令牌，十六进制字符串。
     */
    char session[65];
    /**
     * @brief 下一次允许校验管理员口令的系统时间，单位微秒。
     */
    int64_t login_after_us;
} wt_wifi_provisioning_obj_t;

/* ==================== [Global Prototypes] ================================= */

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif
