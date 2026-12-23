/*
 * FocalTech FT8006S-AN touch controller, SPI transport
 * (Motorola Moto E22 / borag, MT6765).
 *
 * Hardware from the Borag DTSI (cust_ontim_mt6765_touch_90hz.dtsi) and
 * the stock DTBO entry 0:
 *
 *   touch is a child of &spi2 (0x11012000), chip select 0
 *   spi-max-frequency = <9600000>
 *   SPI2 pads: GPIO17 = SPI2_MO, GPIO18 = SPI2_CLK,
 *              GPIO19 = SPI2_MI, GPIO20 = SPI2_CSB (function 2)
 *   reset GPIO174, IRQ GPIO0 (falling edge)
 *   supply vtouch = MT6357 VLDO28
 *
 * The FT8006S-AN has no flash: like the Motorola kernel driver, LK writes
 * the firmware into the chip's RAM through its boot ROM, starts it and
 * then polls register 0x01.
 */

#include <string.h>
#include <printf.h>
#include <platform/mt_typedefs.h>
#include <platform/mt_gpio.h>
#include <platform/timer.h>
#include <platform/upmu_common.h>
#include <spi.h>
#include <dev/tpd.h>
#include "tpd_focaltech.h"
#include "tpd_focaltech_fw.h"

/* ------------------------------------------------------------------ */
/* Hardware description                                               */
/* ------------------------------------------------------------------ */

#define FTS_SPI_REG_BASE	0x11012000	/* spi2 */
#define FTS_SPI_PAD_SELECT	0		/* all signals from SPI pads */
#define FTS_SPI_SPEED_HZ	4000000
#define FTS_SPI_MODE		0	/* SPI mode 0 */

#define FTS_SPI_RST_GPIO	GPIO174
#define FTS_SPI_INT_GPIO	GPIO0

/* SPI2 gate in the infra clock gating block (INFRA_PDN, bit 9). */
#define FTS_INFRA_CG2_CLR	((volatile unsigned int *)0x100010A8)
#define FTS_INFRA_CG2_SPI2	(1u << 9)

/* ------------------------------------------------------------------ */
/* FocalTech SPI protocol                                             */
/* ------------------------------------------------------------------ */

#define FTS_SPI_WRITE_CMD	0x00
#define FTS_SPI_READ_CMD	0xA0	/* read | data CRC enable */
#define FTS_SPI_DUMMY_BYTE	3
#define FTS_SPI_HDR_LEN		7	/* addr, ctrl, len hi/lo, 3 dummy */
#define FTS_SPI_RETRY		3
#define FTS_CS_HIGH_DELAY_US	150

#define FTS_CMD_START1		0x55
#define FTS_CMD_START2		0xAA
#define FTS_CMD_START_DELAY_MS	12
#define FTS_CMD_READ_ID		0x90
#define FTS_REG_CHIP_ID		0xA3
#define FTS_REG_CHIP_ID2	0x9F
#define FTS_FW_BOOT_TRIES	50	/* x 10 ms */

/* boot ROM commands (kernel focaltech_flash.c) */
#define FTS_ROM_SET_ADDR	0xAD
#define FTS_ROM_WRITE		0xAE
#define FTS_ROM_START_APP	0x08
#define FTS_ROM_ECC		0xCC
#define FTS_ROM_ECC_READ	0xCD
#define FTS_ROM_ECC_FINISH	0xCE
#define FTS_ROM_ECC_DONE	0xA5
#define FTS_DRAM_ADDR		0xD00000
#define FTS_CHUNK		1000	/* even, frame fits fts_spi_tx */

/* FT8006S_AN: FTS_CHIP_IDC is set, so the incell ID command length is 1 */
#define FTS_REG_TOUCH_DATA	0x01
#define FTS_ONE_TCH_LEN		6
#define FTS_MAX_POINTS		10
#define FTS_TOUCH_DATA_LEN	(FTS_MAX_POINTS * FTS_ONE_TCH_LEN + 2)
#define FTS_TOUCH_E_NUM		1
#define FTS_MAX_ID		0x0A

#define FTS_TOUCH_DOWN		0
#define FTS_TOUCH_UP		1
#define FTS_TOUCH_CONTACT	2

