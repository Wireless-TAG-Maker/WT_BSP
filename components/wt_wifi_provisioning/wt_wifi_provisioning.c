/**
 * @file wt_wifi_provisioning.c
 * @brief 管理 Wi-Fi 扫描、试连、自动连接及配网状态切换。
 */

/* ==================== [Includes] ========================================== */

#include "provision_internal.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi_default.h"

/* ==================== [Defines] =========================================== */

#define EVENT_STOP (1U << 0)
#define EVENT_RESET (1U << 1)
#define EVENT_RESTART (1U << 2)
#define EVENT_SETUP (1U << 3)
#define EVENT_SCAN (1U << 4)
#define EVENT_CONNECT (1U << 5)
#define EVENT_SCAN_DONE (1U << 6)
#define EVENT_DISCONNECTED (1U << 7)
#define EVENT_GOT_IP (1U << 8)
#define EVENT_EXITED (1U << 9)
#define EVENTS_CANCEL (EVENT_STOP | EVENT_RESET | EVENT_RESTART | EVENT_SETUP)
#define EVENTS_COMMAND (EVENTS_CANCEL | EVENT_SCAN | EVENT_CONNECT | EVENT_DISCONNECTED)
#define SCAN_TIMEOUT_MS 12000U
#define RESTART_NOTICE_MS 5000U
#define HTTP_DISCONNECT_GRACE_MS 350U
#define CANDIDATE_LIMIT 32U
#define PROVISIONING_PRIORITY 5

/* ==================== [Typedefs] ========================================== */

typedef struct {
    uint8_t network;
    uint8_t channel;
    uint8_t bssid[6];
    int8_t rssi;
} candidate_t;

/* ==================== [Static Prototypes] ================================= */

static bool valid_config(const wt_wifi_provisioning_config_t *config);
static void seed_settings(wt_wifi_provisioning_t provisioning);
static void handle_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *event);
static void provisioning_task(void *arg);
static esp_err_t enqueue(wt_wifi_provisioning_t provisioning, EventBits_t flags);
static void publish(wt_wifi_provisioning_t provisioning, wt_prov_state_t state, const char *error);
static esp_err_t start_mode(wt_wifi_provisioning_t provisioning, wifi_mode_t mode);
static void open_setup(wt_wifi_provisioning_t provisioning, const char *error, bool request_scan);
static esp_err_t scan_networks(wt_wifi_provisioning_t provisioning, const wt_prov_settings_t *known,
                               candidate_t *candidates, size_t *candidate_count);
static void insert_candidate(candidate_t *candidates, size_t *count, const candidate_t *candidate);
static int find_network(const wt_prov_settings_t *settings, const char *ssid);
static void disconnect_station(wt_wifi_provisioning_t provisioning);
static esp_err_t connect_station(wt_wifi_provisioning_t provisioning, const wt_prov_network_t *network,
                                  const uint8_t *bssid, uint8_t channel);
static void report_online(wt_wifi_provisioning_t provisioning);
static void auto_connect(wt_wifi_provisioning_t provisioning);
static void handle_connect(wt_wifi_provisioning_t provisioning);
static esp_err_t store_network(wt_wifi_provisioning_t provisioning, const wt_prov_connect_t *request);
static void handle_reset(wt_wifi_provisioning_t provisioning);
static void handle_setup(wt_wifi_provisioning_t provisioning);
static void restart_after_notice(wt_wifi_provisioning_t provisioning, uint32_t delay_ms);
static void report_restart_failure(wt_wifi_provisioning_t provisioning, const char *error);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wifi_provisioning";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_wifi_provisioning_start(wt_wifi_provisioning_t provisioning,
                                     const wt_wifi_provisioning_config_t *config)
{
    if (provisioning == NULL || !valid_config(config)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (provisioning->mutex != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    provisioning->config = *config;
    provisioning->mutex = xSemaphoreCreateMutexStatic(&provisioning->mutex_memory);
    provisioning->events = xEventGroupCreateStatic(&provisioning->events_memory);
    provisioning->state = WT_PROV_STATE_STARTING;
    seed_settings(provisioning);

    esp_err_t err = wt_prov_store_load(provisioning, &provisioning->settings);
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        provisioning->storage_unavailable = true;
        snprintf(provisioning->error, sizeof(provisioning->error), "配置读取失败：%s", esp_err_to_name(err));
    }

    provisioning->sta = esp_netif_create_default_wifi_sta();
    provisioning->ap = esp_netif_create_default_wifi_ap();

    const wifi_init_config_t wifi = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&wifi);
    if (err != ESP_OK) {
        goto fail;
    }
    provisioning->wifi_initialized = true;

    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) {
        goto fail;
    }
    err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, handle_wifi_event,
                                              provisioning, &provisioning->wifi_events);
    if (err != ESP_OK) {
        goto fail;
    }
    err = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, handle_wifi_event,
                                             provisioning, &provisioning->ip_events);
    if (err != ESP_OK) {
        goto fail;
    }
    provisioning->task = xTaskCreateStaticPinnedToCore(provisioning_task, "wifi_prov", WT_PROV_STACK_SIZE,
                                                        provisioning, PROVISIONING_PRIORITY, provisioning->stack,
                                                        &provisioning->task_memory, xPortGetCoreID());
    if (provisioning->task != NULL) {
        xTaskNotifyGive(provisioning->task);
        return ESP_OK;
    }
    err = ESP_ERR_NO_MEM;

