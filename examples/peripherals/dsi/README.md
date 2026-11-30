| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI DSI 外设示例

本示例通过 BSP 在 ST7102 屏幕上显示六条静态竖直彩条。应用用 `WT_BSP_DEVICE_DSI` 获取句柄，再用 `wt_bsp_dsi_open()` 按默认设置打开屏幕。填好一行 RGB888 像素后，反复用 `wt_bsp_dsi_draw_bitmap()` 把这一行复制到帧缓冲，画完整屏后将背光设置为 50%。 [示例源码](main/dsi.c) · [DSI 刷屏性能测试](../../benchmark/dsi/README.md)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 接配套屏幕时使用异向排线（两端金属触点在相反面）。WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。用错排线或插反后上电，可能烧毁硬件。确认排线类型和电源、地线方向后再上电。** [厂商 FPC 风险说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61 接线示意](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的任一板卡、与该板接口配套的 480 × 640 ST7102 MIPI DSI 屏幕模组，以及一根 USB 数据线。断电后确认排线方向，将模组接到板卡的 MIPI DSI 接口并按模组要求供电。烧录和查看串口日志使用板卡的 FUSB USB Serial/JTAG 接口。

三款板卡都使用芯片的专用 DSI 数据通道。背光控制为 GPIO26，高电平有效。面板复位为 GPIO27，低电平有效。GPIO26 接模组的背光控制输入，屏幕和背光由模组供电电路供电。

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。运行 `idf.py set-board` 后，按提示输入实际板卡的编号。工程默认选用 WT9932P4X-TINY，并启用 `CONFIG_WT_BSP_ENABLE_DSI` 和 `CONFIG_SPIRAM`。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/peripherals/dsi
idf.py set-board
```

默认像素时钟为 24 MHz，ESP-IDF 从 PSRAM 分配一块 480 × 640 的 RGB888 帧缓冲。应用用一个 1,440 字节的静态画线缓冲区，按 B、G、R 字节顺序存放像素。默认 CPU 复制路径在 `wt_bsp_dsi_draw_bitmap()` 返回时已将该行复制到帧缓冲，因此每行可复用同一份像素数据。

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 示例输出

屏幕从左到右显示红、黄、绿、青、蓝、品红六条彩条。串口先报告板卡名称，绘制结束后报告画面尺寸与像素格式。

以下是 WT9932P4C61-TINY 的仿真串口日志节选。

```log
I (282) dsi: BSP ready on WT9932P4C61-TINY
I (572) dsi: Displaying color bars at 480 x 640 RGB888
```

## 本地仿真

按所选板卡的参数启动 `esp-emu` v1.2.0，并在启动命令末尾加上 `--cosim-tcp 127.0.0.1:5595`。在另一终端运行同版本的 DSI 查看工具，查看输出的 `dsi.png`。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数) · [DSI 查看工具](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

```sh
python3 /path/to/esp-emulator/tools/cosim-tcp-dsi-view.py 5595 --out dsi.png
```

## 故障排查

- 烧录或监视器连接失败时，检查板卡型号、USB 数据线和 `PORT`，确认连接的是 FUSB。
- 构建报错提示需要 `CONFIG_WT_BSP_ENABLE_DSI` 时，先核对文首 `Supported Targets` 表。确认板卡受支持后，在 `idf.py menuconfig` 的 `Component config → WT BSP` 中启用 `Enable MIPI DSI display`，再重新构建。
- 面板初始化提示帧缓冲区分配失败时，检查 `CONFIG_SPIRAM=y` 和启动日志中的 PSRAM 初始化结果。
- 串口报告已显示彩条但屏幕无图像时，断电后检查模组供电、排线方向和插接状态，确认使用的是配套 ST7102 屏幕。
