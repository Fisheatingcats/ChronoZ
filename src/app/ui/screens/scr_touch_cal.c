/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include "scr_factory.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lvgl.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include "fonts/cz_fonts.h"
#include "storage_svc.h"

LOG_MODULE_REGISTER(cz_touch_cal, LOG_LEVEL_INF);

#define CZ_CAL_PASS_MAX_ERR_PX 24U
#define CZ_CAL_HIT_HALF_PX     25

struct cz_cal_pt {
	int16_t x;
	int16_t y;
};

/* 3x3 targets safely inset from the 368x448 r=72 rounded AMOLED corners */
static const struct cz_cal_pt s_targets[CZ_TOUCH_CAL_POINTS] = {
	{ 56, 64 },  { 184, 64 },  { 312, 64 },
	{ 56, 224 }, { 184, 224 }, { 312, 224 },
	{ 56, 384 }, { 184, 384 }, { 312, 384 },
};

struct cz_touch_cal_ctx {
	lv_obj_t *hit_layer;
	lv_obj_t *hit_zone;
	lv_obj_t *rings[CZ_TOUCH_CAL_POINTS];
	lv_obj_t *cross_h[CZ_TOUCH_CAL_POINTS];
	lv_obj_t *cross_v[CZ_TOUCH_CAL_POINTS];
	lv_obj_t *hit_dots[CZ_TOUCH_CAL_POINTS];
	lv_obj_t *hud_title;
	lv_obj_t *hud_coord;
	lv_obj_t *summary_box;
	lv_obj_t *summary_title;
	lv_obj_t *summary_detail;
	struct cz_touch_cal_point pass1_raw[CZ_TOUCH_CAL_POINTS];
	struct cz_touch_cal_point sampled[CZ_TOUCH_CAL_POINTS];
	double pass1_m[6];
	uint32_t step;
	uint8_t pass;
	bool mandatory;
};

static struct cz_touch_cal_ctx s_cal;

static int cz_cal_solve_3x3(double a[3][4], double out[3])
{
	for (int col = 0; col < 3; col++) {
		int piv = col;
		double max_v = fabs(a[col][col]);

		for (int row = col + 1; row < 3; row++) {
			double v = fabs(a[row][col]);

			if (v > max_v) {
				max_v = v;
				piv = row;
			}
		}
		if (max_v < 1e-3) {
			return -EINVAL;
		}
		if (piv != col) {
			for (int j = col; j < 4; j++) {
				double tmp = a[col][j];

				a[col][j] = a[piv][j];
				a[piv][j] = tmp;
			}
		}
		for (int row = col + 1; row < 3; row++) {
			double f = a[row][col] / a[col][col];

			for (int j = col; j < 4; j++) {
				a[row][j] -= f * a[col][j];
			}
		}
	}

	for (int i = 2; i >= 0; i--) {
		double s = a[i][3];

		for (int j = i + 1; j < 3; j++) {
			s -= a[i][j] * out[j];
		}
		out[i] = s / a[i][i];
	}
	return 0;
}

static int cz_cal_solve_affine(const struct cz_touch_cal_point *src,
			       const struct cz_cal_pt *dst, double m[6])
{
	double mat_x[3][4] = { 0 };
	double mat_y[3][4] = { 0 };
	double sol[3] = { 0 };

	for (uint32_t i = 0; i < CZ_TOUCH_CAL_POINTS; i++) {
		double sx = (double)src[i].raw_x;
		double sy = (double)src[i].raw_y;
		double tx = (double)dst[i].x;
		double ty = (double)dst[i].y;
		double row[3] = { sx, sy, 1.0 };

		for (int r = 0; r < 3; r++) {
			for (int c = 0; c < 3; c++) {
				mat_x[r][c] += row[r] * row[c];
				mat_y[r][c] += row[r] * row[c];
			}
			mat_x[r][3] += row[r] * tx;
			mat_y[r][3] += row[r] * ty;
		}
	}

	if (cz_cal_solve_3x3(mat_x, sol) != 0) {
		return -EINVAL;
	}
	m[0] = sol[0];
	m[1] = sol[1];
	m[2] = sol[2];

	if (cz_cal_solve_3x3(mat_y, sol) != 0) {
		return -EINVAL;
	}
	m[3] = sol[0];
	m[4] = sol[1];
	m[5] = sol[2];
	return 0;
}

