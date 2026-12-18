/**
 * @file csi_to_dsi.c
 * @author Wireless-Tag
 * @brief 将 SC2336 的采集帧经媒体管线送到 ST7102 屏幕实时取景。
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32P4) || !defined(CONFIG_WT_BSP_ENABLE_I2C) || \
    !defined(CONFIG_WT_BSP_ENABLE_CSI) || !defined(CONFIG_WT_BSP_ENABLE_DSI) || \
    !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_MIPI_CSI_VIDEO_DEVICE) || !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_VIDEO_DEVICE) || \
    !defined(CONFIG_ESP_VIDEO_ENABLE_ISP_PIPELINE_CONTROLLER) || \
    !defined(CONFIG_CAMERA_SC2336_MIPI_DEFAULT_FMT_RAW10_1280X720_60FPS) || \
    !defined(CONFIG_CAMERA_SENSOR_MOTOR_DETECT_METHOD_DYNAMIC_LINK) || \
    defined(CONFIG_CAMERA_SC2336_AUTO_DETECT_MIPI_INTERFACE_SENSOR)
#error "CSI to DSI requires P4, I2C, CSI, DSI, ISP with IPA, PSRAM and the example SC2336 detector with the RAW10 720p60 base mode. See README.md."
#endif

#include <stdbool.h>
#include <stdint.h>

#include "csi.h"
#include "dsi.h"
#include "esp_attr.h"
#include "esp_cam_sensor_detect.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_video_isp_pipeline.h"
#include "linux/videodev2.h"
#include "ppa.h"
#include "sc2336.h"
#include "wt_bsp.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define CAPTURE_WIDTH         1440U
#define CAPTURE_HEIGHT        540U
#define CAPTURE_FPS           60U
#define OUTPUT_WIDTH          480U
#define OUTPUT_HEIGHT         640U
#define CAPTURE_STRIDE        (CAPTURE_WIDTH * 3U / 2U)
#define DMA_ALIGNMENT         128U
#define CAPTURE_BUFFER_SIZE   ((CAPTURE_STRIDE * CAPTURE_HEIGHT + DMA_ALIGNMENT - 1U) & ~(DMA_ALIGNMENT - 1U))
#define PPA_SCRATCH_BYTES     (64U * 1024U)
#define BACKLIGHT_PERCENT     50
#define PREVIEW_AE_TARGET_OFFSET (-36.0f)
#define REPORT_INTERVAL_US    5000000

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t show_preview(wt_bsp_dsi_t dsi);
static esp_err_t set_preview_format(esp_cam_sensor_device_t *sensor, const esp_cam_sensor_format_t *format);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "csi_to_dsi";
static wt_pipeline_obj_t s_pipeline;
static media_ppa_t s_ppa;
static media_dsi_t s_display;
/* 片内空间容纳取样索引和两块条带。CPU 取样时，PPA 可旋转另一块并写入显示页。 */
static uint8_t s_ppa_scratch[PPA_SCRATCH_BYTES] __attribute__((aligned(DMA_ALIGNMENT)));
static const wt_pipeline_processor_t s_processor = {
    .node.context = &s_ppa,
    .process = media_ppa_process,
};

/* YUV420 有效字节数不是缓存行的整数倍。逐块填充，保证三个 DMA 首地址都对齐。 */
EXT_RAM_BSS_ATTR static uint8_t s_frames[3][CAPTURE_BUFFER_SIZE]
    __attribute__((aligned(DMA_ALIGNMENT)));
static const wt_bsp_csi_buffer_t s_capture_buffers[] = {
    { .data = s_frames[0], .size = sizeof(s_frames[0]) },
    { .data = s_frames[1], .size = sizeof(s_frames[1]) },
    { .data = s_frames[2], .size = sizeof(s_frames[2]) },
};

/* 沿用原厂 720p60 的 PLL、MIPI PHY 及 1800 × 750 帧时序。全幅模拟窗口
 * 含四周边界，有效区起点为 (4, 4)，向右再移 240 列保留中央 1440 列。 */
static const sc2336_reginfo_t s_preview_registers[] = {
    {0x3200, 0x00}, {0x3201, 0x00}, /* 原始像素列 0..1927 */
    {0x3204, 0x07}, {0x3205, 0x87},
    {0x3202, 0x00}, {0x3203, 0x00}, /* 原始像素行 0..1087 */
    {0x3206, 0x04}, {0x3207, 0x3f},
    {0x3208, 0x05}, {0x3209, 0xa0}, /* 输出 1440 × 540 RAW10 */
    {0x320a, 0x02}, {0x320b, 0x1c},
    {0x3210, 0x00}, {0x3211, 0xf4}, /* 列偏移 244，行偏移 4 */
    {0x3212, 0x00}, {0x3213, 0x04},
    {0x3215, 0x31},                 /* 纵向 2:1 采样。该窗口输出的首行色序为 GR，次行为 BG。 */
    {0x3e01, 0x0d}, {0x3e02, 0xe0}, /* 初始曝光 222 行，约 4.93 ms */
    {0xffff, 0x00},                 /* SC2336 驱动的寄存器表结束标记 */
};

