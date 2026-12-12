/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "wf_view.h"

#include <stdio.h>
#include <string.h>
#include <lvgl.h>
#include <zephyr/sys/util.h>

#include "fonts/cz_fonts.h"

#define CZ_WF_COUNT 3U

struct cz_wave_shape {
	int32_t x;
	int32_t y;
	int32_t w;
	int32_t h;
	int32_t radius;
	uint32_t hex;
};

struct cz_wf_state {
	lv_obj_t *tileview;
	lv_obj_t *tiles[CZ_WF_COUNT];
	lv_obj_t *wave_time;
	lv_obj_t *wave_date;
	lv_obj_t *mod_status;
	lv_obj_t *mod_time;
	lv_obj_t *mod_date;
	lv_obj_t *mod_steps;
	lv_obj_t *mod_steps_sub;
	lv_obj_t *mod_bat;
	lv_obj_t *mod_bat_sub;
	lv_obj_t *mod_temp;
	lv_obj_t *mod_alarm;
	lv_obj_t *aod_date;
	lv_obj_t *aod_time;
	lv_obj_t *aod_footer;
};

struct cz_picker_state {
	lv_obj_t *tileview;
	lv_obj_t *tiles[CZ_WF_COUNT];
	lv_obj_t *dots[CZ_WF_COUNT];
};

static struct cz_wf_state s_wf;
static struct cz_picker_state s_picker;
static uint32_t s_active_wf_idx;

static const char *const s_wday_zh[7] = {
	"周日", "周一", "周二", "周三", "周四", "周五", "周六",
};

static void cz_wf_long_press_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	(void)cz_ui_page_push(CZ_PAGE_WF_PICKER, NULL);
}

static void cz_wf_tile_changed_cb(lv_event_t *e)
{
	lv_obj_t *active = lv_tileview_get_tile_active(s_wf.tileview);

	ARG_UNUSED(e);
	for (uint32_t i = 0; i < CZ_WF_COUNT; i++) {
		if (active == s_wf.tiles[i]) {
			s_active_wf_idx = i;
			break;
		}
	}
}

static void cz_wf_wave_build(lv_obj_t *parent)
{
	static const struct cz_wave_shape waves[] = {
		{ -70, 215, 480, 340, 160, 0xFFFFFFU },
		{ -80, 228, 480, 340, 160, 0xFA7805U },
		{ -115, 285, 380, 280, 130, 0xFFFFFFU },
		{ -125, 298, 375, 270, 130, 0xF2F2F2U },
		{ -45, 375, 220, 150, 75, 0xB8B5ADU },
	};

	cz_ui_style_box(parent, 0x0A364FU, 0);
	lv_obj_set_clickable(parent, true);
	lv_obj_add_event_cb(parent, cz_wf_long_press_cb, LV_EVENT_LONG_PRESSED, NULL);

	for (size_t i = 0; i < ARRAY_SIZE(waves); i++) {
		lv_obj_t *shape = lv_obj_create(parent);

		cz_ui_style_box(shape, waves[i].hex, waves[i].radius);
		lv_obj_set_pos(shape, waves[i].x, waves[i].y);
		lv_obj_set_size(shape, waves[i].w, waves[i].h);
	}

	s_wf.wave_time = cz_ui_make_label(parent, "10:08", &cz_font_num_80, 0xFFFFFFU);
	lv_obj_align(s_wf.wave_time, LV_ALIGN_TOP_RIGHT, -38, 48);

	s_wf.wave_date = cz_ui_make_label(parent, "周三  20", &cz_font_zh_28, 0xF2F2F2U);
	lv_obj_align(s_wf.wave_date, LV_ALIGN_TOP_RIGHT, -42, 134);
}

