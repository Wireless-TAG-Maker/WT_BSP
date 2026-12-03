| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# LVGL 8 触摸调光与 Benchmark 示例

本示例把 LVGL 8.4 接到 ST7102 竖屏和 ST7123 触摸控制器上。默认界面的背光滑条从 50% 开始，拖动可向 ST7102 发送 10%～100% 的亮度设定值。在 `menuconfig` 中启用官方 benchmark 后，上电会依次运行图形测试，结束时保留本次成绩列表，可用手指上下拖动。两种界面共用同一套显示和触摸驱动。 [示例源码](main/lvgl8_dsi.c) · [组件依赖](main/idf_component.yml)

## 显示与输入移植

| 接口 | 本示例的实现 |
| --- | --- |
| `lv_disp_drv_t.flush_cb` | 将一个 ARGB8888 条带以非阻塞方式提交给 ESP32-P4 像素处理加速器（PPA），直接转换到面板帧缓冲的 RGB888 目标矩形。CPU 随即绘制下一条带。 |
| `lv_disp_drv_t.wait_cb` | 准备交付下一条带时，等待上次 PPA 事务的完成信号，再用 `lv_disp_flush_ready()` 归还条带。 |
| `lv_indev_drv_t.read_cb` | 从静态队列取出触摸状态和坐标。按下、松开按顺序交付，连续移动使用最新坐标。 |
| `LV_EVENT_VALUE_CHANGED` | 调光滑条读出新值，调用 `wt_bsp_dsi_set_brightness()` 发送亮度命令，刷新百分比标签。 |

