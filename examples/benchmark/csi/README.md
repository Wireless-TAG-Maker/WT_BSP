| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI CSI 采集性能测试

本示例测量 SC2336 摄像头经 MIPI CSI 和 ISP 捕获图像的帧率。传感器以双通道 MIPI CSI-2 发送 RAW8，依次使用 1280 × 720 和 1920 × 1080 两个 30 FPS 档位。每种分辨率下，ISP 依次直接输出 RGB565、RGB888 和打包的 YUV422（UYVY）。应用使用两块静态 PSRAM 缓冲接收，检查每帧的长度后立即归还缓冲。 [示例源码](main/csi_benchmark.c)

## 如何使用本示例

### 硬件准备

准备上表中的任一板卡、与板卡配套的 SC2336 MIPI CSI 摄像头和一根 USB 数据线。断电后将摄像头排线接到板卡的 MIPI CSI 接口，确认排线方向和插接状态，再接通电源。烧录和查看串口日志使用 FUSB USB Serial/JTAG 接口。

启用 BSP 的 CSI 后，`wt_bsp_init()` 通过 `CSI_POWER` 将 GPIO0 拉高并等待至少 100 ms，再创建共享的 I²C0。应用打开 CSI 并完成测量，随后归还帧、停止采集并关闭 CSI。`wt_bsp_deinit()` 释放 I²C0 后再释放 `CSI_POWER`。 [板卡配置示例](../../../components/wt_bsp/boards/WT9932P4C61-TINY/board.json)

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例并选择实际板卡。工程默认启用 BSP 的 I²C 和 CSI、ESP Video 的 MIPI CSI 和 ISP，以及用于静态帧缓冲的 PSRAM。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/benchmark/csi
idf.py set-board
```

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 测量结果

每种组合都在归还第一帧后开始计时，持续采集至少 5 秒，最后以完成的帧数除以实际用时。串口逐项显示像素格式、实际分辨率和平均 FPS。一次运行共测量六种组合，约需 30 秒。

### WT9932P4C61-TINY 实板结果

使用配套 SC2336 模组，通过 CSI 和 ISP 直接采集到 PSRAM。以下帧率按应用实际收到的帧计算。

| 传感器档位 | RGB565 | RGB888 | YUV422（UYVY） |
| --- | ---: | ---: | ---: |
| 1280 × 720，RAW8，30 FPS | 30.00 FPS | 30.00 FPS | 30.00 FPS |
| 1280 × 720，RAW10，60 FPS | **60.00 FPS** | **60.00 FPS** | **60.00 FPS** |
| 1920 × 1080，RAW8，30 FPS | 30.00 FPS | 30.00 FPS | 30.00 FPS |

本示例默认运行两个 RAW8 档位。720p60 使用临时测速固件，选择乐鑫驱动的 RAW10 60 FPS 档位，开流前将曝光从默认的 894 行限制到该档位允许的 744 行，每种格式连续采集 10 秒。1080p 实测达到 SC2336 的额定 30 FPS。 [乐鑫 SC2336 驱动档位](https://github.com/espressif/esp-video-components/blob/master/esp_cam_sensor/sensors/sc2336/Kconfig.sc2336) · [思特威 SC2336 规格](https://smartsens.oss-cn-beijing.aliyuncs.com/web/products/SC2336_V2.0.pdf)

以下是 720p60 的实板串口日志节选。

```log
I (11132) csi_benchmark: 1280x720 RGB565, 60.00 FPS
I (21199) csi_benchmark: 1280x720 RGB888, 60.00 FPS
I (31265) csi_benchmark: 1280x720 YUV422 (UYVY), 60.00 FPS
```

## 本地仿真

按所选板卡的参数启动 `esp-emu` v1.2.0，在启动命令末尾加上 `--csi-sensor sc2336@0x30 --csi-fps 30`。仿真使用模拟器生成的测试图案，可通过串口检查传感器探测和六项采集结果。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

以下是 WT9932P4C61-TINY 的仿真串口日志节选。

```log
I (5510) csi_benchmark: 1280x720 RGB565, 30.00 FPS
I (10577) csi_benchmark: 1280x720 RGB888, 30.00 FPS
I (15644) csi_benchmark: 1280x720 YUV422 (UYVY), 30.00 FPS
I (20713) csi_benchmark: 1920x1080 RGB565, 30.00 FPS
I (25780) csi_benchmark: 1920x1080 RGB888, 30.00 FPS
I (30847) csi_benchmark: 1920x1080 YUV422 (UYVY), 30.00 FPS
```

## 故障排查

- 构建报错时，核对文首 `Supported Targets` 表及 `sdkconfig.defaults` 中的 I²C、CSI、ISP、SC2336 720p30/1080p30 和 PSRAM 设置。
- 无法探测摄像头或采集超时时，断电后检查模组供电、排线方向和插接状态，并确认使用配套 SC2336 模组。
