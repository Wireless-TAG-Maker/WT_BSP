| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI CSI 转高速 USB UVC 示例

本示例将接入 MIPI CSI 的 SC2336 摄像头作为高速 USB 摄像头使用。ESP32-P4 采集图像、使用硬件 JPEG 编码，并通过 HUSB 向主机发送 1920 × 1080、30 FPS 的 MJPEG 视频。

## 视频管线

本示例通过组件清单引用 `examples/media/common_components/` 下的 CSI 采集、JPEG 编码和 UVC 输出组件。应用提供静态缓冲。`sdkconfig.defaults` 将 SC2336 和 UVC 配置为 1080p30，并启用 ISP 自动调校。其他媒体示例可以按需引用这些组件，例如 DVP 采集可接上同一套 JPEG 编码和 UVC 输出。 [示例组件清单](main/idf_component.yml)

### 节点与数据流

`app_main()` 负责初始化、启动采集和启动管线。`pipeline_connect()` 连接三个节点，CSI 采集是 **Source**，硬件 JPEG 编码器是 **Processor**，UVC 输出是 **Sink**。`wt_pipeline_runner` 在后台任务中依次推进节点。 [应用入口](main/csi_to_uvc.c) · [管线组装](main/pipeline.c) · [runner 接口](../../../components/wt_pipeline/include/wt_pipeline_runner.h)

```mermaid
flowchart TB
    sensor["SC2336 摄像头"] -->|"MIPI CSI-2 · RAW8"| isp["ESP32-P4 CSI / ISP"]
    isp -->|"CSI DMA 写入 UYVY 采集缓冲"| camera

    subgraph pipeline["wt_pipeline · 由 wt_pipeline_runner 在后台任务中推进"]
        direction TB
        camera["Source · 摄像头采集"]
        jpeg["Processor · 硬件 JPEG 编码"]
        uvc["Sink · UVC 输出"]
        camera -->|"UYVY 帧地址和字节数"| jpeg
        jpeg -->|"s_jpeg 中的 4:2:2 JPEG"| uvc
    end

    uvc -->|"USB 任务借用并复制 JPEG"| transfer[("s_transfer · USB 发送缓冲")]
    transfer -->|"HUSB 高速等时端点 · UVC MJPEG 负载"| host["主机"]
```

| 路径 | 传输的数据 | 缓冲与接口 |
| --- | --- | --- |
| SC2336 → CSI / ISP | 双通道 MIPI CSI-2 RAW8，1920 × 1080、30 FPS。 | ISP 将 RAW 处理为打包的 YUV422（UYVY），CSI 通过 DMA 写入两个静态 PSRAM 采集缓冲。 |
| 摄像头 Source → JPEG Processor | 一帧 UYVY，共 4,147,200 字节。每两个像素按 `U0 Y0 V0 Y1` 排列，共 4 字节。 | `media_csi_next()` 通过 `wt_pipeline_data_t` 传递采集缓冲的地址和字节数，编码器直接读取这块缓冲。 |
| JPEG Processor → UVC Sink | 一张完整的 4:2:2 JPEG，字节数随画面变化。 | 硬件编码器写入静态 PSRAM 缓冲 `s_jpeg`，把地址和有效长度传给 UVC 节点。 |
| UVC Sink → 主机 | UVC 逐帧发送 JPEG，主机接收 MJPEG 视频流。 | USB 驱动借用当前 JPEG，将有效字节复制到 `s_transfer`，归还借用后从发送缓冲发出。 |

### 帧的借用与归还

1. 应用启动 CSI 采集和 runner，随后启动 USB 设备。UVC 节点收到首张有效 JPEG 时打印分辨率和大小。相机和编码器持续工作，主机开关视频流只控制 UVC 发送。主机未开流时，UVC 节点直接丢弃收到的 JPEG。
2. 硬件编码完成后，管线先调用 `media_csi_release()` 归还原始 UYVY 帧，再将 JPEG 交给 UVC 节点。CSI 可以继续向已归还的采集缓冲写入后续帧。
3. UVC 节点等待 USB 驱动归还正在借用的 JPEG，确保复制期间 `s_jpeg` 有效。归还后编码器可以复用 `s_jpeg`，USB 则从独立的 `s_transfer` 发送上一帧。 [CSI 采集](../common_components/media_csi/csi.c) · [JPEG 编码](../common_components/media_jpeg_encoder/jpeg_encoder.c) · [UVC 取帧与归还](../common_components/media_uvc/uvc_output.c)

## 如何使用本示例

### 硬件准备

