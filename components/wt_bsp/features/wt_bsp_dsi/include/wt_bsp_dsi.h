/**
 * @file wt_bsp_dsi.h
 * @author Wireless-Tag
 * @brief Control an ESP32-P4 MIPI DSI display.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_BSP_DSI_H
#define WT_BSP_DSI_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_lcd_types.h"
#include "hal/lcd_types.h"
#include "hal/mipi_dsi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Opaque MIPI DSI display handle.
 *
 * The caller owns the object and serializes operations on it. Reserve the DSI
 * peripheral, configured GPIOs, and any configured LEDC resources before
 * opening the display and until their release completes.
 */
typedef struct wt_bsp_dsi_obj_t *wt_bsp_dsi_t;

/**
 * @brief Supported panel and video timing combinations.
 */
typedef enum {
    /**
     * @brief ST7102 480 x 640 module with RGB888 pixels and a two-lane DSI link.
     */
    WT_BSP_DSI_PANEL_ST7102_480X640,
} wt_bsp_dsi_panel_t;

/**
 * @brief Panel selection, reset wiring, PHY supply, and backlight resources.
 */
typedef struct {
    /**
     * @brief Panel and timing combination matching the connected module.
     */
    wt_bsp_dsi_panel_t panel;

    /**
     * @brief Panel reset output GPIO, or -1 for software reset.
     */
    int reset_gpio;

    /**
     * @brief Whether the configured reset GPIO is active high.
     */
    bool reset_active_high;

    /**
     * @brief One-based ESP32-P4 LDO channel wired to the PHY, or 0 if already powered.
     */
    int phy_ldo_channel;

    /**
     * @brief PHY supply in millivolts. Set to 2500 when acquiring an LDO channel.
     */
    int phy_ldo_voltage_mv;

    /**
     * @brief Backlight PWM output GPIO, or -1 to use the ST7102 DSI brightness commands.
     */
    int backlight_gpio;

    /**
     * @brief Whether a high level on the backlight GPIO turns the backlight on.
     */
    bool backlight_active_high;

    /**
     * @brief Dedicated low-speed LEDC channel index when using backlight PWM.
     */
    int backlight_ledc_channel;

    /**
     * @brief Dedicated low-speed LEDC timer index when using backlight PWM.
     */
    int backlight_ledc_timer;

    /**
     * @brief Requested backlight PWM frequency in hertz, greater than zero when used.
     */
    uint32_t backlight_pwm_freq_hz;
} wt_bsp_dsi_config_t;

/**
 * @brief Optional settings applied when opening a configured display.
 */
typedef struct {
    /**
     * @brief Number of ESP-IDF-owned PSRAM frame buffers. Zero selects the default of one.
     *
     * The ESP-IDF DPI driver supports one to three buffers.
     */
    uint8_t num_frame_buffers;

    /**
     * @brief Requested DPI pixel clock in MHz. Zero selects the panel default.
     *
     * Use a clock supported by the connected panel at its configured timings.
     * ESP-IDF derives the actual clock from the source clock and an integer divider.
     */
    float pixel_clock_mhz;

    /**
     * @brief DPI clock source. Zero selects the default 160 MHz PLL.
     *
     * The 160 MHz and 240 MHz PLL sources are supported.
     */
    mipi_dsi_dpi_clock_source_t pixel_clock_source;

    /**
     * @brief Vertical front porch in scan lines, from 1 to 1023.
     *        Zero selects the ST7102 module default of 139 lines.
     */
    uint16_t vsync_front_porch;
} wt_bsp_dsi_open_options_t;

/**
 * @brief Geometry and pixel format of the configured panel.
 */
typedef struct {
    /**
     * @brief Display width in pixels.
     */
    uint16_t width;

    /**
     * @brief Display height in pixels.
     */
    uint16_t height;

    /**
     * @brief Native ESP-IDF pixel format expected by drawing functions.
     *
     * In LCD_COLOR_FMT_RGB888 the bytes in memory are ordered B, G, R.
     */
    lcd_color_format_t pixel_format;

    /**
     * @brief Number of bytes occupied by one pixel in the drawing buffer.
     */
    uint8_t bytes_per_pixel;
} wt_bsp_dsi_info_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Validate and copy the display configuration without acquiring hardware.
 *
 * @param[in,out] dsi Caller-owned, zero-initialized @ref wt_bsp_dsi_obj_t object.
 * @param[in] config Panel and wiring configuration to copy.
 * @retval ESP_OK The display is configured and can be opened.
 * @retval ESP_ERR_INVALID_ARG The handle or configuration is invalid.
 * @retval ESP_ERR_INVALID_STATE The object is initialized or needs cleanup.
 */
