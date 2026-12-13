/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CHRONOZ_DRIVERS_DISPLAY_TE_SYNC_H_
#define CHRONOZ_DRIVERS_DISPLAY_TE_SYNC_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>

/**
 * @brief TE synchronization strategy selectable per panel or at runtime.
 */
enum display_te_sync_mode {
	/** Self-calibrates scanline-chase delay (fast bus) vs immediate TE (slow bus). */
	DISPLAY_TE_SYNC_AUTO = 0,
	/** Always start pixel transfer immediately on TE edge. */
	DISPLAY_TE_SYNC_IMMEDIATE,
	/** Always sleep cfg.fixed_delay_us after TE edge before starting transfer. */
	DISPLAY_TE_SYNC_FIXED_DELAY,
	/** Bypass TE waiting while still recording flush transfer timing. */
	DISPLAY_TE_SYNC_DISABLED,
};

/**
 * @brief TE edge trigger polarity (analogous to vsyn_polarity per panel).
 */
enum display_te_edge {
	/** Use polarity specified in DeviceTree tear-effect-gpios flags. */
	DISPLAY_TE_EDGE_DT = 0,
	/** Trigger on physical rising edge. */
	DISPLAY_TE_EDGE_RISING,
	/** Trigger on physical falling edge. */
	DISPLAY_TE_EDGE_FALLING,
};

/**
 * @brief Panel and bus characteristics supplied when initializing TE sync.
 */
struct display_te_sync_cfg {
	struct gpio_dt_spec te_gpio;
	enum display_te_edge edge;
	uint16_t screen_width;
	uint16_t screen_height;
	uint32_t default_period_us;
	uint32_t timeout_ms;
	uint32_t chase_margin_us;
	uint32_t fixed_delay_us;
	uint32_t initial_full_tx_us;
	enum display_te_sync_mode mode;
};

/**
 * @brief Live TE and transfer timing telemetry snapshot.
 */
struct display_te_sync_stats {
	uint32_t te_interval_us;
	uint32_t est_full_tx_us;
	uint32_t te_edge_count;
	uint32_t te_timeout_count;
	uint32_t last_total_us;
	uint32_t last_tx_us;
	uint32_t last_wait_us;
	bool te_enabled;
};

/**
 * @brief Panel-agnostic TE synchronization context embedded inside display driver data.
 */
struct display_te_sync {
	struct display_te_sync_cfg cfg;
	struct gpio_callback te_cb;
	struct k_sem te_sem;
	uint32_t te_last_cyc;
	uint32_t te_interval_us;
	uint32_t est_full_tx_us;
	uint32_t te_edge_count;
	uint32_t te_timeout_count;
	uint32_t frame_start_cyc;
	uint32_t chunk_tx_start_cyc;
	uint32_t frame_te_wait_us;
	uint32_t frame_tx_us;
	uint32_t frame_bytes;
	uint32_t frame_chunks;
	uint32_t last_total_us;
	uint32_t last_tx_us;
	uint32_t last_wait_us;
	uint32_t last_log_ms;
	bool te_enabled;
	bool blanked;
	bool frame_active;
};

/**
 * @brief Configure TE GPIO interrupt (if present) and initialize sync telemetry.
 *
 * If cfg->te_gpio.port is NULL, returns 0 cleanly and operates in timing-only mode.
 */
int display_te_sync_init(struct display_te_sync *sync,
			 const struct display_te_sync_cfg *cfg);

/**
 * @brief Update display blanking state (TE wait is skipped while blanked).
 */
void display_te_sync_set_blanked(struct display_te_sync *sync, bool blanked);

/**
 * @brief Change synchronization strategy at runtime.
 */
void display_te_sync_set_mode(struct display_te_sync *sync,
			      enum display_te_sync_mode mode);

/**
 * @brief Update fixed post-TE delay (us) used in DISPLAY_TE_SYNC_FIXED_DELAY mode.
 */
void display_te_sync_set_fixed_delay(struct display_te_sync *sync, uint32_t delay_us);

/**
 * @brief Abort current partial-frame accumulation (e.g. on bus error).
 */
void display_te_sync_reset_frame(struct display_te_sync *sync);

/**
 * @brief Synchronize with TE before transferring a display buffer chunk.
 *
 * Waits for TE (plus adaptive scanline-chase delay when required) only on the
 * first chunk of a frame, and timestamps the start of the bus pixel transfer.
 */
void display_te_sync_begin_chunk(struct display_te_sync *sync,
				 uint16_t y, uint16_t height);

/**
 * @brief Complete a display buffer chunk transfer and update TE/TX calibration.
 */
void display_te_sync_end_chunk(struct display_te_sync *sync, uint16_t width,
			       uint16_t y, uint16_t height, size_t bytes,
			       bool frame_incomplete);

/**
 * @brief Copy current TE and transfer timing statistics into @p out.
 */
void display_te_sync_get_stats(const struct display_te_sync *sync,
			       struct display_te_sync_stats *out);

#endif /* CHRONOZ_DRIVERS_DISPLAY_TE_SYNC_H_ */
