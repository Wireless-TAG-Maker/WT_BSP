/**
 * @file wt_bsp_dsi.c
 * @author Wireless-Tag
 * @brief ESP-IDF MIPI DSI adapter for the 480 x 640 ST7102 module.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "wt_bsp_dsi_port.h"

#include <stddef.h>
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_st7102.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/soc_caps.h"

/* ==================== [Defines] =========================================== */

#define WT_BSP_DSI_PHY_SUPPLY_MV 2500
#define WT_BSP_DSI_RESET_ASSERT_MS 10
#define WT_BSP_DSI_RESET_RECOVERY_MS 120
#define WT_BSP_DSI_BACKLIGHT_DUTY_RES LEDC_TIMER_10_BIT
#define ST7102_CMD_WRCTRLD 0x53
#define ST7102_BRIGHTNESS_CONTROL (1U << 5)
#define ST7102_BACKLIGHT_ON (1U << 2)
#define WT_BSP_DSI_DATA_LANES 2
#define WT_BSP_DSI_LANE_BIT_RATE_MBPS 1000
#define WT_BSP_DSI_MAX_VFP_LINES 1023U  /* 10-bit DSI host VID_VFP_LINES register. */
#define WT_BSP_DSI_MAX_PIXEL_CLOCK_DIVIDER 256
#define WT_BSP_DSI_MAX_FRAME_BUFFERS 3

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static bool config_is_valid(const wt_bsp_dsi_config_t *config);
static esp_err_t init_display(wt_bsp_dsi_t dsi, const wt_bsp_dsi_open_options_t *options);
static esp_err_t reset_display(wt_bsp_dsi_t dsi);
static esp_err_t create_st7102_panel(wt_bsp_dsi_t dsi, const wt_bsp_dsi_open_options_t *options);
static esp_err_t init_backlight(wt_bsp_dsi_t dsi);
static esp_err_t set_st7102_brightness(wt_bsp_dsi_t dsi, unsigned int percent);
static esp_err_t deinit_backlight(wt_bsp_dsi_t dsi);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wt_bsp_dsi";

static const wt_bsp_dsi_open_options_t s_st7102_defaults = WT_BSP_DSI_ST7102_60HZ_OPTIONS(1);

static const wt_bsp_dsi_info_t s_st7102_info = {
    .width = 480,
    .height = 640,
    .pixel_format = LCD_COLOR_FMT_RGB888,
    .bytes_per_pixel = 3,
};

/*
 * Initialization sequence for the 480 x 640 ST7102 module from WT_BSP.
 * The panel driver writes MADCTL and COLMOD from the RGB888 panel configuration.
 */