fail:
    (void)wt_wifi_provisioning_stop(provisioning);
    return err;
}

esp_err_t wt_wifi_provisioning_stop(wt_wifi_provisioning_t provisioning)
{
    if (provisioning == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (provisioning->mutex == NULL) {
        return ESP_OK;
    }
    if (provisioning->task != NULL) {
        xEventGroupSetBits(provisioning->events, EVENT_STOP);
        xEventGroupWaitBits(provisioning->events, EVENT_EXITED, pdFALSE, pdFALSE, portMAX_DELAY);
    }
    /* 工作任务已退出服务器启动路径，HTTP 请求退出前保留任务句柄和互斥锁。 */
    esp_err_t err = wt_prov_http_stop(provisioning);
    if (err != ESP_OK) {
        return err;
    }
    if (provisioning->task != NULL) {
        vTaskDelete(provisioning->task);
        provisioning->task = NULL;
    }
    if (provisioning->ip_events != NULL) {
        err = esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, provisioning->ip_events);
        if (err != ESP_OK) {
            return err;
        }
        provisioning->ip_events = NULL;
    }
    if (provisioning->wifi_events != NULL) {
        err = esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, provisioning->wifi_events);
        if (err != ESP_OK) {
            return err;
        }
        provisioning->wifi_events = NULL;
    }
    if (provisioning->wifi_started) {
        err = esp_wifi_stop();
        if (err != ESP_OK) {
            return err;
        }
        provisioning->wifi_started = false;
    }
    if (provisioning->ap != NULL) {
        esp_netif_destroy_default_wifi(provisioning->ap);
        provisioning->ap = NULL;
    }
    if (provisioning->sta != NULL) {
        esp_netif_destroy_default_wifi(provisioning->sta);
        provisioning->sta = NULL;
    }
    if (provisioning->wifi_initialized) {
        err = esp_wifi_deinit();
        if (err != ESP_OK) {
            return err;
        }
    }
    vEventGroupDelete(provisioning->events);
    vSemaphoreDelete(provisioning->mutex);
    memset(provisioning, 0, sizeof(*provisioning));
    return ESP_OK;
}

esp_err_t wt_wifi_provisioning_request_setup(wt_wifi_provisioning_t provisioning)
{
    return enqueue(provisioning, EVENT_SETUP);
}

esp_err_t wt_wifi_provisioning_request_reset(wt_wifi_provisioning_t provisioning)
{
    if (provisioning != NULL && provisioning->storage_unavailable) {
        return ESP_ERR_INVALID_STATE;
    }
    return enqueue(provisioning, EVENT_RESET);
}

uint8_t wt_wifi_provisioning_get_reset_hold_seconds(wt_wifi_provisioning_t provisioning)
{
    if (provisioning == NULL || provisioning->task == NULL) {
        return 0;
    }
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    const uint8_t seconds = provisioning->settings.reset_hold_seconds;
    xSemaphoreGive(provisioning->mutex);
    return seconds;
}

esp_err_t wt_prov_scan(wt_wifi_provisioning_t provisioning)
{
    return enqueue(provisioning, EVENT_SCAN);
}

