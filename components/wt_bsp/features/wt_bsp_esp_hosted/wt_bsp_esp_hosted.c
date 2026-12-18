/**
 * @file wt_bsp_esp_hosted.c
 * @author Wireless-Tag
 * @brief Configure and manage an ESP-Hosted SDIO transport for the board.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "wt_bsp_esp_hosted_port.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "sdkconfig.h"

#if defined(CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN)
#error "WT BSP ESP-Hosted requires CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n."
#endif
#if !defined(CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO)
#error "WT BSP ESP-Hosted requires the ESP-Hosted SDIO host transport."
#endif

#include "driver/gpio.h"
#include "esp_hosted.h"
#include "esp_hosted_host_fw_ver.h"
#include "esp_hosted_transport_config.h"
#include "esp_log.h"

/* ==================== [Defines] =========================================== */

#define SDIO_MIN_CLOCK_KHZ 400
#define SDIO_MAX_CLOCK_KHZ 50000

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static bool sdio_config_is_valid(const wt_bsp_esp_hosted_config_t *config);
static esp_err_t hosted_status(int status);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wt_bsp_esp_hosted";
static wt_bsp_esp_hosted_t s_owner;

/* ==================== [Macros] ============================================ */

#define STRINGIFY_VALUE_IMPL(value) #value
#define STRINGIFY_VALUE(value) STRINGIFY_VALUE_IMPL(value)

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_esp_hosted_init(wt_bsp_esp_hosted_t hosted, const wt_bsp_esp_hosted_config_t *config)
{
    if (hosted == NULL || config == NULL || !sdio_config_is_valid(config)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (config->coprocessor != WT_BSP_ESP_HOSTED_COPROCESSOR_ESP32C61 ||
            strcmp(CONFIG_ESP_HOSTED_IDF_SLAVE_TARGET, "esp32c61") != 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (s_owner != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    /* The SDIO receive mode and block mode are compiled into the vendor transport.
     * Preserve those defaults and replace the wiring before ESP-Hosted locks it. */
    struct esp_hosted_sdio_config sdio = esp_hosted_get_default_sdio_config();
    sdio.slot = (uint8_t)config->slot;
    sdio.bus_width = (uint8_t)config->bus_width;
    sdio.clock_freq_khz = (uint32_t)config->clock_freq_khz;
    sdio.pin_clk.pin = config->clk_gpio;
    sdio.pin_cmd.pin = config->cmd_gpio;
    sdio.pin_d0.pin = config->data_gpio[0];
    sdio.pin_d1.pin = config->data_gpio[1];
    sdio.pin_d2.pin = config->data_gpio[2];
    sdio.pin_d3.pin = config->data_gpio[3];
    sdio.pin_reset.pin = config->reset_gpio;
    sdio.iomux_enable = false;

    esp_err_t err = hosted_status(esp_hosted_sdio_set_config(&sdio));
    if (err != ESP_OK) {
        return err;
    }
    err = hosted_status(esp_hosted_init());
    if (err != ESP_OK) {
        return err;
    }

    s_owner = hosted;
    err = hosted_status(esp_hosted_connect_to_slave());
    if (err != ESP_OK) {
        esp_err_t release_err = wt_bsp_esp_hosted_deinit(hosted);
        if (release_err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to release transport after a link error: %s", esp_err_to_name(release_err));
        }
        return err;
    }

    *hosted = (wt_bsp_esp_hosted_obj_t){ .config = *config, .initialized = true };
    return ESP_OK;
}

esp_err_t wt_bsp_esp_hosted_get_config(wt_bsp_esp_hosted_t hosted, wt_bsp_esp_hosted_config_t *out_config)
{
    if (hosted == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_owner != hosted || !hosted->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = hosted->config;
    return ESP_OK;
}

const char *wt_bsp_esp_hosted_get_coprocessor_name(wt_bsp_esp_hosted_t hosted)
{
    if (hosted == NULL || s_owner != hosted || !hosted->initialized) {
        return NULL;
    }
    return "ESP32-C61";
}

const char *wt_bsp_esp_hosted_get_host_version(void)
{
    return STRINGIFY_VALUE(ESP_HOSTED_VERSION_MAJOR_1) "."
           STRINGIFY_VALUE(ESP_HOSTED_VERSION_MINOR_1) "."
           STRINGIFY_VALUE(ESP_HOSTED_VERSION_PATCH_1);
}

esp_err_t wt_bsp_esp_hosted_get_coprocessor_version(wt_bsp_esp_hosted_t hosted, char *output, size_t capacity)
{
    if (hosted == NULL || output == NULL || capacity == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_owner != hosted || !hosted->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_hosted_coprocessor_fwver_t version;
    esp_err_t err = hosted_status(esp_hosted_get_coprocessor_fwversion(&version));
    if (err != ESP_OK) {
        return err;
    }
    int length = snprintf(output, capacity, "%u.%u.%u", (unsigned int)version.major1,
                          (unsigned int)version.minor1, (unsigned int)version.patch1);
    return length < 0 || (size_t)length >= capacity ? ESP_ERR_INVALID_SIZE : ESP_OK;
}

esp_err_t wt_bsp_esp_hosted_deinit(wt_bsp_esp_hosted_t hosted)
{
    if (hosted == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_owner != hosted) {
        return ESP_OK;
    }

    /* Wi-Fi Remote must be stopped before the shared RPC transport is released. */
    esp_err_t err = hosted_status(esp_hosted_deinit());
    if (err == ESP_OK) {
        s_owner = NULL;
        *hosted = (wt_bsp_esp_hosted_obj_t){0};
    }
    return err;
}

/* ==================== [Static Functions] ================================== */

static bool sdio_config_is_valid(const wt_bsp_esp_hosted_config_t *config)
{
    if (config->slot < 0 || config->slot > 1 || (config->bus_width != 1 && config->bus_width != 4) ||
            config->clock_freq_khz < SDIO_MIN_CLOCK_KHZ || config->clock_freq_khz > SDIO_MAX_CLOCK_KHZ) {
        return false;
    }

    const int pins[] = { config->clk_gpio, config->cmd_gpio, config->reset_gpio,
                         config->data_gpio[0], config->data_gpio[1], config->data_gpio[2], config->data_gpio[3] };
    /* D1 carries the coprocessor interrupt even when data moves only on D0. */
    const size_t pin_count = config->bus_width == 4 ? 7 : 5;
    uint64_t seen = 0;
    for (size_t i = 0; i < pin_count; ++i) {
        if (!GPIO_IS_VALID_OUTPUT_GPIO(pins[i])) {
            return false;
        }
        const uint64_t pin_mask = UINT64_C(1) << pins[i];
        if ((seen & pin_mask) != 0) {
            return false;
        }
        seen |= pin_mask;
    }

    return config->bus_width == 4 || (config->data_gpio[2] == -1 && config->data_gpio[3] == -1);
}

static esp_err_t hosted_status(int status)
{
    /* The compatibility API returns both ESP-IDF status codes and negative errno values. */
    switch (status) {
    case -EINVAL:
        return ESP_ERR_INVALID_ARG;
    case -ENOMEM:
        return ESP_ERR_NO_MEM;
    case -ETIMEDOUT:
        return ESP_ERR_TIMEOUT;
    default:
        return status >= 0 ? status : ESP_FAIL;
    }
}