static const st7102_lcd_init_cmd_t s_st7102_init[] = {
    {0x28, NULL, 0, 0},
    {0x10, NULL, 0, 0},
    {0x99, (const uint8_t[]){0x71, 0x02, 0xa2}, 3, 0},
    {0x99, (const uint8_t[]){0x71, 0x02, 0xa3}, 3, 0},
    {0x99, (const uint8_t[]){0x71, 0x02, 0xa4}, 3, 0},
    {0xA4, (const uint8_t[]){0x31}, 1, 0},
    {0xB0, (const uint8_t[]){0x22, 0x43, 0x1E, 0x43, 0x2F, 0x57, 0x57}, 7, 0},
    {0xB7, (const uint8_t[]){0x7D, 0x7D}, 2, 0},
    {0xBF, (const uint8_t[]){0x7A, 0x7A}, 2, 0},
    {0xC8, (const uint8_t[]){
        0x00, 0x00, 0x13, 0x23, 0x3E, 0x00, 0x6A, 0x03, 0xB0, 0x06, 0x11, 0x0F,
        0x07, 0x85, 0x03, 0x21, 0xD5, 0x01, 0x18, 0x00, 0x22, 0x56, 0x0F, 0x98,
        0x0A, 0x32, 0xF8, 0x0D, 0x48, 0x0F, 0xF3, 0x80, 0x0F, 0xAC, 0xC1, 0x03,
        0xC4,
    }, 37, 0},
    {0xC9, (const uint8_t[]){
        0x00, 0x00, 0x13, 0x23, 0x3E, 0x00, 0x6A, 0x03, 0xB0, 0x06, 0x11, 0x0F,
        0x07, 0x85, 0x03, 0x21, 0xD5, 0x01, 0x18, 0x00, 0x22, 0x56, 0x0F, 0x98,
        0x0A, 0x32, 0xF8, 0x0D, 0x48, 0x0F, 0xF3, 0x80, 0x0F, 0xAC, 0xC1, 0x03,
        0xC4,
    }, 37, 0},
    {0xD7, (const uint8_t[]){0x10, 0x0C, 0x02, 0x19, 0x40, 0x40}, 6, 0},
    {0xA3, (const uint8_t[]){
        0x40, 0x03, 0x80, 0xCF, 0x44, 0x00, 0x00, 0x00, 0x02, 0x05, 0x6F, 0x6F,
        0x00, 0x1A, 0x00, 0x45, 0x05, 0x00, 0x00, 0x00, 0x00, 0x46, 0x00, 0x00,
        0x02, 0x20, 0x52, 0x00, 0x05, 0x00, 0x00, 0xFF,
    }, 32, 0},
    {0xA6, (const uint8_t[]){
        0x02, 0x00, 0x24, 0x55, 0x35, 0x00, 0x38, 0x00, 0x97, 0x97, 0x00, 0x24,
        0x55, 0x36, 0x00, 0x37, 0x00, 0x97, 0x97, 0x02, 0xAC, 0x51, 0x3A, 0x00,
        0x00, 0x00, 0x97, 0x97, 0x00, 0xAC, 0x21, 0x00, 0x0B, 0x00, 0x00, 0x97,
        0x97, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00,
    }, 44, 0},
    {0xA7, (const uint8_t[]){
        0x19, 0x19, 0x00, 0x64, 0x40, 0x07, 0x16, 0x40, 0x00, 0x04, 0x03, 0x97,
        0x97, 0x00, 0x64, 0x40, 0x25, 0x34, 0x00, 0x00, 0x02, 0x01, 0x97, 0x97,
        0x00, 0x64, 0x40, 0x4B, 0x5A, 0x00, 0x00, 0x02, 0x01, 0x97, 0x97, 0x00,
        0x24, 0x40, 0x69, 0x78, 0x00, 0x00, 0x00, 0x00, 0x97, 0x97, 0x00, 0x44,
    }, 48, 0},
    {0xAC, (const uint8_t[]){
        0x11, 0x08, 0x13, 0x0A, 0x18, 0x1A, 0x1B, 0x00, 0x06, 0x03, 0x19, 0x1B,
        0x1B, 0x1B, 0x18, 0x1B, 0x10, 0x09, 0x12, 0x0B, 0x18, 0x1A, 0x1B, 0x02,
        0x06, 0x01, 0x19, 0x1B, 0x1B, 0x1B, 0x18, 0x1B, 0xFF, 0x67, 0xFF, 0x67,
        0x00,
    }, 37, 0},
    {0xAD, (const uint8_t[]){0xCC, 0x40, 0x46, 0x11, 0x04, 0x6F, 0x6F}, 7, 0},
    {0xE8, (const uint8_t[]){
        0x30, 0x07, 0x00, 0xB3, 0xB3, 0x9C, 0x00, 0xE2, 0x04, 0x00, 0x00, 0x00,
        0x00, 0xEF,
    }, 14, 0},
    {0x75, (const uint8_t[]){0x03, 0x04}, 2, 0},
    {0xE7, (const uint8_t[]){
        0x8B, 0x3C, 0x00, 0x0C, 0xF0, 0x5D, 0x00, 0x5D, 0x00, 0x5D, 0x00, 0x5D,
        0x00, 0xFF, 0x00, 0x08, 0x7B, 0x00, 0x00, 0xC8, 0x6A, 0x5A, 0x08, 0x1A,
        0x3C, 0x00, 0x71, 0x01, 0x8C, 0x01, 0x7F, 0xF0, 0x22,
    }, 33, 0},
    {0xE9, (const uint8_t[]){0x3C, 0x7F, 0x08, 0x0D, 0x1A, 0x7A, 0x22, 0x1A, 0x33}, 9, 0},
    {0x99, (const uint8_t[]){0x71, 0x02, 0x00}, 3, 0},
    {0x11, NULL, 0, 120},
    {0x29, NULL, 0, 20},
    {0x35, (const uint8_t[]){0x00}, 1, 0},
};

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_dsi_init(wt_bsp_dsi_t dsi, const wt_bsp_dsi_config_t *config)
{
    if (dsi == NULL || config == NULL || !config_is_valid(config)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (dsi->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    dsi->config = *config;
    dsi->initialized = true;
    return ESP_OK;
}

esp_err_t wt_bsp_dsi_get_config(wt_bsp_dsi_t dsi, wt_bsp_dsi_config_t *out_config)
{
    if (dsi == NULL || out_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dsi->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = dsi->config;
    return ESP_OK;
}

esp_err_t wt_bsp_dsi_open(wt_bsp_dsi_t dsi)
{
    return wt_bsp_dsi_open_with_options(dsi, NULL);
}

esp_err_t wt_bsp_dsi_open_with_options(wt_bsp_dsi_t dsi, const wt_bsp_dsi_open_options_t *options)
{
    if (dsi == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dsi->initialized || dsi->opened || dsi->phy_ldo != NULL || dsi->bus != NULL ||
            dsi->io != NULL || dsi->panel != NULL || dsi->reset_configured ||
            dsi->backlight_timer_configured || dsi->backlight_channel_configured) {
        return ESP_ERR_INVALID_STATE;
    }

    wt_bsp_dsi_open_options_t settings = options != NULL ? *options : (wt_bsp_dsi_open_options_t){0};
    if (settings.num_frame_buffers == 0) {
        settings.num_frame_buffers = s_st7102_defaults.num_frame_buffers;
    }
    if (settings.pixel_clock_mhz == 0.0f) {
        settings.pixel_clock_mhz = s_st7102_defaults.pixel_clock_mhz;
    }
    if (settings.pixel_clock_source == 0) {
        settings.pixel_clock_source = s_st7102_defaults.pixel_clock_source;
    }
    if (settings.vsync_front_porch == 0) {
        settings.vsync_front_porch = s_st7102_defaults.vsync_front_porch;
    }

    float source_clock_mhz;
    switch (settings.pixel_clock_source) {
    case MIPI_DSI_DPI_CLK_SRC_PLL_F160M:
        source_clock_mhz = 160.0f;
        break;
    case MIPI_DSI_DPI_CLK_SRC_PLL_F240M:
        source_clock_mhz = 240.0f;
        break;
    default:
        return ESP_ERR_INVALID_ARG;
    }

    // The DPI divider is 8 bits wide. The upper frequency bound is the
    // nominal link bandwidth before protocol overhead.
    const float min_clock_mhz = source_clock_mhz / WT_BSP_DSI_MAX_PIXEL_CLOCK_DIVIDER;
    const float max_clock_mhz = (float)WT_BSP_DSI_DATA_LANES * WT_BSP_DSI_LANE_BIT_RATE_MBPS /
                                (s_st7102_info.bytes_per_pixel * 8U);
    if (settings.num_frame_buffers > WT_BSP_DSI_MAX_FRAME_BUFFERS ||
            settings.vsync_front_porch > WT_BSP_DSI_MAX_VFP_LINES ||
            !(settings.pixel_clock_mhz >= min_clock_mhz && settings.pixel_clock_mhz <= max_clock_mhz)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = init_display(dsi, &settings);
    if (ret == ESP_OK) {
        ret = init_backlight(dsi);
    }
    if (ret != ESP_OK) {
        esp_err_t cleanup_ret = wt_bsp_dsi_close(dsi);
        if (cleanup_ret != ESP_OK) {
            ESP_LOGE(TAG, "Display startup cleanup failed: %s", esp_err_to_name(cleanup_ret));
        }
        return ret;
    }

    dsi->opened = true;
    return ESP_OK;
}

esp_err_t wt_bsp_dsi_get_info(wt_bsp_dsi_t dsi, wt_bsp_dsi_info_t *info)
{
    if (dsi == NULL || info == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dsi->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    *info = s_st7102_info;
    return ESP_OK;
}

esp_lcd_panel_handle_t wt_bsp_dsi_get_panel(wt_bsp_dsi_t dsi)
{
    return dsi != NULL && dsi->opened ? dsi->panel : NULL;
}

esp_err_t wt_bsp_dsi_draw_bitmap(wt_bsp_dsi_t dsi,
                                int x_start, int y_start, int x_end, int y_end,
                                const void *pixels, size_t size_bytes)
{
    if (dsi == NULL || pixels == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dsi->opened) {
        return ESP_ERR_INVALID_STATE;
    }
    if (x_start < 0 || y_start < 0 || x_end <= x_start || y_end <= y_start ||
            x_end > s_st7102_info.width || y_end > s_st7102_info.height) {
        return ESP_ERR_INVALID_ARG;
    }

    // Validate the packed rectangle before the SDK can clip the coordinates.
    const size_t width = (size_t)(x_end - x_start);
    const size_t height = (size_t)(y_end - y_start);
    if (size_bytes < width * height * s_st7102_info.bytes_per_pixel) {
        return ESP_ERR_INVALID_ARG;
    }
    return esp_lcd_panel_draw_bitmap(dsi->panel, x_start, y_start, x_end, y_end, pixels);
}

esp_err_t wt_bsp_dsi_set_display_enabled(wt_bsp_dsi_t dsi, bool enabled)
{
    if (dsi == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return dsi->opened ? esp_lcd_panel_disp_on_off(dsi->panel, enabled) : ESP_ERR_INVALID_STATE;
}

esp_err_t wt_bsp_dsi_set_brightness(wt_bsp_dsi_t dsi, unsigned int percent)
{
    if (dsi == NULL || percent > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dsi->opened) {
        return ESP_ERR_INVALID_STATE;
    }
    if (dsi->config.backlight_gpio == -1) {
        return set_st7102_brightness(dsi, percent);
    }

    // A 10-bit timer permits full duty on pre-v3 ESP32-P4 revisions.
    const uint32_t duty = percent * (1U << WT_BSP_DSI_BACKLIGHT_DUTY_RES) / 100U;
    const ledc_channel_t channel = dsi->config.backlight_ledc_channel;
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, channel, duty), TAG, "set backlight duty");
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, channel);
}

esp_err_t wt_bsp_dsi_close(wt_bsp_dsi_t dsi)
{
    if (dsi == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    // The panel retains its DCS brightness until reset, even after the host stops scanning.
    if (dsi->opened && dsi->config.backlight_gpio == -1) {
        ESP_RETURN_ON_ERROR(set_st7102_brightness(dsi, 0), TAG, "turn off panel backlight");
    }

    // Invalidate borrowed handles before releasing any resource. Keep each
    // handle or flag until its release succeeds so cleanup can be retried.
    dsi->opened = false;
    ESP_RETURN_ON_ERROR(deinit_backlight(dsi), TAG, "release backlight");

    if (dsi->panel != NULL) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_del(dsi->panel), TAG, "delete panel");
        dsi->panel = NULL;
    }
    if (dsi->reset_configured) {
        ESP_RETURN_ON_ERROR(gpio_reset_pin(dsi->config.reset_gpio), TAG, "release reset GPIO");
        dsi->reset_configured = false;
    }
    if (dsi->io != NULL) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_del(dsi->io), TAG, "delete DBI IO");
        dsi->io = NULL;
    }
    if (dsi->bus != NULL) {
        ESP_RETURN_ON_ERROR(esp_lcd_del_dsi_bus(dsi->bus), TAG, "delete DSI bus");
        dsi->bus = NULL;
    }
    if (dsi->phy_ldo != NULL) {
        ESP_RETURN_ON_ERROR(esp_ldo_release_channel(dsi->phy_ldo), TAG, "release PHY supply");
        dsi->phy_ldo = NULL;
    }

    return ESP_OK;
}

