# Copyright (c) 2026 ChronoZ
# SPDX-License-Identifier: Apache-2.0

zephyr_library()

zephyr_library_sources_ifdef(CONFIG_DISPLAY_TE_SYNC display_te_sync.c)
zephyr_library_sources_ifdef(CONFIG_SH8601 sh8601.c)
zephyr_library_sources_ifdef(CONFIG_SH8601_BUS_ESP32_QSPI sh8601_bus_esp32_qspi.c)
zephyr_library_sources_ifdef(CONFIG_SH8601_BUS_SF32LB_LCDC sh8601_bus_sf32lb_lcdc.c)
zephyr_library_sources_ifdef(CONFIG_SH8601_BUS_SPI sh8601_bus_spi.c)
