| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# LVGL 9 的 MIPI DSI 触摸与背光

本示例将 ST7102 显示屏和 ST7123 触摸控制器接入 LVGL 9。拖动屏幕中央的滑条可向 ST7102 发送亮度命令，滑条上方显示当前设定值。 [示例源码](main/lvgl9_dsi.c)

## 显示和触摸如何接入

| 接入点 | 示例中的做法 |
| --- | --- |
| 显示 | CPU0 上的 LVGL 以原生 RGB888 交替绘制两块片内 SRAM 条带。滑条每块 32 行（45 KiB），官方 benchmark 每块 64 行（90 KiB）。DMA2D 将画好的条带复制到 DSI 的整屏缓冲，CPU 同时绘制下一块。LVGL 再次使用条带前等待传输完成。 |
| 触摸 | 确认 SDA、SCL 都已释放后，通过 BSP 打开 ST7123。CPU1 独立读取 I²C，将按下、移动和松开交给 CPU0 上的 LVGL 输入设备。连续移动可合并，按下和松开按顺序处理。 |
| 背光 | LVGL 触发 `LV_EVENT_VALUE_CHANGED` 时，回调读取滑条值，通过 `wt_bsp_dsi_set_brightness()` 将亮度设定值发送给面板，然后更新文本。 |

