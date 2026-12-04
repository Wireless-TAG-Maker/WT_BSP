/**
 * @file provision_http.c
 * @brief 内置配网页面、状态查询和受保护的配置请求。
 */

/* ==================== [Includes] ========================================== */

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "provision_internal.h"
#include "psa/crypto.h"
#include "sdkconfig.h"

/* ==================== [Defines] =========================================== */

#define HTTP_BODY_LIMIT 768
#define HTTP_HEADER_LIMIT 256
#define JSON_DEPTH_LIMIT 6
#define SESSION_BYTES 32
#define ADMIN_KDF_ITERATIONS 60000U
#define LOGIN_RETRY_US 1000000LL
#define SESSION_COOKIE "wt_session="

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t serve_page(httpd_req_t *request);
static esp_err_t serve_status(httpd_req_t *request);
static esp_err_t serve_action(httpd_req_t *request);
static esp_err_t send_json(httpd_req_t *request, const char *status, cJSON *body);
static esp_err_t send_error(httpd_req_t *request, const char *status, const char *message);
static esp_err_t send_locked(httpd_req_t *request);
static esp_err_t send_storage_unavailable(httpd_req_t *request);
static bool storage_unavailable(wt_wifi_provisioning_t provisioning);
static bool allowed_host(httpd_req_t *request, char host[HTTP_HEADER_LIMIT]);
static bool same_origin(httpd_req_t *request);
static bool authorized(httpd_req_t *request, wt_wifi_provisioning_t provisioning);
static void issue_session(wt_wifi_provisioning_t provisioning, char cookie[128]);
static void clear_session(wt_wifi_provisioning_t provisioning, char cookie[128]);
static cJSON *read_request(httpd_req_t *request);
static bool within_json_depth(const char *text);
static esp_err_t connect_network(wt_wifi_provisioning_t provisioning, const cJSON *body);
static esp_err_t save_settings(wt_wifi_provisioning_t provisioning, const cJSON *body);
static esp_err_t manage_password(wt_wifi_provisioning_t provisioning, const cJSON *body, char cookie[128]);
static esp_err_t manage_protection(wt_wifi_provisioning_t provisioning, const cJSON *body, char cookie[128]);
static esp_err_t login(wt_wifi_provisioning_t provisioning, const cJSON *body, char cookie[128]);
static esp_err_t hash_password(const char *password, const uint8_t *salt, uint8_t *digest);
static esp_err_t verify_password(wt_wifi_provisioning_t provisioning, const char *password);
static bool constant_equal(const void *first, const void *second, size_t size);
static void encode_hex(char *text, const uint8_t *data, size_t size);
static bool decode_mac(const char *text, uint8_t mac[6]);
static void add_mac(cJSON *object, const char *key, const uint8_t mac[6]);
static void add_ipv4(cJSON *object, const char *key, const esp_ip4_addr_t *ip);
static void add_firmware(cJSON *firmware, const wt_wifi_provisioning_config_t *config);
static void add_device(cJSON *device, const wt_wifi_provisioning_config_t *config);
static const char *auth_name(wifi_auth_mode_t mode);
static const char *phy_name(wifi_phy_mode_t mode);
static const char *phase_name(wt_prov_state_t state);
static const char *reset_reason(void);
static const char *chip_name(esp_chip_model_t model);
static bool valid_name(const char *name);
static bool valid_wifi_password(const char *password, bool hotspot);
static bool read_uint8(const cJSON *body, const char *key, uint8_t *out);
static const char *string_field(const cJSON *body, const char *key);

/* ==================== [Static Variables] ================================== */

extern const uint8_t web_index_start[] asm("_binary_index_html_start");
extern const uint8_t web_index_end[] asm("_binary_index_html_end");

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_prov_http_start(wt_wifi_provisioning_t provisioning)
{
    if (provisioning->server_ready) {
        return ESP_OK;
    }
    esp_err_t result = wt_prov_http_stop(provisioning);
    if (result != ESP_OK) {
        return result;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 3;
    config.send_wait_timeout = 3;

    result = httpd_start(&provisioning->server, &config);
    if (result != ESP_OK) {
        return result;
    }

    const httpd_uri_t routes[] = {
        { .uri = "/", .method = HTTP_GET, .handler = serve_page, .user_ctx = provisioning },
        { .uri = "/api/status", .method = HTTP_GET, .handler = serve_status, .user_ctx = provisioning },
        { .uri = "/api/action", .method = HTTP_POST, .handler = serve_action, .user_ctx = provisioning },
    };
    for (size_t index = 0; index < sizeof(routes) / sizeof(routes[0]); index++) {
        result = httpd_register_uri_handler(provisioning->server, &routes[index]);
        if (result != ESP_OK) {
            wt_prov_http_stop(provisioning);
            return result;
        }
    }
    provisioning->server_ready = true;
    return ESP_OK;
}

esp_err_t wt_prov_http_stop(wt_wifi_provisioning_t provisioning)
{
    if (!provisioning->server) {
        return ESP_OK;
    }

    esp_err_t result = httpd_stop(provisioning->server);
    if (result == ESP_OK) {
        provisioning->server = NULL;
        provisioning->server_ready = false;
        memset(provisioning->session, 0, sizeof(provisioning->session));
    }
    return result;
}

/* ==================== [Static Functions] ================================== */

static esp_err_t serve_page(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Content-Security-Policy",
                       "default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; "
                       "img-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'self'");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, (const char *)web_index_start, web_index_end - web_index_start);
}

