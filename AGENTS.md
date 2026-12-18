# WT BSP 开发约定

## 铁律

1. **新增优先于修改。** 在设计框架时，为可扩展的板卡、feature 和示例预留发现、配置和构建接入点。新增模块只添加该模块所需的文件，对已有文件的修改仅限相关文档。若接入仍依赖改动公共代码、构建配置或注册清单，先按独立的框架需求解决扩展点，再接入模块。
2. **源文件和头文件遵循模板。** 每个源文件和头文件都要使用对应模板，并在关键位置说明硬件约束、资源时序或其他实现原因。所有头文件中的接口都要有完整的 Doxygen 注释，写清用途、参数、返回值以及适用的资源所有权和生命周期。参见 `C/H 文件模板与注释`。
3. **通过小示例验收。** 在 `examples/` 下用完整、易读、可独立构建和运行的小工程验证单项功能，由 AI 使用本地 `esp-emu` 逐个运行和验收。复杂示例按功能拆分为多个独立工程。示例无法覆盖且确有验证需要时，才添加额外测试代码或脚本，并写清验证目标和运行方式。 [Espressif esp-emulator](https://github.com/espressif/esp-emulator)

使用 AI 新增板卡、feature、示例或其他仓库内容时，先读取并执行仓库内的技能。向维护者列出新增和修改的文件，获得明确同意后再实施。 [新增内容确认技能](skills/wt-bsp-change-gate/SKILL.md)

## 支持范围

WT9932C2-TINY、WT9932C3-TINY、WT9932C5-TINY 和 WT9932C61-TINY 支持板卡信息、RGB、BOOT 按键和片上 Wi-Fi。四款板的 GPIO6 均接一颗 WS2812。C2、C61 的 RGB 驱动工作期间独占 SPI2，C3、C5 使用 RMT。J6 低电平有效，板上已有外部上拉，C5 接 GPIO28，其余三款接 GPIO9。[板卡原理图与预设](README_CN.md#c-系列)

支持 WT9932S31-TINY、WT9932P4-TINY、WT9932P4C61-TINY 和 WT9932P4X-TINY 的板卡信息、四线 SDMMC、RGB 和按键。板级接线以对应型号和硬件版本的原理图为依据。

WT9932P4-TINY、WT9932P4C61-TINY 和 WT9932P4X-TINY 支持配套 ST7102 显示屏的 ST7123 触摸控制器，也可通过 MIPI CSI 接入外置摄像头。

WT9932S31-TINY 支持通过 DVP 接入 GC2145 摄像头模组。板卡配置描述接口接线，应用按用途选择 GC2145 的 720p30 模式。画面取色示例使用高字节先传的 RGB565，性能测试和 JPEG 编码示例使用 UYVY。 [DVP 画面取色](examples/media/dvp_to_rgb/README.md) · [DVP 性能测试](examples/benchmark/dvp/README.md)

## 各层职责

- `components/wt_bsp/boards/<BOARD>/board.json` 描述板子上固定的硬件。包括器件身份、GPIO、信号方向和有效电平、总线及通道、接口数量和供电约束。驱动配置由构建阶段转换成带类型的 `const` C 配置。
- `components/wt_bsp/features/` 集中存放外设功能。各外设驱动目录 `wt_bsp_<feature>/` 都是可独立使用的 ESP-IDF 组件。feature 接收配置，优先使用 ESP-IDF 或已有器件驱动，并管理设备操作和清理。禁止引用具体板名、板级私有头文件或硬编码某块板的固定 GPIO。
- `wt_bsp` 向应用提供 `wt_bsp.h` 入口和板卡信息查询。公共初始化和清理由 BSP 编排，使用生成的私有静态板卡描述来调用各 feature。共享总线和电源应有明确的所有者，使用它们的 feature 按契约借用。
- `examples/` 和应用负责使用策略，例如点灯颜色、SD 卡挂载路径、主动开始采集、录像和 USB 输出。

独立应用可以把所需的 `wt_bsp_<feature>/` 加到组件搜索路径并直接依赖它。BSP 工程只把 `components/` 加到组件搜索路径，由 `wt_bsp/idf_component.yml` 按配置引入所需的驱动组件。

## 新增板卡

复用现有驱动的新板，只需添加 `components/wt_bsp/boards/<BOARD>/` 并填写 `board.json`。目录名以大写字母开头，使用大写字母和数字，允许用连字符或下划线分隔。目录名也是板卡显示名，生成 Kconfig 符号时会把连字符转成下划线。例如 `MY-P4-BOARD` 对应 `WT_BSP_BOARD_MY_P4_BOARD`。归一化后的符号必须唯一。`NAME` 和 `HAS_*` 保留给公共配置。

### 1. 填写板卡清单

下面是一块带外部上拉、低有效按键的 P4 板卡示例。将目标芯片、版本和接线替换为自己的板卡数据。

```json
{
  "schema_version": 1,
  "target": "esp32p4",
  "version": [1, 0],
  "devices": [
    {
      "name": "BUTTON",
      "driver": "button",
      "config": {
        "gpio_num": 35,
        "active_level": 0,
        "enable_pull": false
      }
    }
  ]
}
```

- `schema_version` 表示清单格式，当前为 `1`。`target` 是 ESP-IDF 目标芯片名。`version` 是板卡硬件版本的主、次版本号。
- `devices` 按初始化顺序排列。每条记录的 `name` 在本板唯一，使用大写字母、数字或下划线，首字符为字母。`INVALID` 和 `ID_COUNT` 是保留名。示例中的 `BUTTON` 生成 `WT_BSP_DEVICE_BUTTON`，供按键示例使用。先验证板名和版本时，`devices` 可以填空数组。
- `driver` 使用 [driver_schema.json](components/wt_bsp/driver_schema.json) 中的驱动名。`config` 填写该驱动要求的全部字段。多个设备可使用同一个驱动名，每个设备各写一条记录和自己的接线。
- 板载共享总线和外接器件分别登记。例如，在 `I2C0` 中描述总线端口和引脚，在 `TOUCH` 中描述触摸控制器的地址、触摸区域和方向。 [WT9932P4C61-TINY 板卡配置](components/wt_bsp/boards/WT9932P4C61-TINY/board.json)
- 将最低芯片版本、Flash 容量等板卡专用的 SDK 选项放在板卡目录的 `sdkconfig.defaults`。目标芯片取自 `board.json`，板卡选项由目录名生成。示例自己的 `sdkconfig.defaults` 负责选择所需外设。

### 2. 选板并验证

从仓库根目录进入示例，运行 `idf.py set-board`，按提示选择板卡，再构建固件。以下以按键示例为例。

```sh
cd examples/peripherals/button
idf.py set-board
idf.py build
```

`idf.py set-board` 运行 BSP 注册的 CMake 目标。脚本扫描 `boards/*/board.json`，按示例的 `sdkconfig.defaults` 启用的外设筛选可选板卡。 [选板实现](components/wt_bsp/set_board.cmake)

选板后，脚本从 `board.json` 读取目标芯片，从目录名推导板卡选项，再读取板卡目录的 `sdkconfig.defaults`（如有）。跨芯片时先对当前构建目录执行 `idf.py fullclean`，仅在清理子进程中设置 `IDF_COMPONENT_MANAGER=0`，保留工程的 `managed_components`。同一芯片换板或重复选板时跳过清理。构建目录不得包含工程目录或 `SDKCONFIG` 文件，脚本会同时检查原始路径和符号链接解析后的路径。

当前工程配置与选板预设不一致时，脚本将原 `sdkconfig` 备份为 `sdkconfig.old`，并用选板预设生成工程的 `sdkconfig`。清理失败时保留原配置和已有备份。后续构建使用工程目录的 `sdkconfig.defaults` 补齐未设置的选项。

如果已有构建目录提示找不到 `set-board` 目标，运行一次 `idf.py reconfigure` 再选板。

`idf.py menuconfig` 顶层 `WT BSP` 菜单中的板卡选项由生成器根据 `board.json` 生成，并按工程的目标芯片显示。只在菜单里切换板名时，最低芯片版本等 SDK 设置沿用工程当前值。使用 `idf.py set-board` 会一并应用板型和板卡专用 SDK 设置，选板后可在 `Component config → WT BSP` 调整外设开关。

构建时，生成器按当前 SDK 配置生成该板的 `wt_bsp_board_devices.h` 和 `board.c`。检查选板项、`compile_commands.json` 的板级源文件，以及 Hello World 的板名和版本。按键示例应能通过 `WT_BSP_DEVICE_BUTTON` 取得句柄并报告事件。

## 新增 feature

feature 扩展点应让模块通过新增文件接入 BSP。每个 feature 维护自己的构建开关，驱动的字段规则和组件依赖由公共文件维护。接入新 feature 若需要修改这些公共文件，先按铁律解决框架扩展点。下面用 `gpio_led` 说明独立组件的接口和现有 BSP 使用的配置格式。

驱动标识始终用同一个小写名称，Kconfig 和驱动枚举使用它的大写形式 `GPIO_LED`。板卡设备名代表用途，例如 `STATUS_LED`，应用用 `WT_BSP_DEVICE_STATUS_LED` 找到它。

### 1. 实现独立的驱动组件

在 `components/wt_bsp/features/wt_bsp_gpio_led/` 添加下面的文件。可以参考现有 [按键 feature](components/wt_bsp/features/wt_bsp_button) 的结构。

| 文件 | 要提供的内容 |
| --- | --- |
| `include/wt_bsp_gpio_led.h` | 不透明句柄 `wt_bsp_gpio_led_t`、配置类型 `wt_bsp_gpio_led_config_t`、初始化、配置查询、清理和设备操作接口。 |
| `include/wt_bsp_gpio_led_port.h` | 包含公共头，并定义可由调用方静态分配的完整类型 `wt_bsp_gpio_led_obj_t`。 |
| `wt_bsp_gpio_led.c` | 实现驱动和生命周期。固定接线通过配置传入，硬件资源由驱动成对获取和释放。 |
| `CMakeLists.txt` | 注册源文件和 `include`。公共头及 port 头需要的组件用 `REQUIRES`，实现专用的依赖用 `PRIV_REQUIRES`。 |
| `config/Kconfig` | 声明该 feature 的板卡能力、外设开关和构建依赖值。 |

将下面的类型和函数声明放入公共头，并包含 `<stdbool.h>` 和 `esp_err.h`。生成器用配置类型和初始化、清理接口连接驱动。

```c
typedef struct wt_bsp_gpio_led_obj_t *wt_bsp_gpio_led_t;

typedef struct {
    int gpio_num;
    bool active_high;
} wt_bsp_gpio_led_config_t;

esp_err_t wt_bsp_gpio_led_init(wt_bsp_gpio_led_t led,
                             const wt_bsp_gpio_led_config_t *config);
esp_err_t wt_bsp_gpio_led_get_config(wt_bsp_gpio_led_t led,
                                    wt_bsp_gpio_led_config_t *out_config);
esp_err_t wt_bsp_gpio_led_deinit(wt_bsp_gpio_led_t led);
```

每个公开设备对象提供带类型的 `wt_bsp_<feature>_get_config()`。初始化成功后即可查询，包括打开设备或挂载介质之前。接口只在成功时将初始化配置复制到调用方的输出结构体，内嵌数组随结构体一起复制。配置副本归调用方。空句柄或空输出指针返回 `ESP_ERR_INVALID_ARG`，未初始化的对象返回 `ESP_ERR_INVALID_STATE`。调用方将查询与初始化、反初始化串行执行。应用通过此接口取得板级接线，例如配网示例从 BOOT 按键的配置读取网页显示的 GPIO。

在 `wt_bsp_gpio_led_port.h` 提供完整的静态对象类型。结构体标签要与公共头的句柄声明一致，类型别名供生成的 `board.c` 使用。

```c
#include "wt_bsp_gpio_led.h"

typedef struct wt_bsp_gpio_led_obj_t {
    wt_bsp_gpio_led_config_t config;
    bool initialized;
} wt_bsp_gpio_led_obj_t;
```

对象由调用方零初始化并持有。初始化中途失败时，驱动清理本次已获得的资源。清理失败时，保留可供重试的底层句柄。

对于使用 ESP-IDF GPIO 驱动的实现，组件构建文件可写成这样。

```cmake
idf_component_register(SRCS "wt_bsp_gpio_led.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_driver_gpio)
```

### 2. 配置字段、构建开关和依赖约定

现有生成器从公共驱动 schema 读取字段规则。字段名与 C 配置结构的成员名一致，板卡负责填写各字段的实际值。下面是现有格式下的驱动条目示例。 [driver_schema.json](components/wt_bsp/driver_schema.json)

```json
{
  "gpio_led": {
    "gpio_num": { "type": "integer", "minimum": 0, "maximum": 63 },
    "active_high": { "type": "boolean" }
  }
}
```

其他字段规则可参考 RGB 枚举映射和 SDMMC 引脚数组。GPIO 是否可用于输出等芯片相关检查由驱动完成。

ESP-IDF 加载 BSP 根目录的 `Kconfig`，再通过 `orsource "features/wt_bsp_*/config/Kconfig"` 发现各 feature 的配置。将配置放在 feature 的 `config/` 子目录，启用组件后同一份配置只加载一次。新增或修改该文件后，先运行 `idf.py reconfigure`，再构建固件。 [BSP Kconfig](components/wt_bsp/Kconfig)

在 `config/Kconfig` 中声明 `HAS`、`ENABLE` 和 `DEP`。生成器根据板卡设备表设置 `HAS`，工程通过 `ENABLE` 启用，组件管理器使用始终有值的 `DEP`。

```kconfig
config WT_BSP_BOARD_HAS_GPIO_LED
    bool

config WT_BSP_ENABLE_GPIO_LED
    bool "Enable GPIO LED"
    depends on WT_BSP_BOARD_HAS_GPIO_LED

config WT_BSP_DEP_GPIO_LED
    string
    default "y" if WT_BSP_ENABLE_GPIO_LED
    default "n"
```

驱动所需的 SoC 能力由 `ENABLE` 的 `depends on` 表达。工程只需设置 `ENABLE`，`HAS` 和 `DEP` 从选板和开关推导。现有组件清单通过 `DEP` 决定是否引入驱动，依赖格式如下。 [idf_component.yml](components/wt_bsp/idf_component.yml)

```yaml
  wt_bsp_gpio_led:
    path: features/wt_bsp_gpio_led
    require: public
    matches:
      - if: '$CONFIG{WT_BSP_DEP_GPIO_LED} == "y"'
```

使用板载 I²C 的工程通过 `WT_BSP_ENABLE_I2C` 启用总线。使用触摸时启用 `WT_BSP_ENABLE_TOUCH`，使用 MIPI CSI 时启用 `WT_BSP_ENABLE_CSI`，使用 DVP 时启用 `WT_BSP_ENABLE_DVP`。各开关分别控制对应的设备枚举、板级配置和组件依赖。

### 3. 设备记录与示例验证

在新增板卡的 `board.json` 中，通过 `devices` 按以下格式描述该板的实际接线。

```json
{
  "name": "STATUS_LED",
  "driver": "gpio_led",
  "config": { "gpio_num": 2, "active_high": true }
}
```

在 `idf.py menuconfig` 的 `Component config → WT BSP` 启用 feature。应用包含 `wt_bsp.h` 和驱动公共头，调用 `wt_bsp_init()` 后，通过 `wt_bsp_get_handle(WT_BSP_DEVICE_STATUS_LED)` 取得借用句柄。可选的应用调用使用 `CONFIG_WT_BSP_ENABLE_GPIO_LED` 做编译条件。

用对应示例验证板卡支持且开启、板卡支持但关闭、板卡未登记该外设三种构建配置。开启时通过示例观察初始化、操作和清理。其余两种情况检查生成的枚举、`compile_commands.json` 和组件依赖记录，确认外设已被裁剪。

## 设备组合、注册与句柄

板卡描述由公共信息和设备列表组成。JSON 每条设备记录生成一份静态对象、一份带类型的接线配置和一条设备绑定。多个设备可共用同一种驱动，并使用独立的名称和句柄。跨板使用的应用接口约定同一角色使用相同注册名。

设备枚举按启用设备在 JSON 中的顺序生成，驱动类型按首次出现顺序去重。有效设备和有效驱动类型都从 `0` 编号，两个 `INVALID` 都为 `-1`。`WT_BSP_DRIVER_COUNT` 统计当前选中且启用的驱动种类，`WT_BSP_DEVICE_ID_COUNT` 统计选中且启用的设备。应用使用板级设备的枚举符号名，序号只在当前构建有效。

`components/wt_bsp/driver_schema.json` 与 `boards/`、`features/` 并列，定义板卡配置与 feature 驱动共用的字段规则。规则支持整数范围或取值列表、布尔、字符串到 C 枚举常量的映射，以及指定长度和元素规则的数组。板卡为 `config` 提供实际值，生成器据此校验并生成带类型的 C 配置。生成的 C 直接调用 feature 接口，每个初始化和清理入口先核对传入的设备及驱动枚举。独立 feature 仍负责运行时配置检查。BSP 按设备表顺序初始化，并以逆序清理。

应用以注册名对应的枚举调用 `wt_bsp_get_handle()` 获取借用句柄，再传给 feature 的带类型接口，例如 `wt_bsp_rgb_t`。这些公开类型是不透明的结构体指针。通用查找用 `void *` 统一传递，设备不可用时返回 `NULL`。调用 `wt_bsp_deinit()` 前停止使用所有借用句柄，发生清理错误时可重试。应用负责串行调用 BSP 生命周期接口。多种驱动实现可以在 feature 内组合操作表，并通过公共接口分派。

触摸使用板载总线时，应用在 `wt_bsp_init()` 成功后分别获取 `WT_BSP_DEVICE_I2C0` 和 `WT_BSP_DEVICE_TOUCH`。从 I²C 对象调用 `wt_bsp_i2c_get_handle()` 借用原生句柄，再将其传给 `wt_bsp_touch_open(touch, bus)`。使用完毕后先关闭触摸，再清理 BSP 总线。

MIPI CSI 使用板载总线时，应用从 BSP 获取 `WT_BSP_DEVICE_CSI` 和 `WT_BSP_DEVICE_I2C0`，再将借用的原生 I²C 句柄传给 `wt_bsp_csi_open(csi, bus)`。三款 P4 板的 SCCB 共用 GPIO7/SDA 和 GPIO8/SCL，CSI 配置为 400 kHz。应用负责选择可更换摄像头的型号、传感器模式和输出格式，并提供静态帧缓冲。使用完毕后归还帧、停止采集并关闭 CSI，再释放 I²C 总线。 [CSI 公共接口](components/wt_bsp/features/wt_bsp_csi/include/wt_bsp_csi.h)

三款 P4 板都在 `board.json` 中将 `CSI_POWER` 登记在 `I2C0` 之前，配置 GPIO0 高有效、启动等待 100 ms。启用 `WT_BSP_ENABLE_CSI` 时，生成器注册 `CSI_POWER` 并静态分配对象。`wt_bsp_init()` 先使能模组并等待，再创建共享 I²C0。`wt_bsp_deinit()` 按逆序清理，在释放 I²C0 后才释放 `CSI_POWER`。配套模组的 `reset_gpio` 和 `pwdn_gpio` 均设为 `-1`。应用按需显式打开 CSI 和开始采集。同时连接配套触摸屏与摄像头时，即使应用只使用触摸，也应启用 CSI 以应用该板级时序。 [WT9932P4C61-TINY 板卡配置](components/wt_bsp/boards/WT9932P4C61-TINY/board.json)

DVP 使用 WT9932S31-TINY 的板载总线时，应用获取 `WT_BSP_DEVICE_DVP` 和 `WT_BSP_DEVICE_I2C0`，将借用的原生 I²C 句柄和传感器配置传给 `wt_bsp_dvp_open()`。SCCB 使用 GPIO0/SDA 和 GPIO1/SCL，频率为 100 kHz。应用提供两块对齐的静态 PSRAM 帧缓冲，归还借用帧后停止并关闭 DVP，再调用 `wt_bsp_deinit()` 释放总线。打开、启停、关闭和 BSP 清理在固定于同一 CPU 的任务中执行。 [DVP 公共接口](components/wt_bsp/features/wt_bsp_dvp/include/wt_bsp_dvp.h)

WT9932P4C61-TINY 将板载 ESP32-C61 登记为 `ESP_HOSTED`。`board.json` 保存 SDIO slot、位宽、时钟和接线，板卡的 `sdkconfig.defaults` 选择 Wi-Fi Remote 的协处理器目标。SDIO slot 1 供 Hosted 使用，microSD 由独立的 `SDMMC` 设备使用 slot 0。启用 `WT_BSP_ENABLE_ESP_HOSTED` 的工程选择 ESP-Hosted 的 SDIO 主机传输，并关闭 `ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN`，使 feature 能在初始化前应用板卡配置。 [板卡配置](components/wt_bsp/boards/WT9932P4C61-TINY/board.json)

应用先初始化网络接口和默认事件循环，再调用 `wt_bsp_init()` 配置并连接 Hosted，随后用标准 ESP-IDF Wi-Fi 接口初始化无线网络。通过 `WT_BSP_DEVICE_ESP_HOSTED` 取得借用句柄，用 `wt_bsp_esp_hosted_get_config()` 读取接线副本，按需查询主机组件版本和协处理器固件版本。关闭时先停止配网等网络使用者并释放 Wi-Fi，再调用 `wt_bsp_deinit()` 释放 Hosted。默认事件循环在 Hosted 释放前保持可用。 [Hosted 公共接口](components/wt_bsp/features/wt_bsp_esp_hosted/include/wt_bsp_esp_hosted.h)

## 静态对象与资源所有权

BSP 与 feature 的运行时对象和长期缓冲使用静态存储，禁止在仓库代码中用 `malloc`、`calloc`、`realloc` 或 `free` 管理它们。由板卡适配或独立应用在调用方定义零初始化的 `static wt_bsp_<feature>_obj_t`。对象类型由对应 `wt_bsp_<feature>_port.h` 提供，调用方把对象地址和配置交给 `wt_bsp_<feature>_init()`。`deinit()` 释放外设资源并复位状态，对象内存始终归调用方。BSP 按注册顺序初始化，失败时逆序回滚已经成功初始化的对象。

ESP-IDF 和托管驱动可以在其 API 内部分配资源，例如 RMT 灯带、FatFs 挂载和 SD pad LDO。Feature 使用对应 SDK API 配对获取与释放，并在清理失败时保留重试所需的句柄。应用从 BSP 借来的对象由 BSP 统一初始化和反初始化。

## 外设描述与运行行为

| 外设 | 板卡描述 | feature 和应用 |
| --- | --- | --- |
| RGB | 固定数据引脚、灯珠类型、数量、色序。 | feature 控制灯带。应用决定颜色和动画。 |
| 按键 | GPIO、有效电平和上拉或下拉配置。 | 应用约每 10 ms 轮询，feature 提供去抖、按下、释放、短点击计数和长按事件。 |
| CAMERA | MIPI CSI、DVP 等接口的固定接线、控制总线、供电、复位和固定焊接器件的型号。 | 可更换模组由工程选择。feature 或传感器驱动提供寄存器表、工作模式和采集操作。应用决定何时开流及如何消费帧。 |
| SDCARD | SDMMC slot、总线位宽和信号映射、卡检测及供电约束。 | feature 操作卡和文件系统。应用选择挂载路径及挂载时机。 |
| I²C | 端口、SDA 和 SCL 引脚、内部上拉。 | BSP 管理板载总线，使用者借用原生句柄。 |
| TOUCH | 控制器型号、I²C 地址、触摸区域和坐标方向。 | 应用传入 I²C 句柄以打开触摸，随后按需轮询。 |
| ESP-Hosted | 协处理器型号、SDIO slot、位宽、时钟、数据及复位引脚。 | BSP 应用接线并连接 Hosted。应用通过标准 Wi-Fi 接口使用网络。 |

区分板卡具备、工程启用和运行可用。关闭 feature 时检查专用源码、专用依赖和独占硬件动作是否都退出。卡槽或相机接口存在时，外接设备仍可能缺席。识别卡或探测相机的结果由相应操作返回，板卡信息与独立外设应仍可使用。

共享资源先于其使用者初始化，在最后一个使用者释放后清理。初始化失败时回滚本次已获取的资源，按依赖的逆序释放。底层清理失败时保留重试所需的状态和句柄。四线 SDMMC 由应用显式挂载，挂载失败时保留卡上的数据。

## C/H 文件模板与注释

仓库维护的 C 源文件和头文件沿用板卡信息接口的模板。文件以多行 Doxygen 注释开头，`@file` 写实际文件名，`@brief` 简述文件职责。保留已有的 `@author`、`@version`、`@date` 和版权信息。使用四空格缩进，沿用模板的分段注释和空行。 [源文件模板](components/wt_bsp/src/wt_bsp_board.c) · [公共头文件模板](components/wt_bsp/include/wt_bsp_board.h) · [移植头文件模板](components/wt_bsp/include/wt_bsp_board_port.h)

- `.c` 的分段顺序为 `Includes`、`Defines`、`Typedefs`、`Static Prototypes`、`Static Variables`、`Macros`、`Global Functions`、`Static Functions`。空分段也保留。常量定义放在 `Defines`，函数式宏放在 `Macros`，私有函数按需在 `Static Prototypes` 中声明。
- `.h` 使用唯一的包含保护宏，分段顺序为 `Includes`、`Defines`、`Typedefs`、`Global Prototypes`、`Macros`。空分段也保留。需要声明全局变量时，在 `Typedefs` 之后增加 `Global Variables`。供 C++ 调用的 C 声明使用 `extern "C"` 保护。
- 公共头、移植头和内部头中的接口，以及公开类型和配置字段，均使用多行 `/** ... */` Doxygen 注释。函数以 `@brief` 写明用途，用 `@param[in]`、`@param[out]` 或 `@param[in,out]` 标注参数方向，用 `@return` 或 `@retval` 说明成功值和实际错误返回。句柄接口说明所有权与有效期，配置字段说明适用的单位、取值或约束。实现中的普通注释用于记录硬件限制、资源顺序和其他需要说明的原因。

## 构建与验证

新环境先按 GitHub 上的说明安装 `espvm`。加载脚本后，若尚未安装 ESP-IDF v6.1，先执行 `espvm install v6.1`。 [espvm 安装说明](https://github.com/geekheart/mogon/blob/main/esp-idf/README.md)

在 zsh 中用 `espvm` 激活 ESP-IDF v6.1。

```zsh
source ~/.espvm/espvm.sh
espvm use v6.1
```

### 本地仿真验收

交付前，由 AI 按示例 README 列出的支持板卡逐组构建固件，在本机直接运行 `esp-emu`，观察从固件启动到示例运行期间的串口日志。按示例说明连接仿真所需的外设，并执行示例的操作。 [板卡仿真](README.md#板卡仿真)

每组验收同时满足以下两项即为通过。

1. 固件运行日志没有错误或警告。ESP-IDF 中的 `E (...)` 和 `W (...)` 分别为错误和警告。
2. 固件在观察期间没有自行重启。重复出现启动日志时，检查是否发生了重启。

AI 根据实际观察记录各组结果。出现错误、警告或重启时，记录对应日志和板卡、示例名称。

#### ESP32-P4 仿真参数

为 WT9932P4-TINY 生成芯片版本 v1.0 的虚拟 eFuse，使用 ESP-IDF 工具目录 `esp-rom-elfs/20241011/` 中的 `esp32p4_rev0_rom.elf`。在仿真文件中将 `BLK1.BLK_VERSION_MINOR` 设为 `2`，使 PVT 初始化读取 eFuse 块版本 v0.2。乐鑫 ESP32-P4-EYE 的出厂示例展示了这一芯片版本与 eFuse 块版本组合。 [esp-emu v1.2.0 芯片版本参数](https://github.com/espressif/esp-emulator/blob/v1.2.0/docs/guides/CLI.md#chip-revision-efuse) · [ESP32-P4-EYE 出厂示例日志](https://github.com/espressif/esp-dev-kits/blob/master/examples/esp32-p4-eye/examples/factory_demo/README.md#example-output)

在示例目录选板后运行下面的命令。将 `/path/to/` 换成 esp-emulator v1.2.0 源码和 ROM 对应的路径。每次仿真复制一份虚拟 eFuse 文件，模拟器退出时会回写该副本。

```sh
sim_dir=$(mktemp -d)
python3 /path/to/esp-emulator/tools/make-efuse.py \
  --chip esp32p4 --chip-rev 1.0 -o "$sim_dir/p4.efuse"
python3 - "$sim_dir/p4.efuse" <<'PY'
from pathlib import Path
import sys

path = Path(sys.argv[1])
data = bytearray(path.read_bytes())
assert len(data) == 336
block_minor_offset = 6 * 4 + 72 // 8
data[block_minor_offset] = (data[block_minor_offset] & ~0x07) | 2
path.write_bytes(data)
PY
cp "$sim_dir/p4.efuse" "$sim_dir/run.efuse"
idf.py merge-bin -o firmware.bin
esp-emu --chip esp32p4 --firmware build/firmware.bin \
  --rom /path/to/esp32p4_rev0_rom.elf \
  --efuse "$sim_dir/run.efuse" --console usb-jtag
```

WT9932P4C61-TINY 和 WT9932P4X-TINY 采用相同步骤生成虚拟 eFuse，将 `--chip-rev` 改为 `3.1`，并省略 `--rom` 以使用内置 ROM。

### 开发验证

修改公共选板逻辑或添加板卡时，验证选板与源码收集。修改外设支持时验证启用和关闭配置，并检查相应外设的清理流程。实板烧录使用已授权的设备端口。C2、C3、C5、C61 通过 J4 的 CH343P 连接 UART0，S31 和 P4 系列主控使用 FUSB 的 USB Serial/JTAG 接口。[S31 实板验证](README.md#s31-实板验证)

构建产物、`sdkconfig`、依赖锁文件和临时测试板不进入源码。
