/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "pm_svc.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include "impl/power_impl.h"
#include "zbus_chans.h"

LOG_MODULE_REGISTER(cz_pm_svc, LOG_LEVEL_INF);

#define CZ_PM_IDLE_TIMEOUT_MS 2000U

struct cz_pm_ctx {
	struct k_work boost_work;
	struct k_work_delayable idle_work;
	atomic_t boost_req;
	uint32_t current_mhz;
	bool initialized;
};

static struct cz_pm_ctx s_pm;

static void cz_pm_apply_mhz(uint32_t target_mhz)
{
	uint32_t actual;
	int ret;

	if (s_pm.current_mhz == target_mhz) {
		return;
	}

	ret = cz_power_impl_set_cpu_mhz(target_mhz);
	if (ret < 0) {
		return;
	}

	actual = cz_power_impl_get_cpu_mhz();
	if (actual == 0U) {
		actual = target_mhz;
	}
	if (actual == s_pm.current_mhz) {
		return;
	}

	s_pm.current_mhz = actual;
	cz_watch_svc_set_cpu_mhz((uint16_t)s_pm.current_mhz);
	LOG_INF("CPU freq -> %u MHz", s_pm.current_mhz);
}

static void cz_pm_boost_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	cz_pm_apply_mhz(CZ_PM_PROFILE_BOOST);
}

static void cz_pm_idle_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	(void)atomic_set(&s_pm.boost_req, 0);
	cz_pm_apply_mhz(CZ_PM_PROFILE_LOW_POWER);
}

int cz_pm_svc_init(void)
{
	uint32_t init_mhz;

	k_work_init(&s_pm.boost_work, cz_pm_boost_work_handler);
	k_work_init_delayable(&s_pm.idle_work, cz_pm_idle_work_handler);

	init_mhz = cz_power_impl_get_cpu_mhz();
	s_pm.current_mhz = (init_mhz != 0U) ? init_mhz : CZ_PM_PROFILE_BOOST;
	(void)atomic_set(&s_pm.boost_req, 1);
	s_pm.initialized = true;

	cz_watch_svc_set_cpu_mhz((uint16_t)s_pm.current_mhz);
	(void)k_work_reschedule(&s_pm.idle_work, K_MSEC(CZ_PM_IDLE_TIMEOUT_MS));

	LOG_INF("PM DVFS ready: %u MHz (idle -> %u MHz after %u ms)",
		s_pm.current_mhz, CZ_PM_PROFILE_LOW_POWER, CZ_PM_IDLE_TIMEOUT_MS);
	return 0;
}

void cz_pm_notify_activity(void)
{
	if (!s_pm.initialized) {
		return;
	}

	if (atomic_cas(&s_pm.boost_req, 0, 1)) {
		(void)k_work_submit(&s_pm.boost_work);
	}
	(void)k_work_reschedule(&s_pm.idle_work, K_MSEC(CZ_PM_IDLE_TIMEOUT_MS));
}

uint32_t cz_pm_get_cpu_mhz(void)
{
	return s_pm.current_mhz;
}
