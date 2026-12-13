/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CHRONOZ_SERVICE_ZBUS_CHANS_H_
#define CHRONOZ_SERVICE_ZBUS_CHANS_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/zbus/zbus.h>

/**
 * @brief Snapshot of ChronoZ watch state published by service layer.
 */
struct cz_watch_state_msg {
	uint16_t year;
	uint8_t month;
	uint8_t day;
	uint8_t wday; /* 0 = Sunday .. 6 = Saturday */
	uint8_t hour;
	uint8_t min;
	uint8_t sec;
	uint8_t battery_pct;
	uint16_t battery_mv;
	bool battery_present;
	uint32_t steps;
	uint8_t step_goal_pct;
	int16_t temp_c;
	uint8_t alarm_hour;
	uint8_t alarm_min;
	bool ble_connected;
	uint16_t cpu_mhz;
};

ZBUS_CHAN_DECLARE(cz_watch_state_chan);

/**
 * @brief Start watch service (RTC + PMIC fuel gauge periodic Zbus publisher).
 */
int cz_watch_svc_init(void);

/**
 * @brief Update active CPU frequency telemetry and publish watch state immediately.
 */
void cz_watch_svc_set_cpu_mhz(uint16_t cpu_mhz);

#endif /* CHRONOZ_SERVICE_ZBUS_CHANS_H_ */
