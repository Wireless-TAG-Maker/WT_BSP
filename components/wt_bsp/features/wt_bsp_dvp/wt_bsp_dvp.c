/**
 * @file wt_bsp_dvp.c
 * @author Wireless-Tag
 * @brief Native DVP capture and frame ownership for ESP32-S31.
 * @version 0.1
 * @date 2026-11-26
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include <stdatomic.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_attr.h"
#include "esp_cam_ctlr_dvp.h"
#include "esp_clk_tree.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_private/esp_cache_private.h"
#include "esp_private/esp_clk_tree_common.h"
#include "esp_private/gpio.h"
#include "esp_private/periph_ctrl.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/cam_ll.h"
#include "hal/cam_periph.h"
#include "soc/hp_sys_clkrst_reg.h"
#include "soc/io_mux_reg.h"
#include "soc/lcd_cam_reg.h"
#include "wt_bsp_dvp_port.h"

/* ==================== [Defines] =========================================== */

#define DVP_APLL_HZ UINT32_C(120000000)
#define DVP_DMA_BURST_BYTES 64U
#define DVP_NO_BUFFER UINT32_MAX
#define DVP_SCCB_PROBE_TIMEOUT_MS 100
#define DVP_XCLK_SETTLE_MS 10U
/* S31 LCDCAM source 1 selects PLL_F120M. Zero divider fields select divide-by-one. */
#define DVP_CORE_CLOCK_120M (1U << HP_SYS_CLKRST_REG_LCDCAM_CLK_SRC_SEL_S)
#define DVP_CORE_CLOCK_MASK (HP_SYS_CLKRST_REG_LCDCAM_CLK_SRC_SEL_M | \
                             HP_SYS_CLKRST_REG_LCDCAM_CLK_DIV_NUM_M | \
                             HP_SYS_CLKRST_REG_LCDCAM_CLK_DIV_NUMERATOR_M | \
                             HP_SYS_CLKRST_REG_LCDCAM_CLK_DIV_DENOMINATOR_M)

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static bool valid_wiring(const wt_bsp_dvp_config_t *config);
static TickType_t ticks_ceil(uint32_t ms);
static esp_err_t change_core_clock(wt_bsp_dvp_t dvp, bool restore);
static esp_err_t prepare_clocks(wt_bsp_dvp_t dvp);
static esp_err_t route_input(wt_bsp_dvp_t dvp, gpio_num_t gpio, uint32_t signal, bool invert, int function);
static esp_err_t start_xclk(wt_bsp_dvp_t dvp);
static esp_err_t release_clocks_and_pins(wt_bsp_dvp_t dvp);
static bool get_transfer(esp_cam_ctlr_handle_t controller, esp_cam_ctlr_trans_t *transfer, void *context);
static bool finish_transfer(esp_cam_ctlr_handle_t controller, esp_cam_ctlr_trans_t *transfer, void *context);
static esp_err_t open_capture(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus);

/* ==================== [Static Variables] ================================== */