static const esp_cam_sensor_isp_info_t s_preview_isp = {
    .isp_v1_info = {
        .version = SENSOR_ISP_INFO_VERSION_DEFAULT,
        .pclk = 81000000,
        .hts = 1800,
        .vts = 750,
        .tline_ns = 22222,
        .exp_def = 222,
        .gain_def = 0,
        /* 纵向采样改变了首行相位。ISP 按 GRBG 去马赛克，也据此统计白平衡。 */
        .bayer_type = ESP_CAM_SENSOR_BAYER_GRBG,
    },
};

/* 本例只有一个 CSI 模组；传感器借用操作表和预览格式直至关闭。 */
static const esp_cam_sensor_ops_t *s_sc2336_ops;
static esp_cam_sensor_ops_t s_preview_ops;
static esp_cam_sensor_format_t s_preview_format;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void app_main(void)
{
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_init(), TAG, "Initialize BSP");
    wt_bsp_i2c_t i2c = wt_bsp_get_handle(WT_BSP_DEVICE_I2C0);
    wt_bsp_csi_t csi = wt_bsp_get_handle(WT_BSP_DEVICE_CSI);
    wt_bsp_dsi_t dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
    esp_err_t ret;
    ESP_GOTO_ON_FALSE(i2c && csi && dsi, ESP_ERR_NOT_FOUND, cleanup, TAG, "Get I2C, CSI and DSI");

    wt_bsp_dsi_info_t screen;
    ESP_GOTO_ON_ERROR(wt_bsp_dsi_get_info(dsi, &screen), cleanup, TAG, "Read display dimensions");
    ESP_GOTO_ON_FALSE(screen.width == OUTPUT_WIDTH && screen.height == OUTPUT_HEIGHT,
                      ESP_ERR_NOT_SUPPORTED, cleanup, TAG, "Expected a %ux%u display",
                      OUTPUT_WIDTH, OUTPUT_HEIGHT);
    /* P4 ISP 的 YUV420 交替输出 UYY 和 VYY 行，PPA 可直接读取。 */
    const wt_bsp_csi_format_t capture = {
        .width = CAPTURE_WIDTH, .height = CAPTURE_HEIGHT, .pixel_format = V4L2_PIX_FMT_YUV420,
        .bytes_per_line = CAPTURE_STRIDE,
    };
    ESP_GOTO_ON_ERROR(media_csi_open_format(csi, wt_bsp_i2c_get_handle(i2c), &capture, NULL),
                      cleanup, TAG, "Open packed YUV420 CSI capture");

    /* 显示 DMA 以约 60 Hz 扫描，PPA 在三块显示缓冲中借用当前空闲的一块。 */
    const wt_bsp_dsi_open_options_t display = WT_BSP_DSI_ST7102_60HZ_OPTIONS(MEDIA_DSI_FRAME_BUFFERS);
    ESP_GOTO_ON_ERROR(media_dsi_open(&s_display, dsi, &display), cleanup, TAG, "Open display");

    /* 1440 × 540 采样覆盖 1440 × 1080 感光区域。旋转前按两轴分别缩到
     * 640 × 480，可恢复物体比例并将整幅图顺时针旋转后写满竖屏。 */
    const media_ppa_config_t scale = {
        .source_width = CAPTURE_WIDTH, .source_height = CAPTURE_HEIGHT,
        .crop_width = CAPTURE_WIDTH, .crop_height = CAPTURE_HEIGHT,
        .output_width = OUTPUT_WIDTH, .output_height = OUTPUT_HEIGHT,
        .rotation = PPA_SRM_ROTATION_ANGLE_270, .input_color = MEDIA_PPA_YUV420,
        .input_yuv_range = PPA_COLOR_RANGE_FULL, .input_yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601,
        .scratch = s_ppa_scratch, .scratch_size = sizeof(s_ppa_scratch),
        .get_buffer = media_dsi_acquire, .buffer_context = &s_display,
    };
    ESP_GOTO_ON_ERROR(media_ppa_open_resize(&s_ppa, &scale), cleanup, TAG, "Open PPA scaler");
    const wt_pipeline_config_t preview = {
        .source = { .node.context = csi, .next = media_csi_next, .release = media_csi_release },
        .processors = &s_processor,
        .processor_count = 1,
        .sink = { .node.context = &s_display, .consume = media_dsi_consume },
    };
    ESP_GOTO_ON_ERROR(wt_pipeline_init(&s_pipeline, &preview), cleanup, TAG, "Connect CSI to DSI");
    ESP_GOTO_ON_ERROR(wt_bsp_csi_start(csi, s_capture_buffers, sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0])),
                      cleanup, TAG, "Start CSI");
    /* 开流后 ISP 测光才可用。降低目标亮度以保留白板等亮面的细节，曝光和增益仍随光线调整。 */
    ESP_GOTO_ON_ERROR(esp_video_isp_pipeline_set_agc_meter_target_offset(PREVIEW_AE_TARGET_OFFSET),
                      cleanup, TAG, "Set preview auto-exposure target");
    ESP_GOTO_ON_ERROR(wt_pipeline_start(&s_pipeline), cleanup, TAG, "Start preview pipeline");
    ESP_LOGI(TAG, "%s: SC2336 center 1440x1080 at %u FPS -> CSI %ux%u YUV420 -> CW90 -> %ux%u RGB888",
             wt_bsp_board_get_name(wt_bsp_get_board()), CAPTURE_FPS, CAPTURE_WIDTH, CAPTURE_HEIGHT,
             OUTPUT_WIDTH, OUTPUT_HEIGHT);
    ret = show_preview(dsi);

