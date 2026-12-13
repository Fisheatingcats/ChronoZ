/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "scr_factory.h"

#include <stdio.h>
#include <string.h>
#include <lvgl.h>
#include <zephyr/sys/util.h>

#include "fonts/cz_fonts.h"
#include "pm_svc.h"
#include "storage_svc.h"

struct cz_factory_menu_ctx {
	lv_obj_t *cal_sub_lbl;
	lv_obj_t *hw_sub_lbl;
	lv_obj_t *clear_sub_lbl;
};

static struct cz_factory_menu_ctx s_fmenu;

static void cz_fmenu_back_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	(void)cz_ui_page_pop();
}

static void cz_fmenu_home_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	(void)cz_ui_page_pop_to_root();
}

static void cz_fmenu_open_cal_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	(void)cz_ui_page_push(CZ_PAGE_TOUCH_CAL,
			      (void *)(uintptr_t)CZ_TOUCH_CAL_MANUAL);
}

static void cz_fmenu_refresh_cal_badge(void)
{
	struct cz_factory_params params;
	char buf[48];

	if (s_fmenu.cal_sub_lbl == NULL) {
		return;
	}

	cz_storage_get_factory_params(&params);
	if (params.touch_cal.valid == 0U) {
		cz_ui_set_label_if_changed(s_fmenu.cal_sub_lbl, "点击开始 9点坐标校准");
	} else {
		snprintf(buf, sizeof(buf), "%s · 平均 %upx / 最大 %upx",
			 params.touch_cal.passed ? "已保存" : "偏差大",
			 params.touch_cal.avg_err_px,
			 params.touch_cal.max_err_px);
		cz_ui_set_label_if_changed(s_fmenu.cal_sub_lbl, buf);
	}
}

static void cz_fmenu_clear_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	(void)cz_storage_clear_factory_params();
	cz_fmenu_refresh_cal_badge();
	cz_ui_set_label_if_changed(s_fmenu.clear_sub_lbl, "已清除 · 重启将强制校准");
}

static lv_obj_t *cz_fmenu_make_btn(lv_obj_t *parent, const char *text,
				   uint32_t text_hex, lv_event_cb_t cb)
{
	lv_obj_t *btn = lv_button_create(parent);
	lv_obj_t *lbl;

	lv_obj_set_size(btn, 76, 32);
	lv_obj_set_style_bg_color(btn, lv_color_hex(0x1C1C1FU), LV_PART_MAIN);
	lv_obj_set_style_radius(btn, 16, LV_PART_MAIN);
	lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN);
	lv_obj_set_style_pad_all(btn, 0, LV_PART_MAIN);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

	lbl = cz_ui_make_label(btn, text, &cz_font_zh_16, text_hex);
	lv_obj_center(lbl);
	return btn;
}

static lv_obj_t *cz_fmenu_make_card(lv_obj_t *parent, int32_t y,
				    const char *title, uint32_t title_hex,
				    const char *sub_init, lv_obj_t **out_sub,
				    lv_event_cb_t cb)
{
	lv_obj_t *card = lv_obj_create(parent);
	lv_obj_t *t_lbl;
	lv_obj_t *s_lbl;

	cz_ui_style_box(card, 0x1C1C1FU, 22);
	lv_obj_set_pos(card, 24, y);
	lv_obj_set_size(card, 320, 88);

	if (cb != NULL) {
		lv_obj_set_clickable(card, true);
		lv_obj_set_style_border_width(card, 1, LV_PART_MAIN);
		lv_obj_set_style_border_color(card, lv_color_hex(title_hex), LV_PART_MAIN);
		lv_obj_add_event_cb(card, cb, LV_EVENT_CLICKED, NULL);
	}

	t_lbl = cz_ui_make_label(card, title, &cz_font_zh_16, title_hex);
	lv_obj_set_pos(t_lbl, 20, 18);

	s_lbl = cz_ui_make_label(card, sub_init, &cz_font_zh_16, 0x9E9EA6U);
	lv_obj_set_pos(s_lbl, 20, 48);

	if (out_sub != NULL) {
		*out_sub = s_lbl;
	}
	return card;
}

static lv_obj_t *cz_fmenu_on_create(void *param)
{
	lv_obj_t *scr = lv_obj_create(NULL);
	lv_obj_t *back_btn;
	lv_obj_t *home_btn;
	lv_obj_t *title;

	ARG_UNUSED(param);
	memset(&s_fmenu, 0, sizeof(s_fmenu));
	cz_ui_style_box(scr, 0x000000U, 0);

	back_btn = cz_fmenu_make_btn(scr, "返回", 0xFFFFFFU, cz_fmenu_back_cb);
	lv_obj_set_pos(back_btn, 24, 24);

	title = cz_ui_make_label(scr, "出厂测试", &cz_font_zh_16, 0xFFFFFFU);
	lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 30);

	home_btn = cz_fmenu_make_btn(scr, "表盘", 0x00E0E5U, cz_fmenu_home_cb);
	lv_obj_align(home_btn, LV_ALIGN_TOP_RIGHT, -24, 24);

	(void)cz_fmenu_make_card(scr, 82, "1. 9点触摸校准", 0x00E0E5U,
				 "点击开始 9点坐标校准",
				 &s_fmenu.cal_sub_lbl, cz_fmenu_open_cal_cb);

	(void)cz_fmenu_make_card(scr, 186, "2. RTC · 电量 · CPU主频", 0x29D170U,
				 "10:08:00 · 86% · 240MHz",
				 &s_fmenu.hw_sub_lbl, NULL);

	(void)cz_fmenu_make_card(scr, 290, "3. 清除出厂参数", 0xFA7805U,
				 "NVS 分区 · 点击清除校准",
				 &s_fmenu.clear_sub_lbl, cz_fmenu_clear_cb);

	return scr;
}

static void cz_fmenu_on_enter(lv_obj_t *root)
{
	ARG_UNUSED(root);
	cz_fmenu_refresh_cal_badge();
}

static void cz_fmenu_on_destroy(lv_obj_t *root)
{
	ARG_UNUSED(root);
	memset(&s_fmenu, 0, sizeof(s_fmenu));
}

static void cz_fmenu_on_state_update(lv_obj_t *root,
				     const struct cz_watch_state_msg *st)
{
	uint32_t mhz = (st->cpu_mhz != 0U) ? st->cpu_mhz : cz_pm_get_cpu_mhz();
	char buf[56];

	ARG_UNUSED(root);
	snprintf(buf, sizeof(buf), "%02u:%02u:%02u · %u%% %u.%02uV · %uMHz",
		 st->hour, st->min, st->sec, st->battery_pct,
		 st->battery_mv / 1000U, (st->battery_mv % 1000U) / 10U, mhz);
	cz_ui_set_label_if_changed(s_fmenu.hw_sub_lbl, buf);
}

static const struct cz_page_ops s_fmenu_ops = {
	.id = CZ_PAGE_FACTORY_MENU,
	.name = "factory_menu",
	.on_create = cz_fmenu_on_create,
	.on_enter = cz_fmenu_on_enter,
	.on_destroy = cz_fmenu_on_destroy,
	.on_state_update = cz_fmenu_on_state_update,
};

const struct cz_page_ops *cz_factory_menu_page_get_ops(void)
{
	return &s_fmenu_ops;
}
