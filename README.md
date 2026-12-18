<p align="center">
  <a href="#getting-started">Quick&nbsp;start</a> ·
  <a href="#supported-boards">Boards</a> ·
  <a href="#example-index">Example&nbsp;index</a>
  &emsp; <strong>English</strong>&nbsp;·&nbsp;<a href="README_CN.md" lang="zh-CN">中文</a>
</p>

<p align="center">
  <img src="docs/images/wt-bsp-logo.svg" alt="" width="64" height="64" align="middle">
  <img src="docs/images/wt-bsp-wordmark.svg" alt="WT-BSP" width="199" height="40" align="middle">
</p>

<a name="wireless-tag-board-support-package-wt_bsp"></a>
<h1 align="center">Wireless-Tag TINY Board Support Package</h1>

<p align="center">
  ESP-IDF v6.1+ &nbsp;·&nbsp; 8 development boards &nbsp;·&nbsp; <a href="LICENSE">Apache-2.0</a>
</p>

Select your TINY board and use its wired peripherals by name. Start with the BOOT button or RGB LED, then try camera capture, touch displays and Wi-Fi on boards that support them.

## Getting started

Open an [ESP-IDF v6.1 terminal](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/get-started/index.html) at the root of this checkout. To flash the main MCU and read its logs, connect a USB data cable to **J4** (USB-C, CH343P to UART0) on the C2, C3, C5 or C61, or to **FUSB** on the S31 and P4 boards.

<a name="构建与选板"></a>

### Select a board and build

Start with Hello World. Run `set-board` and enter the number printed for your board. After `Selected` appears, build and flash. Replace `PORT` with the serial port on your computer.

**Save any firmware and logs you need before switching chips.** When the chip changes, `set-board` automatically runs `fullclean` on the active build directory (`build` by default, or the path set with `-B`). It preserves the project's `managed_components`. Selecting a board with the same chip keeps the build cache. Keep custom `sdkconfig` files outside the build directory.

