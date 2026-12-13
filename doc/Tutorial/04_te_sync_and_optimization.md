# 04｜TE 防撕裂原理、通用同步框架与显存调优

在 QSPI 传输时间压缩到 ~10 ms 后，如果只是“收到 TE 边沿就立刻开刷”，屏幕**依然会在底部或顶部出现撕裂**。本文分析这一现象的物理时序根因，并记录通用 TE 同步框架 `display_te_sync` 的核心算法与优化闭环。

> 相关文件：
> - 通用 TE 同步框架：[display_te_sync.h](file:///home/lb/workspace/projects/ChronoZ/drivers/display/display_te_sync.h)、[display_te_sync.c](file:///home/lb/workspace/projects/ChronoZ/drivers/display/display_te_sync.c)
> - 配置选项：[drivers/display/Kconfig](file:///home/lb/workspace/projects/ChronoZ/drivers/display/Kconfig)
> - SH8601 接入：[sh8601.c](file:///home/lb/workspace/projects/ChronoZ/drivers/display/sh8601.c)

---

## 1. 为什么“等 TE 立刻刷屏”还是会撕裂？

SH8601 的 TE（Tearing Effect）信号周期实测稳定在 **`16,667 µs`（60 Hz）**。
当面板内部 GRAM 的读取扫描线（Scanout）与主机写入（Write）发生追赶交叉时，就会在同一帧画面里上半部分显示旧帧、下半部分显示新帧，形成水平撕裂线。

常见两种失配情况：

1. **传输太慢（`T_tx > T_frame`）**：比如早期 58 ms 刷一帧，跨过 3~4 个 TE 周期，必然撕裂。
2. **传输太快但相位不对（`T_tx ≈ 10 ms < 16.67 ms`）**：
   - 收到 TE 上升沿时，面板刚进入新的一帧并开始从顶部向下扫描（假设 16.67 ms 扫完 448 行）；
   - 主机写速度是面板扫描速度的 **1.6 倍以上**（10 ms 写完整个屏幕）；
   - 如果主机在 TE 刚到达时就立刻从第 0 行开始写入，主机写入指针会在中途**追上并反超**面板扫描指针，导致交叉点以下变成新帧、以上仍是旧帧（或反之，取决于 TE 极性与 V-blank 窗口位置）。

因此，对于“总线写入快于面板扫描”的屏幕，正确策略不是立刻写，而是**等 TE 之后主动延迟一段精确时间再去“追赶扫描线”**，让主机刚好在面板扫描完目标区域之后写完、并在 V-blank 前收尾。

---

## 2. `display_te_sync` 通用同步框架设计

参考 SiFli SDK 的声明式驱动风格，将 TE 同步逻辑从 `sh8601.c` 中完全抽离，沉淀为面板无关的 `display_te_sync` 模块，任何 RAM-backed SPI/QSPI/MCU 屏幕驱动都可直接嵌入使用。

### 2.1 四种同步模式与极性配置

在 `struct display_te_sync_cfg` 中支持按屏幕声明参数：
- **边沿极性（`enum display_te_edge`）**：`DISPLAY_TE_EDGE_DT`（跟随设备树 flag）、`RISING`、`FALLING`。
- **同步策略（`enum display_te_sync_mode`）**：
  - `DISPLAY_TE_SYNC_AUTO`：根据实测 TE 周期与历史全屏传输耗时自动决策（默认）。
  - `DISPLAY_TE_SYNC_IMMEDIATE`：TE 边沿到达后立刻传输。
  - `DISPLAY_TE_SYNC_FIXED_DELAY`：固定延迟 `fixed_delay_us` 后传输。
  - `DISPLAY_TE_SYNC_DISABLED`：跳过等待，仅统计刷屏耗时。

### 2.2 自适应“追赶扫描线”算法（`DISPLAY_TE_SYNC_AUTO`）

框架通过 TE GPIO 中断记录精确的帧周期 `te_interval_us`（平滑滤波），并在每次传输结束时按传输字节占比反推并指数平滑更新**全屏传输耗时估计值 `est_full_tx_us`**。

在每次传输首块（`frame_active == false`）调用 `display_te_sync_begin_chunk()` 等到 TE 信号量后，按以下规则计算延迟 `delay_us`（见 [display_te_sync.c](file:///home/lb/workspace/projects/ChronoZ/drivers/display/display_te_sync.c)）：

1. **慢速总线保护（`est_full_tx_us >= period_us - chase_margin_us`）**：
   说明总线还没面板扫描快，延迟等待只会跨帧，直接返回 `0`（立刻开刷）。
2. **上半屏局部刷新（`y + height <= scr_h / 2`）**：
   估算扫描线走出该区域底部的时间 `scan_bot_us = period_us * (y + height) / scr_h`，等待至扫描线刚离开区域底部再加上微小安全余量（上限不超过半帧 `period_us / 2`），确保局部刷新完全落入已扫描区。
3. **全屏 / 大面积刷新追赶（Fast-bus Chase）**：
   计算面板扫到区域底部所需时间 `scan_bot_us` 与本次传输估算耗时 `reg_tx_us` 的差值：
   $$\text{delay\_us} = (\text{scan\_bot\_us} - \text{reg\_tx\_us}) + \text{chase\_margin\_us}$$
   同样限制上限为 `period_us / 2`。物理含义是：**让主机写入的最后一行刚好在面板扫描线到达底部并进入 V-blank 窗口时写完**，从根本上避免写入指针反超扫描指针。

> 对 SH8601（368×448, 60Hz, `est_full_tx_us ≈ 9850 µs`），取 `chase_margin_us = 1150 µs`，推迟约 `7~8 ms` 后启动 DMA，10 ms 写完刚好压入 V-blank，实测顶部与底部均无撕裂。

---

## 3. 分帧计数与 Kconfig 遥测控制

LVGL 在局部刷新或异步双缓冲时，一帧可能拆成多次 `display_write(..., frame_incomplete=true/false)`。
`display_te_sync` 通过 `frame_active` 状态位保证：
- **只在每帧第一个 chunk 等待 TE 与执行追赶延迟**，同一帧后续 chunk 直接连续写入；
- 累加整帧的总字节数 `frame_bytes`、chunk 数 `frame_chunks` 与累计传输时间 `frame_tx_us`，直到 `frame_incomplete == false` 时才更新 `last_total_us / last_tx_us / last_wait_us` 并重置帧状态。

日志输出受 Kconfig 独立控制（默认关闭以零开销运行）：

```kconfig
CONFIG_DISPLAY_TE_SYNC=y
CONFIG_DISPLAY_TE_SYNC_LOG=n          # 调试时改为 y，默认每 500 ms 打印一次 TE/TX/Wait 遥测
CONFIG_DISPLAY_TE_SYNC_LOG_INTERVAL_MS=500
```

---

## 4. 配套系统级优化闭环

单靠驱动层 TE 同步还不足以保证 60 FPS 流畅度，本阶段同时落地了三项系统级配合：

1. **LVGL v9 100% 双 VDB 放入 PSRAM（32 字节对齐）**：
   - `Kconfig.defconfig`：`CONFIG_LV_Z_VDB_ALIGN=32`、`CONFIG_LV_Z_MEMORY_POOL_ZEPHYR_REGION_NAME=".ext_ram.bss"`；
   - `prj.conf`：`CONFIG_LV_Z_VDB_SIZE=100`、`CONFIG_LV_Z_DOUBLE_VDB=y`、`CONFIG_LV_Z_FLUSH_THREAD=y`；
   - 让 LVGL 渲染与 QSPI DMA 刷屏在不同线程并行流水线运行。
2. **颜色字节序硬件直出**：
   - 配置 `PANEL_PIXEL_FORMAT_RGB_565X`（对应 `CONFIG_LV_COLOR_16_SWAP=y`），避免在刷屏线程里用 CPU 遍历翻转 16 万个像素的高低字节。
3. **动态调频配合**：
   - 触摸/滑动/切页时由 `cz_pm_svc` 自动拉升 CPU 至 `240 MHz` 加速 LVGL 渲染和 PSRAM->SRAM 拷贝，静止 2 秒自动降回 `80 MHz` 节能，同时保持 `APB = 80 MHz` 不影响 QSPI 总线速率。
