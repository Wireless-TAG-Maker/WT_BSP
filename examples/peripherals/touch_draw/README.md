| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI DSI 触摸画板示例

本示例把 ST7123 触摸坐标绘制到 480 × 640 的 ST7102 屏幕。应用从 BSP 获取 `DSI`、`I2C0` 和 `TOUCH`，把 I²C 原生句柄传给触摸驱动，再用 `wt_bsp_dsi_draw_bitmap()` 绘制笔迹。清屏和笔刷使用静态像素缓冲。 [示例源码](main/touch_draw.c)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 接配套屏幕时使用异向排线（两端金属触点在相反面）。WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。用错排线或插反后上电，可能烧毁硬件。确认排线类型和电源、地线方向后再上电。** [厂商 FPC 风险说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61 接线示意](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的任一板卡、带 ST7123 触摸功能的配套 480 × 640 ST7102 MIPI DSI 屏幕，以及一根 USB 数据线。断电后确认排线方向，再连接并按模组要求供电。烧录和查看串口日志使用板卡的 FUSB USB Serial/JTAG 接口。

画板初始化时向 ST7102 发送 50% 的亮度设定值。J1 排线没有独立的背光 PWM 或屏幕复位引脚。BSP 通过 DSI 命令软复位 ST7102，并将亮度设定值发送给面板。本次实测的 P4C61-TINY 配套屏接受了亮度命令，拖动 GUI 滑条时整屏背光没有可见变化。 [DSI 接线与亮度控制](../dsi/README.md#板卡接线与亮度控制)

默认配置下运行画板时只接触摸屏。WT9932P4C61-TINY 同时接入两个模组时，请参照下文配置工程。 [同接摄像头和触摸屏](#wt9932p4c61-tiny-同接摄像头和触摸屏)

触摸控制器通过板载 I²C0 通信，SDA 为 GPIO7，SCL 为 GPIO8，7 位地址为 `0x55`。 [板卡配置示例](../../../components/wt_bsp/boards/WT9932P4C61-TINY/board.json)

### 配置工程

在已激活 ESP-IDF v6.1 的终端中进入示例目录，按提示选择实际板卡。工程默认启用 DSI、板载 I²C 和触摸。

```sh
cd examples/peripherals/touch_draw
idf.py set-board
```

屏幕使用 BSP 的 ST7102 60 Hz 时序，像素时钟约 26.67 MHz，理论扫描频率为 59.99 Hz。显示控制器持续扫描 PSRAM 中的一块 RGB888 帧缓冲。应用每轮读取触点、按需绘制后等待 20 ms，触摸采样最高约 50 次/秒。拖动手指时，画板将相邻采样点连成线。 [60 Hz 时序实测](../../benchmark/dsi/README.md#60-hz-常规时序对照) · [触摸轮询与绘图](main/touch_draw.c)

### 构建与烧录

看到 `Selected` 后，在同一目录构建。将 `PORT` 换成 FUSB 对应的串口再烧录。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 示例输出

启动后屏幕显示黑色画布。单指按下时画出白点，拖动时连接采样点。抬手结束当前笔画，再次按下开始新的一笔。复位板卡即可清空画布。串口报告画布尺寸和每一笔的起点。

WT9932P4C61-TINY 实板启用 `WT_BSP_ENABLE_CSI` 后，成功读取 ST7102 和 ST7123 的设备信息，并完成画布初始化。

```log
I (1300) st7102: LCD ID: 80 A0 FB
I (1570) ST7123: Firmware version: 1(1.71.1.5), Max.X: 480, Max.Y: 640, Max.Touchs: 5
I (1580) touch_draw: Canvas ready (480 x 640)
```

下面是 WT9932P4C61-TINY 在预置触点 `(100, 200)` 时的仿真串口日志节选。

```log
I (436) touch_draw: BSP ready on WT9932P4C61-TINY
I (696) touch_draw: Canvas ready (480 x 640)
I (696) touch_draw: Stroke started at (100, 200)
```

## 本地仿真

按所选板卡的参数构建合并镜像并启动 `esp-emu` v1.2.0。为启动命令添加 `--cosim-tcp 127.0.0.1:5595` 和 `--i2c-dev "$touch_device"`。下面的寄存器配置让虚拟 ST7123 报告固定触点 `(100, 200)`。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数) · [I²C 仿真参数](https://github.com/espressif/esp-emulator/blob/v1.2.0/docs/guides/CLI.md#i2c-devices)

```sh
touch_device='0:0x55,width=2,fill=0,reg=0x10=0x08,reg=0x09=1,reg=0x14=0x80,reg=0x15=100,reg=0x17=200,reg=0x18=12'
```

在另一终端用同版本 DSI 查看工具接收画面，打开生成的 `touch_draw.png` 查看该坐标的白色笔迹。 [DSI 查看工具](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

```sh
python3 /path/to/esp-emulator/tools/cosim-tcp-dsi-view.py 5595 --out touch_draw.png
```

## 故障排查

- 屏幕和触摸均无响应时，检查选板、模组供电和排线方向。
- 构建报错提示需要 `CONFIG_WT_BSP_ENABLE_DSI`、`CONFIG_WT_BSP_ENABLE_I2C` 和 `CONFIG_WT_BSP_ENABLE_TOUCH` 时，先核对文首 `Supported Targets` 表。确认板卡受支持后，在 `idf.py menuconfig` 的 `Component config → WT BSP` 中启用 `Enable MIPI DSI display`、`Enable board I2C master bus` 和 `Enable I2C touch controller`，再重新构建。
- 触摸探测失败时，确认模组带 ST7123，检查 I²C 接线与地址。
- 帧缓冲区分配失败时，检查 `CONFIG_SPIRAM=y` 和启动日志中的 PSRAM 初始化结果。

### WT9932P4C61-TINY 同接摄像头和触摸屏

J1 的触摸控制器和 J2 的摄像头控制接口共用 I²C0。GPIO7 是 SDA，GPIO8 是 SCL，板上 R7、R8 各用 4.7 kΩ 上拉到 3.3 V。J2 第 11 脚的 GPIO0 是配套摄像头模组的控制信号，第 15 脚提供 3.3 V 电源。即使应用没有开启 CSI 图像采集，插着的摄像头仍连在这条总线上。模组上电后如果没有进入正常状态，ST7123 可能出现探测失败或读点失败。 [官方原理图](https://res.8ms.xyz/wiki_assets/WT9932P4C61-TINY/WT9932P4C61-TINY_SCH_V1.0.pdf)

沿用画板的默认配置时，断开开发板的所有供电，拔下 J2 的摄像头排线，保留 J1 的触摸屏，再重新上电。

需要同时连接两个模组时，选板后运行 `idf.py menuconfig`，在 `Component config → WT BSP` 启用 `Enable MIPI CSI camera`，再重新构建。`wt_bsp_init()` 按板卡顺序启动 `CSI_POWER`，将 GPIO0 拉高并等待至少 100 ms，然后创建 I²C0。清理时先关闭总线上的设备，再调用 `wt_bsp_deinit()`，由 BSP 依次释放 I²C0 和 `CSI_POWER`。 [板卡供电配置](../../../components/wt_bsp/boards/WT9932P4C61-TINY/board.json)

同时连接时可以继续只运行画板。需要采集图像的应用再调用 `wt_bsp_csi_open()` 和 `wt_bsp_csi_start()`。
