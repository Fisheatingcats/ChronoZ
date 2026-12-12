/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

/* Include ESP-IDF HAL headers before Zephyr headers to avoid BIT() macro conflict */
#include <esp_rom_gpio.h>
#include <hal/spi_hal.h>
#include <hal/spi_ll.h>
#include <soc/gpio_sig_map.h>
#include <soc/spi_periph.h>

#include <zephyr/device.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/dt-bindings/clock/esp32s3_clock.h>
#include <zephyr/logging/log.h>

#include "sh8601_bus.h"

LOG_MODULE_REGISTER(sh8601_bus_qspi, CONFIG_DISPLAY_LOG_LEVEL);

#define SH8601_OPCODE_CMD   0x02U
#define SH8601_OPCODE_COLOR 0x32U
#define SH8601_FIFO_BYTES   64U
#define SH8601_APB_CLK_HZ   80000000U

struct sh8601_qspi_host {
	spi_hal_context_t hal;
	spi_hal_dev_config_t dev_cfg;
	struct gpio_dt_spec cs_gpio;
};

static struct sh8601_qspi_host s_qspi;

static int esp32_gpio_num_from_spec(const struct gpio_dt_spec *spec)
{
	const struct device *gpio1 = DEVICE_DT_GET_OR_NULL(DT_NODELABEL(gpio1));

	if (gpio1 != NULL && spec->port == gpio1) {
		return (int)spec->pin + 32;
	}
	return (int)spec->pin;
}

static inline void qspi_cs_set(bool active)
{
	gpio_pin_set_dt(&s_qspi.cs_gpio, active ? 1 : 0);
}

static int qspi_init(const struct device *dev)
{
	const struct sh8601_bus_cfg *bus = dev->config;
	const struct device *clk_dev = DEVICE_DT_GET(DT_NODELABEL(clock));
	int ret;

	if (!device_is_ready(clk_dev)) {
		LOG_ERR("Clock controller not ready");
		return -ENODEV;
	}

	if (bus->sclk_gpio.port == NULL || bus->data_gpio_count < 4U ||
	    !spi_cs_is_gpio_dt(&bus->spi)) {
		LOG_ERR("Missing sclk-gpios, 4x data-gpios, or cs-gpios in DT");
		return -EINVAL;
	}

	s_qspi.cs_gpio = bus->spi.config.cs.gpio;
	if (!gpio_is_ready_dt(&s_qspi.cs_gpio) || !gpio_is_ready_dt(&bus->sclk_gpio)) {
		return -ENODEV;
	}

	ret = gpio_pin_configure_dt(&s_qspi.cs_gpio, GPIO_OUTPUT_INACTIVE);
	if (ret < 0) {
		return ret;
	}

	ret = gpio_pin_configure_dt(&bus->sclk_gpio, GPIO_OUTPUT_INACTIVE);
	if (ret < 0) {
		return ret;
	}

	for (size_t i = 0; i < 4U; i++) {
		if (!gpio_is_ready_dt(&bus->data_gpios[i])) {
			return -ENODEV;
		}
		ret = gpio_pin_configure_dt(&bus->data_gpios[i], GPIO_OUTPUT_INACTIVE);
		if (ret < 0) {
			return ret;
		}
	}

	const uint8_t data_sigs[4] = {
		spi_periph_signal[SPI2_HOST].spid_out,
		spi_periph_signal[SPI2_HOST].spiq_out,
		spi_periph_signal[SPI2_HOST].spiwp_out,
		spi_periph_signal[SPI2_HOST].spihd_out,
	};

	esp_rom_gpio_connect_out_signal(esp32_gpio_num_from_spec(&bus->sclk_gpio),
					spi_periph_signal[SPI2_HOST].spiclk_out,
					false, false);

	for (size_t i = 0; i < 4U; i++) {
		esp_rom_gpio_connect_out_signal(esp32_gpio_num_from_spec(&bus->data_gpios[i]),
						data_sigs[i], false, false);
	}

	ret = clock_control_on(clk_dev, (clock_control_subsys_t)ESP32_SPI2_MODULE);
	if (ret < 0 && ret != -EALREADY) {
		LOG_ERR("SPI2 clock enable failed: %d", ret);
		return ret;
	}

	spi_hal_init(&s_qspi.hal, SPI2_HOST);

	spi_hal_timing_param_t timing_param = {
		.clk_src_hz = SH8601_APB_CLK_HZ,
		.half_duplex = 1,
		.no_compensate = 1,
		.expected_freq = (int)bus->spi.config.frequency,
		.duty_cycle = 128,
		.input_delay_ns = 0,
		.use_gpio = true,
	};

	s_qspi.dev_cfg.mode = 0;
	s_qspi.dev_cfg.half_duplex = 1;
	s_qspi.dev_cfg.cs_pin_id = 3;
	s_qspi.dev_cfg.cs_setup = 0;
	s_qspi.dev_cfg.cs_hold = 0;

	spi_hal_cal_clock_conf(&timing_param, &s_qspi.dev_cfg.timing_conf);
	spi_hal_setup_device(&s_qspi.hal, &s_qspi.dev_cfg);

	LOG_INF("ESP32 QSPI bridge ready (freq=%d Hz)", s_qspi.dev_cfg.timing_conf.real_freq);
	return 0;
}

