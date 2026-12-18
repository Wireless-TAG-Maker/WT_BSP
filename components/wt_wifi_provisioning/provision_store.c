/**
 * @file provision_store.c
 * @brief 使用同一份 JSON 格式将配网配置保存到 NVS 或文件系统。
 */

/* ==================== [Includes] ========================================== */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "cJSON.h"
#include "nvs.h"
#include "provision_internal.h"

/* ==================== [Defines] =========================================== */

#define STORAGE_KEY "settings"
#define SETUP_REQUEST_KEY "force_setup"
#define DEFAULT_NAMESPACE "wt_wifi_prov"
#define SCHEMA_VERSION 1
#define PATH_CAPACITY 256
#define MAX_JSON_DEPTH 6

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static const char *storage_namespace(wt_wifi_provisioning_t provisioning);
static esp_err_t write_nvs(nvs_handle_t handle, const char *json);
static esp_err_t load_filesystem(wt_wifi_provisioning_t provisioning, wt_prov_settings_t *settings);
static esp_err_t save_filesystem(const char *path, const char *json);
static esp_err_t sibling_path(const char *path, const char *suffix, char *output, size_t capacity);
static esp_err_t read_file(const char *path, char *output, size_t capacity);
static esp_err_t write_file(const char *path, const char *data, size_t size);
static esp_err_t remove_file(const char *path);
static esp_err_t file_error(int error);
static cJSON *parse_json(const char *json);
static esp_err_t check_version(const cJSON *root);
static esp_err_t decode(const cJSON *root, bool use_fs, wt_prov_settings_t *settings);
static esp_err_t encode(const wt_prov_settings_t *settings, char *output, size_t capacity);
static bool is_settings_valid(const wt_prov_settings_t *settings);
static bool read_string(const cJSON *root, const char *key, char *output, size_t capacity);
static bool read_byte(const cJSON *root, const char *key, uint8_t *output);
static bool read_bool(const cJSON *root, const char *key, bool *output);
static void encode_hex(const uint8_t *value, size_t count, char *output);
static bool read_hex(const cJSON *root, const char *key, uint8_t *output, size_t count);
static int hex_value(char digit);

/* ==================== [Static Variables] ================================== */

/* FS 只在完整配置写入后成为活动后端。NVS 的同一个键保存完整配置或此选择标记。 */
static const char s_fs_selector[] = "{\"schema_version\":1,\"storage\":\"fs\"}";

/* ==================== [Macros] =========================================== */

/* ==================== [Global Functions] ================================= */

esp_err_t wt_prov_store_load(wt_wifi_provisioning_t provisioning, wt_prov_settings_t *settings)
{
    if (provisioning == NULL || settings == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(storage_namespace(provisioning), NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_ERR_NOT_FOUND;
    }
    if (err != ESP_OK) {
        return err;
    }

    size_t size = sizeof(provisioning->storage_json);
    err = nvs_get_str(handle, STORAGE_KEY, provisioning->storage_json, &size);
    nvs_close(handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_ERR_NOT_FOUND;
    }
    if (err != ESP_OK) {
        return err;
    }

    cJSON *root = parse_json(provisioning->storage_json);
    err = check_version(root);
    const char *mode = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "storage"));
    bool use_fs = false;
    if (err == ESP_OK) {
        if (mode != NULL && strcmp(mode, "fs") == 0 && cJSON_GetArraySize(root) == 2) {
            use_fs = true;
        } else {
            err = decode(root, false, settings);
        }
    }
    cJSON_Delete(root);

    if (use_fs) {
        err = load_filesystem(provisioning, settings);
        if (err != ESP_OK) {
            /* 保留选中的后端，使网页可提示介质缺失并允许显式切回 NVS。 */
            settings->use_fs = true;
        }
        return err == ESP_ERR_NOT_FOUND ? ESP_ERR_INVALID_STATE : err;
    }
    return err;
}

