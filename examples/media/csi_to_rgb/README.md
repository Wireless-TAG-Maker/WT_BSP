| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI CSI 画面取色

SC2336 以 640 × 480（VGA）、标称 50 FPS 输出图像。ESP32-P4 每秒约取色 5 次，将画面的主色或次色显示在板载 RGB 灯珠上。通过 BOOT 按键切换颜色或开关灯。

## 图像与按键处理

SC2336 在传感器端裁切画面中央的 640 × 480 区域，通过 MIPI CSI-2 发送 RAW10。ISP 将 VGA 图像转换成 RGB565，CSI 将帧写入两块静态 PSRAM 缓冲，每块 600 KiB。 [应用入口](main/csi_to_rgb.c)

示例为通用取色组件 `media_color` 提供帧宽、帧高和行跨度，并选用内置的 RGB565 像素读取函数。读取函数接收一行的起始地址和像素的列坐标，返回 8 位 RGB 通道值。组件每约 200 ms 在整幅 VGA 图像的 16 × 12 个网格中心采样。每个颜色通道分成 4 档，用 64 组直方图统计分布。主色是采样数最多的一组的平均色。次色从与主色至少有一个 8 位通道相差 64 或更多的组中选取，取采样数最多的一组的平均色。画面缺少合适的次色时，次色使用主色。 [示例管线](main/pipeline.c) · [取色组件接口](../common_components/media_color/color_node.h)

```mermaid
flowchart LR
    sensor["SC2336 · 中央 VGA 裁切"] -->|"MIPI CSI-2 RAW10"| isp["CSI 与 ISP"]
    isp -->|"640 × 480 RGB565 帧"| csi["CSI 源节点"]
    csi -->|"借用 RGB565 帧"| color["media_color · 网格采样和主次色选择"]
    config["示例取色配置"] -.->|"帧宽、帧高、行跨度、RGB565 读取函数"| color
    boot["BOOT 按键"] -->|"GPIO35"| button["media_button"]
    button -->|"单击、双击、长按"| events["示例按键处理"]
    events -->|"单击切换已缓存的主色或次色"| color
    events -->|"双击记录"| uart["串口日志"]
    events -->|"长按切换灯珠开关"| rgb["media_rgb"]
    color -->|"R、G、B 各 1 字节"| rgb
    rgb -->|"显示颜色或熄灭"| led["板载 RGB 灯珠"]
```

应用在同一任务中约每 10 ms 轮询一次 BOOT，并用零等待方式推进 `wt_pipeline`。处理完毕后归还帧缓冲。`media_color` 将选中颜色的每个 8 位通道值 `c` 映射为 `floor(128 × c × c / (255 × 255))`，输出范围为 0–128，再以 R、G、B 各 1 字节传给 `media_rgb`。确认单击后立即使用已缓存的主色或次色。关灯期间应用继续取色并更新 RGB 节点的缓存，开灯时恢复当前选中模式的最新颜色。 [取色实现](../common_components/media_color/color_node.c) · [按键适配](../common_components/media_button/button_events.c) · [RGB 适配](../common_components/media_rgb/rgb_node.c)

## 如何使用本示例

### 硬件准备

- 准备上表中的任一板卡、与该硬件版本配套的 SC2336 MIPI CSI 模组及排线，以及一根 USB 数据线。
- 断开所有供电，按板卡和模组资料核对排线的触点方向、引脚顺序、电源及地线，再将模组接到 MIPI CSI 摄像头接口。接反可能损坏模组。 [P4-TINY 接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4-TINY/as_uvc_camera.html) · [P4C61-TINY 接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/as_uvc_camera.html) · [P4X-TINY 硬件工程](https://oshwhub.com/tiny-development-board-studio/wt9932p4-tiny-2)
- 通过 **FUSB**（USB Serial/JTAG）烧录固件并查看串口日志。示例使用板载 BOOT 按键和 RGB 灯珠。 [板载按键](../../peripherals/button/README.md) · [板载 RGB](../../peripherals/rgb/README.md)

启用 CSI 后，`wt_bsp_init()` 按板卡配置给摄像头上电并等待至少 100 ms，再创建共享 I²C0。 [板卡电源与共享总线](../../../AGENTS.md#设备组合注册与句柄)

### 配置、构建与烧录

在已激活 ESP-IDF v6.1 的终端进入示例，运行 `set-board`，按提示选择实际板型。工程默认启用 I²C、CSI、RGB 和按键，并配置 SC2336 RAW10 VGA 50 FPS、ISP 和 PSRAM。 [构建与选板](../../../README.md#构建与选板) · [示例默认配置](sdkconfig.defaults)

```sh
cd examples/media/csi_to_rgb
idf.py set-board
```

选板后在同一目录构建和烧录。将 `PORT` 换成 FUSB 对应的串口，按 `Ctrl+]` 退出串口监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 观察取色和按键操作

将摄像头对准由两种明显不同的颜色组成的画面。首次取色后，灯珠显示主色。改变画面可以观察它随取色结果更新。

| 操作 | 现象 |
| --- | --- |
| 短按并松开 BOOT | 等待约 300 ms 确认单击，随即显示已缓存的另一组颜色。 |
| 连续短按两次，间隔少于约 300 ms | 串口记录双击。 |
| 按住 BOOT 约 1 秒 | 切换灯珠开关。一次长按只切换一次，松开后再次长按可切回。 |

## 示例输出

以下是 WT9932P4C61-TINY 的本地仿真串口日志节选。首帧的主色和次色在亮度映射前打印，取色值随画面变化。

```log
I (405) csi_to_rgb: CSI 640x480 RGB565 ready on WT9932P4C61-TINY
I (435) media_color: Scene colors primary=#010802 secondary=#91ECA0
I (925) pipeline: Button single click: secondary
I (1765) pipeline: Button double click
I (3005) pipeline: Button long press: RGB off
I (4305) pipeline: Button single click: primary
I (5545) pipeline: Button long press: RGB on
```

## 本地仿真

使用本地 `esp-emu` v1.2.0。解压发布页的 `esp-emu-1.2.0-examples.tar.gz`，将 `button/pushbutton.wasm` 和 `ws2812/ws2812.wasm` 复制到同一目录，并在该目录创建 `csi_rgb_parts.json`。虚拟按键接 GPIO35，WS2812 接 GPIO51。 [仿真器发布页](https://github.com/espressif/esp-emulator/releases/tag/v1.2.0)

```json
{
  "parts": {
    "button": { "module": "pushbutton.wasm", "pins": { "A": 35 } },
    "strip": { "module": "ws2812.wasm", "pins": { "DIN": 51 } }
  }
}
```

按所选板卡生成合并镜像并启动仿真，加入以下参数。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

```text
--csi-sensor sc2336@0x30 --csi-fps 50
--cosim-board /path/to/csi_rgb_parts.json --control-tcp 127.0.0.1:5556
```

启动后，在另一个终端驱动一次虚拟短按，再查看串口日志。将释放延时改成 `1200` 可测试长按。

```sh
printf '%s\n' 'part button input press' 'part button input release after 150' | nc -w 1 127.0.0.1 5556
```

## 故障排查

- 找不到串口时，检查 FUSB 接线、USB 数据线和 `PORT`。
- 编译提示缺少外设或采集配置时，核对实际板型、`sdkconfig.defaults` 及工程现有 `sdkconfig`。
- 探测不到 SC2336 或未收到帧时，断电后检查摄像头型号、排线方向及插接状态。
- 主色和次色相同时，可将摄像头对准面积相近的两块不同颜色，等待下一次取色。
