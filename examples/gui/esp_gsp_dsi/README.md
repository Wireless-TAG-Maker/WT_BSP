| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# ESP-GSP 背光滑条

在 480 × 640 的 ST7102 屏幕上，用一根手指拖动滑条，将实际背光调到 10%～100%。每次上电从 50% 开始。示例用 JSON 描述控件，展示如何把 ESP-GSP 的界面事件接到 BSP 的硬件接口。 [滑条场景](scenes/brightness.json) · [应用源码](main/esp_gsp_dsi.c)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 接配套屏幕时使用异向排线（两端金属触点在相反面）。WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。用错排线或插反后上电，可能烧毁硬件。确认排线类型和电源、地线方向后再上电。** [厂商排线说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61 接线示意](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的一块开发板、带 ST7123 触摸的 ST7102 屏幕和 USB 数据线。接好屏幕后，将开发板的 FUSB 口接到电脑。

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，首次构建前安装官方工具管理器。选择板卡或构建时，组件会使用匹配的 GSPC 将场景编译为资源包，并将它链接进固件。工程使用 ESP-GSP 1.10.4 和 GSPC 0.11.3。 [官方工具安装说明](https://github.com/espressif/esp-gsp/blob/master/docs/en/getting-started.md)

```sh
python -m pip install esp-gsp-tools
cd examples/gui/esp_gsp_dsi
idf.py set-board
```

按提示选择实际板卡。工程默认启用 DSI、板载 I²C、触摸和 PSRAM。若 WT9932P4C61-TINY 同时接有摄像头，请在 `idf.py menuconfig` 的 `Component config → WT BSP` 下启用 `Enable MIPI CSI camera`。这会在初始化共享 I²C0 前给摄像头模组上电并等待 100 ms，确保 ST7123 能正常通信。 [共享总线和上电时序](../../peripherals/touch_draw/README.md#wt9932p4c61-tiny-同接摄像头和触摸屏)

### 构建与烧录

```sh
idf.py build
idf.py -p PORT flash monitor
```

将 `PORT` 替换为 FUSB 对应的串口。按 `Ctrl+]` 退出监视器。

## 示例输出

屏幕中央显示水平滑条。向左滑动会调低背光，向右滑动会调高背光。最低亮度保留在 10%，方便继续看清滑条。串口显示传给背光驱动的百分比。

以下为 WT9932P4C61-TINY 同时连接屏幕和摄像头时的实机启动日志节选。

```log
I (1300) st7102: LCD ID: 80 A0 FB
I (1459) ST7123: Firmware version: 1(1.71.1.5), Max.X: 480, Max.Y: 640, Max.Touchs: 5
I (1475) esp_gsp_dsi: Brightness 50% on WT9932P4C61-TINY
```

## 界面如何连接到硬件

1. 在 `scenes/brightness.json` 中设置滑条的位置、取值范围和 `value` 事件。构建时，`gsp_add_bundle()` 将场景编译为 RGB888 资源，并生成带名称的 C 事件判断接口。 [场景](scenes/brightness.json) · [构建文件](main/CMakeLists.txt)
2. 应用打开 DSI 显示和 ST7123 触摸，将从 BSP 借用的面板、触摸句柄交给 `esp_gsp_esp_lcd_start()`。屏幕以约 53.33 MHz 像素时钟、119.97 Hz 理论扫描率工作。ESP-GSP 在三块 RGB888 帧缓冲间轮换，仅在页面内容变化时提交绘制。 [屏幕时序实测](../../benchmark/dsi/README.md) · [ESP-GSP 显示接口](https://github.com/espressif/esp-gsp/blob/master/docs/en/guide/display.md)
3. ESP-GSP 把变化后的整数百分比放在事件的 `arg` 中。回调识别 `set_brightness` 事件后，把该值传给 `wt_bsp_dsi_set_brightness()`，由 BSP 输出背光 PWM。 [事件回调](main/esp_gsp_dsi.c)

工程的 FreeRTOS 节拍设为 1 kHz。ESP-GSP 每 8 ms 轮询一次空闲触摸，在拖动时也以 8 ms 的活动周期处理界面。这给界面每秒 125 次处理机会，实际更新率由内容发生变化的显示帧数决定。 [工程配置](sdkconfig.defaults) · [ESP-GSP 调度参数](https://github.com/espressif/esp-gsp/blob/master/docs/en/reference/configuration-options.md)

## WT9932P4C61-TINY 实测

在 400 MHz CPU、200 MHz PSRAM 和三块 RGB888 帧缓冲的配置下，用 ESP-GSP 1.10.4 的官方场景生成器生成 480 × 640 竖屏布局。测试保留官方 58 个场景和各自的运行时长，先预热一轮，再测完整的一轮。下表的渲染提交按官方帧数除以实耗时间计算，面板换页和扫描按显示 DMA 的完整时间窗口计算。 [官方硬件 benchmark](https://github.com/espressif/esp-gsp/tree/9e5125f649c472091c33e743342217e0889b8824/examples/performance/benchmark)

| 工作负载 | 渲染提交 | 实际面板换页 | 面板扫描 | 双核平均 CPU 占用 |
| --- | ---: | ---: | ---: | ---: |
| 官方 58 场景，持续全屏重绘 | 88.3 FPS | 85.10 次/秒 | 119.97 Hz | 51.09% |
| 官方 58 场景，按内容变化重绘 | 61.4 FPS | 60.66 次/秒 | 119.97 Hz | 26.96% |

持续全屏重绘会主动改变背景，用来测试渲染压力。按内容变化重绘时，静止区域可以沿用上一帧，提交次数和 CPU 占用都随场景的更新需求下降。本示例拖动滑条时使用按需重绘。

另用硬件 VSYNC 驱动一个 48 × 48 像素白块横向移动。每次扫描读取 DMA 已选帧缓冲的第 320 行，检查白块左边缘位置。稳定运行的 **5.000881 秒内，600 次扫描、600 次换页、600 次白块位置变化，实际内容更新为 119.98 FPS**。相同时序下，官方全屏重绘的 `render storm` 复杂场景平均为 27.0 FPS，单帧绘制约 35.2 ms。

## 本地仿真

滑条场景只用几何控件。另跑官方性能测试的 JPEG 场景时，本地 esp-emu v1.2.0 和 v1.3.0 会报告 `jpeg.decoder` 扫描头解析错误。上表两轮数据均取自 P4C61-TINY 实板，实板跑完所有 58 个场景时没有这条错误。

使用选板后的固件、对应虚拟 eFuse 和 DSI 查看器启动 `esp-emu`。ST7123 位于 I²C0，7 位地址为 `0x55`，SCL 为 GPIO8，SDA 为 GPIO7。界面启动后，通过 I²C 协同仿真送入“按下、移动、抬起”序列。向滑条上 `(105, 320)` 和 `(390, 320)` 两点移动时，串口依次报告 22% 和 93%，画面中白色滑块随之移动。WT9932P4C61-TINY 和 WT9932P4X-TINY 的 v3.1 仿真均可观察到这组结果。 [P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数) · [DSI 查看器](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

## 故障排查

- 如果构建时找不到 GSPC，请确认已在当前 ESP-IDF Python 环境中安装 `esp-gsp-tools`，并检查首次下载工具时的网络连接。离线环境可将 `GSPC_EXECUTABLE` 指向本机已安装的 0.11.3 可执行文件。 [GSPC 版本与工具下载](https://github.com/espressif/esp-gsp/blob/master/docs/en/reference/compatibility.md)
- 如果出现要求 DSI、I²C、触摸和 PSRAM 的编译错误，请按文首表格重新选板，核对示例默认配置。屏幕点亮但滑条没有响应时，检查 ST7123 的上电日志，以及同时连接摄像头时的板级供电选项。
- 如果出现 `Wait for touch`，请检查随后打印的错误名。遇到 `ESP_ERR_NOT_FOUND` 时，应用每隔 50 ms 重试地址应答，最多额外检查 20 次。持续无应答时，请检查屏幕供电、排线方向和摄像头连接。超时等其他总线错误会直接报告。
- WT9932P4-TINY 的 v1.0 仿真可进入 ESP-GSP，但 esp-emu v1.2.0 和 v1.3.0 会在官方预 v3 库的 `esp.vld.128.ip` 指令处报告 `Illegal instruction`。构建时请保留初代板选板预设，以便 ESP-GSP 链接匹配芯片版本的库。 [P4 芯片版本与 GSP 库选择](https://github.com/espressif/esp-gsp/blob/master/docs/en/guide/display.md)
