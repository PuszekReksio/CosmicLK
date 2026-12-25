/*
 * LCD driver for Motorola Moto E22 / borag (XT2239, MT6765).
 *
 * Panel: ontim_ft8006s_hdplus_dsi_vdo_jz (FocalTech FT8006S-AN),
 * 720x1600, 4 lanes, SYNC_PULSE_VDO, 90 Hz (PLL 450 MHz).
 *
 * Ported from the Motorola kernel source driver of the same name
 * (MotorolaMobilityLLC/kernel-mtk, S-12-release-SOWS,
 * drivers/misc/mediatek/lcm/ontim_ft8006s_hdplus_dsi_vdo_jz/).
 * Hardware facts from borag.dts / borag.dws / stock DTBO entry 0:
 *
 *   reset      : GPIO45  (GPIO_LCM_RST, active low pulse)
 *   bias ENP   : GPIO172 (GPIO_LCD_BIAS_ENP_PIN)
 *   bias ENN   : GPIO173 (GPIO_LCD_BIAS_ENN_PIN)
 *   bias IC    : NT50358A on I2C6, address 0x3E
 *                cmd 0x00 = 0x14, cmd 0x01 = 0x14 (+/-6V)
 *   backlight  : DCS 0x51, 12-bit DBV (DBV[11:4] then DBV[3:0]), 0..4095
 *   ESD probe  : DCS 0x0A == 0x9C
 */

#define LOG_TAG "LCM-ft8006s-jz"

#ifndef BUILD_LK
#include <linux/string.h>
#include <linux/kernel.h>
#include <linux/delay.h>
#include "disp_dts_gpio.h"
#endif

#include "lcm_drv.h"

#ifdef BUILD_LK
#include <platform/upmu_common.h>
#include <platform/timer.h>
#include <platform/mt_gpio.h>
#include <platform/mt_i2c.h>
#include <platform/mt_pmic.h>
#include <string.h>
#endif

#ifdef BUILD_LK
#define LCM_LOGI(string, args...)  dprintf(0, "[LK/"LOG_TAG"]"string, ##args)
#define LCM_LOGD(string, args...)  dprintf(1, "[LK/"LOG_TAG"]"string, ##args)
#else
#define LCM_LOGI(fmt, args...)  pr_info("[KERNEL/"LOG_TAG"]"fmt, ##args)
#define LCM_LOGD(fmt, args...)  pr_debug("[KERNEL/"LOG_TAG"]"fmt, ##args)
#endif

#define MP_LCM_ID1 (unsigned int)(0x22)
#define MP_LCM_ID3 (unsigned int)(0x98)

static LCM_UTIL_FUNCS lcm_util;

#define SET_RESET_PIN(v)    (lcm_util.set_reset_pin((v)))
#define MDELAY(n)           (lcm_util.mdelay(n))
#define UDELAY(n)           (lcm_util.udelay(n))

#define dsi_set_cmdq_V22(cmdq, cmd, count, ppara, force_update) \
	lcm_util.dsi_set_cmdq_V22(cmdq, cmd, count, ppara, force_update)
#define dsi_set_cmdq(pdata, queue_size, force_update) \
	lcm_util.dsi_set_cmdq(pdata, queue_size, force_update)
#define read_reg_v2(cmd, buffer, buffer_size) \
	lcm_util.dsi_dcs_read_lcm_reg_v2(cmd, buffer, buffer_size)

#define FRAME_WIDTH         (720)
#define FRAME_HEIGHT        (1600)
#define LCM_DENSITY         (320)
#define LCM_PHYSICAL_WIDTH  (67932)
#define LCM_PHYSICAL_HEIGHT (150960)

#define REGFLAG_DELAY       0xFFFC
#define REGFLAG_UDELAY      0xFFFB
#define REGFLAG_END_OF_TABLE 0xFFFD

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

/* borag hardware pins */
#define LCM_RST_GPIO         GPIO45
#define LCM_BIAS_ENP_GPIO    GPIO172
#define LCM_BIAS_ENN_GPIO    GPIO173

/* NT50358A LCD bias on I2C6 */
#define NT5038_I2C_CHANNEL   6
#define NT5038_I2C_ADDR_WR   (0x3E << 1)

struct LCM_setting_table {
	unsigned int cmd;
	unsigned char count;
	unsigned char para_list[64];
};

static struct LCM_setting_table lcm_suspend_setting[] = {
	{0x28, 0x01, {0x00} },
	{REGFLAG_DELAY, 20, {} },
	{0x10, 0x01, {0x00} },
	{REGFLAG_DELAY, 20, {} },
	{0x17, 0x01, {0xA5} },
	{0x18, 0x01, {0xA5} },
	{REGFLAG_DELAY, 120, {} }
};