esp_err_t wt_bsp_dsi_init(wt_bsp_dsi_t dsi, const wt_bsp_dsi_config_t *config);

/**
 * @brief Copy the panel and wiring configuration supplied during initialization.
 *
 * Available after initialization, including while the display is closed.
 * @param[in] dsi Initialized DSI display object.
 * @param[out] out_config Caller-owned destination, written on success.
 * @retval ESP_OK The configuration was copied.
 * @retval ESP_ERR_INVALID_ARG Either pointer is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is not initialized.
 * @note Serialize this query with initialization and deinitialization of the same object.
 */
esp_err_t wt_bsp_dsi_get_config(wt_bsp_dsi_t dsi, wt_bsp_dsi_config_t *out_config);

/**
 * @brief Open the DSI link and ST7102 at 59.99 Hz with one frame buffer and the controlled backlight off.
 *
 * Configure PSRAM with heap allocation enabled for the SDK-owned frame buffer.
 * Connect and power the panel before calling. The ST7102 driver reads the
 * panel ID during construction and requires a responsive panel. If no LDO
 * channel is configured, the caller supplies 2.5 V to the DSI PHY first.
 * On failure the driver attempts to release acquired resources and keeps the
 * configuration. If release fails, call wt_bsp_dsi_close() before reopening.
 *
 * @param[in,out] dsi Configured DSI display object.
 * @retval ESP_OK The panel is ready for drawing.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE The object is unconfigured, open, or needs cleanup.
 * @return Other errors are propagated from the panel or ESP-IDF drivers.
 */
esp_err_t wt_bsp_dsi_open(wt_bsp_dsi_t dsi);

/**
 * @brief Open the display with optional frame buffer, DPI clock and vertical timing settings.
 *
 * The power, initialization and cleanup requirements of @ref wt_bsp_dsi_open apply.
 * The options are read only during this call. ESP-IDF allocates and owns the
 * frame buffers until the display is closed.
 *
 * @param[in,out] dsi Configured DSI display object.
 * @param[in] options Open settings, or NULL to use all panel defaults.
 * @retval ESP_OK The panel is ready for drawing.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL or the clock, front porch or buffer count is invalid.
 * @retval ESP_ERR_INVALID_STATE The object is unconfigured, open, or needs cleanup.
 * @return Other errors are propagated from the panel or ESP-IDF drivers.
 */
esp_err_t wt_bsp_dsi_open_with_options(wt_bsp_dsi_t dsi, const wt_bsp_dsi_open_options_t *options);

/**
 * @brief Release display resources while retaining the panel configuration.
 *
 * Stop display consumers and wait for pending transfers before detaching them.
 * Disable DMA2D if enabled and remove any custom draw hooks before calling.
 * If a release fails, retry with the same object. The configured display can
 * be reopened after success.
 *
 * @param[in,out] dsi Display object whose resources will be released.
 * @retval ESP_OK All resources have been released or were already released.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @return Other errors are propagated from the panel or ESP-IDF drivers.
 */
esp_err_t wt_bsp_dsi_close(wt_bsp_dsi_t dsi);

/**
 * @brief Read the configured display geometry and native pixel format.
 *
 * Available after initialization, including while the display is closed.
 *
 * @param[in] dsi Configured DSI display handle.
 * @param[out] info Destination for the display information.
 * @retval ESP_OK Display information was copied to the destination.
 * @retval ESP_ERR_INVALID_ARG The handle or destination is NULL.
 * @retval ESP_ERR_INVALID_STATE The object has no display configuration.
 */
esp_err_t wt_bsp_dsi_get_info(wt_bsp_dsi_t dsi, wt_bsp_dsi_info_t *info);

/**
 * @brief Copy an application bitmap into a rectangular region of the display.
 *
 * The rectangle must lie inside the display and have nonzero width and height.
 * Supply a caller-owned pixel buffer with tightly packed rows in the native
 * format returned by wt_bsp_dsi_get_info(). For LCD_COLOR_FMT_RGB888, supply
 * three bytes per pixel in B, G, R order. The default SDK CPU copy path lets
 * the caller reuse the source buffer after return. Display scan-out proceeds
 * independently. When using DMA2D or a custom draw hook, submit draws through
 * the borrowed ESP-IDF panel handle and follow that path's completion rules.
 *
 * @param[in,out] dsi Opened DSI display handle.
 * @param[in] x_start First included column.
 * @param[in] y_start First included row.
 * @param[in] x_end First excluded column.
 * @param[in] y_end First excluded row.
 * @param[in] pixels Caller-owned bitmap with no row padding.
 * @param[in] size_bytes Available bytes in the bitmap buffer.
 * @retval ESP_OK The copy to the frame buffer completed on the default CPU path.
 * @retval ESP_ERR_INVALID_ARG The handle, bitmap, rectangle, or buffer size is invalid.
 * @retval ESP_ERR_INVALID_STATE The display is closed or unavailable.
 * @return Other errors are propagated from the ESP-IDF display driver.
 */