static esp_err_t serve_status(httpd_req_t *request)
{
    wt_wifi_provisioning_t provisioning = request->user_ctx;
    char host[HTTP_HEADER_LIMIT];
    if (!allowed_host(request, host)) {
        return send_error(request, "403 Forbidden", "请通过设备的管理地址访问。");
    }
    if (storage_unavailable(provisioning)) {
        return send_storage_unavailable(request);
    }
    if (!authorized(request, provisioning)) {
        return send_locked(request);
    }

    cJSON *body = cJSON_CreateObject();
    cJSON *settings = body ? cJSON_AddObjectToObject(body, "settings") : NULL;
    cJSON *networks = body ? cJSON_AddArrayToObject(body, "networks") : NULL;
    cJSON *scan = body ? cJSON_AddArrayToObject(body, "scan") : NULL;
    cJSON *network = body ? cJSON_AddObjectToObject(body, "network") : NULL;
    cJSON *firmware = body ? cJSON_AddObjectToObject(body, "firmware") : NULL;
    cJSON *device = body ? cJSON_AddObjectToObject(body, "device") : NULL;
    if (!settings || !networks || !scan || !network || !firmware || !device) {
        cJSON_Delete(body);
        return send_error(request, "500 Internal Server Error", "设备内存不足。");
    }

    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    const wt_prov_settings_t *stored = &provisioning->settings;
    const wt_prov_state_t phase = provisioning->request_pending ? WT_PROV_STATE_CONNECTING : provisioning->state;
    const bool online = phase == WT_PROV_STATE_ONLINE;
    const bool hotspot = provisioning->ap_active;
    wifi_ap_record_t connected_ap = provisioning->connected_ap;
    cJSON_AddStringToObject(body, "phase", phase_name(phase));
    cJSON_AddBoolToObject(body, "apActive", hotspot);
    cJSON_AddBoolToObject(body, "scanning", provisioning->scanning);
    cJSON_AddNumberToObject(body, "revision", provisioning->revision);
    if (provisioning->error[0]) {
        cJSON_AddStringToObject(body, "error", provisioning->error);
    }
    if (provisioning->config.fs_path) {
        cJSON_AddStringToObject(body, "storagePath", provisioning->config.fs_path);
    }
    cJSON_AddStringToObject(settings, "name", stored->device_name);
    cJSON_AddStringToObject(settings, "hotspot", stored->ap_ssid);
    cJSON_AddStringToObject(settings, "storage", stored->use_fs ? "fs" : "nvs");
    cJSON_AddNumberToObject(settings, "retries", stored->attempts);
    cJSON_AddNumberToObject(settings, "timeout", stored->timeout_seconds);
    cJSON_AddNumberToObject(settings, "resetHold", stored->reset_hold_seconds);
    cJSON_AddBoolToObject(settings, "adminProtection", stored->admin_enabled);
    cJSON_AddBoolToObject(settings, "adminConfigured", stored->admin_set);
    for (size_t index = 0; index < stored->network_count; index++) {
        cJSON *ssid = cJSON_CreateString(stored->networks[index].ssid);
        if (ssid) {
            cJSON_AddItemToArray(networks, ssid);
        }
    }
    for (size_t index = 0; index < provisioning->scan_count; index++) {
        const wifi_ap_record_t *record = &provisioning->scan[index];
        cJSON *point = cJSON_CreateObject();
        if (!point) {
            break;
        }
        cJSON_AddItemToArray(scan, point);
        add_mac(point, "id", record->bssid);
        cJSON_AddStringToObject(point, "ssid", (const char *)record->ssid);
        cJSON_AddNumberToObject(point, "channel", record->primary);
        cJSON_AddNumberToObject(point, "rssi", record->rssi);
        cJSON_AddStringToObject(point, "security", auth_name(record->authmode));
    }
    if (hotspot && !online) {
        cJSON_AddStringToObject(network, "hotspot", provisioning->active_ap_ssid);
    }
    xSemaphoreGive(provisioning->mutex);

    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) == ESP_OK) {
        const char *name = mode == WIFI_MODE_STA ? "STA" : mode == WIFI_MODE_AP ? "SoftAP" : "AP + STA";
        cJSON_AddStringToObject(network, "mode", name);
    }

    uint8_t mac[6];
    if (esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK) {
        add_mac(network, "staMac", mac);
    }
    if (esp_wifi_get_mac(WIFI_IF_AP, mac) == ESP_OK) {
        add_mac(network, "apMac", mac);
    }

    esp_netif_ip_info_t ip;
    esp_netif_t *netif = online ? provisioning->sta : provisioning->ap;
    if (netif && esp_netif_get_ip_info(netif, &ip) == ESP_OK) {
        add_ipv4(network, "address", &ip.ip);
        add_ipv4(network, "mask", &ip.netmask);
        if (online) {
            add_ipv4(network, "gateway", &ip.gw);
        }
    }
    if (online && netif) {
        esp_netif_dns_info_t dns;
        if (esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK
                && dns.ip.type == ESP_IPADDR_TYPE_V4) {
            add_ipv4(network, "dns", &dns.ip.u_addr.ip4);
        }
        esp_wifi_sta_get_ap_info(&connected_ap);
        cJSON_AddStringToObject(network, "ssid", (const char *)connected_ap.ssid);
        add_mac(network, "bssid", connected_ap.bssid);
        cJSON_AddNumberToObject(network, "channel", connected_ap.primary);
        cJSON_AddNumberToObject(network, "rssi", connected_ap.rssi);
        cJSON_AddStringToObject(network, "security", auth_name(connected_ap.authmode));
        wifi_phy_mode_t phy;
        if (esp_wifi_sta_get_negotiated_phymode(&phy) == ESP_OK) {
            cJSON_AddStringToObject(network, "phy", phy_name(phy));
        }
    } else if (hotspot) {
        wifi_sta_list_t clients;
        if (esp_wifi_ap_get_sta_list(&clients) == ESP_OK) {
            cJSON_AddNumberToObject(network, "apClients", clients.num);
        }
        cJSON_AddStringToObject(network, "security", "WPA2-PSK");
        uint8_t channel;
        wifi_second_chan_t secondary;
        if (esp_wifi_get_channel(&channel, &secondary) == ESP_OK) {
            cJSON_AddNumberToObject(network, "channel", channel);
        }
    }

    add_device(device, &provisioning->config);
    add_firmware(firmware, &provisioning->config);
    return send_json(request, "200 OK", body);
}

