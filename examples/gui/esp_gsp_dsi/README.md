| Supported Targets | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ---------------- | -------------- |

# ESP-GSP 背光滑条

在 480 × 640 的 ST7102 屏幕上拖动滑条，可向面板发送 10%～100% 的亮度设定值。滑条上电时从 50% 开始。示例用 JSON 描述控件，展示如何把 ESP-GSP 的界面事件接到 BSP 的硬件接口。 [滑条场景](scenes/brightness.json) · [应用源码](main/esp_gsp_dsi.c)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 接配套屏幕时使用异向排线（两端金属触点在相反面）。WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。用错排线或插反后上电，可能烧毁硬件。确认排线类型和电源、地线方向后再上电。** [厂商排线说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61 接线示意](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的一块开发板、带 ST7123 触摸的 ST7102 屏幕和 USB 数据线。接好屏幕后，将开发板的 FUSB 口接到电脑。

J1 排线没有独立的背光 PWM 或屏幕复位引脚。BSP 通过 DSI 命令软复位 ST7102，并将亮度设定值发送给面板。本次实测的 P4C61-TINY 配套屏接受了亮度命令，拖动 GUI 滑条时整屏背光没有可见变化。 [DSI 接线与亮度控制](../../peripherals/dsi/README.md#板卡接线与亮度控制)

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

屏幕中央显示水平滑条。拖到最左端和最右端分别向面板发送 10% 和 100% 的亮度设定值，串口显示对应百分比。观察滑条以外同一处背景，可判断所接模组的背光是否随之变化。

以下摘自 WT9932P4C61-TINY 同接屏幕和摄像头的 60 Hz 实机日志。滑条以 50% 启动，触摸操作后串口记录到 78% 和 33% 等设定值。

```log
I (893) st7102: LCD ID: 80 A0 FB
I (1205) esp_gsp_dsi: Brightness 50% on WT9932P4C61-TINY
I (4804) esp_gsp_dsi: Brightness 78%
I (5076) esp_gsp_dsi: Brightness 33%
```

## 界面如何连接到硬件

1. 在 `scenes/brightness.json` 中设置滑条的位置、取值范围和 `value` 事件。构建时，`gsp_add_bundle()` 将场景编译为 RGB888 资源，并生成带名称的 C 事件判断接口。 [场景](scenes/brightness.json) · [构建文件](main/CMakeLists.txt)
2. 应用打开 DSI 显示和 ST7123 触摸，将从 BSP 借用的面板、触摸句柄交给 `esp_gsp_esp_lcd_start()`。屏幕以约 26.67 MHz 像素时钟、59.99 Hz 理论扫描率工作。ESP-GSP 在三块 RGB888 帧缓冲间轮换，仅在页面内容变化时提交绘制。 [屏幕时序实测](../../benchmark/dsi/README.md) · [ESP-GSP 显示接口](https://github.com/espressif/esp-gsp/blob/master/docs/en/guide/display.md)
3. ESP-GSP 把变化后的整数百分比放在事件的 `arg` 中。回调识别 `set_brightness` 事件后，把该值传给 `wt_bsp_dsi_set_brightness()`，由 BSP 通过 DSI 发送给 ST7102。 [事件回调](main/esp_gsp_dsi.c)

配套屏通过 I²C 轮询触摸。页面静止时，ESP-GSP 每 32 ms 探测一次 ST7123，手指按下后，拖动、动画和惯性滚动使用 16 ms 活动周期。这样可以减少静止时的总线访问，代价是首次触摸可能需要等待一个空闲采样周期。屏幕持续以约 60 Hz 扫描，内容有变化时才需要渲染和换页。工程启用 `-O2` 性能编译，ESP-GSP 核心使用官方预编译库。 [工程配置](sdkconfig.defaults) · [ESP-GSP 调度参数](https://github.com/espressif/esp-gsp/blob/master/docs/en/reference/configuration-options.md)

烧录或按复位键可能打断一次触摸读取，让仍在供电的 ST7123 拉低 SDA。启动时，示例从 BSP 查询 I²C 引脚和触摸地址。SCL 为低时等待释放，SCL 为高且 SDA 为低时调用 ESP-IDF 的总线清除接口，最多清除三次。两线恢复空闲后，先探测触摸地址，收到应答再等待 20 ms，确认总线仍空闲后打开驱动。驱动会再次探测并读取固件版本，随后才启动 GUI。 [触摸启动流程](main/esp_gsp_dsi.c)

## WT9932P4C61-TINY 实测

### 60 Hz 滑条拖动

在 WT9932P4C61-TINY 配套实屏上，面板按 60 Hz 扫描，滑条使用 16 ms 活动周期。诊断固件在读取 ST7123 后重放同一条左右往返手势，显示 DMA 每次选中帧缓冲时比较滑条中央一行的像素。三轮持续拖动共 15.027 秒，面板扫描 900 次，滑条画面变化 450 次，可见更新率为 **29.95 次/秒**。另有三轮各 4 秒的空闲窗口，共读取触摸 375 次，画面保持静止。

### 官方渲染场景

本仓库的亮度滑条固定使用厂家推荐的 60 Hz。复现压力跑分时，进入上游 ESP-GSP 的 `examples/performance/benchmark` 工程，把 WT_BSP 加到组件搜索路径并选择 WT9932P4C61-TINY。在该工程的 MIPI 显示初始化入口 `hw_lcd_init_mipi()` 中，调用 `wt_bsp_init()` 后使用以下选项打开面板，再把原生面板句柄交给 GSP 的 MIPI DSI 显示端。这个测试档以约 120 Hz 扫描，使用三块 RGB888 帧缓冲。 [上游独立工程与构建说明](https://github.com/espressif/esp-gsp/tree/9e5125f649c472091c33e743342217e0889b8824/examples/performance/benchmark) · [BSP 时序预设](../../../components/wt_bsp/features/wt_bsp_dsi/include/wt_bsp_dsi.h)

```c
wt_bsp_dsi_t dsi = wt_bsp_get_handle(WT_BSP_DEVICE_DSI);
const wt_bsp_dsi_open_options_t options = WT_BSP_DSI_ST7102_120HZ_OPTIONS(3);
ESP_RETURN_ON_ERROR(wt_bsp_dsi_open_with_options(dsi, &options), "benchmark", "Open ST7102");
esp_lcd_panel_handle_t panel = wt_bsp_dsi_get_panel(dsi);
```

在该上游工程中设置 `CONFIG_WT_BSP_ENABLE_DSI=y`、`CONFIG_ESP_GSP_ACTIVE_TICK_MS=8`，将场景和目标面板设为 480 × 640、RGB888。CPU 使用 400 MHz、PSRAM 使用 200 MHz。原生按需重绘的测量使用 CMake 选项 `-DGSP_BENCH_RGB888=ON -DGSP_BENCH_FULL_REPAINT=OFF`。先预热一轮，再统计下一轮的 58 个场景。渲染吞吐取自官方报表，换页次数取自显示 DMA 在相邻扫描中选用不同帧缓冲的次数。

2026-12-03，WT9932P4C61-TINY 实板在上述配置下完成全部 58 个场景，其中包含 10 项转场，上游工具通过了日志校验。固件在 298.163 秒内提交 18,322 帧，渲染吞吐为 **61.4 FPS**，双核平均 CPU 占用为 **27.06%**。计分阶段的 148 个完整双秒窗口内，显示 DMA 扫描 35,512 次、切换帧缓冲 17,967 次，分别为 **119.97 Hz** 和 **60.70 次/秒**。

## 本地仿真

使用选板后的固件、对应虚拟 eFuse 和 DSI 查看器启动 `esp-emu`。ST7123 位于 I²C0，7 位地址为 `0x55`，SCL 为 GPIO8，SDA 为 GPIO7。界面启动后，通过 I²C 协同仿真送入“按下、移动、抬起”序列，再点击滑条。观察串口的亮度百分比和 DSI 滑条位置。 [P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数) · [DSI 查看器](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

在 esp-emu v1.2.0 的 35 秒仿真中，滑条从 50% 依次拖到 87%、24%，再点到 64%。每块板的 480 × 640 画面均随手势更新，固件启动一次，未出现错误或警告。两款支持板上，活动及空闲触摸读取间隔的中位数分别为 16 ms 和 32 ms。

单独运行上游官方 benchmark 时，esp-emu v1.2.0 和 v1.3.0 对三幅 JPEG 素材报告 `jpeg.decoder: there is an error in the first SCAN header`。模拟 JPEG 输出的字节数是接收缓冲长度的两倍。GSP 回退到软件解码后继续绘制，界面可以正常进入后续绘制场景。仓库的滑条场景使用 JSON 控件绘制。

## 故障排查

- 如果构建时找不到 GSPC，请确认已在当前 ESP-IDF Python 环境中安装 `esp-gsp-tools`，并检查首次下载工具时的网络连接。离线环境可将 `GSPC_EXECUTABLE` 指向本机已安装的 0.11.3 可执行文件。 [GSPC 版本与工具下载](https://github.com/espressif/esp-gsp/blob/master/docs/en/reference/compatibility.md)
- 如果出现要求 DSI、I²C、触摸和 PSRAM 的编译错误，请按文首表格重新选板，核对示例默认配置。屏幕点亮但滑条没有响应时，检查 ST7123 的上电日志，以及同时连接摄像头时的板级供电选项。
- 如果出现 `Open touch`，请查看同时打印的错误名。总线一直被拉低或触摸地址无应答时，示例间隔 50 ms 重试，最多检查 21 轮。恢复成功时，`Touch ready on attempt …, bus clears …` 会列出检查次数和总线清除次数。持续失败时，请检查屏幕供电、排线方向和同接摄像头时的板级供电设置。
- WT9932P4-TINY 的 v1.0 仿真可进入 ESP-GSP，但 esp-emu v1.2.0 和 v1.3.0 会在官方预 v3 库的 `esp.vld.128.ip` 指令处报告 `Illegal instruction`。构建时请保留初代板选板预设，以便 ESP-GSP 链接匹配芯片版本的库。 [P4 芯片版本与 GSP 库选择](https://github.com/espressif/esp-gsp/blob/master/docs/en/guide/display.md)
