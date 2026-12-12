# ChronoZ 架构设计、代码规范与 Flash 分区方案

本文档定义了 **ChronoZ** 智能手表固件（基于 Zephyr RTOS 4.5.0）的工程目录结构、分层职责边界、代码风格规范以及 16MB Flash 存储分区规划，作为后续跨平台开发（ESP32-S3 / STM32 / `native_sim`）与团队协作的统一基准。

---

## 一、 工程目录结构设计

工程采用 Zephyr **独立应用（Freestanding Application）** 模式，结合 **HWMv2 板级规范** 与 **`app` / `service` / `impl` 三层软件架构** 组织：

```text
ChronoZ/
├── .gitignore                        # 忽略 build/ 等临时构建产物
├── .clang-format                     # 对齐 Zephyr 官方风格的 C 代码格式化配置
├── CMakeLists.txt                    # 顶层构建脚本（声明 BOARD_ROOT 与平台条件编译）
├── Kconfig                           # 项目自定义 Kconfig 菜单入口
├── prj.conf                          # 全平台公共配置（LOG、Zbus、SMF、LVGL、LittleFS）
├── sysbuild.conf                     # 多镜像构建配置（启用 MCUboot OTA）
│
├── boards/                           # 板级定义与配置隔离
│   ├── chronoz/
│   │   └── esp32s3_onyx/             # Waveshare 1.8" AMOLED 自定义开发板（HWMv2）
│   │       ├── board.yml
│   │       ├── board.cmake
│   │       ├── Kconfig.esp32s3_onyx
│   │       ├── esp32s3_onyx_esp32s3_procpu.dts
│   │       └── esp32s3_onyx_esp32s3_procpu_defconfig
│   ├── native_sim.overlay            # PC 仿真设备树（SDL 模拟屏幕/按键）
│   └── native_sim.conf               # PC 仿真配置
│
├── dts/
│   └── bindings/                     # 自定义外设的设备树绑定文件（.yaml）
│
├── drivers/                          # Out-of-tree 驱动（Zephyr 主线未内置的器件）
│   ├── CMakeLists.txt
│   ├── Kconfig
│   ├── display/                      # QSPI AMOLED 驱动（SH8601 / CO5300）
│   ├── input/                        # 触摸芯片驱动（FT3168 / CST820）
│   └── sensor/                       # AXP2101 / QMI8658 等传感器驱动
│
├── src/
│   ├── main.c                        # 系统入口：初始化核心服务、启动 SMF 状态机
│   │
│   ├── app/                          # 【应用层】纯 UI 交互与整机状态编排
│   │   ├── smf/
│   │   │   └── sys_state.c           # 整机层级状态机（Active / AOD / Sleep / Charging）
│   │   └── ui/
│   │       ├── ui_manager.c          # LVGL 页面栈与手势路由
│   │       ├── watchfaces/           # 表盘页面
│   │       └── screens/              # 菜单、通知、设置、运动页
│   │
│   ├── service/                      # 【服务层】平台无关的业务逻辑与接口契约
│   │   ├── include/                  # 对外暴露的纯 C 头文件（跨层依赖唯一入口）
│   │   │   ├── zbus_chans.h          # 全局 Zbus 通道与事件结构体定义
│   │   │   ├── power_svc.h
│   │   │   ├── health_svc.h
│   │   │   └── app_loader_svc.h
│   │   ├── power_svc.c               # 电量滤波、低电策略、亮息屏定时
│   │   ├── health_svc.c              # 运动/健康数据汇总与持久化
│   │   ├── ble_svc.c                 # BLE GATT / ANCS / Gadgetbridge 通信协议
│   │   ├── storage_svc.c             # Settings (NVS) 与 LittleFS 挂载管理
│   │   └── app_loader_svc.c          # 动态 App 加载与沙箱生命周期管理
│   │
│   └── impl/                         # 【实现层】平台强相关钩子、第三方算法与仿真桩
│       ├── esp32/
│       │   └── power_impl.c          # ESP32 睡眠唤醒源 / PSRAM 专属钩子
│       ├── stm32/
│       │   └── power_impl.c          # STM32 Stop2 唤醒源 / DMA2D 专属钩子
│       ├── sim/
│       │   └── power_impl.c          # native_sim 假传感器/假电量注入
│       └── algo/                     # 计步、抬腕亮屏、心率等算法封装
│
├── assets/                           # 裁剪中文字库、表盘素材（打包进 LittleFS）
└── doc/                              # 架构文档、环境搭建教程、硬件引脚与分区说明
```

