/*
 * LK LCD driver for Motorola Moto E22 / borag (XT2239, MT6765).
 *
 * Panel: ontim_icnl9911c_hdplus_dsi_vdo_dj (Chipone ICNL9911C TDDI),
 * 720x1600, 4 lanes, SYNC_PULSE_VDO, 90 Hz.
 *
 * Timing matches the Motorola kernel driver of the same name; the power,
 * reset and 0xF6 sequences follow the stock borag LK.
 *
 *   reset      : GPIO45  (panel), pulsed together with
 *                GPIO174 (touch half of the TDDI)
 *   bias ENP   : GPIO172
 *   bias ENN   : GPIO173
 *   bias IC    : NT50358A on I2C6, address 0x3E
 *   backlight  : DCS 0x51, 8-bit
 */

#define LOG_TAG "LCM-icnl9911c-dj"

#include "lcm_drv.h"
#include <platform/upmu_common.h>
#include <platform/mt_gpio.h>
#include <platform/mt_i2c.h>
#include <platform/mt_pmic.h>
#include <string.h>

#define LCM_LOGI(string, args...)  dprintf(0, "[LK/"LOG_TAG"]"string, ##args)

#define MP_LCM_ID1 0x40u
#define MP_LCM_ID3 0x98u

static LCM_UTIL_FUNCS lcm_util;

#define MDELAY(n)           (lcm_util.mdelay(n))

#define dsi_set_cmdq_V22(cmdq, cmd, count, ppara, force_update) \
	lcm_util.dsi_set_cmdq_V22(cmdq, cmd, count, ppara, force_update)
#define dsi_set_cmdq(pdata, queue_size, force_update) \
	lcm_util.dsi_set_cmdq(pdata, queue_size, force_update)
#define read_reg_v2(cmd, buffer, buffer_size) \
	lcm_util.dsi_dcs_read_lcm_reg_v2(cmd, buffer, buffer_size)

#define FRAME_WIDTH         (720)
#define FRAME_HEIGHT        (1600)
#define LCM_PHYSICAL_WIDTH  (67932)
#define LCM_PHYSICAL_HEIGHT (150960)

#define REGFLAG_DELAY        0xFFFC
#define REGFLAG_END_OF_TABLE 0xFFFD

#define LCM_RST_GPIO         GPIO45
#define LCM_TP_RST_GPIO      GPIO174
#define LCM_BIAS_ENP_GPIO    GPIO172
#define LCM_BIAS_ENN_GPIO    GPIO173

#define BIAS_I2C_CHANNEL     6
#define BIAS_I2C_ADDR        0x3E

struct LCM_setting_table {
	unsigned int cmd;
	unsigned char count;
	unsigned char para_list[64];
};

/*
 * Value programmed into register 0xF6, derived from what the panel reports
 * after reset.  app/mt_boot hands it to the kernel as
 * androidboot.reg0xf6= so the kernel can reuse it on resume.
 */
unsigned int borag_lcm_reg_f6;

/* Raw panel IDs seen when this driver's compare_id() probed the panel. */
unsigned int borag_lcm_probe_dj_id1;
unsigned int borag_lcm_probe_dj_id3;

static struct LCM_setting_table unlock_setting[] = {
	{0xF0, 3, {0x5A, 0x59} },
	{0xF1, 3, {0xA5, 0xA6} },
};

#define INIT_F6_ENTRY 2

static struct LCM_setting_table init_setting[] = {
	{0xF0, 2, {0x5A, 0x59} },
	{0xF1, 2, {0xA5, 0xA6} },
	{0xF6, 1, {0x00} },
	{0xFA, 3, {0x45, 0x93, 0x01} },
	{0xBD, 10, {0xE9, 0x02, 0x4E, 0xCF, 0x72, 0xA4, 0x08, 0x44, 0xAE, 0x15} },
	{0xBE, 10, {0x72, 0x72, 0x50, 0x46, 0x0C, 0x77, 0x43, 0x07, 0x0E, 0x0E} },
	{0xC1, 19, {0xC0, 0x20, 0x20, 0x96, 0x04, 0x30, 0x28, 0x04, 0x2A, 0x40,
		    0x36, 0x00, 0x07, 0xCF, 0xFF, 0xFF, 0x7C, 0x01, 0xC0} },
	{0x35, 1, {0x00} },
	{0x53, 1, {0x2C} },
	{0x55, 1, {0x01} },
	{0x11, 1, {0x00} },
	{REGFLAG_DELAY, 120, {} },
	{0x29, 1, {0x00} },
	{REGFLAG_DELAY, 10, {} },
	{0x26, 1, {0x02} },
	{REGFLAG_END_OF_TABLE, 0, {} }
};

