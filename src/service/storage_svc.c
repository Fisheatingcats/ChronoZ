/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "storage_svc.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#ifdef CONFIG_SETTINGS
#include <zephyr/settings/settings.h>
#endif

LOG_MODULE_REGISTER(cz_storage, LOG_LEVEL_INF);

#define CZ_FACTORY_KEY        "cz/factory"
#define CZ_DEFAULT_BRIGHTNESS 200U

static K_MUTEX_DEFINE(s_storage_lock);
static struct cz_factory_params s_factory;
static struct k_work s_save_work;
static struct k_work s_clear_work;

static void cz_factory_set_defaults(struct cz_factory_params *p)
{
	memset(p, 0, sizeof(*p));
	p->magic = CZ_FACTORY_MAGIC;
	p->version = CZ_FACTORY_VERSION;
	p->default_brightness = CZ_DEFAULT_BRIGHTNESS;
}

#ifdef CONFIG_SETTINGS
static int cz_settings_set(const char *name, size_t len,
			   settings_read_cb read_cb, void *cb_arg)
{
	const char *next;
	struct cz_factory_params loaded;
	ssize_t rc;

	if (settings_name_steq(name, "factory", &next) && next == NULL) {
		if (len != sizeof(loaded)) {
			LOG_WRN("Factory param size mismatch: %u != %u",
				(unsigned int)len, (unsigned int)sizeof(loaded));
			return -EINVAL;
		}

		rc = read_cb(cb_arg, &loaded, sizeof(loaded));
		if (rc < 0) {
			return (int)rc;
		}

		if (loaded.magic != CZ_FACTORY_MAGIC ||
		    loaded.version != CZ_FACTORY_VERSION) {
			LOG_WRN("Invalid factory magic/version: 0x%08x v%u",
				loaded.magic, loaded.version);
			return -EINVAL;
		}

		k_mutex_lock(&s_storage_lock, K_FOREVER);
		s_factory = loaded;
		k_mutex_unlock(&s_storage_lock);

		LOG_INF("Loaded factory params (cal=%u pass=%u avg=%upx max=%upx)",
			loaded.touch_cal.valid, loaded.touch_cal.passed,
			loaded.touch_cal.avg_err_px, loaded.touch_cal.max_err_px);
		return 0;
	}

	return -ENOENT;
}

SETTINGS_STATIC_HANDLER_DEFINE(cz_factory, "cz", NULL, cz_settings_set, NULL, NULL);

static void cz_storage_save_work_handler(struct k_work *work)
{
	struct cz_factory_params snap;
	int ret;

	ARG_UNUSED(work);

	k_mutex_lock(&s_storage_lock, K_FOREVER);
	snap = s_factory;
	k_mutex_unlock(&s_storage_lock);

	ret = settings_save_one(CZ_FACTORY_KEY, &snap, sizeof(snap));
	if (ret < 0) {
		LOG_ERR("Failed to save %s to NVS: %d", CZ_FACTORY_KEY, ret);
	} else {
		LOG_INF("Saved %s (%u B) to Flash NVS",
			CZ_FACTORY_KEY, (unsigned int)sizeof(snap));
	}
}

static void cz_storage_clear_work_handler(struct k_work *work)
{
	int ret;

	ARG_UNUSED(work);

	ret = settings_delete(CZ_FACTORY_KEY);
	if (ret < 0 && ret != -ENOENT) {
		LOG_ERR("Failed to delete %s from NVS: %d", CZ_FACTORY_KEY, ret);
	} else {
		LOG_INF("Cleared %s from Flash NVS", CZ_FACTORY_KEY);
	}
}
#else
static void cz_storage_save_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);
}

static void cz_storage_clear_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);
}
#endif /* CONFIG_SETTINGS */

int cz_storage_svc_init(void)
{
	int ret;

	k_mutex_lock(&s_storage_lock, K_FOREVER);
	cz_factory_set_defaults(&s_factory);
	k_mutex_unlock(&s_storage_lock);

	k_work_init(&s_save_work, cz_storage_save_work_handler);
	k_work_init(&s_clear_work, cz_storage_clear_work_handler);

#ifdef CONFIG_SETTINGS
	ret = settings_subsys_init();
	if (ret < 0) {
		LOG_ERR("settings_subsys_init failed: %d", ret);
		return ret;
	}

	ret = settings_load_subtree("cz");
	if (ret < 0) {
		LOG_WRN("settings_load_subtree(cz) returned %d", ret);
	}
#else
	ARG_UNUSED(ret);
#endif

	LOG_INF("Storage service ready (touch_calibrated=%d)",
		cz_storage_is_touch_calibrated());
	return 0;
}

bool cz_storage_is_touch_calibrated(void)
{
	bool valid;

	k_mutex_lock(&s_storage_lock, K_FOREVER);
	valid = (s_factory.magic == CZ_FACTORY_MAGIC) &&
		(s_factory.touch_cal.valid != 0U);
	k_mutex_unlock(&s_storage_lock);
	return valid;
}

void cz_storage_get_factory_params(struct cz_factory_params *out)
{
	if (out == NULL) {
		return;
	}

	k_mutex_lock(&s_storage_lock, K_FOREVER);
	*out = s_factory;
	k_mutex_unlock(&s_storage_lock);
}

int cz_storage_save_touch_cal(const struct cz_touch_cal_data *cal)
{
	if (cal == NULL) {
		return -EINVAL;
	}

	k_mutex_lock(&s_storage_lock, K_FOREVER);
	s_factory.magic = CZ_FACTORY_MAGIC;
	s_factory.version = CZ_FACTORY_VERSION;
	s_factory.touch_cal = *cal;
	s_factory.touch_cal.valid = 1U;
	k_mutex_unlock(&s_storage_lock);

	(void)k_work_submit(&s_save_work);
	return 0;
}

int cz_storage_clear_factory_params(void)
{
	k_mutex_lock(&s_storage_lock, K_FOREVER);
	cz_factory_set_defaults(&s_factory);
	k_mutex_unlock(&s_storage_lock);

	(void)k_work_submit(&s_clear_work);
	return 0;
}
