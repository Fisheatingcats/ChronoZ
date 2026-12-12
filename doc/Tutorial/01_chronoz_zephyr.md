# ChronoZ：基于 Zephyr RTOS 创建首个独立工程与自定义开发板教程

本教程记录如何在已有的 Zephyr 环境（WSL2 / Ubuntu 24.04 + Zephyr 4.5.0）下，以**独立应用（Freestanding Application）**模式从零创建 `ChronoZ` 工程，先用 `native_sim` 在 PC 上验证工程骨架，再基于 HWMv2 规范为 **Waveshare ESP32-S3-Touch-AMOLED-1.8（8MB Octal PSRAM + 16MB Flash）** 添加自定义开发板 `esp32s3_onyx`。

> 适用版本：Zephyr 4.5.0、west 1.5.0、Zephyr SDK 1.0.1。
> 本教程对应工程最初的两个提交（骨架 + 板卡）。仓库当前已经在此基础上扩展了外设与显示驱动，差异见[第 7 节](#7-当前工程状态)。

---

## 1. 前置条件

开始前请确认已完成以下基础环境准备：

*   已安装 WSL2（Ubuntu 24.04）。
*   Zephyr 工作区位于 `~/workspace/toolchain/zephyr`，目录结构如下：
    *   `zephyrproject/`：Zephyr 源码与模块（west 工作区）
    *   `zephyr-sdk-1.0.1/`：Zephyr SDK 工具链
    *   `venv-zephyr/`：Python 虚拟环境（内置 `west`）
    *   `env.sh`：一键激活脚本
*   已拉取 Espressif 闭源二进制库（ESP32 系列编译必需）：
    ```bash
    cd ~/workspace/toolchain/zephyr/zephyrproject
    west blobs fetch hal_espressif
    ```

后续所有命令都假设已经激活环境：

```bash
source ~/workspace/toolchain/zephyr/env.sh
```

该脚本会导出 `ZEPHYR_BASE`、`ZEPHYR_SDK_INSTALL_DIR`，激活 `venv-zephyr`，并把 SDK 的主机工具加入 `PATH`。

---

## 2. 初始化工程目录骨架

采用 **`app` / `service` / `impl`** 三层架构组织代码，兼顾 ESP32、STM32 与 PC 仿真的跨平台扩展。

```bash
mkdir -p ~/workspace/projects/ChronoZ
cd ~/workspace/projects/ChronoZ
git init

# 创建分层目录
mkdir -p boards dts/bindings drivers \
  src/app/smf src/app/ui \
  src/service/include \
  src/impl/esp32 src/impl/stm32 src/impl/sim \
  assets

# 忽略构建产物
echo "build/" > .gitignore
```

当前仓库的 `.gitignore` 还额外忽略了 `.vscode/`。

---

## 3. 创建最小可运行工程

先用 3 个核心文件打通构建链路。

### 3.1 `CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.20.0)

# 注册当前工程为自定义开发板根目录（必须在 find_package 之前）
list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(ChronoZ)

target_include_directories(app PRIVATE src/service/include)
target_sources(app PRIVATE src/main.c)
```

`BOARD_ROOT` 让构建系统能在 `boards/` 下找到第 5 节添加的自定义板卡。

### 3.2 `prj.conf`

开启基础日志、Zbus 消息总线、SMF 状态机框架，并预留 16 KB 堆：

```kconfig
CONFIG_LOG=y
CONFIG_ZBUS=y
CONFIG_SMF=y

CONFIG_HEAP_MEM_POOL_SIZE=16384
```

### 3.3 `src/main.c`

```c
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(chronoz_main, LOG_LEVEL_INF);

int main(void)
{
    LOG_INF("ChronoZ Booting...");
    while (1) {
        k_sleep(K_SECONDS(1));
    }
    return 0;
}
```

---

## 4. PC 仿真编译与运行（`native_sim`）

无需连接硬件，先在本地验证工程骨架是否能正常编译与启动。

1. **激活环境**：
   ```bash
   source ~/workspace/toolchain/zephyr/env.sh
   ```

2. **编译并运行**：
   ```bash
   west build -p always -b native_sim
   ./build/zephyr/zephyr.exe
   ```

3. **预期输出**（按 `Ctrl + C` 退出）：
   ```text
   *** Booting Zephyr OS build v4.5.0 ***
   [00:00:00.000,000] <inf> chronoz_main: ChronoZ Booting...
   ```

此时可以提交首个基线版本：

```bash
git add .
git commit -m "chore: init ChronoZ freestanding skeleton"
```

> 注意：这一步只适用于骨架阶段。仓库当前代码引用了板级设备节点（如 `DT_NODELABEL(tca9554)`，在 `native_sim` 的设备树中不存在），`src/sh8601_qspi.c` 还需要 ESP-IDF 的 HAL 头文件，因此现有代码无法直接用 `native_sim` 编译（见[第 7 节](#7-当前工程状态)）。

---

## 5. 添加自定义开发板（`esp32s3_onyx`）

Zephyr 3.7+ 采用 **Hardware Model v2（HWMv2）** 规范，自定义开发板目录路径固定为 `boards/<vendor>/<board_name>/`。

### 5.1 创建板级目录

```bash
mkdir -p boards/chronoz/esp32s3_onyx
```

### 5.2 创建 5 个核心板级文件

> 下面的代码块是创建板卡时的内容。仓库中的当前版本在此基础上增加了中文注释；`dts` 还扩展了 I2C / SPI / I2S 等外设节点，并新增了 `esp32s3_onyx-pinctrl.dtsi`，详见[第 7 节](#7-当前工程状态)。

#### 1. `boards/chronoz/esp32s3_onyx/board.yml`

声明板卡名称、厂商与 SoC：

```yaml
board:
  name: esp32s3_onyx
  full_name: ChronoZ ESP32-S3 Onyx (Waveshare 1.8 AMOLED)
  vendor: chronoz
  socs:
    - name: esp32s3
```

板卡名必须与目录名一致。SoC 的 `procpu` / `appcpu` 两个 cpucluster 定义在上游 `soc/espressif/soc.yml` 中，这里不需要重复声明。

#### 2. `boards/chronoz/esp32s3_onyx/Kconfig.esp32s3_onyx`

```kconfig
config BOARD_ESP32S3_ONYX
	select SOC_ESP32S3
	select SOC_ESP32S3_PROCPU if BOARD_ESP32S3_ONYX_ESP32S3_PROCPU
	select SOC_ESP32S3_APPCPU if BOARD_ESP32S3_ONYX_ESP32S3_APPCPU
```

文件名必须是 `Kconfig.<board_name>`。`BOARD_ESP32S3_ONYX` 以及带构建目标的 `BOARD_ESP32S3_ONYX_ESP32S3_PROCPU` / `..._APPCPU` 由构建系统根据 `-b` 参数自动生成（见上游 `boards/Kconfig.v2`），这里只需补充它们要 `select` 的 SoC 符号。

#### 3. `boards/chronoz/esp32s3_onyx/board.cmake`

```cmake
include(${ZEPHYR_BASE}/boards/common/esp32.board.cmake)
include(${ZEPHYR_BASE}/boards/common/openocd.board.cmake)
```

`esp32.board.cmake` 把 `west flash` 的默认烧录器设为 `esp32`（esptool）、`west debug` 的默认调试器设为 `openocd`，并自动带上 `--esp-idf-path` 等参数，不需要再写额外的 `board_runner_args`。

#### 4. `boards/chronoz/esp32s3_onyx/esp32s3_onyx_esp32s3_procpu.dts`

文件名格式为 `<board>_<soc>_<cpucluster>.dts`，对应构建目标 `esp32s3_onyx/esp32s3/procpu`。配置 16MB Flash、8MB PSRAM 与原生 USB 串口日志输出：

```dts
/dts-v1/;

#include <espressif/esp32s3/esp32s3.dtsi>
#include <espressif/partitions_0x0_amp_16M.dtsi>

/ {
	model = "ChronoZ ESP32-S3 Onyx (Waveshare 1.8 AMOLED)";
	compatible = "chronoz,esp32s3-onyx";

	aliases {
		uart-0 = &usb_serial;
		watchdog0 = &wdt0;
	};

	chosen {
		zephyr,sram = &sram1;
		zephyr,console = &usb_serial;
		zephyr,shell-uart = &usb_serial;
		zephyr,flash = &flash0;
		zephyr,code-partition = &slot0_partition;
	};
};

&usb_serial {
	status = "okay";
};

&flash0 {
	reg = <0x0 DT_SIZE_M(16)>;
};

&psram0 {
	size = <DT_SIZE_M(8)>;
};

&wdt0 {
	status = "okay";
};
```

要点：

*   Zephyr 4.5.0 中 ESP32-S3 的 SoC 设备树是 `espressif/esp32s3/esp32s3.dtsi`，**没有** `esp32s3_r8.dtsi`；PSRAM 容量通过 `psram0 { size = ...; }` 描述。
*   `partitions_0x0_amp_16M.dtsi` 是 16MB Flash 的分区表，镜像偏移为 `0x0`；`amp`（asymmetric multi-processing）表示额外预留了从核（appcpu）的镜像槽位。应用镜像位于 `slot0_partition`（`image-0`，偏移 `0x20000`）。
*   `usb_serial` 是 ESP32-S3 的原生 USB Serial/JTAG，不需要外挂 USB-UART 芯片。
*   看门狗 `wdt0` 在 SoC 设备树中默认为 `disabled`，创建时通过上面的 `&wdt0` 节点启用；别名 `watchdog0` 指向它。当前版本已移除这段启用（见[第 7 节](#7-当前工程状态)）。

#### 5. `boards/chronoz/esp32s3_onyx/esp32s3_onyx_esp32s3_procpu_defconfig`

文件名格式为 `<board>_<soc>_<cpucluster>_defconfig`。开启串口控制台、GPIO 与 8MB Octal PSRAM 支持：

```kconfig
CONFIG_CONSOLE=y
CONFIG_UART_CONSOLE=y
CONFIG_SERIAL=y
CONFIG_GPIO=y

# 开启 ESP32-S3 8MB Octal PSRAM 支持
CONFIG_ESP_SPIRAM=y
CONFIG_SPIRAM_MODE_OCT=y
```

要点：

*   Zephyr 4.5.0 中的符号名是 `CONFIG_SPIRAM_MODE_OCT`，**不是** `CONFIG_ESP_SPIRAM_MODE_OCT`。
*   PSRAM 容量不在这里配置，而是由 `dts` 中 `psram0` 的 `size` 推导为 `CONFIG_ESP_SPIRAM_SIZE`。
*   应用级配置写在工程根目录的 `prj.conf`，不要放进板级 defconfig。

---

## 6. 编译与烧录真机固件

### 6.1 验证板卡识别并编译

```bash
# 确认 west 能扫描到自定义板卡
west boards --board-root . -n esp32s3_onyx

# 列出该板卡全部可用的构建目标
west boards --board-root . -n esp32s3_onyx -a
```

预期输出：

```text
esp32s3_onyx
```

```text
esp32s3_onyx/esp32s3/procpu
esp32s3_onyx/esp32s3/appcpu
```

`appcpu` 目标目前还没有对应的 `_appcpu.dts` 与 `_appcpu_defconfig`，只能识别、不能构建。

编译 ESP32-S3 主核固件：

```bash
west build -p always -b esp32s3_onyx/esp32s3/procpu
```

编译成功后的主要产物：

| 文件 | 说明 |
| --- | --- |
| `build/zephyr/zephyr.bin` | 可烧录的镜像 |
| `build/zephyr/zephyr.elf` | 带符号的 ELF，调试与 `west espressif monitor` 地址解析用 |
| `build/zephyr/zephyr.dts` | 展开后的最终设备树 |
| `build/zephyr/.config` | 合并板级 defconfig 与 `prj.conf` 后的最终配置 |
| `build/zephyr/zephyr.stat` | ELF 段与内存布局信息 |

可以这样确认 PSRAM 配置已生效：

```bash
grep SPIRAM build/zephyr/.config
```

应包含 `CONFIG_ESP_SPIRAM=y`、`CONFIG_SPIRAM_MODE_OCT=y`、`CONFIG_ESP_SPIRAM_SIZE=8388608`（8MB）。PSRAM 堆大小 `CONFIG_ESP_SPIRAM_HEAP_SIZE` 默认是 1MB，需要更多时在 `prj.conf` 中调整。

### 6.2 WSL2 串口透传与烧录

1. **在 Windows PowerShell 中将开发板透传至 WSL2**（首次需管理员权限执行 `bind`）：
   ```powershell
   usbipd list
   usbipd bind --busid <BUSID>
   usbipd attach --wsl --busid <BUSID>
   ```
   透传后设备在 WSL2 中通常表现为 `/dev/ttyACM0`（原生 USB Serial/JTAG）。

2. **在 WSL2 终端中烧录并查看日志**：
   ```bash
   west flash
   west espressif monitor
   ```
   *   `west flash` 默认使用 `esp32` 烧录器（esptool）；也可以用 `west flash --runner openocd`。
   *   `west espressif monitor` 会自动探测串口；探测过程会复位候选设备，如果板子正在运行、希望不受影响，可加 `--no-soc-match`，或用 `-p /dev/ttyACM0` 直接指定串口。
   *   串口输出 `*** Booting Zephyr OS build v4.5.0 ***` 及 `ChronoZ Booting...` 即表示自定义开发板已成功跑通。按 `Ctrl + ]` 退出串口监控。

---

## 7. 当前工程状态

仓库当前的内容比本教程多出以下部分，后续教程会分别展开：

*   **板级 `dts` 扩展**：在最小配置之上增加了
    *   `i2c0`（400 kHz）：TCA9554 IO 扩展器、AXP2101 PMIC、FT3168 触摸（复用 `focaltech,ft5336` 绑定）、PCF85063A 实时时钟
    *   `spi3` + MicroSD 卡槽、`i2s0`（ES8311 音频）、`dma`
    *   KEY0 / BOOT 按键（`gpio-keys`），以及 `zephyr,user` 下的 LCD、音频功放等引脚
    *   同时移除了创建时的 `&wdt0 { status = "okay"; };`，看门狗回到 SoC 默认的 `disabled`
*   **新增 `boards/chronoz/esp32s3_onyx/esp32s3_onyx-pinctrl.dtsi`**：I2C0 / SPI2 / SPI3 / I2S0 的引脚复用状态。其中 `spim2_default` 目前没有被任何节点引用——SPI2 由 `src/sh8601_qspi.c` 直接配置引脚。
*   **`prj.conf` 扩展**：按上面的外设开启了 I2C、GPIO 扩展器、MFD / 稳压器、RTC、输入、SPI、SDHC、I2S、DMA 等驱动，并设置了初始化优先级。
*   **新增 `src/sh8601_qspi.c` / `src/sh8601_qspi.h`**：直接使用 ESP-IDF 的 SPI HAL，以 1-1-4 QSPI 模式驱动 SH8601 AMOLED（368×448），并已加入 `CMakeLists.txt` 的编译列表。
*   由于 `src/main.c` 现在依赖 ESP32-S3 的 HAL 与板级设备节点，第 4 节的 `native_sim` 步骤不再适用于当前代码；要恢复 PC 仿真，需要为 `src/impl/sim` 提供独立的实现。
