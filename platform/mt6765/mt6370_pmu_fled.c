#include <platform/mt_typedefs.h>
#include <platform/errno.h>
#include <platform/mt_gpt.h>
#include <platform/mt6370_pmu_fled.h>
#include <printf.h>

/* BORAG_VOLDN_FASTBOOT is defined only in project/borag.mk (borag-only gate). */
#ifdef BORAG_VOLDN_FASTBOOT
#include <platform/mt_gpio.h>
#include <platform/mt_pwm.h>

/* ENM PWM divider (OLD mode, DATA_WIDTH=100): CLK_DIV8 on the 26MHz
 * block clock gives ~32.5kHz; adjust here if HW needs another rate. */
#define MT6370_FLED_PWM_DIV	CLK_DIV8

static int pwm_on;

/* PWM1 OLD-mode config, pattern from brightness_set_pwm() in
 * platform/mt6765/mt_leds.c (only DATA_WIDTH/THRESH differ here). */
static void mt6370_fled_pwm_set(int pct)
{
	struct pwm_spec_config pwm_setting;

	pwm_setting.pwm_no = PWM1;
	pwm_setting.intr = 0;
	pwm_setting.mode = PWM_MODE_OLD;
	pwm_setting.pmic_pad = 0;
	pwm_setting.clk_div = MT6370_FLED_PWM_DIV;
	pwm_setting.clk_src = PWM_CLK_OLD_MODE_BLOCK;
	pwm_setting.pwm_mode.PWM_MODE_OLD_REGS.IDLE_VALUE = 0;
	pwm_setting.pwm_mode.PWM_MODE_OLD_REGS.GUARD_VALUE = 0;
	pwm_setting.pwm_mode.PWM_MODE_OLD_REGS.GDURATION = 0;
	pwm_setting.pwm_mode.PWM_MODE_OLD_REGS.WAVE_NUM = 0;
	pwm_setting.pwm_mode.PWM_MODE_OLD_REGS.DATA_WIDTH = 100;
	pwm_setting.pwm_mode.PWM_MODE_OLD_REGS.THRESH = pct;
	pwm_set_spec_config(&pwm_setting);
}
#else
#include <platform/mt_i2c.h>

#define MT6370_FLED_FLEDEN		0x7E
#define MT6370_FLED_TORCH_EN	0x08
#define MT6370_FLED_STROBE_EN	0x04
#define MT6370_FLED_FLCS1		0x02
#define MT6370_FLED_FLCS2		0x01
#define MT6370_FLED1TORCTRL		0x75
#define MT6370_FLED1TOR_MASK	0x1F
#define MT6370_FLED1TOR_SEL		22	/* max sel: 25mA + 22*12.5mA = 300mA (DTB torch_cur) */
#define MT6370_FLEDVMIDTRKCTRL1	0x7A
#define MT6370_FLEDVMID_FIXED	0x40	/* bit6: fixed-mode */

static struct mt_i2c_t mt6370_fled_i2c = {
	.id = I2C_APPM,
	.addr = 0x34,
	.mode = HS_MODE,
	.speed = 3400,
	.pushpull = true,
};

/* ========================= */
/* I2C operations */
/* ========================= */
static int mt6370_fled_i2c_write_byte(struct mt_i2c_t *i2c, u8 cmd, u8 data)
{
	unsigned int ret = I2C_OK;
	unsigned char write_buf[2] = {cmd, data};

	ret = i2c_write(i2c, write_buf, 2);

	if (ret != I2C_OK)
		dprintf(CRITICAL, "%s: I2CW[0x%02X] = 0x%02X failed, code = %d\n",
			__func__, cmd, data, ret);
	else
		dprintf(INFO, "%s: I2CW[0x%02X] = 0x%02X\n",
			__func__, cmd, data);

	return ret;
}

static int mt6370_fled_i2c_read_byte(struct mt_i2c_t *i2c, u8 cmd, u8 *data)
{
	int ret = I2C_OK;
	u8 ret_data = cmd;

	ret = i2c_write_read(i2c, &ret_data, 1, 1);

	if (ret != I2C_OK)
		dprintf(CRITICAL, "%s: I2CR[0x%02X] failed, code = %d\n",
			__func__, cmd, ret);
	else {
		dprintf(INFO, "%s: I2CR[0x%02X] = 0x%02X\n",
			__func__, cmd, ret_data);
		*data = ret_data;
	}

	return ret;
}

