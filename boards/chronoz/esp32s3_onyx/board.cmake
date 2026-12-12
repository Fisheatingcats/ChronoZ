# 板级 CMake：决定 west flash / west debug 使用的烧录器与调试器。

# ESP32 公共配置：默认烧录器为 esp32（esptool），默认调试器为 openocd，
# 并自动带上 --esp-idf-path 等参数。
include(${ZEPHYR_BASE}/boards/common/esp32.board.cmake)

# OpenOCD 公共配置：补充 OpenOCD 的烧录与校验命令。
# 说明：上游 ESP32 板卡还会显式查找 ${ESPRESSIF_TOOLCHAIN_PATH}/openocd-esp32/bin 下的 openocd，
# 本工程没有这样做，实际使用的是 Zephyr SDK 自带的 openocd（见 build/zephyr/runners.yaml）。
include(${ZEPHYR_BASE}/boards/common/openocd.board.cmake)
