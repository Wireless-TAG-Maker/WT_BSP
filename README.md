# Wireless-Tag 板级支持包（WT_BSP）

**WT_BSP** 是启明云端（Wireless-Tag）为基于乐鑫 ESP32 系列芯片的开发板提供的板级支持包。应用通过统一接口读取板卡信息、访问板载外设，并可以在使用相同设备标识和驱动接口的板卡间复用代码。项目要求 **ESP-IDF v6.1 或以上版本**，仓库示例使用 v6.1 验证。

## 核心特性

- **统一的板级接口**。通过 `wt_bsp.h` 初始化 BSP、读取板卡名称与版本，并获取已启用的板载设备句柄。
- **独立的外设组件**。四线 SDMMC、按键状态机和 RGB 灯带各自提供驱动接口，工程按需启用，构建时只引入相应的驱动及依赖。
- **按板卡选择配置**。通过 `idf.py set-board` 选择开发板，应用相应的目标芯片、板卡配置和 SDK 设置。

## 支持的开发板

| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY |
| ----------------- | -------------- | ------------- | ---------------- | -------------- |

- **WT9932S31-TINY** 使用 ESP32-S31（`esp32s31`），通过 J2 USB Serial/JTAG 烧录和查看日志。
- **WT9932P4-TINY** 使用 ESP32-P4 v1.x（`esp32p4`），选板预设的最低芯片版本为 v1.0，通过 FUSB 烧录和查看日志。
- **WT9932P4C61-TINY** 和 **WT9932P4X-TINY** 的 P4 主控示例通过 FUSB 烧录和查看日志。板卡预设的最低芯片版本分别为 v3.1 和 v3.0，请按实际板型选板。WT9932P4C61-TINY 还可通过 HUSB 开发板载 ESP32-C61。 [用 P4 烧录板载 C61](examples/get-started/p4_flash_c61/README.md)
- **WT9932P4-TINY** 和 **WT9932P4X-TINY** 的 J5 microSD 卡槽出厂未焊，实板运行 SDMMC 前需要补焊卡槽和配套阻容。 [SDMMC 示例](examples/peripherals/sdmmc/README.md)

## 快速上手

### 环境准备与接入

