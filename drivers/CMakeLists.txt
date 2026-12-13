# Copyright (c) 2026 ChronoZ
# SPDX-License-Identifier: Apache-2.0

add_subdirectory_ifdef(CONFIG_DISPLAY display)
add_subdirectory_ifdef(CONFIG_ESP32S3_FIXED_SYSTIMER timer)
