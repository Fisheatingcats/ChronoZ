/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT chipone_sh8601

#include <string.h>
#include <zephyr/device.h>
#include <zephyr/display/mipi_display.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/dt-bindings/display/panel.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

#include "sh8601_bus.h"

LOG_MODULE_REGISTER(sh8601, CONFIG_DISPLAY_LOG_LEVEL);

#define SH8601_TE_TIMEOUT_MS 25U

/*
 * Note: struct sh8601_bus_cfg MUST be the first member so bus adapters
 * can read dev->config uniformly via (const struct sh8601_bus_cfg *)dev->config.
 */
struct sh8601_config {
	struct sh8601_bus_cfg bus;
	struct gpio_dt_spec reset_gpio;
	struct gpio_dt_spec backlight_gpio;
	struct gpio_dt_spec te_gpio;
	uint16_t width;
	uint16_t height;
	uint8_t initial_pixel_fmt;
	bool red_blue_swap;
};

struct sh8601_data {
	const struct sh8601_bus_ops *bus_ops;
	struct k_mutex lock;
	enum display_pixel_format pixel_format;
	uint8_t bytes_per_pixel;
	struct gpio_callback te_cb;
	struct k_sem te_sem;
	bool te_enabled;
	bool blanked;
	bool frame_active;
};

static int sh8601_set_window(const struct device *dev, uint16_t x, uint16_t y,
			     const struct display_buffer_descriptor *desc)
{
	struct sh8601_data *data = dev->data;
	uint16_t caset[2] = {
		sys_cpu_to_be16(x),
		sys_cpu_to_be16(x + desc->width - 1U),
	};
	uint16_t raset[2] = {
		sys_cpu_to_be16(y),
		sys_cpu_to_be16(y + desc->height - 1U),
	};
	int ret;

	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_COLUMN_ADDRESS,
				    (const uint8_t *)caset, sizeof(caset));
	if (ret < 0) {
		return ret;
	}

	return data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_PAGE_ADDRESS,
				     (const uint8_t *)raset, sizeof(raset));
}

static void sh8601_te_isr(const struct device *port, struct gpio_callback *cb,
			  uint32_t pins)
{
	struct sh8601_data *data = CONTAINER_OF(cb, struct sh8601_data, te_cb);

	ARG_UNUSED(port);
	ARG_UNUSED(pins);
	k_sem_give(&data->te_sem);
}

static int sh8601_blanking_on(const struct device *dev)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;
	int ret;

	k_mutex_lock(&data->lock, K_FOREVER);
	if (cfg->backlight_gpio.port != NULL) {
		gpio_pin_set_dt(&cfg->backlight_gpio, 0);
	}
	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_DISPLAY_OFF, NULL, 0);
	if (ret == 0) {
		data->blanked = true;
		data->frame_active = false;
	}
	k_mutex_unlock(&data->lock);
	return ret;
}

static int sh8601_blanking_off(const struct device *dev)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;
	int ret;

	k_mutex_lock(&data->lock, K_FOREVER);
	if (cfg->backlight_gpio.port != NULL) {
		gpio_pin_set_dt(&cfg->backlight_gpio, 1);
	}
	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_DISPLAY_ON, NULL, 0);
	if (ret == 0) {
		data->blanked = false;
		data->frame_active = false;
	}
	k_mutex_unlock(&data->lock);
	return ret;
}

static int sh8601_tx_strided_pixels(const struct device *dev,
				    const struct display_buffer_descriptor *desc,
				    const uint8_t *buf)
{
	struct sh8601_data *data = dev->data;
	size_t row_bytes = (size_t)desc->width * data->bytes_per_pixel;
	size_t stride_bytes = (size_t)desc->pitch * data->bytes_per_pixel;
	int ret = 0;

	for (uint16_t row = 0; row < desc->height; row++) {
		uint8_t cmd = (row == 0U) ? MIPI_DCS_WRITE_MEMORY_START
					  : MIPI_DCS_WRITE_MEMORY_CONTINUE;

		ret = data->bus_ops->tx_pixels(dev, cmd,
					       buf + ((size_t)row * stride_bytes),
					       row_bytes);
		if (ret < 0) {
			break;
		}
	}
	return ret;
}