static esp_err_t serve_action(httpd_req_t *request)
{
    wt_wifi_provisioning_t provisioning = request->user_ctx;
    if (!same_origin(request)) {
        return send_error(request, "403 Forbidden", "请从设备管理页面提交设置。");
    }
    if (storage_unavailable(provisioning)) {
        return send_storage_unavailable(request);
    }
    if (request->content_len > HTTP_BODY_LIMIT) {
        send_error(request, "413 Content Too Large", "请求体过大。");
        return ESP_FAIL;
    }
    cJSON *body = read_request(request);
    if (!body) {
        return send_error(request, "400 Bad Request", "请求体必须为有效的 JSON 对象。");
    }
    const char *action = string_field(body, "action");
    if (!action) {
        cJSON_Delete(body);
        return send_error(request, "400 Bad Request", "缺少操作。");
    }

    char cookie[128] = {0};
    const bool login_requested = strcmp(action, "login") == 0;
    if (!login_requested && !authorized(request, provisioning)) {
        cJSON_Delete(body);
        return send_locked(request);
    }

    esp_err_t result = ESP_ERR_INVALID_ARG;
    const char *message = "操作或参数无效。";
    const bool restart = strcmp(action, "restart") == 0;
    const bool reset = strcmp(action, "reset") == 0;
    if (restart || reset) {
        result = ESP_OK;
    } else if (login_requested) {
        result = login(provisioning, body, cookie);
        message = result == ESP_ERR_TIMEOUT ? "请稍后再试。" : "管理员密码错误。";
    } else if (strcmp(action, "logout") == 0) {
        clear_session(provisioning, cookie);
        result = ESP_OK;
    } else if (strcmp(action, "admin_password") == 0) {
        result = manage_password(provisioning, body, cookie);
        message = result == ESP_ERR_INVALID_ARG ? "请输入 8 到 64 字节的新密码。" :
                  result == ESP_ERR_TIMEOUT ? "请稍后再试。" :
                  result == ESP_ERR_INVALID_STATE ? "当前管理员密码错误。" : "无法保存管理员密码。";
    } else if (strcmp(action, "admin_protection") == 0) {
        result = manage_protection(provisioning, body, cookie);
        message = "无法更改登录保护，请先保存管理员密码。";
    } else if (strcmp(action, "settings") == 0) {
        result = save_settings(provisioning, body);
        message = result == ESP_ERR_INVALID_ARG
                  ? "请检查设备名、热点密码和数值范围（1 到 255）。" : "无法写入设置，原有配置仍然生效。";
    } else if (strcmp(action, "scan") == 0) {
        result = wt_prov_scan(provisioning);
        message = "设备正在处理连接，请稍后再扫描。";
    } else if (strcmp(action, "setup") == 0) {
        result = wt_prov_setup(provisioning);
        message = "暂时无法开启配网热点。";
    } else if (strcmp(action, "connect") == 0) {
        result = connect_network(provisioning, body);
        message = "无法提交连接，请检查 Wi-Fi 名称、密码和替换选项。";
    } else if (strcmp(action, "storage_check") == 0) {
        xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
        result = wt_prov_store_probe_fs(provisioning);
        xSemaphoreGive(provisioning->mutex);
        message = "未检测到可写的文件系统，已保留当前存储方式。";
    }

    cJSON_Delete(body);
    if (result != ESP_OK) {
        if (result == ESP_ERR_TIMEOUT && login_requested) {
            return send_error(request, "429 Too Many Requests", message);
        }
        return send_error(request, login_requested ? "401 Unauthorized" : "400 Bad Request", message);
    }
    if (cookie[0]) {
        httpd_resp_set_hdr(request, "Set-Cookie", cookie);
    }
    httpd_resp_set_type(request, "application/json; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    result = httpd_resp_sendstr(request, "{\"ok\":true}");
    /* Wi-Fi 改变前，先让客户端接收已接受请求的响应。 */
    if (result == ESP_OK && restart) {
        wt_prov_restart(provisioning);
    }
    if (result == ESP_OK && reset) {
        wt_wifi_provisioning_request_reset(provisioning);
    }
    return result;
}

static esp_err_t send_json(httpd_req_t *request, const char *status, cJSON *body)
{
    char *text = body ? cJSON_PrintUnformatted(body) : NULL;
    cJSON_Delete(body);
    httpd_resp_set_type(request, "application/json; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    if (!text) {
        httpd_resp_set_status(request, "500 Internal Server Error");
        return httpd_resp_sendstr(request, "{\"message\":\"设备内存不足。\"}");
    }

    httpd_resp_set_status(request, status);
    esp_err_t result = httpd_resp_sendstr(request, text);
    cJSON_free(text);
    return result;
}

static esp_err_t send_error(httpd_req_t *request, const char *status, const char *message)
{
    cJSON *body = cJSON_CreateObject();
    if (body) {
        cJSON_AddStringToObject(body, "message", message);
    }
    return send_json(request, status, body);
}

static esp_err_t send_locked(httpd_req_t *request)
{
    cJSON *body = cJSON_CreateObject();
    if (body) {
        cJSON_AddBoolToObject(body, "auth_required", true);
        cJSON_AddStringToObject(body, "message", "请登录设备管理页面。");
    }
    return send_json(request, "401 Unauthorized", body);
}

static esp_err_t send_storage_unavailable(httpd_req_t *request)
{
    cJSON *body = cJSON_CreateObject();
    if (body) {
        cJSON_AddBoolToObject(body, "storageUnavailable", true);
        cJSON_AddStringToObject(body, "message", "配置存储暂不可用，请恢复存储后重启设备。");
    }
    return send_json(request, "503 Service Unavailable", body);
}

static bool storage_unavailable(wt_wifi_provisioning_t provisioning)
{
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    bool unavailable = provisioning->storage_unavailable;
    xSemaphoreGive(provisioning->mutex);
    return unavailable;
}

static bool allowed_host(httpd_req_t *request, char host[HTTP_HEADER_LIMIT])
{
    if (httpd_req_get_hdr_value_str(request, "Host", host, HTTP_HEADER_LIMIT) != ESP_OK) {
        return false;
    }

    /* 只接受管理地址或本机仿真入口，保护默认开放的管理页免受 DNS 重绑定。 */
    if (strncmp(host, "localhost", sizeof("localhost") - 1) == 0) {
        return host[9] == ':' || host[9] == '\0';
    }
    char address[INET6_ADDRSTRLEN];
    const char *first = host;
    const char *last = strchr(host, ':');
    int family = AF_INET;
    if (host[0] == '[') {
        first++;
        last = strchr(first, ']');
        family = AF_INET6;
        if (!last || (last[1] && last[1] != ':')) {
            return false;
        }
    }

    size_t length = last ? last - first : strlen(first);
    if (!length || length >= sizeof(address)) {
        return false;
    }
    memcpy(address, first, length);
    address[length] = '\0';
    uint32_t parsed[4];
    return inet_pton(family, address, parsed) == 1;
}

static bool same_origin(httpd_req_t *request)
{
    char host[HTTP_HEADER_LIMIT];
    if (!allowed_host(request, host)) {
        return false;
    }
    if (httpd_req_get_hdr_value_len(request, "Origin") == 0) {
        return true;
    }

    char origin[HTTP_HEADER_LIMIT];
    return httpd_req_get_hdr_value_str(request, "Origin", origin, sizeof(origin)) == ESP_OK
           && strncmp(origin, "http://", 7) == 0 && strcmp(origin + 7, host) == 0;
}

static bool authorized(httpd_req_t *request, wt_wifi_provisioning_t provisioning)
{
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    bool protected = provisioning->settings.admin_enabled;
    xSemaphoreGive(provisioning->mutex);
    if (!protected) {
        return true;
    }
    if (!provisioning->session[0]) {
        return false;
    }

    char cookie[HTTP_HEADER_LIMIT];
    if (httpd_req_get_hdr_value_str(request, "Cookie", cookie, sizeof(cookie)) != ESP_OK) {
        return false;
    }

    const char *name = cookie;
    while (name && *name) {
        while (*name == ' ') {
            name++;
        }
        const char *next = strchr(name, ';');
        size_t span = next ? (size_t)(next - name) : strlen(name);
        const size_t prefix = sizeof(SESSION_COOKIE) - 1;
        if (span == SESSION_BYTES * 2 + prefix && memcmp(name, SESSION_COOKIE, prefix) == 0) {
            return constant_equal(name + prefix, provisioning->session, SESSION_BYTES * 2);
        }
        name = next ? next + 1 : NULL;
    }
    return false;
}

static void issue_session(wt_wifi_provisioning_t provisioning, char cookie[128])
{
    uint8_t token[SESSION_BYTES];
    esp_fill_random(token, sizeof(token));
    encode_hex(provisioning->session, token, sizeof(token));
    snprintf(cookie, 128, SESSION_COOKIE "%s; Path=/; HttpOnly; SameSite=Strict", provisioning->session);
}

static void clear_session(wt_wifi_provisioning_t provisioning, char cookie[128])
{
    memset(provisioning->session, 0, sizeof(provisioning->session));
    snprintf(cookie, 128, SESSION_COOKIE "; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
}

static cJSON *read_request(httpd_req_t *request)
{
    if (!request->content_len || request->content_len > HTTP_BODY_LIMIT) {
        return NULL;
    }
    char type[32];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK
            || strcmp(type, "application/json") != 0) {
        return NULL;
    }

    char text[HTTP_BODY_LIMIT + 1];
    size_t length = 0;
    while (length < request->content_len) {
        int received = httpd_req_recv(request, text + length, request->content_len - length);
        if (received <= 0) {
            return NULL;
        }
        length += received;
    }
    text[length] = '\0';
    if (strlen(text) != length || !within_json_depth(text)) {
        return NULL;
    }
    cJSON *body = cJSON_ParseWithLengthOpts(text, length + 1, NULL, true);
    memset(text, 0, sizeof(text));
    if (!cJSON_IsObject(body)) {
        cJSON_Delete(body);
        return NULL;
    }
    return body;
}

static bool within_json_depth(const char *text)
{
    unsigned depth = 0;
    bool quoted = false;
    for (; *text; text++) {
        if (quoted && *text == '\\' && text[1]) {
            text++;
        } else if (*text == '"') {
            quoted = !quoted;
        } else if (!quoted && (*text == '{' || *text == '[')) {
            if (++depth > JSON_DEPTH_LIMIT) {
                return false;
            }
        } else if (!quoted && (*text == '}' || *text == ']')) {
            if (!depth) {
                return false;
            }
            depth--;
        }
    }
    return depth == 0 && !quoted;
}

static esp_err_t connect_network(wt_wifi_provisioning_t provisioning, const cJSON *body)
{
    wt_prov_connect_t candidate = {0};
    const char *ssid = string_field(body, "ssid");
    const char *password = string_field(body, "password");
    const char *replace = string_field(body, "replace");
    const char *bssid = string_field(body, "bssid");

    if (!ssid || !ssid[0] || strlen(ssid) >= sizeof(candidate.network.ssid)
            || !valid_wifi_password(password, false)
            || (replace && strlen(replace) >= sizeof(candidate.replace_ssid))
            || (bssid && !decode_mac(bssid, candidate.bssid))) {
        return ESP_ERR_INVALID_ARG;
    }
    strcpy(candidate.network.ssid, ssid);
    strcpy(candidate.network.password, password);
    if (replace) {
        strcpy(candidate.replace_ssid, replace);
    }
    candidate.bssid_set = bssid != NULL;
    return wt_prov_connect(provisioning, &candidate);
}

static esp_err_t save_settings(wt_wifi_provisioning_t provisioning, const cJSON *body)
{
    const char *name = string_field(body, "name");
    const char *hotspot = string_field(body, "hotspot");
    const char *password = string_field(body, "hotspotPassword");
    const char *storage = string_field(body, "storage");
    uint8_t retries;
    uint8_t timeout;
    uint8_t hold;
    if (!valid_name(name) || !hotspot || !hotspot[0] || strlen(hotspot) >= WT_PROV_SSID_SIZE
            || (password && password[0] && !valid_wifi_password(password, true))
            || !storage || (strcmp(storage, "nvs") && strcmp(storage, "fs"))
            || !read_uint8(body, "retries", &retries) || !read_uint8(body, "timeout", &timeout)
            || !read_uint8(body, "resetHold", &hold)) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    wt_prov_settings_t candidate = provisioning->settings;
    strcpy(candidate.device_name, name);
    strcpy(candidate.ap_ssid, hotspot);
    if (password && password[0]) {
        strcpy(candidate.ap_password, password);
    }
    candidate.attempts = retries;
    candidate.timeout_seconds = timeout;
    candidate.reset_hold_seconds = hold;
    candidate.use_fs = strcmp(storage, "fs") == 0;

    esp_err_t result = wt_prov_store_save(provisioning, &candidate);
    if (result == ESP_OK) {
        provisioning->settings = candidate;
    }
    xSemaphoreGive(provisioning->mutex);
    return result;
}

static esp_err_t manage_password(wt_wifi_provisioning_t provisioning, const cJSON *body, char cookie[128])
{
    const char *password = string_field(body, "password");
    if (!password || strlen(password) < 8 || strlen(password) >= WT_PROV_PASSWORD_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    const bool admin_set = provisioning->settings.admin_set;
    xSemaphoreGive(provisioning->mutex);
    if (admin_set) {
        const char *current = string_field(body, "current");
        esp_err_t result = verify_password(provisioning, current);
        if (result != ESP_OK) {
            return result;
        }
    }

    uint8_t salt[WT_PROV_SALT_SIZE];
    uint8_t digest[WT_PROV_HASH_SIZE];
    esp_fill_random(salt, sizeof(salt));
    esp_err_t result = hash_password(password, salt, digest);
    if (result != ESP_OK) {
        return result;
    }

    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    wt_prov_settings_t candidate = provisioning->settings;
    candidate.admin_set = true;
    memcpy(candidate.admin_salt, salt, sizeof(salt));
    memcpy(candidate.admin_hash, digest, sizeof(digest));
    result = wt_prov_store_save(provisioning, &candidate);
    if (result == ESP_OK) {
        provisioning->settings = candidate;
        if (candidate.admin_enabled) {
            issue_session(provisioning, cookie);
        }
    }
    xSemaphoreGive(provisioning->mutex);
    return result;
}

static esp_err_t manage_protection(wt_wifi_provisioning_t provisioning, const cJSON *body, char cookie[128])
{
    const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(body, "enabled");
    if (!cJSON_IsBool(enabled)) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    wt_prov_settings_t candidate = provisioning->settings;
    if (!candidate.admin_set) {
        xSemaphoreGive(provisioning->mutex);
        return ESP_ERR_INVALID_STATE;
    }
    candidate.admin_enabled = cJSON_IsTrue(enabled);
    esp_err_t result = wt_prov_store_save(provisioning, &candidate);
    if (result == ESP_OK) {
        provisioning->settings = candidate;
        if (candidate.admin_enabled) {
            issue_session(provisioning, cookie);
        } else {
            clear_session(provisioning, cookie);
        }
    }
    xSemaphoreGive(provisioning->mutex);
    return result;
}

static esp_err_t login(wt_wifi_provisioning_t provisioning, const cJSON *body, char cookie[128])
{
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    bool enabled = provisioning->settings.admin_enabled;
    xSemaphoreGive(provisioning->mutex);
    if (!enabled) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t result = verify_password(provisioning, string_field(body, "password"));
    if (result == ESP_OK) {
        issue_session(provisioning, cookie);
    }
    return result;
}

static esp_err_t hash_password(const char *password, const uint8_t *salt, uint8_t *digest)
{
    if (psa_crypto_init() != PSA_SUCCESS) {
        return ESP_FAIL;
    }

    psa_key_derivation_operation_t op = PSA_KEY_DERIVATION_OPERATION_INIT;
    psa_status_t result = psa_key_derivation_setup(&op, PSA_ALG_PBKDF2_HMAC(PSA_ALG_SHA_256));
    if (result == PSA_SUCCESS) {
        result = psa_key_derivation_input_integer(&op, PSA_KEY_DERIVATION_INPUT_COST, ADMIN_KDF_ITERATIONS);
    }
    if (result == PSA_SUCCESS) {
        result = psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_SALT, salt, WT_PROV_SALT_SIZE);
    }
    if (result == PSA_SUCCESS) {
        result = psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_PASSWORD,
                                               (const uint8_t *)password, strlen(password));
    }
    if (result == PSA_SUCCESS) {
        result = psa_key_derivation_output_bytes(&op, digest, WT_PROV_HASH_SIZE);
    }
    psa_key_derivation_abort(&op);
    return result == PSA_SUCCESS ? ESP_OK : ESP_FAIL;
}

