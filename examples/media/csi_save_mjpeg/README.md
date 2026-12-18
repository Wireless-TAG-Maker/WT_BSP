| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI CSI 保存 MJPEG

示例上电后自动录制约 10 秒。SC2336 使用 1280 × 720、30 FPS 采集档位，ESP32-P4 将画面编码为 JPEG，按帧顺序写入同一个原始 MJPEG 文件。录制完成后串口报告实际保存帧率，应用随后卸载 SD 卡。

## 视频管线

JPEG 编码节点输出完整的 JPEG 帧，SD 节点在回调内把借用数据复制进流缓冲。录制时限到达后，应用让 CSI 源节点报告结束，管线提交剩余的 JPEG 帧。写卡任务排空流缓冲后同步、关闭并改名。 [管线组装](main/pipeline.c)

```mermaid
flowchart LR
    sensor["SC2336"] -->|"CSI-2 RAW8"| isp["CSI 与 ISP"]
    isp -->|"UYVY 采集帧"| camera["CSI 源节点"]
    camera -->|"借用 UYVY 帧"| jpeg["硬件 JPEG 编码"]
    jpeg -->|"完整 JPEG 帧"| sd["media_sdcard · StreamBuffer"]
    sd -->|"连续字节"| writer["写卡任务"]
    writer -->|"按 16 KiB 合并写入"| file[("MJP00001.MJPEG")]
```

三款板卡均使用固定的 JPEG 质量值 75，单帧大小随画面内容变化。编码完成后，管线将 UYVY 帧归还给 CSI。SD 节点把 JPEG 帧复制到 2 MiB 的静态 PSRAM 流缓冲。写卡任务用片内 DMA 缓冲按 16 KiB 合并写入，SDMMC 请求四线 40 MHz。流缓冲写满时，管线等待写卡任务腾出空间。 [JPEG 编码](../common_components/media_jpeg_encoder/jpeg_encoder.c) · [SD 写入](../common_components/media_sdcard/sdcard_sink.c) · [SDMMC 吞吐量测试](../../benchmark/sdmmc/README.md)

## 如何使用本示例

### 硬件准备

- 准备上表中的任一开发板、配套的 SC2336 MIPI CSI 模组和排线、一张有可用空间的 FAT16 或 FAT32 microSD 卡及一根 USB 数据线。
- 断开所有供电，核对排线触点方向和引脚顺序，再将模组接到 MIPI CSI 接口。接反可能损坏模组。 [P4-TINY 接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4-TINY/as_uvc_camera.html) · [P4C61-TINY 接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/as_uvc_camera.html) · [P4X-TINY 开源硬件工程](https://oshwhub.com/tiny-development-board-studio/wt9932p4-tiny-2)
- 插入 microSD 卡，使用 **FUSB**（USB Serial/JTAG）连接电脑以烧录固件和查看串口日志。

**WT9932P4-TINY 和 WT9932P4X-TINY 出厂未焊接 J5 microSD 卡槽。** 使用前按硬件资料补焊 J5 卡槽和配套阻容。 [P4X-TINY 开源硬件工程](https://oshwhub.com/tiny-development-board-studio/wt9932p4-tiny-2) · [SDMMC 板载接线与供电](../../peripherals/sdmmc/README.md#板载接线与供电)

### 配置、构建与烧录

示例要求双核 FreeRTOS，并将 `app_main` 绑定到一个核。默认由 CPU0 运行采集和 JPEG 编码，CPU1 写卡。如果在 `menuconfig` 的 `Main task core affinity` 中选择 CPU1，写卡任务会绑定到 CPU0。

在已激活 ESP-IDF v6.1 的终端进入工程目录，运行 `set-board` 后选择实际板型。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/media/csi_save_mjpeg
idf.py set-board
```

看到选板成功提示后，在同一目录构建并烧录。将 `PORT` 换为 FUSB 串口。按 `Ctrl+]` 退出监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

### 录制与播放

应用每次上电或复位录制一段，达到 10 秒或 300 帧时停止。空卡上第一个录像命名为 `MJP00001.MJPEG`。同编号的成品或临时文件会被跳过。录制期间写入 `.TMP`，同步和关闭成功后改为 `.MJPEG`。写入失败时保留临时文件。看到 `SD card unmounted` 后可以取卡。

原始 MJPEG 文件由完整 JPEG 帧顺序组成。播放时用串口报告的实际保存帧率替换命令里的 `30`。

```sh
ffplay -f mjpeg -framerate 30 MJP00001.MJPEG
```

串口同时报告流缓冲峰值、管线等待写入空间的累计时间，以及收尾时排空流缓冲的耗时。

## 示例输出

三款板卡在 esp-emu v1.2.0 中各录制了 300 帧。FFmpeg 完整解码了三份 1280 × 720 成品，帧数与串口记录一致。以下是 WT9932P4C61-TINY 的仿真日志节选。

```log
I (431) csi_save_mjpeg: Capture/JPEG on CPU0, SD writer on CPU1
I (451) csi_save_mjpeg: SD bus: 4-bit, 40000 kHz
I (457) csi_save_mjpeg: Recording /sdcard/MJP00001.MJPEG: 1280x720 at 30 FPS
I (10507) csi_save_mjpeg: Saved /sdcard/MJP00001.MJPEG: 300 frames, 9.97 s, 9505591 JPEG bytes, 30.00 FPS
I (10507) csi_save_mjpeg: SD buffer peak: 32299 bytes, producer wait: 0.00 ms, drain: 0.00 ms
I (10507) csi_save_mjpeg: SD card unmounted
```

### WT9932P4C61-TINY 早期实板结果

以下结果使用早期的 128 KiB 流缓冲配置。在 SC2336 720p30、四线 SDMMC 40 MHz 下，连续三次复位后录制首段。分别保存了 300、298 和 298 帧，实际保存帧率为 **30.00、29.80、29.80 FPS**，平均 **29.87 FPS**。三次均正常卸载 SD 卡。

三次的流缓冲峰值均达到 128 KiB，管线等待写入空间累计约 317–450 ms。具体保存帧率取决于录像画面和卡的写入延迟。

## 本地仿真

按所选板卡生成合并镜像并启动本地 `esp-emu`。在启动参数中加入下列选项，使用可写 FAT 镜像的副本。固件会自动录制，生成的文件可从镜像中提取。 [板卡仿真](../../../README.md#板卡仿真) · [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

```text
--csi-sensor sc2336@0x30 --csi-fps 30 --sd /path/to/card.img,slot=0
```

## 故障排查

- 找不到烧录串口时，检查 FUSB 接线、USB 数据线和 `PORT`。
- 摄像头探测失败或未收到帧时，核对所选板型和 SC2336 模组，断电后检查排线方向及插接状态。
- 挂载失败时，确认卡已插好且采用 FAT16 或 FAT32 格式。WT9932P4-TINY 和 WT9932P4X-TINY 还需确认 J5 卡槽及配套阻容已焊接。
- 写入失败时，检查卡片剩余空间。实际保存帧率以串口结果为准。 [SDMMC 吞吐量测试](../../benchmark/sdmmc/README.md)