static int sh8601_write(const struct device *dev, uint16_t x, uint16_t y,
			const struct display_buffer_descriptor *desc,
			const void *buf)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;
	size_t total_bytes;
	int ret;

	if (buf == NULL || desc == NULL || desc->width == 0U ||
	    desc->height == 0U || desc->pitch < desc->width ||
	    (x + desc->width) > cfg->width || (y + desc->height) > cfg->height) {
		return -EINVAL;
	}

	k_mutex_lock(&data->lock, K_FOREVER);

	ret = sh8601_set_window(dev, x, y, desc);
	if (ret < 0) {
		data->frame_active = false;
		goto out;
	}

	/*
	 * Wait for the tearing-effect edge only on the first chunk of a frame.
	 * Subsequent partial-refresh stripes stream back-to-back until
	 * frame_incomplete clears, avoiding multi-frame stalls per refresh.
	 */
	if (data->te_enabled && !data->frame_active && !data->blanked) {
		k_sem_reset(&data->te_sem);
		if (k_sem_take(&data->te_sem, K_MSEC(SH8601_TE_TIMEOUT_MS)) < 0) {
			LOG_DBG("TE wait timeout");
		}
	}

	if (desc->pitch == desc->width) {
		total_bytes = (size_t)desc->width * desc->height *
			      data->bytes_per_pixel;
		ret = data->bus_ops->tx_pixels(dev, MIPI_DCS_WRITE_MEMORY_START,
					       (const uint8_t *)buf, total_bytes);
	} else {
		ret = sh8601_tx_strided_pixels(dev, desc, (const uint8_t *)buf);
	}

	data->frame_active = (ret == 0) ? desc->frame_incomplete : false;

out:
	k_mutex_unlock(&data->lock);
	return ret;
}

static int sh8601_set_brightness(const struct device *dev, uint8_t brightness)
{
	struct sh8601_data *data = dev->data;
	uint8_t bctrl = 0x20U;
	int ret;

	k_mutex_lock(&data->lock, K_FOREVER);
	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_WRITE_CONTROL_DISPLAY,
				    &bctrl, sizeof(bctrl));
	if (ret == 0) {
		ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_DISPLAY_BRIGHTNESS,
					    &brightness, sizeof(brightness));
	}
	k_mutex_unlock(&data->lock);
	return ret;
}

static void sh8601_get_capabilities(const struct device *dev,
				    struct display_capabilities *caps)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;

	memset(caps, 0, sizeof(*caps));
	caps->x_resolution = cfg->width;
	caps->y_resolution = cfg->height;
	caps->supported_pixel_formats = PIXEL_FORMAT_RGB_565X |
					PIXEL_FORMAT_RGB_565 |
					PIXEL_FORMAT_RGB_888;
	caps->current_pixel_format = data->pixel_format;
	caps->current_orientation = DISPLAY_ORIENTATION_NORMAL;
}

static int sh8601_apply_pixel_format(const struct device *dev,
				     enum display_pixel_format pixel_format)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;
	uint8_t madctl;
	uint8_t colmod;
	int ret;

	switch (pixel_format) {
	case PIXEL_FORMAT_RGB_565X:
	case PIXEL_FORMAT_RGB_565:
		madctl = cfg->red_blue_swap ? MIPI_DCS_ADDRESS_MODE_BGR : 0x00U;
		colmod = MIPI_DCS_PIXEL_FORMAT_16BIT;
		data->bytes_per_pixel = 2U;
		break;
	case PIXEL_FORMAT_RGB_888:
		madctl = cfg->red_blue_swap ? MIPI_DCS_ADDRESS_MODE_BGR : 0x00U;
		colmod = MIPI_DCS_PIXEL_FORMAT_24BIT;
		data->bytes_per_pixel = 3U;
		break;
	default:
		return -ENOTSUP;
	}

	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_ADDRESS_MODE, &madctl, 1U);
	if (ret < 0) {
		return ret;
	}

	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_PIXEL_FORMAT, &colmod, 1U);
	if (ret < 0) {
		return ret;
	}

	data->pixel_format = pixel_format;
	return 0;
}

static int sh8601_set_pixel_format(const struct device *dev,
				   enum display_pixel_format pixel_format)
{
	struct sh8601_data *data = dev->data;
	int ret;

