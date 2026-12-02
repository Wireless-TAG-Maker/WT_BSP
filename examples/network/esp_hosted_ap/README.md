| Supported Targets | WT9932P4C61-TINY |
| ----------------- | ---------------- |

# ESP-Hosted Wi-Fi AP 示例

WT9932P4C61-TINY 的 ESP32-P4 主控通过四线 SDIO 与板载 ESP32-C61 通信。`wt_bsp_init()` 根据板卡配置启动 ESP-Hosted。示例通过标准 `esp_wifi_*` 接口启动 WPA2-Personal 热点，并由 ESP-IDF 的默认 AP 网络接口为客户端分配 IPv4 地址。 [板卡配置](../../../components/wt_bsp/boards/WT9932P4C61-TINY/board.json) · [ESP-NETIF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/network/esp_netif.html)

## 硬件准备

- 一块 WT9932P4C61-TINY 和一根 USB 数据线。通过板卡的 FUSB USB Serial/JTAG 接口烧录主机固件并查看串口日志。
- 一台支持 WPA2-Personal 的手机或电脑，用于连接热点。
- 板载 ESP32-C61 已运行支持 SDIO 和 Wi-Fi SoftAP 的 ESP-Hosted 协处理器固件。BSP 使用 ESP-Hosted 3.1.0，乐鑫推荐协处理器使用 3.x。需要准备 C61 固件时，可参考官方 SoftAP 示例的 `cp/` 工程，选择 `esp32c61` 目标和 SDIO 传输。 [ESP-Hosted 3.1.0](https://components.espressif.com/components/espressif/esp_hosted/versions/3.1.0/readme) · [官方 SoftAP 示例](https://github.com/espressif/esp-hosted-mcu/blob/235aca95b52e3501b55eeb610b0275d288edc8c2/examples/wifi/softap/README.md)

## 配置、构建与烧录

示例可使用默认设置启动。需要调整热点参数时，在构建前修改对应的源码宏。密码使用 8 至 63 个 ASCII 字符。 [示例源码](main/esp_hosted_ap.c)

| 热点参数 | 默认值 | 源码宏 |
| --- | --- | --- |
| 网络名称 | `WT-Hosted-AP` | `WIFI_AP_SSID` |
| WPA2-Personal 密码 | `hosted123` | `WIFI_AP_PASSWORD` |
| 信道 | 1 | `WIFI_AP_CHANNEL` |
| 同时连接的客户端数上限 | 4 | `WIFI_AP_MAX_CLIENTS` |

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例，运行 `idf.py set-board` 并按提示选择 WT9932P4C61-TINY，然后构建。将 `PORT` 替换为板卡的实际串口。

```sh
cd examples/network/esp_hosted_ap
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

## 运行结果

1. 收到 `WIFI_EVENT_AP_START` 后，串口显示热点名称和 AP 接口实际地址，默认地址为 `192.168.4.1`。
2. 在手机或电脑上连接热点，确认客户端通过 DHCP 取得 `192.168.4.x` 地址。在串口核对 `WIFI_EVENT_AP_STACONNECTED` 和 `IP_EVENT_ASSIGNED_IP_TO_CLIENT` 对应的客户端 MAC 和 IPv4 地址。这个热点用于板卡与客户端之间的本地通信。若系统提示无互联网连接，保持当前 Wi-Fi 连接。
3. 在客户端支持的情况下，运行 `ping 192.168.4.1` 检查本地连通性。断开连接时，串口会记录 `WIFI_EVENT_AP_STADISCONNECTED` 对应的客户端 MAC 和 AID。

以下是 WT9932P4C61-TINY 的实测日志节选，客户端 MAC 已遮盖。电脑通过 DHCP 取得 `192.168.4.2`，向 `192.168.4.1` 发送的 3 个 ping 均收到回复。

```log
I (2473) esp_hosted_ap: Access point WT-Hosted-AP ready on channel 1, IPv4 address: 192.168.4.1
I (26733) esp_hosted_ap: Client <client MAC> joined (AID 1)
I (27893) esp_hosted_ap: DHCP assigned 192.168.4.2 to <client MAC>
I (32363) esp_hosted_ap: Client <client MAC> left (AID 1)
```

本次实测的主机端为 ESP-Hosted 3.1.0，板载 C61 固件为 2.12.8。主机在握手时记录 `major version mismatch`，随后完成热点启动和客户端联网。

- 若串口报告无法连接 ESP32-C61，检查协处理器固件及其 SDIO 传输配置。
- 若客户端能发现热点但无法连接，核对热点名称、密码和当前接入数量。若能连接却没有取得地址，确认客户端启用了 DHCP。

## 仿真

esp-emu v1.2.0 的 ESP-Hosted SDIO 桥接覆盖 P4 主机与 C5 或 C6 协处理器。本示例的 P4 主机固件可用于观察启动和尝试初始化 SDIO。C61 热点广播、客户端连接和 DHCP 分配需要在 WT9932P4C61-TINY 实板上验证。 [ESP-Hosted 仿真范围](https://github.com/espressif/esp-emulator/blob/v1.2.0/docs/guides/HOSTED.md)