esp_err_t wt_bsp_dsi_deinit(wt_bsp_dsi_t dsi)
{
    if (dsi == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = wt_bsp_dsi_close(dsi);
    if (ret == ESP_OK) {
        *dsi = (wt_bsp_dsi_obj_t){0};
    }
    return ret;
}

/* ==================== [Static Functions] ================================== */

static bool config_is_valid(const wt_bsp_dsi_config_t *config)
{
    if (config->panel != WT_BSP_DSI_PANEL_ST7102_480X640 ||
            (config->reset_gpio != -1 && !GPIO_IS_VALID_OUTPUT_GPIO(config->reset_gpio))) {
        return false;
    }
    if (config->phy_ldo_channel < 0 || config->phy_ldo_channel > SOC_GP_LDO_NUM_UNITS ||
            (config->phy_ldo_channel != 0 && config->phy_ldo_voltage_mv != WT_BSP_DSI_PHY_SUPPLY_MV)) {
        return false;
    }
    if (config->backlight_gpio == -1) {
        return true;
    }
    return GPIO_IS_VALID_OUTPUT_GPIO(config->backlight_gpio) &&
           config->backlight_gpio != config->reset_gpio &&
           config->backlight_ledc_channel >= 0 && config->backlight_ledc_channel < LEDC_CHANNEL_MAX &&
           config->backlight_ledc_timer >= 0 && config->backlight_ledc_timer < LEDC_TIMER_MAX &&
           config->backlight_pwm_freq_hz != 0;
}

static esp_err_t init_display(wt_bsp_dsi_t dsi, const wt_bsp_dsi_open_options_t *options)
{
    if (dsi->config.phy_ldo_channel != 0) {
        const esp_ldo_channel_config_t supply = {
            .chan_id = dsi->config.phy_ldo_channel,
            .voltage_mv = dsi->config.phy_ldo_voltage_mv,
        };
        ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&supply, &dsi->phy_ldo), TAG, "power DSI PHY");
    }

    const esp_lcd_dsi_bus_config_t bus = {
        .bus_id = 0,
        .num_data_lanes = WT_BSP_DSI_DATA_LANES,
        // Use the ESP-IDF clock default for the detected ESP32-P4 revision.
        .phy_clk_src = 0,
        .lane_bit_rate_mbps = WT_BSP_DSI_LANE_BIT_RATE_MBPS,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus, &dsi->bus), TAG, "create DSI bus");

    const esp_lcd_dbi_io_config_t io = {
        .virtual_channel = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(dsi->bus, &io, &dsi->io), TAG, "create DBI IO");

    // The ST7102 constructor reads the panel ID over DBI. Release hardware
    // reset and wait for the panel to respond before creating the panel.
    ESP_RETURN_ON_ERROR(reset_display(dsi), TAG, "reset panel GPIO");
    ESP_RETURN_ON_ERROR(create_st7102_panel(dsi, options), TAG, "create ST7102 panel");
    if (!dsi->reset_configured) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(dsi->panel), TAG, "reset ST7102 over DBI");
    }
    return esp_lcd_panel_init(dsi->panel);
}

