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
    !defined(CONFIG_CAMERA_SC2336_MIPI_DEFAULT_FMT_RAW10_1280X720_50FPS) || \
    !defined(CONFIG_CAMERA_SC2336_MIPI_RAW10_1280X720_60FPS)
#error "CSI to DSI requires P4, I2C, CSI, DSI, ISP, PSRAM and SC2336 RAW10 720p50 (startup) / 720p60. See README.md."
#endif

#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "csi.h"
#include "dsi.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_video_device.h"
#include "esp_video_ioctl.h"
#include "linux/videodev2.h"
#include "ppa.h"
#include "sc2336_types.h"
#include "wt_bsp.h"
#include "wt_bsp_i2c.h"

/* ==================== [Defines] =========================================== */

#define CAPTURE_WIDTH          552U
#define CAPTURE_HEIGHT         368U
#define CAPTURE_FPS            85U
#define CROP_WIDTH             549U
#define CROP_HEIGHT            366U
#define OUTPUT_WIDTH           480U
#define OUTPUT_HEIGHT          640U
#define RGB888_BYTES_PER_PIXEL 3U
#define DMA_ALIGNMENT          128U
#define BACKLIGHT_PERCENT     50
#define REPORT_INTERVAL_US    5000000

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static esp_err_t show_preview(wt_bsp_dsi_t dsi);
static esp_err_t select_capture_mode(void);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "csi_to_dsi";
static wt_pipeline_obj_t s_pipeline;
static media_ppa_t s_ppa;
static media_dsi_t s_display;
static const wt_pipeline_processor_t s_processor = {
    .node.context = &s_ppa,
    .process = media_ppa_process,
};

/* 一块借给管线时，CSI 仍可在另两块之间连续采集，避免错过下一帧。 */
EXT_RAM_BSS_ATTR static uint8_t s_frames[3][CAPTURE_WIDTH * CAPTURE_HEIGHT * RGB888_BYTES_PER_PIXEL]
    __attribute__((aligned(DMA_ALIGNMENT)));
static const wt_bsp_csi_buffer_t s_capture_buffers[] = {
    { .data = s_frames[0], .size = sizeof(s_frames[0]) },
    { .data = s_frames[1], .size = sizeof(s_frames[1]) },
    { .data = s_frames[2], .size = sizeof(s_frames[2]) },
};

/* 官方 720p60 表负责复位、PLL、MIPI PHY 和模拟电路配置。以下只写预览窗口
 * 和帧时序的差异；开流前按顺序提交，不在每帧传输时重设传感器。 */
static const sc2336_reginfo_t s_preview_registers[] = {
    {0x3202, 0x00}, {0x3203, 0xac}, /* 模拟窗口首行 172 */
    {0x3206, 0x03}, {0x3207, 0x93}, /* 末行 915，含上下边界所需的 8 行 */
    {0x3210, 0x01}, {0x3211, 0x7c}, /* 水平读出从居中偏移 380 开始 */
    {0x3215, 0x31},                 /* 纵向 2:1 采样，保留 BGGR 相位 */
    {0x3208, 0x02}, {0x3209, 0x28}, /* 输出 552 × 368 RAW10 */
    {0x320a, 0x01}, {0x320b, 0x70},
    {0x320c, 0x06}, {0x320d, 0x34}, /* HTS = 1588 */
    {0x320e, 0x02}, {0x320f, 0x58}, /* VTS = 600 */
    {0x3e01, 0x13}, {0x3e02, 0x20}, /* 初始曝光 306 行，开流后由 ISP 自动调节 */
    {0xffff, 0x00},                 /* SC2336 驱动的寄存器表结束标记 */
};

static const esp_cam_sensor_isp_info_t s_preview_isp = {
    .isp_v1_info = {
        .version = SENSOR_ISP_INFO_VERSION_DEFAULT,
        .pclk = 81000000,
        .hts = 1588,
        .vts = 600,
        .tline_ns = 19605,
        .exp_def = 306,
        .gain_def = 0,
        .bayer_type = ESP_CAM_SENSOR_BAYER_BGGR,
    },
};