esp_err_t wt_bsp_dsi_draw_bitmap(wt_bsp_dsi_t dsi,
                                int x_start, int y_start, int x_end, int y_end,
                                const void *pixels, size_t size_bytes);

/**
 * @brief Set whether the panel controller displays pixels.
 *
 * The backlight brightness is controlled separately by wt_bsp_dsi_set_brightness().
 *
 * @param[in,out] dsi Opened DSI display handle.
 * @param[in] enabled True to enable panel display output, false to disable it.
 * @retval ESP_OK The panel command was sent.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE The display is closed or unavailable.
 * @return Other errors are propagated from the panel driver.
 */
esp_err_t wt_bsp_dsi_set_display_enabled(wt_bsp_dsi_t dsi, bool enabled);

/**
 * @brief Borrow the ESP-IDF panel handle for native drawing or LVGL integration.
 *
 * WT BSP owns the panel lifecycle. The handle becomes valid after opening and
 * must be retired before close or deinitialization. Stop LVGL rendering and
 * detach LVGL before calling wt_bsp_dsi_close() or wt_bsp_dsi_deinit(). Follow
 * the resource release requirements documented for wt_bsp_dsi_close().
 *
 * @param[in] dsi Opened DSI display handle.
 * @return The borrowed panel handle, or NULL if the display is unavailable.
 */
esp_lcd_panel_handle_t wt_bsp_dsi_get_panel(wt_bsp_dsi_t dsi);

/**
 * @brief Set the requested display brightness as a percentage.
 *
 * A configured backlight GPIO uses LEDC PWM. Without that GPIO, the ST7102
 * receives the control and brightness values over DSI. The optical response
 * depends on how the display module connects its backlight driver.
 *
 * @param[in,out] dsi Opened DSI display handle.
 * @param[in] percent Brightness from 0 (off) to 100 (maximum).
 * @retval ESP_OK The PWM duty was updated or the DSI commands were submitted.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL or the percentage is out of range.
 * @retval ESP_ERR_INVALID_STATE The display is closed or unavailable.
 * @return Other errors are propagated from the LEDC or panel IO driver.
 */
esp_err_t wt_bsp_dsi_set_brightness(wt_bsp_dsi_t dsi, unsigned int percent);

/**
 * @brief Close the display and clear its configuration for object reuse.
 *
 * Follow the same resource release requirements as wt_bsp_dsi_close(). If a
 * release fails, retry with the same object. The caller retains object storage.
 *
 * @param[in,out] dsi DSI display object to deinitialize.
 * @retval ESP_OK The object has no resources left to release.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @return Other errors are propagated from the panel or ESP-IDF drivers.
 */
esp_err_t wt_bsp_dsi_deinit(wt_bsp_dsi_t dsi);

/* ==================== [Macros] ============================================ */

/**
 * @brief Initialize display options for the 480 x 640 RGB888 ST7102 at 59.99 Hz.
 *        This preset follows the module vendor's recommended 60 Hz scan rate.
 *        The 160 MHz PLL divided by six supplies 562 pixel clocks on each of 791 scan lines.
 * @param[in] buffer_count Number of panel-owned frame buffers, from 1 to 3.
 * @return Initializer for a wt_bsp_dsi_open_options_t value.
 */
#define WT_BSP_DSI_ST7102_60HZ_OPTIONS(buffer_count) {      \
    .num_frame_buffers = (buffer_count),                     \
    .pixel_clock_mhz = 160.0f / 6.0f,                        \
    .pixel_clock_source = MIPI_DSI_DPI_CLK_SRC_PLL_F160M,    \
    .vsync_front_porch = 139,                                \
}

/**
 * @brief Initialize ST7102 options for full-screen swap and official GUI benchmarks at 119.97 Hz.
 *        This stress timing exceeds the module vendor's recommended 60 Hz scan rate.
 *        The 160 MHz PLL divided by three supplies 562 pixel clocks on each of 791 scan lines.
 * @param[in] buffer_count Number of panel-owned frame buffers, from 1 to 3.
 * @return Initializer for a wt_bsp_dsi_open_options_t value.
 */
#define WT_BSP_DSI_ST7102_120HZ_OPTIONS(buffer_count) {     \
    .num_frame_buffers = (buffer_count),                     \
    .pixel_clock_mhz = 160.0f / 3.0f,                        \
    .pixel_clock_source = MIPI_DSI_DPI_CLK_SRC_PLL_F160M,    \
    .vsync_front_porch = 139,                                \
}

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // WT_BSP_DSI_H
