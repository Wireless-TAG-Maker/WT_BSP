| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# LVGL 9 的 MIPI DSI 触摸与背光

本示例将 ST7102 显示屏和 ST7123 触摸控制器接入 LVGL 9。拖动屏幕中央的滑条可以调节真实背光，滑条上方显示当前百分比。 [示例源码](main/lvgl9_dsi.c)

## 显示和触摸如何接入

| 接入点 | 示例中的做法 |
| --- | --- |
| 显示 | BSP 以 120 Hz 时序打开 480 × 640 的 ST7102。将借用的原生 panel 句柄、尺寸和 `LV_COLOR_FORMAT_RGB888` 交给 `lvgl_port_add_disp_dsi()`。LVGL 在 PSRAM 中使用 32 行局部绘图缓冲，屏幕扫描驱动持有的整屏缓冲。 |
| 触摸 | 从 BSP 获取板载 I²C0 接线；等到 SDA、SCL 都回到高电平后，使用 BSP 打开 ST7123。随后将 `wt_bsp_touch_get_handle()` 和同一个 LVGL display 交给 `lvgl_port_add_touch()`。 |
| 背光 | LVGL 触发 `LV_EVENT_VALUE_CHANGED` 时，回调读取滑条值，通过 `wt_bsp_dsi_set_brightness()` 调整背光，然后更新文本。 |