static void cz_cal_m_to_q16(const double m[6], int32_t q16[6])
{
	for (int i = 0; i < 6; i++) {
		q16[i] = (int32_t)llround(m[i] * 65536.0);
	}
}

static void cz_cal_style_target(uint32_t idx, uint32_t color_hex, bool show_cross)
{
	lv_obj_set_style_border_color(s_cal.rings[idx], lv_color_hex(color_hex), LV_PART_MAIN);
	lv_obj_set_style_bg_color(s_cal.cross_h[idx], lv_color_hex(color_hex), LV_PART_MAIN);
	lv_obj_set_style_bg_color(s_cal.cross_v[idx], lv_color_hex(color_hex), LV_PART_MAIN);

	lv_obj_set_hidden(s_cal.cross_h[idx], !show_cross);
	lv_obj_set_hidden(s_cal.cross_v[idx], !show_cross);
}

static void cz_cal_update_visuals(void)
{
	char buf[48];

	for (uint32_t i = 0; i < CZ_TOUCH_CAL_POINTS; i++) {
		if (i < s_cal.step) {
			cz_cal_style_target(i, 0x29D170U, false);
		} else if (i == s_cal.step) {
			cz_cal_style_target(i, 0x00E0E5U, true);
		} else {
			cz_cal_style_target(i, 0x3A3A40U, false);
		}
	}

	if (s_cal.step < CZ_TOUCH_CAL_POINTS) {
		if (s_cal.pass == 2U) {
			lv_obj_set_pos(s_cal.hit_zone,
				       s_targets[s_cal.step].x - CZ_CAL_HIT_HALF_PX,
				       s_targets[s_cal.step].y - CZ_CAL_HIT_HALF_PX);
			lv_obj_set_hidden(s_cal.hit_zone, false);
			snprintf(buf, sizeof(buf), "第2次校准·精度校验 (%u/9)",
				 s_cal.step + 1U);
		} else {
			lv_obj_set_hidden(s_cal.hit_zone, true);
			snprintf(buf, sizeof(buf), "第1次校准·对齐方向 (%u/9)",
				 s_cal.step + 1U);
		}
		cz_ui_set_label_if_changed(s_cal.hud_title, buf);
		/* Placed in the empty band [116..162] between row 0 (y=64) and row 1 (y=224) */
		lv_obj_align(s_cal.hud_title, LV_ALIGN_TOP_MID, 0, 116);
		lv_obj_align(s_cal.hud_coord, LV_ALIGN_TOP_MID, 0, 142);
		lv_obj_set_hidden(s_cal.summary_box, true);
	} else {
		lv_obj_set_hidden(s_cal.hit_zone, true);
	}
}

