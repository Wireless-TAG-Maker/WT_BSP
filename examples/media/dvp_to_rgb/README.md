| Supported Targets | WT9932S31-TINY |
| ----------------- | -------------- |

# DVP 画面取色

GC2145 通过 DVP 直接输出 1280 × 720、标称 30 FPS 的 RGB565 图像。ESP32-S31 每秒约取色 5 次，用板载 RGB 灯珠显示画面的主色或次色。通过 BOOT 按键切换颜色或开关灯。

## 图像与按键处理

DVP 将图像写入两块静态 PSRAM 采集缓冲，每块 1800 KiB，起始地址按 128 字节对齐。GC2145 经 8 位 DVP 先发送每个 RGB565 像素的高字节，再发送低字节。应用为 `media_color` 提供帧尺寸和行跨度，并选用 `media_color_read_rgb565_be()` 从采样点读取像素，将三个通道展开为 8 位值。 [应用入口](main/dvp_to_rgb.c) · [示例管线](main/pipeline.c) · [取色组件接口](../common_components/media_color/color_node.h)

```mermaid
flowchart LR
    sensor["GC2145"] -->|"8 位 DVP · 720p30 RGB565"| dvp["DVP 源节点"]
    dvp -->|"借用 RGB565 帧 · 高字节在前"| color["media_color · 网格采样和主次色选择"]
    config["示例取色配置"] -.->|"帧尺寸、行跨度、RGB565 大端读取函数"| color
    boot["BOOT 按键"] -->|"GPIO61"| button["media_button"]
    button -->|"单击、双击、长按"| events["示例按键处理"]
    events -->|"单击切换已缓存的主色或次色"| color
    events -->|"双击记录"| uart["串口日志"]
    events -->|"长按切换灯珠开关"| rgb["media_rgb"]
    color -->|"R、G、B 各 1 字节"| rgb
    rgb -->|"GPIO19"| led["板载 RGB 灯珠"]
```

应用在固定于 CPU0 的 `app_main` 任务中打开并启动 DVP，约每 10 ms 轮询一次 BOOT，并用零等待方式推进 `wt_pipeline`。管线处理后归还帧缓冲，按键轮询可继续进行。`media_color` 每约 200 ms 在整幅画面的 16 × 12 个网格中心采样，通过颜色直方图选出主色和次色。没有足够不同的次色时，使用主色。每个 8 位通道值 `c` 通过 `floor(128 × c × c / (255 × 255))` 映射到 0–128，再传给 `media_rgb`。关灯期间继续取色并更新缓存，开灯时恢复当前选中模式的最新颜色。 [取色实现](../common_components/media_color/color_node.c) · [按键适配](../common_components/media_button/button_events.c) · [RGB 适配](../common_components/media_rgb/rgb_node.c)

## 如何使用本示例

### 硬件准备

- 准备 WT9932S31-TINY、CKS-K210-GC3.1（GC2145）摄像头模组及配套排线，以及一根 USB 数据线。
- 断开供电，按板卡和模组的接口标识核对排线方向，将模组接入板上的 DVP FPC。GPIO0 和 GPIO1 分别用作 SCCB 的 SDA 和 SCL。 [板卡接线](../../../components/wt_bsp/boards/WT9932S31-TINY/board.json) · [DVP 接线详情](../../benchmark/dvp/README.md#硬件准备)
- 通过 **J2 USB Serial/JTAG** 烧录固件并查看串口日志。示例使用板载 BOOT 按键和 RGB 灯珠。

### 配置、构建与烧录

在已激活 ESP-IDF v6.1 的终端，从仓库根目录进入示例。运行 `set-board` 后选择 WT9932S31-TINY。示例默认启用板载 I²C、DVP、按键、RGB 和 PSRAM，并使用 PSRAM 保存静态采集缓冲。 [示例默认配置](sdkconfig.defaults)

```sh
cd examples/media/dvp_to_rgb
idf.py --preview set-board
```

选板后在同一目录构建和烧录。将 `PORT` 换成 J2 对应的串口，按 `Ctrl+]` 退出监视器。

```sh
idf.py --preview build
idf.py --preview -p PORT flash monitor
```

### 观察取色和按键操作

让摄像头对准两块颜色明显不同、面积相近的物体。首次取色后灯珠显示主色。改变画面可以观察灯珠随取色结果更新。

| 操作 | 现象 |
| --- | --- |
| 短按并松开 BOOT | 等待约 300 ms 确认单击，随即显示已缓存的另一组颜色。 |
| 连续短按两次，间隔少于约 300 ms | 串口记录双击。 |
| 按住 BOOT 约 1 秒 | 切换灯珠开关。一次长按只切换一次，松开后再次长按可切回。 |

## 示例输出

以下是 WT9932S31-TINY 的本地仿真串口日志节选。日志中的主色和次色是亮度映射前的值，随测试画面而变化。

```log
I (736) wt_bsp_dvp_gc2145: GC2145 PID=0x2145, configured for 1280x720 RGB565_BE
I (737) dvp_to_rgb: DVP 1280x720 RGB565 ready on WT9932S31-TINY
I (847) media_color: Scene colors primary=#DE2818 secondary=#1824D5
I (1417) pipeline: Button single click: secondary
I (2257) pipeline: Button double click
I (3497) pipeline: Button long press: RGB off
I (6037) pipeline: Button long press: RGB on
```

## 本地仿真

使用 `esp-emu` v1.2.0 的 ESP32-S31 模型和合并固件。通过 `--cosim-tcp` 接入 GC2145 的 SCCB 模型，使用 I²C0 地址 `0x3c`。提供 720p30 RGB565 原始测试帧，文件中每个像素的高字节在前。通过 `--cosim-board` 配置虚拟 BOOT 按键和 WS2812，将按键接 GPIO61，WS2812 的数据输入接 GPIO19，再通过 `--control-tcp` 测试单击、双击和长按。 [板卡仿真](../../../README.md#板卡仿真) · [仿真外设参考](../csi_to_rgb/README.md#本地仿真)

```text
--camera-frames /path/to/frame.rgb565 --camera-format rgb565
--camera-size 1280x720 --camera-fps 30
```

将仿真帧率降到 1 FPS 时，可以验证单击先切换到已缓存的颜色，随后才收到下一帧。

## 故障排查

- 找不到串口时，检查 J2 接线、USB 数据线和 `PORT`。
- 编译提示缺少外设或采集配置时，重新选板，并核对 I²C、DVP、RGB、按键、外部 PSRAM 静态缓冲和 `app_main` 的 CPU0 设置。
- GC2145 探测失败或未收到帧时，断电检查模组、排线方向和插接状态。正常探测的传感器 PID 为 `0x2145`。
- 主色和次色相同时，可将摄像头对准面积相近的两块不同颜色，等待下一次取色。
