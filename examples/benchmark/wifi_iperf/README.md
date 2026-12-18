| Supported Targets | WT9932S31-TINY | WT9932P4C61-TINY | WT9932C2-TINY | WT9932C3-TINY | WT9932C5-TINY | WT9932C61-TINY |
| ----------------- | -------------- | ---------------- | ------------- | ------------- | ------------- | -------------- |

# Wi-Fi iPerf 吞吐测试

通过 iPerf 2 测量开发板与电脑之间的 TCP、UDP 收发吞吐量。四款 C 系列板卡和 WT9932S31-TINY 使用片上 Wi-Fi。WT9932P4C61-TINY 在 P4 上运行 iPerf 和 TCP/IP 协议栈，通过四线 SDIO 使用板载 C61 的 Wi-Fi。各板共用同一组测速命令。示例使用 ESP-IDF 控制台和乐鑫的 `espressif/iperf-cmd` 组件。[ESP-IDF Wi-Fi iPerf 示例](https://github.com/espressif/esp-idf/tree/v6.1/examples/wifi/iperf) · [支持的 iPerf 命令](https://components.espressif.com/components/espressif/iperf-cmd)

## 硬件与配置

准备一块表中列出的开发板、匹配的 Wi-Fi 天线、USB 数据线和一台装有 **iperf 2.x** 的电脑。P4C61-TINY 的板载 C61 需要运行支持 SDIO 和 Wi-Fi 的 ESP-Hosted 协处理器固件。[Hosted AP 示例](../../network/esp_hosted_ap/README.md)

网络模式和凭据由源码顶部的三个宏设置。SSID 为 1 到 32 字节，WPA2 密码为 8 到 63 字节。[wifi_iperf.c](main/wifi_iperf.c)

```c
#define BENCH_WIFI_MODE  WIFI_MODE_AP
#define WIFI_SSID        "WT-iPerf"
#define WIFI_PASSWORD    "12345678"
```

- **AP 模式（默认）**。板卡在信道 1 创建热点。电脑连接上述 SSID 后通过 DHCP 获得地址。电脑用 Wi-Fi 接口的 IPv4 地址接收来自板卡的数据，板卡默认地址为 `192.168.4.1`。
- **STA 模式**。将模式改为 `WIFI_MODE_STA`，填入路由器的 SSID 和密码并重新构建、烧录。电脑与板卡接入同一局域网，板卡通过串口打印 DHCP 分配的 IPv4 地址。

macOS 可在“系统设置 → Wi-Fi → 详细信息 → TCP/IP”查看电脑当前的 Wi-Fi IPv4 地址。

macOS 可用以下命令安装并核对版本。乐鑫组件使用 iPerf 2 协议，`iperf3` 使用不同的协议。[Homebrew iperf](https://formulae.brew.sh/formula/iperf)

```sh
brew install iperf
iperf --version
```

## 选板、构建与烧录

从仓库根目录进入示例，按实际板型选板。跨芯片时 `set-board` 会清空当前构建目录。请先将需要保留的日志和固件移出该目录。

```sh
cd examples/benchmark/wifi_iperf
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

选板时保留 `managed_components`。随后 `idf.py build` 按所选板卡更新依赖。例如，从 P4C61-TINY 切到 C3-TINY 后，组件管理器会移除 C3 不需要的 `esp_hosted`。切回 P4C61-TINY 时，可复用本地缓存中版本和校验值匹配的组件。

将 `PORT` 替换为下表所列接口对应的串口。烧录后在同一串口输入 iPerf 命令。同一块板只改源码或热点参数时直接运行 `idf.py build` 即可。

| 板卡 | 接口 | 控制台 |
| --- | --- | --- |
| C2、C3、C5、C61-TINY | J4，板载 CH343P | UART0 |
| S31-TINY | J2 | USB Serial/JTAG |
| P4C61-TINY | FUSB | USB Serial/JTAG |

C2（26 MHz）的默认监视器波特率为 74880，C3、C5 和 C61 为 115200。烧录速度单独设置。

P4-TINY 和 P4X-TINY 也可能出现在通用选板菜单中，这两块板没有为本例登记可用的无线接口。连接就绪后在串口的 `iperf>` 提示符输入命令，输入 `iperf --help` 可查看参数。

如果 C 系列板卡没有显示 `iperf>` 或输入无响应，先核对 CH343P 串口和 UART0 控制台设置。使用独立 C61 板时应选择 `WT9932C61-TINY`，选成 `WT9932P4C61-TINY` 会构建 P4 主控和 ESP-Hosted 的应用。

## 在两个方向上测速

表中的 `<电脑IP>` 和 `<板卡IP>` 均替换为实际 IPv4 地址。先启动接收端（服务器），再启动发送端（客户端）。默认端口为 5001。每项测试运行 60 秒，每秒打印一次结果。切换测试前，在电脑上按 Ctrl+C 退出原服务器，在板卡上可用 `iperf --abort` 停止当前测试。

| 方向 | 先在接收端运行 | 再在发送端运行 |
| --- | --- | --- |
| TCP，板卡 → 电脑 | 电脑 `iperf -s -i 1` | 板卡 `iperf -c <电脑IP> -i 1 -t 60` |
| TCP，电脑 → 板卡 | 板卡 `iperf -s -i 1 -t 65` | 电脑 `iperf -c <板卡IP> -i 1 -t 60` |
| UDP，板卡 → 电脑 | 电脑 `iperf -s -u -i 1` | 板卡 `iperf -c <电脑IP> -u -b 8000000 -l 1400 -i 1 -t 60` |
| UDP，电脑 → 板卡 | 板卡 `iperf -s -u -i 1 -t 65` | 电脑 `iperf -c <板卡IP> -u -b 8000000 -l 1400 -i 1 -t 60 --no-udp-fin` |

要判断网页预览能否传输 8 Mb/s 视频，先测 **AP 模式下板卡 → 电脑的 TCP**。比较电脑接收端整轮平均值、每秒吞吐和低谷持续时间。刚好达到 8 Mb/s 时，突发关键帧和应用封装仍需要余量。对比 S31 和 P4C61 时，保持电脑、信道、距离和测试时长一致。

UDP 命令中的 `-b 8000000` 指定发送目标速率，以接收端实际收到的数据判读结果。电脑发送时，`--no-udp-fin` 跳过板端组件未实现的结束应答，接收吞吐见板卡串口。板卡发送时，电脑可以按数据报序号统计丢包。当前板端发送实现只填写序号，电脑报告的 jitter 不适合用来评估链路抖动。

## 两块开发板直接对测

从支持表中选择两块板，各自选板、构建并烧录一份本例。以 S31 和 P4C61 为例，先让 S31 使用 `WIFI_MODE_AP`，让 P4C61 使用 `WIFI_MODE_STA`，两份固件使用相同的 SSID 和密码。分别打开两块板的串口，等待 STA 打印 DHCP 地址。此时数据只经过两块板之间的一跳 Wi-Fi，电脑仅用于输入命令和读取串口。

下面以 AP 向 STA 发送为例。把 `<STA_IP>` 换成 STA 串口打印的地址，每次先启动接收端。

| 协议 | STA 串口（接收端） | AP 串口（发送端） |
| --- | --- | --- |
| TCP | `iperf -s -i 1 -t 60` | `iperf -c <STA_IP> -i 1 -t 60` |
| UDP，目标 8 Mb/s | `iperf -s -u -i 1 -t 60` | `iperf -c <STA_IP> -u -b 8000000 -l 1400 -i 1 -t 60` |

测反向时，在 AP 串口启动服务器，在 STA 串口将客户端目标设为 AP 的 IP（默认 `192.168.4.1`）。再交换两块板的 AP、STA 固件，重复这四项。这样可以分别比较 S31 与 P4C61 开热点时的上行和下行。每项以接收板连续 60 个一秒窗口为准，低谷也计入平均值。

## 实板测速结果

2026-12-01 的 iPerf 实测使用 ESP-IDF v6.1 和板端 iPerf 1.0.4，涉及电脑对测时使用 macOS iPerf 2.2.1。每次只运行一条流，TCP 单连接不限速，UDP 的发送目标为 8 Mb/s，每个数据报 1400 字节。吞吐统计取自**接收端连续 60 个完整的一秒窗口**，单位为十进制 Mb/s。

### S31 ↔ P4C61，单跳板对板 iPerf

两块板均运行本例，发送端用 iPerf 在内存中生成测速数据。接收端从 Wi-Fi 套接字读取数据并按秒统计。S31 使用片上 Wi-Fi，P4C61 通过四线 40 MHz SDIO 使用板载 C61，实板报告两端的 ESP-Hosted 版本均为 3.1.0。两组均在 2.4 GHz 信道 1 运行，AP 为 `192.168.4.1`，对端板卡通过 DHCP 获得 `192.168.4.2`。S31 开热点时使用 `WT-Pair-S31-Lab`，P4C61 开热点时使用 `WT-iPerf-P4`。电脑通过两个 USB 串口下发命令和保存日志。

两组热点均只接入对端板卡。平均值按全部 60 秒的实收字节计算，最高值取这 60 个一秒窗口中接收吞吐最大的一秒。

| 热点板卡 | 协议 | 数据方向 | 平均（Mb/s） | 最高一秒（Mb/s） |
| --- | --- | --- | ---: | ---: |
| S31 | TCP | S31 → P4C61 | 7.57 | 8.43 |
| S31 | TCP | P4C61 → S31 | 9.31 | 9.95 |
| S31 | UDP | S31 → P4C61 | 6.42 | 8.18 |
| S31 | UDP | P4C61 → S31 | 8.00 | 8.03 |
| P4C61 | TCP | P4C61 → S31 | 6.46 | 8.33 |
| P4C61 | TCP | S31 → P4C61 | 6.01 | 7.43 |
| P4C61 | UDP | P4C61 → S31 | 7.84 | 8.37 |
| P4C61 | UDP | S31 → P4C61 | 7.96 | 8.19 |

P4C61 开热点向 S31 发送 TCP 时，两端在同一条连接上观察到短暂停顿。可以用接收端逐秒日志和发送端的对应记录核对。

八项计时期间两板均未自行重启。S31 的 Wi-Fi 驱动在启动和关联时打印警告，P4 的 Hosted 驱动打印了协处理器复位以及 SDIO 主从工作模式差异的警告。P4 开热点接收 TCP 时，服务端在收尾阶段还打印了一次 `Socket is not connected`。该轮保留了全部 60 个接收窗口，实板日志未满足零警告验收条件。

### P4C61 → S31，单跳板对板视频实测

P4C61-TINY 运行 `csi_to_web`，主控通过 SDIO 和板载 C61 开启 `WT-CSI-Web` 热点。S31-TINY 作为 STA，直接从 `192.168.4.4` 连接 P4 的 `192.168.4.1/stream.mp4`。P4 提供 1080p30、目标 8 Mb/s 的 H.264 视频。临时接收程序在 S31 上去掉 HTTP 分块头，按本机时钟统计 fMP4 正文字节和完整视频帧，电脑仅读取串口。这里测到的是端到端视频交付率。[P4 视频发送示例](../../media/csi_to_web/README.md)

| 轮次 | S31 接收情况 | 平均有效载荷 | 完整帧数 / 平均帧率 | 最长相邻完整帧间隔 |
| --- | --- | ---: | --- | ---: |
| 1 | 第 52 秒后连接关闭 | — | — | — |
| 2 | 完成 60 秒，收到 33,227,202 字节 | 4.43 Mb/s | 933 / 15.55 fps | 3.339 秒 |
| 3 | 完成 60 秒，收到 48,365,735 字节 | 6.45 Mb/s | 1,357 / 22.62 fps | 0.835 秒 |

第 2、3 轮各自使用一条持续 60 秒的 TCP 连接，分别观察到 837 和 421 个 fMP4 分片序号缺口。发送端为每个成功封装的帧递增序号，所以这些缺口对应已经编号、未交付给 S31 的视频分片。序号缺口不能用于计算无线丢包率。此次实测说明，换成 S31 直接接收，仍会出现视频交付停顿。

### 开发板开热点，Mac 直连

S31 使用板载 Wi-Fi。在信道 1 测试时，Mac 报告 2.4 GHz、802.11n、20 MHz，信号和噪声快照为 −13 / −76 dBm。

| 热点板卡 | 协议和方向 | 平均（Mb/s） | 最高一秒（Mb/s） |
| --- | --- | ---: | ---: |
| S31-TINY | TCP，板卡 → Mac | 15.17 | 24.89 |
| S31-TINY | TCP，板卡 → Mac（复测） | 18.42 | 24.05 |
| S31-TINY | TCP，Mac → 板卡 | 7.24 | 8.47 |
| S31-TINY | UDP，板卡 → Mac | 7.69 | 8.30 |
| S31-TINY | UDP，Mac → 板卡 | 8.00 | 8.28 |

板卡发送 UDP 的这一轮，板端统计成功发出 57,660,400 字节，Mac 统计收到 57,659,000 字节，两端相差一个 1400 字节的数据报。板端 iPerf 在调用 `sendto()` 前就递增序号，所以 Mac 看到的 3.90% 序号缺口也包含发送端没能送入协议栈的数据报。仅凭这个百分比无法判断无线丢包率。

#### S31 热点下的 TCP 断档

对齐 Mac 的 TCP 建连时间、Wi-Fi 日志和 S31 的串口日志后，可以看到接收停顿与 Mac 跨信道漫游扫描的时间重合。随后在同一条 TCP 连接上主动发起扫描，再次观察到了吞吐下降。诊断固件记录到板端累计确认号停滞，发送缓冲已满，Mac 通告的接收窗口仍有空间。lwIP 触发超时重传后，累计确认号继续前进，吞吐逐步恢复。逐秒变化可在接收端的 iPerf 日志中查看。

### S31 作为 STA，经 P4C61 热点与 Mac 对测

S31 和 Mac 同时加入 P4C61-TINY 上 `csi_to_web` 提供的 `WT-CSI-Web` 热点。热点为 `192.168.4.1`，Mac 获配 `192.168.4.2`，S31 获配 `192.168.4.3`。每个数据报都在同一信道上经历一次无线接收和一次无线转发。此表测量 S31 与 Mac 之间的端到端吞吐，P4C61 在这组测试中只提供热点。

| 协议和方向 | 平均（Mb/s） | 最高一秒（Mb/s） |
| --- | ---: | ---: |
| TCP，S31 → Mac | 7.17 | 9.62 |
| TCP，Mac → S31 | 3.43 | 4.31 |
| UDP，S31 → Mac | 7.81 | 8.29 |
| UDP，Mac → S31 | 6.73 | 8.14 |

S31 在上述 AP 和 STA 测试期间均未自行重启。驱动在启动和关联时打印了 Wi-Fi 警告，未满足仓库的零警告验收条件。

## 本地仿真结果

使用 esp-emu v1.2.0 和 macOS 的 iPerf 2.2.1 验证 S31 和 P4C61。两块板的 AP 固件均创建了热点、分配了 DHCP 地址，并收到了电脑发送的 TCP 数据。在该版本 SoftAP 的虚拟站点上，板卡主动发起的 TCP 连接被复位，两个 UDP 方向也未观察到接收数据。切换为 STA 后，两块板均完成 TCP 和 UDP 双向收发。P4 的仿真通过 SDIO 连接虚拟 C6 协处理器，C61 的实际无线吞吐需在实板上测量。[模拟器的 SoftAP 网络支持](https://github.com/espressif/esp-emulator/blob/v1.2.0/docs/guides/NETWORKING.md#firmware-running-its-own-soft-ap)

以下是 S31 在 AP 模式下接收限速测试流量的串口节选，数值仅用于确认数据到达。

```log
I (715) wifi_iperf: AP WT-iPerf on channel 1, IPv4 192.168.4.1
[  1] local 192.168.4.1:59114 connected to 192.168.4.2:50000
[  1]  0.0- 3.0 sec    0.38 MBytes    1.00 Mbits/sec
```

观察期间主控均未自行重启。S31 冷启动有 RF 校准和功率表警告，P4 的 Hosted 驱动打印了复位 GPIO13 的警告。虚拟 C6 还报告了能力差异、首次 RF 校准以及关联前查询 AP 信息失败（`ESP_ERR_WIFI_CONN`）。两组仿真均未满足仓库的零错误、零警告验收条件。