static void cz_cal_finish(void)
{
	struct cz_touch_cal_data cal_data;
	double m2[6];
	double m_final[6];
	int32_t sum_dx = 0;
	int32_t sum_dy = 0;
	uint32_t sum_err = 0U;
	uint32_t max_err = 0U;
	char buf[80];

	memset(&cal_data, 0, sizeof(cal_data));

	for (uint32_t i = 0; i < CZ_TOUCH_CAL_POINTS; i++) {
		int32_t dx = (int32_t)s_cal.sampled[i].raw_x - s_targets[i].x;
		int32_t dy = (int32_t)s_cal.sampled[i].raw_y - s_targets[i].y;
		uint32_t err = (uint32_t)(abs(dx) + abs(dy));

		cal_data.pts[i] = s_cal.pass1_raw[i];
		sum_dx += dx;
		sum_dy += dy;
		sum_err += err;
		if (err > max_err) {
			max_err = err;
		}
	}

	if (cz_cal_solve_affine(s_cal.sampled, s_targets, m2) == 0) {
		const double *p1 = s_cal.pass1_m;

		m_final[0] = m2[0] * p1[0] + m2[1] * p1[3];
		m_final[1] = m2[0] * p1[1] + m2[1] * p1[4];
		m_final[2] = m2[0] * p1[2] + m2[1] * p1[5] + m2[2];
		m_final[3] = m2[3] * p1[0] + m2[4] * p1[3];
		m_final[4] = m2[3] * p1[1] + m2[4] * p1[4];
		m_final[5] = m2[3] * p1[2] + m2[4] * p1[5] + m2[5];
	} else {
		memcpy(m_final, s_cal.pass1_m, sizeof(m_final));
	}

	cz_cal_m_to_q16(m_final, cal_data.affine_q16);
	cz_ui_set_touch_transform(cal_data.affine_q16, true);

	cal_data.valid = 1U;
	cal_data.avg_err_px = (uint16_t)(sum_err / CZ_TOUCH_CAL_POINTS);
	cal_data.max_err_px = (uint16_t)max_err;
	cal_data.bias_x = (int16_t)(sum_dx / (int32_t)CZ_TOUCH_CAL_POINTS);
	cal_data.bias_y = (int16_t)(sum_dy / (int32_t)CZ_TOUCH_CAL_POINTS);
	cal_data.passed = (max_err <= CZ_CAL_PASS_MAX_ERR_PX) ? 1U : 0U;

	(void)cz_storage_save_touch_cal(&cal_data);

	LOG_INF("2-pass 9-pt cal saved: pass=%u avg=%upx max=%upx bias=(%d,%d)",
		cal_data.passed, cal_data.avg_err_px,
		cal_data.max_err_px, cal_data.bias_x, cal_data.bias_y);

	cz_ui_set_label_if_changed(s_cal.summary_title,
				   cal_data.passed ? "9点校准 通过" : "9点校准 偏差较大");
	lv_obj_set_style_text_color(
		s_cal.summary_title,
		lv_color_hex(cal_data.passed ? 0x29D170U : 0xFA7805U),
		LV_PART_MAIN);

	snprintf(buf, sizeof(buf), "平均偏差: %upx\n最大偏差: %upx\n坐标偏移: (%d, %d)",
		 cal_data.avg_err_px, cal_data.max_err_px,
		 cal_data.bias_x, cal_data.bias_y);
	cz_ui_set_label_if_changed(s_cal.summary_detail, buf);

	lv_obj_set_hidden(s_cal.summary_box, false);
}

static void cz_cal_reset(void)
{
	s_cal.pass = 1U;
	s_cal.step = 0U;
	cz_ui_reset_touch_transform();
	for (uint32_t i = 0; i < CZ_TOUCH_CAL_POINTS; i++) {
		lv_obj_set_hidden(s_cal.hit_dots[i], true);
	}
	lv_obj_set_style_text_color(s_cal.hud_coord, lv_color_hex(0x9E9EA6U), LV_PART_MAIN);
	cz_ui_set_label_if_changed(s_cal.hud_coord, "请点击十字靶心");
	cz_cal_update_visuals();
}

static void cz_cal_enter_pass2(void)
{
	int32_t q16[6];

	if (cz_cal_solve_affine(s_cal.pass1_raw, s_targets, s_cal.pass1_m) != 0) {
		LOG_WRN("Pass 1 affine degenerate -> restarting Pass 1");
		cz_cal_reset();
		lv_obj_set_style_text_color(s_cal.hud_coord,
					    lv_color_hex(0xFF5555U), LV_PART_MAIN);
		cz_ui_set_label_if_changed(s_cal.hud_coord, "采样点重合，请重测");
		return;
	}

	cz_cal_m_to_q16(s_cal.pass1_m, q16);
	cz_ui_set_touch_transform(q16, true);
	LOG_INF("Pass 1 affine applied -> starting Pass 2 (50x50 check)");

	s_cal.pass = 2U;
	s_cal.step = 0U;
	for (uint32_t i = 0; i < CZ_TOUCH_CAL_POINTS; i++) {
		lv_obj_set_hidden(s_cal.hit_dots[i], true);
	}
	lv_obj_set_style_text_color(s_cal.hud_coord, lv_color_hex(0x00E0E5U), LV_PART_MAIN);
	cz_ui_set_label_if_changed(s_cal.hud_coord, "请点击50x50框内靶心");
	cz_cal_update_visuals();
}

