/*
 * Copyright (c) 2026 ChronoZ
 * SPDX-License-Identifier: Apache-2.0
 */

#include <register.h>
#include <zephyr/drivers/clock_control/sf32lb.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/sys_io.h>

#include "sh8601_bus.h"

LOG_MODULE_REGISTER(sh8601_bus_sf32lb, CONFIG_DISPLAY_LOG_LEVEL);

#define SH8601_SF32_CMD_OP   0x02U
#define SH8601_SF32_PIXEL_OP 0x32U
#define SH8601_LCDC_BASE     ((uintptr_t)LCDC1_BASE)

static const struct sf32lb_clock_dt_spec s_lcdc_clk =
	SF32LB_CLOCK_DT_SPEC_GET(DT_NODELABEL(lcdc));

PINCTRL_DT_DEFINE(DT_CHOSEN(zephyr_display));

static uint16_t s_win_x0;
static uint16_t s_win_y0;
static uint16_t s_win_x1;
static uint16_t s_win_y1;

static inline void lcdc_wait_idle(void)
{
	LCD_IF_TypeDef *lcdc = (LCD_IF_TypeDef *)SH8601_LCDC_BASE;
	uint32_t guard = 200000U;

	while (((lcdc->LCD_SINGLE & LCD_IF_LCD_SINGLE_LCD_BUSY) != 0U ||
		(lcdc->STATUS & LCD_IF_STATUS_LCD_BUSY) != 0U) &&
	       guard > 0U) {
		guard--;
	}
}

static inline void lcdc_set_cs_auto_dis(bool auto_dis)
{
	LCD_IF_TypeDef *lcdc = (LCD_IF_TypeDef *)SH8601_LCDC_BASE;

	lcdc_wait_idle();
	if (auto_dis) {
		lcdc->SPI_IF_CONF |= LCD_IF_SPI_IF_CONF_SPI_CS_AUTO_DIS;
	} else {
		lcdc->SPI_IF_CONF &= ~LCD_IF_SPI_IF_CONF_SPI_CS_AUTO_DIS;
	}
}

static void lcdc_send_single_word(uint32_t word, uint32_t byte_len)
{
	LCD_IF_TypeDef *lcdc = (LCD_IF_TypeDef *)SH8601_LCDC_BASE;
	uint32_t spi_conf;

	lcdc_wait_idle();
	spi_conf = lcdc->SPI_IF_CONF;
	spi_conf &= ~(LCD_IF_SPI_IF_CONF_RD_LEN_Msk |
		      LCD_IF_SPI_IF_CONF_SPI_RD_MODE_Msk |
		      LCD_IF_SPI_IF_CONF_WR_LEN_Msk);
	spi_conf |= FIELD_PREP(LCD_IF_SPI_IF_CONF_WR_LEN_Msk, byte_len - 1U);
	lcdc->SPI_IF_CONF = spi_conf;
	lcdc->LCD_WR = word;
	lcdc->LCD_SINGLE = LCD_IF_LCD_SINGLE_WR_TRIG | LCD_IF_LCD_SINGLE_TYPE;
}

static int sf32lb_board_power_init(void)
{
#if DT_NODE_HAS_PROP(DT_PATH(zephyr_user), vsys_en_gpios)
	static const struct gpio_dt_spec vsys =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), vsys_en_gpios);
	if (gpio_is_ready_dt(&vsys)) {
		(void)gpio_pin_configure_dt(&vsys, GPIO_OUTPUT_ACTIVE);
	}
#endif
#if DT_NODE_HAS_PROP(DT_PATH(zephyr_user), vcc3v3_en_gpios)
	static const struct gpio_dt_spec v33 =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), vcc3v3_en_gpios);
	if (gpio_is_ready_dt(&v33)) {
		(void)gpio_pin_configure_dt(&v33, GPIO_OUTPUT_ACTIVE);
	}
#endif
#if DT_NODE_HAS_PROP(DT_PATH(zephyr_user), sensor_pwr_gpios)
	static const struct gpio_dt_spec spwr =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), sensor_pwr_gpios);
	if (gpio_is_ready_dt(&spwr)) {
		(void)gpio_pin_configure_dt(&spwr, GPIO_OUTPUT_ACTIVE);
	}
#endif
	k_busy_wait(500);
	return 0;
}