/*
 * Panel init table (from the Motorola kernel FT8006S-AN driver).
 */
static struct LCM_setting_table init_setting[] = {
	{0xA0, 0x04, {0x01, 0x01, 0x88, 0x00}},
	{0x41, 0x02, {0x5A, 0x2F}},
	{0x41, 0x02, {0x5A, 0x19}},
	{0xA0, 0x04, {0x00, 0x00, 0x46, 0x00}},
	{0x19, 0x01, {0x01}},
	{0x51, 0x02, {0x00, 0x00}},
	{0x53, 0x01, {0x2C}},
	{0x55, 0x01, {0x01}},
	{0x11, 0x01, {0x00}},
	{REGFLAG_DELAY, 120, {}},
	{0x29, 0x01, {0x00}},
	{REGFLAG_DELAY, 10, {}},
	{REGFLAG_END_OF_TABLE, 0x00, {} }
};

static struct LCM_setting_table bl_level[] = {
	{ 0x51, 0x02, {0xFF, 0x0F} },
	{ REGFLAG_END_OF_TABLE, 0x00, {} }
};

/* ------------------------------------------------------------------ */
/* GPIO helpers (LK)                                                  */
/* ------------------------------------------------------------------ */

#ifdef BUILD_LK
static void lcm_gpio_out(unsigned int pin, unsigned int val)
{
	mt_set_gpio_mode(pin, GPIO_MODE_GPIO);
	mt_set_gpio_dir(pin, GPIO_DIR_OUT);
	mt_set_gpio_out(pin, val ? GPIO_OUT_ONE : GPIO_OUT_ZERO);
}

static int nt50358a_write_byte(unsigned char addr, unsigned char value)
{
	static struct mt_i2c_t i2c;
	unsigned char write_data[2];
	unsigned int ret = I2C_OK;

	write_data[0] = addr;
	write_data[1] = value;

	memset(&i2c, 0, sizeof(i2c));
	i2c.id = NT5038_I2C_CHANNEL;
	i2c.addr = (NT5038_I2C_ADDR_WR >> 1);
	i2c.mode = ST_MODE;
	i2c.speed = 100;

	ret = i2c_write(&i2c, write_data, 2);
	if (ret != I2C_OK)
		LCM_LOGI("%s: i2c write 0x%02x=0x%02x failed (%d)\n",
			 __func__, addr, value, ret);
	return ret;
}
#endif

static void push_table(void *cmdq, struct LCM_setting_table *table,
		unsigned int count, unsigned char force_update)
{
	unsigned int i;
	unsigned int cmd;

	for (i = 0; i < count; i++) {
		cmd = table[i].cmd;
		switch (cmd) {
		case REGFLAG_DELAY:
			MDELAY(table[i].count);
			break;
		case REGFLAG_UDELAY:
			UDELAY(table[i].count);
			break;
		case REGFLAG_END_OF_TABLE:
			break;
		default:
			dsi_set_cmdq_V22(cmdq, cmd, table[i].count,
					table[i].para_list, force_update);
		}
	}
}

static void lcm_set_util_funcs(const LCM_UTIL_FUNCS *util)
{
	LCM_LOGI("%s: ft8006s\n", __func__);
	memcpy(&lcm_util, util, sizeof(LCM_UTIL_FUNCS));
}