static void cz_cal_hit_cb(lv_event_t *e)
{
	lv_indev_t *indev = lv_indev_active();
	lv_point_t pt;
	int32_t dx;
	int32_t dy;
	char buf[48];

	ARG_UNUSED(e);
	if (indev == NULL || s_cal.step >= CZ_TOUCH_CAL_POINTS) {
		return;
	}

	lv_indev_get_point(indev, &pt);
	dx = (int32_t)pt.x - s_targets[s_cal.step].x;
	dy = (int32_t)pt.y - s_targets[s_cal.step].y;

	lv_obj_set_pos(s_cal.hit_dots[s_cal.step], pt.x - 4, pt.y - 4);
	lv_obj_set_hidden(s_cal.hit_dots[s_cal.step], false);

	if (s_cal.pass == 1U) {
		s_cal.pass1_raw[s_cal.step].raw_x = (int16_t)pt.x;
		s_cal.pass1_raw[s_cal.step].raw_y = (int16_t)pt.y;
		lv_obj_set_style_bg_color(s_cal.hit_dots[s_cal.step],
					  lv_color_hex(0xFA7805U), LV_PART_MAIN);
		lv_obj_set_style_text_color(s_cal.hud_coord,
					    lv_color_hex(0x9E9EA6U), LV_PART_MAIN);
		snprintf(buf, sizeof(buf), "原始坐标 (%d, %d)", (int)pt.x, (int)pt.y);
		cz_ui_set_label_if_changed(s_cal.hud_coord, buf);
		LOG_INF("Pass1 pt %u: target=(%d,%d) raw=(%d,%d)",
			s_cal.step + 1U, s_targets[s_cal.step].x, s_targets[s_cal.step].y,
			(int)pt.x, (int)pt.y);

		s_cal.step++;
		if (s_cal.step >= CZ_TOUCH_CAL_POINTS) {
			cz_cal_enter_pass2();
		} else {
			cz_cal_update_visuals();
		}
		return;
	}

	/* Pass 2: enforce 50x50 range around each target using Pass-1-calibrated coordinates */
	if (abs(dx) > CZ_CAL_HIT_HALF_PX || abs(dy) > CZ_CAL_HIT_HALF_PX) {
		lv_obj_set_style_bg_color(s_cal.hit_dots[s_cal.step],
					  lv_color_hex(0xFF3B30U), LV_PART_MAIN);
		lv_obj_set_style_text_color(s_cal.hud_coord,
					    lv_color_hex(0xFF5555U), LV_PART_MAIN);
		snprintf(buf, sizeof(buf), "超出范围 (%+d,%+d) 请重按", (int)dx, (int)dy);
		cz_ui_set_label_if_changed(s_cal.hud_coord, buf);
		LOG_WRN("Pass2 pt %u out of 50x50: target=(%d,%d) cal=(%d,%d) err=(%d,%d)",
			s_cal.step + 1U, s_targets[s_cal.step].x, s_targets[s_cal.step].y,
			(int)pt.x, (int)pt.y, (int)dx, (int)dy);
		return;
	}

	s_cal.sampled[s_cal.step].raw_x = (int16_t)pt.x;
	s_cal.sampled[s_cal.step].raw_y = (int16_t)pt.y;
	lv_obj_set_style_bg_color(s_cal.hit_dots[s_cal.step],
				  lv_color_hex(0xFA7805U), LV_PART_MAIN);
	lv_obj_set_style_text_color(s_cal.hud_coord, lv_color_hex(0x9E9EA6U), LV_PART_MAIN);

	snprintf(buf, sizeof(buf), "(%d,%d) 偏差 (%+d,%+d)",
		 (int)pt.x, (int)pt.y, (int)dx, (int)dy);
	cz_ui_set_label_if_changed(s_cal.hud_coord, buf);
	LOG_INF("Pass2 pt %u: target=(%d,%d) cal=(%d,%d) err=(%d,%d)",
		s_cal.step + 1U, s_targets[s_cal.step].x, s_targets[s_cal.step].y,
		(int)pt.x, (int)pt.y, (int)dx, (int)dy);

	s_cal.step++;
	cz_cal_update_visuals();
	if (s_cal.step >= CZ_TOUCH_CAL_POINTS) {
		cz_cal_finish();
	}
}

static void cz_cal_done_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	if (s_cal.mandatory) {
		(void)cz_ui_page_replace(CZ_PAGE_WATCHFACE, NULL);
	} else {
		(void)cz_ui_page_pop();
	}
}

static void cz_cal_back_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	(void)cz_ui_page_pop();
}

static void cz_cal_retry_cb(lv_event_t *e)
{
	ARG_UNUSED(e);
	cz_cal_reset();
}

