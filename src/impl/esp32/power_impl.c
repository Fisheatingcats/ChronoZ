/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "impl/power_impl.h"

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/clock_control/esp32_clock_control.h>
#include <zephyr/dt-bindings/clock/esp32s3_clock.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(cz_power_impl, LOG_LEVEL_INF);

int cz_power_impl_set_cpu_mhz(uint32_t mhz)
{
	const struct device *clk = DEVICE_DT_GET(DT_NODELABEL(clock));
	struct esp32_clock_config cfg = {
		.cpu = {
			.clk_src = ESP32_CPU_CLK_SRC_PLL,
			.cpu_freq = mhz,
			.xtal_freq = 40U,
		},
	};
	int ret;

	if (!device_is_ready(clk)) {
		return -ENODEV;
	}

	/* Keep transitions within PLL steps (80/160/240 MHz) so APB stays at 80 MHz */
	if (mhz != 80U && mhz != 160U && mhz != 240U) {
		return -EINVAL;
	}

	ret = clock_control_configure(clk,
				      (clock_control_subsys_t)ESP32_CLOCK_CONTROL_SUBSYS_CPU,
				      &cfg);
	if (ret < 0) {
		LOG_ERR("CPU clock set %u MHz failed: %d", mhz, ret);
	}
	return ret;
}

uint32_t cz_power_impl_get_cpu_mhz(void)
{
	const struct device *clk = DEVICE_DT_GET(DT_NODELABEL(clock));
	uint32_t rate_hz = 0U;

	if (!device_is_ready(clk)) {
		return 0U;
	}

	if (clock_control_get_rate(clk,
				   (clock_control_subsys_t)ESP32_CLOCK_CONTROL_SUBSYS_CPU,
				   &rate_hz) == 0) {
		return rate_hz / 1000000U;
	}

	return 0U;
}