static int qspi_tx_cmd(const struct device *dev, uint8_t cmd,
		       const uint8_t *params, size_t len)
{
	ARG_UNUSED(dev);

	spi_hal_trans_config_t trans = {
		.cmd = SH8601_OPCODE_CMD,
		.cmd_bits = 8,
		.addr = ((uint64_t)cmd) << 8,
		.addr_bits = 24,
		.dummy_bits = 0,
		.tx_bitlen = (int)(len * 8U),
		.rx_bitlen = 0,
		.send_buffer = (uint8_t *)params,
		.rcv_buffer = NULL,
		.line_mode = {
			.cmd_lines = 1,
			.addr_lines = 1,
			.data_lines = 1,
		},
	};

	qspi_cs_set(true);
	spi_hal_setup_trans(&s_qspi.hal, &s_qspi.dev_cfg, &trans);
	spi_hal_enable_data_line(s_qspi.hal.hw, len > 0U, false);
	if (len > 0U) {
		spi_hal_push_tx_buffer(&s_qspi.hal, &trans);
	}
	spi_hal_user_start(&s_qspi.hal);
	while (!spi_hal_usr_is_done(&s_qspi.hal)) {
	}
	qspi_cs_set(false);
	return 0;
}

static int qspi_tx_pixels(const struct device *dev, uint8_t cmd,
			  const uint8_t *data, size_t len)
{
	ARG_UNUSED(dev);

	bool first = true;
	size_t offset = 0;

	qspi_cs_set(true);
	while (offset < len) {
		size_t chunk = len - offset;

		if (chunk > SH8601_FIFO_BYTES) {
			chunk = SH8601_FIFO_BYTES;
		}

		spi_hal_trans_config_t trans = {
			.cmd = first ? SH8601_OPCODE_COLOR : 0,
			.cmd_bits = first ? 8 : 0,
			.addr = first ? (((uint64_t)cmd) << 8) : 0,
			.addr_bits = first ? 24 : 0,
			.dummy_bits = 0,
			.tx_bitlen = (int)(chunk * 8U),
			.rx_bitlen = 0,
			.send_buffer = (uint8_t *)(data + offset),
			.rcv_buffer = NULL,
			.line_mode = {
				.cmd_lines = 1,
				.addr_lines = 1,
				.data_lines = 4,
			},
		};

		spi_hal_setup_trans(&s_qspi.hal, &s_qspi.dev_cfg, &trans);
		spi_hal_enable_data_line(s_qspi.hal.hw, true, false);
		spi_hal_push_tx_buffer(&s_qspi.hal, &trans);
		spi_hal_user_start(&s_qspi.hal);
		while (!spi_hal_usr_is_done(&s_qspi.hal)) {
		}

		first = false;
		offset += chunk;
	}
	qspi_cs_set(false);
	return 0;
}

static const struct sh8601_bus_ops s_esp32_qspi_ops = {
	.init = qspi_init,
	.tx_cmd = qspi_tx_cmd,
	.tx_pixels = qspi_tx_pixels,
};

const struct sh8601_bus_ops *sh8601_bus_factory_get(void)
{
	return &s_esp32_qspi_ops;
}
