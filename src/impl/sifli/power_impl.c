/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "impl/power_impl.h"

static uint32_t s_cpu_mhz = 240U;

int cz_power_impl_init(void)
{
	s_cpu_mhz = 240U;
	return 0;
}

int cz_power_impl_set_cpu_mhz(uint32_t mhz)
{
	(void)mhz;
	/* SF32LB52 stays at 240 MHz; runtime DVFS not enabled on this target */
	return 0;
}

uint32_t cz_power_impl_get_cpu_mhz(void)
{
	return s_cpu_mhz;
}
