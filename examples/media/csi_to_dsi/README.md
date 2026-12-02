| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI CSI 摄像头本地取景示例

本示例将 SC2336 摄像头的中央画面实时显示在 ST7102 竖屏上。摄像头以 552 × 368 RAW10、85 FPS 采集，ESP32-P4 通过 PPA 校正画面比例，向 480 × 640 的屏幕输出 RGB888。WT9932P4C61-TINY 实测每秒提交 **85.00 幅新画面**。 [示例源码](main/csi_to_dsi.c)

## 视频管线

### 节点与数据流

`app_main()` 连接 `media_csi`、`media_ppa` 和 `media_dsi`，启动 CSI 采集后，在当前任务中调用 `wt_pipeline_step()` 逐帧推进管线。 [管线组装](main/csi_to_dsi.c) · [示例组件清单](main/idf_component.yml)

```mermaid
flowchart TB
    sensor["SC2336 摄像头"] -->|"MIPI CSI · 552 × 368 RAW10"| isp["ESP32-P4 CSI / ISP"]
    isp -->|"DMA 写入 552 × 368 RGB888 采集缓冲"| source["Source · media_csi"]
    source -->|"采集帧地址和字节数"| processor["Processor · media_ppa"]
    processor -->|"480 × 640 RGB888 显示帧地址和字节数"| sink["Sink · media_dsi"]
    sink -->|"DSI 扫描 · 约 120 Hz"| panel["ST7102 竖屏"]
```

| 路径 | 数据与缓冲 |
| --- | --- |
| CSI → PPA | ISP 将 RAW10 转为 RGB888。CSI 从三块静态 PSRAM 采集缓冲中借出一帧，像素区共 609,408 字节。 |
| PPA → DSI | PPA 从 DSI 借一块空闲缓冲，一次完成裁剪与缩放，直接写满 921,600 字节。两个节点传递同一块缓冲的地址。 |
| DSI → 屏幕 | DSI 使用三块整屏缓冲。当前帧扫描期间，上一幅已提交的画面可以等待换页，PPA 可以同时绘制下一幅。 |

### 取景范围与帧的归还

SC2336 在中央窗口中保留水平像素间距，垂直方向每两行采样一行。PPA 从坐标 `(1, 1)` 裁取 549 × 366 个样点，对应约 549 × 732 个感光像素的位置，覆盖 3:4 的中央竖向视场。水平按 14/16、垂直按 28/16 缩放，补偿两个方向的采样间距。缩放结果向下取整为 480 × 640，画面保持镜头方向和物体比例。

PPA 写完整帧后，`media_dsi_consume()` 确认上一次换页已交接，再提交当前显示缓冲。本次管线处理完成后，`media_csi_release()` 将输入缓冲归还给 CSI。显示控制器继续从自己的缓冲扫描。 [CSI 源节点](../common_components/media_csi/csi.c) · [PPA 处理节点](../common_components/media_ppa/ppa.c) · [DSI 输出节点](../common_components/media_dsi/dsi.c)

## 如何使用本示例

### 硬件准备

