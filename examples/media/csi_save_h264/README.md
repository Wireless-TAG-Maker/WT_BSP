| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# MIPI CSI 保存 H.264

上电后，开发板使用 SC2336 的 1920 × 1080、30 FPS 模式采集约 10 秒画面，通过 ESP32-P4 硬件编码器生成 H.264 Annex B 裸码流，写入 microSD 卡。目标码率为 8 Mb/s，每段录像预计占用约 10 MB，实际大小随画面变化。

## 视频管线

```mermaid
flowchart LR
    sensor["SC2336"] -->|"CSI-2 RAW8"| isp["ISP"]
    isp -->|"1920 × 1080 YUV420"| csi["CSI 源节点"]
    csi -->|"借用 OUYY / EVYY 帧"| h264["media_h264_encoder"]
    h264 -->|"每帧一个 Annex B 访问单元"| sd["media_sdcard"]
    sd -->|"StreamBuffer 连续字节"| task["另一 CPU 核的写卡任务"]
    task -->|"四线 SDMMC"| file[("VID00001.h264")]
```

应用提供三块对齐的 PSRAM 采集缓冲。ISP 每帧写 1080 行，编码器按 16 行宏块读取，缓冲区实际预留 1088 行。管线在编码器用完原始帧后归还 CSI 缓冲，写卡节点把输出字节复制进 512 KiB 的静态 StreamBuffer。流缓冲满时，管线等待写卡任务腾出空间。 [管线组装](main/pipeline.c) · [H.264 编码节点](../common_components/media_h264_encoder/h264_encoder.c) · [异步写卡节点](../common_components/media_sdcard/sdcard_sink.c)

首个 IDR 关键帧前带有解码所需的 SPS 和 PPS。到达时限后，源节点报告输入结束，管线排空待写的编码数据。写卡任务同步并关闭临时文件，改名成功后，串口才打印成品路径、帧数和实际保存帧率。

## 如何使用本示例

### 硬件准备

