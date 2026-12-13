/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "display_te_sync.h"

#include <errno.h>
#include <string.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(display_te_sync, CONFIG_DISPLAY_LOG_LEVEL);

#define DISPLAY_TE_MIN_INTERVAL_US   5000U
#define DISPLAY_TE_MAX_INTERVAL_US   100000U
#define DISPLAY_TE_DEF_PERIOD_US     16667U
#define DISPLAY_TE_DEF_TIMEOUT_MS    25U
#define DISPLAY_TE_DEF_MARGIN_US     1150U
#define DISPLAY_TE_PARTIAL_MARGIN_US 400U

static void display_te_isr(const struct device *port, struct gpio_callback *cb,
			   uint32_t pins)
{
	struct display_te_sync *sync =
		CONTAINER_OF(cb, struct display_te_sync, te_cb);
	uint32_t now_cyc = k_cycle_get_32();

	ARG_UNUSED(port);
	ARG_UNUSED(pins);

	if (sync->te_last_cyc != 0U) {
		uint32_t dt_us = k_cyc_to_us_floor32(now_cyc - sync->te_last_cyc);

		if (dt_us >= DISPLAY_TE_MIN_INTERVAL_US &&
		    dt_us <= DISPLAY_TE_MAX_INTERVAL_US) {
			sync->te_interval_us =
				(sync->te_interval_us == 0U)
					? dt_us
					: ((sync->te_interval_us * 3U + dt_us) / 4U);
		}
	}

	sync->te_last_cyc = now_cyc;
	sync->te_edge_count++;
	k_sem_give(&sync->te_sem);
}

static uint32_t display_te_compute_delay_us(const struct display_te_sync *sync,
					    uint16_t y, uint16_t height)
{
	uint32_t period_us;
	uint32_t scan_us;
	uint32_t full_tx_us;
	uint32_t reg_tx_us;
	uint32_t scan_top_us;
	uint32_t scan_bot_us;
	uint32_t scr_h = sync->cfg.screen_height;

	if (sync->cfg.mode == DISPLAY_TE_SYNC_IMMEDIATE ||
	    sync->cfg.mode == DISPLAY_TE_SYNC_DISABLED) {
		return 0U;
	}
	if (sync->cfg.mode == DISPLAY_TE_SYNC_FIXED_DELAY) {
		return sync->cfg.fixed_delay_us;
	}

	if (scr_h == 0U || height == 0U) {
		return 0U;
	}

	period_us = (sync->te_interval_us != 0U) ? sync->te_interval_us
						 : sync->cfg.default_period_us;
	scan_us = (period_us * 97U) / 100U;
	full_tx_us = sync->est_full_tx_us;

	/* Slow buses (T_tx >= T_scan) must flush immediately at V-blank */
	if (full_tx_us == 0U || full_tx_us >= scan_us) {
		return 0U;
	}

	reg_tx_us = (uint32_t)(((uint64_t)full_tx_us * height) / scr_h);
	scan_top_us = (uint32_t)(((uint64_t)scan_us * y) / scr_h);
	scan_bot_us = (uint32_t)(((uint64_t)scan_us * MIN(y + height, scr_h)) / scr_h);

	/* Lower-screen updates that complete before scanline arrives run immediately */
	if (y >= (scr_h * 2U) / 5U && reg_tx_us < scan_top_us) {
		return 0U;
	}

	/* Small upper-half updates wait just past their bottom row */
	if ((y + height) <= (scr_h / 2U)) {
		uint32_t d = scan_bot_us + DISPLAY_TE_PARTIAL_MARGIN_US;

		return MIN(d, period_us / 2U);
	}

	/* Fast-bus large/full frames chase scanout to land in V-blank margin */
	if (scan_bot_us > reg_tx_us) {
		uint32_t d = (scan_bot_us - reg_tx_us) + sync->cfg.chase_margin_us;

		return MIN(d, period_us / 2U);
	}

	return 0U;
}

int display_te_sync_init(struct display_te_sync *sync,
			 const struct display_te_sync_cfg *cfg)
{
	int ret;

	if (sync == NULL || cfg == NULL || cfg->screen_width == 0U ||
	    cfg->screen_height == 0U) {
		return -EINVAL;
	}

	memset(sync, 0, sizeof(*sync));
	sync->cfg = *cfg;
	if (sync->cfg.default_period_us == 0U) {
		sync->cfg.default_period_us = DISPLAY_TE_DEF_PERIOD_US;
	}
	if (sync->cfg.timeout_ms == 0U) {
		sync->cfg.timeout_ms = DISPLAY_TE_DEF_TIMEOUT_MS;
	}
	if (sync->cfg.chase_margin_us == 0U) {
		sync->cfg.chase_margin_us = DISPLAY_TE_DEF_MARGIN_US;
	}
	sync->est_full_tx_us = sync->cfg.initial_full_tx_us;

	if (cfg->te_gpio.port == NULL) {
		sync->te_enabled = false;
		return 0;
	}
	if (!gpio_is_ready_dt(&cfg->te_gpio)) {
		return -ENODEV;
	}

	gpio_flags_t int_flags;

	ret = gpio_pin_configure_dt(&cfg->te_gpio, GPIO_INPUT);
	if (ret < 0) {
		return ret;
	}

	if (cfg->edge == DISPLAY_TE_EDGE_RISING) {
		int_flags = GPIO_INT_EDGE_RISING;
	} else if (cfg->edge == DISPLAY_TE_EDGE_FALLING) {
		int_flags = GPIO_INT_EDGE_FALLING;
	} else {
		int_flags = GPIO_INT_EDGE_TO_ACTIVE;
	}

	ret = gpio_pin_interrupt_configure_dt(&cfg->te_gpio, int_flags);
	if (ret < 0) {
		return ret;
	}

	k_sem_init(&sync->te_sem, 0, 1);
	gpio_init_callback(&sync->te_cb, display_te_isr, BIT(cfg->te_gpio.pin));
	ret = gpio_add_callback(cfg->te_gpio.port, &sync->te_cb);
	if (ret < 0) {
		return ret;
	}

	sync->te_enabled = true;
	return 0;
}