	k_mutex_lock(&data->lock, K_FOREVER);
	ret = sh8601_apply_pixel_format(dev, pixel_format);
	k_mutex_unlock(&data->lock);
	return ret;
}

static int sh8601_setup_te(const struct device *dev)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;
	int ret;

	if (cfg->te_gpio.port == NULL) {
		return 0;
	}
	if (!gpio_is_ready_dt(&cfg->te_gpio)) {
		return -ENODEV;
	}

	ret = gpio_pin_configure_dt(&cfg->te_gpio, GPIO_INPUT);
	if (ret < 0) {
		return ret;
	}

	ret = gpio_pin_interrupt_configure_dt(&cfg->te_gpio, GPIO_INT_EDGE_TO_ACTIVE);
	if (ret < 0) {
		return ret;
	}

	k_sem_init(&data->te_sem, 0, 1);
	gpio_init_callback(&data->te_cb, sh8601_te_isr, BIT(cfg->te_gpio.pin));
	ret = gpio_add_callback(cfg->te_gpio.port, &data->te_cb);
	if (ret < 0) {
		return ret;
	}

	data->te_enabled = true;
	return 0;
}

static int sh8601_panel_hw_reset(const struct device *dev)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;
	int ret;

	if (cfg->backlight_gpio.port != NULL) {
		if (!gpio_is_ready_dt(&cfg->backlight_gpio)) {
			return -ENODEV;
		}
		ret = gpio_pin_configure_dt(&cfg->backlight_gpio, GPIO_OUTPUT_ACTIVE);
		if (ret < 0) {
			return ret;
		}
		k_msleep(20);
	}

	if (cfg->reset_gpio.port != NULL) {
		if (!gpio_is_ready_dt(&cfg->reset_gpio)) {
			return -ENODEV;
		}
		ret = gpio_pin_configure_dt(&cfg->reset_gpio, GPIO_OUTPUT_ACTIVE);
		if (ret < 0) {
			return ret;
		}
		k_msleep(10);
		gpio_pin_set_dt(&cfg->reset_gpio, 0);
		k_msleep(120);
	} else {
		ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SOFT_RESET, NULL, 0);
		if (ret < 0) {
			return ret;
		}
		k_msleep(80);
	}

	return 0;
}

static int sh8601_panel_init_seq(const struct device *dev)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;
	const uint8_t scanline[2] = { 0x00U, 0xC8U };
	const uint8_t te_mode = 0x00U;
	const uint8_t bctrl = 0x20U;
	const uint8_t default_brightness = 0xB4U;
	enum display_pixel_format init_fmt;
	int ret;

	if (cfg->initial_pixel_fmt == PANEL_PIXEL_FORMAT_RGB_888) {
		init_fmt = PIXEL_FORMAT_RGB_888;
	} else if (cfg->initial_pixel_fmt == PANEL_PIXEL_FORMAT_RGB_565) {
		init_fmt = PIXEL_FORMAT_RGB_565;
	} else {
		init_fmt = PIXEL_FORMAT_RGB_565X;
	}

	ret = sh8601_apply_pixel_format(dev, init_fmt);
	if (ret < 0) {
		return ret;
	}

	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_TEAR_SCANLINE,
				    scanline, sizeof(scanline));
	if (ret < 0) {
		return ret;
	}

	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_TEAR_ON, &te_mode, 1U);
	if (ret < 0) {
		return ret;
	}

	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_WRITE_CONTROL_DISPLAY,
				    &bctrl, sizeof(bctrl));
	if (ret < 0) {
		return ret;
	}
	k_msleep(25);

	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_EXIT_SLEEP_MODE, NULL, 0);
	if (ret < 0) {
		return ret;
	}
	k_msleep(120);

	ret = data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_DISPLAY_ON, NULL, 0);
	if (ret < 0) {
		return ret;
	}
	k_msleep(20);

	data->blanked = false;
	data->frame_active = false;

	return data->bus_ops->tx_cmd(dev, MIPI_DCS_SET_DISPLAY_BRIGHTNESS,
				     &default_brightness, sizeof(default_brightness));
}

