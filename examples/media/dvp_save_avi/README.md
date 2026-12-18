| Supported Targets | WT9932S31-TINY |
| ----------------- | -------------- |

# DVP 保存 AVI

示例上电后自动录制约 10 秒。GC2145 通过 DVP 输出 1280 × 720、标称 30 FPS 的 UYVY 图像。ESP32-S31 用硬件编码 JPEG，再封装为 AVI 保存到 microSD。串口报告实际保存帧率，录制结束后卸载 SD 卡。

## 视频管线

应用在 CPU0 打开并启动 DVP，随后推进管线。DVP 在两块静态 PSRAM 缓冲中提供 UYVY 帧，每帧 1,843,200 字节。硬件编码结束后，管线归还采集缓冲。AVI 节点输出文件头、帧块和索引，SD 节点将这些字节复制到静态 2 MiB PSRAM 流缓冲。CPU1 的写卡任务使用片内 DMA 缓冲，每批最多写入 16 KiB。流缓冲满时，管线等待写卡任务腾出空间。 [应用入口](main/dvp_save_avi.c) · [管线组装](main/pipeline.c) · [SD 写入](../common_components/media_sdcard/sdcard_sink.c)

```mermaid
flowchart LR
    sensor["GC2145"] -->|"8 位 DVP · 720p30 UYVY"| source["DVP 源节点"]
    source -->|"借用 UYVY 帧"| jpeg["硬件 JPEG 编码"]
    jpeg -->|"完整 JPEG 帧"| avi["AVI 封装"]
    avi -->|"文件头、帧块、索引"| queue["SD 流缓冲"]
    queue -->|"连续字节"| writer["CPU1 写卡任务"]
    writer -->|"每批最多 16 KiB"| file[("REC00001.AVI")]
```

达到录像限额后，DVP 源节点报告结束。应用继续推进管线，提交剩余 JPEG 和 AVI 索引，再停止 DVP。AVI 节点按实际帧间隔生成最终文件头，写卡任务排空流缓冲后回填文件头，再同步、关闭并改名。 [AVI 封装](../common_components/media_avi/avi_muxer.c)

SDMMC 请求四线 40 MHz，实际总线时钟以串口日志为准。JPEG 质量固定为 75，`target_frame_bytes` 设为 0，关闭按帧大小自动调节质量的功能。画面内容和卡片的写入延迟会影响实际保存帧率。 [JPEG 编码](../common_components/media_jpeg_encoder/jpeg_encoder.c) · [SDMMC 吞吐量测试](../../benchmark/sdmmc/README.md)

## 如何使用本示例

### 硬件准备

- 准备 WT9932S31-TINY、CKS-K210-GC3.1（GC2145）摄像头模组及配套排线、一张有可用空间的 FAT16 或 FAT32 microSD 卡，以及一根 USB 数据线。
- 断开供电，按板卡和模组的接口标识核对排线方向，将模组接入板上的 DVP FPC。 [板卡接线](../../../components/wt_bsp/boards/WT9932S31-TINY/board.json) · [DVP 接线详情](../../benchmark/dvp/README.md#硬件准备)
- 插入 microSD 卡，使用 **J2 USB Serial/JTAG** 烧录固件和查看串口日志。录制完成后取卡并在电脑上打开 AVI 文件。 [SDMMC 板载接线与供电](../../peripherals/sdmmc/README.md#板载接线与供电)

### 配置、构建与烧录

示例启用板载 I²C、DVP、SDMMC、250 MHz PSRAM 和外部静态缓冲。保持双核 FreeRTOS，`app_main` 固定在 CPU0，以便 DVP 的打开、启停和清理都在同一核心完成。 [示例默认配置](sdkconfig.defaults)

在已激活 ESP-IDF v6.1 的终端进入工程，运行 `set-board` 后选择 WT9932S31-TINY。

```sh
cd examples/media/dvp_save_avi
idf.py --preview set-board
```

选板成功后在同一目录构建和烧录。将 `PORT` 换成 J2 对应的串口，按 `Ctrl+]` 退出监视器。

```sh
idf.py --preview build
idf.py --preview -p PORT flash monitor
```

### 录制与播放

应用每次上电或复位录制一段，达到 10 秒或 300 帧即收尾。空卡上的第一段录像命名为 `REC00001.AVI`。应用先独占创建同编号的 `.TMP`，同步和关闭成功后改为 `.AVI`。已有成品或临时文件的编号会被跳过，写入失败时保留临时文件。

看到 `SD card unmounted` 后可以取卡，用支持 MJPEG AVI 的播放器打开文件。串口报告保存帧数、首尾帧间隔内的实际帧率、流缓冲峰值、生产者累计等待时间及流缓冲排空时间。

## 示例输出

以下是 WT9932S31-TINY 使用 ESP-IDF v6.1.1 的实板日志节选。示例按 720p30 录制，实际保存帧率以串口为准。

```log
I (1171) dvp_save_avi: Capture/JPEG on CPU0, SD writer on CPU1
I (1243) dvp_save_avi: SD bus: 4-bit, 38461 kHz
I (2877) dvp_save_avi: Recording /sdcard/REC00061.AVI: 1280x720 at 30 FPS
I (13051) dvp_save_avi: Saved /sdcard/REC00061.AVI: 298 frames, 9.90 s, 29864708 JPEG bytes, 30.01 FPS
I (13051) dvp_save_avi: SD buffer peak: 1058948 bytes, producer wait: 0.00 ms, drain: 22.38 ms
I (13052) dvp_save_avi: SD card unmounted
```

## 本地仿真

使用 `esp-emu` v1.2.0 的 ESP32-S31 模型与合并固件，连接 GC2145 的 SCCB 模型到 I²C0 地址 `0x3c`。用 `--camera-frames /path/to/frame.uyvy --camera-format uyvy --camera-size 1280x720 --camera-fps 30` 提供测试画面，再用 `--sd /path/to/card.img,slot=0` 接入一份可写 FAT 卡镜像的副本。固件会自动录制，可以从镜像提取生成的 AVI 验证。 [板卡仿真](../../../README.md#板卡仿真) · [DVP 仿真参考](../dvp_to_uvc/README.md#示例输出)

## 故障排查

- 找不到串口时，检查 J2 接线、USB 数据线和 `PORT`。
- 编译提示配置不匹配时，核对选板、双核 FreeRTOS、CPU0 和 `sdkconfig.defaults` 中的外设选项。
- GC2145 探测失败或取帧超时时，断电检查模组、排线方向和插接状态。正确识别的传感器 PID 为 `0x2145`。
- microSD 挂载或写入失败时，确认卡片插牢、有剩余空间并采用 FAT16 或 FAT32 格式。