static const char *const TAG = "wt_bsp_dvp";
static _Atomic(wt_bsp_dvp_t) s_owner;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_bsp_dvp_init(wt_bsp_dvp_t dvp, const wt_bsp_dvp_config_t *config)
{
    if (!dvp || !config || !esp_ptr_internal(dvp) || !valid_wiring(config)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (dvp->initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    dvp->config = *config;
    dvp->free_queue = xQueueCreateStatic(WT_BSP_DVP_BUFFER_COUNT, sizeof(uint32_t),
                                        dvp->free_entries, &dvp->free_queue_storage);
    dvp->ready_queue = xQueueCreateStatic(WT_BSP_DVP_BUFFER_COUNT, sizeof(wt_bsp_dvp_completed_t),
                                         dvp->ready_entries, &dvp->ready_queue_storage);
    dvp->borrowed_index = DVP_NO_BUFFER;
    dvp->initialized = true;
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_get_config(wt_bsp_dvp_t dvp, wt_bsp_dvp_config_t *out_config)
{
    if (!dvp || !out_config) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dvp->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    *out_config = dvp->config;
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_open(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus, const wt_bsp_dvp_sensor_t *sensor)
{
    if (!dvp || !bus || !sensor || !sensor->configure || !sensor->set_stream ||
            sensor->sccb_address < 0x08 || sensor->sccb_address > 0x77) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dvp->initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    const BaseType_t core = xTaskGetCoreID(xTaskGetCurrentTaskHandle());
    if (core == tskNO_AFFINITY) {
        return ESP_ERR_INVALID_STATE;
    }
    const wt_bsp_dvp_format_t *format = &sensor->format;
    const uint32_t pixel_format = format->pixel_format;
    if (dvp->config.reset_gpio != -1 || dvp->config.pwdn_gpio != -1 ||
            (pixel_format != WT_BSP_DVP_PIX_FMT_UYVY && pixel_format != WT_BSP_DVP_PIX_FMT_RGB565_BE) ||
            format->width < 2 ||
            format->width % 2 != 0 || format->width > UINT16_MAX || format->height == 0 ||
            format->height > UINT16_MAX || format->fps == 0 ||
            format->width > UINT32_MAX / 16U / format->height ||
            sensor->xclk_hz == 0 || DVP_APLL_HZ % sensor->xclk_hz != 0 ||
            DVP_APLL_HZ / sensor->xclk_hz > CAM_LL_CLK_FRAC_DIV_N_MAX) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    wt_bsp_dvp_t expected = NULL;
    if (!atomic_compare_exchange_strong(&s_owner, &expected, dvp)) {
        return ESP_ERR_INVALID_STATE;
    }

    dvp->sensor = sensor;
    dvp->controller_core = core;
    esp_err_t result = open_capture(dvp, bus);
    if (result != ESP_OK) {
        esp_err_t cleanup = wt_bsp_dvp_close(dvp);
        if (cleanup != ESP_OK) {
            ESP_LOGE(TAG, "open rollback requires close: %s", esp_err_to_name(cleanup));
        }
        return result;
    }
    dvp->is_open = true;
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_get_format(wt_bsp_dvp_t dvp, wt_bsp_dvp_format_t *format)
{
    if (!dvp || !format) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dvp->is_open) {
        return ESP_ERR_INVALID_STATE;
    }
    *format = dvp->sensor->format;
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_get_buffer_size(wt_bsp_dvp_t dvp, size_t *size)
{
    if (!dvp || !size) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dvp->is_open) {
        return ESP_ERR_INVALID_STATE;
    }
    *size = dvp->buffer_size;
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_start(wt_bsp_dvp_t dvp, const wt_bsp_dvp_buffer_t *buffers, size_t buffer_count)
{
    if (!dvp || !buffers || buffer_count != WT_BSP_DVP_BUFFER_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dvp->is_open || dvp->controller_enabled || dvp->dma_started || dvp->sensor_streaming ||
            dvp->controller_core != xTaskGetCoreID(xTaskGetCurrentTaskHandle())) {
        return ESP_ERR_INVALID_STATE;
    }
    for (size_t i = 0; i < buffer_count; ++i) {
        const void *data = buffers[i].data;
        const uintptr_t address = (uintptr_t)data;
        if (!data || address % dvp->alignment != 0 || address > UINTPTR_MAX - (dvp->buffer_size - 1) ||
                !esp_ptr_dma_ext_capable(data) ||
                !esp_ptr_dma_ext_capable((const void *)(address + dvp->buffer_size - 1))) {
            return ESP_ERR_INVALID_ARG;
        }
        if (buffers[i].size < dvp->buffer_size) {
            return ESP_ERR_INVALID_SIZE;
        }
    }
    const uintptr_t first = (uintptr_t)buffers[0].data;
    const uintptr_t second = (uintptr_t)buffers[1].data;
    if ((first < second ? second - first : first - second) < dvp->buffer_size) {
        return ESP_ERR_INVALID_ARG;
    }

    xQueueReset(dvp->free_queue);
    xQueueReset(dvp->ready_queue);
    for (uint32_t i = 0; i < WT_BSP_DVP_BUFFER_COUNT; ++i) {
        dvp->buffers[i] = buffers[i].data;
        xQueueSend(dvp->free_queue, &i, 0);
    }
    dvp->startup_remaining = dvp->sensor->startup_discard;

    REG_WRITE(LCDCAM_LC_DMA_INT_CLR_REG, LCDCAM_CAM_OVERFLOW_INT_CLR);
    esp_err_t result = esp_cam_ctlr_enable(dvp->controller);
    if (result != ESP_OK) {
        return result;
    }
    dvp->controller_enabled = true;
    __atomic_store_n(&dvp->accepts_frames, true, __ATOMIC_RELEASE);
    /* The SDK enters its started state before arming the DMA transaction. */
    dvp->dma_started = true;
    result = esp_cam_ctlr_start(dvp->controller);
    if (result == ESP_OK) {
        /* A sensor write can fail after enabling output, so stop must be retryable. */
        dvp->sensor_streaming = true;
        result = dvp->sensor->set_stream(dvp->sccb, true);
    }
    if (result != ESP_OK) {
        esp_err_t cleanup = wt_bsp_dvp_stop(dvp);
        if (cleanup != ESP_OK) {
            ESP_LOGE(TAG, "start rollback requires stop: %s", esp_err_to_name(cleanup));
        }
    }
    return result;
}

esp_err_t wt_bsp_dvp_acquire_frame(wt_bsp_dvp_t dvp, wt_bsp_dvp_frame_t *frame, uint32_t timeout_ms)
{
    if (!dvp || !frame || timeout_ms > INT32_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dvp->dma_started || !__atomic_load_n(&dvp->accepts_frames, __ATOMIC_ACQUIRE) ||
            dvp->borrowed_index != DVP_NO_BUFFER) {
        return ESP_ERR_INVALID_STATE;
    }

    wt_bsp_dvp_completed_t completed;
    if (xQueueReceive(dvp->ready_queue, &completed, ticks_ceil(timeout_ms)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    /* The SDK synchronizes the PSRAM cache before publishing the EOF callback. */
    dvp->borrowed_index = completed.index;
    *frame = (wt_bsp_dvp_frame_t) {
        .data = dvp->buffers[completed.index],
        .size = dvp->frame_size,
        .timestamp_us = completed.timestamp_us,
    };
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_release_frame(wt_bsp_dvp_t dvp)
{
    if (!dvp) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dvp->initialized || dvp->borrowed_index == DVP_NO_BUFFER ||
            xQueueSend(dvp->free_queue, &dvp->borrowed_index, 0) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }
    dvp->borrowed_index = DVP_NO_BUFFER;
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_stop(wt_bsp_dvp_t dvp)
{
    if (!dvp) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dvp->initialized) {
        return ESP_OK;
    }
    /* The SDK's GDMA EOF callback and stop must run on the same CPU. */
    if (dvp->borrowed_index != DVP_NO_BUFFER ||
            (dvp->controller && dvp->controller_core != xTaskGetCoreID(xTaskGetCurrentTaskHandle()))) {
        return ESP_ERR_INVALID_STATE;
    }

    __atomic_store_n(&dvp->accepts_frames, false, __ATOMIC_RELEASE);
    if (dvp->sensor_streaming) {
        esp_err_t result = dvp->sensor->set_stream(dvp->sccb, false);
        if (result != ESP_OK) {
            return result;
        }
        dvp->sensor_streaming = false;
    }
    if (dvp->dma_started) {
        esp_err_t result = esp_cam_ctlr_stop(dvp->controller);
        if (result != ESP_OK) {
            return result;
        }
        dvp->dma_started = false;
    }
    if (dvp->controller_enabled) {
        esp_err_t result = esp_cam_ctlr_disable(dvp->controller);
        if (result != ESP_OK) {
            return result;
        }
        dvp->controller_enabled = false;
    }
    memset(dvp->buffers, 0, sizeof(dvp->buffers));
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_close(wt_bsp_dvp_t dvp)
{
    if (!dvp) {
        return ESP_ERR_INVALID_ARG;
    }
    if (atomic_load(&s_owner) != dvp) {
        return ESP_OK;
    }
    esp_err_t result = wt_bsp_dvp_stop(dvp);
    if (result != ESP_OK) {
        return result;
    }
    dvp->is_open = false;
    if (dvp->sccb) {
        result = i2c_master_bus_rm_device(dvp->sccb);
        if (result != ESP_OK) {
            return result;
        }
        dvp->sccb = NULL;
    }
    if (dvp->controller) {
        result = esp_cam_ctlr_del(dvp->controller);
        if (result != ESP_OK) {
            return result;
        }
        dvp->controller = NULL;
    }
    result = release_clocks_and_pins(dvp);
    if (result != ESP_OK) {
        return result;
    }

    dvp->sensor = NULL;
    atomic_store(&s_owner, NULL);
    return ESP_OK;
}

esp_err_t wt_bsp_dvp_deinit(wt_bsp_dvp_t dvp)
{
    esp_err_t result = wt_bsp_dvp_close(dvp);
    if (result != ESP_OK || !dvp->initialized) {
        return result;
    }
    vQueueDelete(dvp->ready_queue);
    vQueueDelete(dvp->free_queue);
    memset(dvp, 0, sizeof(*dvp));
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static bool valid_wiring(const wt_bsp_dvp_config_t *config)
{
    const int pins[] = {
        config->data_gpio[0], config->data_gpio[1], config->data_gpio[2], config->data_gpio[3],
        config->data_gpio[4], config->data_gpio[5], config->data_gpio[6], config->data_gpio[7],
        config->pclk_gpio, config->vsync_gpio, config->de_gpio, config->xclk_gpio,
        config->reset_gpio, config->pwdn_gpio,
    };
    uint64_t used = 0;
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i) {
        const int pin = pins[i];
        if (i >= 12 && pin == -1) {
            continue;
        }
        if (pin < 0 || !GPIO_IS_VALID_GPIO(pin) || (i >= 11 && !GPIO_IS_VALID_OUTPUT_GPIO(pin))) {
            return false;
        }
        if (used & (UINT64_C(1) << pin)) {
            return false;
        }
        used |= UINT64_C(1) << pin;
    }
    return config->sccb_freq_hz != 0 && config->sccb_freq_hz <= 400000;
}

static TickType_t ticks_ceil(uint32_t ms)
{
    return (TickType_t)(((uint64_t)ms * configTICK_RATE_HZ + 999U) / 1000U);
}

static esp_err_t change_core_clock(wt_bsp_dvp_t dvp, bool restore)
{
    esp_err_t result = ESP_OK;
    PERIPH_RCC_ATOMIC() {
        const uint32_t core = REG_READ(HP_SYS_CLKRST_LCDCAM_LCDCAM_CTRL0_REG);
        bool idle = !(REG_READ(HP_SYS_CLKRST_LCDCAM_LCD_CTRL0_REG) & HP_SYS_CLKRST_REG_LCD_CLK_EN) &&
                    !(REG_READ(HP_SYS_CLKRST_LCDCAM_CAM_CTRL0_REG) & HP_SYS_CLKRST_REG_CAM_CLK_EN);
        /* Peripheral registers are accessible only while the APB gate is open. */
        if (idle && (REG_READ(HP_SYS_CLKRST_LCDCAM_CTRL0_REG) & HP_SYS_CLKRST_REG_LCDCAM_APB_CLK_EN)) {
            idle = !(REG_READ(LCDCAM_CAM_CTRL1_REG) & LCDCAM_CAM_START) &&
                   !(REG_READ(LCDCAM_LCD_USER_REG) & LCDCAM_LCD_START);
        }
        /* LCD and CAM share the source and divider. Only switch them while both are idle. */
        if (!idle) {
            result = ESP_ERR_INVALID_STATE;
        } else {
            if (!restore) {
                dvp->saved_core_clock = core & DVP_CORE_CLOCK_MASK;
                dvp->owns_core_clock = true;
            }
            const uint32_t target = restore ? dvp->saved_core_clock : DVP_CORE_CLOCK_120M;
            const uint32_t gated = core & ~HP_SYS_CLKRST_REG_LCDCAM_CLK_EN;
            REG_WRITE(HP_SYS_CLKRST_LCDCAM_LCDCAM_CTRL0_REG, gated);
            if (REG_READ(HP_SYS_CLKRST_LCDCAM_LCDCAM_CTRL0_REG) == gated) {
                REG_WRITE(HP_SYS_CLKRST_LCDCAM_LCDCAM_CTRL0_REG, (gated & ~DVP_CORE_CLOCK_MASK) | target);
            } else {
                result = ESP_FAIL;
            }
            const uint32_t current = REG_READ(HP_SYS_CLKRST_LCDCAM_LCDCAM_CTRL0_REG);
            const uint32_t restored_gate = (current & ~HP_SYS_CLKRST_REG_LCDCAM_CLK_EN) |
                                           (core & HP_SYS_CLKRST_REG_LCDCAM_CLK_EN);
            REG_WRITE(HP_SYS_CLKRST_LCDCAM_LCDCAM_CTRL0_REG, restored_gate);
            if (REG_READ(HP_SYS_CLKRST_LCDCAM_LCDCAM_CTRL0_REG) != ((core & ~DVP_CORE_CLOCK_MASK) | target)) {
                result = ESP_FAIL;
            }
            if (restore && result == ESP_OK) {
                dvp->owns_core_clock = false;
            }
        }
    }
    return result;
}

static esp_err_t prepare_clocks(wt_bsp_dvp_t dvp)
{
    esp_err_t result;
#if CONFIG_PM_ENABLE
    result = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "wt_bsp_dvp", &dvp->pm_lock);
    if (result != ESP_OK) {
        return result;
    }
    result = esp_pm_lock_acquire(dvp->pm_lock);
    if (result != ESP_OK) {
        return result;
    }
    dvp->pm_lock_held = true;
#endif
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 1, 1)
    /* IDF 6.1.1 gates PLL_F120M at boot. pin_dont_init skips the SDK clock request. */
    result = esp_clk_tree_enable_src(SOC_MOD_CLK_PLL_F120M, true);
    if (result != ESP_OK) {
        return result;
    }
    dvp->owns_pll_f120m = true;
#endif
    result = change_core_clock(dvp, false);
    if (result != ESP_OK) {
        return result;
    }
    result = esp_clk_tree_enable_src(SOC_MOD_CLK_APLL, true);
    if (result != ESP_OK) {
        return result;
    }
    dvp->owns_apll = true;

    /* XCLK uses an integer APLL divider to avoid period jitter at the sensor. */
    uint32_t actual_hz = 0;
    result = esp_clk_tree_src_set_freq_hz(SOC_MOD_CLK_APLL, DVP_APLL_HZ, &actual_hz);
    if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
        return result;
    }
    if (actual_hz != DVP_APLL_HZ) {
        return ESP_ERR_INVALID_STATE;
    }
    PERIPH_RCC_ACQUIRE_ATOMIC(PERIPH_LCD_CAM_MODULE, references) {
        if (references == 0) {
            cam_ll_enable_bus_clock(0, true);
            cam_ll_reset_register(0);
        }
    }
    dvp->owns_module = true;
    return ESP_OK;
}

static esp_err_t route_input(wt_bsp_dvp_t dvp, gpio_num_t gpio, uint32_t signal, bool invert, int function)
{
    const gpio_config_t input = {
        .pin_bit_mask = UINT64_C(1) << gpio,
        .mode = GPIO_MODE_INPUT,
    };
    esp_err_t result = gpio_config(&input);
    if (result != ESP_OK) {
        return result;
    }
    dvp->routed_gpios |= input.pin_bit_mask;
    if (function >= 0) {
        return gpio_iomux_input(gpio, function, signal);
    }
    esp_rom_gpio_connect_in_signal(gpio, signal, invert);
    return ESP_OK;
}

static esp_err_t start_xclk(wt_bsp_dvp_t dvp)
{
    static const int native_data_functions[] = {
        FUNC_GPIO46_CAM_DATA0_IN_PAD, FUNC_GPIO47_CAM_DATA1_IN_PAD,
        FUNC_GPIO48_CAM_DATA2_IN_PAD, FUNC_GPIO49_CAM_DATA3_IN_PAD,
        FUNC_GPIO50_CAM_DATA4_IN_PAD, FUNC_GPIO51_CAM_DATA5_IN_PAD,
        FUNC_GPIO52_CAM_DATA6_IN_PAD, FUNC_GPIO53_CAM_DATA7_IN_PAD,
    };
    const wt_bsp_dvp_config_t *config = &dvp->config;
    const cam_signal_conn_t *signals = &cam_periph_signals;

    /* Prefer the native IOMUX path for the high-speed data and pixel clock pads. */
    for (size_t i = 0; i < sizeof(native_data_functions) / sizeof(native_data_functions[0]); ++i) {
        const int function = config->data_gpio[i] == GPIO_NUM_46 + (int)i ? native_data_functions[i] : -1;
        esp_err_t result = route_input(dvp, config->data_gpio[i], signals->buses[0].data_sigs[i], false, function);
        if (result != ESP_OK) {
            return result;
        }
    }
    const int pclk_function = config->pclk_gpio == GPIO_NUM_54 ? FUNC_MTDO_CAM_PCLK_PAD : -1;
    esp_err_t result = route_input(dvp, config->pclk_gpio, signals->buses[0].pclk_sig, false, pclk_function);
    if (result != ESP_OK) {
        return result;
    }
    /* Use the matrix for VSYNC inversion and for HREF as data enable. */
    result = route_input(dvp, config->vsync_gpio, signals->buses[0].vsync_sig, true, -1);
    if (result != ESP_OK) {
        return result;
    }
    result = route_input(dvp, config->de_gpio, signals->buses[0].de_sig, false, -1);
    if (result != ESP_OK) {
        return result;
    }

    const gpio_config_t output = {
        .pin_bit_mask = UINT64_C(1) << config->xclk_gpio,
        .mode = GPIO_MODE_OUTPUT,
    };
    result = gpio_config(&output);
    if (result != ESP_OK) {
        return result;
    }
    dvp->routed_gpios |= output.pin_bit_mask;
    esp_rom_gpio_connect_out_signal(config->xclk_gpio, signals->buses[0].clk_sig, false, false);
    PERIPH_RCC_ATOMIC() {
        cam_ll_select_clk_src(0, CAM_CLK_SRC_APLL);
        cam_ll_set_group_clock_coeff(0, DVP_APLL_HZ / dvp->sensor->xclk_hz, 0, 0);
        cam_ll_enable_clk(0, true);
    }
    dvp->xclk_enabled = true;
    vTaskDelay(ticks_ceil(DVP_XCLK_SETTLE_MS) + 1);
    return ESP_OK;
}

static esp_err_t release_clocks_and_pins(wt_bsp_dvp_t dvp)
{
    if (dvp->xclk_enabled) {
        PERIPH_RCC_ATOMIC() {
            cam_ll_enable_clk(0, false);
        }
        dvp->xclk_enabled = false;
    }

    while (dvp->routed_gpios != 0) {
        const gpio_num_t pin = (gpio_num_t)__builtin_ctzll(dvp->routed_gpios);
        esp_err_t result = gpio_reset_pin(pin);
        if (result != ESP_OK) {
            return result;
        }
        dvp->routed_gpios &= ~(UINT64_C(1) << pin);
    }

    if (dvp->owns_core_clock) {
        esp_err_t result = change_core_clock(dvp, true);
        if (result != ESP_OK) {
            return result;
        }
    }
    if (dvp->owns_module) {
        PERIPH_RCC_RELEASE_ATOMIC(PERIPH_LCD_CAM_MODULE, references) {
            if (references == 0) {
                cam_ll_enable_bus_clock(0, false);
            }
        }
        dvp->owns_module = false;
    }
    if (dvp->owns_apll) {
        esp_err_t result = esp_clk_tree_enable_src(SOC_MOD_CLK_APLL, false);
        if (result != ESP_OK) {
            return result;
        }
        dvp->owns_apll = false;
    }
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 1, 1)
    if (dvp->owns_pll_f120m) {
        esp_err_t result = esp_clk_tree_enable_src(SOC_MOD_CLK_PLL_F120M, false);
        if (result != ESP_OK) {
            return result;
        }
        dvp->owns_pll_f120m = false;
    }
#endif
#if CONFIG_PM_ENABLE
    if (dvp->pm_lock_held) {
        esp_err_t result = esp_pm_lock_release(dvp->pm_lock);
        if (result != ESP_OK) {
            return result;
        }
        dvp->pm_lock_held = false;
    }
    if (dvp->pm_lock) {
        esp_err_t result = esp_pm_lock_delete(dvp->pm_lock);
        if (result != ESP_OK) {
            return result;
        }
        dvp->pm_lock = NULL;
    }
#endif
    return ESP_OK;
}

static bool IRAM_ATTR get_transfer(esp_cam_ctlr_handle_t controller, esp_cam_ctlr_trans_t *transfer, void *context)
{
    (void)controller;
    wt_bsp_dvp_t dvp = context;
    if (!__atomic_load_n(&dvp->accepts_frames, __ATOMIC_ACQUIRE)) {
        return false;
    }
    uint32_t index;
    BaseType_t wake = pdFALSE;
    if (xPortInIsrContext()) {
        if (xQueueReceiveFromISR(dvp->free_queue, &index, &wake) != pdTRUE) {
            wt_bsp_dvp_completed_t old;
            /* Recycle only queued frames. A borrowed frame is absent from both queues. */
            if (xQueueReceiveFromISR(dvp->ready_queue, &old, &wake) != pdTRUE) {
                return false; /* The SDK receives this frame in its own scratch buffer. */
            }
            index = old.index;
        }
    } else if (xQueueReceive(dvp->free_queue, &index, 0) != pdTRUE) {
        return false;
    }
    transfer->buffer = dvp->buffers[index];
    transfer->buflen = dvp->buffer_size;
    return wake == pdTRUE;
}

static bool IRAM_ATTR finish_transfer(esp_cam_ctlr_handle_t controller, esp_cam_ctlr_trans_t *transfer, void *context)
{
    (void)controller;
    wt_bsp_dvp_t dvp = context;
    if (!__atomic_load_n(&dvp->accepts_frames, __ATOMIC_ACQUIRE)) {
        return false;
    }
    for (uint32_t index = 0; index < WT_BSP_DVP_BUFFER_COUNT; ++index) {
        if (transfer->buffer != dvp->buffers[index]) {
            continue;
        }
        BaseType_t wake = pdFALSE;
        /* For raw frames, received_size reports the SDK's configured length and cannot verify line integrity. */
        if (transfer->received_size >= dvp->frame_size) {
            if (dvp->startup_remaining != 0) {
                --dvp->startup_remaining;
            } else {
                const wt_bsp_dvp_completed_t completed = {
                    .index = index,
                    .timestamp_us = esp_timer_get_time(),
                };
                if (xQueueSendFromISR(dvp->ready_queue, &completed, &wake) == pdTRUE) {
                    return wake == pdTRUE;
                }
            }
        }
        xQueueSendFromISR(dvp->free_queue, &index, &wake);
        return wake == pdTRUE;
    }
    return false;
}

static esp_err_t open_capture(wt_bsp_dvp_t dvp, i2c_master_bus_handle_t bus)
{
    esp_err_t result = prepare_clocks(dvp);
    if (result != ESP_OK) {
        return result;
    }
    /* The CAM functional clock must be running before the SDK initializes its HAL. */
    result = start_xclk(dvp);
    if (result != ESP_OK) {
        return result;
    }
    const wt_bsp_dvp_sensor_t *sensor = dvp->sensor;
    const cam_ctlr_color_t color = sensor->format.pixel_format == WT_BSP_DVP_PIX_FMT_RGB565_BE
                                   ? CAM_CTLR_COLOR_RGB565 : CAM_CTLR_COLOR_YUV422_UYVY;
    const esp_cam_ctlr_dvp_config_t config = {
        .ctlr_id = 0,
        .clk_src = CAM_CLK_SRC_APLL,
        .h_res = sensor->format.width,
        .v_res = sensor->format.height,
        /* Match input and output to keep the sensor's byte order on the 8-bit bus. */
        .input_data_color_type = color,
        .output_data_color_type = color,
        .cam_data_width = 8,
        .dma_burst_size = DVP_DMA_BURST_BYTES,
        /* Clocks and pads are owned here. The SDK owns the controller and GDMA. */
        .pin_dont_init = true,
        .external_xtal = true,
    };
    result = esp_cam_new_dvp_ctlr(&config, &dvp->controller);
    if (result != ESP_OK) {
        return result;
    }
    /* cam_hal_init() resets CAM_CLK_INV during controller creation. */
    cam_ll_enable_invert_pclk(CAM_LL_GET_HW(0), sensor->invert_pclk);
    result = esp_cam_ctlr_get_frame_buffer_len(dvp->controller, &dvp->buffer_size);
    if (result != ESP_OK) {
        return result;
    }
    result = esp_cache_get_alignment(MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA, &dvp->alignment);
    if (result != ESP_OK) {
        return result;
    }
    if (dvp->alignment < DVP_DMA_BURST_BYTES) {
        dvp->alignment = DVP_DMA_BURST_BYTES;
    }
    dvp->frame_size = (size_t)sensor->format.width * sensor->format.height * 2U;

    const esp_cam_ctlr_evt_cbs_t callbacks = {
        .on_get_new_trans = get_transfer,
        .on_trans_finished = finish_transfer,
    };
    result = esp_cam_ctlr_register_event_callbacks(dvp->controller, &callbacks, dvp);
    if (result != ESP_OK) {
        return result;
    }
    result = i2c_master_probe(bus, sensor->sccb_address, DVP_SCCB_PROBE_TIMEOUT_MS);
    if (result != ESP_OK) {
        return result;
    }
    const i2c_device_config_t sccb_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = sensor->sccb_address,
        .scl_speed_hz = dvp->config.sccb_freq_hz,
    };
    result = i2c_master_bus_add_device(bus, &sccb_config, &dvp->sccb);
    if (result != ESP_OK) {
        return result;
    }
    return sensor->configure(dvp->sccb);
}