static int sh8601_init(const struct device *dev)
{
	const struct sh8601_config *cfg = dev->config;
	struct sh8601_data *data = dev->data;
	int ret;

	k_mutex_init(&data->lock);

	data->bus_ops = sh8601_bus_factory_get();
	if (data->bus_ops == NULL || data->bus_ops->init == NULL) {
		return -ENOTSUP;
	}

	ret = data->bus_ops->init(dev);
	if (ret < 0) {
		LOG_ERR("Bus bridge init failed: %d", ret);
		return ret;
	}

	ret = sh8601_panel_hw_reset(dev);
	if (ret < 0) {
		LOG_ERR("Panel reset failed: %d", ret);
		return ret;
	}

	ret = sh8601_setup_te(dev);
	if (ret < 0) {
		LOG_ERR("TE setup failed: %d", ret);
		return ret;
	}

	ret = sh8601_panel_init_seq(dev);
	if (ret < 0) {
		LOG_ERR("Panel init sequence failed: %d", ret);
		return ret;
	}

	LOG_INF("SH8601 panel ready (%ux%u, fmt=0x%x, te=%d)",
		cfg->width, cfg->height, data->pixel_format, data->te_enabled);
	return 0;
}

static DEVICE_API(display, sh8601_api) = {
	.blanking_on = sh8601_blanking_on,
	.blanking_off = sh8601_blanking_off,
	.write = sh8601_write,
	.get_capabilities = sh8601_get_capabilities,
	.set_pixel_format = sh8601_set_pixel_format,
	.set_brightness = sh8601_set_brightness,
};

#define SH8601_DATA_GPIO_ENTRY(node_id, prop, idx) \
	GPIO_DT_SPEC_GET_BY_IDX(node_id, prop, idx)

#define SH8601_DMA_CTLR(inst)								\
	COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, dmas),					\
		    (DEVICE_DT_GET(DT_INST_DMAS_CTLR_BY_NAME(inst, tx))),		\
		    (NULL))

#define SH8601_DMA_CH(inst)								\
	COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, dmas),					\
		    (DT_INST_DMAS_CELL_BY_NAME(inst, tx, channel)),			\
		    (0xFFU))

#define SH8601_INIT(inst)								\
	static struct sh8601_data sh8601_data_##inst;					\
	static const struct sh8601_config sh8601_cfg_##inst = {				\
		.bus = {								\
			.spi = SPI_DT_SPEC_INST_GET(					\
				inst, SPI_OP_MODE_CONTROLLER | SPI_WORD_SET(8)),	\
			.sclk_gpio = GPIO_DT_SPEC_INST_GET_OR(				\
				inst, sclk_gpios, { 0 }),				\
			.data_gpios = {							\
				COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, data_gpios),	\
					    (DT_INST_FOREACH_PROP_ELEM_SEP(		\
						    inst, data_gpios,			\
						    SH8601_DATA_GPIO_ENTRY, (,))),	\
					    ({ 0 }))					\
			},								\
			.data_gpio_count = DT_INST_PROP_LEN_OR(inst, data_gpios, 0),	\
			.dma_dev = SH8601_DMA_CTLR(inst),				\
			.dma_tx_ch = SH8601_DMA_CH(inst),				\
		},									\
		.reset_gpio = GPIO_DT_SPEC_INST_GET_OR(inst, reset_gpios, { 0 }),	\
		.backlight_gpio = GPIO_DT_SPEC_INST_GET_OR(				\
			inst, backlight_gpios, { 0 }),					\
		.te_gpio = GPIO_DT_SPEC_INST_GET_OR(inst, tear_effect_gpios, { 0 }),	\
		.width = DT_INST_PROP(inst, width),					\
		.height = DT_INST_PROP(inst, height),					\
		.initial_pixel_fmt = DT_INST_PROP(inst, pixel_format),			\
		.red_blue_swap = DT_INST_PROP(inst, red_blue_swap),			\
	};										\
	DEVICE_DT_INST_DEFINE(inst, sh8601_init, NULL,					\
			      &sh8601_data_##inst, &sh8601_cfg_##inst,			\
			      POST_KERNEL, CONFIG_DISPLAY_INIT_PRIORITY,		\
			      &sh8601_api);

DT_INST_FOREACH_STATUS_OKAY(SH8601_INIT)
