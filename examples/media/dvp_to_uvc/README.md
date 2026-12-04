| Supported Targets | WT9932S31-TINY |
| ----------------- | -------------- |

# DVP 转高速 USB UVC 示例

本示例将 WT9932S31-TINY 的 GC2145 摄像头作为高速 USB 摄像头使用。GC2145 通过 DVP 输出 1280×720、标称 30 FPS 的 UYVY 图像。ESP32-S31 进行硬件 JPEG 编码，再通过 J1 向电脑输出 MJPEG 视频。

## 视频管线

```mermaid
flowchart LR
    sensor["GC2145 · DVP"] -->|"720p30 UYVY"| source
    subgraph pipeline["wt_pipeline_runner"]
        direction LR
        source["DVP 源节点"] -->|"UYVY 地址和长度"| jpeg["JPEG 处理节点"]
        jpeg -->|"JPEG 地址和长度"| usb["UVC 输出节点"]
    end
    usb -->|"J1 · 高速等时 MJPEG"| host["主机"]
```

应用提供静态对象、任务栈和 DMA 缓冲。`pipeline_connect()` 按图中的顺序组织节点。`app_main()` 在 CPU0 打开并启动 DVP，随后启动 runner 和 USB。`UVC ready on J1` 表示 USB 已初始化。首个 JPEG 到达 UVC 节点时，该节点记录分辨率和字节数。 [节点连接](main/pipeline.c) · [应用入口](main/dvp_to_uvc.c)

- **DVP** 通过 `next/release` 借出和回收静态 PSRAM 采集缓冲。每帧 UYVY 为 1,843,200 字节，两块缓冲交替用于 DMA。
- **JPEG** 在 `push()` 中同步编码到独立的静态 JPEG 缓冲，使用 4:2:2 采样和质量 60。编码函数返回后，管线立即调用 DVP 的 `release()` 归还原始帧。接下来管线通过 `pull()` 取出 JPEG 的地址和实际长度，再传给 UVC。
- **UVC** 当主机开流时接收 JPEG。USB 驱动把借来的字节复制到专用发送缓冲后归还，编码器随后可以复用 JPEG 缓冲。等待主机取帧的时间有限，超时可以撤回还未借出的 JPEG。主机停流时，已经借出的 JPEG 等复制完成后归还，采集和 runner 由应用继续运行。 [JPEG 节点](../common_components/media_jpeg_encoder/jpeg_encoder.c) · [UVC 节点](../common_components/media_uvc/uvc_output.c)

## 如何使用本示例

### 硬件准备

准备 WT9932S31-TINY、CKS-K210-GC3.1（GC2145）摄像头模组和两根 USB 数据线。断电后按板卡接口和模组标识确认排线方向，再接入板上的 DVP FPC。GPIO0 和 GPIO1 分别用作 SCCB 的 SDA 和 SCL。 [板卡接线](../../../components/wt_bsp/boards/WT9932S31-TINY/board.json)

| 接口 | 用途 |
| --- | --- |
| J2 USB Serial/JTAG | 烧录固件并查看串口日志。 |
| J1 高速 USB OTG | 接到电脑作为 UVC 摄像头。 |

### 配置工程

在已激活 ESP-IDF v6.1 的终端，从仓库根目录进入示例。运行 `idf.py set-board` 后按提示选择 WT9932S31-TINY。

```sh
cd examples/media/dvp_to_uvc
idf.py set-board
```

示例默认启用 I²C、DVP、250 MHz PSRAM 和外部静态缓冲，向主机公布单路 1280×720、30 FPS 的高速等时 MJPEG。 [示例默认配置](sdkconfig.defaults)

### 构建与烧录

看到 `Selected` 后，在同一目录构建，将 `PORT` 换成 J2 对应的串口。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 查看视频

串口出现 `UVC ready on J1` 后，将 J1 接到电脑，在系统相机应用或 OBS 选择 `Wireless-Tag DVP Camera`。主机也可能将它列为 `UVC CAM1`。选用 MJPEG 1280×720 档，主机实收帧率以应用的测量结果为准。

## 示例输出

以下为 WT9932S31-TINY 的本地仿真日志节选。JPEG 字节数随画面内容变化。

```log
I (747) wt_bsp_dvp_gc2145: GC2145 PID=0x2145, configured for 1280x720 UYVY
I (748) usbd_uvc: UVC Device Start, Version: 1.3.1
I (748) dvp_to_uvc: UVC ready on J1: 1280x720 MJPEG at 30 FPS
I (863) media_uvc: First JPEG frame: 1280x720, 134124 bytes
```

本地仿真用 GC2145 的 SCCB 模型和 720p30 UYVY 帧源验证传感器探测、采集启动、首帧编码和 UVC 初始化。esp-emu v1.2.0 的虚拟 USB 主机支持 buffer DMA 模式，本示例使用 TinyUSB FIFO 模式，主机枚举和视频播放需通过 J1 实板验证。 [本地仿真验收](../../../AGENTS.md#本地仿真验收)

## 故障排查

- 编译报缺少 DVP、I²C 或 CPU0 配置时，核对页首板型并重新选板，再检查示例的默认配置。
- GC2145 探测或首帧编码失败时，断电检查模组、排线方向和插接状态。正常探测的传感器 PID 为 `0x2145`。
- 串口报告就绪而电脑未显示摄像头时，检查 J1 的连接及数据线是否支持高速 USB。