```sh
cd examples/get-started/hello_world
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

The startup message contains the board name and PCB version. Press `Ctrl+]` to exit the monitor. When switching boards, run `idf.py set-board` again and rebuild. Use `idf.py menuconfig` to change individual peripherals under `Component config → WT BSP`. [Hello World](examples/get-started/hello_world/README.md)

## Supported boards

### C series

| Board and schematic | IDF target | BOOT | UART0 TX / RX | Flash preset | Main crystal |
| --- | --- | --- | --- | --- | --- |
| [WT9932C2-TINY](https://res.8ms.xyz/wiki_assets/WT9932C2-TINY/WT9932C2-TINY_SCH_V1.0.pdf) | `esp32c2` | GPIO9 | GPIO20 / GPIO19 | 2 MB | [26 MHz](https://wiki.wireless-tag.com/docs/en/WT9932C2-TINY/getting_started.html) |
| [WT9932C3-TINY](https://res.8ms.xyz/wiki_assets/WT9932C3-TINY/WT9932C3-TINY_SCH_V1.0.pdf) | `esp32c3` | GPIO9 | GPIO21 / GPIO20 | 4 MB | 40 MHz |
| [WT9932C5-TINY](https://res.8ms.xyz/wiki_assets/WT9932C5-TINY/WT9932C5-TINY_SCH_V1.0.pdf) | `esp32c5` | GPIO28 | GPIO11 / GPIO12 | 4 MB | Auto |
| [WT9932C61-TINY](https://res.8ms.xyz/wiki_assets/WT9932C61-TINY/WT9932C61-TINY_SCH_V1.1.pdf) | `esp32c61` | GPIO9 | GPIO11 / GPIO10 | 4 MB | 40 MHz |

The four board definitions use hardware revision **V1.0** from the schematic title blocks. Check the flash preset against the fitted module. PSRAM is disabled by default.

Each board has one WS2812 (GRB) on GPIO6. The [RGB LED](examples/peripherals/rgb/README.md) uses RMT on C3 and C5. On C2 and C61, the RGB driver reserves SPI2 exclusively while active. The [BOOT button](examples/peripherals/button/README.md) at J6 is active low with a 10 kΩ external pull-up. J5 resets the chip.

Along with the button and RGB examples, all four boards support [Hello World](examples/get-started/hello_world/README.md), [the basic pipeline](examples/get-started/pipeline_basic/README.md) and two native Wi-Fi examples. [Browser provisioning](examples/network/wifi_provisioning/README.md) stores settings in NVS. [Wi-Fi iPerf](examples/benchmark/wifi_iperf/README.md) accepts commands over UART0.

### S31 and P4 series

| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4X-TINY | WT9932P4C61-TINY |
| --- | --- | --- | --- | --- |
| MCU(s) | ESP32-S31 | ESP32-P4 v1.x | ESP32-P4 v3.x | ESP32-P4 v3.x + ESP32-C61 |
| Camera module | GC2145 (DVP) | SC2336 (CSI) | SC2336 (CSI) | SC2336 (CSI) |
| Display / touch | No BSP support yet | 2.8-inch ST7102 / ST7123 | 2.8-inch ST7102 / ST7123 | 2.8-inch ST7102 / ST7123 |
| Wi-Fi in the examples | Native | — | — | ESP-Hosted over SDIO |
| Flash / monitor the main MCU | FUSB | FUSB | FUSB | FUSB |

> [!CAUTION]
> **Disconnect all power before inserting or removing a display or camera ribbon. On each P4 board, the display and camera use different ribbon types. A wrong or reversed ribbon can put power on the wrong pin and permanently damage the hardware.** Check the power and GND markings at both ends before powering up. [Manufacturer’s wiring warning](https://wiki.wireless-tag.com/docs/en/WT9932P4-TINY/faq.html)

For the supplied modules, lay the ribbon flat and compare the **exposed metal contacts** at its two ends. Use the table to match each cable to its connector.

| Board | Display | Camera |
| --- | --- | --- |
| [P4-TINY / P4X-TINY](https://res.8ms.xyz/wiki_assets/WT9932P4-TINY/WT9932P4-TINY_UserGuide_V2.1.pdf#page=12) | 2.8-inch ST7102 · DSI · contacts on **opposite sides** | SC2336 · CSI · contacts on the **same side**. [Kit photo](https://res.8ms.xyz/wiki_assets/Firmware/p4-tiny-flash/wt9932p4-tiny-factory-test-accessories.png) |
| P4C61-TINY | 2.8-inch ST7102 · DSI · contacts on the **same side** | SC2336 · CSI · contacts on **opposite sides**. [Kit photo](https://res.8ms.xyz/wiki_assets/Firmware/p4c61-tiny-use-flash_download_tool/wt9932p4c61-tiny-factory-test-accessories.png) |
| S31-TINY | No BSP display support yet | GC2145 · DVP · insert the module’s own flex tail directly into **FPC2**, with the **contacts facing the PCB**. [Wiring photo](https://res.8ms.xyz/wiki_assets/WT9932S31-TINY/getting_started/connect-HUSB-V1.0.jpg) |

The S31 and P4 boards provide an RGB LED, a BOOT button and a four-bit SDMMC interface. On P4-TINY and P4X-TINY, fit the J5 socket and its resistors and capacitors before using microSD. Select the exact board when building P4 firmware. The presets set minimum chip revisions of 1.0 for P4, 3.0 for P4X and 3.1 for P4C61. [SDMMC assembly notes](examples/peripherals/sdmmc/README.md)

To program the onboard ESP32-C61 on the P4C61-TINY, first install the bridge on the P4 through FUSB, then move the cable to HUSB to flash and monitor the C61. [P4-to-C61 flashing guide](examples/get-started/p4_flash_c61/README.md)

The three P4 display connectors carry neither a backlight PWM line nor a panel reset line. The BSP sends reset and brightness commands over DSI. The tested P4C61 module accepted brightness commands without a visible change in backlight intensity. Normal examples run the panel at the vendor-recommended **60 Hz**. The DSI and GUI benchmarks use a separate stress timing of about 120 Hz. [Display wiring and brightness](examples/peripherals/dsi/README.md#板卡接线与亮度控制)

## Examples

- **Bring up a board.** Print its model and PCB revision over USB, then light its first RGB LED. [Hello World](examples/get-started/hello_world/README.md) · [RGB LED](examples/peripherals/rgb/README.md)
- **Choose a touch GUI.** Compare LVGL 8, LVGL 9 and ESP-GSP using the supported-board matrix and measured scrolling performance. [GUI comparison](examples/gui/README.md)
- **Preview a camera on the display.** The P4 scales and rotates the SC2336 image to fill the ST7102. The P4C61-TINY displayed **59.99 new frames/s at 480 × 640** in the hardware test. [CSI to DSI example and measurements](examples/media/csi_to_dsi/README.md)

```mermaid
flowchart LR
    sensor["SC2336"] -->|CSI| p4["ESP32-P4<br/>ISP → PPA"]
    p4 -->|DSI| panel["ST7102"]
