| Supported Targets | WT9932P4C61-TINY |
| ----------------- | ---------------- |

# ESP-Hosted 网页配网示例

WT9932P4C61-TINY 的 ESP32-P4 主控通过四线 SDIO slot 1 使用板载 ESP32-C61 提供的 Wi-Fi。示例初始化 NVS、网络接口和默认事件循环，再调用 `wt_bsp_init()`，由 BSP 根据板卡接线启动 ESP-Hosted。独立的配网组件通过标准 ESP-IDF Wi-Fi 接口启动热点和连接网络。 [板卡配置](../../../components/wt_bsp/boards/WT9932P4C61-TINY/board.json) · [配网组件](../../../components/wt_wifi_provisioning/README.md)

## 硬件准备

- 一块 WT9932P4C61-TINY 和一根 USB 数据线。通过 FUSB USB Serial/JTAG 接口烧录主机固件并查看串口日志。
- 一台带浏览器的手机或电脑，以及一个启用 DHCP 的测试 Wi-Fi 网络。
- 板载 ESP32-C61 已运行支持 SDIO、Wi-Fi AP 和 STA 的 ESP-Hosted 协处理器固件。BSP 使用 ESP-Hosted 3.1.0，官方说明 3.x MCU 主机兼容 2.x 协处理器固件，并推荐协处理器也使用 3.x。需要准备 C61 固件时，可参考官方 AP+STA 示例中的 `cp/` 工程，选择 `esp32c61` 目标和 SDIO 传输。 [ESP-Hosted 3.1.0](https://components.espressif.com/components/espressif/esp_hosted/versions/3.1.0/readme) · [MCU 版本兼容性](https://github.com/espressif/esp-hosted-mcu/blob/235aca95b52e3501b55eeb610b0275d288edc8c2/docs/migration.md#compatibility) · [官方 AP+STA 示例](https://github.com/espressif/esp-hosted-mcu/blob/235aca95b52e3501b55eeb610b0275d288edc8c2/examples/wifi/apsta/README.md)

## 选板、构建与烧录

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例，运行 `idf.py set-board` 并选择 WT9932P4C61-TINY。将 `PORT` 替换成板卡的实际串口。

```sh
cd examples/network/esp_hosted_provisioning
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

## 网页配网

1. 首次启动时，连接热点 `WT-Setup-P4C61`，默认密码为 `configure123`。可在 `idf.py menuconfig → Wi-Fi provisioning example` 修改热点初始值。
2. 打开 `http://192.168.4.1/`。首页显示板型、主机的 ESP-Hosted 版本和 C61 当前运行的固件版本。
3. 在「Wi-Fi」页面选择测试网络，输入密码并连接。设备获取 DHCP 地址并把凭据保存到 NVS 后，网页会提示重启。重启后设备自动连接已保存的网络，在串口显示联网地址。此时配网热点和 HTTP 服务均已关闭。
4. 需要再次打开配网页时，在设备运行中按住 BOOT 达到设定时长，再连接重新开启的配网热点。BOOT 使用 GPIO35，默认长按时长为 3 秒。设备重启进入配网，保留已有的 Wi-Fi 凭据。
5. 配网页的「重启设备」会保留设置并尝试自动连接。选择「清除 Wi-Fi 凭据」并确认后会删除全部已保存网络并重启进入配网，其他设置与管理员密码保留。

## 实板验证

使用 S31 的测试热点完成网页配网后，WT9932P4C61-TINY 保存凭据并软件重启一次。重启后的 STA 地址可 ping 通，TCP 80 拒绝连接。测试热点关闭后，设备重新开启配网热点。

```log
I (29128) wifi_provisioning: Saved network credentials; scheduling software restart
rst:0xc (SW_CPU_RESET),boot:0xc (SPI_FAST_FLASH_BOOT)
I (7069) wifi_provisioning: Online: WT-Setup-31, IPv4 192.168.4.2, free internal heap 493136 bytes
```

实测主机侧为 ESP-Hosted 3.1.0，板载 C61 为 2.12.8。握手时记录了 `major version mismatch`，随后完成联网。

## 仿真

esp-emu v1.2.0 的 ESP-Hosted SDIO 桥接覆盖 P4 主机与 C5 或 C6 协处理器。本示例的 P4 主机固件可用于观察启动和尝试初始化 SDIO。C61 固件版本查询、热点广播和网页配网流程需要在 WT9932P4C61-TINY 实板上验证。 [ESP-Hosted 仿真范围](https://github.com/espressif/esp-emulator/blob/v1.2.0/docs/guides/HOSTED.md)