static lv_obj_t *cz_cal_make_action_btn(lv_obj_t *parent, const char *text,
					uint32_t bg_hex, uint32_t text_hex,
					lv_event_cb_t cb)
{
	lv_obj_t *btn = lv_button_create(parent);
	lv_obj_t *lbl;

	lv_obj_set_size(btn, 108, 38);
	lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), LV_PART_MAIN);
	lv_obj_set_style_radius(btn, 19, LV_PART_MAIN);
	lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN);
	lv_obj_set_style_pad_all(btn, 0, LV_PART_MAIN);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

	lbl = cz_ui_make_label(btn, text, &cz_font_zh_16, text_hex);
	lv_obj_center(lbl);
	return btn;
}

static void cz_cal_create_targets(lv_obj_t *scr)
{
	s_cal.hit_zone = lv_obj_create(scr);
	lv_obj_set_size(s_cal.hit_zone, CZ_CAL_HIT_HALF_PX * 2, CZ_CAL_HIT_HALF_PX * 2);
	lv_obj_set_style_bg_opa(s_cal.hit_zone, LV_OPA_TRANSP, LV_PART_MAIN);
	lv_obj_set_style_radius(s_cal.hit_zone, 6, LV_PART_MAIN);
	lv_obj_set_style_border_width(s_cal.hit_zone, 1, LV_PART_MAIN);
	lv_obj_set_style_border_color(s_cal.hit_zone, lv_color_hex(0x006A70U), LV_PART_MAIN);
	lv_obj_set_style_pad_all(s_cal.hit_zone, 0, LV_PART_MAIN);
	lv_obj_set_clickable(s_cal.hit_zone, false);
	lv_obj_set_scrollable(s_cal.hit_zone, false);
	lv_obj_set_hidden(s_cal.hit_zone, true);

	for (uint32_t i = 0; i < CZ_TOUCH_CAL_POINTS; i++) {
		int32_t cx = s_targets[i].x;
		int32_t cy = s_targets[i].y;

		s_cal.rings[i] = lv_obj_create(scr);
		lv_obj_set_pos(s_cal.rings[i], cx - 14, cy - 14);
		lv_obj_set_size(s_cal.rings[i], 28, 28);
		lv_obj_set_style_bg_opa(s_cal.rings[i], LV_OPA_TRANSP, LV_PART_MAIN);
		lv_obj_set_style_radius(s_cal.rings[i], 14, LV_PART_MAIN);
		lv_obj_set_style_border_width(s_cal.rings[i], 2, LV_PART_MAIN);
		lv_obj_set_style_pad_all(s_cal.rings[i], 0, LV_PART_MAIN);
		lv_obj_set_clickable(s_cal.rings[i], false);
		lv_obj_set_scrollable(s_cal.rings[i], false);

		s_cal.cross_h[i] = lv_obj_create(scr);
		cz_ui_style_box(s_cal.cross_h[i], 0x00E0E5U, 1);
		lv_obj_set_pos(s_cal.cross_h[i], cx - 16, cy - 1);
		lv_obj_set_size(s_cal.cross_h[i], 32, 2);

		s_cal.cross_v[i] = lv_obj_create(scr);
		cz_ui_style_box(s_cal.cross_v[i], 0x00E0E5U, 1);
		lv_obj_set_pos(s_cal.cross_v[i], cx - 1, cy - 16);
		lv_obj_set_size(s_cal.cross_v[i], 2, 32);

		s_cal.hit_dots[i] = lv_obj_create(scr);
		cz_ui_style_box(s_cal.hit_dots[i], 0xFA7805U, 4);
		lv_obj_set_size(s_cal.hit_dots[i], 8, 8);
		lv_obj_set_hidden(s_cal.hit_dots[i], true);
	}
}