- 准备上表中的一块开发板、匹配的 SC2336 CSI 摄像头、FAT16 或 FAT32 microSD 卡及 USB 数据线。请预留至少一段录像所需的空间。
- 断开供电，按对应板型核对摄像头排线触点方向和引脚顺序，再将模组接到 MIPI CSI 接口。接反可能损坏模组。 [P4-TINY 接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4-TINY/as_uvc_camera.html) · [P4C61-TINY 接线说明](https://wiki.wireless-tag.com/docs/zh/WT9932P4C61-TINY/as_uvc_camera.html)
- 插入 microSD 卡，经 **FUSB**（USB Serial/JTAG）连接电脑。示例使用四线 SDMMC，以高速模式请求 40 MHz。

**WT9932P4-TINY 和 WT9932P4X-TINY 出厂未焊接 J5 microSD 卡槽。** 运行前请根据对应硬件版本补焊卡槽和配套阻容。 [P4X-TINY 开源硬件工程](https://oshwhub.com/tiny-development-board-studio/wt9932p4-tiny-2) · [SDMMC 板载接线与供电](../../peripherals/sdmmc/README.md#板载接线与供电)

### 配置、构建与烧录

在已激活 ESP-IDF v6.1 的终端进入示例目录，运行选板命令并选择实际板型。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/media/csi_save_h264
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

将 `PORT` 替换为 FUSB 串口。保留双核 FreeRTOS 配置并将主任务固定到一个核，写卡任务会使用另一个核。默认由 CPU0 采集和编码、CPU1 写卡。

### 录制、播放与检查

每次复位录制一段。第一段使用 `VID00001.TMP`，成功后改名为 `VID00001.h264`。已有的成品和临时文件都会占用其编号，后续录制自动选择空闲编号。等串口输出 `SD card unmounted` 后再取卡。

用播放器打开卡中的文件，或使用 FFmpeg 检查编码类型、可见分辨率、解码帧数与整段解码结果。

```sh
ffplay -f h264 -framerate 30 VID00001.h264
ffprobe -v error -f h264 -count_frames -select_streams v:0 \
  -show_entries stream=codec_name,width,height,nb_read_frames VID00001.h264
ffmpeg -v error -xerror -f h264 -i VID00001.h264 -f null -
```

裸码流携带编码器标称帧率。评估实际保存速度时，用串口记录的首末帧时间与帧数计算，并与 `nb_read_frames` 核对。

## WT9932P4C61-TINY 实机结果

在 WT9932P4C61-TINY（ESP32-P4 v3.2）上，默认配置使用 200 MHz PSRAM、512 KiB 写卡流缓冲和四线 40 MHz SDMMC。一次约 10 秒的录像保存了 239 帧。将文件从卡上读回，主机与开发板计算的 CRC32 均为 `2aecc285`，FFmpeg 完整解码出 239 帧 1920 × 1080 的画面。

```log
I (11190) csi_save_h264: Saved /sdcard/VID00001.h264: 239 frames, 9.93 s, 8220027 H.264 bytes, 23.96 FPS
I (11190) csi_save_h264: SD buffer peak: 524288 bytes, producer wait: 1431.82 ms, drain: 0.01 ms
```

`producer wait` 是管线在流缓冲写满后累计等待空位的时间。写卡任务运行在 CPU1，每次向文件提交 512 字节。流缓冲写满后，CPU0 要等 CPU1 腾出空间才能取下一帧。同一配置再次录制时，等待缩短到 69 ms，实际保存帧率升至 27.83 FPS。两段录像都用满了 512 KiB 缓冲。

下面是在同一块板和同一张卡上，用临时参数做的对照。采集模式、8 Mb/s 目标码率和四线 40 MHz SDMMC 一致。

| PSRAM | 写卡流缓冲 | 录制时长 | 成品帧数 | 实际保存帧率 | 等待缓冲空位 | 停采后排空缓冲 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 200 MHz | 4 MiB | 10 秒 | 280 | 28.05 FPS | 0 ms | 149 ms |
| 250 MHz | 512 KiB | 10 秒 | 288 | 28.93 FPS | 327 ms | < 1 ms |
| 250 MHz | 4 MiB | 10 秒 | 298 | 29.91 FPS | 0 ms | 47 ms |
| 250 MHz | 4 MiB | 30 秒 | 836 | 27.89 FPS | 2000 ms | 5763 ms |

30 FPS 留给每帧的时间是 33.33 ms。在单独计时的录像中，`esp_h264_enc_process()` 平均每帧用时在 200 MHz 下是 35.15 ms，在 250 MHz 下是 33.00 ms。该计时包含输入缓存同步、硬件编码和等待完成。

30 秒录像写入 28,132,060 字节，从开始录制到成品关闭共 35.83 秒，整段平均约 0.79 MB/s。将 250 MHz、4 MiB 两组录像从卡上读回，FFmpeg 分别完整解码出 298 和 836 帧，与板端计数一致。4 MiB 缓冲能吸收短时的写卡延迟，长录时仍有积压。相同硬件另做的 16 KiB 合并写入对照，在两个 PSRAM 频率下均发生 SDMMC 多块写入失败，驱动查询已写入的块数时超时。

## 本地仿真

按所选板型准备启动镜像和虚拟 eFuse。向本机 `esp-emu` 提供 SC2336 与单独的可写 FAT 卡镜像，避免上一次录像占用磁盘空间。 [板卡仿真](../../../README.md#板卡仿真) · [P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

```text
--csi-sensor sc2336@0x30 --csi-fps 30 --sd /path/to/card.img,slot=0
```

三个支持板型在 esp-emu v1.2.0 中各保存了 300 帧，按首末帧间隔统计为 30.00 FPS。三份成品均通过 FFmpeg 全片解码，分辨率为 1920 × 1080。观察期内三组固件日志均无错误、警告或重启。以下是 WT9932P4C61-TINY 仿真日志节选，卡上已有第一段录像。

```log
I (462) csi_save_h264: SD bus: 4-bit, 40000 kHz
I (466) csi_save_h264: Recording /sdcard/VID00002.h264: 1920x1080 at 30 FPS
I (10525) csi_save_h264: Saved /sdcard/VID00002.h264: 300 frames, 9.97 s, 367994 H.264 bytes, 30.00 FPS
I (10525) csi_save_h264: SD card unmounted
```
