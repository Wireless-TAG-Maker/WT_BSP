| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | -------------- | ------------- | ---------------- | -------------- |

# SDMMC 示例

本示例演示如何通过 BSP 使用板载四线 SDMMC 接口。

1. 初始化 BSP，使用 `wt_bsp_get_handle(WT_BSP_DEVICE_SDMMC)` 取得 SDMMC 句柄。
2. 调用 `wt_bsp_sdmmc_mount_with_speed()` 将 FAT 文件系统挂载到 `/sdcard`，再读取实际总线时钟和数据位宽。
3. 调用 `wt_bsp_sdmmc_unmount()` 卸载文件系统，再释放 BSP 资源。 [示例源码](main/sdmmc.c)

需要测量文件顺序读写吞吐量时，使用独立的 SDMMC 测速工程。 [SDMMC 吞吐量基准测试](../../benchmark/sdmmc/README.md)

## 如何使用本示例

### 硬件准备

准备上表中的任一板卡、USB 数据线和一张 FAT16 或 FAT32 格式的 microSD 卡。WT9932S31-TINY 连接 J2 USB Serial/JTAG，三款 ESP32-P4 板卡连接 FUSB。

WT9932P4-TINY 和 WT9932P4X-TINY 的 J5 microSD 卡槽出厂未焊接。使用 SDMMC 前，按对应板卡的硬件资料补焊 J5 卡槽及其配套电阻、电容。 [WT9932P4X-TINY 开源硬件工程](https://oshwhub.com/tiny-development-board-studio/wt9932p4-tiny-2)

在启动示例前插入 microSD 卡。

### 板载接线与供电

各板均使用 SDMMC slot 0，数据线为 D0 至 D3，卡检测与写保护引脚均未配置。GPIO 和供电参数由所选板卡的 `board.json` 提供。

四款板卡通过 BSP 挂载原生 SD 存储卡后，多块写入（CMD25）统一由驱动显式发送 CMD12 结束，无需额外配置。单块写入和读取沿用 ESP-IDF 的处理方式。 [SDMMC 适配源码](../../../components/wt_bsp/features/wt_bsp_sdmmc/wt_bsp_sdmmc_write_stop.c)

| 板卡 | CLK | CMD | D0 / D1 / D2 / D3 | 供电 |
| --- | --- | --- | --- | --- |
| WT9932S31-TINY | GPIO24 | GPIO25 | GPIO20 / GPIO21 / GPIO22 / GPIO23 | 卡座由板上 3.3 V 供电，主控 I/O 由片上 LDO 通道 1 提供 1.8 V |
| WT9932P4C61-TINY | GPIO43 | GPIO44 | GPIO39 / GPIO40 / GPIO41 / GPIO42 | J11 卡座固定 3.3 V，SD 信号上拉和主控 I/O 由 LDO4 供电 |
| WT9932P4-TINY | GPIO43 | GPIO44 | GPIO39 / GPIO40 / GPIO41 / GPIO42 | 片上 LDO 通道 4，卡座电压 3.3 V |
| WT9932P4X-TINY | GPIO43 | GPIO44 | GPIO39 / GPIO40 / GPIO41 / GPIO42 | 片上 LDO 通道 4，卡座电压 3.3 V |

三款 ESP32-P4 板卡在本示例中使用 3.3 V 信号电平。 [P4C61-TINY V1.0 原理图](https://res.8ms.xyz/wiki_assets/WT9932P4C61-TINY/WT9932P4C61-TINY_SCH_V1.0.pdf)

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。运行 `set-board` 后输入目标板卡的编号。示例默认启用 `CONFIG_WT_BSP_ENABLE_SDMMC`。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/peripherals/sdmmc
idf.py set-board
```

WT9932P4-TINY、WT9932P4C61-TINY 和 WT9932P4X-TINY 固定请求四线 **40 MHz High Speed**。WT9932S31-TINY 默认请求 20 MHz，可运行 `idf.py menuconfig`，在 `SDMMC Example Configuration` 的 `SDMMC bus speed` 选择 40 MHz。总线实际时钟以串口日志为准。 [ESP-IDF 速率支持](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32p4/api-reference/peripherals/sdmmc_host.html#supported-speed-modes)

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成实际串口。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 示例输出

示例每次启动执行一次。`SD_HOST` 的 `src_freq_hz` 是控制器源时钟，示例打印的总线时钟才是卡实际使用的时钟。

以下是 WT9932P4C61-TINY 挂载、查询总线和卸载的本地仿真日志节选。

```log
I (58) sdmmc_example: SD card mounted at /sdcard
I (58) sdmmc_example: SD bus: 4-bit, 40000 kHz (UHS-I: no, DDR: no)
I (58) sdmmc_example: SD card unmounted
```

## 本地仿真

按所选板卡的参数启动 `esp-emu`，并加上 `--sd /path/to/card.img,ro,slot=0`，将 FAT16 或 FAT32 卡镜像以只读方式连接到 SDMMC slot 0。 [板卡仿真](../../../README.md#板卡仿真)

## WT9932P4C61-TINY 多块写入 CRC 复测

同一块板和同一张卡使用原版 ESP-IDF `release/v6.1`（`f055aa28`），保持四线 40 MHz、1080p MJPEG、固定 Q75、64 KiB 写入批次和 2 MiB 缓冲，仅切换多块写入的停止方式。自动停止组录制约 2.90 秒后返回 `ESP_ERR_INVALID_CRC`（`0x109`），录像中止。显式 CMD12 组录制 119.96 秒，保存 3,600 帧，实际保存帧率为 30.00 FPS，写卡日志无 CRC 或超时错误。

这组实测表明 P4C61 的写入错误与自动停止路径有关，控制器内部出错的具体机制仍待定位。

## 故障排查

- 烧录或监视器连接失败时，核对板卡选项、烧录接口和 `PORT`。三款 ESP32-P4 板卡应连接 FUSB。
- 编译报错要求 `CONFIG_WT_BSP_ENABLE_SDMMC` 时，按文首的 Supported Targets 表确认板卡选项，再运行 `idf.py menuconfig`，在 `Component config → WT BSP` 启用 `Enable four-bit SDMMC` 并重新构建。
- 出现 `SD card mount: ESP_ERR_TIMEOUT` 时，检查卡片是否插好。对于 WT9932P4-TINY 和 WT9932P4X-TINY，确认 J5 卡槽及配套阻容已焊接。
- 识别到卡但挂载失败时，确认卡使用 FAT16 或 FAT32 格式。挂载失败时，示例保留卡上原有的文件系统。
- 请求 40 MHz 后若日志显示较低的总线时钟，确认 microSD 卡支持 High Speed。
