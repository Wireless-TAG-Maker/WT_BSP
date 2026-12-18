<p align="center">
  <a href="#快速上手">快速上手</a> ·
  <a href="#支持的开发板">支持板卡</a> ·
  <a href="#示例索引">示例索引</a>
  &emsp; <a href="README.md" lang="en">English</a>&nbsp;·&nbsp;<strong>中文</strong>
</p>

<p align="center">
  <img src="docs/images/wt-bsp-logo.svg" alt="" width="64" height="64" align="middle">
  <img src="docs/images/wt-bsp-wordmark.svg" alt="WT-BSP" width="199" height="40" align="middle">
</p>

<a name="wireless-tag-板级支持包wt_bsp"></a>
<h1 align="center">Wireless-Tag TINY 开发板支持包</h1>

<p align="center">
  ESP-IDF v6.1+ &nbsp;·&nbsp; 8 款开发板 &nbsp;·&nbsp; <a href="LICENSE">Apache-2.0</a>
</p>

选好启明云端 TINY 板型后，即可按设备名使用板载外设。可以先读 BOOT 按键、点亮 RGB 灯，再按板卡支持的接口尝试摄像头取景、触摸显示和 Wi-Fi 联网。

## 快速上手

打开已激活的 [ESP-IDF v6.1 终端](https://docs.espressif.com/projects/esp-idf/zh_CN/v6.1/esp32/get-started/index.html)，进入本仓库根目录。给主控烧录固件和读取日志时，C2、C3、C5、C61 用 USB 数据线连接 **J4**（USB-C 经 CH343P 转 UART0），S31 和 P4 系列连接 **FUSB**。

### 构建与选板

从 Hello World 入手。运行 `set-board` 后输入实际板型的编号，看到 `Selected` 后继续构建和烧录。将 `PORT` 替换为电脑识别的串口。

**切换芯片前，请先将需要保留的固件和日志移出构建目录。** `set-board` 跨芯片时会自动执行 `fullclean`，清空当前构建目录（默认 `build`，可用 `-B` 指定），保留工程的 `managed_components`。同一芯片换板或重复选板时保留构建缓存。自定义 `sdkconfig` 请放在构建目录之外。

```sh
cd examples/get-started/hello_world
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

启动日志会显示板名和 PCB 硬件版本。按 `Ctrl+]` 退出监视器。更换板卡时重新运行 `idf.py set-board` 并构建。要调整单个外设，可进入 `idf.py menuconfig` 的 `Component config → WT BSP` 菜单。[Hello World 示例](examples/get-started/hello_world/README.md)

## 支持的开发板

### C 系列

| 板卡与原理图 | IDF 目标芯片 | BOOT | UART0 TX / RX | Flash 预设 | 主晶振 |
| --- | --- | --- | --- | --- | --- |
| [WT9932C2-TINY](https://res.8ms.xyz/wiki_assets/WT9932C2-TINY/WT9932C2-TINY_SCH_V1.0.pdf) | `esp32c2` | GPIO9 | GPIO20 / GPIO19 | 2 MB | [26 MHz](https://wiki.wireless-tag.com/docs/zh/WT9932C2-TINY/getting_started.html) |
| [WT9932C3-TINY](https://res.8ms.xyz/wiki_assets/WT9932C3-TINY/WT9932C3-TINY_SCH_V1.0.pdf) | `esp32c3` | GPIO9 | GPIO21 / GPIO20 | 4 MB | 40 MHz |
| [WT9932C5-TINY](https://res.8ms.xyz/wiki_assets/WT9932C5-TINY/WT9932C5-TINY_SCH_V1.0.pdf) | `esp32c5` | GPIO28 | GPIO11 / GPIO12 | 4 MB | 自动识别 |
| [WT9932C61-TINY](https://res.8ms.xyz/wiki_assets/WT9932C61-TINY/WT9932C61-TINY_SCH_V1.1.pdf) | `esp32c61` | GPIO9 | GPIO11 / GPIO10 | 4 MB | 40 MHz |

四款板卡的硬件版本均取原理图标题栏中的 **V1.0**。请按实装模组核对 Flash 容量，PSRAM 默认关闭。

四款板卡均在 GPIO6 接一颗 WS2812（GRB 色序）。[RGB 灯珠](examples/peripherals/rgb/README.md)在 C3、C5 上使用 RMT，在 C2、C61 上工作期间独占 SPI2。J6 是低电平有效的 [BOOT 按键](examples/peripherals/button/README.md)，板上已有 10 kΩ 上拉电阻。J5 用于复位。

除了按键和 RGB，四款板卡还支持 [Hello World](examples/get-started/hello_world/README.md)、[连接三个管线节点](examples/get-started/pipeline_basic/README.md)和两个片上 Wi-Fi 示例。[网页配网](examples/network/wifi_provisioning/README.md)将设置存入 NVS，[Wi-Fi iPerf](examples/benchmark/wifi_iperf/README.md)通过 UART0 接收测速命令。

### S31 和 P4 系列

| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4X-TINY | WT9932P4C61-TINY |
| --- | --- | --- | --- | --- |
| 主控与无线芯片 | ESP32-S31 | ESP32-P4 v1.x | ESP32-P4 v3.x | ESP32-P4 v3.x + ESP32-C61 |
| 配套摄像头 | GC2145（DVP） | SC2336（CSI） | SC2336（CSI） | SC2336（CSI） |
| 屏幕 / 触摸 | 暂未适配 | 2.8 英寸 ST7102 / ST7123 | 2.8 英寸 ST7102 / ST7123 | 2.8 英寸 ST7102 / ST7123 |
| 示例的 Wi-Fi 接入方式 | 片上 Wi-Fi | — | — | 通过 SDIO 连接 ESP-Hosted |
| 主控烧录与日志接口 | FUSB | FUSB | FUSB | FUSB |

> [!CAUTION]
> **插拔屏幕或摄像头排线前，请先断开所有供电。同一款 P4 板的屏线和摄像头线方向相反，用错排线或插反后上电，可能烧毁硬件。** 上电前请核对两端的电源与 GND 标记。[厂商接线警告](https://wiki.wireless-tag.com/docs/zh/WT9932P4-TINY/faq.html)

下表适用于配套模组。将排线平放，两端**裸露的金属触点**在同一面为**同向**，在相反面为**异向**。

| 板卡 | 屏幕 | 摄像头 |
| --- | --- | --- |
| [P4-TINY / P4X-TINY](https://res.8ms.xyz/wiki_assets/WT9932P4-TINY/WT9932P4-TINY_%E4%BD%BF%E7%94%A8%E6%8C%87%E5%8D%97_V2.1.pdf#page=12) | ST7102 · 2.8 英寸 · DSI · **异向**排线 | SC2336 · CSI · **同向**排线。[配件对照图](https://res.8ms.xyz/wiki_assets/Firmware/p4-tiny-flash/wt9932p4-tiny-factory-test-accessories.png) |
| P4C61-TINY | ST7102 · 2.8 英寸 · DSI · **同向**排线 | SC2336 · CSI · **异向**排线。[配件对照图](https://res.8ms.xyz/wiki_assets/Firmware/p4c61-tiny-use-flash_download_tool/wt9932p4c61-tiny-factory-test-accessories.png) |
| S31-TINY | 暂未适配 | GC2145 · DVP · 将模组自带的软排直接插入 **FPC2**，**金属触点朝向 PCB**。[实物接线图](https://res.8ms.xyz/wiki_assets/WT9932S31-TINY/getting_started/connect-HUSB-V1.0.jpg) |

S31 和 P4 系列均提供 RGB 灯、BOOT 按键和四线 SDMMC 接口。P4-TINY 和 P4X-TINY 出厂未焊接 J5 卡槽，使用 microSD 前需要补齐卡槽和配套阻容。构建 P4 固件时请选准确板名，P4、P4X、P4C61 预设的最低芯片版本依次为 v1.0、v3.0、v3.1。[SDMMC 补焊说明与开源硬件链接](examples/peripherals/sdmmc/README.md)

要开发 P4C61-TINY 上的 ESP32-C61，先通过 FUSB 给 P4 烧录桥固件，再将数据线换到 HUSB 烧录 C61 和查看日志。[用 P4 烧录板载 C61](examples/get-started/p4_flash_c61/README.md)

三款 P4 的屏幕接口均未引出背光 PWM 和屏幕复位线。BSP 通过 DSI 发送软复位和亮度命令。实测 P4C61 配套屏能接收亮度命令，背光明暗没有可见变化。普通示例使用模组厂商推荐的 **60 Hz**，DSI 和 GUI 的 benchmark 使用约 120 Hz 压力档。[DSI 接线与亮度控制](examples/peripherals/dsi/README.md#板卡接线与亮度控制)

## 示例工程

- **第一次点亮板卡。** 先从串口读出板名和 PCB 版本，再点亮第一颗 RGB 灯。[Hello World](examples/get-started/hello_world/README.md) · [RGB 灯珠](examples/peripherals/rgb/README.md)
- **为触摸屏选择 GUI。** 对照板型支持表和实测滚动帧率，比较 LVGL 8、LVGL 9 和 ESP-GSP。[三套 GUI 选型](examples/gui/README.md)
- **让屏幕显示摄像头画面。** P4 将 SC2336 的画面缩放、旋转后送到 ST7102 竖屏。P4C61-TINY 实测以 **480 × 640、59.99 FPS** 显示新的摄像头画面。[CSI 到 DSI 示例及测量方法](examples/media/csi_to_dsi/README.md)

```mermaid
flowchart LR
    sensor["SC2336"] -->|CSI| p4["ESP32-P4<br/>ISP → PPA"]
    p4 -->|DSI| panel["ST7102"]