static lv_obj_t *cz_touch_cal_on_create(void *param)
{
	lv_obj_t *scr = lv_obj_create(NULL);
	lv_obj_t *retry_btn;
	lv_obj_t *done_btn;

	memset(&s_cal, 0, sizeof(s_cal));
	s_cal.mandatory = ((uintptr_t)param == (uintptr_t)CZ_TOUCH_CAL_MANDATORY);
	cz_ui_style_box(scr, 0x000000U, 0);

	/* Full-screen touch hit layer */
	s_cal.hit_layer = lv_obj_create(scr);
	cz_ui_style_box(s_cal.hit_layer, 0x000000U, 0);
	lv_obj_set_size(s_cal.hit_layer, CZ_SCREEN_W, CZ_SCREEN_H);
	lv_obj_set_pos(s_cal.hit_layer, 0, 0);
	lv_obj_set_clickable(s_cal.hit_layer, true);
	lv_obj_add_event_cb(s_cal.hit_layer, cz_cal_hit_cb, LV_EVENT_PRESSED, NULL);

	cz_cal_create_targets(scr);

	s_cal.hud_title = cz_ui_make_label(scr, "第1次校准·对齐方向 (1/9)",
					   &cz_font_zh_16, 0xFFFFFFU);
	s_cal.hud_coord = cz_ui_make_label(scr, "请点击十字靶心",
					   &cz_font_zh_16, 0x9E9EA6U);

	/* Only allow aborting when launched manually from Factory Test menu */
	if (!s_cal.mandatory) {
		lv_obj_t *back_btn = lv_button_create(scr);
		lv_obj_t *back_lbl;

		lv_obj_set_size(back_btn, 72, 26);
		lv_obj_align(back_btn, LV_ALIGN_TOP_MID, 0, 8);
		lv_obj_set_style_bg_color(back_btn, lv_color_hex(0x1C1C1FU), LV_PART_MAIN);
		lv_obj_set_style_radius(back_btn, 13, LV_PART_MAIN);
		lv_obj_set_style_border_width(back_btn, 0, LV_PART_MAIN);
		lv_obj_set_style_pad_all(back_btn, 0, LV_PART_MAIN);
		lv_obj_add_event_cb(back_btn, cz_cal_back_cb, LV_EVENT_CLICKED, NULL);

		back_lbl = cz_ui_make_label(back_btn, "返回", &cz_font_zh_16, 0x9E9EA6U);
		lv_obj_center(back_lbl);
	}

	/* Completion summary overlay card */
	s_cal.summary_box = lv_obj_create(scr);
	cz_ui_style_box(s_cal.summary_box, 0x1C1C1FU, 24);
	lv_obj_set_size(s_cal.summary_box, 276, 196);
	lv_obj_center(s_cal.summary_box);
	lv_obj_set_style_border_width(s_cal.summary_box, 1, LV_PART_MAIN);
	lv_obj_set_style_border_color(s_cal.summary_box, lv_color_hex(0x3A3A40U), LV_PART_MAIN);
	lv_obj_set_hidden(s_cal.summary_box, true);

	s_cal.summary_title = cz_ui_make_label(s_cal.summary_box, "9点校准 通过",
					       &cz_font_zh_16, 0x29D170U);
	lv_obj_align(s_cal.summary_title, LV_ALIGN_TOP_MID, 0, 18);

	s_cal.summary_detail = cz_ui_make_label(s_cal.summary_box, "",
						&cz_font_zh_16, 0xFFFFFFU);
	lv_obj_align(s_cal.summary_detail, LV_ALIGN_TOP_MID, 0, 50);

	retry_btn = cz_cal_make_action_btn(s_cal.summary_box, "重测",
					   0x2C2C32U, 0xFFFFFFU, cz_cal_retry_cb);
	lv_obj_align(retry_btn, LV_ALIGN_BOTTOM_LEFT, 20, -18);

	done_btn = cz_cal_make_action_btn(s_cal.summary_box,
					  s_cal.mandatory ? "保存进入" : "完成",
					  0x00E0E5U, 0x000000U, cz_cal_done_cb);
	lv_obj_align(done_btn, LV_ALIGN_BOTTOM_RIGHT, -20, -18);

	cz_cal_reset();
	return scr;
}

static void cz_touch_cal_on_destroy(lv_obj_t *root)
{
	ARG_UNUSED(root);
	if (cz_storage_is_touch_calibrated()) {
		struct cz_factory_params params;

		cz_storage_get_factory_params(&params);
		cz_ui_set_touch_transform(params.touch_cal.affine_q16, true);
	}
	memset(&s_cal, 0, sizeof(s_cal));
}

static const struct cz_page_ops s_touch_cal_ops = {
	.id = CZ_PAGE_TOUCH_CAL,
	.name = "touch_cal",
	.on_create = cz_touch_cal_on_create,
	.on_destroy = cz_touch_cal_on_destroy,
};

const struct cz_page_ops *cz_touch_cal_page_get_ops(void)
{
	return &s_touch_cal_ops;
}
