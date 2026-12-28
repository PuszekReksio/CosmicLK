#include <platform/mt_typedefs.h>
#include <platform/mt_i2c.h>
#include <platform/errno.h>
#include <platform/mt_gpt.h>
#include <platform/mt6370_pmu_fled.h>
#include <printf.h>

#define MT6370_FLED_FLEDEN		0x7E
#define MT6370_FLED_TORCH_EN	0x08
#define MT6370_FLED_STROBE_EN	0x04
#define MT6370_FLED_FLCS1		0x02
#define MT6370_FLED_FLCS2		0x01
#define MT6370_FLED1TORCTRL		0x75
#define MT6370_FLED1TOR_MASK	0x1F
#define MT6370_FLED1TOR_SEL		22	/* 25mA + 22*12.5mA = 300mA (DTB torch_cur) */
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

	/* torch current: sel 22 = 300mA */
	ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c,
		MT6370_FLED1TORCTRL, MT6370_FLED1TOR_MASK, MT6370_FLED1TOR_SEL);
	if (ret != I2C_OK)
		return -EIO;

	return 0;
}

int mt6370_fled_torch(int on)
{
	static int inited;
	int ret;

	if (!inited) {
		ret = mt6370_fled_init();
		if (ret)
			return ret;
		inited = 1;
	}

	if (on) {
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
			MT6370_FLED_FLEDEN, MT6370_FLED_TORCH_EN, MT6370_FLED_TORCH_EN);
		if (ret != I2C_OK)
			return -EIO;
		udelay(500);
	} else {
		ret = mt6370_fled_i2c_update_bits(&mt6370_fled_i2c, MT6370_FLED_FLEDEN,
			MT6370_FLED_FLCS1 | MT6370_FLED_TORCH_EN, 0);
		if (ret != I2C_OK)
			return -EIO;
	}

	return 0;
}