static void cz_make_mod_card(lv_obj_t *parent, int32_t x, int32_t y,
			     const char *title, uint32_t title_hex,
			     const char *val_init, const char *sub_init,
			     lv_obj_t **out_val, lv_obj_t **out_sub)
{
	lv_obj_t *card = lv_obj_create(parent);
	lv_obj_t *t_lbl;
	lv_obj_t *v_lbl;
	lv_obj_t *s_lbl;

	cz_ui_style_box(card, 0x1C1C1FU, 24);
	lv_obj_set_pos(card, x, y);
	lv_obj_set_size(card, 154, 102);

	t_lbl = cz_ui_make_label(card, title, &cz_font_zh_16, title_hex);
	lv_obj_set_pos(t_lbl, 16, 14);

	v_lbl = cz_ui_make_label(card, val_init, &cz_font_num_28, 0xFFFFFFU);
	lv_obj_set_pos(v_lbl, 16, 40);

	s_lbl = cz_ui_make_label(card, sub_init, &cz_font_zh_16, 0x9E9EA6U);
	lv_obj_set_pos(s_lbl, 16, 72);

	if (out_val != NULL) {
		*out_val = v_lbl;
	}
	if (out_sub != NULL) {
		*out_sub = s_lbl;
	}
}

static void cz_wf_modular_build(lv_obj_t *parent)
{
	lv_obj_t *brand;

	cz_ui_style_box(parent, 0x000000U, 0);
	lv_obj_set_clickable(parent, true);
	lv_obj_add_event_cb(parent, cz_wf_long_press_cb, LV_EVENT_LONG_PRESSED, NULL);

	brand = cz_ui_make_label(parent, "CHRONOZ", &cz_font_zh_16, 0x00E0E5U);
	lv_obj_set_pos(brand, 28, 24);

	s_wf.mod_status = cz_ui_make_label(parent, "BLE · 86%", &cz_font_zh_16, 0x9E9EA6U);
	lv_obj_align(s_wf.mod_status, LV_ALIGN_TOP_RIGHT, -28, 24);

	s_wf.mod_time = cz_ui_make_label(parent, "10:08", &cz_font_num_80, 0xFFFFFFU);
	lv_obj_set_pos(s_wf.mod_time, 26, 54);

	s_wf.mod_date = cz_ui_make_label(parent, "05月20日  周三", &cz_font_zh_16, 0x9E9EA6U);
	lv_obj_set_pos(s_wf.mod_date, 28, 146);

	cz_make_mod_card(parent, 24, 194, "步数", 0x29D170U,
			 "6,420", "目标 80%", &s_wf.mod_steps, &s_wf.mod_steps_sub);
	cz_make_mod_card(parent, 190, 194, "电量", 0x3B8FFAU,
			 "86%", "预计 4 天", &s_wf.mod_bat, &s_wf.mod_bat_sub);
	cz_make_mod_card(parent, 24, 308, "天气", 0x00E0E5U,
			 "24°", "晴 · 空气优", &s_wf.mod_temp, NULL);
	cz_make_mod_card(parent, 190, 308, "闹钟", 0xFA7805U,
			 "07:30", "工作日", &s_wf.mod_alarm, NULL);
}

static void cz_wf_aod_build(lv_obj_t *parent)
{
	cz_ui_style_box(parent, 0x000000U, 0);
	lv_obj_set_clickable(parent, true);
	lv_obj_add_event_cb(parent, cz_wf_long_press_cb, LV_EVENT_LONG_PRESSED, NULL);

	s_wf.aod_date = cz_ui_make_label(parent, "05/20  周三", &cz_font_zh_16, 0xD9D9D9U);
	lv_obj_align(s_wf.aod_date, LV_ALIGN_TOP_MID, 0, 96);

	s_wf.aod_time = cz_ui_make_label(parent, "10:08", &cz_font_num_92_light, 0xFFFFFFU);
	lv_obj_align(s_wf.aod_time, LV_ALIGN_TOP_MID, 0, 160);

	s_wf.aod_footer = cz_ui_make_label(parent, "86%  ·  6,420 步",
					   &cz_font_zh_16, 0x7A7373U);
	lv_obj_align(s_wf.aod_footer, LV_ALIGN_TOP_MID, 0, 310);
}