static void lcm_get_params(LCM_PARAMS *params)
{
	memset(params, 0, sizeof(LCM_PARAMS));

	params->type = LCM_TYPE_DSI;

	params->width = FRAME_WIDTH;
	params->height = FRAME_HEIGHT;
	params->physical_width = LCM_PHYSICAL_WIDTH / 1000;
	params->physical_height = LCM_PHYSICAL_HEIGHT / 1000;
#ifndef BUILD_LK
	params->physical_width_um = LCM_PHYSICAL_WIDTH;
	params->physical_height_um = LCM_PHYSICAL_HEIGHT;
#endif

	params->dsi.mode = SYNC_PULSE_VDO_MODE;
	params->dsi.switch_mode_enable = 0;

	params->dsi.LANE_NUM = LCM_FOUR_LANE;
	params->dsi.data_format.color_order = LCM_COLOR_ORDER_RGB;
	params->dsi.data_format.trans_seq = LCM_DSI_TRANS_SEQ_MSB_FIRST;
	params->dsi.data_format.padding = LCM_DSI_PADDING_ON_LSB;
	params->dsi.data_format.format = LCM_DSI_FORMAT_RGB888;

	params->dsi.packet_size = 256;
	params->dsi.PS = LCM_PACKED_PS_24BIT_RGB888;

	params->dsi.vertical_sync_active = 10;
	params->dsi.vertical_backporch = 180;
	params->dsi.vertical_frontporch = 200;
	params->dsi.vertical_active_line = FRAME_HEIGHT;

	params->dsi.horizontal_sync_active = 10;
	params->dsi.horizontal_backporch = 16;
	params->dsi.horizontal_frontporch = 20;
	params->dsi.horizontal_active_pixel = FRAME_WIDTH;

	params->dsi.PLL_CLOCK = 450;	/* 90 Hz */

	params->dsi.cont_clock = 0;
	params->dsi.clk_lp_per_line_enable = 0;

	params->dsi.esd_check_enable = 1;
	params->dsi.customization_esd_check_enable = 1;
	params->dsi.lcm_esd_check_table[0].cmd = 0x0A;
	params->dsi.lcm_esd_check_table[0].count = 1;
	params->dsi.lcm_esd_check_table[0].para_list[0] = 0x9C;
}

#ifndef BUILD_LK
static void lcm_reset(void)
{
	MDELAY(10);
	SET_RESET_PIN(1);
	MDELAY(10);
	SET_RESET_PIN(0);
	MDELAY(10);
	SET_RESET_PIN(1);
	MDELAY(10);
}
#endif

static void lcm_init_power(void)
{
}

static void lcm_suspend_power(void)
{
}

static void lcm_resume_power(void)
{
}

static void lcm_init(void)
{
	LCM_LOGI("%s: ft8006s start\n", __func__);

#ifdef BUILD_LK
	/*
	 * Make sure the NT50358A I2C6 pads are muxed to function 1
	 * (GPIO161 = I2C6_SCL, GPIO162 = I2C6_SDA).
	 */
	/* Ungate the I2C6 bus clock (IFR5 clear register, bit 6). */
	mt_reg_sync_writel(1u << 6, (void *)0x100010C4);
	udelay(20);

	mt_set_gpio_mode(GPIO161, GPIO_MODE_01);	/* I2C6_SCL */
	mt_set_gpio_dir(GPIO161, GPIO_DIR_IN);
	mt_set_gpio_pull_enable(GPIO161, GPIO_PULL_ENABLE);
	mt_set_gpio_pull_select(GPIO161, GPIO_PULL_UP);
	mt_set_gpio_smt(GPIO161, 1);
	mt_set_gpio_mode(GPIO162, GPIO_MODE_01);	/* I2C6_SDA */
	mt_set_gpio_dir(GPIO162, GPIO_DIR_IN);
	mt_set_gpio_pull_enable(GPIO162, GPIO_PULL_ENABLE);
	mt_set_gpio_pull_select(GPIO162, GPIO_PULL_UP);
	mt_set_gpio_smt(GPIO162, 1);

	/* Panel off reset, then enable the +/-6V LCD bias rails. */
	lcm_gpio_out(LCM_RST_GPIO, 0);
	MDELAY(10);

	lcm_gpio_out(LCM_BIAS_ENP_GPIO, 1);
	lcm_gpio_out(LCM_BIAS_ENN_GPIO, 1);

	nt50358a_write_byte(0x00, 0x14);
	nt50358a_write_byte(0x01, 0x14);
#else
	disp_dts_gpio_select_state(DTS_GPIO_STATE_LCM_RST_OUT0);
	MDELAY(10);
	disp_dts_gpio_select_state(DTS_GPIO_STATE_LCD_BIAS_ENP1);
	disp_dts_gpio_select_state(DTS_GPIO_STATE_LCD_BIAS_ENN1);
#endif

#ifdef BUILD_LK
	{
		/* lcm_reset() with the real GPIO45 line */
		lcm_gpio_out(LCM_RST_GPIO, 1);
		MDELAY(10);
		lcm_gpio_out(LCM_RST_GPIO, 0);
		MDELAY(10);
		lcm_gpio_out(LCM_RST_GPIO, 1);
		MDELAY(10);
	}
#else
	lcm_reset();
#endif
	MDELAY(40);

	push_table(NULL, init_setting,
		   sizeof(init_setting) / sizeof(struct LCM_setting_table), 1);
	push_table(NULL, bl_level,
		   sizeof(bl_level) / sizeof(struct LCM_setting_table), 1);
	LCM_LOGI("%s: ft8006s done\n", __func__);
}