static int mt6370_fled_i2c_update_bits(struct mt_i2c_t *i2c, u8 cmd,
	u8 mask, u8 data)
{
	int ret = 0;
	u8 reg_data = 0;

	ret = mt6370_fled_i2c_read_byte(i2c, cmd, &reg_data);
	if (ret != I2C_OK)
		return ret;

	reg_data &= ~mask;
	reg_data |= (data & mask);

	return mt6370_fled_i2c_write_byte(i2c, cmd, reg_data);
}

static int mt6370_fled_init(void)
{
	int ret;

	/* fixed VMID mode */
	ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c,
		MT6370_FLEDVMIDTRKCTRL1, MT6370_FLEDVMID_FIXED, 0);
	if (ret != I2C_OK)
		return -EIO;

	return 0;
}
#endif /* BORAG_VOLDN_FASTBOOT */

/*
 * Borag: the flash LED is an OCP8135B (boost, no I2C, current set by
 * RM/RF resistors), driven by GPIO151 (ENF, flash enable) and GPIO90
 * (ENM, movie/torch enable) per cust_mt6765_camera.dtsi. The MT6370
 * FLED1 channel has no LED wired on borag, so it cannot drive the
 * torch there. ENF=0 with ENM high is the OCP8135B movie-mode state;
 * ENM is then muxed to PWM1 (OLD mode, WIDTH=100) with THRESH=percent
 * (clamped 5..100) to dim it (kernel torch uses ENM PWM duty 12).
 */
int mt6370_fled_torch(int on, int percent)
{
#ifdef BORAG_VOLDN_FASTBOOT
	int pct = percent;

	if (on) {
		if (pct < 5)
			pct = 5;
		else if (pct > 100)
			pct = 100;

		if (!pwm_on) {
			mt_set_gpio_mode(GPIO151, GPIO_MODE_00);
			mt_set_gpio_dir(GPIO151, GPIO_DIR_OUT);
			mt_set_gpio_out(GPIO151, 0);
			mt_set_gpio_mode(GPIO90, GPIO_MODE_00);
			mt_set_gpio_dir(GPIO90, GPIO_DIR_OUT);
			mt_set_gpio_out(GPIO90, 1);
			mdelay(6);
			mt_set_gpio_mode(GPIO90, GPIO_MODE_02);
			pwm_on = 1;
		}
		mt6370_fled_pwm_set(pct);
	} else {
		mt_pwm_disable(PWM1, 0);
		mt_set_gpio_mode(GPIO90, GPIO_MODE_00);
		mt_set_gpio_out(GPIO90, 0);
		mt_set_gpio_out(GPIO151, 0);
		pwm_on = 0;
	}
	return 0;
#else
	static int inited;
	static int torch_on_state;
	int ret;
	int sel;

	if (!inited) {
		ret = mt6370_fled_init();
		if (ret)
			return ret;
		inited = 1;
	}

	if (on) {
		int pct = percent;

		if (pct < 5)
			pct = 5;
		else if (pct > 100)
			pct = 100;
		sel = pct * MT6370_FLED1TOR_SEL / 100;
		if (sel < 0)
			sel = 0;
		else if (sel > MT6370_FLED1TOR_SEL)
			sel = MT6370_FLED1TOR_SEL;

		if (torch_on_state) {
			/* live power change: update torch current only */
			ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c,
				MT6370_FLED1TORCTRL, MT6370_FLED1TOR_MASK, sel);
			if (ret != I2C_OK)
				return -EIO;
		} else {
			/* vendor TORCH sequence: never torch+strobe together */
			ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c,
				MT6370_FLED_FLEDEN, MT6370_FLED_STROBE_EN, 0);
			if (ret != I2C_OK)
				return -EIO;
			udelay(500);
			ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c,
				MT6370_FLED_FLEDEN, MT6370_FLED_FLCS1, MT6370_FLED_FLCS1);
			if (ret != I2C_OK)
				return -EIO;
			ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c,
				MT6370_FLED1TORCTRL, MT6370_FLED1TOR_MASK, sel);
			if (ret != I2C_OK)
				return -EIO;
			ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c,
				MT6370_FLED_FLEDEN, MT6370_FLED_TORCH_EN, MT6370_FLED_TORCH_EN);
			if (ret != I2C_OK)
				return -EIO;
			udelay(500);
			torch_on_state = 1;
		}
	} else {
		ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c, MT6370_FLED_FLEDEN,
			MT6370_FLED_FLCS1 | MT6370_FLED_TORCH_EN, 0);
		if (ret != I2C_OK)
			return -EIO;
		torch_on_state = 0;
	}

	return 0;
#endif
}