static lv_obj_t *cz_wf_on_create(void *param)
{
	lv_obj_t *scr = lv_obj_create(NULL);

	ARG_UNUSED(param);
	memset(&s_wf, 0, sizeof(s_wf));
	cz_ui_style_box(scr, 0x000000U, 0);

	s_wf.tileview = lv_tileview_create(scr);
	lv_obj_set_size(s_wf.tileview, CZ_SCREEN_W, CZ_SCREEN_H);
	lv_obj_set_pos(s_wf.tileview, 0, 0);
	lv_obj_set_style_bg_color(s_wf.tileview, lv_color_hex(0x000000U), LV_PART_MAIN);
	lv_obj_set_style_bg_opa(s_wf.tileview, LV_OPA_COVER, LV_PART_MAIN);
	lv_obj_set_scrollbar_mode(s_wf.tileview, LV_SCROLLBAR_MODE_OFF);
	lv_obj_add_event_cb(s_wf.tileview, cz_wf_tile_changed_cb,
			    LV_EVENT_VALUE_CHANGED, NULL);

	for (uint32_t i = 0; i < CZ_WF_COUNT; i++) {
		s_wf.tiles[i] = lv_tileview_add_tile(s_wf.tileview, i, 0, LV_DIR_HOR);
		lv_obj_set_size(s_wf.tiles[i], CZ_SCREEN_W, CZ_SCREEN_H);
	}

	cz_wf_wave_build(s_wf.tiles[0]);
	cz_wf_modular_build(s_wf.tiles[1]);
	cz_wf_aod_build(s_wf.tiles[2]);

	return scr;
}

static void cz_wf_on_enter(lv_obj_t *root)
{
	ARG_UNUSED(root);
	if (s_wf.tileview != NULL) {
		lv_tileview_set_tile_by_index(s_wf.tileview, s_active_wf_idx, 0, LV_ANIM_OFF);
	}
}

static void cz_wf_on_state_update(lv_obj_t *root, const struct cz_watch_state_msg *st)
{
	char buf[40];
	const char *wday = s_wday_zh[st->wday % 7U];
	uint32_t est_days = MAX(1U, (st->battery_pct + 19U) / 20U);

	ARG_UNUSED(root);
	snprintf(buf, sizeof(buf), "%02u:%02u", st->hour, st->min);
	cz_ui_set_label_if_changed(s_wf.wave_time, buf);
	cz_ui_set_label_if_changed(s_wf.mod_time, buf);
	cz_ui_set_label_if_changed(s_wf.aod_time, buf);

	snprintf(buf, sizeof(buf), "%s  %u", wday, st->day);
	cz_ui_set_label_if_changed(s_wf.wave_date, buf);

	snprintf(buf, sizeof(buf), "%02u月%02u日  %s", st->month, st->day, wday);
	cz_ui_set_label_if_changed(s_wf.mod_date, buf);

	snprintf(buf, sizeof(buf), "%02u/%02u  %s", st->month, st->day, wday);
	cz_ui_set_label_if_changed(s_wf.aod_date, buf);

	snprintf(buf, sizeof(buf), "%s · %u%%",
		 st->ble_connected ? "BLE" : "OFF", st->battery_pct);
	cz_ui_set_label_if_changed(s_wf.mod_status, buf);

	snprintf(buf, sizeof(buf), "%u,%03u", st->steps / 1000U, st->steps % 1000U);
	cz_ui_set_label_if_changed(s_wf.mod_steps, buf);

	snprintf(buf, sizeof(buf), "目标 %u%%", st->step_goal_pct);
	cz_ui_set_label_if_changed(s_wf.mod_steps_sub, buf);

	snprintf(buf, sizeof(buf), "%u%%", st->battery_pct);
	cz_ui_set_label_if_changed(s_wf.mod_bat, buf);

	if (st->battery_present) {
		snprintf(buf, sizeof(buf), "预计 %u 天", est_days);
	} else {
		snprintf(buf, sizeof(buf), "USB %u.%02uV",
			 st->battery_mv / 1000U, (st->battery_mv % 1000U) / 10U);
	}
	cz_ui_set_label_if_changed(s_wf.mod_bat_sub, buf);

	snprintf(buf, sizeof(buf), "%d°", st->temp_c);
	cz_ui_set_label_if_changed(s_wf.mod_temp, buf);

	snprintf(buf, sizeof(buf), "%02u:%02u", st->alarm_hour, st->alarm_min);
	cz_ui_set_label_if_changed(s_wf.mod_alarm, buf);

	snprintf(buf, sizeof(buf), "%u%%  ·  %u,%03u 步",
		 st->battery_pct, st->steps / 1000U, st->steps % 1000U);
	cz_ui_set_label_if_changed(s_wf.aod_footer, buf);
}

/* ==================== 04 Watchface Preview Picker (with bottom 3 dots) ==================== */

