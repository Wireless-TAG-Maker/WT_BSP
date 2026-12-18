# Wi-Fi 网页配网组件

本组件在原生 Wi-Fi 或 ESP-Hosted 上管理 SoftAP 配网和开机自动连接。调用方提供一份静态对象。配网页由固件内嵌，进入配网时启用 HTTP 服务，设备联网后保持 STA 连接并释放 HTTP 服务所需的内存。

## 接入应用

在 ESP-IDF v6.1 项目的组件搜索路径中加入本目录，在使用者的 `CMakeLists.txt` 中依赖 `wt_wifi_provisioning`。工程清单引入 `espressif/cjson` 作为 JSON 编解码依赖。使用远程 Wi-Fi 时，应用负责准备并启动 ESP-Hosted 链路。以 P4C61 为例，应用调用 `wt_bsp_init()` 启动板载 ESP32-C61，然后调用配网接口。 [示例依赖](../../examples/network/wifi_provisioning/main/idf_component.yml) · [ESP-Hosted 示例](../../examples/network/esp_hosted_provisioning/README.md)

1. 初始化 NVS、ESP-NETIF 和默认事件循环。Wi-Fi 驱动交给本组件管理。
2. 在应用中定义一个零初始化的 `static wt_wifi_provisioning_obj_t`。填写板型、默认名称和 WPA2 热点参数，调用 `wt_wifi_provisioning_start()`。配置字符串在停止前保持有效。
3. 按键由应用管理。持续按住的时间达到 `wt_wifi_provisioning_get_reset_hold_seconds()` 返回的阈值后，调用 `wt_wifi_provisioning_request_reset()`。组件会保留 Wi-Fi 凭据，重启并在本次启动进入配网。
4. 停止时先结束应用中的按键轮询等调用，再调用 `wt_wifi_provisioning_stop()`。应用可在此后清理自己初始化的网络基础设施。 [公共接口](include/wt_wifi_provisioning.h) · [按键接入示例](../../examples/network/wifi_provisioning/main/wifi_provisioning.c)

## 配网和保存规则

设备保存最多五组 Wi-Fi 凭据，同名 SSID 更新原条目。每轮自动连接先扫描附近网络，匹配已保存的 SSID，再从信号强的 BSSID 开始尝试。尝试预算默认为 3 次，单次等待 IP 默认为 10 秒。没有匹配项或预算用完时，设备开启热点和配网页。

通过网页连接新网络时，设备先验证能否获取 DHCP 地址，随后写入 Wi-Fi 凭据。满五条时由用户选择要替换的条目。写入成功后，配网页短暂显示重启提示，设备重启并尝试连接已保存的网络。连接或保存失败时，配网页显示失败原因，用户可以继续操作。

配置以带版本号的 JSON 保存。默认把整份 JSON 放在 NVS 的专用命名空间中。应用可挂载文件系统并设置 `fs_path`。网页选择 FS 时检测目标目录写入能力，实际切换在写入新后端并提交成功后生效。文件模式下 NVS 保留用于启动识别的后端标记。已选择的配置存储在启动时无法读取，设备开启配网页提示恢复存储，保留原来的数据和登录保护设置。

配网页的「重启设备」保留配置并尝试连接已保存的网络。「清除 Wi-Fi 凭据」在用户确认后清除已保存的网络，保留设备名称、热点、管理员和其他设置，并重启进入配网。

管理员密码和登录保护可分别设置。保护默认关闭，保存密码后可开启或关闭开关。保留已设置的验证信息以便再次启用。若修改热点配置，新名称和密码在下次开启热点时应用。

根据硬件选择示例。 [原生 Wi-Fi 网页配网](../../examples/network/wifi_provisioning/README.md) · [ESP-Hosted 网页配网](../../examples/network/esp_hosted_provisioning/README.md)