esp_err_t wt_prov_store_save(wt_wifi_provisioning_t provisioning, const wt_prov_settings_t *settings)
{
    if (provisioning == NULL || settings == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = encode(settings, provisioning->storage_json, sizeof(provisioning->storage_json));
    if (err != ESP_OK) {
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(storage_namespace(provisioning), NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    if (settings->use_fs) {
        char selector[sizeof(s_fs_selector)];
        size_t size = sizeof(selector);
        bool selected = nvs_get_str(handle, STORAGE_KEY, selector, &size) == ESP_OK &&
                        strcmp(selector, s_fs_selector) == 0;
        err = save_filesystem(provisioning->config.fs_path, provisioning->storage_json);
        if (err == ESP_OK && !selected) {
            err = write_nvs(handle, s_fs_selector);
        }
    } else {
        err = write_nvs(handle, provisioning->storage_json);
    }
    nvs_close(handle);
    return err;
}

esp_err_t wt_prov_store_request_setup(wt_wifi_provisioning_t provisioning)
{
    if (provisioning == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(storage_namespace(provisioning), NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }

    /* 独立标记适用于 NVS 和文件系统两种配置后端。 */
    err = nvs_set_u8(handle, SETUP_REQUEST_KEY, 1);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

esp_err_t wt_prov_store_consume_setup(wt_wifi_provisioning_t provisioning, bool *requested)
{
    if (provisioning == NULL || requested == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *requested = false;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(storage_namespace(provisioning), NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
    }

    uint8_t request;
    err = nvs_get_u8(handle, SETUP_REQUEST_KEY, &request);
    if (err == ESP_OK) {
        /* 清除失败时本次启动仍响应已读取的配网请求。 */
        *requested = request != 0;
        err = nvs_erase_key(handle, SETUP_REQUEST_KEY);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    nvs_close(handle);
    return err;
}

esp_err_t wt_prov_store_probe_fs(wt_wifi_provisioning_t provisioning)
{
    if (provisioning == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    char probe[PATH_CAPACITY];
    esp_err_t err = sibling_path(provisioning->config.fs_path, ".probe", probe, sizeof(probe));
    if (err == ESP_OK) {
        err = remove_file(probe);
    }
    if (err == ESP_OK) {
        err = write_file(probe, "\n", 1);
        esp_err_t cleanup = remove_file(probe);
        if (err == ESP_OK) {
            err = cleanup;
        }
    }
    return err;
}

/* ==================== [Static Functions] ================================= */

static const char *storage_namespace(wt_wifi_provisioning_t provisioning)
{
    return provisioning->config.nvs_namespace != NULL ? provisioning->config.nvs_namespace : DEFAULT_NAMESPACE;
}

static esp_err_t write_nvs(nvs_handle_t handle, const char *json)
{
    esp_err_t err = nvs_set_str(handle, STORAGE_KEY, json);
    return err == ESP_OK ? nvs_commit(handle) : err;
}

static esp_err_t load_filesystem(wt_wifi_provisioning_t provisioning, wt_prov_settings_t *settings)
{
    const char *path = provisioning->config.fs_path;
    char backup[PATH_CAPACITY];
    esp_err_t err = sibling_path(path, ".bak", backup, sizeof(backup));
    if (err != ESP_OK) {
        return err;
    }

    char *json = provisioning->storage_json;
    size_t capacity = sizeof(provisioning->storage_json);
    err = read_file(path, json, capacity);
    if (err == ESP_ERR_NOT_FOUND) {
        /* FAT 不支持覆盖式 rename。恢复写入过程中掉电前的已提交配置。 */
        err = read_file(backup, json, capacity);
    }
    if (err != ESP_OK) {
        return err;
    }

    cJSON *root = parse_json(json);
    err = check_version(root);
    if (err == ESP_OK) {
        err = decode(root, true, settings);
    }
    cJSON_Delete(root);
    return err;
}

static esp_err_t save_filesystem(const char *path, const char *json)
{
    char temporary[PATH_CAPACITY];
    char backup[PATH_CAPACITY];
    esp_err_t err = sibling_path(path, ".tmp", temporary, sizeof(temporary));
    if (err == ESP_OK) {
        err = sibling_path(path, ".bak", backup, sizeof(backup));
    }
    if (err == ESP_OK) {
        err = remove_file(temporary);
    }
    if (err != ESP_OK) {
        return err;
    }

    err = write_file(temporary, json, strlen(json));
    if (err == ESP_OK && rename(temporary, path) != 0) {
        if (errno == EEXIST) {
            err = remove_file(backup);
            if (err == ESP_OK && rename(path, backup) != 0) {
                err = file_error(errno);
            }
            if (err == ESP_OK && rename(temporary, path) != 0) {
                err = file_error(errno);
                /* 恢复失败时保留备份，启动时可从备份继续读取。 */
                (void)rename(backup, path);
            }
        } else {
            err = file_error(errno);
        }
    }

    if (err == ESP_OK) {
        (void)remove_file(backup);
    } else {
        (void)remove_file(temporary);
    }
    return err;
}

static esp_err_t sibling_path(const char *path, const char *suffix, char *output, size_t capacity)
{
    if (path == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    size_t length = strnlen(path, capacity);
    if (length < 2 || path[0] != '/' || path[length - 1] == '/') {
        return ESP_ERR_INVALID_ARG;
    }
    if (length >= capacity || strlen(suffix) >= capacity - length) {
        return ESP_ERR_INVALID_SIZE;
    }

    snprintf(output, capacity, "%s%s", path, suffix);
    return ESP_OK;
}

static esp_err_t read_file(const char *path, char *output, size_t capacity)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return file_error(errno);
    }

    size_t length = 0;
    esp_err_t err = ESP_OK;
    while (length < capacity) {
        ssize_t bytes = read(fd, output + length, capacity - length);
        if (bytes > 0) {
            length += (size_t)bytes;
        } else if (bytes == 0) {
            break;
        } else if (errno != EINTR) {
            err = file_error(errno);
            break;
        }
    }
    if (close(fd) != 0 && err == ESP_OK) {
        err = file_error(errno);
    }
    if (err == ESP_OK) {
        if (length == capacity) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (memchr(output, '\0', length) != NULL) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        output[length] = '\0';
    }
    return err;
}

static esp_err_t write_file(const char *path, const char *data, size_t size)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) {
        return file_error(errno);
    }

    size_t length = 0;
    esp_err_t err = ESP_OK;
    while (length < size) {
        ssize_t bytes = write(fd, data + length, size - length);
        if (bytes > 0) {
            length += (size_t)bytes;
        } else if (bytes == 0 || errno != EINTR) {
            err = bytes == 0 ? ESP_FAIL : file_error(errno);
            break;
        }
    }
    if (err == ESP_OK && fsync(fd) != 0) {
        err = file_error(errno);
    }
    if (close(fd) != 0 && err == ESP_OK) {
        err = file_error(errno);
    }
    return err;
}

static esp_err_t remove_file(const char *path)
{
    return unlink(path) == 0 || errno == ENOENT ? ESP_OK : file_error(errno);
}

static esp_err_t file_error(int error)
{
    switch (error) {
    case ENOENT:
    case ENODEV:
        return ESP_ERR_NOT_FOUND;
    case ENOSYS:
    case ENOTSUP:
        return ESP_ERR_NOT_SUPPORTED;
    case EACCES:
    case EPERM:
    case EROFS:
        return ESP_ERR_INVALID_STATE;
    case ENAMETOOLONG:
        return ESP_ERR_INVALID_SIZE;
    case ENOMEM:
        return ESP_ERR_NO_MEM;
    default:
        return ESP_FAIL;
    }
}

static cJSON *parse_json(const char *json)
{
    /* 限制可由外部介质提供的数据深度，并拒绝 C 字符串无法表达的嵌入空字符。 */
    bool in_string = false;
    size_t depth = 0;
    for (const char *cursor = json; *cursor != '\0'; ++cursor) {
        if (in_string && *cursor == '\\') {
            if (cursor[1] == '\0' || strncmp(cursor + 1, "u0000", 5) == 0) {
                return NULL;
            }
            ++cursor;
        } else if (*cursor == '"') {
            in_string = !in_string;
        } else if (!in_string && (*cursor == '[' || *cursor == '{')) {
            if (++depth > MAX_JSON_DEPTH) {
                return NULL;
            }
        } else if (!in_string && (*cursor == ']' || *cursor == '}')) {
            if (depth == 0) {
                return NULL;
            }
            --depth;
        }
    }
    return cJSON_ParseWithOpts(json, NULL, true);
}

static esp_err_t check_version(const cJSON *root)
{
    if (!cJSON_IsObject(root)) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "schema_version");
    if (!cJSON_IsNumber(version) || version->valuedouble != SCHEMA_VERSION) {
        return ESP_ERR_INVALID_VERSION;
    }
    return ESP_OK;
}

static esp_err_t decode(const cJSON *root, bool use_fs, wt_prov_settings_t *settings)
{
    wt_prov_settings_t value = { .use_fs = use_fs };
    const char *mode = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "storage"));
    if (mode == NULL || strcmp(mode, use_fs ? "fs" : "nvs") != 0 ||
            !read_string(root, "device_name", value.device_name, sizeof(value.device_name)) ||
            !read_string(root, "ap_ssid", value.ap_ssid, sizeof(value.ap_ssid)) ||
            !read_string(root, "ap_password", value.ap_password, sizeof(value.ap_password)) ||
            !read_byte(root, "attempts", &value.attempts) ||
            !read_byte(root, "timeout_seconds", &value.timeout_seconds) ||
            !read_byte(root, "reset_hold_seconds", &value.reset_hold_seconds) ||
            !read_bool(root, "admin_set", &value.admin_set) ||
            !read_bool(root, "admin_enabled", &value.admin_enabled) ||
            !read_hex(root, "admin_salt", value.admin_salt, sizeof(value.admin_salt)) ||
            !read_hex(root, "admin_hash", value.admin_hash, sizeof(value.admin_hash))) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    const cJSON *networks = cJSON_GetObjectItemCaseSensitive(root, "networks");
    if (!cJSON_IsArray(networks) || cJSON_GetArraySize(networks) > WT_PROV_NETWORK_LIMIT) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    const cJSON *item;
    cJSON_ArrayForEach(item, networks) {
        wt_prov_network_t *network = &value.networks[value.network_count];
        if (!cJSON_IsObject(item) || !read_string(item, "ssid", network->ssid, sizeof(network->ssid)) ||
                !read_string(item, "password", network->password, sizeof(network->password))) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        ++value.network_count;
    }

    if (!is_settings_valid(&value)) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    *settings = value;
    return ESP_OK;
}

static esp_err_t encode(const wt_prov_settings_t *settings, char *output, size_t capacity)
{
    if (!is_settings_valid(settings)) {
        return ESP_ERR_INVALID_ARG;
    }

    char salt[WT_PROV_SALT_SIZE * 2 + 1];
    char hash[WT_PROV_HASH_SIZE * 2 + 1];
    encode_hex(settings->admin_salt, WT_PROV_SALT_SIZE, salt);
    encode_hex(settings->admin_hash, WT_PROV_HASH_SIZE, hash);

    esp_err_t err = ESP_ERR_NO_MEM;
    cJSON *root = cJSON_CreateObject();
    if (root != NULL &&
            cJSON_AddNumberToObject(root, "schema_version", SCHEMA_VERSION) != NULL &&
            cJSON_AddStringToObject(root, "storage", settings->use_fs ? "fs" : "nvs") != NULL &&
            cJSON_AddStringToObject(root, "device_name", settings->device_name) != NULL &&
            cJSON_AddStringToObject(root, "ap_ssid", settings->ap_ssid) != NULL &&
            cJSON_AddStringToObject(root, "ap_password", settings->ap_password) != NULL &&
            cJSON_AddNumberToObject(root, "attempts", settings->attempts) != NULL &&
            cJSON_AddNumberToObject(root, "timeout_seconds", settings->timeout_seconds) != NULL &&
            cJSON_AddNumberToObject(root, "reset_hold_seconds", settings->reset_hold_seconds) != NULL &&
            cJSON_AddBoolToObject(root, "admin_set", settings->admin_set) != NULL &&
            cJSON_AddBoolToObject(root, "admin_enabled", settings->admin_enabled) != NULL &&
            cJSON_AddStringToObject(root, "admin_salt", salt) != NULL &&
            cJSON_AddStringToObject(root, "admin_hash", hash) != NULL) {
        cJSON *networks = cJSON_AddArrayToObject(root, "networks");
        if (networks != NULL) {
            err = ESP_OK;
            for (size_t i = 0; i < settings->network_count; ++i) {
                cJSON *entry = cJSON_CreateObject();
                if (entry == NULL || !cJSON_AddItemToArray(networks, entry)) {
                    cJSON_Delete(entry);
                    err = ESP_ERR_NO_MEM;
                    break;
                }
                if (cJSON_AddStringToObject(entry, "ssid", settings->networks[i].ssid) == NULL ||
                        cJSON_AddStringToObject(entry, "password", settings->networks[i].password) == NULL) {
                    err = ESP_ERR_NO_MEM;
                    break;
                }
            }
        }
    }
    if (err == ESP_OK && !cJSON_PrintPreallocated(root, output, (int)capacity, false)) {
        err = ESP_ERR_INVALID_SIZE;
    }
    cJSON_Delete(root);
    return err;
}

static bool is_settings_valid(const wt_prov_settings_t *settings)
{
    size_t name_len = strnlen(settings->device_name, sizeof(settings->device_name));
    size_t ap_len = strnlen(settings->ap_ssid, sizeof(settings->ap_ssid));
    size_t password_len = strnlen(settings->ap_password, sizeof(settings->ap_password));
    if (name_len == 0 || name_len == sizeof(settings->device_name) ||
            ap_len == 0 || ap_len == sizeof(settings->ap_ssid) ||
            password_len < 8 || password_len > 63 ||
            settings->attempts == 0 || settings->timeout_seconds == 0 || settings->reset_hold_seconds == 0 ||
            (settings->admin_enabled && !settings->admin_set) ||
            settings->network_count > WT_PROV_NETWORK_LIMIT) {
        return false;
    }

    for (size_t i = 0; i < password_len; ++i) {
        unsigned char digit = (unsigned char)settings->ap_password[i];
        if (digit < ' ' || digit > '~') {
            return false;
        }
    }

    for (size_t i = 0; i < settings->network_count; ++i) {
        const wt_prov_network_t *entry = &settings->networks[i];
        size_t ssid_len = strnlen(entry->ssid, sizeof(entry->ssid));
        if (ssid_len == 0 || ssid_len == sizeof(entry->ssid) ||
                strnlen(entry->password, sizeof(entry->password)) == sizeof(entry->password)) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            if (strcmp(entry->ssid, settings->networks[j].ssid) == 0) {
                return false;
            }
        }
    }
    return true;
}

static bool read_string(const cJSON *root, const char *key, char *output, size_t capacity)
{
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, key));
    if (value == NULL) {
        return false;
    }
    size_t size = strlen(value);
    if (size >= capacity) {
        return false;
    }
    memcpy(output, value, size + 1);
    return true;
}

