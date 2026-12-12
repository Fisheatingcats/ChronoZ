/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CHRONOZ_SERVICE_STORAGE_SVC_H_
#define CHRONOZ_SERVICE_STORAGE_SVC_H_

#include <stdbool.h>
#include <stdint.h>

#define CZ_FACTORY_MAGIC      0x435A4643U /* "CZFC" */
#define CZ_FACTORY_VERSION    2U
#define CZ_TOUCH_CAL_POINTS   9U

/**
 * @brief Single sampled touch point recorded during 9-point calibration.
 */
struct cz_touch_cal_point {
	int16_t raw_x;
	int16_t raw_y;
};

/**
 * @brief Persistent 9-point touch calibration block stored inside factory params.
 */
struct cz_touch_cal_data {
	uint8_t valid;
	uint8_t passed;
	uint16_t avg_err_px;
	uint16_t max_err_px;
	int16_t bias_x;
	int16_t bias_y;
	int32_t affine_q16[6];
	struct cz_touch_cal_point pts[CZ_TOUCH_CAL_POINTS];
};

/**
 * @brief Versioned ChronoZ factory parameters stored in Flash NVS ("cz/factory").
 */
struct cz_factory_params {
	uint32_t magic;
	uint16_t version;
	uint16_t reserved;
	struct cz_touch_cal_data touch_cal;
	uint8_t default_brightness;
	uint8_t pad[3];
};

/**
 * @brief Initialize Settings/NVS backend and load factory parameters from Flash.
 */
int cz_storage_svc_init(void);

/**
 * @brief Return true if valid 9-point touch calibration exists in factory params.
 */
bool cz_storage_is_touch_calibrated(void);

/**
 * @brief Copy current factory parameters into @p out (thread-safe).
 */
void cz_storage_get_factory_params(struct cz_factory_params *out);

/**
 * @brief Persist 9-point touch calibration data to Flash NVS asynchronously.
 */
int cz_storage_save_touch_cal(const struct cz_touch_cal_data *cal);

/**
 * @brief Erase persisted factory parameters in Flash NVS asynchronously.
 */
int cz_storage_clear_factory_params(void);

#endif /* CHRONOZ_SERVICE_STORAGE_SVC_H_ */
