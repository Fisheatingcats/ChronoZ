/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CHRONOZ_IMPL_POWER_IMPL_H_
#define CHRONOZ_IMPL_POWER_IMPL_H_

#include <stdint.h>

/**
 * @brief Switch active SoC CPU frequency to @p mhz (e.g. 80 / 160 / 240 on ESP32-S3).
 */
int cz_power_impl_set_cpu_mhz(uint32_t mhz);

/**
 * @brief Query current active CPU clock frequency in MHz.
 */
uint32_t cz_power_impl_get_cpu_mhz(void);

#endif /* CHRONOZ_IMPL_POWER_IMPL_H_ */