static void lcm_suspend(void)
{
	LCM_LOGI("%s: ft8006s start\n", __func__);

	push_table(NULL, lcm_suspend_setting,
		   sizeof(lcm_suspend_setting) / sizeof(struct LCM_setting_table), 1);
	MDELAY(150);

#ifdef BUILD_LK
	lcm_gpio_out(LCM_BIAS_ENN_GPIO, 0);
	lcm_gpio_out(LCM_BIAS_ENP_GPIO, 0);
	MDELAY(50);
#else
	disp_dts_gpio_select_state(DTS_GPIO_STATE_LCD_BIAS_ENN0);
	disp_dts_gpio_select_state(DTS_GPIO_STATE_LCD_BIAS_ENP0);
	MDELAY(50);
#endif
	LCM_LOGI("%s: ft8006s done\n", __func__);
}

static void lcm_resume(void)
{
	LCM_LOGI("%s: ft8006s start\n", __func__);
	lcm_init();
	LCM_LOGI("%s: ft8006s done\n", __func__);
}

static unsigned int lcm_ata_check(unsigned char *buffer)
{
	return 0;
}

static void lcm_setbacklight_cmdq(void *handle, unsigned int level)
{
	/*
	 * FT8006S DCS 0x51 takes a 12-bit DBV as DBV[11:4] followed by
	 * DBV[3:0] (big-endian nibble layout), matching the init table
	 * {0xFF, 0x0F} = 4095.  Writing it little-endian makes brightness
	 * jump wildly across levels.
	 */
	/* callers pass 0..255 (NOVALK_BACKLIGHT_DBV_MAX) */
	if (level > 255)
		level = 255;
	level = level * 4095 / 255;

	bl_level[0].para_list[0] = (level >> 4) & 0xFF;
	bl_level[0].para_list[1] = level & 0x0F;
	LCM_LOGI("%s: backlight level = %d\n", __func__, level);
	push_table(handle, bl_level,
		   sizeof(bl_level) / sizeof(struct LCM_setting_table), 1);
}

/*
 * LK's disp_lcm_set_backlight() calls the legacy set_backlight()
 * callback, so route it to the command-queue implementation.
 */
static void lcm_setbacklight(unsigned int level)
{
	lcm_setbacklight_cmdq(NULL, level);
}

static unsigned int lcm_compare_id(void)
{
	unsigned int id1 = 0, id3 = 0;
	unsigned int array[16];
	unsigned char buffer[2] = {0};

#ifdef BUILD_LK
	lcm_gpio_out(LCM_RST_GPIO, 0);
	MDELAY(5);
	lcm_gpio_out(LCM_RST_GPIO, 1);
	MDELAY(20);
#else
	SET_RESET_PIN(0);
	MDELAY(5);
	SET_RESET_PIN(1);
	MDELAY(20);
#endif

	array[0] = 0x00023700;	/* read id returns two bytes, version and id */
	dsi_set_cmdq(array, 1, 1);

	read_reg_v2(0xDC, buffer, 1);
	id3 = buffer[0];
	read_reg_v2(0xDA, buffer, 1);
	id1 = buffer[0];

	LCM_LOGI("%s: ft8006s vendor id1 = 0x%08x, id3 = 0x%08x\n",
		 __func__, id1, id3);

	if (MP_LCM_ID1 == id1 && MP_LCM_ID3 == id3)
		return 1;
	return 0;
}

static unsigned int lcm_esd_check(void)
{
	unsigned char buffer[2] = {0};
	unsigned int id = 0;

	MDELAY(10);
	read_reg_v2(0x0A, buffer, 1);
	id = buffer[0];

	if (id == 0x9C) {
		LCM_LOGI("%s: ESD check passed (0x%02x)\n", __func__, id);
		return 0;
	}

	LCM_LOGI("%s: ESD check failed (0x%02x)\n", __func__, id);
	return 1;
}

LCM_DRIVER ontim_ft8006s_hdplus_dsi_vdo_jz_lcm_drv = {
	.name = "ontim_ft8006s_hdplus_dsi_vdo_jz",
	.set_util_funcs = lcm_set_util_funcs,
	.get_params = lcm_get_params,
	.init = lcm_init,
	.suspend = lcm_suspend,
	.resume = lcm_resume,
	.init_power = lcm_init_power,
	.resume_power = lcm_resume_power,
	.suspend_power = lcm_suspend_power,
	.compare_id = lcm_compare_id,
	.esd_check = lcm_esd_check,
	.set_backlight = lcm_setbacklight,
	.set_backlight_cmdq = lcm_setbacklight_cmdq,
	.ata_check = lcm_ata_check,
};