SYS_INIT(sf32lb_board_power_init, POST_KERNEL, 40);

static int sf32lb_lcdc_init(const struct device *dev)
{
	LCD_IF_TypeDef *lcdc = (LCD_IF_TypeDef *)SH8601_LCDC_BASE;
	uint32_t lcdc_clk = 240000000U;
	uint32_t div;
	int ret;

	ARG_UNUSED(dev);

	ret = pinctrl_apply_state(PINCTRL_DT_DEV_CONFIG_GET(DT_CHOSEN(zephyr_display)),
				  PINCTRL_STATE_DEFAULT);
	if (ret < 0) {
		return ret;
	}

	if (!sf32lb_clock_is_ready_dt(&s_lcdc_clk)) {
		return -ENODEV;
	}
	ret = sf32lb_clock_control_on_dt(&s_lcdc_clk);
	if (ret < 0) {
		return ret;
	}
	(void)sf32lb_clock_control_get_rate_dt(&s_lcdc_clk, &lcdc_clk);

	div = MAX(2U, (lcdc_clk + 47999999U) / 48000000U);

	lcdc->SETTING |= LCD_IF_SETTING_AUTO_GATE_EN;
	lcdc->LCD_IF_CONF |= LCD_IF_LCD_IF_CONF_LCD_RSTB;

	lcdc->LCD_CONF = (lcdc->LCD_CONF & ~(LCD_IF_LCD_CONF_LCD_INTF_SEL_Msk |
					     LCD_IF_LCD_CONF_TARGET_LCD_Msk |
					     LCD_IF_LCD_CONF_LCD_FORMAT_Msk |
					     LCD_IF_LCD_CONF_SPI_LCD_FORMAT_Msk)) |
			 LCD_IF_LCD_CONF_SPI_LCD_SEL |
			 (1U << LCD_IF_LCD_CONF_SPI_LCD_FORMAT_Pos);

	lcdc->SPI_IF_CONF = LCD_IF_SPI_IF_CONF_4LINE |
			    LCD_IF_SPI_IF_CONF_SPI_CS_AUTO_DIS |
			    LCD_IF_SPI_IF_CONF_SPI_CLK_AUTO_DIS |
			    LCD_IF_SPI_IF_CONF_SPI_CS_NO_IDLE |
			    LCD_IF_SPI_IF_CONF_SPI_CLK_INIT |
			    FIELD_PREP(LCD_IF_SPI_IF_CONF_CLK_DIV_Msk, div);

	LOG_INF("SF32LB LCDC QSPI Layer0 bridge ready (clk=%u Hz, div=%u)",
		lcdc_clk, div);
	return 0;
}

static void sf32lb_lcdc_set_window(const struct device *dev, uint16_t x0,
				   uint16_t y0, uint16_t x1, uint16_t y1)
{
	ARG_UNUSED(dev);
	s_win_x0 = x0;
	s_win_y0 = y0;
	s_win_x1 = x1;
	s_win_y1 = y1;
}

static int sf32lb_lcdc_tx_cmd(const struct device *dev, uint8_t cmd,
			      const uint8_t *params, size_t len)
{
	LCD_IF_TypeDef *lcdc = (LCD_IF_TypeDef *)SH8601_LCDC_BASE;
	uint32_t hdr = ((uint32_t)SH8601_SF32_CMD_OP << 24) |
		       ((uint32_t)cmd << 8);

	ARG_UNUSED(dev);

	lcdc_wait_idle();
	lcdc->SPI_IF_CONF = (lcdc->SPI_IF_CONF & ~LCD_IF_SPI_IF_CONF_LINE_Msk) |
			    LCD_IF_SPI_IF_CONF_4LINE;

	lcdc_set_cs_auto_dis(len == 0U);
	lcdc_send_single_word(hdr, 4U);

	while (len > 0U) {
		uint32_t v = 0U;
		uint32_t l = 0U;

		for (; l < 4U && len > 0U; l++) {
			v = (v << 8) | (*params++);
			len--;
		}
		lcdc_wait_idle();
	lcdc->SPI_IF_CONF = (lcdc->SPI_IF_CONF & ~LCD_IF_SPI_IF_CONF_LINE_Msk) |
			    LCD_IF_SPI_IF_CONF_4LINE;

	lcdc_set_cs_auto_dis(len == 0U);
		lcdc_send_single_word(v, l);
	}

	return 0;
}

