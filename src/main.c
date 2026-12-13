/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "app/ui/ui_manager.h"
#include "pm_svc.h"
#include "storage_svc.h"
#include "zbus_chans.h"

LOG_MODULE_REGISTER(cz_main, LOG_LEVEL_INF);

static void cz_input_event_cb(struct input_event *evt, void *user_data)
{
	ARG_UNUSED(user_data);

	if (evt->type == INPUT_EV_ABS || evt->type == INPUT_EV_KEY) {
		cz_pm_notify_activity();
	}

	if (evt->type == INPUT_EV_KEY && evt->code == INPUT_KEY_0 && evt->value == 1) {
		LOG_INF("KEY0 pressed -> toggle factory test menu");
		cz_ui_toggle_factory_menu();
	}
}

INPUT_CALLBACK_DEFINE(NULL, cz_input_event_cb, NULL);

int main(void)
{
	const struct device *disp = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
	const struct device *rtc = DEVICE_DT_GET(DT_ALIAS(rtc));
	const struct device *touch = DEVICE_DT_GET(DT_CHOSEN(zephyr_touch));
	struct display_capabilities caps;
	struct cz_factory_params factory;
	int ret;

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

	ret = cz_storage_svc_init();
	if (ret < 0) {
		LOG_WRN("Storage service init warning: %d", ret);
	}
	cz_storage_get_factory_params(&factory);

	ret = cz_watch_svc_init();
	if (ret < 0) {
		LOG_ERR("Watch service init failed: %d", ret);
		return ret;
	}

	ret = cz_pm_svc_init();
	if (ret < 0) {
		LOG_WRN("PM service init warning: %d", ret);
	}

	ret = cz_ui_init();
	if (ret < 0) {
		LOG_ERR("UI init failed: %d", ret);
		return ret;
	}

	(void)display_blanking_off(disp);
	(void)display_set_brightness(disp, factory.default_brightness);

	while (1) {
		k_sleep(K_SECONDS(5));
	}

	return 0;
}