void display_te_sync_set_blanked(struct display_te_sync *sync, bool blanked)
{
	if (sync != NULL) {
		sync->blanked = blanked;
		if (blanked) {
			sync->frame_active = false;
		}
	}
}

void display_te_sync_set_mode(struct display_te_sync *sync,
			      enum display_te_sync_mode mode)
{
	if (sync != NULL) {
		sync->cfg.mode = mode;
	}
}

void display_te_sync_set_fixed_delay(struct display_te_sync *sync, uint32_t delay_us)
{
	if (sync != NULL) {
		sync->cfg.fixed_delay_us = delay_us;
	}
}

void display_te_sync_reset_frame(struct display_te_sync *sync)
{
	if (sync != NULL) {
		sync->frame_active = false;
	}
}

void display_te_sync_begin_chunk(struct display_te_sync *sync,
				 uint16_t y, uint16_t height)
{
	if (sync == NULL) {
		return;
	}

	if (!sync->frame_active) {
		sync->frame_start_cyc = k_cycle_get_32();
		sync->frame_te_wait_us = 0U;
		sync->frame_tx_us = 0U;
		sync->frame_bytes = 0U;
		sync->frame_chunks = 0U;

		if (sync->te_enabled && !sync->blanked &&
		    sync->cfg.mode != DISPLAY_TE_SYNC_DISABLED) {
			uint32_t wait_start_cyc = k_cycle_get_32();

			k_sem_reset(&sync->te_sem);
			if (k_sem_take(&sync->te_sem,
				       K_MSEC(sync->cfg.timeout_ms)) < 0) {
				sync->te_timeout_count++;
			} else {
				uint32_t delay_us =
					display_te_compute_delay_us(sync, y, height);

				if (delay_us > 0U) {
					uint32_t since_te_us =
						k_cyc_to_us_floor32(
							k_cycle_get_32() -
							sync->te_last_cyc);

					if (since_te_us < delay_us) {
						k_usleep(delay_us - since_te_us);
					}
				}
			}
			sync->frame_te_wait_us =
				k_cyc_to_us_floor32(k_cycle_get_32() - wait_start_cyc);
		}
	}

	sync->chunk_tx_start_cyc = k_cycle_get_32();
}

void display_te_sync_end_chunk(struct display_te_sync *sync, uint16_t width,
			       uint16_t y, uint16_t height, size_t bytes,
			       bool frame_incomplete)
{
	uint32_t tx_us;

	ARG_UNUSED(y);
	if (sync == NULL) {
		return;
	}

	tx_us = k_cyc_to_us_floor32(k_cycle_get_32() - sync->chunk_tx_start_cyc);
	sync->frame_tx_us += tx_us;
	sync->frame_bytes += (uint32_t)bytes;
	sync->frame_chunks++;
	sync->frame_active = frame_incomplete;

	if (frame_incomplete) {
		return;
	}

	sync->last_total_us =
		k_cyc_to_us_floor32(k_cycle_get_32() - sync->frame_start_cyc);
	sync->last_tx_us = sync->frame_tx_us;
	sync->last_wait_us = sync->frame_te_wait_us;

	/* Self-calibrate full-frame bus transfer time from large single-chunk flushes */
	if (sync->frame_chunks == 1U &&
	    width >= (sync->cfg.screen_width * 3U) / 4U &&
	    height >= (sync->cfg.screen_height * 3U) / 4U &&
	    sync->frame_tx_us > 0U) {
		uint32_t scaled_us = (uint32_t)(((uint64_t)sync->frame_tx_us *
						 sync->cfg.screen_height) / height);

		sync->est_full_tx_us =
			(sync->est_full_tx_us == 0U)
				? scaled_us
				: ((sync->est_full_tx_us * 3U + scaled_us) / 4U);
	}

#ifdef CONFIG_DISPLAY_TE_SYNC_LOG
	{
		uint32_t now_ms = k_uptime_get_32();

		if ((now_ms - sync->last_log_ms) >=
		    CONFIG_DISPLAY_TE_SYNC_LOG_INTERVAL_MS) {
			sync->last_log_ms = now_ms;
			LOG_INF("TE: %u us (edges=%u to=%u) | "
				"Flush: total=%u us tx=%u us wait=%u us "
				"est=%u us (%u B, %u chunks)",
				sync->te_interval_us, sync->te_edge_count,
				sync->te_timeout_count, sync->last_total_us,
				sync->last_tx_us, sync->last_wait_us,
				sync->est_full_tx_us, sync->frame_bytes,
				sync->frame_chunks);
		}
	}
#endif
}

void display_te_sync_get_stats(const struct display_te_sync *sync,
			       struct display_te_sync_stats *out)
{
	if (sync == NULL || out == NULL) {
		return;
	}

	out->te_interval_us = sync->te_interval_us;
	out->est_full_tx_us = sync->est_full_tx_us;
	out->te_edge_count = sync->te_edge_count;
	out->te_timeout_count = sync->te_timeout_count;
	out->last_total_us = sync->last_total_us;
	out->last_tx_us = sync->last_tx_us;
	out->last_wait_us = sync->last_wait_us;
	out->te_enabled = sync->te_enabled;
}
