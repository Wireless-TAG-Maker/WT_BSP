| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI DSI 刷屏性能测试

本示例测量 ST7102 屏幕的扫描帧率和整屏换帧速度。应用通过 `WT_BSP_DEVICE_DSI` 打开面板，由 ESP-IDF 在 PSRAM 中分配三块全屏帧缓冲。预先按 B、G、R 字节顺序填好整屏红、绿、蓝像素，再按帧完成事件循环切换。示例向面板发送 50% 的亮度设定值，连续刷屏 5 秒后打印分辨率和帧率，最后显示静态竖直彩条。 [示例源码](main/dsi_benchmark.c) · [DSI 外设示例](../../peripherals/dsi/README.md)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 接配套屏幕时使用异向排线（两端金属触点在相反面）。WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。用错排线或插反后上电，可能烧毁硬件。确认排线类型和电源、地线方向后再上电。** [厂商 FPC 风险说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61 接线示意](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的任一板卡、与该板接口配套的 480 × 640 ST7102 MIPI DSI 屏幕模组，以及一根 USB 数据线。断电后确认排线方向，将模组接到板卡的 MIPI DSI 接口并按模组要求供电。烧录和查看串口日志使用板卡的 FUSB USB Serial/JTAG 接口。

J1 排线没有独立的背光 PWM 或屏幕复位引脚。BSP 通过 DSI 命令软复位 ST7102，并将亮度设定值发送给面板。本次实测的 P4C61-TINY 配套屏接受了亮度命令，拖动 GUI 滑条时整屏背光没有可见变化。 [DSI 接线与亮度控制](../../peripherals/dsi/README.md#板卡接线与亮度控制)

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。运行 `idf.py set-board` 后，按提示输入实际板卡的编号。工程默认选用 WT9932P4X-TINY，并启用 `CONFIG_WT_BSP_ENABLE_DSI` 和 `CONFIG_SPIRAM`。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/benchmark/dsi
idf.py set-board
```

### 固定显示参数

配套 ST7102 的厂商推荐扫描率为 **60 Hz**。本示例使用 `WT_BSP_DSI_ST7102_120HZ_OPTIONS(3)`，以约 **120 Hz** 对三缓冲整屏换帧做压力测试。GUI 的官方 benchmark 模式也使用 120 Hz 测量渲染性能。BSP 默认打开面板时使用 60 Hz，彩条、画板和常规 GUI 界面使用这一时序。

| 项目 | 配置 |
| --- | --- |
| 面板和像素格式 | ST7102，480 × 640，RGB888（24 位/像素） |
| DPI 像素时钟 | 160 MHz PLL 三分频，约 53.33 MHz |
| 水平时序 | 有效 480，前肩 40，同步 2，后肩 40，共 562 个像素时钟 |
| 垂直时序 | 有效 640，前肩 139，同步 2，后肩 10，共 791 行 |
| DSI 数据通道 | 2 条，每条 1000 Mbps |
| PSRAM 时钟 | 200 MHz（ESP-IDF 默认） |
| 帧缓冲 | 3 块，每块 921,600 字节，由 ESP-IDF 从 PSRAM 分配 |
| 刷屏时间 | 5 秒 |

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 示例输出

串口在刷屏结束后报告画面尺寸、像素格式、实际计时和两项平均帧率。

- `scan` 统计扫描周期。WT9932P4C61-TINY 和 WT9932P4X-TINY 使用 VSYNC，WT9932P4-TINY 使用 ESP-IDF 的 DMA 帧完成估算。
- `completed swaps` 统计在帧完成事件后确认发送完毕的纯色画面切换。这个值会随任务调度和帧缓冲提交耗时变化。

帧率为事件总数除以实际计时秒数。按含消隐的总时序计算，理论扫描频率为 `160,000,000 ÷ (3 × 562 × 791) ≈ 119.974 Hz`。 [ESP-IDF 帧完成和 VSYNC 接口](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32p4/migration-guides/release-6.x/6.1/peripherals.html#lcd)

### WT9932P4C61-TINY 120 Hz 实屏结果

2026 年 12 月 3 日，WT9932P4C61-TINY 接配套 ST7102，PSRAM 工作在 200 MHz。5.002 秒内收到 600 次 VSYNC，平均扫描率为 **119.94 Hz**。三块预填充的纯色帧缓冲完成 600 次整屏切换，平均 **119.94 FPS**。

```log
I (6564) dsi: 480 x 640 RGB888 in 5.002 s, scan 119.94 FPS (600 frames, VSYNC), completed swaps 119.94 FPS (600 frames)
```

### 60 Hz 常规时序对照

在同一测速程序中改用 `WT_BSP_DSI_ST7102_60HZ_OPTIONS(3)`，像素时钟为 160 MHz PLL 六分频（约 26.67 MHz），总时序仍为 562 × 791，理论扫描率为 59.987 Hz。

WT9932P4C61-TINY 接配套 ST7102，PSRAM 工作在 200 MHz。5.005 秒内收到 300 次 VSYNC，平均扫描率为 **59.94 Hz**。三块预填充的纯色帧缓冲完成 299 次整屏切换，平均 **59.74 FPS**。以每帧 921,600 字节计算，扫描有效像素的数据量约为 55.2 MB/s。

```log
I (6584) dsi: 480 x 640 RGB888 in 5.005 s, scan 59.94 FPS (300 frames, VSYNC), completed swaps 59.74 FPS (299 frames)
```

## 本地仿真

按所选板卡的参数启动 `esp-emu` v1.2.0，并在启动命令末尾加上 `--cosim-tcp 127.0.0.1:5595`。在另一终端运行同版本的 DSI 查看工具，查看输出的 `dsi.png`。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数) · [DSI 查看工具](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

```sh
python3 /path/to/esp-emulator/tools/cosim-tcp-dsi-view.py 5595 --out dsi.png
```

三个采用 120 Hz 时序的 ESP-IDF v6.1 固件均完成 5 秒刷屏并显示六色彩条。下表为 `esp-emu` v1.2.0 的事件计数结果。

| 仿真板卡 | 扫描事件 | 扫描 FPS | 完成换帧 FPS |
| --- | --- | ---: | ---: |
| WT9932P4-TINY | DMA 帧完成估算 | 120.12 | 119.72 |
| WT9932P4C61-TINY | VSYNC | 120.10 | 119.70 |
| WT9932P4X-TINY | VSYNC | 120.10 | 119.70 |

## 故障排查

- 烧录或监视器连接失败时，检查板卡型号、USB 数据线和 `PORT`，确认连接的是 FUSB。
- 构建报错提示需要 `CONFIG_WT_BSP_ENABLE_DSI` 时，先核对文首 `Supported Targets` 表。确认板卡受支持后，在 `idf.py menuconfig` 的 `Component config → WT BSP` 中启用 `Enable MIPI DSI display`，再重新构建。
- 面板初始化提示帧缓冲区分配失败时，检查 `CONFIG_SPIRAM=y` 和启动日志中的 PSRAM 初始化结果。
- 串口报告刷屏结束但屏幕无图像时，断电后检查模组供电、排线方向和插接状态，确认使用的是配套 ST7102 屏幕。
