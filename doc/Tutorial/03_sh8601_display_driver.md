# 03｜SH8601 QSPI 屏幕驱动与零耦合架构设计

本文记录从“屏幕点不亮”到实现 **80 MHz QSPI + GDMA 双缓冲乒乓搬运** 的完整驱动演进过程，核心聚焦硬件上电复位时序、`工厂模式 + 桥接模式` 零耦合驱动设计，以及 PSRAM 显存与 SPI2 DMA 的协同优化。

> 相关文件：
> - 设备树绑定：[chipone,sh8601.yaml](file:///home/lb/workspace/projects/ChronoZ/dts/bindings/display/chipone,sh8601.yaml)（或 `dts/bindings/display/` 下对应绑定）
> - 协议抽象层：[sh8601.c](file:///home/lb/workspace/projects/ChronoZ/drivers/display/sh8601.c)
> - 总线桥接接口：[sh8601_bus.h](file:///home/lb/workspace/projects/ChronoZ/drivers/display/sh8601_bus.h)
> - ESP32 QSPI 桥接实现：[sh8601_bus_esp32_qspi.c](file:///home/lb/workspace/projects/ChronoZ/drivers/display/sh8601_bus_esp32_qspi.c)

---

## 1. 屏幕点不亮的三大硬件坑

最初直接套用 Zephyr 上游常规 SPI 显示流程时，日志显示发送成功但屏幕全黑。逐项排查后定位出 3 个硬件关键点：

### 1.1 供电与扩展 IO 复位链路

SH8601 在本板上的供电和复位不是直连 SoC GPIO，而是经过 `I2C0` 上的 `AXP2101` 与 `TCA9554`：
- **PWR_EN** 挂在 `tca9554 EXIO1`（高有效）；
- **HW RST** 挂在 `tca9554 EXIO0`（低有效）；
- 驱动初始化必须先打开 `backlight-gpios`（供电使能），再对 `reset-gpios` 执行完整的硬复位脉冲（拉低保持 ≥ 20 ms -> 拉高等待 ≥ 120 ms），否则屏幕内部逻辑处于未复位状态，任何 QSPI 指令都会被静默丢弃。

### 1.2 SH8601 QSPI 帧格式（1-1-4 与 1-4-4）

SH8601 的 QSPI 并不是标准 SPI，而是**半双工指令+地址+数据分线模式**，每帧包含 `8-bit Opcode` + `24-bit Address`（将 8-bit DCS 命令放在 `addr[15:8]`，即 `(uint64_t)cmd << 8`）：

| 传输类型 | Opcode | 线宽模式（CMD-ADDR-DATA） | 说明 |
| :--- | :--- | :--- | :--- |
| **写寄存器 / 命令参数** | `0x02` | `1 - 1 - 1` | 走 FIFO 轮询发送即可，参数极短 |
| **写像素数据（RAMWR `0x2C`）** | `0x32` | `1 - 1 - 4` | Opcode 和 24-bit 地址走 1 线，像素载荷走 4 线 QSPI |

- 上游 Zephyr `spi_write_dt()` 无法表达 `1-1-4` 混合线宽与 24-bit 移位地址帧，因此必须接入 ESP-IDF `spi_hal` / `spi_ll` 实现底层的 `SPI2` 传输。

### 1.3 CS 片选与硬件引脚映射

`esp_rom_gpio_connect_out_signal()` 将 `SCLK(GPIO11)` 与 `D0..D3(GPIO4..7)` 直接路由到 `SPI2_HOST` 信号矩阵，而 **`CS(GPIO12)` 由软件手动拉低/拉高**。这样做的好处是：当像素数据超过单次 DMA 上限时，可以在保持 `CS` 持续拉低的前提下分块续传（后续 chunk 设 `cmd_bits=0, addr_bits=0`），实现整帧零开销拼接。

---

## 2. 工厂模式 + 桥接模式：零耦合驱动分层

为了满足项目规范（方便后续移植到 STM32 OSPI 或通用 SPI），将驱动拆为严格解耦的两层：

```text
Zephyr Display API (sh8601.c)          <-- 抽象层：面板初始化序列、CASET/RASET 开窗、像素格式、TE 同步
        │  调用 struct sh8601_bus_ops*
        ▼  通过 sh8601_bus_factory_get() 获取实例
Bus Bridge Adapter (sh8601_bus_*.c)    <-- 桥接实现层：ESP32 QSPI HAL / 通用 SPI
```

1. **接口契约（`sh8601_bus.h`）**：
   只暴露 3 个原语：`init`、`tx_cmd`、`tx_pixels`，以及从设备树提取的统一描述符 `struct sh8601_bus_cfg`（作为 `sh8601_config` 的第一个成员，桥接层可直接强转读取）。
2. **工厂选择（`drivers/display/Kconfig`）**：
   通过 `choice SH8601_BUS_BACKEND` 在编译期选择 `CONFIG_SH8601_BUS_ESP32_QSPI` 或通用 SPI 后端，使 `sh8601.c` 完全不包含任何 ESP-IDF 头文件，实现业务/面板协议与芯片 HAL 的零耦合。

---

## 3. 80 MHz QSPI + GDMA 乒乓缓冲优化

### 3.1 为什么全屏刷新从 ~58 ms 降到 ~9.8 ms

早期刷屏耗时 `~58 ms` 的三大瓶颈：
1. **时钟与编译优化**：QSPI 仅 40 MHz + 默认 `-Og` 优化；提频至 `80 MHz`（`spi-max-frequency = <DT_FREQ_M(80)>;`）并开启 `CONFIG_SPEED_OPTIMIZATIONS=y`（`-O2`）。
2. **VDB 分块过多**：早期 VDB 放在内部 SRAM，受容量限制每次只能刷部分条带（7 chunks）；将 LVGL 双 VDB 放到 80 MHz Octal PSRAM（`CONFIG_LV_Z_VDB_SIZE=100`，`.ext_ram.bss`）后，一次 `flush` 即可覆盖全屏 `368 × 448 × 2 = 329,728 B`（1 chunk）。
3. **PSRAM -> GDMA 带宽瓶颈与乒乓 Bounce Buffer**：
   ESP32-S3 的 GDMA 从 Octal PSRAM 直接读像素突发传输时，总线竞争与缓存未命中容易触发 `outfifo_empty_err`，且传输变慢。

### 3.2 内部 SRAM 2 × 32 KB 乒乓搬运设计

在 [sh8601_bus_esp32_qspi.c](file:///home/lb/workspace/projects/ChronoZ/drivers/display/sh8601_bus_esp32_qspi.c) 中开辟两块 32 字节对齐的内部 SRAM 缓冲：

```c
/* 8 * 4092 B = 32736 B: 4-byte aligned, under SPI2 18-bit DMA cap & 16-desc limit */
#define SH8601_DMA_MAX_BYTES   32736U
static uint8_t __aligned(32) s_dma_bounce[2][SH8601_DMA_MAX_BYTES];
```

核心流水线逻辑（在 `qspi_tx_pixels_dma()` 中）：
1. 传输开始前，先将第 0 块（≤ 32736 B）从 PSRAM `memcpy` 到 `s_dma_bounce[0]`；
2. 配置 GDMA（`ESP_GDMA_TRIG_PERIPH_SPI2`，32B burst）启动第 0 块硬件异步传输，开启 `SPI_LL_INTR_TRANS_DONE` 中断；
3. **关键并行重叠（Overlap）**：在 `spi_hal_user_start()` 触发硬件 DMA 后、调用 `k_sem_take(&s_qspi.done_sem)` 等待中断**之前**，立即把下一块数据从 PSRAM `memcpy` 到另一块缓冲 `s_dma_bounce[buf_idx ^ 1U]`；
4. DMA 中断触发 `k_sem_give(&s_qspi.done_sem)`，立即切换 `buf_idx ^= 1U` 启动下一块 DMA，整帧结束才拉高 `CS`。

实测效果：
- 单帧 `329,728 B`（1 个 LVGL chunk）实际 QSPI 硬件传输耗时稳定在 **`9.7 ~ 10.2 ms`**（理论极限约 `329728 * 8 / (80MHz * 4) ≈ 8.24 ms`），且全程不阻塞 CPU（等待期间由信号量让出调度）。
