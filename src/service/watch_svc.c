/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "zbus_chans.h"

#include <zephyr/device.h>
#include <zephyr/drivers/fuel_gauge.h>
#include <zephyr/drivers/rtc.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(cz_watch_svc, LOG_LEVEL_INF);

#define CZ_WATCH_POLL_MS 1000U

ZBUS_CHAN_DEFINE(cz_watch_state_chan,
		 struct cz_watch_state_msg,
		 NULL,
		 NULL,
		 ZBUS_OBSERVERS_EMPTY,
		 ZBUS_MSG_INIT(
			 .year = 2026U,
			 .month = 5U,
			 .day = 20U,
			 .wday = 3U,
			 .hour = 10U,
			 .min = 8U,
			 .sec = 0U,
			 .battery_pct = 86U,
			 .battery_mv = 4050U,
			 .battery_present = false,
			 .steps = 6420U,
			 .step_goal_pct = 80U,
			 .temp_c = 24,
			 .alarm_hour = 7U,
			 .alarm_min = 30U,
			 .ble_connected = true,
			 .cpu_mhz = 240U
		 ));

static struct k_work_delayable s_watch_work;

static void cz_watch_seed_rtc_if_needed(const struct device *rtc)
{
	struct rtc_time tm = { 0 };
	int ret;

	if (rtc == NULL || !device_is_ready(rtc)) {
		return;
	}

	ret = rtc_get_time(rtc, &tm);
	if (ret == 0 && (tm.tm_year + 1900) >= 2025) {
		return;
	}

	tm.tm_year = 2026 - 1900;
	tm.tm_mon = 5 - 1;
	tm.tm_mday = 20;
	tm.tm_wday = 3;
	tm.tm_hour = 10;
	tm.tm_min = 8;
	tm.tm_sec = 0;
	tm.tm_isdst = -1;

	ret = rtc_set_time(rtc, &tm);
	if (ret < 0) {
		LOG_WRN("RTC initial seed failed: %d", ret);
	} else {
		LOG_INF("RTC seeded to 2026-05-20 10:08:00");
	}
}

static void cz_watch_poll_battery(struct cz_watch_state_msg *msg)
{
#ifdef CONFIG_FUEL_GAUGE
	const struct device *fg = DEVICE_DT_GET_OR_NULL(DT_ALIAS(fuel_gauge));
	union fuel_gauge_prop_val val;

	if (fg == NULL || !device_is_ready(fg)) {
		return;
	}

	if (fuel_gauge_get_prop(fg, FUEL_GAUGE_PRESENT_STATE, &val) == 0) {
		msg->battery_present = val.present_state;
	}

	if (fuel_gauge_get_prop(fg, FUEL_GAUGE_VOLTAGE_UV, &val) == 0) {
		msg->battery_mv = (uint16_t)(val.voltage_uv / 1000);
	}

	if (msg->battery_present &&
	    fuel_gauge_get_prop(fg, FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT, &val) == 0) {
		msg->battery_pct = MIN(val.relative_state_of_charge_pct, 100U);
	}
#else
	ARG_UNUSED(msg);
#endif
}

static void cz_watch_work_handler(struct k_work *work)
{
	const struct device *rtc = DEVICE_DT_GET_OR_NULL(DT_ALIAS(rtc));
	struct cz_watch_state_msg msg;
	struct rtc_time tm = { 0 };

	ARG_UNUSED(work);

	(void)zbus_chan_read(&cz_watch_state_chan, &msg, K_MSEC(20));

	if (rtc != NULL && device_is_ready(rtc) && rtc_get_time(rtc, &tm) == 0) {
		msg.year = (uint16_t)(tm.tm_year + 1900);
		msg.month = (uint8_t)(tm.tm_mon + 1);
		msg.day = (uint8_t)tm.tm_mday;
		msg.wday = (tm.tm_wday >= 0 && tm.tm_wday <= 6) ? (uint8_t)tm.tm_wday : 3U;
		msg.hour = (uint8_t)tm.tm_hour;
		msg.min = (uint8_t)tm.tm_min;
		msg.sec = (uint8_t)tm.tm_sec;
	} else {
		/* Fallback monotonic tick when RTC hardware is absent */
		uint32_t total_min = 10U * 60U + 8U + (uint32_t)(k_uptime_get() / 60000LL);
		msg.hour = (uint8_t)((total_min / 60U) % 24U);
		msg.min = (uint8_t)(total_min % 60U);
		msg.sec = (uint8_t)((k_uptime_get() / 1000LL) % 60LL);
	}

	cz_watch_poll_battery(&msg);
	(void)zbus_chan_pub(&cz_watch_state_chan, &msg, K_MSEC(50));

	k_work_schedule(&s_watch_work, K_MSEC(CZ_WATCH_POLL_MS));
}

void cz_watch_svc_set_cpu_mhz(uint16_t cpu_mhz)
{
	struct cz_watch_state_msg msg;

	if (zbus_chan_read(&cz_watch_state_chan, &msg, K_MSEC(20)) != 0) {
		return;
	}
	if (msg.cpu_mhz != cpu_mhz) {
		msg.cpu_mhz = cpu_mhz;
		(void)zbus_chan_pub(&cz_watch_state_chan, &msg, K_MSEC(20));
	}
}

int cz_watch_svc_init(void)
{
	const struct device *rtc = DEVICE_DT_GET_OR_NULL(DT_ALIAS(rtc));

	cz_watch_seed_rtc_if_needed(rtc);
	k_work_init_delayable(&s_watch_work, cz_watch_work_handler);
	cz_watch_work_handler(&s_watch_work.work);
	return 0;
}