#define FTS_TOUCH_OFF_E_XH	0
#define FTS_TOUCH_OFF_XL	1
#define FTS_TOUCH_OFF_ID_YH	2
#define FTS_TOUCH_OFF_YL	3
#define FTS_TOUCH_OFF_PRE	4
#define FTS_TOUCH_OFF_AREA	5

#define FTS_EVENT_DEFAULT	0x00
#define FTS_EVENT_NUM		0x02
#define FTS_EVENT_FW_INIT	0x81

#define FTS_BRINGUP_TRIES	3

#define DIAG	g_tpd_diag

/*
 * Transfer buffers.  The SPI core switches to DMA above 32 bytes and
 * cleans/invalidates the cache around them, so they are static and cache
 * line aligned.  Firmware write frames are the largest.
 */
static u8 fts_spi_tx[1024] __attribute__((aligned(64)));
static u8 fts_spi_rx[1024] __attribute__((aligned(64)));

static int fts_spi_bus = -1;
static int fts_spi_ready;
static u32 fts_spi_pid;

/* ------------------------------------------------------------------ */
/* Low level bus access                                               */
/* ------------------------------------------------------------------ */

static int fts_spi_xfer(u32 len)
{
	struct spi_transfer xfer;
	int ret;

	if (fts_spi_bus < 0)
		return -1;

	memset(&xfer, 0, sizeof(xfer));
	xfer.tx_buf = fts_spi_tx;
	xfer.rx_buf = fts_spi_rx;
	xfer.len = len;
	xfer.speed_hz = FTS_SPI_SPEED_HZ;
	xfer.cs_change = 1;	/* frame finished: release CS */
	xfer.tick_delay = 0;

	ret = spi_sync(fts_spi_bus, &xfer);
	if (ret)
		DIAG.xfer_errors++;

	return ret;
}

static u16 fts_crc_kermit(const u8 *data, u32 len)
{
	u32 i, j;
	u16 crc = 0xFFFF;

	for (i = 0; i < len; i++) {
		crc ^= data[i];
		for (j = 0; j < 8; j++) {
			if (crc & 0x01)
				crc = (u16)((crc >> 1) ^ 0x8408);
			else
				crc = (u16)(crc >> 1);
		}
	}

	return crc;
}

/*
 * writebuf[0] = register address, writebuf[1..] = data.
 */
static int fts_write_buf(const u8 *writebuf, u32 writelen)
{
	u32 datalen, txlen, i;
	int ret = -1;

	if (!writebuf || !writelen || writelen > sizeof(fts_spi_tx))
		return -1;

	datalen = writelen - 1;
	if (FTS_SPI_HDR_LEN + datalen > sizeof(fts_spi_tx))
		return -1;

	/* a bare command has no dummy bytes */
	txlen = datalen ? FTS_SPI_HDR_LEN + datalen : 4;
	memset(fts_spi_tx, 0, txlen);
	fts_spi_tx[0] = writebuf[0];
	fts_spi_tx[1] = FTS_SPI_WRITE_CMD;
	fts_spi_tx[2] = (datalen >> 8) & 0xFF;
	fts_spi_tx[3] = datalen & 0xFF;
	if (datalen)
		memcpy(&fts_spi_tx[FTS_SPI_HDR_LEN], &writebuf[1], datalen);

	for (i = 0; i < FTS_SPI_RETRY; i++) {
		int xret = fts_spi_xfer(txlen);

		if (xret == 0 && (fts_spi_rx[3] & 0xA0) == 0) {
			ret = 0;
			break;
		}
		udelay(FTS_CS_HIGH_DELAY_US);
	}

	udelay(FTS_CS_HIGH_DELAY_US);
	return ret;
}

/*
 * Read datalen bytes starting at register reg.  The chip appends a
 * 2-byte Kermit CRC (low byte first); payload starts at rx[7].
 */
