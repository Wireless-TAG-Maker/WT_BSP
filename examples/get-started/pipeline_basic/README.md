| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY | WT9932C2-TINY | WT9932C3-TINY | WT9932C5-TINY | WT9932C61-TINY |
| ----------------- | -------------- | ------------- | ---------------- | -------------- | ------------- | ------------- | ------------- | -------------- |

# 管线入门示例

本示例用一条同步管线将整数 1～8 翻倍并打印。三个节点和运行管线的 `app_main()` 都在同一个文件中。 [示例源码](main/pipeline_basic.c)

## 数据管线

```mermaid
flowchart LR
    source["Source · next_number"] -->|"1, 2, …, 8"| processor["Processor · double_number"]
    processor -->|"2, 4, …, 16"| sink["Sink · print_number"]
```

第一次调用 `wt_pipeline_step()` 时，`next_number` 交出整数 1 的地址和字节数，`double_number` 读取它，将 2 写入自己的变量，`print_number` 随即打印 2。两个整数都由节点静态持有，可以在下一步复用，因此数据源省去了 `release` 回调。

| `app_main()` 中的调用 | 用途 |
| --- | --- |
| `wt_pipeline_init()` | 把 Source、Processor 和 Sink 按配置连起来。 |
| `wt_pipeline_start()` | 启动管线，使其可以接收输入。 |
| `wt_pipeline_step()` | 在当前任务中推进一步。前八步各打印一个结果，第九步数据源报告 `WT_PIPELINE_INPUT_END`，主循环收到 `WT_PIPELINE_STEP_END` 后退出。 |
| `wt_pipeline_deinit()` | 停止管线并复位调用方持有的管线对象。 |

## 如何使用本示例

### 硬件准备

准备上表中的任一板卡和一根 USB 数据线即可。C2、C3、C5、C61-TINY 连接 **J4**，通过 CH343P 的 UART0 串口烧录和查看输出。WT9932S31-TINY 连接 **J2**，三款 P4 板卡连接 **FUSB**。

C2（26 MHz）的默认监视器波特率为 74880，C3、C5 和 C61 为 115200。烧录速度单独设置。

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。运行选板命令，按提示输入实际板型的编号。

```sh
cd examples/get-started/pipeline_basic
idf.py set-board
```

### 构建与烧录

看到 `Selected` 后，在同一目录构建并烧录。将 `PORT` 换成实际串口，按 `Ctrl+]` 退出监视器。

```sh
idf.py build
idf.py -p PORT flash monitor
```

## 示例输出

以下是 WT9932S31-TINY 的本地仿真串口节选。每次启动只运行一遍管线，打印完 16 后，`app_main()` 返回。

```log
2
4
6
8
10
12
14
16
I (28) main_task: Returned from app_main()
```

## 本地仿真

管线的数据全部来自软件。选板并构建后，按对应芯片运行 `esp-emu`，观察上述输出。 [板卡仿真](../../../README.md#板卡仿真) · [ESP32-P4 仿真参数](../../../AGENTS.md#esp32-p4-仿真参数)

例如，选择 WT9932C3-TINY 后运行以下命令。验证 WT9932C5-TINY 时，先重新选板和构建，再将 `--chip` 改为 `esp32c5`。[esp-emu v1.6.0](https://github.com/espressif/esp-emulator/tree/v1.6.0#readme) 未提供 ESP32-C2 和 ESP32-C61 模型，这两款请在实板上核对 8 个输出值。

```sh
idf.py merge-bin -o firmware.bin
esp-emu --chip esp32c3 --firmware build/firmware.bin --console uart0
```

## 故障排查

- 如果打开监视器时已经错过数字，保持串口连接并复位板卡，即可重新看到完整输出。
- 如果 C 系列板卡的应用没有输出，确认选择的是板上 J4 对应的 CH343P 串口，并检查控制台是否为 UART0。
- 如果无法打开串口，核对板型、USB 接口和命令中的 `PORT`，并关闭占用该端口的程序。