/* esp_cam_sensor 在整个采集周期持有自定义格式的地址。 */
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
    ESP_GOTO_ON_ERROR(wt_bsp_csi_open(csi, wt_bsp_i2c_get_handle(i2c)), cleanup, TAG, "Open SC2336");
    ESP_GOTO_ON_ERROR(select_capture_mode(), cleanup, TAG, "Set SC2336 capture mode");
    /* SC2336 以 RAW10 传给 ISP；PPA 和面板使用相同的紧密排列 RGB888。 */
    ESP_GOTO_ON_ERROR(wt_bsp_csi_set_pixel_format(csi, V4L2_PIX_FMT_RGB24), cleanup, TAG, "Set ISP RGB888");
    wt_bsp_csi_format_t format;
    ESP_GOTO_ON_ERROR(wt_bsp_csi_get_format(csi, &format), cleanup, TAG, "Get CSI format");
    ESP_GOTO_ON_FALSE(format.width == CAPTURE_WIDTH && format.height == CAPTURE_HEIGHT &&
                      format.pixel_format == V4L2_PIX_FMT_RGB24 &&
                      (format.bytes_per_line == 0 || format.bytes_per_line == CAPTURE_WIDTH * RGB888_BYTES_PER_PIXEL),
                      ESP_ERR_NOT_SUPPORTED, cleanup, TAG, "Expected packed %ux%u RGB888",
                      CAPTURE_WIDTH, CAPTURE_HEIGHT);

    /* 显示 DMA 以约 120 Hz 扫描，PPA 在三块显示缓冲中借用当前空闲的一块。 */
    const wt_bsp_dsi_open_options_t display = WT_BSP_DSI_ST7102_120HZ_OPTIONS(MEDIA_DSI_FRAME_BUFFERS);
    ESP_GOTO_ON_ERROR(media_dsi_open(&s_display, dsi, &display), cleanup, TAG, "Open display");

    /* 传感器纵向 2:1 采样，一行覆盖两个感光行。纵向使用两倍的缩放系数还原物体比例。 */
    const media_ppa_config_t scale = {
        .source_width = CAPTURE_WIDTH, .source_height = CAPTURE_HEIGHT,
        .crop_x = (CAPTURE_WIDTH - CROP_WIDTH) / 2U, .crop_y = (CAPTURE_HEIGHT - CROP_HEIGHT) / 2U,
        .crop_width = CROP_WIDTH, .crop_height = CROP_HEIGHT,
        .output_width = OUTPUT_WIDTH, .output_height = OUTPUT_HEIGHT,
        .scale_x_16ths = 14, .scale_y_16ths = 28,
        .get_buffer = media_dsi_acquire, .buffer_context = &s_display,
    };
    ESP_GOTO_ON_ERROR(media_ppa_open(&s_ppa, &scale), cleanup, TAG, "Open PPA scaler");
    const wt_pipeline_config_t preview = {
        .source = { .node.context = csi, .next = media_csi_next, .release = media_csi_release },
        .processors = &s_processor,
        .processor_count = 1,
        .sink = { .node.context = &s_display, .consume = media_dsi_consume },
    };
    ESP_GOTO_ON_ERROR(wt_pipeline_init(&s_pipeline, &preview), cleanup, TAG, "Connect CSI to DSI");
    ESP_GOTO_ON_ERROR(wt_bsp_csi_start(csi, s_capture_buffers, sizeof(s_capture_buffers) / sizeof(s_capture_buffers[0])),
                      cleanup, TAG, "Start CSI");
    ESP_GOTO_ON_ERROR(wt_pipeline_start(&s_pipeline), cleanup, TAG, "Start preview pipeline");
    ESP_LOGI(TAG, "%s: SC2336 %u FPS -> CSI %ux%u RGB888 -> PPA center %ux%u -> %ux%u RGB888 -> ST7102",
             wt_bsp_board_get_name(wt_bsp_get_board()), CAPTURE_FPS, CAPTURE_WIDTH, CAPTURE_HEIGHT,
             CROP_WIDTH, CROP_HEIGHT, OUTPUT_WIDTH, OUTPUT_HEIGHT);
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

static esp_err_t select_capture_mode(void)
{
    int fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
    ESP_RETURN_ON_FALSE(fd >= 0, ESP_FAIL, TAG, "Open CSI for sensor setup");
    esp_err_t ret = ESP_OK;
    struct v4l2_sensor_format_enum base = {0};

    /* BSP 打开设备时以 720p50 接受 ISP 初始的 894 行曝光。采集仍未启动，
     * 在此加载官方 RAW10 720p60 底表，再应用预览时序并更新 ISP 曝光范围。 */
    do {
        ESP_GOTO_ON_FALSE(ioctl(fd, VIDIOC_ENUM_SENSOR_FMT, &base) == 0,
                          ESP_ERR_NOT_SUPPORTED, done, TAG, "SC2336 RAW10 720p60 base mode unavailable");
        ++base.index;
    } while (base.format.format != ESP_CAM_SENSOR_PIXFORMAT_RAW10 || base.format.width != 1280 ||
             base.format.height != 720 || base.format.fps != 60);
    ESP_GOTO_ON_FALSE(ioctl(fd, VIDIOC_S_SENSOR_FMT, &base.format) == 0,
                      ESP_FAIL, done, TAG, "Apply SC2336 base registers");

    s_preview_format = base.format;
    s_preview_format.name = "SC2336 552x368 RAW10 85fps";
    s_preview_format.width = CAPTURE_WIDTH;
    s_preview_format.height = CAPTURE_HEIGHT;
    s_preview_format.fps = CAPTURE_FPS;
    s_preview_format.regs = s_preview_registers;
    s_preview_format.regs_size = sizeof(s_preview_registers) / sizeof(s_preview_registers[0]);
    s_preview_format.isp_info = &s_preview_isp;
    ESP_GOTO_ON_FALSE(ioctl(fd, VIDIOC_S_SENSOR_FMT, &s_preview_format) == 0,
                      ESP_FAIL, done, TAG, "Apply SC2336 preview window and timing");
done:
    ESP_RETURN_ON_FALSE(close(fd) == 0, ESP_FAIL, TAG, "Close sensor controls");
    return ret;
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