static void cz_picker_update_dots(uint32_t idx)
{
	for (uint32_t i = 0; i < CZ_WF_COUNT; i++) {
		uint32_t hex = (i == idx) ? 0xFFFFFFU : 0x595959U;

		lv_obj_set_style_bg_color(s_picker.dots[i], lv_color_hex(hex), LV_PART_MAIN);
	}
}

static void cz_picker_tile_cb(lv_event_t *e)
{
	lv_obj_t *active = lv_tileview_get_tile_active(s_picker.tileview);

	ARG_UNUSED(e);
	for (uint32_t i = 0; i < CZ_WF_COUNT; i++) {
		if (active == s_picker.tiles[i]) {
			cz_picker_update_dots(i);
			break;
		}
	}
}

static void cz_picker_select_cb(lv_event_t *e)
{
	uint32_t idx = (uint32_t)(uintptr_t)lv_event_get_user_data(e);

	if (idx < CZ_WF_COUNT) {
		s_active_wf_idx = idx;
	}
	(void)cz_ui_page_pop();
}

static lv_obj_t *cz_picker_make_card(lv_obj_t *tile, uint32_t idx, uint32_t bg_hex)
{
	lv_obj_t *card = lv_obj_create(tile);

	cz_ui_style_box(card, bg_hex, 46);
	lv_obj_set_size(card, 256, 312);
	lv_obj_align(card, LV_ALIGN_CENTER, 0, 0);
	lv_obj_set_style_border_width(card, 2, LV_PART_MAIN);
	lv_obj_set_style_border_color(card, lv_color_hex(0x4D4D52U), LV_PART_MAIN);
	lv_obj_set_clickable(card, true);
	lv_obj_add_event_cb(card, cz_picker_select_cb, LV_EVENT_CLICKED,
			    (void *)(uintptr_t)idx);
	return card;
}

static void cz_picker_build_cards(void)
{
	static const struct cz_wave_shape mini_waves[] = {
		{ -45, 148, 330, 230, 110, 0xFFFFFFU },
		{ -52, 158, 330, 230, 110, 0xFA7805U },
		{ -85, 208, 260, 190, 90, 0xF2F2F2U },
	};
	static const uint32_t card_colors[4] = {
		0x29D170U, 0x3B8FFAU, 0x00E0E5U, 0xFA7805U,
	};
	lv_obj_t *c0 = cz_picker_make_card(s_picker.tiles[0], 0U, 0x0A364FU);
	lv_obj_t *c1 = cz_picker_make_card(s_picker.tiles[1], 1U, 0x0A0A0CU);
	lv_obj_t *c2 = cz_picker_make_card(s_picker.tiles[2], 2U, 0x050507U);
	lv_obj_t *lbl;

	/* Preview 0: Wave */
	for (size_t i = 0; i < ARRAY_SIZE(mini_waves); i++) {
		lv_obj_t *w = lv_obj_create(c0);

		cz_ui_style_box(w, mini_waves[i].hex, mini_waves[i].radius);
		lv_obj_set_pos(w, mini_waves[i].x, mini_waves[i].y);
		lv_obj_set_size(w, mini_waves[i].w, mini_waves[i].h);
	}
	lbl = cz_ui_make_label(c0, "10:08", &cz_font_num_28, 0xFFFFFFU);
	lv_obj_align(lbl, LV_ALIGN_TOP_RIGHT, -24, 34);
	lbl = cz_ui_make_label(c0, "周三 20", &cz_font_zh_16, 0xF2F2F2U);
	lv_obj_align(lbl, LV_ALIGN_TOP_RIGHT, -24, 72);

	/* Preview 1: Modular */
	lbl = cz_ui_make_label(c1, "CHRONOZ", &cz_font_zh_16, 0x00E0E5U);
	lv_obj_set_pos(lbl, 22, 20);
	lbl = cz_ui_make_label(c1, "10:08", &cz_font_num_28, 0xFFFFFFU);
	lv_obj_set_pos(lbl, 22, 48);
	for (int i = 0; i < 4; i++) {
		lv_obj_t *mc = lv_obj_create(c1);
		lv_obj_t *bar = lv_obj_create(mc);

		cz_ui_style_box(mc, 0x1C1C1FU, 14);
		lv_obj_set_size(mc, 98, 66);
		lv_obj_set_pos(mc, 22 + (i % 2) * 110, 128 + (i / 2) * 76);

		cz_ui_style_box(bar, card_colors[i], 3);
		lv_obj_set_size(bar, 32, 6);
		lv_obj_set_pos(bar, 12, 12);
	}

	/* Preview 2: AOD */
	lbl = cz_ui_make_label(c2, "05/20 周三", &cz_font_zh_16, 0xD9D9D9U);
	lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 74);
	lbl = cz_ui_make_label(c2, "10:08", &cz_font_num_28, 0xFFFFFFU);
	lv_obj_align(lbl, LV_ALIGN_CENTER, 0, 0);
	lbl = cz_ui_make_label(c2, "86% · 6,420", &cz_font_zh_16, 0x7A7373U);
	lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -64);
}