esp_err_t wt_prov_setup(wt_wifi_provisioning_t provisioning)
{
    if (provisioning == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (provisioning->task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    const wt_prov_state_t previous = provisioning->state;
    xSemaphoreGive(provisioning->mutex);
    if (previous == WT_PROV_STATE_ONLINE) {
        return wt_wifi_provisioning_request_setup(provisioning);
    }
    return previous == WT_PROV_STATE_SETUP ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t wt_prov_connect(wt_wifi_provisioning_t provisioning, const wt_prov_connect_t *request)
{
    if (provisioning == NULL || request == NULL || request->network.ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (provisioning->task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (provisioning->state != WT_PROV_STATE_SETUP || provisioning->request_pending) {
        err = ESP_ERR_INVALID_STATE;
    } else {
        const wt_prov_settings_t *settings = &provisioning->settings;
        const bool requires_replacement = find_network(settings, request->network.ssid) < 0 &&
                                          settings->network_count == WT_PROV_NETWORK_LIMIT;
        if (requires_replacement && find_network(settings, request->replace_ssid) < 0) {
            err = ESP_ERR_NO_MEM;
        } else {
            provisioning->pending = *request;
            provisioning->request_pending = true;
            provisioning->state = WT_PROV_STATE_CONNECTING;
            provisioning->error[0] = '\0';
        }
    }
    xSemaphoreGive(provisioning->mutex);
    if (err == ESP_OK) {
        xEventGroupSetBits(provisioning->events, EVENT_CONNECT);
    }
    return err;
}

esp_err_t wt_prov_restart(wt_wifi_provisioning_t provisioning)
{
    return enqueue(provisioning, EVENT_RESTART);
}

/* ==================== [Static Functions] ================================== */

static bool valid_config(const wt_wifi_provisioning_config_t *config)
{
    if (config == NULL || config->board_name == NULL || config->device_name == NULL ||
        config->ap_ssid == NULL || config->ap_password == NULL) {
        return false;
    }
    const size_t name = strlen(config->device_name);
    const size_t ssid = strlen(config->ap_ssid);
    const size_t password = strlen(config->ap_password);
    return name > 0 && name < WT_PROV_SSID_SIZE && ssid > 0 && ssid < WT_PROV_SSID_SIZE &&
           password >= 8 && password <= 63 && config->reset_gpio >= -1;
}

static void seed_settings(wt_wifi_provisioning_t provisioning)
{
    const wt_wifi_provisioning_config_t *config = &provisioning->config;
    wt_prov_settings_t *settings = &provisioning->settings;
    snprintf(settings->device_name, sizeof(settings->device_name), "%s", config->device_name);
    snprintf(settings->ap_ssid, sizeof(settings->ap_ssid), "%s", config->ap_ssid);
    snprintf(settings->ap_password, sizeof(settings->ap_password), "%s", config->ap_password);
    settings->attempts = config->max_attempts != 0 ? config->max_attempts : 3;
    settings->timeout_seconds = config->timeout_seconds != 0 ? config->timeout_seconds : 10;
    settings->reset_hold_seconds = config->reset_hold_seconds != 0 ? config->reset_hold_seconds : 3;
}

static void handle_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *event)
{
    wt_wifi_provisioning_t provisioning = arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        xEventGroupSetBits(provisioning->events, EVENT_SCAN_DONE);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupSetBits(provisioning->events, EVENT_DISCONNECTED);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *got_ip = event;
        if (got_ip != NULL && got_ip->esp_netif == provisioning->sta) {
            xEventGroupSetBits(provisioning->events, EVENT_GOT_IP);
        }
    }
}

static void provisioning_task(void *arg)
{
    wt_wifi_provisioning_t provisioning = arg;
    /* 等待调用方保存任务句柄，之后 HTTP 才能安全投递请求。 */
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    bool setup_requested = false;
    esp_err_t err = wt_prov_store_consume_setup(provisioning, &setup_requested);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Read provisioning boot marker: %s", esp_err_to_name(err));
        open_setup(provisioning, "读取配网启动标记失败。", true);
    } else if (setup_requested) {
        ESP_LOGI(TAG, "Starting requested provisioning session with saved networks");
        open_setup(provisioning, provisioning->error, true);
    } else {
        auto_connect(provisioning);
    }

    for (;;) {
        const EventBits_t events = xEventGroupWaitBits(provisioning->events, EVENTS_COMMAND, pdTRUE, pdFALSE, portMAX_DELAY);
        if (events & EVENT_STOP) {
            break;
        }
        if (events & EVENT_RESTART) {
            /* HTTP 请求返回后再重启，浏览器能收到动作结果。 */
            vTaskDelay(pdMS_TO_TICKS(HTTP_DISCONNECT_GRACE_MS));
            esp_restart();
        }
        if (events & EVENT_RESET) {
            handle_reset(provisioning);
            continue;
        }
        if (events & EVENT_SETUP) {
            handle_setup(provisioning);
            continue;
        }
        if (events & EVENT_CONNECT) {
            handle_connect(provisioning);
        } else if (events & EVENT_DISCONNECTED) {
            xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
            const bool online = provisioning->state == WT_PROV_STATE_ONLINE;
            xSemaphoreGive(provisioning->mutex);
            if (online) {
                auto_connect(provisioning);
            }
        }
        if ((events & EVENT_SCAN) && !(events & EVENT_CONNECT)) {
            xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
            const bool ready = provisioning->state == WT_PROV_STATE_SETUP;
            xSemaphoreGive(provisioning->mutex);
            if (ready) {
                (void)scan_networks(provisioning, NULL, NULL, NULL);
            }
        }
    }

    xEventGroupSetBits(provisioning->events, EVENT_EXITED);
    vTaskSuspend(NULL);
}

static esp_err_t enqueue(wt_wifi_provisioning_t provisioning, EventBits_t flags)
{
    if (provisioning == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (provisioning->task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xEventGroupSetBits(provisioning->events, flags);
    return ESP_OK;
}

static void publish(wt_wifi_provisioning_t provisioning, wt_prov_state_t state, const char *error)
{
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    provisioning->state = state;
    if (error != provisioning->error) {
        snprintf(provisioning->error, sizeof(provisioning->error), "%s", error != NULL ? error : "");
    }
    ++provisioning->revision;
    xSemaphoreGive(provisioning->mutex);
}

static esp_err_t start_mode(wt_wifi_provisioning_t provisioning, wifi_mode_t mode)
{
    wt_prov_settings_t settings;
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    settings = provisioning->settings;
    xSemaphoreGive(provisioning->mutex);

    /* 重设 AP 配置时先停止 Wi-Fi，保证热点始终使用所配置的 WPA2 密码。 */
    if (provisioning->wifi_started) {
        esp_err_t err = esp_wifi_stop();
        if (err != ESP_OK) {
            return err;
        }
        provisioning->wifi_started = false;
    }
    xEventGroupClearBits(provisioning->events, EVENT_DISCONNECTED | EVENT_GOT_IP | EVENT_SCAN_DONE);
    esp_err_t err = esp_wifi_set_mode(mode);
    if (err == ESP_OK) {
        err = esp_netif_set_hostname(provisioning->sta, settings.device_name);
    }
    if (err == ESP_OK && mode == WIFI_MODE_APSTA) {
        wifi_config_t ap = {0};
        const size_t length = strlen(settings.ap_ssid);
        memcpy(ap.ap.ssid, settings.ap_ssid, length);
        memcpy(ap.ap.password, settings.ap_password, strlen(settings.ap_password));
        ap.ap.ssid_len = length;
        ap.ap.channel = 1;
        ap.ap.max_connection = 4;
        ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
        err = esp_wifi_set_config(WIFI_IF_AP, &ap);
    }
    if (err != ESP_OK) {
        return err;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) {
        return err;
    }

    provisioning->wifi_started = true;
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    provisioning->ap_active = mode == WIFI_MODE_APSTA;
    snprintf(provisioning->active_ap_ssid, sizeof(provisioning->active_ap_ssid), "%s",
             provisioning->ap_active ? settings.ap_ssid : "");
    xSemaphoreGive(provisioning->mutex);
    return ESP_OK;
}

static void open_setup(wt_wifi_provisioning_t provisioning, const char *error, bool request_scan)
{
    esp_err_t err = start_mode(provisioning, WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Start provisioning AP: %s", esp_err_to_name(err));
        publish(provisioning, WT_PROV_STATE_STARTING, "无法启动配网热点。");
        return;
    }
    err = wt_prov_http_start(provisioning);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Start provisioning HTTP: %s", esp_err_to_name(err));
        publish(provisioning, WT_PROV_STATE_STARTING, "无法启动配网页服务。");
        return;
    }

    publish(provisioning, WT_PROV_STATE_SETUP, error);
    ESP_LOGI(TAG, "Provisioning AP ready: %s at http://192.168.4.1/", provisioning->active_ap_ssid);
    if (request_scan) {
        xEventGroupSetBits(provisioning->events, EVENT_SCAN);
    }
}

static esp_err_t scan_networks(wt_wifi_provisioning_t provisioning, const wt_prov_settings_t *known,
                               candidate_t *candidates, size_t *candidate_count)
{
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    provisioning->scanning = true;
    xSemaphoreGive(provisioning->mutex);
    xEventGroupClearBits(provisioning->events, EVENT_SCAN_DONE);
    esp_err_t err = esp_wifi_scan_start(NULL, false);
    if (err == ESP_OK) {
        const EventBits_t events = xEventGroupWaitBits(provisioning->events, EVENT_SCAN_DONE | EVENTS_CANCEL,
                                                     pdFALSE, pdFALSE, pdMS_TO_TICKS(SCAN_TIMEOUT_MS));
        if (!(events & EVENT_SCAN_DONE) || (events & EVENTS_CANCEL)) {
            (void)esp_wifi_scan_stop();
            err = (events & EVENTS_CANCEL) ? ESP_ERR_INVALID_STATE : ESP_ERR_TIMEOUT;
        }
    }
    uint16_t count = 0;
    if (err == ESP_OK) {
        err = esp_wifi_scan_get_ap_num(&count);
    }

    /* 扫完整个列表，即使网页显示上限之外还有匹配的已保存网络。 */
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    provisioning->scan_count = 0;
    xSemaphoreGive(provisioning->mutex);
    for (uint16_t index = 0; err == ESP_OK && index < count; ++index) {
        wifi_ap_record_t ap = {0};
        err = esp_wifi_scan_get_ap_record(&ap);
        if (err != ESP_OK) {
            break;
        }
        xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
        if (provisioning->scan_count < WT_PROV_SCAN_LIMIT) {
            provisioning->scan[provisioning->scan_count++] = ap;
        }
        xSemaphoreGive(provisioning->mutex);
        if (known != NULL) {
            const int network = find_network(known, (const char *)ap.ssid);
            if (network >= 0) {
                candidate_t candidate = { .network = network, .channel = ap.primary, .rssi = ap.rssi };
                memcpy(candidate.bssid, ap.bssid, sizeof(candidate.bssid));
                insert_candidate(candidates, candidate_count, &candidate);
            }
        }
    }
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    provisioning->scanning = false;
    ++provisioning->revision;
    xSemaphoreGive(provisioning->mutex);
    (void)esp_wifi_clear_ap_list();
    return err;
}

static void insert_candidate(candidate_t *candidates, size_t *count, const candidate_t *candidate)
{
    size_t index = 0;
    while (index < *count && candidates[index].rssi >= candidate->rssi) {
        ++index;
    }
    if (index == CANDIDATE_LIMIT) {
        return;
    }
    if (*count < CANDIDATE_LIMIT) {
        ++*count;
    }
    memmove(&candidates[index + 1], &candidates[index], (*count - index - 1) * sizeof(*candidates));
    candidates[index] = *candidate;
}

static int find_network(const wt_prov_settings_t *settings, const char *ssid)
{
    for (size_t index = 0; index < settings->network_count; ++index) {
        if (strcmp(ssid, settings->networks[index].ssid) == 0) {
            return index;
        }
    }
    return -1;
}

static void disconnect_station(wt_wifi_provisioning_t provisioning)
{
    xEventGroupClearBits(provisioning->events, EVENT_DISCONNECTED | EVENT_GOT_IP);
    if (esp_wifi_disconnect() == ESP_OK) {
        xEventGroupWaitBits(provisioning->events, EVENT_DISCONNECTED, pdTRUE, pdFALSE, pdMS_TO_TICKS(250));
    }
    xEventGroupClearBits(provisioning->events, EVENT_DISCONNECTED | EVENT_GOT_IP);
}

static esp_err_t connect_station(wt_wifi_provisioning_t provisioning, const wt_prov_network_t *network,
                                  const uint8_t *bssid, uint8_t channel)
{
    disconnect_station(provisioning);
    if (xEventGroupGetBits(provisioning->events) & EVENTS_CANCEL) {
        return ESP_ERR_INVALID_STATE;
    }

    wifi_config_t wifi = {0};
    memcpy(wifi.sta.ssid, network->ssid, strlen(network->ssid));
    memcpy(wifi.sta.password, network->password, strlen(network->password));
    wifi.sta.channel = channel;
    wifi.sta.threshold.authmode = network->password[0] != '\0' ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    wifi.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    if (bssid != NULL) {
        wifi.sta.bssid_set = true;
        memcpy(wifi.sta.bssid, bssid, sizeof(wifi.sta.bssid));
    }

    uint8_t seconds;
    esp_err_t err;
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    seconds = provisioning->settings.timeout_seconds;
    err = esp_netif_set_hostname(provisioning->sta, provisioning->settings.device_name);
    xSemaphoreGive(provisioning->mutex);
    if (err == ESP_OK) {
        err = esp_wifi_set_config(WIFI_IF_STA, &wifi);
    }
    if (err == ESP_OK) {
        err = esp_wifi_connect();
    }
    if (err != ESP_OK) {
        return err;
    }

    const EventBits_t events = xEventGroupWaitBits(provisioning->events,
                                                 EVENT_DISCONNECTED | EVENT_GOT_IP | EVENTS_CANCEL,
                                                 pdFALSE, pdFALSE, pdMS_TO_TICKS(seconds * 1000U));
    if (events & EVENTS_CANCEL) {
        disconnect_station(provisioning);
        return ESP_ERR_INVALID_STATE;
    }
    if ((events & EVENT_GOT_IP) && !(events & EVENT_DISCONNECTED)) {
        /* 获取地址后仍可能立即掉线，保留断线事件供工作任务处理。 */
        xEventGroupClearBits(provisioning->events, EVENT_GOT_IP);
        return ESP_OK;
    }
    disconnect_station(provisioning);
    return events & EVENT_DISCONNECTED ? ESP_FAIL : ESP_ERR_TIMEOUT;
}

static void report_online(wt_wifi_provisioning_t provisioning)
{
    wifi_ap_record_t ap = {0};
    esp_netif_ip_info_t ip = {0};
    (void)esp_wifi_sta_get_ap_info(&ap);
    (void)esp_netif_get_ip_info(provisioning->sta, &ip);
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    provisioning->state = WT_PROV_STATE_ONLINE;
    provisioning->connected_ap = ap;
    provisioning->error[0] = '\0';
    ++provisioning->revision;
    xSemaphoreGive(provisioning->mutex);
    ESP_LOGI(TAG, "Online: %s, IPv4 " IPSTR ", free internal heap %zu bytes",
             ap.ssid, IP2STR(&ip.ip), heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

static void auto_connect(wt_wifi_provisioning_t provisioning)
{
    wt_prov_settings_t settings;
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    settings = provisioning->settings;
    xSemaphoreGive(provisioning->mutex);
    if (settings.network_count == 0) {
        open_setup(provisioning, provisioning->error, true);
        return;
    }

    publish(provisioning, WT_PROV_STATE_STARTING, NULL);
    esp_err_t err = start_mode(provisioning, WIFI_MODE_STA);
    candidate_t candidates[CANDIDATE_LIMIT] = {0};
    size_t count = 0;
    if (err == ESP_OK) {
        err = scan_networks(provisioning, &settings, candidates, &count);
    }
    if (err == ESP_OK && count > 0) {
        publish(provisioning, WT_PROV_STATE_CONNECTING, NULL);
        for (size_t trial = 0; trial < settings.attempts; ++trial) {
            const candidate_t *candidate = &candidates[trial % count];
            err = connect_station(provisioning, &settings.networks[candidate->network],
                                  candidate->bssid, candidate->channel);
            if (err == ESP_OK) {
                report_online(provisioning);
                return;
            }
            if (xEventGroupGetBits(provisioning->events) & EVENTS_CANCEL) {
                return;
            }
        }
    }
    if (!(xEventGroupGetBits(provisioning->events) & EVENTS_CANCEL)) {
        open_setup(provisioning, count > 0 ? "自动连接次数已用完。" : "未找到已保存的网络。", err != ESP_OK && count == 0);
    }
}

static void handle_connect(wt_wifi_provisioning_t provisioning)
{
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    if (!provisioning->request_pending || provisioning->state != WT_PROV_STATE_CONNECTING) {
        xSemaphoreGive(provisioning->mutex);
        return;
    }
    wt_prov_connect_t request = provisioning->pending;
    memset(&provisioning->pending, 0, sizeof(provisioning->pending));
    provisioning->request_pending = false;
    xSemaphoreGive(provisioning->mutex);

    const uint8_t *bssid = request.bssid_set ? request.bssid : NULL;
    esp_err_t err = connect_station(provisioning, &request.network, bssid, 0);
    if (err != ESP_OK) {
        if (!(xEventGroupGetBits(provisioning->events) & EVENTS_CANCEL)) {
            publish(provisioning, WT_PROV_STATE_SETUP, "连接失败，请检查 Wi-Fi 凭据或 DHCP。");
        }
        return;
    }

    err = store_network(provisioning, &request);
    if (err != ESP_OK) {
        disconnect_station(provisioning);
        publish(provisioning, WT_PROV_STATE_SETUP, "已连接，但配置写入失败。");
        return;
    }
    ESP_LOGI(TAG, "Saved network credentials; scheduling software restart");
    restart_after_notice(provisioning, RESTART_NOTICE_MS);
}

static esp_err_t store_network(wt_wifi_provisioning_t provisioning, const wt_prov_connect_t *request)
{
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    wt_prov_settings_t next = provisioning->settings;
    int index = find_network(&next, request->network.ssid);
    if (index < 0 && next.network_count == WT_PROV_NETWORK_LIMIT) {
        index = find_network(&next, request->replace_ssid);
    } else if (index < 0) {
        index = next.network_count++;
    }
    if (index < 0) {
        xSemaphoreGive(provisioning->mutex);
        return ESP_ERR_NO_MEM;
    }
    next.networks[index] = request->network;
    esp_err_t err = wt_prov_store_save(provisioning, &next);
    if (err == ESP_OK) {
        provisioning->settings = next;
    }
    xSemaphoreGive(provisioning->mutex);
    return err;
}

static void handle_reset(wt_wifi_provisioning_t provisioning)
{
    if (provisioning->storage_unavailable) {
        return;
    }
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    provisioning->request_pending = false;
    memset(&provisioning->pending, 0, sizeof(provisioning->pending));
    wt_prov_settings_t next = provisioning->settings;
    next.network_count = 0;
    memset(next.networks, 0, sizeof(next.networks));

    const esp_err_t err = wt_prov_store_save(provisioning, &next);
    if (err == ESP_OK) {
        provisioning->settings = next;
    }
    xSemaphoreGive(provisioning->mutex);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Saved networks cleared; scheduling software restart");
        restart_after_notice(provisioning, RESTART_NOTICE_MS);
    } else {
        ESP_LOGE(TAG, "Clear saved networks: %s", esp_err_to_name(err));
        report_restart_failure(provisioning, "清除 Wi-Fi 凭据失败。");
    }
}

static void handle_setup(wt_wifi_provisioning_t provisioning)
{
    esp_err_t err = wt_prov_store_request_setup(provisioning);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Provisioning requested; scheduling software restart");
        restart_after_notice(provisioning, HTTP_DISCONNECT_GRACE_MS);
    } else {
        ESP_LOGE(TAG, "Save provisioning boot marker: %s", esp_err_to_name(err));
        report_restart_failure(provisioning, "写入配网启动标记失败。");
    }
}

static void restart_after_notice(wt_wifi_provisioning_t provisioning, uint32_t delay_ms)
{
    publish(provisioning, WT_PROV_STATE_RESTARTING, NULL);
    /* 保留取消事件，交给主循环按既有顺序处理。 */
    const EventBits_t pending = xEventGroupWaitBits(provisioning->events, EVENTS_CANCEL, pdFALSE, pdFALSE,
                                                  pdMS_TO_TICKS(delay_ms));
    if (!(pending & EVENTS_CANCEL)) {
        esp_restart();
    }
}

static void report_restart_failure(wt_wifi_provisioning_t provisioning, const char *error)
{
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    const wt_prov_state_t state = provisioning->state;
    const bool ap_active = provisioning->ap_active;
    xSemaphoreGive(provisioning->mutex);
    if (ap_active) {
        publish(provisioning, WT_PROV_STATE_SETUP, error);
    } else if (state == WT_PROV_STATE_ONLINE) {
        publish(provisioning, WT_PROV_STATE_ONLINE, error);
    } else {
        open_setup(provisioning, error, true);
    }
}