- 准备上表中的任一开发板、与该板卡硬件版本配套的 SC2336 MIPI CSI 摄像头模组及排线，以及 USB 数据线。同时查看串口日志和视频时，准备两根 USB 数据线。
- 断开所有供电，按板卡和模组资料核对排线触点方向、引脚顺序及电源和地线，再将模组接到 MIPI CSI 摄像头接口。排线接反可能损坏模组。 [P4-TINY 接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4-TINY/as_uvc_camera.html) · [P4C61-TINY 接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/as_uvc_camera.html) · [P4X-TINY 硬件工程](https://oshwhub.com/tiny-development-board-studio/wt9932p4-tiny-2)
- 使用板卡的 **FUSB**（USB Serial/JTAG）接口烧录固件和查看日志。使用 **HUSB** 接口将板卡作为 USB 摄像头接到电脑。

`wt_bsp_init()` 按板卡配置使能摄像头模组，等待至少 100 ms 后再创建共享 I²C0。模组在 I²C0 使用期间保持使能，应用取得 CSI 和 I²C0 句柄后打开摄像头。 [板卡上电与共享总线约定](../../../AGENTS.md#设备组合注册与句柄)

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。如果已有 `sdkconfig`，且其中的视频档位、ISP 自动调校或 PSRAM XIP 配置与示例不同，先将该文件重命名为 `sdkconfig.backup`。运行 `idf.py set-board` 后，按提示输入实际板卡的编号，再执行构建。工程启用 BSP 的 I²C 和 CSI 功能，在 PSRAM 放置静态帧缓冲，并通过 PSRAM XIP 在启动时载入应用的指令和只读数据。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/media/csi_to_uvc
idf.py set-board
```

### 构建与烧录

选板完成后，在同一目录构建并烧录。将 `PORT` 换成 FUSB 对应的串口。按 `Ctrl+]` 可退出串口监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 查看视频

将 HUSB 接到电脑。打开系统相机应用或 OBS，选择 `Wireless-Tag CSI Camera`，使用 1920 × 1080、30 FPS。macOS 的相机列表也可能显示为 `UVC CAM1`。需要确认高速枚举时，可在 macOS 的「系统信息 → USB」查看设备速度，或在 Linux 运行 `lsusb -t` 检查该设备是否显示 `480M`。

480 Mb/s 表示 USB 链路协商速率。MJPEG 单帧大小随画面内容变化。编码质量上限为 80，编码器根据刚完成的帧调整后续帧的质量，目标是将单帧控制在约 224 KiB，为 30 FPS 的 USB 等时发送留出余量。实际接收帧率请在主机端测量。

在 WT9932P4C61-TINY 上，macOS 主机通过 HUSB 实收 900 帧，按帧时间戳计算为 **30.00 FPS**。

## 示例输出

以下是 WT9932P4C61-TINY 的本地仿真串口日志节选。USB 就绪和首帧编码分别记录，JPEG 大小随画面内容变化。

```log
I (438) sc2336: Detected Camera sensor PID=0xcb3a
I (441) usbd_uvc: UVC Device Start, Version: 1.3.1
I (441) usb_uvc: UVC ready on HUSB: 1920x1080 MJPEG at 30 FPS
I (506) media_uvc: First JPEG frame: 1920x1080, 67935 bytes
```

## 本地仿真

本地运行使用 `esp-emu` v1.2.0。构建后，按所选板卡的 ESP32-P4 仿真参数启动，并在 `esp-emu` 命令中加入 `--csi-sensor sc2336@0x30 --csi-fps 30`。通过串口日志检查固件启动、传感器探测和首帧编码。 [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数) · [仿真器发布页](https://github.com/espressif/esp-emulator/releases/tag/v1.2.0)

该版本的虚拟 USB 主机仅对缓冲 DMA 模式建立连接，本示例的 TinyUSB 使用 FIFO 模式。UVC 枚举、高速协商和主机端视频播放通过实板 HUSB 验证。

## 故障排查

- 找不到烧录串口时，检查 FUSB 接线、USB 数据线和 `PORT`。
- CSI 探测失败时，核对所选板型和模组是否为 SC2336。断电后检查模组供电和 CSI 排线的插接状态，再重新启动。
- 主机没有显示 USB 摄像头时，检查 HUSB 接线。出现 USB 全速连接时，将 HUSB 通过支持高速 USB 2.0 的数据线直连到电脑，并重新检查链路速率。
- 主机找到了摄像头但无法打开视频时，关闭其他正在使用同一摄像头的程序，并核对主机应用是否选择了 1920 × 1080、30 FPS 的 MJPEG 格式。