static lv_obj_t *cz_picker_on_create(void *param)
{
	lv_obj_t *scr = lv_obj_create(NULL);
	lv_obj_t *dots_row;

	ARG_UNUSED(param);
	memset(&s_picker, 0, sizeof(s_picker));
	cz_ui_style_box(scr, 0x000000U, 0);

	s_picker.tileview = lv_tileview_create(scr);
	lv_obj_set_size(s_picker.tileview, CZ_SCREEN_W, 336);
	lv_obj_set_pos(s_picker.tileview, 0, 52);
	lv_obj_set_style_bg_color(s_picker.tileview, lv_color_hex(0x000000U), LV_PART_MAIN);
	lv_obj_set_style_bg_opa(s_picker.tileview, LV_OPA_COVER, LV_PART_MAIN);
	lv_obj_set_scrollbar_mode(s_picker.tileview, LV_SCROLLBAR_MODE_OFF);
	lv_obj_add_event_cb(s_picker.tileview, cz_picker_tile_cb,
			    LV_EVENT_VALUE_CHANGED, NULL);

	for (uint32_t i = 0; i < CZ_WF_COUNT; i++) {
		s_picker.tiles[i] = lv_tileview_add_tile(s_picker.tileview, i, 0, LV_DIR_HOR);
		lv_obj_set_size(s_picker.tiles[i], CZ_SCREEN_W, 336);
		cz_ui_style_box(s_picker.tiles[i], 0x000000U, 0);
	}

	cz_picker_build_cards();

	/* Bottom 3 pagination dots — ONLY displayed on the preview picker page */
	dots_row = lv_obj_create(scr);
	lv_obj_set_size(dots_row, 74, 14);
	lv_obj_align(dots_row, LV_ALIGN_TOP_MID, 0, 406);
	lv_obj_set_style_bg_opa(dots_row, LV_OPA_TRANSP, LV_PART_MAIN);
	lv_obj_set_style_border_width(dots_row, 0, LV_PART_MAIN);
	lv_obj_set_style_pad_all(dots_row, 0, LV_PART_MAIN);
	lv_obj_set_scrollable(dots_row, false);
	lv_obj_set_clickable(dots_row, false);

	for (uint32_t i = 0; i < CZ_WF_COUNT; i++) {
		s_picker.dots[i] = lv_obj_create(dots_row);
		cz_ui_style_box(s_picker.dots[i], 0x595959U, 5);
		lv_obj_set_size(s_picker.dots[i], 10, 10);
		lv_obj_set_pos(s_picker.dots[i], 5 + (int32_t)(i * 27U), 2);
	}

	lv_tileview_set_tile_by_index(s_picker.tileview, s_active_wf_idx, 0, LV_ANIM_OFF);
	cz_picker_update_dots(s_active_wf_idx);

	return scr;
}

static void cz_picker_on_destroy(lv_obj_t *root)
{
	ARG_UNUSED(root);
	memset(&s_picker, 0, sizeof(s_picker));
}

static const struct cz_page_ops s_wf_page_ops = {
	.id = CZ_PAGE_WATCHFACE,
	.name = "watchface",
	.on_create = cz_wf_on_create,
	.on_enter = cz_wf_on_enter,
	.on_state_update = cz_wf_on_state_update,
};

static const struct cz_page_ops s_picker_page_ops = {
	.id = CZ_PAGE_WF_PICKER,
	.name = "wf_picker",
	.on_create = cz_picker_on_create,
	.on_destroy = cz_picker_on_destroy,
};

const struct cz_page_ops *cz_wf_page_get_ops(void)
{
	return &s_wf_page_ops;
}

const struct cz_page_ops *cz_wf_picker_page_get_ops(void)
{
	return &s_picker_page_ops;
}
