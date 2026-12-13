/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ui_manager.h"

#include <string.h>
#include <lvgl.h>
#include <lvgl_zephyr.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "screens/scr_factory.h"
#include "pm_svc.h"
#include "storage_svc.h"
#include "watchfaces/wf_view.h"

LOG_MODULE_REGISTER(cz_ui, LOG_LEVEL_INF);

#define CZ_UI_POLL_MS   100U
#define CZ_ANIM_TIME_MS 220U

struct cz_page_slot {
	const struct cz_page_ops *ops;
	lv_obj_t *root;
};

struct cz_page_mgr {
	const struct cz_page_ops *registry[CZ_PAGE_COUNT];
	struct cz_page_slot stack[CZ_PAGE_STACK_MAX];
	uint32_t depth;
	struct cz_watch_state_msg last_state;
	bool has_state;
	atomic_t toggle_factory_req;
	lv_indev_read_cb_t orig_touch_read_cb;
	int32_t touch_q16[6];
	bool touch_xform_en;
};

static struct cz_page_mgr s_mgr;

void cz_ui_style_box(lv_obj_t *obj, uint32_t bg_hex, int32_t radius)
{
	lv_obj_set_style_bg_color(obj, lv_color_hex(bg_hex), LV_PART_MAIN);
	lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
	lv_obj_set_style_radius(obj, radius, LV_PART_MAIN);
	lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
	lv_obj_set_style_outline_width(obj, 0, LV_PART_MAIN);
	lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN);
	lv_obj_set_scrollable(obj, false);
	lv_obj_set_clickable(obj, false);
}

lv_obj_t *cz_ui_make_label(lv_obj_t *parent, const char *text,
			   const lv_font_t *font, uint32_t hex)
{
	lv_obj_t *lbl = lv_label_create(parent);

	lv_label_set_text(lbl, text);
	lv_obj_set_style_text_font(lbl, font, LV_PART_MAIN);
	lv_obj_set_style_text_color(lbl, lv_color_hex(hex), LV_PART_MAIN);
	return lbl;
}

void cz_ui_set_label_if_changed(lv_obj_t *label, const char *text)
{
	const char *cur;

	if (label == NULL || text == NULL) {
		return;
	}

	cur = lv_label_get_text(label);
	if (cur == NULL || strcmp(cur, text) != 0) {
		lv_label_set_text(label, text);
	}
}

static void cz_dispatch_state_to_top(void)
{
	struct cz_page_slot *top;

	if (s_mgr.depth == 0U || !s_mgr.has_state) {
		return;
	}

	top = &s_mgr.stack[s_mgr.depth - 1U];
	if (top->ops != NULL && top->ops->on_state_update != NULL && top->root != NULL) {
		top->ops->on_state_update(top->root, &s_mgr.last_state);
	}
}

int cz_ui_page_register(const struct cz_page_ops *ops)
{
	if (ops == NULL || ops->id >= CZ_PAGE_COUNT || ops->on_create == NULL) {
		return -EINVAL;
	}

	s_mgr.registry[ops->id] = ops;
	return 0;
}

int cz_ui_page_push(enum cz_page_id id, void *param)
{
	const struct cz_page_ops *ops;
	lv_obj_t *new_scr;

	if (id >= CZ_PAGE_COUNT || s_mgr.registry[id] == NULL) {
		return -ENOENT;
	}
	if (s_mgr.depth >= CZ_PAGE_STACK_MAX) {
		LOG_WRN("Page stack full (%u)", s_mgr.depth);
		return -ENOMEM;
	}

	ops = s_mgr.registry[id];
	if (s_mgr.depth > 0U) {
		struct cz_page_slot *cur = &s_mgr.stack[s_mgr.depth - 1U];

		if (cur->ops->on_leave != NULL) {
			cur->ops->on_leave(cur->root);
		}
	}

	new_scr = ops->on_create(param);
	if (new_scr == NULL) {
		return -ENOMEM;
	}

	s_mgr.stack[s_mgr.depth].ops = ops;
	s_mgr.stack[s_mgr.depth].root = new_scr;
	s_mgr.depth++;

	if (s_mgr.depth == 1U) {
		lv_screen_load(new_scr);
	} else {
		lv_screen_load_anim(new_scr, LV_SCR_LOAD_ANIM_MOVE_LEFT,
				    CZ_ANIM_TIME_MS, 0, false);
	}

	if (ops->on_enter != NULL) {
		ops->on_enter(new_scr);
	}
	cz_dispatch_state_to_top();

	LOG_INF("Page PUSH -> %s (depth=%u)", ops->name, s_mgr.depth);
	return 0;
}