安装 ESP-IDF 后，在已激活 v6.1 的终端中运行示例。烧录时使用 USB 数据线连接开发板，并确认系统识别的串口。 [ESP-IDF 安装指南](https://docs.espressif.com/projects/esp-idf/zh_CN/v6.1/esp32/get-started/index.html)

获取仓库后可直接构建 `examples/` 下的工程。在自己的工程中使用 BSP 时，将 `components/wt_bsp` 整体复制到工程的 `components/` 目录，或通过 `EXTRA_COMPONENT_DIRS` 引用该组件。应用组件声明对 `wt_bsp` 的依赖，ESP-IDF 组件管理器按功能配置解析外设依赖。 [示例组件配置](examples/get-started/hello_world/main/CMakeLists.txt)

### 构建与选板

以下以 Hello World 为例，从仓库根目录进入示例，运行 `set-board` 后输入实际板型的编号。

```sh
cd examples/get-started/hello_world
idf.py set-board
```

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成实际端口。macOS 常见 `/dev/cu.usbmodem…`，Linux 常见 `/dev/ttyACM0`，Windows 常见 `COM3` 这样的端口名。

```sh
idf.py build
idf.py -p PORT flash monitor
```

换板时重新选板、构建并烧录。可通过 `idf.py menuconfig` 的 `Component config → WT BSP` 菜单调整外设开关。已有构建目录提示找不到 `set-board` 时，运行一次 `idf.py reconfigure`。按 `Ctrl+]` 退出串口监视器。

### 使用 BSP 接口

初始化成功后，可以读取所选板卡的名称和硬件版本。以下是 Hello World 的核心用法。 [完整示例](examples/get-started/hello_world/README.md)

```c
#include <stdio.h>

#include "esp_err.h"
#include "wt_bsp.h"

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    wt_bsp_board_t board = wt_bsp_get_board();
    printf("Hello world! %s %s\n", wt_bsp_board_get_name(board), wt_bsp_board_get_version_str(board));
}
```

访问外设时，应用用 `wt_bsp_get_handle()` 取得已启用的设备句柄，再传给对应驱动。例如 RGB 示例通过 `WT_BSP_DEVICE_RGB` 获取板载灯珠的句柄。 [RGB 示例源码](examples/peripherals/rgb/main/rgb.c)

## 示例工程

WT9932P4-TINY、WT9932P4X-TINY 和 WT9932P4C61-TINY 的树莓派 DSI 接口均未引出背光 PWM 和屏幕复位线。配套 ST7102 屏幕通过同一条排线接收软复位和亮度命令。GUI 滑条显示发送给面板的亮度设定值。本次实测的 P4C61-TINY 配套屏接受了命令，拖动滑条时整屏背光没有可见变化。 [DSI 接线与亮度控制](examples/peripherals/dsi/README.md#板卡接线与亮度控制)

| 工程 | 行为 |
| --- | --- |
| [Hello World](examples/get-started/hello_world/README.md) | 检查 BSP 初始化，在串口打印板名和硬件版本。 |
| [管线入门](examples/get-started/pipeline_basic/README.md) | 用三个同步节点产生整数 1～8、将其翻倍并打印，演示如何连接和运行一条管线。 |
| [用 P4 烧录板载 C61](examples/get-started/p4_flash_c61/README.md) | 通过 FUSB 将 P4 配置为烧录器，再通过 HUSB 给 C61 烧录 Hello World 并查看串口输出。 |
| [SDMMC](examples/peripherals/sdmmc/README.md) | 以四线 SDMMC 将卡挂载到 `/sdcard`，成功后立即卸载并保留卡上数据。 |
| [按键](examples/peripherals/button/README.md) | 轮询板载按键，在串口报告按下、释放、点击次数和长按。 |
| [RGB](examples/peripherals/rgb/README.md) | 循环显示红、绿、蓝，并在串口报告当前颜色。 |
| [MIPI DSI 彩条](examples/peripherals/dsi/README.md) | 在三款 ESP32-P4 板卡配套的 ST7102 屏幕上显示红、绿、蓝纵向彩条。 |
| [触摸画板](examples/peripherals/touch_draw/README.md) | 读取 ST7123 触点，在 ST7102 屏幕上绘制单指笔画。 |
| [LVGL 8 DSI 移植](examples/gui/lvgl8_dsi/README.md) | 在三款 P4 上用 LVGL 8 实现背光滑条，演示局部刷屏时如何将 32 位像素打包为面板的 RGB888。 |
| [LVGL 9 DSI 移植](examples/gui/lvgl9_dsi/README.md) | 由乐鑫 LVGL Port 运行 GUI 任务，使用 LVGL 9 的显示与输入接口接入 RGB888 屏幕和触摸，支持调光滑条及官方 benchmark 成绩表。 |
| [ESP-GSP DSI 移植](examples/gui/esp_gsp_dsi/README.md) | 构建时将 JSON 滑条场景编译进固件，触摸回调把滑条的亮度值发送给 ST7102。 |
| [MIPI CSI 摄像头本地取景](examples/media/csi_to_dsi/README.md) | SC2336 取 1440 × 1080 中央视场，ESP32-P4 等比缩放并顺时针旋转 90°，在 480 × 640 的 ST7102 竖屏上全屏显示。 |
| [内嵌 MP4 动画播放](examples/media/mjpeg_to_dsi/README.md) | P4 从固件读取 MJPEG 并硬件解码，在 ST7102 上循环播放 60 FPS 彩色短片。替换 MP4 后按素材帧率播放，最高 60 FPS。 |
| [MIPI CSI 转高速 USB UVC](examples/media/csi_to_uvc/README.md) | 通过管线采集 SC2336 图像并进行硬件 JPEG 编码，从 HUSB 向电脑输出 1080p30 MJPEG 视频。 |
| [MIPI CSI 网页预览](examples/media/csi_to_web/README.md) | 在 WT9932P4C61-TINY 上通过板载 ESP32-C61 建立热点，浏览器通过 fMP4 预览 SC2336 的 1080p H.264 视频。 |
| [MIPI CSI 画面取色](examples/media/csi_to_rgb/README.md) | 从 SC2336 画面提取主色和次色，用板载 RGB 显示，并通过 BOOT 切换颜色和开关灯。 |
| [MIPI CSI 保存 AVI](examples/media/csi_save_avi/README.md) | 上电后录制 10 秒，将 SC2336 图像编码并封装为 MJPEG AVI，再卸载 microSD。 |
| [MIPI CSI 保存 MJPEG](examples/media/csi_save_mjpeg/README.md) | 上电后录制 10 秒，将 SC2336 的 JPEG 帧依次写入一个 MJPEG 文件，再卸载 microSD。 |
| [MIPI CSI 保存 H.264](examples/media/csi_save_h264/README.md) | 上电后录制约 10 秒，将 SC2336 的 1080p 画面硬件编码为 H.264，按帧写入 microSD。 |
| [原生 Wi-Fi 网页配网](examples/network/wifi_provisioning/README.md) | 在 WT9932S31-TINY 上通过内置网页配网，支持将设置保存在 NVS 或 microSD。 |
| [ESP-Hosted 网页配网](examples/network/esp_hosted_provisioning/README.md) | 在 WT9932P4C61-TINY 上通过板载 ESP32-C61 配网和管理网络记录，显示协处理器固件版本。 |
| [ESP-Hosted Wi-Fi STA](examples/network/esp_hosted_sta/README.md) | 在 WT9932P4C61-TINY 上通过板载 ESP32-C61 连接 Wi-Fi，打印主机与协处理器版本和 DHCP 地址。 |
| [ESP-Hosted Wi-Fi AP](examples/network/esp_hosted_ap/README.md) | 在 WT9932P4C61-TINY 上通过板载 ESP32-C61 启动 Wi-Fi 热点，报告客户端连接和 DHCP 地址分配。 |
| [DVP 转高速 USB UVC](examples/media/dvp_to_uvc/README.md) | 在 WT9932S31-TINY 上通过管线采集 GC2145 并进行硬件 JPEG 编码，从 J1 输出 720p30 MJPEG。 |
| [DVP 网页预览](examples/media/dvp_to_web/README.md) | 在 WT9932S31-TINY 上通过原生 Wi-Fi 建立热点，在浏览器预览 GC2145 的 720p MJPEG 画面。 |
| [DVP 画面取色](examples/media/dvp_to_rgb/README.md) | 在 WT9932S31-TINY 上从 GC2145 画面提取主色和次色，用板载 RGB 显示，并通过 BOOT 切换颜色和开关灯。 |
| [DVP 保存 AVI](examples/media/dvp_save_avi/README.md) | 在 WT9932S31-TINY 上自动录制 GC2145 画面，封装为 MJPEG AVI 并保存到 microSD。 |
| [DVP 保存 MJPEG](examples/media/dvp_save_mjpeg/README.md) | 在 WT9932S31-TINY 上自动录制 GC2145 画面，将 JPEG 帧依次写入 microSD 上的 MJPEG 文件。 |

每个外设示例默认启用对应的 BSP 功能。各示例 README 提供硬件准备、使用方法、运行日志和故障排查。

### 性能测试

| 工程 | 测量内容 |
| --- | --- |
| [SDMMC](examples/benchmark/sdmmc/README.md) | 四线 SDMMC 上的 64 MiB 文件顺序读写速度，包含写入落盘和回读校验。 |
| [MIPI DSI](examples/benchmark/dsi/README.md) | 在约 120 Hz 的专项压力档连续 5 秒整屏换色，分别测量扫描和完成换帧的速率。配套屏日常工作推荐 60 Hz。 |
| [MIPI CSI](examples/benchmark/csi/README.md) | SC2336 在 720p 和 1080p 下，经 ISP 输出 RGB565、RGB888 和 YUV422 的实际采集帧率。 |
| [DVP](examples/benchmark/dvp/README.md) | GC2145 的 720p UYVY 采集帧率、帧长和首帧 CRC32。 |
| [Wi-Fi iPerf](examples/benchmark/wifi_iperf/README.md) | 通过 S31 原生 Wi-Fi 或 P4C61 的 ESP-Hosted，以 AP 或 STA 模式测量双向 TCP、UDP 吞吐。 |

## 项目结构

| 路径 | 内容 |
| --- | --- |
| `components/wt_bsp/boards/` | 各板的 `board.json` 和板卡专用 SDK 默认设置。 |
| `components/wt_bsp/features/` | 可独立使用的外设驱动组件。 |
| `components/wt_bsp/include/` | BSP 公共入口和板卡信息接口。 |
| `components/wt_bsp/src/` | 板卡信息实现与设备生命周期管理。 |
| `components/wt_bsp/tools/` | 板卡描述生成器和开发辅助工具。 |
| `examples/` | 独立构建的示例工程。 |
| `examples/benchmark/` | 独立构建的外设性能测试工程。 |

## 工作原理

1. `board.json` 描述板卡身份、固定接线和设备参数，板卡目录中的 `sdkconfig.defaults` 保存所需的 SDK 设置。
2. 构建阶段根据选中的板卡和功能开关生成静态 C 配置与设备枚举，并编译启用的驱动。
3. 应用调用 `wt_bsp_init()` 初始化板卡和已启用的设备，再通过设备枚举获取借用句柄。应用决定何时点灯、轮询按键或挂载文件系统。

复用现有驱动的板卡可通过添加一个板卡目录接入。驱动接口、配置字段和验收要求见开发约定。 [新增板卡](AGENTS.md#新增板卡) · [新增 feature](AGENTS.md#新增-feature)

## 验证

### 板卡仿真

在已激活 ESP-IDF 的终端进入示例目录，按上文选板。以下用 WT9932S31-TINY 的 Hello World 演示如何生成合并镜像并在本机运行。 [esp-emulator v1.2.0 发布页](https://github.com/espressif/esp-emulator/releases/tag/v1.2.0)

```sh
idf.py merge-bin -o firmware.bin
esp-emu --chip esp32s31 --firmware build/firmware.bin
```

仿真其他板卡时使用对应的 `--chip` 参数。运行按键和 RGB 示例时连接对应的虚拟器件，运行 SDMMC 示例时提供卡镜像。 [本地仿真验收](AGENTS.md#本地仿真验收)

ESP32-P4 仿真使用匹配芯片版本的虚拟 eFuse 和 `--console usb-jtag`。WT9932P4-TINY 还需要 rev0 ROM。 [ESP32-P4 仿真参数](AGENTS.md#esp32-p4-仿真参数)

### S31 实板验证

将 USB 线接到 WT9932S31-TINY 的 **J2 USB Serial/JTAG**。在 Hello World 示例目录按上文选板、构建和烧录。示例在启动时输出板型和硬件版本，必要时可在串口监视器打开后复位板卡。

```log
Hello world! WT9932S31-TINY V1.1
```

## 参与贡献

提交改动前，请遵循仓库的 C/CMake 格式和静态资源约定，并运行支持板卡的本地仿真用例。板级接线和外设行为按对应板卡版本复验。 [开发约定](AGENTS.md)

仓库内的 `wt-bsp-change-gate` 技能供维护者使用。接入 BSP、构建示例和烧录固件都无需安装此技能。 [维护者技能](skills/wt-bsp-change-gate/SKILL.md)