cleanup:
    ESP_LOGE(TAG, "Preview stopped: %s", esp_err_to_name(ret));
    /* 管线先归还尚未释放的采集帧，随后按打开顺序逆序关闭外设。 */
    ESP_RETURN_VOID_ON_ERROR(wt_pipeline_deinit(&s_pipeline), TAG, "Release pipeline");
    ESP_RETURN_VOID_ON_ERROR(media_ppa_close(&s_ppa), TAG, "Close PPA scaler");
    ESP_RETURN_VOID_ON_ERROR(media_dsi_close(&s_display), TAG, "Close display");
    if (csi != NULL) {
        ESP_RETURN_VOID_ON_ERROR(wt_bsp_csi_close(csi), TAG, "Stop and close CSI");
    }
    ESP_RETURN_VOID_ON_ERROR(wt_bsp_deinit(), TAG, "Release BSP");
}

/* ==================== [Static Functions] ================================== */

/* ESP Video 探测成功后立即请求默认格式，随后 ISP 才读取行时间和曝光范围。 */
ESP_CAM_SENSOR_DETECT_FN(preview_sc2336, ESP_CAM_SENSOR_MIPI_CSI, SC2336_SCCB_ADDR)
{
    esp_cam_sensor_device_t *sensor = sc2336_detect(config);
    if (sensor != NULL) {
        s_sc2336_ops = sensor->ops;
        s_preview_ops = *s_sc2336_ops;
        s_preview_ops.set_format = set_preview_format;
        sensor->ops = &s_preview_ops;
    }
    return sensor;
}

static esp_err_t set_preview_format(esp_cam_sensor_device_t *sensor, const esp_cam_sensor_format_t *format)
{
    if (format != NULL) {
        return s_sc2336_ops->set_format(sensor, format);
    }

    /* 原厂默认表先配置 720p60 的 PLL 和 MIPI。预览表沿用其链路参数，
     * 同时向传感器驱动登记 60 FPS 的行时间、曝光初值和帧长。 */
    ESP_RETURN_ON_ERROR(s_sc2336_ops->set_format(sensor, NULL), TAG, "Apply SC2336 720p60 base registers");
    s_preview_format = *sensor->cur_format;
    s_preview_format.name = "SC2336 center 1440x540 RAW10 60fps";
    s_preview_format.width = CAPTURE_WIDTH;
    s_preview_format.height = CAPTURE_HEIGHT;
    s_preview_format.fps = CAPTURE_FPS;
    s_preview_format.regs = s_preview_registers;
    s_preview_format.regs_size = sizeof(s_preview_registers) / sizeof(s_preview_registers[0]);
    s_preview_format.isp_info = &s_preview_isp;
    return s_sc2336_ops->set_format(sensor, &s_preview_format);
}

static esp_err_t show_preview(wt_bsp_dsi_t dsi)
{
    bool backlight_on = false;
    unsigned frames = 0;
    int64_t start = esp_timer_get_time();
    while (true) {
        wt_pipeline_step_result_t result;
        ESP_RETURN_ON_ERROR(wt_pipeline_step(&s_pipeline, &result), TAG, "Present CSI frame");
        if (result == WT_PIPELINE_STEP_OUTPUT) {
            ++frames;
            if (!backlight_on) {
                /* 首帧已完整提交，点亮背光时屏幕上已有取景画面。 */
                ESP_RETURN_ON_ERROR(wt_bsp_dsi_set_brightness(dsi, BACKLIGHT_PERCENT), TAG, "Enable backlight");
                backlight_on = true;
                ESP_LOGI(TAG, "First frame presented");
            }
        }
        const int64_t now = esp_timer_get_time();
        if (now - start >= REPORT_INTERVAL_US) {
            ESP_RETURN_ON_FALSE(frames > 0, ESP_ERR_TIMEOUT, TAG, "No preview frames in 5 seconds");
            ESP_LOGI(TAG, "Presented %u frames, %.2f FPS", frames, frames * 1000000.0 / (now - start));
            frames = 0;
            start = now;
        }
    }
}