int cz_ui_page_pop(void)
{
	struct cz_page_slot popped;
	struct cz_page_slot *prev;

	if (s_mgr.depth <= 1U) {
		return -EPERM;
	}

	popped = s_mgr.stack[s_mgr.depth - 1U];
	s_mgr.depth--;
	prev = &s_mgr.stack[s_mgr.depth - 1U];

	if (popped.ops->on_leave != NULL) {
		popped.ops->on_leave(popped.root);
	}
	if (popped.ops->on_destroy != NULL) {
		popped.ops->on_destroy(popped.root);
	}

	lv_screen_load_anim(prev->root, LV_SCR_LOAD_ANIM_MOVE_RIGHT,
			    CZ_ANIM_TIME_MS, 0, true);

	if (prev->ops->on_enter != NULL) {
		prev->ops->on_enter(prev->root);
	}
	cz_dispatch_state_to_top();

	LOG_INF("Page POP -> %s (depth=%u)", prev->ops->name, s_mgr.depth);
	return 0;
}

int cz_ui_page_replace(enum cz_page_id id, void *param)
{
	const struct cz_page_ops *ops;
	struct cz_page_slot old_top;
	lv_obj_t *new_scr;

	if (id >= CZ_PAGE_COUNT || s_mgr.registry[id] == NULL) {
		return -ENOENT;
	}
	if (s_mgr.depth == 0U) {
		return cz_ui_page_push(id, param);
	}

	ops = s_mgr.registry[id];
	old_top = s_mgr.stack[s_mgr.depth - 1U];

	if (old_top.ops->on_leave != NULL) {
		old_top.ops->on_leave(old_top.root);
	}
	if (old_top.ops->on_destroy != NULL) {
		old_top.ops->on_destroy(old_top.root);
	}

	new_scr = ops->on_create(param);
	if (new_scr == NULL) {
		return -ENOMEM;
	}

	s_mgr.stack[s_mgr.depth - 1U].ops = ops;
	s_mgr.stack[s_mgr.depth - 1U].root = new_scr;

	lv_screen_load_anim(new_scr, LV_SCR_LOAD_ANIM_FADE_IN, 180U, 0, true);

	if (ops->on_enter != NULL) {
		ops->on_enter(new_scr);
	}
	cz_dispatch_state_to_top();
	cz_pm_notify_activity();

	LOG_INF("Page REPLACE -> %s (depth=%u)", ops->name, s_mgr.depth);
	return 0;
}

int cz_ui_page_pop_to_root(void)
{
	struct cz_page_slot old_top;
	struct cz_page_slot *root;

	if (s_mgr.depth <= 1U) {
		return 0;
	}

	old_top = s_mgr.stack[s_mgr.depth - 1U];
	if (old_top.ops->on_leave != NULL) {
		old_top.ops->on_leave(old_top.root);
	}
	if (old_top.ops->on_destroy != NULL) {
		old_top.ops->on_destroy(old_top.root);
	}

	for (uint32_t i = s_mgr.depth - 1U; i > 1U; i--) {
		struct cz_page_slot *mid = &s_mgr.stack[i - 1U];

		if (mid->ops->on_destroy != NULL) {
			mid->ops->on_destroy(mid->root);
		}
		if (mid->root != NULL) {
			lv_obj_delete(mid->root);
		}
	}

	s_mgr.depth = 1U;
	root = &s_mgr.stack[0];
	lv_screen_load_anim(root->root, LV_SCR_LOAD_ANIM_MOVE_RIGHT,
			    CZ_ANIM_TIME_MS, 0, true);

	if (root->ops->on_enter != NULL) {
		root->ops->on_enter(root->root);
	}
	cz_dispatch_state_to_top();

	LOG_INF("Page POP_TO_ROOT -> %s (depth=1)", root->ops->name);
	return 0;
}

enum cz_page_id cz_ui_page_get_top(void)
{
	if (s_mgr.depth == 0U) {
		return CZ_PAGE_COUNT;
	}
	return s_mgr.stack[s_mgr.depth - 1U].ops->id;
}

uint32_t cz_ui_page_get_depth(void)
{
	return s_mgr.depth;
}

