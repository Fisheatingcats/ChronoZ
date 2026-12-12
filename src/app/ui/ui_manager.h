/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CHRONOZ_APP_UI_MANAGER_H_
#define CHRONOZ_APP_UI_MANAGER_H_

#include <stdbool.h>
#include <stdint.h>
#include <lvgl.h>

#include "zbus_chans.h"

#define CZ_SCREEN_W      368
#define CZ_SCREEN_H      448
#define CZ_PAGE_STACK_MAX 8U

/**
 * @brief Identifiers for all ChronoZ UI pages managed by the page stack.
 */
enum cz_page_id {
	CZ_PAGE_WATCHFACE = 0,
	CZ_PAGE_WF_PICKER,
	CZ_PAGE_FACTORY_MENU,
	CZ_PAGE_TOUCH_CAL,
	CZ_PAGE_COUNT,
};

/**
 * @brief Lifecycle interface implemented by each UI page.
 */
struct cz_page_ops {
	enum cz_page_id id;
	const char *name;
	lv_obj_t *(*on_create)(void *param);
	void (*on_enter)(lv_obj_t *root);
	void (*on_leave)(lv_obj_t *root);
	void (*on_destroy)(lv_obj_t *root);
	void (*on_state_update)(lv_obj_t *root, const struct cz_watch_state_msg *st);
};

/**
 * @brief Initialize ChronoZ UI page stack and load the root watchface page.
 */
int cz_ui_init(void);

/**
 * @brief Register a page descriptor with the page stack manager.
 */
int cz_ui_page_register(const struct cz_page_ops *ops);

/**
 * @brief Push a new page onto the stack (must be called under LVGL lock / callback).
 */
int cz_ui_page_push(enum cz_page_id id, void *param);

/**
 * @brief Pop the current top page and return to the previous page on the stack.
 */
int cz_ui_page_pop(void);

/**
 * @brief Replace the current top page with another page (jump without growing stack).
 */
int cz_ui_page_replace(enum cz_page_id id, void *param);

/**
 * @brief Pop all intermediate pages and return directly to the root page.
 */
int cz_ui_page_pop_to_root(void);

/**
 * @brief Query the active top page id and current stack depth.
 */
enum cz_page_id cz_ui_page_get_top(void);
uint32_t cz_ui_page_get_depth(void);

/**
 * @brief Thread-safe trigger to open/close Factory Test menu (e.g. from KEY0).
 */
void cz_ui_toggle_factory_menu(void);

/**
 * @brief Apply or reset 2D affine touch calibration transform (Q16.16 coefficients).
 */
void cz_ui_set_touch_transform(const int32_t q16[6], bool enable);
void cz_ui_reset_touch_transform(void);

/**
 * @brief Shared LVGL styling helpers for ChronoZ UI pages.
 */
void cz_ui_style_box(lv_obj_t *obj, uint32_t bg_hex, int32_t radius);
lv_obj_t *cz_ui_make_label(lv_obj_t *parent, const char *text,
			   const lv_font_t *font, uint32_t hex);
void cz_ui_set_label_if_changed(lv_obj_t *label, const char *text);

#endif /* CHRONOZ_APP_UI_MANAGER_H_ */
