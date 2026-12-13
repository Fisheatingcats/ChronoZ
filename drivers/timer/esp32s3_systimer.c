/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>

#include <esp_attr.h>
#include <esp_rom_sys.h>
#include <esp_private/periph_ctrl.h>
#include <esp_private/systimer.h>
#include <hal/systimer_hal.h>
#include <hal/systimer_ll.h>
#include <soc/interrupts.h>

#include <zephyr/drivers/interrupt_controller/intc_esp32.h>
#include <zephyr/drivers/timer/system_timer.h>
#include <zephyr/init.h>
#include <zephyr/sys/clock.h>
#include <zephyr/sys/printk.h>

BUILD_ASSERT(CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC == 16000000,
	     "ESP32-S3 SYSTIMER runs at fixed 16 MHz XTAL/2.5");

static systimer_hal_context_t s_systimer_hal;
static uint64_t s_stopped_cycles;

static void set_systimer_alarm(uint64_t time)
{
	systimer_counter_value_t alarm = { .val = time };

	systimer_hal_select_alarm_mode(&s_systimer_hal,
				       SYSTIMER_ALARM_OS_TICK_CORE0,
				       SYSTIMER_ALARM_MODE_ONESHOT);
	systimer_ll_enable_alarm(s_systimer_hal.dev,
				 SYSTIMER_ALARM_OS_TICK_CORE0, false);
	systimer_ll_set_alarm_target(s_systimer_hal.dev,
				     SYSTIMER_ALARM_OS_TICK_CORE0, alarm.val);
	systimer_ll_apply_alarm_value(s_systimer_hal.dev,
				      SYSTIMER_ALARM_OS_TICK_CORE0);
	systimer_ll_enable_alarm(s_systimer_hal.dev,
				 SYSTIMER_ALARM_OS_TICK_CORE0, true);
	systimer_ll_enable_alarm_int(s_systimer_hal.dev,
				     SYSTIMER_ALARM_OS_TICK_CORE0, true);
}

static uint64_t get_systimer_count(void)
{
	return systimer_hal_get_counter_value(&s_systimer_hal,
					      SYSTIMER_COUNTER_OS_TICK);
}

/* 52-bit hardware counter + COMPARE_ORDERED alarm via SYSTIMER_LL_ALARM_MISS_COMPENSATE */
#define TIMER_CORE_BACKEND_COMPARE_ORDERED
#define TIMER_CORE_COUNTER_WIDTH 52

static inline uint64_t timer_driver_cycle_get(void)
{
	if (s_systimer_hal.dev == NULL) {
		return s_stopped_cycles;
	}
	return get_systimer_count();
}

static void timer_driver_set_compare(uint64_t cycles)
{
	if (s_systimer_hal.dev == NULL) {
		return;
	}
	set_systimer_alarm(cycles);
}

#include "system_timer_generic.h"

static void IRAM_ATTR sys_timer_isr(void *arg)
{
	ARG_UNUSED(arg);
	systimer_ll_clear_alarm_int(s_systimer_hal.dev,
				    SYSTIMER_ALARM_OS_TICK_CORE0);
	timer_core_announce();
}

void sys_clock_disable(void)
{
	s_stopped_cycles = get_systimer_count();
	systimer_ll_enable_alarm(s_systimer_hal.dev,
				 SYSTIMER_ALARM_OS_TICK_CORE0, false);
	systimer_ll_enable_alarm_int(s_systimer_hal.dev,
				     SYSTIMER_ALARM_OS_TICK_CORE0, false);
	systimer_hal_deinit(&s_systimer_hal);
}

static int sys_clock_driver_init(void)
{
	int ret;

	PERIPH_RCC_ACQUIRE_ATOMIC(PERIPH_SYSTIMER_MODULE, ref_count) {
		if (ref_count == 0) {
			systimer_ll_enable_bus_clock(true);
			systimer_ll_reset_register();
			systimer_ll_enable_sys_clock(true);
		}
	}

	systimer_hal_init(&s_systimer_hal);
	systimer_ll_enable_alarm(s_systimer_hal.dev,
				 SYSTIMER_ALARM_OS_TICK_CORE0, false);
	systimer_ll_enable_alarm_int(s_systimer_hal.dev,
				     SYSTIMER_ALARM_OS_TICK_CORE0, false);
	systimer_ll_clear_alarm_int(s_systimer_hal.dev,
				    SYSTIMER_ALARM_OS_TICK_CORE0);

	systimer_hal_connect_alarm_counter(&s_systimer_hal,
					   SYSTIMER_ALARM_OS_TICK_CORE0,
					   SYSTIMER_COUNTER_OS_TICK);
	/*
	 * ESP32-S3 defaults timer_unit1_core1_stall_en=1; in unicore mode
	 * APP_CPU (core 1) is halted, which permanently stalls Unit 1 unless
	 * core1 stall is explicitly cleared.
	 */
	systimer_hal_counter_can_stall_by_cpu(&s_systimer_hal,
					      SYSTIMER_COUNTER_OS_TICK, 0, false);
	systimer_hal_counter_can_stall_by_cpu(&s_systimer_hal,
					      SYSTIMER_COUNTER_OS_TICK, 1, false);
	systimer_hal_enable_counter(&s_systimer_hal, SYSTIMER_COUNTER_OS_TICK);

	ret = esp_intr_alloc(ETS_SYSTIMER_TARGET0_INTR_SOURCE,
			     ESP_PRIO_TO_FLAGS(1) | ESP_INTR_FLAG_IRAM,
			     sys_timer_isr, NULL, NULL);
	if (ret != 0) {
		return ret;
	}

	timer_core_init();
	return 0;
}

SYS_INIT(sys_clock_driver_init, PRE_KERNEL_2,
	 CONFIG_SYSTEM_CLOCK_INIT_PRIORITY);
