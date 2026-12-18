| Supported Targets | WT9932P4C61-TINY |
| ----------------- | ---------------- |

# ESP-Hosted Wi-Fi STA 示例

WT9932P4C61-TINY 的 ESP32-P4 主控通过四线 SDIO 与板载 ESP32-C61 通信。`wt_bsp_init()` 根据板卡配置启动 ESP-Hosted。示例通过 `WT_BSP_DEVICE_ESP_HOSTED` 取得句柄，读取 SDIO 配置和 C61 固件版本，再通过标准 `esp_wifi_*` 接口以 STA 模式连接网络。串口打印板型、硬件版本、主机侧 ESP-Hosted 版本和 DHCP 分配的 IPv4 地址。 [板卡配置](../../../components/wt_bsp/boards/WT9932P4C61-TINY/board.json)

## 硬件准备

- 一块 WT9932P4C61-TINY 和一根 USB 数据线。通过板卡的 FUSB USB Serial/JTAG 接口烧录主机固件并查看串口日志。
- 一个启用 WPA2-Personal 和 DHCP 的 Wi-Fi 网络。
- 板载 ESP32-C61 已运行支持 SDIO 和 Wi-Fi STA 的 ESP-Hosted 协处理器固件。BSP 使用 ESP-Hosted 3.1.0，乐鑫推荐协处理器使用 3.x。需要准备 C61 固件时，可参考官方 STA 示例的 `cp/` 工程，选择 `esp32c61` 目标和 SDIO 传输。 [ESP-Hosted 3.1.0](https://components.espressif.com/components/espressif/esp_hosted/versions/3.1.0/readme) · [官方 STA 示例](https://github.com/espressif/esp-hosted-mcu/blob/235aca95b52e3501b55eeb610b0275d288edc8c2/examples/wifi/sta/README.md)

## 配置、构建与烧录

将 `WIFI_SSID` 和 `WIFI_PASSWORD` 的占位值改为测试网络的名称和密码。示例从源码读取这两个值，串口日志只显示网络名称。实际凭据只用于本地构建。 [示例源码](main/esp_hosted_sta.c)

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例，运行 `idf.py set-board` 并按提示选择 WT9932P4C61-TINY，然后构建。将 `PORT` 替换为板卡的实际串口。

```sh
cd examples/network/esp_hosted_sta
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

## 运行结果

收到 `WIFI_EVENT_STA_START` 后，示例发起连接。收到 `IP_EVENT_STA_GOT_IP` 后，串口显示 DHCP 分配的地址。收到 `WIFI_EVENT_STA_DISCONNECTED` 时，示例打印断开原因并最多再尝试连接 3 次。获取地址后，重试计数清零。 [ESP-IDF STA 事件](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/wifi-driver/station-scenarios.html)

以下是 WT9932P4C61-TINY 连接 S31 测试热点的实测日志节选。板载 C61 使用 2.12.8 时，主机在握手阶段报告 `major version mismatch`，随后仍完成 Wi-Fi 连接和 DHCP。

```log
I (1984) esp_hosted_sta: WT9932P4C61-TINY V1.0, SDIO slot 1, 4-bit, 40000 kHz
I (1984) esp_hosted_sta: ESP-Hosted host version: 3.1.0
I (1984) esp_hosted_sta: ESP32-C61 firmware version: 2.12.8
I (3734) esp_hosted_sta: Connected to WT-Setup-31, IPv4 address: 192.168.4.3
```

- 若 ESP-Hosted 无法连接 C61，检查协处理器固件及其 SDIO 传输配置。
- 若 Wi-Fi 多次连接失败，检查热点是否可达，核对名称、密码和 WPA2-Personal 配置。若已关联热点但迟迟未取得地址，检查路由器的 DHCP 服务。

## 仿真

esp-emu v1.2.0 的 ESP-Hosted SDIO 桥接覆盖 P4 主机与 C5 或 C6 协处理器。本示例的 P4 主机固件可用于观察启动和尝试初始化 SDIO。板载 C61 的固件版本查询和 Wi-Fi 获取地址需要在 WT9932P4C61-TINY 实板上验证。 [ESP-Hosted 仿真范围](https://github.com/espressif/esp-emulator/blob/v1.2.0/docs/guides/HOSTED.md)