static esp_err_t reset_display(wt_bsp_dsi_t dsi)
{
    const int gpio = dsi->config.reset_gpio;
    if (gpio == -1) {
        return ESP_OK;
    }

    const gpio_config_t pin = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_OUTPUT,
    };
    const bool active_high = dsi->config.reset_active_high;
    // Set the output latch before enabling output to hold reset at the intended level.
    ESP_RETURN_ON_ERROR(gpio_set_level(gpio, active_high), TAG, "set reset output level");
    ESP_RETURN_ON_ERROR(gpio_config(&pin), TAG, "configure reset GPIO");
    dsi->reset_configured = true;
    vTaskDelay(pdMS_TO_TICKS(WT_BSP_DSI_RESET_ASSERT_MS) + 1);

    ESP_RETURN_ON_ERROR(gpio_set_level(gpio, !active_high), TAG, "deassert reset");
    vTaskDelay(pdMS_TO_TICKS(WT_BSP_DSI_RESET_RECOVERY_MS) + 1);
    return ESP_OK;
}

static esp_err_t create_st7102_panel(wt_bsp_dsi_t dsi, const wt_bsp_dsi_open_options_t *options)
{
    const esp_lcd_dpi_panel_config_t dpi = {
        .virtual_channel = 0,
        .dpi_clk_src = options->pixel_clock_source,
        .dpi_clock_freq_mhz = options->pixel_clock_mhz,
        .in_color_format = s_st7102_info.pixel_format,
        .out_color_format = s_st7102_info.pixel_format,
        .num_fbs = options->num_frame_buffers,
        .video_timing = {
            .h_size = s_st7102_info.width,
            .v_size = s_st7102_info.height,
            .hsync_back_porch = 40,
            .hsync_pulse_width = 2,
            .hsync_front_porch = 40,
            .vsync_back_porch = 10,
            .vsync_pulse_width = 2,
            .vsync_front_porch = options->vsync_front_porch,
        },
    };
    st7102_vendor_config_t vendor = {
        .init_cmds = s_st7102_init,
        .init_cmds_size = sizeof(s_st7102_init) / sizeof(s_st7102_init[0]),
        .mipi_config = {
            .dsi_bus = dsi->bus,
            .dpi_config = &dpi,
        },
        .flags.use_mipi_interface = 1,
    };
    const esp_lcd_panel_dev_config_t panel_config = {
        // This feature owns the reset GPIO and asserts it before the vendor constructor.
        .reset_gpio_num = -1,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = s_st7102_info.bytes_per_pixel * 8U,
        .vendor_config = &vendor,
    };
    return esp_lcd_new_panel_st7102(dsi->io, &panel_config, &dsi->panel);
}