static int fts_read_regs(u8 reg, u8 *data, u32 datalen)
{
	u32 txlen, i;
	int ret = -1;

	if (!data || !datalen)
		return -1;

	txlen = FTS_SPI_HDR_LEN + datalen + 2;
	if (txlen > sizeof(fts_spi_tx))
		return -1;

	for (i = 0; i < FTS_SPI_RETRY; i++) {
		u16 crc_calc, crc_read;

		memset(fts_spi_tx, 0, txlen);
		fts_spi_tx[0] = reg;
		fts_spi_tx[1] = FTS_SPI_READ_CMD;
		fts_spi_tx[2] = (datalen >> 8) & 0xFF;
		fts_spi_tx[3] = datalen & 0xFF;

		if (fts_spi_xfer(txlen)) {
			udelay(FTS_CS_HIGH_DELAY_US);
			continue;
		}

		if (fts_spi_rx[3] & 0xA0) {
			udelay(FTS_CS_HIGH_DELAY_US);
			continue;
		}

		crc_calc = fts_crc_kermit(&fts_spi_rx[FTS_SPI_HDR_LEN], datalen);
		crc_read = (u16)((fts_spi_rx[FTS_SPI_HDR_LEN + datalen + 1] << 8) |
				 fts_spi_rx[FTS_SPI_HDR_LEN + datalen]);
		if (crc_calc != crc_read) {
			DIAG.bad_frames++;
			udelay(FTS_CS_HIGH_DELAY_US);
			continue;
		}

		memcpy(data, &fts_spi_rx[FTS_SPI_HDR_LEN], datalen);
		ret = 0;
		break;
	}

	return ret;
}

/* ------------------------------------------------------------------ */
/* Reset, power, pads                                                 */
/* ------------------------------------------------------------------ */

static int fts_int_level(void)
{
	return mt_get_gpio_in(FTS_SPI_INT_GPIO);
}

static void fts_hw_reset(void)
{
	mt_set_gpio_mode(FTS_SPI_RST_GPIO, GPIO_MODE_GPIO);
	mt_set_gpio_dir(FTS_SPI_RST_GPIO, GPIO_DIR_OUT);

	mt_set_gpio_out(FTS_SPI_RST_GPIO, GPIO_OUT_ZERO);
	mdelay(1);
	mt_set_gpio_out(FTS_SPI_RST_GPIO, GPIO_OUT_ONE);
}

static void fts_pads_init(void)
{
	/* Open the SPI2 clock gate first. */
	mt_reg_sync_writel(FTS_INFRA_CG2_SPI2, FTS_INFRA_CG2_CLR);

	/* Pad directions / pulls follow the Borag DWS. */
	mt_set_gpio_mode(GPIO17, GPIO_MODE_02);	/* SPI2_MO  */
	mt_set_gpio_dir(GPIO17, GPIO_DIR_OUT);
	mt_set_gpio_pull_enable(GPIO17, GPIO_PULL_ENABLE);
	mt_set_gpio_pull_select(GPIO17, GPIO_PULL_DOWN);
	mt_set_gpio_out(GPIO17, GPIO_OUT_ZERO);

	mt_set_gpio_mode(GPIO18, GPIO_MODE_02);	/* SPI2_CLK */
	mt_set_gpio_dir(GPIO18, GPIO_DIR_OUT);
	mt_set_gpio_pull_enable(GPIO18, GPIO_PULL_ENABLE);
	mt_set_gpio_pull_select(GPIO18, GPIO_PULL_UP);

	mt_set_gpio_mode(GPIO19, GPIO_MODE_02);	/* SPI2_MI  */
	mt_set_gpio_dir(GPIO19, GPIO_DIR_IN);
	mt_set_gpio_pull_enable(GPIO19, GPIO_PULL_ENABLE);
	mt_set_gpio_pull_select(GPIO19, GPIO_PULL_DOWN);

	mt_set_gpio_mode(GPIO20, GPIO_MODE_02);	/* SPI2_CSB */
	mt_set_gpio_dir(GPIO20, GPIO_DIR_OUT);
	mt_set_gpio_pull_enable(GPIO20, GPIO_PULL_DISABLE);
	mt_set_gpio_out(GPIO20, GPIO_OUT_ONE);

	/* Interrupt line (GPIO0) as pulled-up input. */
	mt_set_gpio_mode(FTS_SPI_INT_GPIO, GPIO_MODE_GPIO);
	mt_set_gpio_dir(FTS_SPI_INT_GPIO, GPIO_DIR_IN);
	mt_set_gpio_pull_enable(FTS_SPI_INT_GPIO, GPIO_PULL_ENABLE);
	mt_set_gpio_pull_select(FTS_SPI_INT_GPIO, GPIO_PULL_UP);

	/* Reset line (GPIO174) as output, initially released. */
	mt_set_gpio_mode(FTS_SPI_RST_GPIO, GPIO_MODE_GPIO);
	mt_set_gpio_dir(FTS_SPI_RST_GPIO, GPIO_DIR_OUT);
	mt_set_gpio_out(FTS_SPI_RST_GPIO, GPIO_OUT_ONE);
}

