# 02｜创建自定义开发板 `esp32s3_onyx`（HWMv2）

本文记录在 Zephyr 4.5.0（HWMv2）下，为 **Waveshare ESP32-S3-Touch-AMOLED-1.8**（16MB Flash + 8MB Octal PSRAM）构建自定义开发板 `esp32s3_onyx` 的核心流程，以及实际踩过的几个关键坑与解决逻辑。

> 相关目录与文件：
> - [board.yml](file:///home/lb/workspace/projects/ChronoZ/boards/chronoz/esp32s3_onyx/board.yml)
> - [board.cmake](file:///home/lb/workspace/projects/ChronoZ/boards/chronoz/esp32s3_onyx/board.cmake)
> - [Kconfig.esp32s3_onyx](file:///home/lb/workspace/projects/ChronoZ/boards/chronoz/esp32s3_onyx/Kconfig.esp32s3_onyx)
> - [esp32s3_onyx_esp32s3_procpu.dts](file:///home/lb/workspace/projects/ChronoZ/boards/chronoz/esp32s3_onyx/esp32s3_onyx_esp32s3_procpu.dts)
> - [esp32s3_onyx_esp32s3_procpu_defconfig](file:///home/lb/workspace/projects/ChronoZ/boards/chronoz/esp32s3_onyx/esp32s3_onyx_esp32s3_procpu_defconfig)
> - [esp32s3_systimer.c](file:///home/lb/workspace/projects/ChronoZ/drivers/timer/esp32s3_systimer.c)

---

## 1. HWMv2 板卡目录与命名约定

Zephyr 3.7+ 使用 **Hardware Model v2（HWMv2）**，板卡目录必须按 `boards/<vendor>/<board_name>/` 组织，并在根目录 `CMakeLists.txt` 的 `find_package(Zephyr ...)` **之前**挂载 `BOARD_ROOT`：

```cmake
list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
```

ESP32-S3 在 Zephyr 中属于多核 AMP SoC（`procpu` / `appcpu`），因此板级文件名必须带上 `<soc>_<cpucluster>` 后缀：

| 文件 | 作用 |
| :--- | :--- |
| `board.yml` | 声明 `name: esp32s3_onyx`、`vendor: chronoz` 与 `socs: [esp32s3]` |
| `Kconfig.esp32s3_onyx` | 选中 `SOC_ESP32S3` 及对应核符号 `SOC_ESP32S3_PROCPU` |
| `Kconfig.defconfig` | 板级覆盖默认值（如 LVGL VDB 32B 对齐、内存池放入 `.ext_ram.bss`） |
| `esp32s3_onyx_esp32s3_procpu.dts` | 主核设备树（Flash/PSRAM/I2C/SPI/GPIO/chosen） |
| `esp32s3_onyx-pinctrl.dtsi` | 引脚复用表 |
| `esp32s3_onyx_esp32s3_procpu_defconfig` | 主核默认 Kconfig（串口、GPIO、PSRAM、系统时钟） |
| `board.cmake` | 绑定 `esp32`（esptool）与 `openocd` runner |

构建目标为：`esp32s3_onyx/esp32s3/procpu`。

---

## 2. 16MB Flash + 8MB Octal PSRAM 配置与踩坑

### 2.1 设备树头文件与分区表匹配

Zephyr 4.5.0 中 ESP32-S3 的通用 SoC 描述是 `<espressif/esp32s3/esp32s3.dtsi>`（**不是** `esp32s3_r8.dtsi`）。搭配 16MB Flash 时，必须同时匹配分区表与 `&flash0` 容量：

```dts
#include <espressif/esp32s3/esp32s3.dtsi>
#include <espressif/partitions_0x0_amp_16M.dtsi>

&flash0 {
	reg = <0x0 DT_SIZE_M(16)>;
};

&psram0 {
	size = <DT_SIZE_M(8)>;
};
```

> **关键点**：PSRAM 容量不是在 `defconfig` 手填，而是由 `&psram0 { size = <DT_SIZE_M(8)>; };` 在编译期推导为 `CONFIG_ESP_SPIRAM_SIZE=8388608`。

### 2.2 Kconfig 符号名坑：`CONFIG_SPIRAM_MODE_OCT`

在 Zephyr 4.5.0 的 `soc/espressif/common/Kconfig.spiram` 中，8 线 Octal PSRAM 的符号名是 **`CONFIG_SPIRAM_MODE_OCT=y`**（没有 `ESP_` 前缀）。在 `esp32s3_onyx_esp32s3_procpu_defconfig` 中开启：

```kconfig
CONFIG_ESP_SPIRAM=y
CONFIG_SPIRAM_MODE_OCT=y
```

并在应用层 `prj.conf` 中提频至 80 MHz：

```kconfig
CONFIG_SPIRAM_SPEED_80M=y
```

---

## 3. `west flash` 报错 `--esp-idf-bootloader` 的处理

### 3.1 问题现象

执行 `west flash` 时报错：

```text
FATAL ERROR: runner esp32 received unknown arguments: ['--esp-idf-bootloader']
```

### 3.2 根因与做法

Zephyr 4.5.0 已将 ESP32 默认启动模式切换为 **ESP Simple Boot**（无需编译独立的 MCUboot / esp-idf bootloader 二进制），而旧版自定义 `board.cmake` 如果照搬旧参数会传递 `--esp-idf-path` 之外不兼容的 runner 参数，或与 Simple Boot 冲突。

直接复用 Zephyr 上游公共板卡脚本即可：

```cmake
include(${ZEPHYR_BASE}/boards/common/esp32.board.cmake)
include(${ZEPHYR_BASE}/boards/common/openocd.board.cmake)
```

---

## 4. 板载外设硬件拓扑与设备树映射

Waveshare 1.8" AMOLED 核心外设都挂在 `I2C0`（`SDA=GPIO15`, `SCL=GPIO14`, `400 kHz`）和 `SPI2/SPI3` 上，特别是**屏幕供电、屏幕复位、触摸复位、SD 卡片选**全部经过 `TCA9554` 扩展 IO：

| 外设 | 总线 / 地址 | 关键引脚 / 扩展脚 | 设备树节点 |
| :--- | :--- | :--- | :--- |
| **TCA9554** (IO 扩展) | `I2C0 @ 0x20` | `EXIO0`=LCD RST, `EXIO1`=LCD PWR, `EXIO2`=Touch RST, `EXIO7`=SD CS | `tca9554: tca9554@20` |
| **AXP2101** (PMIC) | `I2C0 @ 0x34` | `DCDC1=3.3V` (boot-on)，内置充电器与电量计 | `axp2101: axp2101@34` |
| **FT3168** (电容触摸) | `I2C0 @ 0x38` | `INT=GPIO21` (低有效), `RST=EXIO2`（复用 `focaltech,ft5336`） | `ft3168: ft5336@38` |
| **PCF85063A** (RTC) | `I2C0 @ 0x51` | 系统时间掉电保持 | `pcf85063a: pcf85063a@51` |
| **SH8601** (368×448) | `SPI2` (QSPI 80MHz) | `CS=GPIO12`, `SCLK=GPIO11`, `D0..D3=GPIO4..7`, `TE=GPIO13` | `sh8601_display: sh8601@0` |
| **KEY0 / BOOT** | `GPIO0` | 内部上拉，低电平有效 | `key0: button_0` |
| **USB Serial/JTAG** | 片上 USB | 控制台与 Shell（`zephyr,console` / `zephyr,shell-uart`） | `&usb_serial` |

> 注意：`FT3168` 上游暂无独立兼容字符串，直接复用寄存器兼容的 `"focaltech,ft5336"` 即可工作；后续在应用层通过 2-pass 9 点仿射校准矩阵解决坐标映射差异。

---

## 5. 动态调频与 OS 时钟避坑：`XTENSA_TIMER` -> `16MHz SYSTIMER`

在引入 `240 MHz <-> 80 MHz` CPU 动态调频（DVFS）后，遇到一个极其隐蔽的内核级 Bug：

### 5.1 问题现象

CPU 刚降频到 80 MHz 再触摸升频回 240 MHz 时，系统日志时间戳出现倒退跳变（如 `[00:00:20.847]` 跳回 `[00:00:09.009]`），随后 `lvgl_workqueue` 阻塞，串口刷屏：

```text
<wrn> lvgl: Could not put input data into queue
```

### 5.2 根因

Zephyr 默认使用 `CONFIG_XTENSA_TIMER=y`（基于 CPU 内部 `CCOUNT` 寄存器）。
1. `CCOUNT` 随 CPU 主频实时变化；
2. Espressif 时钟驱动 `esp32_cpu_clock_configure()` 切频时会调用 `esp_cpu_set_cycle_count()` 重算 `CCOUNT`，导致 Zephyr `system_timer_generic.h` 维护的 tick 基线彻底错乱，超时计算与调度队列全部失真。

### 5.3 解决方案：固定 16 MHz 硬件 `SYSTIMER`（及单核 Stall 陷阱）

自实现 `drivers/timer/esp32s3_systimer.c`，挂载 `SYSTIMER` Unit 1 + Alarm 0（由外部 40 MHz XTAL 固定 2.5 分频为 **16 MHz**，完全不受 CPU 调频影响）：

1. 在 `esp32s3_onyx_esp32s3_procpu_defconfig` 切换时钟源：
   ```kconfig
   CONFIG_XTENSA_TIMER=n
   CONFIG_ESP32S3_FIXED_SYSTIMER=y
   CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC=16000000
   ```
2. **关键硬件陷阱（ESP32-S3 单核模式 Stall 默认锁死）**：
   在初次启动时系统曾卡死在第一次 `k_msleep()`，实测读取 `SYSTIMER` Unit 1 在 500 µs 内计数增量为 `dc=0`，`conf=0xf7000000`。
   原因是 **ESP32-S3 复位后 `timer_unit1_core1_stall_en`（bit 25）硬件默认为 `1`**。单核（`procpu`）运行时 Core 1（`appcpu`）处于 halted 状态，会把 Unit 1 永久锁停！
   必须在启用计数器前显式清除 Core 0 / Core 1 的 stall 允许位：
   ```c
   systimer_hal_counter_can_stall_by_cpu(&s_systimer_hal,
   				      SYSTIMER_COUNTER_OS_TICK, 0, false);
   systimer_hal_counter_can_stall_by_cpu(&s_systimer_hal,
   				      SYSTIMER_COUNTER_OS_TICK, 1, false);
   systimer_hal_enable_counter(&s_systimer_hal, SYSTIMER_COUNTER_OS_TICK);
   ```

配合 `prj.conf` 开启 `CONFIG_CPU_LOAD=y` 后，OS 时间轴在 `240 <-> 80 MHz` 切换下保持严格单调，LVGL `PERF_MONITOR` 也能正确统计真实 CPU 负载。