static esp_err_t verify_password(wt_wifi_provisioning_t provisioning, const char *password)
{
    int64_t now = esp_timer_get_time();
    if (now < provisioning->login_after_us) {
        return ESP_ERR_TIMEOUT;
    }
    provisioning->login_after_us = now + LOGIN_RETRY_US;

    uint8_t salt[WT_PROV_SALT_SIZE];
    uint8_t expected[WT_PROV_HASH_SIZE];
    xSemaphoreTake(provisioning->mutex, portMAX_DELAY);
    memcpy(salt, provisioning->settings.admin_salt, sizeof(salt));
    memcpy(expected, provisioning->settings.admin_hash, sizeof(expected));
    xSemaphoreGive(provisioning->mutex);

    if (!password || strlen(password) >= WT_PROV_PASSWORD_SIZE) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t digest[WT_PROV_HASH_SIZE];
    esp_err_t result = hash_password(password, salt, digest);
    if (result != ESP_OK || !constant_equal(digest, expected, sizeof(expected))) {
        return ESP_ERR_INVALID_STATE;
    }
    provisioning->login_after_us = 0;
    return ESP_OK;
}

static bool constant_equal(const void *first, const void *second, size_t size)
{
    const uint8_t *lhs = first;
    const uint8_t *rhs = second;
    uint8_t mismatch = 0;
    for (size_t index = 0; index < size; index++) {
        mismatch |= lhs[index] ^ rhs[index];
    }
    return mismatch == 0;
}