static void fts_power_init(void)
{
	/*
	 * The touch supply is MT6357 VLDO28 (regulator-name "vldo28"),
	 * marked regulator-default-on in the stock DT and referenced as
	 * vtouch-supply by the touch node.  LK has no regulator framework,
	 * so make sure the rail is enabled before resetting the chip.
	 */
	pmic_set_register_value(PMIC_RG_LDO_VLDO28_EN_0, 1);
	mdelay(5);
}

/* ------------------------------------------------------------------ */
/* Probe                                                              */
/* ------------------------------------------------------------------ */

/* Ask the running firmware for its ID (kernel fts_wait_tp_to_valid()). */
static int fts_read_fw_id(u32 *id_out)
{
	u8 idh = 0, idl = 0;

	if (fts_read_regs(FTS_REG_CHIP_ID, &idh, 1) ||
	    fts_read_regs(FTS_REG_CHIP_ID2, &idl, 1))
		return -1;

	DIAG.id_raw[0] = idh;
	DIAG.id_raw[1] = idl;

	if (idh != 0xF0)
		return -1;

	*id_out = ((u32)idh << 8) | idl;
	return 0;
}

static int fts_write_cmd(u8 cmd)
{
	return fts_write_buf(&cmd, 1);
}

/* Reset into the boot ROM and check its ID (0xF0 0xC6, or 0xD6). */
static int fts_enter_boot(u32 delay_ms)
{
	u8 id[2] = { 0 };
	int i;

	fts_hw_reset();
	mdelay(delay_ms);

	for (i = 0; i < 3; i++) {
		if (fts_write_cmd(FTS_CMD_START1))
			continue;
		mdelay(8);
		if (fts_read_regs(FTS_CMD_READ_ID, id, sizeof(id)))
			continue;
		DIAG.id_raw[0] = id[0];
		DIAG.id_raw[1] = id[1];
		if (id[0] == 0xF0 && (id[1] == 0xC6 || id[1] == 0xD6))
			return 0;
	}

	return -1;
}

static int fts_ram_write(u32 addr, const u8 *data, u32 len)
{
	static u8 frame[FTS_CHUNK + 1];
	u32 n;

	while (len) {
		n = len > FTS_CHUNK ? FTS_CHUNK : len;

		frame[0] = FTS_ROM_SET_ADDR;
		frame[1] = addr >> 16;
		frame[2] = addr >> 8;
		frame[3] = addr;
		if (fts_write_buf(frame, 4))
			return -1;

		frame[0] = FTS_ROM_WRITE;
		memcpy(&frame[1], data, n);
		if (fts_write_buf(frame, n + 1))
			return -1;

		addr += n;
		data += n;
		len -= n;
	}

	return 0;
}

/* Compare the boot ROM's checksum of what was written with our own. */
static int fts_ram_check(const u8 *data, u32 len)
{
	u8 cmd[7] = { FTS_ROM_ECC, 0, 0, 0, len >> 16, len >> 8, len };
	u8 val[2] = { 0 };
	u16 ecc = 0;
	u32 i, j;

	for (i = 0; i < len; i += 2) {
		ecc ^= (data[i] << 8) | data[i + 1];
		for (j = 0; j < 16; j++)
			ecc = (ecc & 1) ? (ecc >> 1) ^ 0x8408 : ecc >> 1;
	}

	if (fts_write_buf(cmd, sizeof(cmd)))
		return -1;
	mdelay(2);

	for (i = 0; i < 100; i++) {
		if (!fts_read_regs(FTS_ROM_ECC_FINISH, val, 1) &&
		    val[0] == FTS_ROM_ECC_DONE)
			break;
		mdelay(1);
	}

	if (i == 100 || fts_read_regs(FTS_ROM_ECC_READ, val, sizeof(val)))
		return -1;

	dprintf(CRITICAL, "tpd: ft8006s ram ecc %02x%02x want %04x\n",
		val[0], val[1], ecc);

	return ((val[0] << 8) | val[1]) == ecc ? 0 : -1;
}