```

### 示例索引

每份示例 README 都列出了支持板型、所需外设、构建步骤和运行现象。

| 用途 | 示例 |
| --- | --- |
| 入门 | [Hello World](examples/get-started/hello_world/README.md) · [连接三个管线节点](examples/get-started/pipeline_basic/README.md) · [用 P4 烧录板载 C61](examples/get-started/p4_flash_c61/README.md) |
| 板载外设 | [按键事件](examples/peripherals/button/README.md) · [RGB 灯珠](examples/peripherals/rgb/README.md) · [挂载 microSD](examples/peripherals/sdmmc/README.md) · [DSI 彩条](examples/peripherals/dsi/README.md) · [触摸画板](examples/peripherals/touch_draw/README.md) |
| 触摸 GUI | [三套 GUI 选型](examples/gui/README.md) · [LVGL 8](examples/gui/lvgl8_dsi/README.md) · [LVGL 9](examples/gui/lvgl9_dsi/README.md) · [ESP-GSP（P4X / P4C61）](examples/gui/esp_gsp_dsi/README.md) |
| SC2336 实时输出（P4） | [DSI 取景](examples/media/csi_to_dsi/README.md) · [USB UVC 摄像头](examples/media/csi_to_uvc/README.md) · [板载 RGB 取色](examples/media/csi_to_rgb/README.md) · [网页预览（P4C61）](examples/media/csi_to_web/README.md) |
| SC2336 录制到 microSD | [AVI](examples/media/csi_save_avi/README.md) · [MJPEG](examples/media/csi_save_mjpeg/README.md) · [H.264](examples/media/csi_save_h264/README.md) |
| GC2145 实时输出（S31） | [USB UVC 摄像头](examples/media/dvp_to_uvc/README.md) · [网页预览](examples/media/dvp_to_web/README.md) · [板载 RGB 取色](examples/media/dvp_to_rgb/README.md) |
| GC2145 录制到 microSD | [AVI](examples/media/dvp_save_avi/README.md) · [MJPEG](examples/media/dvp_save_mjpeg/README.md) |
| 屏幕播放短片 | [构建时转换 MP4，从 Flash 循环播放 MJPEG](examples/media/mjpeg_to_dsi/README.md) |
| 原生 Wi-Fi（C2 / C3 / C5 / C61 / S31） | [通过网页配网](examples/network/wifi_provisioning/README.md) |
| ESP-Hosted Wi-Fi（P4C61） | [连接路由器（STA）](examples/network/esp_hosted_sta/README.md) · [创建热点（AP）](examples/network/esp_hosted_ap/README.md) · [网页配网](examples/network/esp_hosted_provisioning/README.md) |
| 性能测试 | [SDMMC 吞吐量](examples/benchmark/sdmmc/README.md) · [DSI 扫描与换帧](examples/benchmark/dsi/README.md) · [CSI 采集](examples/benchmark/csi/README.md) · [DVP 采集](examples/benchmark/dvp/README.md) · [Wi-Fi iPerf](examples/benchmark/wifi_iperf/README.md) |

## 核心特性

- **选板与驱动裁剪。** `idf.py set-board` 选择目标芯片并应用板卡专用 SDK 设置。固定接线来自板卡描述，每个示例按需启用外设。
- **摄像头与显示。** S31 通过 DVP 采集 GC2145 画面。P4 通过 MIPI CSI 接入 SC2336，本地取景时用 PPA 硬件缩放和旋转，再送到 ST7102 屏幕。
- **可复用组件。** `wt_pipeline` 把源、处理和输出节点连接起来，用于 USB 视频、SD 卡录像等场景。`wt_wifi_provisioning` 提供浏览器配网，同时支持原生 Wi-Fi 和 ESP-Hosted。两个组件均可独立于 BSP 使用。

## 工作原理

1. 板卡的 `board.json` 描述固定接线、总线和设备。新增板卡若复用已有驱动，只需添加板卡目录，写入硬件描述和可选的 `sdkconfig.defaults`。
2. 构建时，BSP 根据所选板型和启用的外设生成带类型的 C 配置、设备枚举和静态设备对象。固件直接使用编译后的描述。
3. `wt_bsp_init()` 按板卡描述的顺序初始化设备。应用通过 `wt_bsp_get_handle()` 借用句柄，自行决定何时开始采集、挂载 SD 卡或启动管线。调用 `wt_bsp_deinit()` 前应先停止使用这些句柄。

### 在自己的应用中使用 BSP

将 `components/wt_bsp` 整体复制到工程的 `components/` 目录，或通过 `EXTRA_COMPONENT_DIRS` 引用它。在应用组件中声明对 `wt_bsp` 的依赖。设置 `CONFIG_WT_BSP_ENABLE_RGB=y` 后，下面的代码可将第一颗灯珠点成红色。灯珠句柄由 BSP 持有，应用可在 BSP 反初始化前使用。[RGB 示例](examples/peripherals/rgb/README.md)

```c
#include "esp_err.h"
#include "wt_bsp.h"
#include "wt_bsp_rgb.h"

