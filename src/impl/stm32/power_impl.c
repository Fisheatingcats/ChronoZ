/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "impl/power_impl.h"

#include <zephyr/sys/util.h>

static uint32_t s_stm32_cpu_mhz = 168U;

int cz_power_impl_set_cpu_mhz(uint32_t mhz)
{
	ARG_UNUSED(mhz);
	return 0;
}

uint32_t cz_power_impl_get_cpu_mhz(void)
{
	return s_stm32_cpu_mhz;
}
