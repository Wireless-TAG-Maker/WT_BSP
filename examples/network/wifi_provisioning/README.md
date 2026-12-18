| Supported Targets | WT9932S31-TINY | WT9932C2-TINY | WT9932C3-TINY | WT9932C5-TINY | WT9932C61-TINY |
| ----------------- | -------------- | ------------- | ------------- | ------------- | -------------- |

# 原生 Wi-Fi 网页配网示例

示例使用开发板的片上 Wi-Fi 启动网页配网。管理页的 HTML、CSS 和 JavaScript 随固件链接，由设备直接提供。配置默认存入 NVS，S31-TINY 还可保存到 microSD。 [配网组件](../../../components/wt_wifi_provisioning/README.md)

| 板卡 | 首次配网热点 | 默认设备名 | BOOT 按键 |
| --- | --- | --- | --- |
| WT9932C2-TINY | `WT-Setup-C2` | `wt-c2` | J6，GPIO9 |
| WT9932C3-TINY | `WT-Setup-C3` | `wt-c3` | J6，GPIO9 |
| WT9932C5-TINY | `WT-Setup-C5` | `wt-c5` | J6，GPIO28 |
| WT9932C61-TINY | `WT-Setup-C61` | `wt-c61` | J6，GPIO9 |
| WT9932S31-TINY | `WT-Setup-31` | `wt-s31` | SW2，GPIO61 |

## 构建与烧录

四款 C 系列板卡通过 J4 连接电脑，选择 CH343P 转接的 UART0 串口。C2（26 MHz）的默认监视器波特率为 74880，C3、C5 和 C61 为 115200。烧录速度单独设置。

S31-TINY 使用 J2 USB Serial/JTAG。在已激活 ESP-IDF v6.1 的终端中进入示例目录，运行 `idf.py set-board` 并按页首支持表选择实际板型。将 `PORT` 替换成实际串口。

```sh
cd examples/network/wifi_provisioning
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

通用选板菜单也可能列出带 BOOT 按键的 P4 板卡。P4、P4X 没有片上 Wi-Fi，P4C61 通过 SDIO 连接协处理器，请使用 [ESP-Hosted 配网示例](../esp_hosted_provisioning/README.md) 为 P4C61 配网。

## 网页配网

1. 首次启动时，连接上表中对应板型的热点，默认密码为 `configure123`。可在 `idf.py menuconfig → Wi-Fi provisioning example` 修改热点初始值。
2. 打开 `http://192.168.4.1/`，在「Wi-Fi」页面选择网络，输入密码并连接。设备获取 DHCP 地址并保存凭据后，网页会提示重启。重启后设备自动连接已保存的网络，在串口显示联网地址。此时配网热点和 HTTP 服务均已关闭。
3. 需要再次打开配网页时，在设备运行中按住 BOOT 达到设定时长（默认 3 秒），再连接重新开启的配网热点。设备重启进入配网，保留已有的 Wi-Fi 凭据。
4. 「系统」可调整设备名、配网热点、自动连接次数、单次连接超时和 BOOT 长按时长。管理员登录保护默认关闭，保存管理员密码后可单独开启。选择「重启设备」会保留设置并尝试自动连接。选择「清除 Wi-Fi 凭据」并确认后会删除全部已保存网络并重启进入配网，其他设置与管理员密码保留。

### 文件系统存储（仅 S31-TINY）

配置默认以 JSON 文本存入 NVS。在 `Wi-Fi provisioning example` 启用 `Mount microSD for filesystem-backed settings`，插入已格式化的可写 FAT 卡。示例启动后将卡挂载到 `/data`。在网页中选择文件系统，组件检查 `/data/wifi_provisioning.json` 所在目录是否可写。检查通过后可切换并保存，检查失败时保留原存储和现有记录。

### 故障排查

- 搜不到默认热点时，核对串口中的板名。设备有已保存的设置时会使用自定义热点名或尝试自动连接。已联网时可在应用运行中长按 BOOT 重新进入配网。
- 能连上热点但管理页打不开时，确认手机仍连接设备热点。若系统提示热点无法上网，选择保持连接，再用浏览器打开 `http://192.168.4.1/`。

## 实板验证

使用 P4C61 的测试热点完成网页配网后，WT9932S31-TINY 保存凭据并软件重启一次。重启后的 STA 地址可 ping 通，TCP 80 拒绝连接。串口记录了此时的内部空闲堆。

```log
I (23337) wifi_provisioning: Saved network credentials; scheduling software restart
rst:0xc (SW_CPU_RESET),boot:0x58 (SPI_FAST_FLASH_BOOT)
I (4233) wifi_provisioning: Online: WT-Setup-P4C61, IPv4 192.168.4.2, free internal heap 343036 bytes
```

## 仿真

用 WT9932S31-TINY 选板配置构建合并镜像。在临时目录中复制一份供仿真写入，以下命令中的热点密码须与项目初始配置一致。 [板卡仿真](../../../README.md#板卡仿真) · [SoftAP 与端口转发](https://github.com/espressif/esp-emulator/blob/v1.2.0/docs/guides/NETWORKING.md#firmware-running-its-own-soft-ap)

```sh
idf.py merge-bin -o firmware.bin
sim_dir=$(mktemp -d)
cp build/firmware.bin "$sim_dir/flash.bin"
esp-emu --chip esp32s31 --firmware "$sim_dir/flash.bin" \
  --elf build/wifi_provisioning.elf --console usb-jtag --save-state \
  --wifi-fw-ap-password configure123 --wifi-ssid WT-Emulated \
  --wifi-password example123 --wifi-auth wpa2-psk \
  --net 'user,net=10.0.2.0/24,hostfwd=tcp:127.0.0.1:18080-:80'
```

验证 C3 或 C5 时先选板并重新构建。使用对应的 `--chip esp32c3` 或 `--chip esp32c5`，并将控制台改为 `--console uart0`。esp-emu v1.6.0 未提供 C2 和 C61 模型，这两款请使用实板验证。

在宿主打开 `http://127.0.0.1:18080/`，使用虚拟 Wi-Fi `WT-Emulated` 和密码 `example123` 验证配网。观察设备在凭据保存后重启并自动联网。串口显示联网后，主机上的配网地址应停止响应 HTTP。可在上表对应 GPIO 上模拟长按 BOOT，重启进入配网后检查已保存网络，再从网页执行「清除 Wi-Fi 凭据」验证清除流程。

验证文件系统时，在已启用 microSD 的 S31 构建的启动命令上添加 `--sd /path/to/card.img,slot=0`，使用可写 FAT 镜像副本。在配网页切换存储方式，经普通重启和 BOOT 重新进入配网后，检查设置是否保留。