void app_main(void)
{
    ESP_ERROR_CHECK(wt_bsp_init());
    wt_bsp_rgb_t rgb = wt_bsp_get_handle(WT_BSP_DEVICE_RGB);
    ESP_ERROR_CHECK(rgb != NULL ? ESP_OK : ESP_ERR_NOT_FOUND);
    ESP_ERROR_CHECK(wt_bsp_rgb_set_pixel(rgb, 0, (wt_bsp_rgb_color_t){ .r = 16 }));
    ESP_ERROR_CHECK(wt_bsp_rgb_refresh(rgb));
}
```

## 项目结构

| 目录 | 内容 |
| --- | --- |
| [components/wt_bsp/boards/](components/wt_bsp/boards/) | 每款板的硬件描述和专用 SDK 配置。 |
| [components/wt_bsp/features/](components/wt_bsp/features/) | 板卡所用的独立外设驱动。 |
| [components/wt_pipeline/](components/wt_pipeline/) | 管理数据流、节点回调与缓冲区的借用归还。 |
| [components/wt_wifi_provisioning/](components/wt_wifi_provisioning/) | 网页配网和凭据存储。 |
| [examples/media/common_components/](examples/media/common_components/) | 可复用的摄像头、编解码、图像处理及输出节点。 |
| [examples/](examples/) | 可独立构建的 ESP-IDF 工程，每个工程都有接线和运行说明。 |

## 验证

### 板卡仿真

为 S31 构建 Hello World 后，在示例目录中运行以下命令。仿真 P4 时请按所选板型配置 eFuse 和控制台，初代 P4-TINY 还需要 rev0 ROM。[乐鑫模拟器](https://github.com/espressif/esp-emulator) · [P4 仿真参数](AGENTS.md#esp32-p4-仿真参数)

```sh
idf.py merge-bin -o firmware.bin
esp-emu --chip esp32s31 --firmware build/firmware.bin
```

仿真 C3 或 C5 时，先为对应板型构建，再将命令中的 `esp32s31` 换为 `esp32c3` 或 `esp32c5`，使用默认的 UART0 控制台。[esp-emu v1.6.0](https://github.com/espressif/esp-emulator/blob/v1.6.0/docs/guides/CLI.md) 尚不支持 C2 和 C61，这两款请通过 J4 连接实板验证。

### S31 实板验证

连接板上标有 **FUSB** 的 USB Serial/JTAG 接口（原理图位号为 **J2**），选择 WT9932S31-TINY，按上文烧录 Hello World。如果在程序启动后才打开串口监视器，按一下复位键即可再次看到问候语。[S31 接口说明](https://wiki.wireless-tag.com/docs/zh/WT9932S31-TINY/board_features.html)

```log
Hello world! WT9932S31-TINY V1.1
```

## 参与贡献

新增板卡或驱动前，请查阅扩展接口、C 文件模板和仿真验收条件。仓库内的变更确认技能供维护者使用。普通使用者只需准备 ESP-IDF 及所选示例注明的工具。[开发约定](AGENTS.md) · [维护者技能](skills/wt-bsp-change-gate/SKILL.md)

BSP 代码使用 Apache-2.0 许可证。MJPEG 播放器随附的样片另有署名和非商业使用条款。[代码许可证](LICENSE) · [样片来源与授权](examples/media/mjpeg_to_dsi/README.md#素材来源与授权)
