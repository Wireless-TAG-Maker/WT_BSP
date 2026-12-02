| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# LVGL 8 触摸调光示例

本示例把 LVGL 8.4 接到 ST7102 竖屏和 ST7123 触摸控制器上。启动时背光为 50%，拖动滑条可在 10%～100% 之间调节背光。屏幕上的数值和串口日志随亮度变化。 [示例源码](main/lvgl8_dsi.c) · [组件依赖](main/idf_component.yml)

## 显示与输入移植

| 接口 | 本示例的实现 |
| --- | --- |
| `lv_disp_drv_t.flush_cb` | LVGL 8 以 32 位颜色绘制，每像素占 4 字节。回调将当前矩形打包成每像素 3 字节的 B、G、R，交给 BSP 写入 RGB888 屏幕缓冲。 |
| `lv_indev_drv_t.read_cb` | 从 BSP 读取第一个触点，向 LVGL 报告按下或松开状态，并在按下时提供坐标。 |
| `LV_EVENT_VALUE_CHANGED` | 读取滑条的新值，调用 `wt_bsp_dsi_set_brightness()` 调整背光，刷新百分比标签。 |

LVGL 绘图缓冲和 BGR 转换缓冲均由应用静态持有，每块容纳 480 × 16 个像素。LVGL 区域含末行末列，提交给 ESP LCD 时右、下边界各加一。BSP 的默认 CPU 复制路径返回时已把像素写入面板缓冲，这时候调用 `lv_disp_flush_ready()` 才能安全复用条带。LVGL 的刷新、触摸读取和控件事件全部在 `app_main()` 任务中通过 `lv_timer_handler()` 执行。 [LVGL 8 显示接口](https://docs.lvgl.io/8.4/porting/display.html) · [DSI 接口](../../../components/wt_bsp/features/wt_bsp_dsi/include/wt_bsp_dsi.h)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 的配套屏幕使用异向排线（两端金属触点在相反面），WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。选错屏幕排线或插反后上电可能烧毁硬件。请先核对触点、电源与地线的方向。** [厂商排线说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61-TINY 接线图](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的一块开发板、配套的 480 × 640 ST7102 触摸屏和 USB 数据线。按本板型号接好屏幕，用 **FUSB**（USB Serial/JTAG）连接电脑。实板同时装有摄像头时，请执行下面的 CSI 供电配置。

### 配置工程

在已激活 ESP-IDF v6.1 的终端，从仓库根目录进入示例。运行选板命令，按提示输入实际板型的编号。

```sh
cd examples/gui/lvgl8_dsi
idf.py set-board
```

工程默认启用 DSI、I²C、触摸和 PSRAM，选择 LVGL 8 的 32 位颜色配置。ST7102 用 120 Hz 时序扫描画面，LVGL 每 8 ms 检查待刷区域、读取触摸。FreeRTOS 使用 1 ms 系统节拍，GUI 任务按 LVGL 返回的等待时间休眠。另一个 ESP 定时器按真实经过的毫秒更新 LVGL 时钟。静止的滑条和标签无需重复绘制，动画能否每次扫描交付新画面取决于绘制和传输耗时。 [示例默认配置](sdkconfig.defaults)

单独做性能测试时，LVGL 8 官方 benchmark 可通过 `lv_demo_benchmark_set_max_speed(true)` 将其刷新和动画定时器临时调为 1 ms，并在结束后报告加权渲染 FPS。日常运行此滑条示例使用上面的 8 ms 周期。 [LVGL 8.4 benchmark](https://github.com/lvgl/lvgl/blob/v8.4.0/demos/benchmark/lv_demo_benchmark.c)

若同时连接 CSI 模组，运行 `idf.py menuconfig`，进入 `Component config → WT BSP` 启用 `Enable MIPI CSI camera`。这样 BSP 会在启动共享 I²C 总线前先给摄像头上电并等待 100 ms。 [同接摄像头和触摸屏](../../peripherals/touch_draw/README.md#wt9932p4c61-tiny-同接摄像头和触摸屏)

### 连续复位时的触摸启动

在 WT9932P4C61-TINY 上，主控复位后曾观察到 SCL 为高而 SDA 保持低，也遇到过 ST7123 刚应答地址、读取固件版本时又拒绝传输。示例在总线尚由应用独占时，从板卡配置取出两根引脚和触摸地址。若 SCL 为低，先等待外设释放。若只有 SDA 为低，最多调用三次 ESP-IDF 的总线清除操作，每次重新读取实际电平。两线都恢复高电平后才开始地址探测。

第一次地址探测安排在打开 DSI 之前，第二次由 BSP 在读取 ST7123 寄存器前执行，屏幕初始化为控制器提供稳定时间。若设备暂时 NACK，每隔 50 ms 重试，最多检查 21 轮。重新收到第一次 ACK 后，至少再等 20 ms 才尝试打开触摸。持续低电平、持续 NACK 或寄存器读取失败时，示例打印实际错误、释放 BSP 资源并退出。P4C61-TINY 同接屏幕、摄像头的实板连续复位 10 次，均正常显示滑条，固件无警告、错误或自行重启。 [启动实现](main/lvgl8_dsi.c)

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口，按 `Ctrl+]` 退出监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 调节亮度

朝右拖动滑条，红色填充段变长，标签的百分比增大，背光变亮。朝左拖动时，背光降低，剩余轨道呈蓝色。

## 示例输出

以下摘自 WT9932P4C61-TINY 实板。第一行是启动亮度，后两行是触摸滑条时的亮度。

```log
I (1669) lvgl8_dsi: Brightness 50%
I (10069) lvgl8_dsi: Brightness 75%
I (10489) lvgl8_dsi: Brightness 31%
```

## 实板性能

在 WT9932P4C61-TINY（ESP32-P4 400 MHz）上，以 480 × 640、RGB888 和 120 Hz 屏幕时序运行 LVGL 8.4 官方 benchmark。两组都启用透明图层，使用 SDK 堆分配图层，在最高速模式下完成 48 种场景的普通和半透明两轮，共 96 项。

| 测试固件的刷新路径 | 官方加权渲染 FPS | 每秒有新画面的扫描周期¹ | 轻载动画每秒更新² |
| --- | ---: | ---: | ---: |
| 示例的条带打包后复制，`-Og` | 47 | 35.74 | 119.98 |
| 每 4 个像素打包后直接写面板缓冲，`-O2` | 72 | 51.58 | 119.98 |

¹ 每个 VSYNC 检查自上次扫描以来是否完成了一次整屏更新或整组局部更新，取连续 32 个 3 秒窗口的均值。同一轮更新中的多个条带合计一次。两组实测面板扫描均值都是 119.97 Hz。

² 在官方场景结束后，每个 VSYNC 移动一个 48 × 48 的色块。两组均在 5 秒内交付了 600 次更新。小区域动画可以跟上面板，阴影、混合和大面积重绘的处理时间会降低更新率。

## 本地仿真

使用本地 `esp-emu` v1.2.0，按板型准备固件、ROM 和虚拟 eFuse。将下列参数附加到启动命令中，模拟 ST7123 在画面中央滑条上报告一个触点 `(350, 320)`。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

```text
--psram-size 32M --cosim-tcp 127.0.0.1:5595
--i2c-dev 0:0x55,width=2,fill=0,reg=0x10=0x08,reg=0x09=1,reg=0x14=0x81,reg=0x15=94,reg=0x16=1,reg=0x17=64,reg=0x18=12
```

在另一终端运行同版本的 DSI 查看器查看画面。 [DSI 查看器](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

```sh
python3 /path/to/esp-emulator/tools/cosim-tcp-dsi-view.py 5595 --out lvgl8.png
```

上表三块板均已在本地仿真运行 35 秒。注入触点后，三组串口均记录到背光从 50% 变为 83%。三组 DSI 截图均为 480 × 640，滑条像素读数与设定一致（红色 `#D52F42`、蓝色 `#2354CF`）。三板也分别验证了启动时先拉低再释放 SDA、连续三次拒绝地址探测的场景。模拟器在收到两次成功探测后开放寄存器访问，三板都完成触摸初始化，随后拖动滑条将背光从 50% 调至 21%。上述两组仿真均未出现固件警告、错误或自行重启。

## 故障排查

- 编译报外设或色深缺失时，核对板型、示例的 `sdkconfig.defaults` 和当前 `sdkconfig`。
- 屏幕无画面时，断电核对排线，运行彩条示例单独检查显示。 [DSI 彩条示例](../../peripherals/dsi/README.md)
- 滑条不响应时，先确认屏幕使用 ST7123 并检查共享 I²C 供电，再用画板示例观察触点坐标。 [触摸画板示例](../../peripherals/touch_draw/README.md)
