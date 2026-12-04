| Supported Targets | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | ------------- | ---------------- | -------------- |

# 在 MIPI DSI 屏幕上播放内嵌 MP4 动画

接好配套 ST7102 竖屏并上电，屏幕会循环播放一秒紫花上的蜜蜂和一秒奔跑的赛马。随工程提供的 MP4 为 480 × 640、60 FPS，共 120 帧。构建时，电脑将 MP4 转成 MJPEG 并编入固件。播放时，ESP32-P4 从 Flash 逐帧读取并硬件解码，开发板只需连接屏幕。 [示例素材](assets/animation.mp4) · [播放代码](main/mjpeg_to_dsi.c)

## 如何使用

> **接线前请断电。WT9932P4-TINY、WT9932P4X-TINY 使用异向排线，两端金属触点在相反面。WT9932P4C61-TINY 使用同向排线，两端金属触点在同一面。选错或插反排线后上电可能烧毁硬件。请核对电源、地线与触点方向。** [DSI 接线说明](../../peripherals/dsi/README.md#板卡接线与亮度控制)

接好屏幕，用 FUSB 连接电脑。准备 ESP-IDF v6.1 和 FFmpeg，并在同一终端确认可以运行 `ffmpeg -version` 和 `ffprobe -version`。从仓库根目录进入示例，先选实际板卡，再构建烧录。将 `PORT` 换成 FUSB 串口。 [FFmpeg 下载](https://ffmpeg.org/download.html)

```sh
cd examples/media/mjpeg_to_dsi
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

三款板的树莓派 DSI 接口均未引出背光 PWM，配套屏的物理亮度取决于模组接线。 [板卡接线与亮度控制](../../peripherals/dsi/README.md#板卡接线与亮度控制)

## 素材帧率与屏幕刷新率

构建时，转换器读取 MP4 的帧率并写入固件。本示例将 ST7102 配置为约 60 Hz 扫描，应用只在下一张视频帧到期时才推进一次管线。保持上一张画面期间，面板控制器继续扫描同一块缓冲，无需再次解码。

| MP4 素材 | 应用送出新画面的间隔 | 同一画面约显示几次扫描 |
| --- | --- | --- |
| 30 FPS | 33.33 ms | 2 次 |
| 60 FPS | 16.67 ms | 1 次 |
| 120 FPS，构建时抽取 60 FPS | 16.67 ms | 1 次 |

59.94 FPS 等分数帧率保留为分子和分母，例如 `60000/1001`。固件使用绝对时刻排帧，将不足一个系统 tick 的余量累积到后续帧。素材超过 60 FPS 时，转换器按时间戳抽取 60 FPS，保持播放时长。可变帧率素材按视频轨的平均帧率转换成固定节奏。 [转换脚本](tools/mp4_to_mjpeg.py) · [播放器](main/mjpeg_to_dsi.c)

## 换成自己的短片

用自己的 MP4 替换 `assets/animation.mp4`，重新运行 `idf.py build` 并烧录。转换器选取第一个视频轨，跳过封面和音频，按显示宽高比等比缩放并居中补白，再逐帧编码为 480 × 640 的基线 JPEG。构建系统自动更新帧表、帧率和内嵌数据。 [构建规则](main/CMakeLists.txt)

生成的 `animation.mjpeg` 和 `animation_frames.h` 位于 `build/esp-idf/main/animation/`。前者是连续的 JPEG 帧，后者记录帧率、每帧的起点和整个帧流的终点。默认样片展开为约 2.42 MiB 的 MJPEG，与应用共用 8 MiB 的 `factory` 分区。换片后若构建提示分区容量不足，可缩短片长，或根据板上 Flash 容量调整分区。已有工程配置如仍使用其他分区表，可通过 `idf.py menuconfig` 在 `Partition Table` 中选择自定义 CSV 文件 `partitions.csv`。 [示例分区表](partitions.csv) · [默认配置](sdkconfig.defaults)

## 播放管线

```mermaid
flowchart LR
    flash["源节点 · 内嵌 MJPEG"] -->|"一张 JPEG 的 Flash 地址和长度"| jpeg["处理节点 · media_jpeg_decoder"]
    jpeg -->|"已写满的 480 × 640 RGB888 缓冲"| dsi["输出节点 · media_dsi"]
    dsi -->|"MIPI DSI"| panel["ST7102"]
```

1. **取帧。** 源节点使用两个相邻偏移量，借出 Flash 中一张完整 JPEG 的只读视图。最后一张送出后，索引回到零。这条直接读取 Flash 压缩数据的路径使用默认的未加密 Flash 配置。 [源节点](main/mjpeg_to_dsi.c)
2. **解码。** JPEG 节点从下游借一块空闲的面板缓冲，直接写入 RGB888 像素。单帧解码后占 900 KiB，按 B、G、R 字节顺序存放。 [JPEG 解码节点](../common_components/media_jpeg_decoder/jpeg_decoder.h)
3. **显示。** DSI 节点轮换使用三块面板缓冲，在 DMA 帧边界交接已完成的画面。 [DSI 节点](../common_components/media_dsi/dsi.h)

## WT9932P4C61-TINY 实板结果

在配套 ST7102 上，正式固件连续播完默认样片 12 轮，每轮 120 帧，共提交 1,440 帧。相邻两轮完成日志相隔 2,000～2,001 ms，观察期间无错误、警告或自行重启。

为测量屏幕的实际换帧，使用同一份样片，在 DSI 的 DMA 帧边界核对选中的缓冲、视频帧号和四行像素的校验值。五个连续窗口共计 25.005 秒，1,500 次扫描均选中了下一幅画面，**实际换帧率为 59.99 FPS**，顺序错误为 0。该次测量中，单帧硬件解码平均耗时约 3.01 ms，最长 3.89 ms。

## 示例输出与本地仿真

在 WT9932P4C61-TINY 的 `esp-emu` v1.3.0 仿真中，固件每提交 120 帧打印一行，相邻两轮相隔约 2 秒。

```log
I (864) mjpeg_to_dsi: WT9932P4C61-TINY: 120 frames at 60 FPS, 480x640 RGB888
I (2850) mjpeg_to_dsi: Loop complete (120 frames)
I (4850) mjpeg_to_dsi: Loop complete (120 frames)
```

三款板的模拟屏幕像素均与样片的 120 幅画面逐一匹配。在各自的稳态观察窗口内，WT9932P4-TINY 连续换帧 600 次，WT9932P4C61-TINY 为 720 次，WT9932P4X-TINY 为 360 次，每次扫描均按源帧顺序更新，实际更新率均为 59.99 FPS。每款固件均只启动一次，运行期间无错误或警告。复测时按板型选择 eFuse 和 ROM，启用 32 MiB PSRAM 并接入 DSI 查看器。 [P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

在 WT9932P4C61-TINY 的模拟屏幕上，还用带帧号的短片核对了较低帧率、分数帧率和高帧率输入。每段短片均按源帧号顺序播放。

| MP4 输入 | 固件中的帧数与周期 | 屏幕实际换帧率 |
| --- | --- | ---: |
| 30 FPS | 30 帧，每轮 1,000 ms | 29.99 FPS |
| 60000/1001 FPS | 60 帧，每轮 1,001 ms | 59.94 FPS |
| 120 FPS | 从 120 帧抽取 60 帧，每轮 1,000 ms | 59.99 FPS |

播放分数帧率素材时，模拟屏幕在 85.085 秒内依序更新 5,100 幅画面，平均 59.940 FPS。其中有四个扫描周期重复显示上一帧。

## 素材来源与授权

示例 MP4 取自坦佩雷大学 Ultra Video Group 发布的《HoneyBee》和《Jockey》，原始影像版权归 Digiturk。两段均以 120 FPS 逐行拍摄，各截取一秒，从原始 4K 片源每两帧取一帧，再裁切为竖屏、缩放并调整对比度和饱和度。两个镜头各保留 60 幅不同画面和原始播放时长。仓库中的剪辑沿用 CC BY-NC 3.0，商用固件请换用自有或已获商用授权的素材。 [UVG 数据集与原片下载](https://ultravideo.fi/dataset.html) · [素材许可证](https://creativecommons.org/licenses/by-nc/3.0/)

数据集论文为 A. Mercat、M. Viitanen 和 J. Vanne 的《UVG dataset: 50/120fps 4K sequences for video codec analysis and development》，ACM MMSys 2020。 [论文 DOI](https://doi.org/10.1145/3339825.3394937)
