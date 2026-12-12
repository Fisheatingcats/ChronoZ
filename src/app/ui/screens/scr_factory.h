/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CHRONOZ_APP_UI_SCR_FACTORY_H_
#define CHRONOZ_APP_UI_SCR_FACTORY_H_

#include "ui_manager.h"

/**
 * @brief Launch mode passed via push param to CZ_PAGE_TOUCH_CAL.
 */
enum cz_touch_cal_mode {
	CZ_TOUCH_CAL_MANUAL = 0,
	CZ_TOUCH_CAL_MANDATORY = 1,
};

const struct cz_page_ops *cz_factory_menu_page_get_ops(void);
const struct cz_page_ops *cz_touch_cal_page_get_ops(void);

#endif /* CHRONOZ_APP_UI_SCR_FACTORY_H_ */