```

### Example index

Each guide lists supported boards, required peripherals and build steps. The example guides are in Chinese.

| Task | Example guides |
| --- | --- |
| First projects | [Hello World](examples/get-started/hello_world/README.md) · [Connect three pipeline nodes](examples/get-started/pipeline_basic/README.md) · [Flash the onboard C61 through the P4](examples/get-started/p4_flash_c61/README.md) |
| Board peripherals | [Button events](examples/peripherals/button/README.md) · [RGB LED](examples/peripherals/rgb/README.md) · [Mount microSD](examples/peripherals/sdmmc/README.md) · [DSI color bars](examples/peripherals/dsi/README.md) · [Touch drawing](examples/peripherals/touch_draw/README.md) |
| Touch GUIs | [GUI comparison](examples/gui/README.md) · [LVGL 8](examples/gui/lvgl8_dsi/README.md) · [LVGL 9](examples/gui/lvgl9_dsi/README.md) · [ESP-GSP (P4X / P4C61)](examples/gui/esp_gsp_dsi/README.md) |
| SC2336 live output (P4) | [DSI preview](examples/media/csi_to_dsi/README.md) · [USB UVC](examples/media/csi_to_uvc/README.md) · [Show scene color on the LED](examples/media/csi_to_rgb/README.md) · [Web preview (P4C61)](examples/media/csi_to_web/README.md) |
| SC2336 recording to microSD | [AVI](examples/media/csi_save_avi/README.md) · [MJPEG](examples/media/csi_save_mjpeg/README.md) · [H.264](examples/media/csi_save_h264/README.md) |
| GC2145 live output (S31) | [USB UVC](examples/media/dvp_to_uvc/README.md) · [Web preview](examples/media/dvp_to_web/README.md) · [Show scene color on the LED](examples/media/dvp_to_rgb/README.md) |
| GC2145 recording to microSD | [AVI](examples/media/dvp_save_avi/README.md) · [MJPEG](examples/media/dvp_save_mjpeg/README.md) |
| Play a clip on the display | [Convert an MP4 at build time and play MJPEG from flash](examples/media/mjpeg_to_dsi/README.md) |
| Native Wi-Fi (C2 / C3 / C5 / C61 / S31) | [Set up Wi-Fi from a browser](examples/network/wifi_provisioning/README.md) |
| ESP-Hosted Wi-Fi (P4C61) | [Join a network (STA)](examples/network/esp_hosted_sta/README.md) · [Create an access point (AP)](examples/network/esp_hosted_ap/README.md) · [Browser-based provisioning](examples/network/esp_hosted_provisioning/README.md) |
| Benchmarks | [SDMMC throughput](examples/benchmark/sdmmc/README.md) · [DSI scan and swap rates](examples/benchmark/dsi/README.md) · [CSI capture](examples/benchmark/csi/README.md) · [DVP capture](examples/benchmark/dvp/README.md) · [Wi-Fi iPerf](examples/benchmark/wifi_iperf/README.md) |

## Key features

- **Board configuration.** `idf.py set-board` selects the chip, board revision settings and fixed wiring. Each example enables the peripherals it uses.
- **Camera and display.** The S31 examples capture GC2145 frames over DVP. On P4, the SC2336 sends frames over MIPI CSI. The local preview uses the P4 pixel-processing accelerator (PPA) to scale and rotate the image for the ST7102 display.
- **Reusable components.** `wt_pipeline` connects sources, processors and sinks for applications such as USB video or SD recording. `wt_wifi_provisioning` provides browser-based setup for both native and ESP-Hosted Wi-Fi. Both components can be used independently of the BSP.

## How the BSP works

1. A board’s `board.json` describes its fixed wiring, buses and devices. For a new board that uses existing drivers, add a board directory with its description and, if needed, `sdkconfig.defaults`.
2. During the build, the BSP generates typed C configurations, device IDs and static device objects for the selected board and enabled features. The firmware uses these compiled descriptions directly.
3. `wt_bsp_init()` initializes devices in board order. Applications borrow handles with `wt_bsp_get_handle()` and choose when to start capture, mount a card or run a pipeline. Stop users of the handles before calling `wt_bsp_deinit()`.

### Use the BSP in your application

Copy `components/wt_bsp` into your project’s `components/` directory, or add it to `EXTRA_COMPONENT_DIRS`. Declare `wt_bsp` as a dependency in your application component. With `CONFIG_WT_BSP_ENABLE_RGB=y`, the following lights the first LED red. The handle is borrowed from the BSP and remains valid until BSP deinitialization. [RGB example](examples/peripherals/rgb/README.md)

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

## Project structure

| Directory | Purpose |
| --- | --- |
| [components/wt_bsp/boards/](components/wt_bsp/boards/) | One directory per board with its hardware description and SDK defaults. |
| [components/wt_bsp/features/](components/wt_bsp/features/) | Drivers for the devices declared by the boards. |
| [components/wt_pipeline/](components/wt_pipeline/) | Data flow, node callbacks and buffer ownership. |
| [components/wt_wifi_provisioning/](components/wt_wifi_provisioning/) | Browser-based Wi-Fi setup and credential storage. |
| [examples/media/common_components/](examples/media/common_components/) | Reusable camera, codec, processing and output nodes. |
| [examples/](examples/) | Standalone ESP-IDF projects, each with its own build and hardware instructions. |

## Verification

<a name="板卡仿真"></a>

### Board emulation

After building Hello World for the S31, run these commands from its example directory. For P4, use the eFuse and console options for the selected chip revision. The original P4-TINY also needs a rev0 ROM. [Espressif emulator](https://github.com/espressif/esp-emulator) · [P4 emulator settings](AGENTS.md#esp32-p4-仿真参数)

```sh
idf.py merge-bin -o firmware.bin
esp-emu --chip esp32s31 --firmware build/firmware.bin
```

For C3 or C5, build for that board and replace `esp32s31` with `esp32c3` or `esp32c5`. Use the default UART0 console. [esp-emu v1.6.0](https://github.com/espressif/esp-emulator/blob/v1.6.0/docs/guides/CLI.md) has no C2 or C61 target. Run those builds on the corresponding boards through J4.

<a name="s31-实板验证"></a>

### S31 hardware check

Connect to **FUSB** (USB Serial/JTAG, **J2** on the schematic), select WT9932S31-TINY and flash Hello World as shown above. If you opened the monitor after boot, press reset to see the greeting again. [S31 connector guide](https://wiki.wireless-tag.com/docs/en/WT9932S31-TINY/board_features.html)

```log
Hello world! WT9932S31-TINY V1.1
```

## Contributing

Board and driver contributors can find the extension interfaces, C templates and emulator acceptance criteria in the development guide. The change-review skill is for repository maintainers. To build an example, install ESP-IDF and the tools named in its guide. [Development guide](AGENTS.md) · [Maintainer skill](skills/wt-bsp-change-gate/SKILL.md)

The BSP code is licensed under Apache-2.0. The sample video bundled with the MJPEG player has separate attribution and non-commercial terms. [Code license](LICENSE) · [Video attribution and license](examples/media/mjpeg_to_dsi/README.md#素材来源与授权)