static struct LCM_setting_table bl_level[] = {
	{0x51, 1, {0xFF} },
	{REGFLAG_END_OF_TABLE, 0, {} }
};

static struct LCM_setting_table suspend_setting[] = {
	{0x26, 1, {0x08} },
	{0x28, 1, {0x00} },
	{REGFLAG_DELAY, 20, {} },
	{0x10, 1, {0x00} },
	{REGFLAG_DELAY, 120, {} },
	{REGFLAG_END_OF_TABLE, 0, {} }
};

#define TABLE_SIZE(t) (sizeof(t) / sizeof((t)[0]))

static void push_table(void *cmdq, struct LCM_setting_table *table,
		unsigned int count, unsigned char force_update)
{
	unsigned int i;

	for (i = 0; i < count; i++) {
		switch (table[i].cmd) {
		case REGFLAG_DELAY:
			MDELAY(table[i].count);
			break;
		case REGFLAG_END_OF_TABLE:
			break;
		default:
			dsi_set_cmdq_V22(cmdq, table[i].cmd, table[i].count,
					table[i].para_list, force_update);
		}
	}
}

static void lcm_gpio_out(unsigned int pin, unsigned int val)
{
	mt_set_gpio_mode(pin, GPIO_MODE_GPIO);
	mt_set_gpio_dir(pin, GPIO_DIR_OUT);
	mt_set_gpio_out(pin, val ? GPIO_OUT_ONE : GPIO_OUT_ZERO);
}

static void bias_write_byte(unsigned char addr, unsigned char value)
{
	static struct mt_i2c_t i2c;
	unsigned char write_data[2];
	unsigned int ret;

	write_data[0] = addr;
	write_data[1] = value;

	memset(&i2c, 0, sizeof(i2c));
	i2c.id = BIAS_I2C_CHANNEL;
	i2c.addr = BIAS_I2C_ADDR;
	i2c.mode = ST_MODE;
	i2c.speed = 100;

	ret = i2c_write(&i2c, write_data, 2);
	if (ret != I2C_OK)
		LCM_LOGI("%s: i2c write 0x%02x=0x%02x failed (%d)\n",
			 __func__, addr, value, ret);
}

static void lcm_reset(void)
{
	lcm_gpio_out(LCM_RST_GPIO, 1);
	lcm_gpio_out(LCM_TP_RST_GPIO, 1);
	MDELAY(5);
	lcm_gpio_out(LCM_RST_GPIO, 0);
	lcm_gpio_out(LCM_TP_RST_GPIO, 0);
	MDELAY(5);
	lcm_gpio_out(LCM_TP_RST_GPIO, 1);
	lcm_gpio_out(LCM_RST_GPIO, 1);
	MDELAY(50);
}

static void lcm_read_reg_f6(void)
{
	unsigned int cmd = 0x00023700;	/* max return packet size 2 */
	unsigned char buffer[2] = {0};
	unsigned int raw;

	dsi_set_cmdq(&cmd, 1, 1);
	push_table(NULL, unlock_setting, TABLE_SIZE(unlock_setting), 1);
	read_reg_v2(0xF6, buffer, 1);
	raw = buffer[0];

	borag_lcm_reg_f6 = raw <= 0x2F ? raw + 0x10 : 0x3F;
	init_setting[INIT_F6_ENTRY].para_list[0] = borag_lcm_reg_f6;
	LCM_LOGI("0xf6 read 0x%02x, write 0x%02x\n", raw, borag_lcm_reg_f6);
}

static void lcm_set_util_funcs(const LCM_UTIL_FUNCS *util)
{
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

	params->dsi.mode = SYNC_PULSE_VDO_MODE;
	params->dsi.switch_mode_enable = 0;

	params->dsi.LANE_NUM = LCM_FOUR_LANE;
	params->dsi.data_format.color_order = LCM_COLOR_ORDER_RGB;
	params->dsi.data_format.trans_seq = LCM_DSI_TRANS_SEQ_MSB_FIRST;
	params->dsi.data_format.padding = LCM_DSI_PADDING_ON_LSB;
	params->dsi.data_format.format = LCM_DSI_FORMAT_RGB888;

	params->dsi.packet_size = 256;
	params->dsi.PS = LCM_PACKED_PS_24BIT_RGB888;

	params->dsi.vertical_sync_active = 4;
	params->dsi.vertical_backporch = 32;
	params->dsi.vertical_frontporch = 150;
	params->dsi.vertical_active_line = FRAME_HEIGHT;

	params->dsi.horizontal_sync_active = 4;
	params->dsi.horizontal_backporch = 48;
	params->dsi.horizontal_frontporch = 40;
	params->dsi.horizontal_active_pixel = FRAME_WIDTH;

	params->dsi.PLL_CLOCK = 424;	/* 90 Hz */

	params->dsi.cont_clock = 0;
	params->dsi.clk_lp_per_line_enable = 0;

	params->dsi.esd_check_enable = 1;
	params->dsi.customization_esd_check_enable = 1;
	params->dsi.lcm_esd_check_table[0].cmd = 0x0A;
	params->dsi.lcm_esd_check_table[0].count = 1;
	params->dsi.lcm_esd_check_table[0].para_list[0] = 0x9C;
}

