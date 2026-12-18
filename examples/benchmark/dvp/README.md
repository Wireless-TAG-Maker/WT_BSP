| Supported Targets | WT9932S31-TINY |
| ----------------- | -------------- |

# DVP 采集性能测试

本工程测试 GC2145 通过 DVP 写入 PSRAM 的采集帧率。板卡提供 DVP 和 I²C 句柄，应用选择 1280×720、标称 30 FPS 的模式，用两块静态 PSRAM 缓冲接收原始 UYVY 帧。采集完成后依次停流、关闭摄像头并释放 BSP。 [测试源码](main/dvp_benchmark.c)

## 如何使用本示例

### 硬件准备

准备 WT9932S31-TINY、CKS-K210-GC3.1（GC2145）摄像头模组和一根 USB 数据线。断电后按接口标识将模组排线插入板上的 DVP FPC，再将 USB 数据线接到 J2 USB Serial/JTAG，用于烧录和查看日志。

| 信号 | 板级接线 |
| --- | --- |
| 数据 D0–D7 | GPIO46–53 |
| PCLK / XCLK | GPIO54 / GPIO55，XCLK 由主控提供 24 MHz |
| VSYNC / HREF | GPIO56 / GPIO57 |
| SCCB SDA / SCL | GPIO0 / GPIO1，100 kHz，模组地址为 `0x3c` |

板上的 RESET 和 PWDN 使用固定电平。GPIO0 作为 SDA 使用。 [板卡接线配置](../../../components/wt_bsp/boards/WT9932S31-TINY/board.json)

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。运行 `idf.py set-board` 后，按提示选择 WT9932S31-TINY。

```sh
cd examples/benchmark/dvp
idf.py set-board
```

示例默认启用板载 I²C、DVP、250 MHz PSRAM 和外部 BSS。两块应用缓冲各占 1,843,200 字节，ESP-IDF 控制器还会保留一块同尺寸的备用缓冲。主任务固定在 CPU0，使 DVP 生命周期与 DMA 中断在同一核执行。 [示例默认配置](sdkconfig.defaults)

### 构建与烧录

看到 `Selected` 后，在同一目录构建。将 `PORT` 换成 J2 对应的串口。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 测量方法

先取一帧，打印字节数和 CRC32 并归还缓冲。随后取 31 帧，用第一帧与最后一帧的 DMA 完成时间戳差除以 30，得到平均帧间隔，再换算成 FPS。首帧 CRC32 的计算在帧率测量窗口之前。

用 720p30 作为对照时，保持场景、照明和采集格式一致。核对帧长和 CRC32 后，再观察实板图像的清晰度、色彩、横纹及左右边缘。字节数完整的帧仍可能出现彩边。

## 测试输出

以下为 WT9932S31-TINY 接 GC2145 的实板日志节选。首帧 CRC32 随画面变化，采集帧率以当次日志为准。

```log
I (660) dvp_benchmark: BSP ready on WT9932S31-TINY
I (1070) dvp_benchmark: GC2145 1280x720 UYVY, nominal 30 FPS
I (1260) dvp_benchmark: First frame 1843200 bytes, CRC32 b0392a8e
I (2290) dvp_benchmark: Captured 31 frames in 999 ms, 30.01 FPS
I (2290) dvp_benchmark: DVP capture complete
```

### 实板对照

在同一块 WT9932S31-TINY 上，保持 1280×720 UYVY 和 24 MHz XCLK，改变 GC2145 的水平消隐（HB）。临时诊断固件在测量前等待曝光稳定，并在测量窗口结束后导出图像。帧率由完成时间戳计算，较快档位同时用 GDMA 描述符校验实际接收长度。

| 水平消隐（HB） | 实测帧率 | 验证情况 |
| --- | --- | --- |
| 342（默认） | 30.009 FPS | 约 6 秒内帧间隔稳定，导出的实景帧完整。 |
| 300 | 31.272 FPS | 约 10 秒内 313 个 GDMA 帧均为 1,843,200 字节，抽查图像边缘正常。 |
| 284 | 31.781 FPS | 约 10 秒内 318 个 GDMA 帧均为 1,843,200 字节，抽查图像边缘正常。 |
| 280 | 31.911 FPS | 约 10 秒内 320 个 GDMA 帧均为 1,843,200 字节，抽查图像边缘正常。 |

在本次高反差场景中，将自动曝光测光区调整到 720p 裁切范围后，默认档亮度值 Y ≥ 250 的像素占比从 14.26% 降至 11.75%，亮度中位数由 103 降至 69。HB=284 测得的帧率仍为 31.781 FPS，Y ≥ 250 占比从 14.59% 降至 14.16%，亮度中位数由 89 降至 72。测光区的选择需要同时考虑高光和暗部细节。

ESP32-S31 的 8 位 DVP 直采要求像素时钟低于 80 MHz。按每帧 1,843,200 字节计算，忽略消隐的理论上限约为 43.4 FPS。实板档位还受传感器消隐和采集时序影响。 [ESP32-S31 技术参考手册，第 731 页](https://documentation.espressif.com/esp32-s31_technical_reference_manual_en.pdf#page=731)

## 故障排查

- 编译提示缺少必要开关时，核对页首的板卡表格并重新运行 `idf.py set-board`。在 `idf.py menuconfig` 的 `Component config → WT BSP` 中确认 I²C 和 DVP 已启用，同时核对 PSRAM 外部 BSS 和主任务 CPU0 选项。
- 日志显示摄像头探测失败时，断电检查模组、排线及插接方向，再上电查看是否识别到 GC2145 的 PID `0x2145`。
- 已识别摄像头但取帧超时时，检查排线是否接实以及板卡版本是否和配置一致。