static void cz_ui_sync_timer_cb(lv_timer_t *timer)
{
	struct cz_watch_state_msg st;

	ARG_UNUSED(timer);

	if (atomic_cas(&s_mgr.toggle_factory_req, 1, 0)) {
		if (cz_ui_page_get_top() == CZ_PAGE_TOUCH_CAL &&
		    !cz_storage_is_touch_calibrated()) {
			/* Do not bypass mandatory first-boot calibration */
		} else if (cz_ui_page_get_top() == CZ_PAGE_FACTORY_MENU) {
			(void)cz_ui_page_pop();
		} else {
			(void)cz_ui_page_push(CZ_PAGE_FACTORY_MENU, NULL);
		}
	}

	if (zbus_chan_read(&cz_watch_state_chan, &st, K_NO_WAIT) != 0) {
		return;
	}

	if (!s_mgr.has_state || memcmp(&st, &s_mgr.last_state, sizeof(st)) != 0) {
		s_mgr.last_state = st;
		s_mgr.has_state = true;
		cz_dispatch_state_to_top();
	}
}

static void cz_ui_touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
	if (s_mgr.orig_touch_read_cb == NULL) {
		return;
	}

	s_mgr.orig_touch_read_cb(indev, data);
	if (!s_mgr.touch_xform_en) {
		return;
	}

	int32_t rx = data->point.x;
	int32_t ry = data->point.y;
	int32_t cx = (int32_t)(((int64_t)s_mgr.touch_q16[0] * rx +
				(int64_t)s_mgr.touch_q16[1] * ry +
				(int64_t)s_mgr.touch_q16[2] + 32768LL) >> 16);
	int32_t cy = (int32_t)(((int64_t)s_mgr.touch_q16[3] * rx +
				(int64_t)s_mgr.touch_q16[4] * ry +
				(int64_t)s_mgr.touch_q16[5] + 32768LL) >> 16);

	data->point.x = CLAMP(cx, 0, (int32_t)CZ_SCREEN_W - 1);
	data->point.y = CLAMP(cy, 0, (int32_t)CZ_SCREEN_H - 1);
}

static void cz_ui_install_touch_hook(void)
{
	lv_indev_t *indev = lv_indev_get_next(NULL);

	while (indev != NULL) {
		if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
			s_mgr.orig_touch_read_cb = lv_indev_get_read_cb(indev);
			lv_indev_set_read_cb(indev, cz_ui_touch_read_cb);
			LOG_INF("Touch affine hook installed");
			return;
		}
		indev = lv_indev_get_next(indev);
	}
	LOG_WRN("No LV_INDEV_TYPE_POINTER found for touch hook");
}

void cz_ui_set_touch_transform(const int32_t q16[6], bool enable)
{
	if (q16 != NULL) {
		memcpy(s_mgr.touch_q16, q16, sizeof(s_mgr.touch_q16));
	}
	s_mgr.touch_xform_en = enable && (q16 != NULL);
}

void cz_ui_reset_touch_transform(void)
{
	s_mgr.touch_xform_en = false;
}

void cz_ui_toggle_factory_menu(void)
{
	/* Defer LVGL page transitions to the 8KB lvgl_workqueue thread */
	(void)atomic_set(&s_mgr.toggle_factory_req, 1);
}

int cz_ui_init(void)
{
	int ret;

	memset(&s_mgr, 0, sizeof(s_mgr));

	lvgl_lock();

	cz_ui_install_touch_hook();

	(void)cz_ui_page_register(cz_wf_page_get_ops());
	(void)cz_ui_page_register(cz_wf_picker_page_get_ops());
	(void)cz_ui_page_register(cz_factory_menu_page_get_ops());
	(void)cz_ui_page_register(cz_touch_cal_page_get_ops());

	(void)zbus_chan_read(&cz_watch_state_chan, &s_mgr.last_state, K_NO_WAIT);
	s_mgr.has_state = true;

	if (cz_storage_is_touch_calibrated()) {
		struct cz_factory_params params;

		cz_storage_get_factory_params(&params);
		cz_ui_set_touch_transform(params.touch_cal.affine_q16, true);
		ret = cz_ui_page_push(CZ_PAGE_WATCHFACE, NULL);
	} else {
		LOG_INF("Factory touch cal missing -> entering mandatory 9-pt cal");
		ret = cz_ui_page_push(CZ_PAGE_TOUCH_CAL,
				      (void *)(uintptr_t)CZ_TOUCH_CAL_MANDATORY);
	}

	(void)lv_timer_create(cz_ui_sync_timer_cb, CZ_UI_POLL_MS, NULL);

	lvgl_unlock();

	LOG_INF("ChronoZ UI Page Stack initialized (ret=%d)", ret);
	return ret;
}