static int sf32lb_lcdc_tx_pixels(const struct device *dev, uint8_t cmd,
				 const uint8_t *data, size_t len)
{
	LCD_IF_TypeDef *lcdc = (LCD_IF_TypeDef *)SH8601_LCDC_BASE;
	uint32_t hdr = ((uint32_t)SH8601_SF32_PIXEL_OP << 24) |
		       ((uint32_t)cmd << 8);
	uint32_t width_px = (uint32_t)(s_win_x1 - s_win_x0 + 1U);
	uint32_t line_bytes = width_px * 2U;
	uint32_t guard = 2000000U;

	ARG_UNUSED(dev);
	ARG_UNUSED(len);

	lcdc_wait_idle();

	lcdc->CANVAS_BG = 0U;
	lcdc->CANVAS_TL_POS = ((uint32_t)s_win_x0 << LCD_IF_CANVAS_TL_POS_X0_Pos) |
			      ((uint32_t)s_win_y0 << LCD_IF_CANVAS_TL_POS_Y0_Pos);
	lcdc->CANVAS_BR_POS = ((uint32_t)s_win_x1 << LCD_IF_CANVAS_BR_POS_X1_Pos) |
			      ((uint32_t)s_win_y1 << LCD_IF_CANVAS_BR_POS_Y1_Pos);

	lcdc->LAYER0_DECOMP = 0U;
	lcdc->LAYER0_CONFIG = LCD_IF_LAYER0_CONFIG_FORMAT_RGB565 |
			      (0xFFU << LCD_IF_LAYER0_CONFIG_ALPHA_Pos) |
			      LCD_IF_LAYER0_CONFIG_ACTIVE |
			      LCD_IF_LAYER0_CONFIG_PREFETCH_EN |
			      (line_bytes << LCD_IF_LAYER0_CONFIG_WIDTH_Pos);
	lcdc->LAYER0_TL_POS = ((uint32_t)s_win_x0 << LCD_IF_LAYER0_TL_POS_X0_Pos) |
			      ((uint32_t)s_win_y0 << LCD_IF_LAYER0_TL_POS_Y0_Pos);
	lcdc->LAYER0_BR_POS = ((uint32_t)s_win_x1 << LCD_IF_LAYER0_BR_POS_X1_Pos) |
			      ((uint32_t)s_win_y1 << LCD_IF_LAYER0_BR_POS_Y1_Pos);
	lcdc->LAYER0_SRC = (uint32_t)data;
	lcdc->LAYER0_FILTER = 0U;
	lcdc->LAYER0_FILL = LCD_IF_LAYER0_FILL_ENDIAN;

	lcdc->IRQ = LCD_IF_IRQ_EOF_RAW_STAT;
	lcdc->SPI_IF_CONF = (lcdc->SPI_IF_CONF & ~LCD_IF_SPI_IF_CONF_LINE_Msk) |
			    LCD_IF_SPI_IF_CONF_4LINE_4_DATA_LINE;
	lcdc_set_cs_auto_dis(false);
	lcdc_send_single_word(hdr, 4U);
	lcdc_set_cs_auto_dis(true);
	lcdc->COMMAND = LCD_IF_COMMAND_START;

	while ((lcdc->IRQ & LCD_IF_IRQ_EOF_RAW_STAT) == 0U && guard > 0U) {
		guard--;
	}
	if (guard == 0U) {
		LOG_WRN_ONCE("LCDC Layer0 EOF timeout (status=0x%x irq=0x%x)",
			     lcdc->STATUS, lcdc->IRQ);
	}
	lcdc->IRQ = LCD_IF_IRQ_EOF_RAW_STAT;
	return 0;
}

static const struct sh8601_bus_ops s_sf32lb_lcdc_ops = {
	.init = sf32lb_lcdc_init,
	.tx_cmd = sf32lb_lcdc_tx_cmd,
	.tx_pixels = sf32lb_lcdc_tx_pixels,
	.set_window = sf32lb_lcdc_set_window,
};

const struct sh8601_bus_ops *sh8601_bus_factory_get(void)
{
	return &s_sf32lb_lcdc_ops;
}
