/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

LOG_MODULE_REGISTER(cz_main, LOG_LEVEL_INF);

#define CZ_DISP_BAND_ROWS 32U
#define CZ_DISP_MAX_WIDTH 368U

static uint16_t cz_band_buf[CZ_DISP_MAX_WIDTH * CZ_DISP_BAND_ROWS];

static void cz_fill_screen_rgb565(const struct device *disp, uint16_t width,
				  uint16_t height, uint16_t rgb565)
{
	uint16_t color_be = sys_cpu_to_be16(rgb565);
	struct display_buffer_descriptor desc = {
		.width = width,
		.height = CZ_DISP_BAND_ROWS,
		.pitch = width,
		.buf_size = sizeof(cz_band_buf),
	};

	for (size_t i = 0; i < (size_t)width * CZ_DISP_BAND_ROWS; i++) {
		cz_band_buf[i] = color_be;
	}

	for (uint16_t y = 0; y < height; y += CZ_DISP_BAND_ROWS) {
		uint16_t rows = MIN(CZ_DISP_BAND_ROWS, height - y);
		int ret;

		desc.height = rows;
		desc.buf_size = (uint32_t)width * rows * sizeof(uint16_t);
		ret = display_write(disp, 0, y, &desc, cz_band_buf);
		if (ret < 0) {
			LOG_ERR("display_write(y=%u) failed: %d", y, ret);
			return;
		}
	}
}

int main(void)
{
	const struct device *disp = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
	const struct device *rtc = DEVICE_DT_GET(DT_ALIAS(rtc));
	const struct device *touch = DEVICE_DT_GET(DT_CHOSEN(zephyr_touch));
	struct display_capabilities caps;
	const uint16_t colors[] = { 0xF800U, 0x07E0U, 0x001FU };
	const char *names[] = { "RED", "GREEN", "BLUE" };
	uint32_t idx = 0U;

	LOG_INF("ChronoZ Booting...");
	LOG_INF("Devices ready: display=%d touch=%d rtc=%d",
		device_is_ready(disp),
		device_is_ready(touch),
		device_is_ready(rtc));

	if (!device_is_ready(disp)) {
		LOG_ERR("Display device not ready");
		return -ENODEV;
	}

	display_get_capabilities(disp, &caps);
	LOG_INF("Display caps: %ux%u fmt=0x%x",
		caps.x_resolution, caps.y_resolution, caps.current_pixel_format);

	(void)display_blanking_off(disp);
	(void)display_set_brightness(disp, 200U);

	while (1) {
		LOG_INF("Drawing %s...", names[idx]);
		cz_fill_screen_rgb565(disp, caps.x_resolution, caps.y_resolution,
				      colors[idx]);
		idx = (idx + 1U) % ARRAY_SIZE(colors);
		k_sleep(K_SECONDS(2));
	}

	return 0;
}