static esp_err_t init_backlight(wt_bsp_dsi_t dsi)
{
    const wt_bsp_dsi_config_t *config = &dsi->config;
    if (config->backlight_gpio == -1) {
        return set_st7102_brightness(dsi, 0);
    }

    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = WT_BSP_DSI_BACKLIGHT_DUTY_RES,
        .timer_num = config->backlight_ledc_timer,
        .freq_hz = config->backlight_pwm_freq_hz,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "configure backlight timer");
    dsi->backlight_timer_configured = true;

    const ledc_channel_config_t channel = {
        .gpio_num = config->backlight_gpio,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = config->backlight_ledc_channel,
        .timer_sel = config->backlight_ledc_timer,
        .duty = 0,
        .flags.output_invert = !config->backlight_active_high,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "configure backlight channel");
    dsi->backlight_channel_configured = true;
    return ESP_OK;
}

static esp_err_t set_st7102_brightness(wt_bsp_dsi_t dsi, unsigned int percent)
{
    // ST7102 V0.22, sections 6.2.30 and 6.2.32. BL=0 turns the backlight off;
    // DBV=0 alone only requests the module's minimum brightness.
    const uint8_t control = ST7102_BRIGHTNESS_CONTROL | (percent ? ST7102_BACKLIGHT_ON : 0U);
    const uint8_t brightness = (percent * UINT8_MAX + 50U) / 100U;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(dsi->io, ST7102_CMD_WRCTRLD, &control, sizeof(control)),
                        TAG, "set ST7102 backlight control");
    return esp_lcd_panel_io_tx_param(dsi->io, LCD_CMD_WRDISBV, &brightness, sizeof(brightness));
}

static esp_err_t deinit_backlight(wt_bsp_dsi_t dsi)
{
    if (dsi->backlight_channel_configured) {
        const ledc_channel_config_t channel = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = dsi->config.backlight_ledc_channel,
            .deconfigure = true,
        };
        // LEDC idle level zero maps to the inactive level through GPIO inversion.
        ESP_RETURN_ON_ERROR(ledc_stop(channel.speed_mode, channel.channel, 0), TAG, "stop backlight PWM");
        ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "release backlight channel");
        dsi->backlight_channel_configured = false;
    }
    if (dsi->backlight_timer_configured) {
        const ledc_timer_config_t timer = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .timer_num = dsi->config.backlight_ledc_timer,
            .deconfigure = true,
        };
        ESP_RETURN_ON_ERROR(ledc_timer_pause(timer.speed_mode, timer.timer_num), TAG, "pause backlight timer");
        ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "release backlight timer");
        dsi->backlight_timer_configured = false;
    }
    return ESP_OK;
}