/* Download the firmware, start it and wait until it answers. */
static int fts_load_firmware(int attempt, u32 *id_out)
{
	const u8 *dram = fts_fw + FTS_FW_PRAM_SIZE;
	int i;

	DIAG.stage = TPD_STAGE_RESET;
	if (fts_enter_boot(8 + attempt))
		return -1;

	DIAG.stage = TPD_STAGE_LINK;
	if (fts_ram_write(0, fts_fw, FTS_FW_PRAM_SIZE) ||
	    fts_ram_check(fts_fw, FTS_FW_PRAM_SIZE) ||
	    fts_ram_write(FTS_DRAM_ADDR, dram, FTS_FW_DRAM_SIZE) ||
	    fts_ram_check(dram, FTS_FW_DRAM_SIZE) ||
	    fts_write_cmd(FTS_ROM_START_APP))
		return -1;

	for (i = 0; i < FTS_FW_BOOT_TRIES; i++) {
		mdelay(10);
		if (!fts_read_fw_id(id_out))
			return 0;
	}

	return -1;
}
/* Raw last frame and bus state, for bring-up over "oem dump_pllk_log". */
static void fts_dump_link(const char *what)
{
	const u8 *r = fts_spi_rx;

	dprintf(CRITICAL,
		"tpd: %s rx %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
		what, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9]);
	dprintf(CRITICAL,
		"tpd: int=%d rst=%d vldo28=%d cg2=0x%x cmd=0x%x mode=%d%d%d%d\n",
		fts_int_level(), mt_get_gpio_out(FTS_SPI_RST_GPIO),
		(int)pmic_get_register_value(PMIC_RG_LDO_VLDO28_EN_0),
		*(volatile unsigned int *)0x100010AC,
		*(volatile unsigned int *)(FTS_SPI_REG_BASE + 0x18),
		mt_get_gpio_mode(GPIO17), mt_get_gpio_mode(GPIO18),
		mt_get_gpio_mode(GPIO19), mt_get_gpio_mode(GPIO20));
}

u32 focaltech_spi_tpd_product_id(void)
{
	return fts_spi_pid;
}

int focaltech_spi_tpd_probe(u32 *product_id)
{
	struct mtk_spi_bus_config cfg;
	int attempt;
	u32 chip_id = 0;

	fts_spi_ready = 0;
	fts_spi_pid = 0;

	memset(&DIAG, 0, sizeof(DIAG));
	DIAG.last_cnt = 0xff;

	DIAG.stage = TPD_STAGE_PADS;
	fts_power_init();
	fts_pads_init();

	if (fts_spi_bus < 0) {
		DIAG.stage = TPD_STAGE_SPI;

		memset(&cfg, 0, sizeof(cfg));
		cfg.spi_mode = FTS_SPI_MODE;
		cfg.tick_delay = 0;
		cfg.msb_first = 1;

		fts_spi_bus = init_spi_bus_by_reg(FTS_SPI_REG_BASE,
						  FTS_SPI_PAD_SELECT, &cfg);
		if (fts_spi_bus < 0) {
			dprintf(CRITICAL, "tpd: spi2 registration failed\n");
			DIAG.err = TPD_ERR_NO_SPI;
			return -1;
		}
	}

	for (attempt = 1; attempt <= FTS_BRINGUP_TRIES; attempt++) {
		DIAG.attempts = attempt;
		DIAG.err = TPD_ERR_NONE;

		if (fts_load_firmware(attempt, &chip_id) == 0) {
			DIAG.id = chip_id;
			DIAG.link_ok = 1;
			break;
		}
		fts_dump_link("load");

		DIAG.err = TPD_ERR_NO_CHIP;
		dprintf(CRITICAL, "tpd: ft8006s no answer (attempt %d)\n",
			attempt);
	}

	if (!DIAG.link_ok) {
		DIAG.err = TPD_ERR_NO_CHIP;
		dprintf(CRITICAL, "tpd: ft8006s not found on spi2\n");
		return -1;
	}

	DIAG.stage = TPD_STAGE_READY;
	DIAG.err = TPD_ERR_NONE;
	fts_spi_pid = chip_id;
	fts_spi_ready = 1;

	if (product_id)
		*product_id = chip_id;

	dprintf(CRITICAL, "tpd: ft8006s ready on spi2 (id 0x%x)\n", chip_id);
	return 0;
}