---

## 二、 分层职责与依赖边界

为了保证同一套核心代码可以无缝运行在 **ESP32-S3**、**STM32** 和 **PC 仿真（`native_sim`）** 上，必须严格遵守 **单向依赖原则**：`app` $\rightarrow$ `service` $\rightarrow$ `impl` / Zephyr 原生 API。

| 层级 | 目录位置 | 核心职责（只负责什么） | 严格禁止（不能做什么） |
| :--- | :--- | :--- | :--- |
| **应用层 (App)** | `src/app/` | 1. 整机状态流转（SMF 状态机：亮屏/AOD/休眠/充电）。<br>2. LVGL 页面渲染、表盘展示、手势与页面路由。<br>3. 订阅 Zbus 事件并刷新 UI；将用户交互转为 Zbus 事件发出。 | 严禁直接包含任何硬件驱动头文件（如 I2C/SPI/GPIO）；严禁在 UI 回调中执行阻塞操作（如 Flash 读写、I2C 通信）。 |
| **服务层 (Service)** | `src/service/` | 1. 平台无关的业务逻辑（电量策略、运动统计、BLE 协议、存储管理、动态 App 调度）。<br>2. 定义跨模块通信契约（`service/include/zbus_chans.h`）。<br>3. 直接调用 Zephyr 原生子系统 API（`sensor_*`、`display_*`、`bt_*`、`fs_*`）。 | 严禁出现芯片专属寄存器操作或大段 `#ifdef CONFIG_SOC_...`；严禁反向依赖 `src/app/` 层的 UI 头文件。 |
| **实现层 (Impl)** | `src/impl/` | 1. 封装 Zephyr 尚未完全统一的芯片级差异钩子（如 ESP32 与 STM32 的深度睡眠唤醒源配置）。<br>2. 封装第三方闭源/开源算法库（`impl/algo/`）。<br>3. 为 `native_sim` 提供仿真数据注入桩（`impl/sim/`）。 | **拒绝二次封装 HAL**：不要在这里写 `my_i2c_read()` 或 `my_gpio_set()` 这种胶水层，通用外设必须走 Zephyr 原生驱动框架。 |
| **驱动与板级层** | `drivers/`<br>`boards/` | 1. 为 Zephyr 主线未包含的器件编写标准 Out-of-tree 驱动。<br>2. 通过 DeviceTree（`.dts` / `.overlay`）描述引脚、总线、内存与 Flash 分区。 | 驱动层严禁耦合 ChronoZ 的上层业务逻辑（如直接在按键驱动里写息屏逻辑）。 |

---

## 三、 代码风格与工程规范

### 1. 基础格式（对齐 Zephyr / Linux Kernel 风格）
*   **缩进与行宽**：使用 **Tab 缩进**（显示宽度 8），单行最大长度 **100 字符**。
*   **大括号风格**：函数定义的左大括号 `{` 另起一行；控制语句（`if`、`for`、`while`、`switch`）的左大括号 `{` 与语句同行。
*   **自动化检查**：根目录维护 `.clang-format`，提交代码前统一格式化。

### 2. 命名与日志规范
*   **命名规则**：变量、函数、结构体名统一使用 `snake_case`；宏定义与枚举常量统一使用 `UPPER_SNAKE_CASE`。
*   **项目前缀**：ChronoZ 自定义的全局函数、类型、枚举与 Zbus 通道统一添加 **`cz_` / `CZ_`** 前缀（例如 `cz_power_get_soc()`、`CZ_EVT_BTN_PRESS`、`cz_power_chan`），防止与 Zephyr 内核或 LVGL 符号冲突。
*   **日志输出**：禁止使用 `printf` 或裸 `printk`。每个 `.c` 文件头部必须注册独立日志模块，便于按模块动态调整日志级别：
    ```c
    #include <zephyr/logging/log.h>
    LOG_MODULE_REGISTER(cz_power, LOG_LEVEL_INF);
    ```