两块 480 × 32 像素的静态绘图缓冲各占 60 KiB 片内 SRAM，共 120 KiB。PPA 按原尺寸转换颜色，驱动处理 DMA 缓存同步。每行的重绘范围向外对齐到 16 个像素，满足加密 PSRAM 的对齐要求。DSI 始终从同一块 RGB888 面板缓冲扫描，大面积移动时，单次扫描仍可能跨越两次更新。 [刷新实现](main/lvgl8_dsi.c) · [LVGL 8 显示接口](https://docs.lvgl.io/8.4/porting/display.html)

双核 ESP32-P4 的 CPU1 独立通过 I²C 读取 ST7123，任务使用 4 KiB 静态栈。GUI 任务负责处理输入事件和绘制控件。拖动、惯性滚动和播放动画期间，触摸采样周期为 8 ms。交互结束且空闲满 500 ms 后延长到 32 ms。再次读到触点时恢复快速采样。两次硬件采样之间完成的极短轻触可能漏报。 [触摸采样实现](main/lvgl8_dsi.c)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 的配套屏幕使用异向排线（两端金属触点在相反面），WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。选错屏幕排线或插反后上电可能烧毁硬件。请先核对触点、电源与地线的方向。** [厂商排线说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61-TINY 接线图](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的一块开发板、配套的 480 × 640 ST7102 触摸屏和 USB 数据线。按本板型号接好屏幕，用 **FUSB**（USB Serial/JTAG）连接电脑。实板同时装有摄像头时，请执行下面的 CSI 供电配置。

J1 排线没有独立的背光 PWM 或屏幕复位引脚。BSP 通过 DSI 命令软复位 ST7102，并将亮度设定值发送给面板。本次实测的 P4C61-TINY 配套屏接受了亮度命令，拖动 GUI 滑条时整屏背光没有可见变化。 [DSI 接线与亮度控制](../../peripherals/dsi/README.md#板卡接线与亮度控制)

### 配置工程

在已激活 ESP-IDF v6.1 的终端，从仓库根目录进入示例。运行选板命令，按提示输入实际板型的编号。

```sh
cd examples/gui/lvgl8_dsi
idf.py set-board
```

工程默认启用 DSI、I²C、触摸和 PSRAM，选择 LVGL 8 的 32 位颜色和性能编译选项（`-O2`）。默认滑条使用厂家推荐的 60 Hz 扫描，GUI 任务每次垂直同步（VSYNC）处理输入、动画和待刷区域，每次扫描间隔约 16.67 ms。默认重绘周期为 16 ms。静止控件保留已有像素。 [示例默认配置](sdkconfig.defaults)

同时连接 CSI 模组时，运行 `idf.py menuconfig`，进入 `Component config → WT BSP` 启用 `Enable MIPI CSI camera`。这样 BSP 会在启动共享 I²C 总线前先给摄像头上电并等待 100 ms。 [同接摄像头和触摸屏](../../peripherals/touch_draw/README.md#wt9932p4c61-tiny-同接摄像头和触摸屏)

### 运行官方 benchmark

需要在屏幕上比较各个绘图场景、体验成绩列表滚动时，选板后运行 `idf.py menuconfig`。按 `/` 搜索下列配置符号。默认调光滑条可直接构建。

| 配置符号 | 设置与用途 |
| --- | --- |
| `LV_USE_DEMO_BENCHMARK` | 在 `LVGL configuration → Demos` 开启 `Benchmark your system`，上电自动开始测试。 |
| `LV_COLOR_SCREEN_TRANSP` | 开启透明图层绘制，供半透明场景使用。 |
| `LV_USE_FONT_COMPRESSED` | 开启压缩字体解码，使三种字号的压缩文字场景都能正常绘制。 |
| `LV_MEM_CUSTOM` | 开启后保留默认的 `stdlib.h`，供 LVGL 通过系统堆分配测试对象和图层。 |
| `SPIRAM_USE_MALLOC` | 在 `ESP PSRAM → SPI RAM access method` 选择 `Make RAM allocatable using malloc() as well`，让系统堆可用 PSRAM。 |

保存配置，按下方命令烧录。开启 benchmark 会将该固件切换到约 120 Hz 的面板压力测试时序，高于厂家推荐的正常工作频率。关闭 benchmark、重新构建即可恢复 60 Hz 滑条。跑分期间，官方 benchmark 将刷新和动画定时器设为 1 ms，依次运行 48 种绘图场景的普通和半透明两组测试。约两分钟后，屏幕显示 `Weighted FPS`、`Opa. speed` 和各场景成绩。手指从列表中部向上拖可查看后面的项目，向下拖可回到表头。成绩页持续接受触摸，复位后重新跑分。 [LVGL 8.4 benchmark](https://github.com/lvgl/lvgl/blob/v8.4.0/demos/benchmark/lv_demo_benchmark.c)

### 连续复位时的触摸启动

主控复位可能打断一次 I²C 传输，使 SDA 保持低电平。示例在打开显示和触摸之前，通过板卡配置取得 SCL、SDA 和 ST7123 地址，先检查总线是否空闲。若 SCL 为低，先等待外设释放。若只有 SDA 为低，最多调用三次 ESP-IDF 的总线清除操作，每次重新读取实际电平。两线都恢复高电平后才开始地址探测。

第一次地址探测安排在打开 DSI 之前，第二次由 BSP 在读取 ST7123 寄存器前执行，屏幕初始化为控制器提供稳定时间。若设备暂时 NACK，每隔 50 ms 重试，最多检查 21 轮。重新收到第一次 ACK 后，至少再等 20 ms 才尝试打开触摸。持续低电平、持续 NACK 或寄存器读取失败时，示例打印实际错误、释放 BSP 资源并退出。P4C61-TINY 同接屏幕、摄像头的实板连续复位 10 次，均正常显示滑条，固件无警告、错误或自行重启。 [启动实现](main/lvgl8_dsi.c)

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口，按 `Ctrl+]` 退出监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 调节亮度

朝右拖动滑条时红色填充段变长，朝左拖动时露出的蓝色轨道变长。拖到两端分别向面板发送 10% 和 100% 的亮度设定值。观察控件以外同一处背景，可判断所接模组的背光是否随之变化。

两种界面右下角都显示 LVGL 8 自带的 FPS 和 CPU 百分比。LVGL 约每 300 ms 更新一次读数，根据超过 5,000 像素的重绘耗时估算 FPS。面板扫描频率由独立的 DSI 像素时钟和行、场时序决定。角标 CPU 取自 GUI 定时器处理的忙碌时间。若要测量每秒显示的滚动位置数，可在每次 VSYNC 检查该位置的最后一个条带是否完成传输。 [LVGL 8.4 监视器实现](https://github.com/lvgl/lvgl/blob/v8.4.0/src/core/lv_refr.c#L362)

## 示例输出

以下摘自 WT9932P4C61-TINY 的 60 Hz 仿真。第一行是启动时的亮度设定值，后两行分别对应向右、向左拖动。

```log
I (523) lvgl8_dsi: Brightness 50%
I (2313) lvgl8_dsi: Brightness 88%
I (4047) lvgl8_dsi: Brightness 24%
```

## 实板性能

### 官方 benchmark 跑分

在 WT9932P4C61-TINY 上，官方 benchmark 使用双条带异步 PPA、独立触摸任务和右下角监视器。48 个绘图场景各测试普通和半透明两种绘制方式。成绩页中的 `Weighted FPS` 表示加权渲染帧率，`Opa. speed` 表示半透明绘制相对于普通绘制的速度。压力测试面板持续以约 120 Hz 扫描。官方跑分结束后，动画和重绘定时器恢复为 8 ms，成绩表每次 VSYNC 都可更新。 [LVGL 8.4 benchmark](https://github.com/lvgl/lvgl/blob/v8.4.0/demos/benchmark/lv_demo_benchmark.c)

2026-12-03，WT9932P4C61-TINY 在 480 × 640 RGB888 实屏上完成官方 96 项测试。CPU 为 400 MHz，PSRAM 为 200 MHz，面板使用 120 Hz 压力时序。Weighted FPS 为 **141**，半透明绘制相对速度为 **81%**。

成绩表显示后，测试固件在读取 ST7123 后重放六段上下交替的手势，每段以 500 像素/秒移动 400 像素。每次 VSYNC 检查新滚动位置的最后一个条带是否已经写入显示缓冲。六段共计 4.800 秒、576 次扫描，显示了 336 个新的滚动位置，即 **70.00 次/秒**。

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

验证手势时，用 I²C 协同仿真注入按下、横拖和松开，观察串口亮度设定值和 DSI 界面的填充段是否同步变化。

在 esp-emu v1.2.0 的 35 秒仿真中，滑条从 50% 依次拖到 88%、24%，再点到 64%。每块板的 480 × 640 画面均随手势更新，固件启动一次，未出现错误或警告。三款支持板上，活动及空闲触摸读取间隔的中位数分别为 8 ms 和 32 ms。

三款板的 120 Hz 压力固件均在仿真中完成全部 96 项测试并进入成绩表。向上拖动后，每块板的表格内容区均有超过 1.9 万个像素变化。向下拖回后，内容区与起始截图逐像素相同。各板运行期间均只启动一次，无固件错误或警告。

## 故障排查

- 编译报外设或色深缺失时，核对板型、示例的 `sdkconfig.defaults` 和当前 `sdkconfig`。
- 屏幕无画面时，断电核对排线，运行彩条示例单独检查显示。 [DSI 彩条示例](../../peripherals/dsi/README.md)
- 滑条不响应时，先确认屏幕使用 ST7123 并检查共享 I²C 供电，再用画板示例观察触点坐标。 [触摸画板示例](../../peripherals/touch_draw/README.md)