static bool read_byte(const cJSON *root, const char *key, uint8_t *output)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsNumber(value) || value->valueint < 1 || value->valueint > UINT8_MAX ||
            value->valueint != value->valuedouble) {
        return false;
    }
    *output = (uint8_t)value->valueint;
    return true;
}

static bool read_bool(const cJSON *root, const char *key, bool *output)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsBool(value)) {
        return false;
    }
    *output = cJSON_IsTrue(value);
    return true;
}

static void encode_hex(const uint8_t *value, size_t count, char *output)
{
    const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < count; ++i) {
        output[2 * i] = digits[value[i] >> 4];
        output[2 * i + 1] = digits[value[i] & 0xf];
    }
    output[count * 2] = '\0';
}

static bool read_hex(const cJSON *root, const char *key, uint8_t *output, size_t count)
{
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, key));
    if (value == NULL || strlen(value) != count * 2) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        int high = hex_value(value[i * 2]);
        int low = hex_value(value[i * 2 + 1]);
        if (high < 0 || low < 0) {
            return false;
        }
        output[i] = (uint8_t)((high << 4) | low);
    }
    return true;
}

static int hex_value(char digit)
{
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }
    if (digit >= 'a' && digit <= 'f') {
        return digit - 'a' + 10;
    }
    if (digit >= 'A' && digit <= 'F') {
        return digit - 'A' + 10;
    }
    return -1;
}
