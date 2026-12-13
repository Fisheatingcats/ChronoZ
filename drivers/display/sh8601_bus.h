/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CHRONOZ_DRIVERS_DISPLAY_SH8601_BUS_H_
#define CHRONOZ_DRIVERS_DISPLAY_SH8601_BUS_H_

#include <stddef.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/spi.h>

/**
 * @brief Bridge Implementor operations for SH8601 transport layer.
 *
 * Decouples the SH8601 panel protocol abstraction from concrete SoC SPI/QSPI
 * implementations (ESP32 QSPI, generic Zephyr SPI, STM32 OSPI, etc.).
 */
struct sh8601_bus_ops {
	int (*init)(const struct device *dev);
	int (*tx_cmd)(const struct device *dev, uint8_t cmd,
		      const uint8_t *params, size_t len);
	int (*tx_pixels)(const struct device *dev, uint8_t cmd,
			 const uint8_t *data, size_t len);
	void (*set_window)(const struct device *dev, uint16_t x0, uint16_t y0,
			   uint16_t x1, uint16_t y1);
};

/**
 * @brief DeviceTree-derived bus hardware descriptor passed to bridge adapters.
 */
struct sh8601_bus_cfg {
	struct spi_dt_spec spi;
	struct gpio_dt_spec sclk_gpio;
	struct gpio_dt_spec data_gpios[4];
	size_t data_gpio_count;
	const struct device *dma_dev;
	uint8_t dma_tx_ch;
};

/**
 * @brief Factory method returning the active platform bus bridge implementation.
 */
const struct sh8601_bus_ops *sh8601_bus_factory_get(void);

#endif /* CHRONOZ_DRIVERS_DISPLAY_SH8601_BUS_H_ */
