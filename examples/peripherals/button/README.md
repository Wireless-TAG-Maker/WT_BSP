| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY | WT9932C2-TINY | WT9932C3-TINY | WT9932C5-TINY | WT9932C61-TINY |
| ----------------- | -------------- | ------------- | ---------------- | -------------- | ------------- | ------------- | ------------- | -------------- |

# 板载按键示例

示例通过 `WT_BSP_DEVICE_BUTTON` 获取板载 BOOT 按键，每约 10 ms 调用 `wt_bsp_button_poll()`。驱动对 GPIO 输入去抖，应用在串口报告按下、释放、短按次数和长按。 [示例源码](main/button.c)

## 如何使用本示例

### 硬件准备

准备上表中的任一板卡和一根 USB 数据线。各板均使用低电平有效的板载 BOOT 按键。

| 板卡 | 烧录与日志接口 | BOOT 按键 |
| --- | --- | --- |
| C2、C3、C61-TINY | J4，CH343P 转 UART0 | J6，GPIO9 |
| C5-TINY | J4，CH343P 转 UART0 | J6，GPIO28 |
| S31-TINY | J2 USB Serial/JTAG | SW2，GPIO61 |
| P4、P4C61、P4X-TINY | FUSB | GPIO35 |

C2（26 MHz）的默认监视器波特率为 74880，C3、C5 和 C61 为 115200。烧录速度单独设置。

J6 已接外部上拉，板卡配置关闭 GPIO 内部上拉。

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例，按提示输入目标板卡的编号。示例默认启用 `CONFIG_WT_BSP_ENABLE_BUTTON`。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/peripherals/button
idf.py set-board
```

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成实际串口。

```sh
idf.py build
idf.py -p PORT flash monitor
```

按 `Ctrl+]` 退出串口监视器。

## 示例输出

串口显示 `BSP ready on <板卡名>` 后，可核对当前固件对应的板卡。看到 `Polling board button` 后，按下表操作 BOOT 按键。按下和释放各需保持稳定至少 20 ms，驱动才会报告对应事件。

| 操作 | 预期日志 |
| --- | --- |
| 短按一次并松手 | 先输出 `Button pressed` 和 `Button released`，约 300 ms 后输出 `Button clicks: 1`。 |
| 连续短按两次，第一次松手与第二次按下间隔短于 300 ms | 分别输出两组按下和释放，最后一次释放约 300 ms 后输出 `Button clicks: 2`。 |
| 按住 BOOT，看到长按日志后松手 | 输出 `Button pressed`，约 1 s 后输出一次 `Button long press`，松手后输出 `Button released`。 |

以下日志来自 WT9932P4-TINY 仿真中的一次短按和一次长按。

```log
I (30) button: Polling board button
I (310) button: Button pressed
I (400) button: Button released
I (680) button: Button clicks: 1
I (910) button: Button pressed
I (1890) button: Button long press
I (2210) button: Button released
```

## 故障排查

- 串口没有启动日志时，检查 USB 数据线、板卡接口和实际串口，确认 `idf.py -p PORT flash monitor` 已成功完成烧录。
- 构建提示缺少 `CONFIG_WT_BSP_ENABLE_BUTTON` 时，先按页首的 Supported Targets 表格核对所选板卡，再运行 `idf.py menuconfig`，在 `Component config → WT BSP` 启用 `Enable button state machine`，保存后重新构建。
- 能看到 `Polling board button` 但没有事件时，核对启动日志的板卡名，并按住该板的 BOOT 按键至少 20 ms。
- 如果复位时一直按着 BOOT 而进入下载模式，先松开 BOOT 并复位，等应用开始轮询后再测试。
- 为自定义板卡构建时若提示 `WT_BSP_DEVICE_BUTTON` 未定义，确认 `board.json` 中的按键设备名是 `BUTTON`。 [新增板卡](../../../AGENTS.md#新增板卡)
