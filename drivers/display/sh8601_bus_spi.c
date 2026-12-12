/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/logging/log.h>

#include "sh8601_bus.h"

LOG_MODULE_REGISTER(sh8601_bus_spi, CONFIG_DISPLAY_LOG_LEVEL);

#define SH8601_OPCODE_CMD 0x02U

static int generic_spi_init(const struct device *dev)
{
	const struct sh8601_bus_cfg *bus = dev->config;

	if (!spi_is_ready_dt(&bus->spi)) {
		LOG_ERR("SPI bus not ready");
		return -ENODEV;
	}
	return 0;
}

static int generic_spi_tx(const struct device *dev, uint8_t cmd,
			  const uint8_t *data, size_t len)
{
	const struct sh8601_bus_cfg *bus = dev->config;
	uint8_t header[4] = { SH8601_OPCODE_CMD, 0x00U, cmd, 0x00U };
	struct spi_buf bufs[2] = {
		{ .buf = header, .len = sizeof(header) },
		{ .buf = (void *)data, .len = len },
	};
	struct spi_buf_set tx_set = {
		.buffers = bufs,
		.count = (data != NULL && len > 0U) ? 2U : 1U,
	};

	return spi_write_dt(&bus->spi, &tx_set);
}

static const struct sh8601_bus_ops s_generic_spi_ops = {
	.init = generic_spi_init,
	.tx_cmd = generic_spi_tx,
	.tx_pixels = generic_spi_tx,
};

const struct sh8601_bus_ops *sh8601_bus_factory_get(void)
{
	return &s_generic_spi_ops;
}
