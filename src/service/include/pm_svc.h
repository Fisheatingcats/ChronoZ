/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CHRONOZ_SERVICE_PM_SVC_H_
#define CHRONOZ_SERVICE_PM_SVC_H_

#include <stdint.h>

/**
 * @brief Dynamic CPU performance profile levels (frequency in MHz).
 */
enum cz_pm_profile {
	CZ_PM_PROFILE_LOW_POWER = 80U,
	CZ_PM_PROFILE_BALANCED = 160U,
	CZ_PM_PROFILE_BOOST = 240U,
};

/**
 * @brief Initialize dynamic CPU frequency scaling service (starts in BOOST, 2s idle step-down).
 */
int cz_pm_svc_init(void);

/**
 * @brief Notify user interaction (touch/swipe/key) to boost CPU to 240 MHz for 2 seconds.
 *
 * Non-blocking and safe to call from any thread or input callback.
 */
void cz_pm_notify_activity(void);

/**
 * @brief Return current CPU clock frequency in MHz.
 */
uint32_t cz_pm_get_cpu_mhz(void);

#endif /* CHRONOZ_SERVICE_PM_SVC_H_ */
