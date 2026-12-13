# Copyright (c) 2026 ChronoZ
# SPDX-License-Identifier: Apache-2.0

zephyr_library()

zephyr_library_include_directories(${ZEPHYR_BASE}/drivers/timer)
zephyr_library_sources_ifdef(CONFIG_ESP32S3_FIXED_SYSTIMER esp32s3_systimer.c)
