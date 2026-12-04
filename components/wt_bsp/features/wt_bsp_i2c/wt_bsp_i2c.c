/**
 * @file wt_bsp_i2c.c
 * @author Wireless-Tag
 * @brief Lifecycle for an ESP-IDF I2C master bus shared by device drivers.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "wt_bsp_i2c_port.h"

#include <stddef.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "soc/soc_caps.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_i2c_init(wt_bsp_i2c_t i2c, const wt_bsp_i2c_config_t *config)
{
    /* The default clock and GPIO routing apply to the main I2C peripherals. */
    if (i2c == NULL || config == NULL || config->port < -1 || config->port >= (int)SOC_HP_I2C_NUM ||
        !GPIO_IS_VALID_OUTPUT_GPIO(config->sda_gpio) || !GPIO_IS_VALID_OUTPUT_GPIO(config->scl_gpio) ||
        config->sda_gpio == config->scl_gpio) {
        return ESP_ERR_INVALID_ARG;
    }
    if (i2c->bus != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    const i2c_master_bus_config_t bus_config = {
        .i2c_port = config->port,
        .sda_io_num = config->sda_gpio,
        .scl_io_num = config->scl_gpio,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .flags.enable_internal_pullup = config->enable_internal_pullup,
    };
    i2c_master_bus_handle_t bus = NULL;
    esp_err_t ret = i2c_new_master_bus(&bus_config, &bus);
    if (ret == ESP_OK) {
        *i2c = (wt_bsp_i2c_obj_t){ .bus = bus, .config = *config };
    }
    return ret;
}

esp_err_t wt_bsp_i2c_get_config(wt_bsp_i2c_t i2c, wt_bsp_i2c_config_t *out_config)
{
    if (i2c == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (i2c->bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = i2c->config;
    return ESP_OK;
}

i2c_master_bus_handle_t wt_bsp_i2c_get_handle(wt_bsp_i2c_t i2c)
{
    return i2c != NULL ? i2c->bus : NULL;
}

esp_err_t wt_bsp_i2c_deinit(wt_bsp_i2c_t i2c)
{
    if (i2c == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (i2c->bus == NULL) {
        return ESP_OK;
    }

    /* Keep the bus handle if ESP-IDF reports an attached device or another error. */
    esp_err_t ret = i2c_del_master_bus(i2c->bus);
    if (ret == ESP_OK) {
        *i2c = (wt_bsp_i2c_obj_t){0};
    }
    return ret;
}

/* ==================== [Static Functions] ================================== */