示例使用 LVGL 9.4.0 和乐鑫 `esp_lvgl_port` 2.9.2。默认滑条使用厂家推荐的 60 Hz，软件重绘周期为 16 ms。有内容变化时，每次 VSYNC 提供一次开始绘制的机会。页面静止后 LVGL 暂停刷新定时器，性能角标本身的变化仍会触发局部绘制。手指按住时每 8 ms 采样，最后一次接触后经过 500 ms 转为每 32 ms 采样。空闲后的第一次按下可能要等到下一个采样点。 [显示和输入实现](main/lvgl9_dsi.c) · [示例依赖](main/idf_component.yml)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 的配套屏幕使用异向排线（两端金属触点在相反面），WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。选错屏幕排线或插反后上电可能烧毁硬件。请先核对触点、电源与地线的方向。** [厂商排线说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61-TINY 接线图](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的一块开发板、配套的 ST7102/ST7123 触摸屏及排线，以及一根 USB 数据线。断电接好屏幕，用 **FUSB** 烧录并查看串口。P4C61-TINY 若同时连接摄像头，请按触摸画板的说明启用 CSI，使 BSP 在打开触摸总线前完成摄像头供电。 [双模组上电设置](../../peripherals/touch_draw/README.md#wt9932p4c61-tiny-同接摄像头和触摸屏)

J1 排线没有独立的背光 PWM 或屏幕复位引脚。BSP 通过 DSI 命令软复位 ST7102，并将亮度设定值发送给面板。 [DSI 接线与亮度控制](../../peripherals/dsi/README.md#板卡接线与亮度控制)

### 配置工程

在已激活 ESP-IDF v6.1 的终端，从仓库根目录进入示例。运行选板命令，按提示输入实际板型的编号。工程默认启用 DSI、I²C、触摸、PSRAM 和 24 位颜色。 [构建与选板](../../../README.md#构建与选板) · [示例默认配置](sdkconfig.defaults)

```sh
cd examples/gui/lvgl9_dsi
idf.py set-board
```

默认启动调光滑条。要跑官方 benchmark，选板后运行 `idf.py menuconfig`，在 `LVGL configuration → Demos` 启用 `Benchmark your system`（`LV_USE_DEMO_BENCHMARK`），保存后按下节烧录。默认配置已启用监视器和快照支持。控件、图片和图层可以使用 PSRAM，两个绘图条带固定在片内。 [默认配置](sdkconfig.defaults)

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口。按 `Ctrl+]` 退出监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 操作滑条

滑条上电时显示 50%。拖到最左端和最右端分别发送 10% 和 100% 的亮度设定值，数值标签随之更新。观察滑条以外同一处背景，可判断所接模组的背光是否随之变化。滑条下方左侧是红色色标，右侧是蓝色色标，用于核对 RGB888 的通道顺序。

开启 benchmark 后，固件将面板切换到约 120 Hz 的压力测试时序，高于厂家推荐的正常工作频率。官方 16 个场景使用 8 ms 的重绘和动画定时器。关闭 benchmark、重新构建即可恢复 60 Hz 滑条。约 70 秒后，屏幕显示官方成绩表，从表格中部上下拖动可以查看各场景。右下角显示 LVGL 统计的 FPS 和 GUI 任务负载。串口打印场景数、平均 FPS、渲染与刷新提交耗时。 [LVGL 9.4 benchmark](https://github.com/lvgl/lvgl/blob/v9.4.0/demos/benchmark/lv_demo_benchmark.c)

成绩确定后，示例将整张表的文字和边框绘制一次，生成一张 RGB888 快照。滚动时，LVGL 按当前位置显示其中的可见区域，仍由原生表格处理点击、惯性和滚动条。点选、键盘焦点和编辑等需要改变外观的状态使用原生绘制。快照最多占 2 MiB，空间不足时继续使用原表。关闭成绩页时释放快照。这一步发生在官方计分结束后。

## 示例输出

以下是 WT9932P4C61-TINY 仿真中向右拖动滑条时的串口节选。

```log
I (522) lvgl9_dsi: LVGL 9 ready on WT9932P4C61-TINY, brightness 50%
I (1907) lvgl9_dsi: Brightness 64%
I (2307) lvgl9_dsi: Brightness 88%
```

## WT9932P4C61-TINY 实测

在配套 ST7102 屏幕上，通过 DSI 回读 `0x52`（亮度）和 `0x54`（控制位）。请求 10%、50%、100% 时，亮度分别读到 `0x1A`、`0x80`、`0xFF`，控制位均为 `0x24`。请求 0% 时，两者分别为 `0x00`、`0x20`。在这块 P4C61-TINY 配套屏上拖动滑条，滑条和数字正常更新，目视整屏背光没有明显变化。寄存器读回验证了屏控芯片收到的设定值，测量背光电路还需核对该模组的接线。

### 官方 benchmark

在 480 × 640 的配套屏上运行 LVGL 9.4.0 官方 benchmark。其平均 FPS 对 16 个场景等权计算。渲染和刷新提交耗时以整毫秒报告，DMA2D 的异步复制在提交后继续进行。压力测试的成绩表可在每个 120 Hz 垂直同步节拍更新，实际滚动速度取决于完成的绘制与传输。 [LVGL 基准程序](https://github.com/lvgl/lvgl/blob/v9.4.0/demos/benchmark/lv_demo_benchmark.c)

2026-12-03，WT9932P4C61-TINY 在 480 × 640 RGB888 实屏上完成官方 16 个场景。CPU 为 400 MHz，PSRAM 为 200 MHz，面板使用 120 Hz 压力时序。场景平均 **92 FPS**，平均渲染 8 ms、刷新提交 0 ms。全屏文字为 22 FPS，滚动容器为 58 FPS，综合控件界面为 28 FPS。

成绩表显示后，测试固件在读取 ST7123 后重放六段上下交替的手势，每段以 500 像素/秒移动 400 像素。每次 VSYNC 检查新滚动位置的最后一个条带是否已经写入显示缓冲。六段共计 4.801 秒、576 次扫描，记录到 349 个新的滚动位置，即 **72.69 次/秒**。

## 本地仿真

按所选板型准备固件、ROM 和虚拟 eFuse。向 `esp-emu` v1.2.0 的命令追加下列参数，以 32 MB PSRAM、DSI 查看器和空闲状态的 ST7123 启动示例。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

```text
--psram-size 32M --cosim-tcp 127.0.0.1:5595 --i2c-dev 0:0x55,width=2,fill=0
```

在另一终端运行同版本 DSI 查看器。生成的 480 × 640 图像应能看到 50% 的文字、滑条和红蓝两处色标。模拟器的查看器导出帧缓冲，真机背光变化需要在屏幕上观察。 [DSI 查看器](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

```sh
python3 /path/to/esp-emulator/tools/cosim-tcp-dsi-view.py 5595 --out lvgl9.png
```

验证拖动时，使用 I²C 协同仿真设备替换 `--i2c-dev` 的静态寄存器，在 I²C0（SCL 8、SDA 7）上认领地址 `0x55`。ST7123 的 `0x0010` 返回 `0x08` 表示有坐标，`0x0009` 返回报告点数 1，`0x0014` 起的七字节依次为带有效位的 X 高位、X 低位、Y 高位、Y 低位、接触面积、强度、保留字节。按住滑块，改变 X，再让 `0x0010` 返回 0 松开。观察串口亮度值和滑条位置。 [乐鑫 I²C 协同仿真实例](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-i2c.py)

在 esp-emu v1.2.0 的 35 秒仿真中，滑条从 50% 依次拖到 88%、24%，再点到 64%。每块板的 480 × 640 画面均随手势更新，固件启动一次，未出现错误或警告。三款支持板均显示左红右蓝的色标，活动及空闲触摸读取间隔的中位数分别为 8 ms 和 32 ms。

在同一模拟器上，三款板的 120 Hz 压力固件均完成 16 个官方场景并显示成绩表。用 ST7123 手势向上、向下拖表，三个板型两次操作均在表格内容区造成超过 3.2 万个像素变化。六组固件（滑条与跑分各三组）分别启动一次，运行期间均无固件错误或警告。

## 故障排查

- 编译提示缺少板级功能或颜色配置时，核对实际板型、`sdkconfig` 和示例默认配置。
- 无显示时，断电检查模组及排线，再通过彩条示例单独检查 DSI。 [DSI 彩条](../../peripherals/dsi/README.md)
- 复位后看不到滑条时，查看 ST7123 启动日志。SCL 为高而 SDA 持续为低时，示例最多清除三次 I²C 总线，每次清除后复读线路。两线均空闲而地址 `0x55` 暂未应答时，示例重试地址探测。启动检查间隔 50 ms，最多尝试 21 次。成功恢复时日志报告尝试次数与总线清除次数。
- 一直无法打开触摸时，示例关闭 BSP 并打印返回码。`ESP_ERR_TIMEOUT` 需要检查总线电平与传输，`ESP_ERR_NOT_FOUND` 需要核对模组和地址。同时连接摄像头时请核对共享总线的供电时序。 [触摸画板](../../peripherals/touch_draw/README.md)
