| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | -------------- | ------------- | ---------------- | -------------- |

# SDMMC 吞吐量基准测试

本示例测量四线 SDMMC 上 FAT 文件的顺序写入和顺序读取速度。固件每次启动都会挂载 microSD 卡，使用 64 KiB 静态 DMA 缓冲写入一个 64 MiB 的临时文件，再顺序回读并校验每个写入块的编号和 CRC。完成后删除本次创建的文件，卸载文件系统并释放 BSP 资源。 [示例源码](main/sdmmc_benchmark.c)

写入速度计入最后一次 `fsync()`。读取速度只计入文件读取调用，块编号和 CRC 的校验在读取计时之外执行。每处理 4 MiB 暂停一个系统节拍，让空闲任务运行，暂停时间从吞吐量统计中扣除。

## 如何使用本示例

### 硬件准备

准备上表中的任一板卡、一根 USB 数据线和一张 FAT16 或 FAT32 格式的 microSD 卡。卡上至少需要 64 MiB 可用空间。WT9932S31-TINY 使用 J2 USB Serial/JTAG，三款 ESP32-P4 板卡使用 FUSB。启动固件前插入 microSD 卡。 [板载接线与供电](../../peripherals/sdmmc/README.md#板载接线与供电)

**WT9932P4-TINY 和 WT9932P4X-TINY 出厂未焊接 J5 microSD 卡槽。** 使用前按对应板卡的硬件资料补焊 J5 卡槽及其配套电阻、电容。 [WT9932P4X-TINY 开源硬件工程](https://oshwhub.com/tiny-development-board-studio/wt9932p4-tiny-2)

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。运行 `set-board` 后按提示选择实际板卡。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/benchmark/sdmmc
idf.py set-board
```

WT9932P4-TINY、WT9932P4C61-TINY 和 WT9932P4X-TINY 固定请求四线 **40 MHz High Speed**。WT9932S31-TINY 默认请求 20 MHz，可在 `idf.py menuconfig` 的 `SDMMC Benchmark Configuration → SDMMC bus speed` 选择 40 MHz。总线实际时钟以串口日志为准。

所有支持板卡默认按 64 KiB 读写，FreeRTOS 节拍沿用 SDK 默认值。在 `SDMMC Benchmark Configuration` 中启用 `Use 4 KiB benchmark writes` 后，写入块改为 4 KiB，读取块仍为 64 KiB。新配置在此模式下默认使用 1,000 Hz 节拍。已有 `sdkconfig` 时，可在 `Component config → FreeRTOS → Kernel → configTICK_RATE_HZ` 中确认或调整节拍频率。

### 构建与烧录

选板后，在同一目录构建并烧录。将 `PORT` 换成实际串口。若烧录后启动和打开监视器各触发一次复位，可在 `idf.py menuconfig` 的 `Serial flasher config → After flashing` 选择 `Stay in bootloader`，让程序在串口监视器接通后开始测速。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 示例输出

以下是 WT9932P4C61-TINY 在 1,000 Hz 节拍下使用 4 KiB 分块写入、64 KiB 分块读取的实板日志节选。

```log
I (164) sdmmc_example: SD bus: 4-bit, 40000 kHz (UHS-I: no, DDR: no)
I (42760) sdmmc_example: 64 MiB sequential write: 1.81 MB/s (with fsync)
I (42760) sdmmc_example: 64 MiB sequential read: 17.73 MB/s (CRC verified)
I (42761) sdmmc_example: SD card unmounted
```

### WT9932P4C61-TINY 实板结果

在同一块板和同一张卡上，以四线 40 MHz 顺序写入并读回 64 MiB。三组读回均通过 CRC 校验。

| 写入分块 | FreeRTOS 节拍 | 顺序写入（含落盘） | 顺序读取（CRC 校验通过） |
| --- | ---: | ---: | ---: |
| 4 KiB | 100 Hz | 0.41 MB/s | 17.67 MB/s |
| 4 KiB | 1,000 Hz | 1.81 MB/s | 17.73 MB/s |
| 64 KiB | 100 Hz | 6.11 MB/s | 17.67 MB/s |

SDK 等待卡解除忙状态时按 FreeRTOS 节拍轮询。提高节拍频率缩短了再次检查卡状态的间隔。

#### 早期实板结果

早期测试的卡供电和信号电平均为 3.3 V，SDMMC 为四线 40 MHz，FAT32 簇大小为 2 KiB。

| 项目 | 测试条件 | 吞吐量 |
| --- | --- | --- |
| FAT32 文件顺序写 | 64 MiB 文件，4 KiB 分块，含落盘 | 4.07 MB/s |
| FAT32 文件顺序读 | 64 MiB 文件，64 KiB 分块，回读校验通过 | 6.17 MB/s |

实板单独进行的原始扇区顺序读使用 64 KiB 分块，两轮各读 64 MiB 且 CRC 一致，达到 18.05 MB/s。该数据反映块设备层读取性能，本示例报告 FAT 文件层的吞吐量。

### 50 MHz 实板复测

同一张卡重新插入后，在四线、3.3 V、单数据速率下复测。主机读回的时钟为 50 MHz。使用 64 KiB 分块顺序读取同一批扇区，40 MHz 对照组为 **18.05 MB/s**，50 MHz 两轮各读 64 MiB，均为 **19.58 MB/s**，三次的 CRC 一致。

50 MHz 下，在由 40 MHz 预先分配的临时文件数据区完成了一次 2 KiB 扇区写入和回读校验，随后切回 40 MHz 删除临时文件。扩展测试在 40 MHz 准备 8 MiB 临时文件时写入超时。复位后用 40 MHz 和 20 MHz 挂载均遇到扇区读取超时。板卡完全断电再上电后，标准示例以四线 40 MHz 恢复正常挂载和卸载，测试遗留的临时文件已清理。本轮的 50 MHz 写入结果只覆盖已完成的 2 KiB 校验。

此前在 50 MHz 直接写入 FAT32 文件时，首块曾报 `ESP_ERR_INVALID_CRC`（`0x109`），随后发生超时。P4 系列示例使用已通过 FAT32 文件顺序读写验证的 **40 MHz**。

### WT9932S31-TINY 实板结果

两档均使用四线 SDMMC，对 64 MiB 临时文件以 64 KiB 分块读写。写入含落盘，读取均通过 CRC 校验。实板的 SDMMC 源时钟为 500 MHz，两档经整数分频后得到以下实际总线时钟。

| 请求时钟 | 实际时钟 | 顺序写入（含落盘） | 顺序读取（CRC 校验通过） |
| --- | --- | --- | --- |
| 默认 20 MHz | 17.857 MHz | 2.96 MB/s | 3.95 MB/s |
| High Speed 40 MHz | 38.461 MHz | 3.92 MB/s | 5.19 MB/s |

以下是 High Speed 档的实板串口日志节选。

```log
I (177) sdmmc_example: SD bus: 4-bit, 38461 kHz (UHS-I: no, DDR: no)
I (32947) sdmmc_example: 64 MiB sequential write: 3.92 MB/s (with fsync)
I (32947) sdmmc_example: 64 MiB sequential read: 5.19 MB/s (CRC verified)
I (32947) sdmmc_example: SD card unmounted
```

#### S31 的 50 MHz 实板复测

临时固件在完成四线 High Speed 协商后，将主机时钟调到实测 **50 MHz**。总线使用单数据速率，测试卡报告的 High Speed 速率为 50 MHz。同一扇区范围使用 64 KiB 分块读取，38.461 MHz 对照组为 **17.43 MB/s**，50 MHz 两轮各读 64 MiB，均约为 **19.78 MB/s**，CRC 与对照组一致。

文件用 38.461 MHz 预先分配并落盘。切换到 50 MHz 后，以 4 KiB 分块覆盖写入 64 MiB，测得 **4.735 MB/s**，落盘单独在 38.461 MHz 完成。随后以 50 MHz、64 KiB 分块回读，测得 **6.471 MB/s**，全部数据校验通过。最后切回 38.461 MHz 删除临时文件并卸载。

```log
CLOCK requested=50000 kHz actual=50000 kHz status=ESP_OK
FILE 50000 kHz 64 MiB in-place write 4.735 MB/s (fsync separate)
FILE 50000 kHz 64 MiB read 6.471 MB/s (verified all data)
```

## 本地仿真

按所选板卡的参数启动 `esp-emu`，并加上 `--sd /path/to/card.img,slot=0`。使用至少还有 64 MiB 可用空间的可写 FAT16 或 FAT32 卡镜像副本。串口报告读写速度并打印 `SD card unmounted` 后，表示测速和卸载已完成。 [板卡仿真](../../../README.md#板卡仿真)

## 故障排查

- 编译报错要求 `CONFIG_WT_BSP_ENABLE_SDMMC` 时，确认已选择文首 Supported Targets 表中的板卡。在 `idf.py menuconfig` 的 `Component config → WT BSP` 启用 `Enable four-bit SDMMC` 后重新构建。
- 挂载失败时，检查卡是否插好、格式是否为 FAT16 或 FAT32。WT9932P4-TINY 和 WT9932P4X-TINY 还需检查 J5 卡槽和配套阻容。
- 出现临时文件写入不完整时，检查可用空间。卡空间充足时，可启用 4 KiB 分块写入再测。