static void encode_hex(char *text, const uint8_t *data, size_t size)
{
    const char alphabet[] = "0123456789abcdef";
    for (size_t index = 0; index < size; index++) {
        text[index * 2] = alphabet[data[index] >> 4];
        text[index * 2 + 1] = alphabet[data[index] & 15];
    }
    text[size * 2] = '\0';
}

static bool decode_mac(const char *text, uint8_t mac[6])
{
    if (strlen(text) != 17) {
        return false;
    }
    for (size_t index = 0; index < 6; index++) {
        const unsigned char first = text[index * 3];
        const unsigned char second = text[index * 3 + 1];
        if (!isxdigit(first) || !isxdigit(second) || (index < 5 && text[index * 3 + 2] != ':')) {
            return false;
        }
        const unsigned high = isdigit(first) ? first - '0' : tolower(first) - 'a' + 10;
        const unsigned low = isdigit(second) ? second - '0' : tolower(second) - 'a' + 10;
        mac[index] = high * 16 + low;
    }
    return true;
}

static void add_mac(cJSON *object, const char *key, const uint8_t mac[6])
{
    char address[18];
    snprintf(address, sizeof(address), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    cJSON_AddStringToObject(object, key, address);
}

static void add_ipv4(cJSON *object, const char *key, const esp_ip4_addr_t *ip)
{
    if (ip->addr) {
        char address[16];
        if (esp_ip4addr_ntoa(ip, address, sizeof(address))) {
            cJSON_AddStringToObject(object, key, address);
        }
    }
}

static void add_firmware(cJSON *firmware, const wt_wifi_provisioning_config_t *config)
{
    const esp_app_desc_t *description = esp_app_get_description();
    cJSON_AddStringToObject(firmware, "name", description->project_name);
    cJSON_AddStringToObject(firmware, "version", description->version);
    cJSON_AddStringToObject(firmware, "idf", description->idf_ver);
    if (description->date[0]) {
        char built[40];
        snprintf(built, sizeof(built), "%s %s", description->date, description->time);
        cJSON_AddStringToObject(firmware, "builtAt", built);
    }
    if (config->hosted_version) {
        cJSON_AddStringToObject(firmware, "hostedVersion", config->hosted_version);
    }
    if (config->read_radio_version) {
        char version[32] = {0};
        if (config->read_radio_version(version, sizeof(version)) == ESP_OK) {
            cJSON_AddStringToObject(firmware, "radioFirmware", version);
        }
    }
}

static void add_device(cJSON *device, const wt_wifi_provisioning_config_t *config)
{
    cJSON_AddStringToObject(device, "model", config->board_name ? config->board_name : CONFIG_IDF_TARGET);
    cJSON_AddStringToObject(device, "boardVersion", config->board_version ? config->board_version : "—");
    cJSON_AddStringToObject(device, "wifiOrigin", config->radio_name ? "ESP-Hosted" : "原生 Wi-Fi");
    cJSON_AddBoolToObject(device, "hosted", config->radio_name != NULL);
    if (config->radio_name) {
        cJSON_AddStringToObject(device, "radio", config->radio_name);
    }
    cJSON_AddNumberToObject(device, "resetPin", config->reset_gpio);

    esp_chip_info_t chip;
    esp_chip_info(&chip);
    char text[64];
    snprintf(text, sizeof(text), "%s · v%u.%u", chip_name(chip.model), chip.revision / 100, chip.revision % 100);
    cJSON_AddStringToObject(device, "chip", text);
    snprintf(text, sizeof(text), "%u 核 · %u MHz", chip.cores, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    cJSON_AddStringToObject(device, "cpu", text);

    uint32_t flash_size;
    if (esp_flash_get_size(NULL, &flash_size) == ESP_OK) {
        snprintf(text, sizeof(text), "%lu MiB", (unsigned long)(flash_size / (1024U * 1024U)));
        cJSON_AddStringToObject(device, "flash", text);
    }
    snprintf(text, sizeof(text), "%zu KiB", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024);
    cJSON_AddStringToObject(device, "heap", text);
#if CONFIG_SPIRAM
    if (esp_psram_is_initialized()) {
        snprintf(text, sizeof(text), "%zu MiB · 空闲 %zu KiB", esp_psram_get_size() / (1024 * 1024),
                 heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
        cJSON_AddStringToObject(device, "psram", text);
    }
#endif
    cJSON_AddNumberToObject(device, "uptime", esp_timer_get_time() / 1000000LL);
    cJSON_AddStringToObject(device, "resetReason", reset_reason());
}

static const char *auth_name(wifi_auth_mode_t mode)
{
    switch (mode) {
        case WIFI_AUTH_OPEN: return "开放";
        case WIFI_AUTH_WEP: return "WEP";
        case WIFI_AUTH_WPA_PSK: return "WPA";
        case WIFI_AUTH_WPA2_PSK: return "WPA2";
        case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
        case WIFI_AUTH_WPA3_PSK: return "WPA3";
        case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
        default: return "受保护";
    }
}

static const char *phy_name(wifi_phy_mode_t mode)
{
    switch (mode) {
        case WIFI_PHY_MODE_11B: return "802.11b";
        case WIFI_PHY_MODE_11G: return "802.11g";
        case WIFI_PHY_MODE_11A: return "802.11a";
        case WIFI_PHY_MODE_HT20:
        case WIFI_PHY_MODE_HT40: return "Wi-Fi 4 (802.11n)";
        case WIFI_PHY_MODE_VHT20: return "Wi-Fi 5 (802.11ac)";
        case WIFI_PHY_MODE_HE20: return "Wi-Fi 6 (802.11ax)";
        default: return "—";
    }
}

static const char *phase_name(wt_prov_state_t state)
{
    switch (state) {
        case WT_PROV_STATE_SETUP: return "setup";
        case WT_PROV_STATE_CONNECTING: return "connecting";
        case WT_PROV_STATE_ONLINE: return "online";
        case WT_PROV_STATE_RESTARTING: return "restarting";
        default: return "starting";
    }
}

static const char *reset_reason(void)
{
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "上电复位";
        case ESP_RST_SW: return "软件复位";
        case ESP_RST_PANIC: return "异常复位";
        case ESP_RST_BROWNOUT: return "欠压复位";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return "看门狗复位";
        case ESP_RST_DEEPSLEEP: return "深度睡眠唤醒";
        case ESP_RST_EXT: return "外部复位";
        default: return "未取得";
    }
}

static const char *chip_name(esp_chip_model_t model)
{
    switch (model) {
        case CHIP_ESP32S31: return "ESP32-S31";
        case CHIP_ESP32P4: return "ESP32-P4";
        default: return CONFIG_IDF_TARGET;
    }
}

static bool valid_name(const char *name)
{
    size_t size = name ? strlen(name) : 0;
    if (!size || size >= WT_PROV_SSID_SIZE || name[0] == '-' || name[size - 1] == '-') {
        return false;
    }
    for (size_t index = 0; index < size; index++) {
        unsigned char ch = name[index];
        if (ch != '-' && !((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))) {
            return false;
        }
    }
    return true;
}

static bool valid_wifi_password(const char *password, bool hotspot)
{
    if (!password) {
        return false;
    }

    size_t size = strlen(password);
    if (!size) {
        return !hotspot;
    }
    if (size < 8 || size >= WT_PROV_PASSWORD_SIZE || (hotspot && size == 64)) {
        return false;
    }
    for (size_t index = 0; index < size; index++) {
        unsigned char ch = password[index];
        if (ch < ' ' || ch > '~' || (size == 64 && !isxdigit(ch))) {
            return false;
        }
    }
    return true;
}

static bool read_uint8(const cJSON *body, const char *key, uint8_t *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(body, key);
    if (!cJSON_IsNumber(item) || item->valuedouble < 1 || item->valuedouble > UINT8_MAX
            || item->valuedouble != item->valueint) {
        return false;
    }
    *out = item->valueint;
    return true;
}

static const char *string_field(const cJSON *body, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body, key));
}
