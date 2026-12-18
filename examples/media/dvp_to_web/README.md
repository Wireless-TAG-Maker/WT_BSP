| Supported Targets | WT9932S31-TINY |
| ----------------- | -------------- |

# DVP 摄像头网页预览示例

WT9932S31-TINY 的 GC2145 摄像头通过 DVP 输出 1280 × 720、标称 30 FPS 的 UYVY 图像。ESP32-S31 硬件编码器生成 JPEG，板卡通过自身的 Wi-Fi 热点向浏览器提供单路 MJPEG 预览。

## 管线

```mermaid
flowchart LR
    sensor["GC2145"] -->|"DVP · 720p30 UYVY"| source["DVP 源节点"]
    source -->|"借用的 UYVY 帧"| jpeg["JPEG 编码节点"]
    jpeg -->|"单帧 JPEG"| part["media_multipart"]
    part -->|"一个完整的 MIME 分段"| web["media_web"]
    web -->|"HTTP · MJPEG"| browser["浏览器"]
```

DVP 源节点从静态 PSRAM 缓冲借出原始帧。硬件编码器把 JPEG 写到预留头部空间之后，管线归还原始帧。multipart 节点就地补入边界、`Content-Length` 和结尾换行，形成一个可独立显示的分段。Web 节点在回调返回前将完整分段保存到自己的缓冲，发送任务独立写入网络。发送慢时，待发位置只保留最新一帧，正在发送的分段仍会完整发出。[管线组装](main/pipeline.c) · [multipart 封装](../common_components/media_multipart/multipart.c) · [HTTP 输出](../common_components/media_web/web_output.c) · [板载播放器](main/web/index.html)

## 硬件准备

- WT9932S31-TINY 和配套 GC2145 摄像头模组，例如 CKS-K210-GC3.1。断电后按板卡接口和模组标识确认排线方向，再接入 DVP FPC。 [板卡接线](../../../components/wt_bsp/boards/WT9932S31-TINY/board.json)
- 一根 USB 数据线接 J2 USB Serial/JTAG，用于烧录和查看串口日志。
- 一台可连接 Wi-Fi 并打开浏览器的手机或电脑。

## 选板、构建与烧录

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例，运行 `idf.py set-board` 并选择 WT9932S31-TINY。将 `PORT` 替换为 J2 的实际串口。

```sh
cd examples/media/dvp_to_web
idf.py set-board
idf.py build
idf.py -p PORT flash monitor
```

示例启用 I²C、DVP 和 250 MHz PSRAM。采集、编码和 Web 输出缓冲均为静态对象。应用在 CPU0 打开、启动并关闭 DVP，满足采集中断的亲和性要求。 [示例默认配置](sdkconfig.defaults)

## 查看画面

1. 连接热点 `WT-DVP-Web`，默认密码为 `camera123`。热点用于浏览器和板卡之间的本地通信。手机提示无互联网连接时，保持当前 Wi-Fi 连接。
2. 在浏览器打开 `http://192.168.4.1/`。页面自动开始实时预览。示例同时服务一个预览连接，切换设备前点击「停止预览」。
3. 若能打开网页但画面为空，检查是否已有预览连接，查看串口是否报告 GC2145 探测、采集或编码错误。

## 仿真

在 esp-emu v1.2.0 上使用 GC2145 的 SCCB 寄存器模型和 720p UYVY 彩条输入。通过虚拟热点首次播放、停止、重连均成功，占用期间第二路视频请求返回 HTTP 503。让接收端暂停读取 700 ms 后恢复，随后连续收到五个完整的 multipart 分段，JPEG 可解码为 1280 × 720。DVP 和热点启动日志节选如下。 [本地仿真验收](../../../AGENTS.md#本地仿真验收)

```log
I (809) wt_bsp_dvp_gc2145: GC2145 PID=0x2145, configured for 1280x720 UYVY
I (865) dvp_to_web: 1280x720 DVP capture at 30 FPS. Join WT-DVP-Web and open http://192.168.4.1/
```

仿真期间无固件错误和重启。日志包含 Wi-Fi 初始化警告。

## 实机验证

WT9932S31-TINY 接 GC2145。示例增大了 lwIP TCP 发送缓冲和 Wi-Fi 发送队列，并保留 JPEG 编码质量 60。Chrome 在 22.52 秒内收到 676 帧完整的 1280 × 720 JPEG，平均 30.0 FPS，JPEG 有效吞吐约 11.9 Mb/s。另一次 45 秒的网页预览采样测到约 29.9 次图像更新每秒。

Chrome 可以连续停止并重新打开预览，播放期间首页仍可访问，第二路预览返回 HTTP 503。画面内容和无线链路变化时，接收帧率会随之变化。

```log
I (1714) dvp_to_web: 1280x720 DVP capture at 30 FPS. Join WT-DVP-Web and open http://192.168.4.1/
```

观察期间未重启。串口记录了 Wi-Fi 驱动警告，以及客户端关闭连接时的 HTTP 接收警告。