示例使用 LVGL 9.4.0 和乐鑫 `esp_lvgl_port` 2.9.2。LVGL 以 1 ms 计时，后台任务按 8 ms 刷新周期处理输入和失效区域。静止的界面无需每次重绘，面板持续按 120 Hz 时序扫描。显示、触摸和总线的原生句柄在整个界面运行期间由 BSP 持有。 [示例依赖](main/idf_component.yml) · [乐鑫 LVGL 适配组件](https://components.espressif.com/components/espressif/esp_lvgl_port/versions/2.9.2)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 的配套屏幕使用异向排线（两端金属触点在相反面），WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。选错屏幕排线或插反后上电可能烧毁硬件。请先核对触点、电源与地线的方向。** [厂商排线说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61-TINY 接线图](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

准备上表中的一块开发板、配套的 ST7102/ST7123 触摸屏及排线，以及一根 USB 数据线。断电接好屏幕，用 **FUSB** 烧录并查看串口。P4C61-TINY 若同时连接摄像头，请按触摸画板的说明启用 CSI，使 BSP 在打开触摸总线前完成摄像头供电。 [双模组上电设置](../../peripherals/touch_draw/README.md#wt9932p4c61-tiny-同接摄像头和触摸屏)

### 配置工程

在已激活 ESP-IDF v6.1 的终端，从仓库根目录进入示例。运行选板命令，按提示输入实际板型的编号。工程默认启用 DSI、I²C、触摸、PSRAM 和 24 位颜色。 [构建与选板](../../../README.md#构建与选板) · [示例默认配置](sdkconfig.defaults)

```sh
cd examples/gui/lvgl9_dsi
idf.py set-board
```

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口。按 `Ctrl+]` 退出监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 操作滑条

上电时背光为 50%。在横向滑条上向左、向右拖动，亮度可在 10%～100% 之间调节，数值标签随之更新。滑条下方左侧是红色色标，右侧是蓝色色标，用于核对 RGB888 的通道顺序。

## 示例输出

以下是 WT9932P4C61-TINY 仿真中向右拖动滑条时的串口节选。

```log
I (731) lvgl9_dsi: LVGL 9 ready on WT9932P4C61-TINY, brightness 50%
I (876) lvgl9_dsi: Brightness 65%
I (912) lvgl9_dsi: Brightness 85%
```

## WT9932P4C61-TINY 实测

在同一块板和配套屏上运行 LVGL 9.4.0 官方 `lv_demo_benchmark()` 的 16 个场景。各轮均使用 400 MHz CPU、200 MHz PSRAM、`-O2` 性能编译、软件 RGB888 绘图、8 ms 刷新周期和一个 DSI 帧缓冲。对照项是 32 行（45 KiB）活动绘图缓冲的位置。官方平均 FPS 按场景等权计算，统计 LVGL 刷新次数。 [LVGL 基准程序](https://github.com/lvgl/lvgl/blob/v9.4.0/demos/benchmark/lv_demo_benchmark.c) · [LVGL 刷新统计](https://github.com/lvgl/lvgl/blob/v9.4.0/src/others/sysmon/lv_sysmon.c)

| 活动绘图缓冲 | 16 场景平均 | 全屏文字 | Widgets 综合界面 | 平均渲染 / 刷新提交时间 |
| --- | ---: | ---: | ---: | ---: |
| PSRAM | 48 FPS | 9 FPS | 10 FPS | 22 / 6 ms |
| 片内 SRAM | 56 FPS | 10 FPS | 12 FPS | 16 / 6 ms |
| 片内 SRAM，更新触摸启动流程后复测 | 68 FPS | 11 FPS | 13 FPS | 16 / 6 ms |

将官方结果与显示 DMA 的扫描计数对照，PSRAM 那轮平均每秒有 31.6 个扫描周期收到完整的新渲染；片内 SRAM 的两轮分别为 36.4 和 39.4。这里按实际经过的时间统计，持续 20 秒的 Widgets 场景比短场景占更大权重。

另以 DSI 扫描完成信号驱动一个 48 × 48 像素色块移动。三轮实测均在 5.001 秒内完成 600 次面板扫描，其中 599 个周期收到新渲染，折合 **119.98 Hz 扫描、119.78 FPS 画面更新**。本例的滑条使用 PSRAM 绘图缓冲，将片内 SRAM 留给应用。全屏文字和复杂控件的更新速度可参考上表。

P4C61-TINY 保持摄像头和屏幕连接，连续复位正式示例 10 次，均在一次启动内进入滑条界面。第 9 次由驱动清除 I²C 总线一次后成功打开触摸，10 轮均未出现固件警告或错误。

## 本地仿真

按所选板型准备固件、ROM 和虚拟 eFuse。向 `esp-emu` v1.2.0 的命令追加下列参数，以 32 MB PSRAM、DSI 查看器和空闲状态的 ST7123 启动示例。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

```text
--psram-size 32M --cosim-tcp 127.0.0.1:5595 --i2c-dev 0:0x55,width=2,fill=0
```

在另一终端运行同版本 DSI 查看器。生成的 480 × 640 图像应能看到 50% 的文字、滑条和红蓝两处色标。模拟器的查看器导出帧缓冲，真机背光变化需要在屏幕上观察。 [DSI 查看器](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

```sh
python3 /path/to/esp-emulator/tools/cosim-tcp-dsi-view.py 5595 --out lvgl9.png
```

验证拖动时，使用 I²C 协同仿真设备替换 `--i2c-dev` 的静态寄存器，在 I²C0（SCL 8、SDA 7）上认领地址 `0x55`。ST7123 的 `0x0010` 返回 `0x08` 表示有坐标，`0x0009` 返回报告点数 1，`0x0014` 起的七字节依次为带有效位的 X 高位、X 低位、Y 高位、Y 低位、接触面积、强度、保留字节。按住初始滑块 `(220, 320)`，逐次移动 X 到 140 或 360，然后让 `0x0010` 返回 0 松开。三款板的仿真均分别得到 **30%** 和 **85%**，日志和截图中的滑块位置、数值一致。 [乐鑫 I²C 协同仿真实例](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-i2c.py)

## 故障排查

- 编译提示缺少板级功能或颜色配置时，核对实际板型、`sdkconfig` 和示例默认配置。
- 无显示时，断电检查模组及排线，再通过彩条示例单独检查 DSI。 [DSI 彩条](../../peripherals/dsi/README.md)
- 复位后看不到滑条时，查看 ST7123 启动日志。P4C61-TINY 连续复位时曾出现 SDA 持续低而 SCL 高，也曾遇到两线空闲而地址 `0x55` 暂未应答。前者最多执行三轮 I²C 总线清除，每轮后复读线路；后者只重试地址探测。两轮检查间隔 50 ms，最多 21 次。成功恢复时日志报告尝试次数与总线清除次数。
- 一直无法打开触摸时，示例关闭 BSP 并打印返回码。`ESP_ERR_TIMEOUT` 需要检查总线电平与传输，`ESP_ERR_NOT_FOUND` 需要核对模组和地址。同时连接摄像头时请核对共享总线的供电时序。 [触摸画板](../../peripherals/touch_draw/README.md)
