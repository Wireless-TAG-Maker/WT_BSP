| Supported Targets | WT9932S31-TINY | WT9932P4-TINY | WT9932P4C61-TINY | WT9932P4X-TINY | WT9932C2-TINY | WT9932C3-TINY | WT9932C5-TINY | WT9932C61-TINY |
| ----------------- | -------------- | ------------- | ---------------- | -------------- | ------------- | ------------- | ------------- | -------------- |

# Hello World 示例

本示例验证 WT BSP 的基本接入。`app_main()` 调用 `wt_bsp_init()`，通过 `wt_bsp_get_board()` 获取板卡信息，再在串口打印板型和硬件版本。工程默认只使用 BSP 的板卡信息功能。

## 如何使用本示例

### 硬件准备

准备上表中的任一板卡和一根 USB 数据线。连接后确认系统识别的串口。

| 板卡 | 烧录与日志接口 |
| --- | --- |
| C2、C3、C5、C61-TINY | J4，板载 CH343P 将 USB 转为 UART0 |
| S31-TINY | J2 USB Serial/JTAG |
| P4、P4C61、P4X-TINY | FUSB |

C2（26 MHz）的默认监视器波特率为 74880，C3、C5 和 C61 为 115200。烧录速度单独设置。

### 配置工程

在已激活 ESP-IDF v6.1 的终端中，从仓库根目录进入示例。运行 `set-board` 时按提示输入实际板型的编号。 [构建与选板](../../../README.md#构建与选板)

```sh
cd examples/get-started/hello_world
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

问候语在每次启动时打印一次。以下是 WT9932P4-TINY 的仿真串口片段。

```log
I (29) main_task: Calling app_main()
Hello world! WT9932P4-TINY V0.1
```

`WT9932P4-TINY` 和 `V0.1` 分别来自所选板卡的名称和 PCB 硬件版本。WT9932S31-TINY 对应 `V1.1`，WT9932P4C61-TINY 对应 `V1.0`，WT9932P4X-TINY 也对应 `V0.1`。ESP-IDF 启动日志中的 `App version` 是应用版本。

四款 C 系列板卡均显示 `V1.0`。例如，选择独立的 WT9932C61-TINY 后，预期输出为 `Hello world! WT9932C61-TINY V1.0`。WT9932P4C61-TINY 的主控为 ESP32-P4，选板时请核对完整型号。

## 工程文件

| 文件 | 用途 |
| --- | --- |
| [CMakeLists.txt](CMakeLists.txt) | 定义 `hello_world` 工程，并将仓库的 `components/` 加入组件搜索路径。 |
| [sdkconfig.defaults](sdkconfig.defaults) | 声明工程默认的目标、板卡和串口设置。 |
| [main/CMakeLists.txt](main/CMakeLists.txt) | 注册应用入口并声明对 `wt_bsp` 的依赖。 |
| [main/hello_world.c](main/hello_world.c) | 初始化 BSP、查询板卡信息并输出问候语。 |

## 故障排查

- **串口只有启动日志或错过问候语。** 保持监视器打开并复位板卡，查看 `Calling app_main()` 之后的输出。
- **板名或版本与预期不同。** 核对 `set-board` 提示中选中的板型，重新构建并烧录该工程。
- **C 系列串口乱码或 Flash 容量不符。** 按硬件准备中的板型核对 CH343P 串口的监视器波特率。重新运行 `idf.py set-board` 应用板卡预设，并核对实装模组。C2 预设为 26 MHz 晶振、2 MB Flash，C3、C5 和 C61 默认使用 4 MB Flash。
- **烧录失败或监视器无法打开端口。** 核对硬件准备中指定的 USB 接口，确认 `PORT` 对应这块板卡，并关闭占用该端口的其他程序。