### 3. 跨平台与解耦规范
*   **设备获取方式**：一律通过 DeviceTree 别名获取外设句柄（如 `DEVICE_DT_GET(DT_ALIAS(imu0))`），禁止在业务代码中硬编码引脚号或 I2C 地址。
*   **消灭 `#ifdef` 嵌套**：平台差异通过 `CMakeLists.txt` 条件编译不同文件实现，而非在 `.c` 文件内写满条件编译宏：
    ```cmake
    target_sources_ifdef(CONFIG_SOC_SERIES_ESP32S3 app PRIVATE src/impl/esp32/power_impl.c)
    target_sources_ifdef(CONFIG_SOC_FAMILY_STM32   app PRIVATE src/impl/stm32/power_impl.c)
    target_sources_ifdef(CONFIG_BOARD_NATIVE_SIM   app PRIVATE src/impl/sim/power_impl.c)
    ```

### 4. 内存与实时性底线
*   **业务层零动态分配**：`app/` 与 `service/` 严禁在运行时调用 `malloc`/`free`，统一使用静态内存、固定大小数组或 Zephyr `k_mem_slab`。
*   **大内存与沙箱隔离**：LVGL 帧缓冲与动态 App 运行时统一分配在 ESP32-S3 的 **8MB PSRAM** 中；动态 App 退出时整体回收其沙箱内存池，杜绝内存泄漏。
*   **事件驱动通信**：跨线程/跨模块解耦统一使用 **Zbus**；耗时操作（Flash 写入、BLE 传输）放入独立工作队列（`k_work_q`）执行，保证 UI 线程流畅不卡顿。

---

## 四、 16MB Flash 分区与动态 App 规划

针对 **ESP32-S3R8（16MB NOR Flash + 8MB Octal PSRAM）**，分区设计需满足 **ESP32-S3 MMU 64KB（`0x10000`）页对齐** 约束，并配合 MCUboot 的 `CONFIG_BOOT_SWAP_USING_MOVE=y` 模式（省去 `scratch` 分区）。

### 1. 16MB Flash 分区表

| 起始地址 | 分区大小 | 分区节点名 | 标签 (`label`) | 用途说明 |
| :--- | :--- | :--- | :--- | :--- |
| `0x000000` | `64 KB` (`0x010000`) | `boot_partition` | `mcuboot` | **MCUboot 引导程序**（ESP32-S3 固定从 `0x0` 启动） |
| `0x010000` | `3 MB` (`0x300000`) | `slot0_partition` | `image-0` | **主固件区**：Zephyr 内核 + LVGL + BLE/Wi-Fi + 动态加载运行时 |
| `0x310000` | `3 MB` (`0x300000`) | `slot1_partition` | `image-1` | **OTA 升级区**：与 `slot0` 严格等大，存放下载的新固件 |
| `0x610000` | `256 KB` (`0x040000`) | `storage_partition` | `storage` | **Settings (NVS)**：蓝牙配对密钥、闹钟、亮度、传感器校准参数 |
| `0x650000` | `256 KB` (`0x040000`) | `coredump_partition` | `coredump` | **死机现场转储**：HardFault / 栈溢出时保存现场用于离线复盘 |
| `0x690000` | `9.44 MB` (`0x970000`) | `lfs_partition` | `littlefs` | **LittleFS 文件系统**：动态 App 包、表盘素材、裁剪中文字库 |

### 2. 动态 App 存储与运行策略

为了兼顾 **ESP32-S3（Xtensa）** 与 **STM32（ARM）** 的跨架构兼容以及系统稳定性，动态 App 采用 **文件系统存储 + 字节码/脚本沙箱（推荐 WAMR WebAssembly 或 Lua）** 方案：

*   **存储目录约定**（全部作为普通文件存放在 LittleFS 中，不单独划分 Flash 分区）：
    ```text
    /lfs/
    ├── apps/
    │   └── stopwatch/
    │       ├── manifest.json    # App 元信息（名称、版本、权限、图标路径）
    │       ├── icon.bin         # LVGL 图标资源
    │       └── app.wasm         # 跨平台可执行字节码（或 .lua）
    ├── watchfaces/              # 动态表盘资源包
    └── fonts/                   # 裁剪后的中文字库（.bin）
    ```
*   **加载与隔离机制**：
    1. 手机端通过 BLE 将 App 文件包传输至 `/lfs/apps/` 完成安装，删除目录即完成卸载。
    2. 启动 App 时，`app_loader_svc` 从 LittleFS 读取字节码至 **8MB PSRAM** 分配的独立沙箱堆中执行。
    3. 底座仅向沙箱暴露受控的 Host API（如 `cz_ui_*`、`cz_zbus_pub`、`cz_sensor_get_*`），App 异常仅触发沙箱卸载，不会导致手表整机重启。