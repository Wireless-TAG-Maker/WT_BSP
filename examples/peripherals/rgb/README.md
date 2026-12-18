| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | -------------- | ------------- | ---------------- | -------------- |

# RGB 外设示例

本示例演示如何通过 BSP 控制板载 WS2812 RGB 灯珠。应用初始化 BSP 后，用 `WT_BSP_DEVICE_RGB` 获取句柄，再调用 `wt_bsp_rgb_set_pixel()` 设置第 0 颗灯珠的颜色，由 `wt_bsp_rgb_refresh()` 通过 RMT 或 SPI 发送给灯珠。 [示例源码](main/rgb.c)

## 如何使用本示例

### 硬件准备

准备上表中的任一板卡和一根 USB 数据线。各板均焊有一颗使用 GRB 色序的 WS2812 灯珠。

- WT9932S31-TINY 连接 J2 USB Serial/JTAG，灯珠数据引脚为 GPIO19。
- 三款 ESP32-P4 板卡连接 FUSB，灯珠数据引脚为 GPIO51。

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。运行 `idf.py set-board` 后，按提示输入板卡编号。示例默认启用 `CONFIG_WT_BSP_ENABLE_RGB`，BSP 根据所选板卡配置灯珠的数据引脚和色序。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/peripherals/rgb
idf.py set-board
```

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成实际串口。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 示例输出

固件启动后，灯珠按红、绿、蓝的顺序循环，每种颜色保持 500 ms。以下是 WT9932P4-TINY 的仿真日志节选。

```log
I (32) rgb: BSP ready on WT9932P4-TINY
I (32) rgb: RGB color: red
I (532) rgb: RGB color: green
I (1032) rgb: RGB color: blue
```

## 故障排查

- 构建提示缺少 `CONFIG_WT_BSP_ENABLE_RGB` 时，先按页首的 Supported Targets 表格核对所选板卡，再运行 `idf.py menuconfig`，在 `Component config → WT BSP` 启用 `Enable RGB LED`，保存后重新构建。
- 串口有颜色日志但灯珠不亮时，核对 `BSP ready on` 后的板卡型号。型号与实物不符时，重新选板并烧录。
