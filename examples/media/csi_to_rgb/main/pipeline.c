/**
 * @file pipeline.c
 * @author Wireless-Tag
 * @brief 将 CSI 图像和按键事件接入 RGB 显示流程。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "pipeline.h"

#include "esp_check.h"
#include "esp_log.h"
#include "linux/videodev2.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* 取色节点与 RGB 节点按红、绿、蓝的顺序交换三个紧凑排列的字节。 */
_Static_assert(sizeof(media_color_rgb_t) == sizeof(wt_bsp_rgb_color_t), "RGB node payload size mismatch");

/* ==================== [Static Prototypes] ================================= */

static esp_err_t select_on_button(void *context, media_button_event_t event);
static esp_err_t toggle_on_button(void *context, media_button_event_t event);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "pipeline";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t pipeline_connect(pipeline_t *pipeline, wt_bsp_csi_t csi, const wt_bsp_csi_format_t *format,
                           wt_bsp_button_t button, media_rgb_node_t *rgb)
{
    if (pipeline == NULL || csi == NULL || format == NULL || button == NULL || rgb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_FALSE(format->pixel_format == V4L2_PIX_FMT_RGB565, ESP_ERR_NOT_SUPPORTED,
                        TAG, "Expected RGB565 CSI output");

    /* 驱动未报告行跨度时，按已校验的紧密 RGB565 布局计算。 */
    const media_color_config_t color_config = {
        .width = format->width, .height = format->height,
        .stride = format->bytes_per_line != 0 ? format->bytes_per_line : (size_t)format->width * 2U,
        .read_pixel = media_color_read_rgb565,
    };
    ESP_RETURN_ON_ERROR(media_color_init(&pipeline->color, &color_config), TAG, "Configure color node");

    /* 每轮先轮询按键，查询 CSI 时立即返回以便继续处理按键。 */
    pipeline->source = (media_csi_source_t){ .csi = csi, .timeout_ms = 0 };
    pipeline->button = button;
    pipeline->rgb = rgb;
    pipeline->color_processor = (wt_pipeline_processor_t){
        .node.context = &pipeline->color,
        .process = media_color_process,
    };
    /* 短按事件由应用处理，长按事件直接切换 RGB 输出状态。 */
    pipeline->button_targets[0] = (media_button_target_t){
        .events = MEDIA_BUTTON_SINGLE_CLICK | MEDIA_BUTTON_DOUBLE_CLICK,
        .context = pipeline,
        .on_event = select_on_button,
    };
    pipeline->button_targets[1] = (media_button_target_t){
        .events = MEDIA_BUTTON_LONG_PRESS,
        .context = rgb,
        .on_event = toggle_on_button,
    };

    const wt_pipeline_config_t nodes = {
        .source = media_csi_source_node(&pipeline->source),
        .processors = &pipeline->color_processor,
        .processor_count = 1,
        .sink = {
            .node.context = rgb,
            .consume = media_rgb_consume,
        },
    };
    return wt_pipeline_init(&pipeline->graph, &nodes);
}

esp_err_t pipeline_step(pipeline_t *pipeline)
{
    if (pipeline == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(media_button_poll(pipeline->button, pipeline->button_targets,
                                        sizeof(pipeline->button_targets) / sizeof(pipeline->button_targets[0])),
                        TAG, "Dispatch button events");
    wt_pipeline_step_result_t result;
    return wt_pipeline_step(&pipeline->graph, &result);
}

/* ==================== [Static Functions] ================================== */

static esp_err_t select_on_button(void *context, media_button_event_t event)
{
    pipeline_t *pipeline = context;
    if (event == MEDIA_BUTTON_DOUBLE_CLICK) {
        ESP_LOGI(TAG, "Button double click");
        return ESP_OK;
    }

    /* 用最近一次取色的缓存立即换色，无需等下一帧。 */
    wt_pipeline_data_t output;
    ESP_RETURN_ON_ERROR(media_color_select_next(&pipeline->color, &output), TAG, "Select cached color");
    ESP_RETURN_ON_ERROR(media_rgb_consume(pipeline->rgb, &output), TAG, "Display selected color");
    ESP_LOGI(TAG, "Button single click: %s", pipeline->color.show_secondary ? "secondary" : "primary");
    return ESP_OK;
}

static esp_err_t toggle_on_button(void *context, media_button_event_t event)
{
    (void)event;
    media_rgb_node_t *rgb = context;
    const bool enabled = !rgb->enabled;

    ESP_RETURN_ON_ERROR(media_rgb_set_enabled(rgb, enabled), TAG, "Toggle RGB");
    ESP_LOGI(TAG, "Button long press: RGB %s", enabled ? "on" : "off");
    return ESP_OK;
}