/* ------------------------------------------------------------------ */
/* Touch report parsing                                               */
/* ------------------------------------------------------------------ */

static int fts_is_event_down(u8 flag)
{
	return flag == FTS_TOUCH_DOWN || flag == FTS_TOUCH_CONTACT;
}

static int fts_parse_points(const u8 *buf, int max_points, int *x, int *y)
{
	int i;
	/* max_points is bounded by FTS_MAX_POINTS / FTS_TOUCH_DATA_LEN */

	for (i = 0; i < max_points; i++) {
		int base = FTS_ONE_TCH_LEN * i + 2;
		u8 e_xh, xl, id_yh, yl;
		u8 pointid, flag;
		int px, py;

		if (base + FTS_ONE_TCH_LEN > FTS_TOUCH_DATA_LEN)
			break;

		e_xh = buf[base + FTS_TOUCH_OFF_E_XH];
		xl   = buf[base + FTS_TOUCH_OFF_XL];
		id_yh = buf[base + FTS_TOUCH_OFF_ID_YH];
		yl   = buf[base + FTS_TOUCH_OFF_YL];

		pointid = id_yh >> 4;
		if (pointid >= FTS_MAX_ID)
			break;
		if (pointid >= FTS_MAX_POINTS) {
			DIAG.bad_frames++;
			return -1;
		}

		flag = e_xh >> 6;
		px = ((e_xh & 0x0F) << 8) + xl;
		py = ((id_yh & 0x0F) << 8) + yl;

		if (!fts_is_event_down(flag))
			continue;

		DIAG.raw_x = px;
		DIAG.raw_y = py;
		*x = px;
		*y = py;
		DIAG.touch_frames++;
		return 1;
	}

	return 0;
}

int focaltech_spi_tpd_read_event(int *x, int *y)
{
	u8 buf[FTS_TOUCH_DATA_LEN];
	u8 type, finger_num;
	int ret;

	if (!fts_spi_ready)
		return -1;

	DIAG.int_level = fts_int_level();

	if (fts_read_regs(FTS_REG_TOUCH_DATA, buf, sizeof(buf))) {
		DIAG.xfer_errors++;
		return -1;
	}

	DIAG.frames++;
	DIAG.last_cnt = buf[FTS_TOUCH_E_NUM];

	/* ESD / firmware-not-running patterns */
	if (buf[1] == 0xFF && buf[2] == 0xFF &&
	    buf[3] == 0xFF && buf[4] == 0xFF) {
		DIAG.zero_frames++;
		return 0;
	}

	type = (buf[FTS_TOUCH_E_NUM] >> 4) & 0x0F;
	finger_num = buf[FTS_TOUCH_E_NUM] & 0x0F;

	if (type == FTS_EVENT_DEFAULT) {
		if (finger_num > FTS_MAX_POINTS) {
			DIAG.bad_frames++;
			return 0;
		}
		if (finger_num == 0) {
			DIAG.idle_frames++;
			return 0;
		}

		ret = fts_parse_points(buf, FTS_MAX_POINTS, x, y);
		if (ret <= 0) {
			if (ret == 0)
				DIAG.idle_frames++;
			else
				DIAG.bad_frames++;
			return 0;
		}
		return 1;
	}

	if (type == FTS_EVENT_NUM) {
		int event_num = buf[FTS_TOUCH_E_NUM] & 0x0F;

		if (!event_num || event_num > FTS_MAX_POINTS) {
			DIAG.bad_frames++;
			return 0;
		}

		ret = fts_parse_points(buf, event_num, x, y);
		if (ret <= 0) {
			if (ret == 0)
				DIAG.idle_frames++;
			else
				DIAG.bad_frames++;
			return 0;
		}
		return 1;
	}

	/* Gesture / pen / extra messages are not used by the boot menu. */
	DIAG.idle_frames++;
	return 0;
}