static void lcm_init_power(void)
{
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

	/* Full panel power cycle: Android can leave bias/panel wedged. */
	lcm_gpio_out(LCM_TP_RST_GPIO, 0);
	lcm_gpio_out(LCM_RST_GPIO, 0);
	lcm_gpio_out(LCM_BIAS_ENP_GPIO, 0);
	lcm_gpio_out(LCM_BIAS_ENN_GPIO, 0);
	MDELAY(20);

	lcm_gpio_out(LCM_TP_RST_GPIO, 1);
	lcm_gpio_out(LCM_BIAS_ENP_GPIO, 1);
	MDELAY(2);
	lcm_gpio_out(LCM_BIAS_ENN_GPIO, 1);
	MDELAY(10);

	bias_write_byte(0x00, 0x14);
	bias_write_byte(0x01, 0x12);
}

static void lcm_init(void);

/* display-test hooks for fastboot oem commands */
void borag_lcm_dj_bias_write(unsigned char reg, unsigned char val)
{
	bias_write_byte(reg, val);
}

void borag_lcm_dj_reinit(void)
{
	lcm_init_power();
	lcm_init();
}

static void lcm_suspend_power(void)
{
}

static void lcm_resume_power(void)
{
	lcm_init_power();
}

static void lcm_init(void)
{
	lcm_reset();
	lcm_read_reg_f6();
	push_table(NULL, init_setting, TABLE_SIZE(init_setting), 1);
	push_table(NULL, bl_level, TABLE_SIZE(bl_level), 1);
	LCM_LOGI("%s: done\n", __func__);
}

static void lcm_suspend(void)
{
	push_table(NULL, suspend_setting, TABLE_SIZE(suspend_setting), 1);
	MDELAY(10);
	lcm_gpio_out(LCM_BIAS_ENN_GPIO, 0);
	MDELAY(2);
	lcm_gpio_out(LCM_BIAS_ENP_GPIO, 0);
	MDELAY(2);
}

static void lcm_resume(void)
{
	lcm_init();
}

static unsigned int lcm_ata_check(unsigned char *buffer)
{
	return 0;
}

static void lcm_setbacklight_cmdq(void *handle, unsigned int level)
{
	if (level > 255)
		level = 255;

	bl_level[0].para_list[0] = level;
	LCM_LOGI("%s: backlight level = %d\n", __func__, level);
	push_table(handle, bl_level, TABLE_SIZE(bl_level), 1);
}

/* LK's disp_lcm_set_backlight() calls the legacy callback. */
static void lcm_setbacklight(unsigned int level)
{
	lcm_setbacklight_cmdq(NULL, level);
}

static unsigned int lcm_compare_id(void)
{
	unsigned int cmd = 0x00023700;
	unsigned char buffer[2] = {0};
	unsigned int id1, id3;

	lcm_reset();

	dsi_set_cmdq(&cmd, 1, 1);
	read_reg_v2(0xDC, buffer, 1);
	id3 = buffer[0];
	read_reg_v2(0xDA, buffer, 1);
	id1 = buffer[0];

	LCM_LOGI("%s: id1 = 0x%02x, id3 = 0x%02x\n", __func__, id1, id3);

	borag_lcm_probe_dj_id1 = id1;
	borag_lcm_probe_dj_id3 = id3;

	return id1 == MP_LCM_ID1 && id3 == MP_LCM_ID3;
}

LCM_DRIVER ontim_icnl9911c_hdplus_dsi_vdo_dj_lcm_drv = {
	.name = "ontim_icnl9911c_hdplus_dsi_vdo_dj",
	.set_util_funcs = lcm_set_util_funcs,
	.get_params = lcm_get_params,
	.init = lcm_init,
	.suspend = lcm_suspend,
	.resume = lcm_resume,
	.init_power = lcm_init_power,
	.resume_power = lcm_resume_power,
	.suspend_power = lcm_suspend_power,
	.compare_id = lcm_compare_id,
	.set_backlight = lcm_setbacklight,
	.set_backlight_cmdq = lcm_setbacklight_cmdq,
	.ata_check = lcm_ata_check,
};