> **接线前请断开所有供电。WT9932P4-TINY 和 WT9932P4X-TINY 的配套屏幕使用异向排线（两端金属触点在相反面），WT9932P4C61-TINY 使用同向排线（两端金属触点在同一面）。选错屏幕排线或插反后上电可能烧毁硬件。请先核对触点、电源与地线的方向。** [厂商排线说明](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html) · [P4C61-TINY 接线图](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/getting_started.html#完整测试)

1. 准备上表中的一块开发板、配套的 SC2336 摄像头和 ST7102 屏幕、各自的排线，以及一根 USB 数据线。
2. 将 SC2336 接到 **MIPI CSI** 摄像头接口，将 ST7102 接到 **MIPI DSI** 显示接口。摄像头排线按对应模组的接线图安装。 [摄像头接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/as_uvc_camera.html)
3. 将电脑连接到开发板的 **FUSB**（USB Serial/JTAG），用于烧录和查看串口日志。BSP 启用 CSI 后先给摄像头上电，等待 100 ms，再启动共享 I²C 总线。 [板卡设备与上电顺序](../../../AGENTS.md#设备组合注册与句柄)

### 配置工程

在已激活 ESP-IDF v6.1 的终端，从仓库根目录进入示例。运行选板命令，按提示输入实际板型的编号。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/media/csi_to_dsi
idf.py set-board
```

示例默认启用 I²C、CSI、DSI、ISP 和 PSRAM。打开传感器时，原厂 720p50 配置允许 ISP 设置 894 行初始曝光。开始采集前，应用加载 720p60 的基础寄存器，再设置 552 × 368 的预览窗口、行长 1588 和帧长 600。取景期间保留自动曝光。 [示例默认配置](sdkconfig.defaults)

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口。按 `Ctrl+]` 退出串口监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 查看取景画面

首帧提交后，背光亮到 50%，串口打印 `First frame presented`。将摄像头对准圆形物体或方格纸，观察屏幕中央的比例，移动物体可观察画面更新。串口约每 5 秒报告一次新画面数和平均帧率。

## 示例输出

以下是 WT9932P4C61-TINY 接 SC2336 和 ST7102 时的实板串口日志节选。

```log
I (1290) csi_to_dsi: WT9932P4C61-TINY: SC2336 85 FPS -> CSI 552x368 RGB888 -> PPA center 549x366 -> 480x640 RGB888 -> ST7102
I (1310) csi_to_dsi: First frame presented
I (6300) csi_to_dsi: Presented 425 frames, 84.83 FPS
I (11310) csi_to_dsi: Presented 426 frames, 85.02 FPS
```

### WT9932P4C61-TINY 实屏结果

取景运行约 60.13 秒，12 个采样窗口共提交 **5,111 幅新画面，平均 85.00 FPS**，各窗口为 84.83～85.02 FPS。期间固件无错误、警告或自行重启。

ST7102 使用 160 MHz PLL 三分频，像素时钟约 53.33 MHz。垂直前肩为 139 行，含消隐的总时序为 562 × 791，理论扫描频率约 **119.97 Hz**。面板可以重复扫描同一幅画面，`Presented` 只统计提交的新画面。相同时序下，DSI 性能示例用三块预填充缓冲实测每秒完成 **119.95 次整屏换帧**。 [DSI 实板测速](../../benchmark/dsi/README.md#wt9932p4c61-tiny-实屏结果)

## 本地仿真

使用本地 `esp-emu` v1.2.0。按所选板型准备合并固件、ROM 和虚拟 eFuse，将下列参数追加到仿真器启动命令中。`csi.ppm` 保存模拟摄像头的输出。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

```text
--psram-size 32M --csi-sensor sc2336@0x30 --csi-fps 85 --csi-frame csi.ppm --cosim-tcp 127.0.0.1:5595
```

在另一终端运行同版本的 DSI 查看器，查看屏幕图像 `preview.png`。 [DSI 查看器](https://github.com/espressif/esp-emulator/blob/v1.2.0/tools/cosim-tcp-dsi-view.py)

```sh
python3 /path/to/esp-emulator/tools/cosim-tcp-dsi-view.py 5595 --out preview.png
```

三款 P4 均在本地仿真中输出 552 × 368 的 CSI 图像和 480 × 640 的屏幕图像。屏幕上的七处色条边界和灰阶起始行与裁剪、缩放后的参照图一致。各板均观察到至少五个连续的 5 秒窗口，固件串口无错误、警告或自行重启。

## 故障排查

- **编译提示缺少外设或传感器配置。** 先核对文首支持表和所选板型，再对照示例默认配置检查工程的 `sdkconfig`，尤其是 SC2336 的两个 RAW10 基础模式、ISP 和 PSRAM。 [示例默认配置](sdkconfig.defaults)
- **无法烧录或看不到日志。** 确认 USB 数据线接在 FUSB，`PORT` 选中的是这块板的 USB Serial/JTAG 串口。
- **摄像头探测失败或迟迟没有首帧。** 确认模组为 SC2336，断电检查 CSI 排线的方向和插接状态。可单独运行 CSI 性能测试，检查摄像头是否持续交帧。 [CSI 采集测速](../../benchmark/csi/README.md)
- **串口已提示首帧，屏幕仍无画面。** 先断电，按本板型号重新核对屏幕排线类型、插接方向和模组型号，再运行彩条示例单独检查显示。 [DSI 彩条示例](../../peripherals/dsi/README.md)
