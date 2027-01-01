/*
 * Chipone ICNL9911C touch, SPI transport (Motorola Moto E22 / borag, MT6765).
 *
 *   SPI2 (0x11012000, CS0), mode 0, MSB first, 4 MHz
 *   GPIO17 = MO, GPIO18 = CLK, GPIO19 = MI, GPIO20 = CSB
 *   reset GPIO174 (pulsed by the LCM driver), IRQ GPIO0
 *
 * The controller has no flash: after every reset the firmware has to be
 * written to its RAM (program mode), then LK polls it (normal mode).
 *
 * Program mode frames carry a 24-bit big endian address:
 *   write  : 60, addr[23:16], addr[15:8], addr[7:0], data...
 *   read   : 61, addr..., 1 dummy  -> data from byte 5
 *
 * Register read in normal mode is two frames:
 *   command: F1, reg_lo, reg_hi, len_lo, len_hi, crc_lo, crc_hi
 *   data   : F1, 0...  -> payload, crc_lo, crc_hi
 */

#include <string.h>
#include <printf.h>
#include <platform/mt_typedefs.h>
#include <platform/mt_gpio.h>
#include <platform/timer.h>
#include <spi.h>
#include "tpd_chipone.h"
#include "tpd_chipone_fw.h"
#include "tpd_chipone_fw_boe.h"

extern const char *mt_disp_get_lcm_id(void);

/* The BOE panel uses a different ICNL9911C firmware than the DJ panel. */
static int cts_panel_is_boe(void)
{
	const char *lcm = mt_disp_get_lcm_id();

	return !(lcm && strcmp(lcm, "ontim_icnl9911c_hdplus_dsi_vdo_dj") == 0);
}

#define CTS_SPI_REG_BASE	0x11012000	/* spi2 */
#define CTS_SPI_SPEED_HZ	4000000
#define CTS_RST_GPIO		GPIO174
#define CTS_INT_GPIO		GPIO0

/* SPI2 gate: INFRA IFR4 clear register, bit 9. */
#define CTS_INFRA_CG_CLR	((volatile unsigned int *)0x100010A8)
#define CTS_INFRA_CG_SPI2	(1u << 9)

#define CTS_ADDR_WRITE		0xF0
#define CTS_ADDR_READ		(0xF0 | 0x01)
#define CTS_CMD_LEN		7
#define CTS_CMD_TO_DATA_US	100
#define CTS_RETRY		3

#define CTS_REG_CHIP_TYPE	0x000A
#define CTS_REG_VERSION		0x000C
#define CTS_REG_TOUCH_INFO	0x1000
#define CTS_FWID_ICNL9911C	0x9954

/* program mode */
#define CTS_PROG_WRITE		0x60
#define CTS_PROG_READ		0x61
#define CTS_HW_REG_HWID		0x30000
#define CTS_HW_REG_RESET_CFG	0x30008
#define CTS_HW_REG_BOOT_MODE	0x30010
#define CTS_HW_REG_CUR_MODE	0x30011
#define CTS_HW_REG_DIVA		0x30033
#define CTS_SF_SRAM_ADDR	0x34008
#define CTS_SF_DATA_LENGTH	0x3400C
#define CTS_SF_CRC_RESULT	0x3401C
#define CTS_SF_SRAM_CRC_START	0x34020
#define CTS_SF_BUSY		0x34024
#define CTS_HWID_ICNL9911C	0x991110
#define CTS_MODE_SRAM		3
#define CTS_MODE_SPI_PROGRAM	5

/* one FIFO/DMA packet, so CS stays low for the whole frame */
#define CTS_FRAME_MAX		1024
#define CTS_CHUNK		(CTS_FRAME_MAX - 4)

/* vkey state, count, then 10 x {id, x le16, y le16, pressure, event} */
#define CTS_MAX_POINTS		10
#define CTS_POINT_LEN		7
#define CTS_TOUCH_LEN		(2 + CTS_MAX_POINTS * CTS_POINT_LEN)
#define CTS_EVENT_DOWN		1
#define CTS_EVENT_STAY		3

#define DIAG			g_tpd_diag

/* DMA is used above 32 bytes: keep the buffers cache line aligned. */
static u8 cts_tx[CTS_FRAME_MAX] __attribute__((aligned(64)));
static u8 cts_rx[CTS_FRAME_MAX] __attribute__((aligned(64)));

static int cts_bus = -1;
static int cts_ready;

/* CRC-32/MPEG-2 polynomial with a zero seed; the low 16 bits are used. */
static u16 cts_crc(const u8 *data, u32 len)
{
	u32 crc = 0;
	int i;

	while (len--) {
		crc ^= (u32)*data++ << 24;
		for (i = 0; i < 8; i++)
			crc = (crc & 0x80000000u) ?
				(crc << 1) ^ 0x04C11DB7u : crc << 1;
	}

	return (u16)crc;
}

/* CRC-16 (poly 0x8005, zero seed) used by the stock TCS command protocol. */
static u16 cts_crc16(const u8 *data, u32 len)
{
	u16 crc = 0;
	int i;

	while (len--) {
		crc ^= (u16)*data++ << 8;
		for (i = 0; i < 8; i++)
			crc = (crc & 0x8000u) ?
				(crc << 1) ^ 0x8005u : crc << 1;
	}

	return crc;
}

static int cts_xfer_cs(u32 len, int deassert)
{
	struct spi_transfer xfer;
	int ret;

	memset(&xfer, 0, sizeof(xfer));
	xfer.tx_buf = cts_tx;
	xfer.rx_buf = cts_rx;
	xfer.len = len;
	xfer.speed_hz = CTS_SPI_SPEED_HZ;
	/* 0 keeps CS asserted (PAUSE_EN), matching one spi_message with
	 * two transfers in the stock kernel driver. */
	xfer.cs_change = deassert ? 1 : 0;

	ret = spi_sync(cts_bus, &xfer);
	if (ret)
		DIAG.xfer_errors++;

	return ret;
}

static int cts_xfer(u32 len)
{
	return cts_xfer_cs(len, 1);
}

static int cts_read(u16 reg, u8 *data, u32 len)
{
	u16 crc;
	int i;

	if (len + 2 > sizeof(cts_tx))
		return -1;

	for (i = 0; i < CTS_RETRY; i++) {
		memset(cts_tx, 0, len + 2 > CTS_CMD_LEN ? len + 2 : CTS_CMD_LEN);
		cts_tx[0] = CTS_ADDR_READ;
		cts_tx[1] = reg & 0xFF;
		cts_tx[2] = reg >> 8;
		cts_tx[3] = len & 0xFF;
		cts_tx[4] = len >> 8;
		crc = cts_crc(cts_tx, 5);
		cts_tx[5] = crc & 0xFF;
		cts_tx[6] = crc >> 8;
		if (cts_xfer(CTS_CMD_LEN))
			continue;

		udelay(CTS_CMD_TO_DATA_US);
		memset(cts_tx, 0, CTS_CMD_LEN);
		cts_tx[0] = CTS_ADDR_READ;
		if (cts_xfer(len + 2))
			continue;

		crc = (u16)(cts_rx[len] | (cts_rx[len + 1] << 8));
		if (crc != cts_crc(cts_rx, len)) {
			DIAG.bad_frames++;
			continue;
		}

		memcpy(data, cts_rx, len);
		return 0;
	}

	return -1;
}

/* Normal-mode register write (cts_plat_spi_write in the stock kernel):
 *   F0, reg_lo, reg_hi, len_lo, len_hi, crc32(head)_lo/hi, data..., crc32(data)_lo/hi
 */
static int cts_write(u16 reg, const u8 *data, u32 len)
{
	u16 crc;
	int i;

	if (!data || len < 1 || len + 9 > sizeof(cts_tx))
		return -1;

	for (i = 0; i < CTS_RETRY; i++) {
		memset(cts_tx, 0, len + 9);
		cts_tx[0] = CTS_ADDR_WRITE;
		cts_tx[1] = reg & 0xFF;
		cts_tx[2] = reg >> 8;
		cts_tx[3] = len & 0xFF;
		cts_tx[4] = len >> 8;
		crc = cts_crc(cts_tx, 5);
		cts_tx[5] = crc & 0xFF;
		cts_tx[6] = crc >> 8;
		memcpy(&cts_tx[7], data, len);
		crc = cts_crc(data, len);
		cts_tx[7 + len] = crc & 0xFF;
		cts_tx[8 + len] = crc >> 8;
		if (cts_xfer(len + 9))
			continue;

		udelay(10 * len);
		return 0;
	}

	return -1;
}

static void cts_prog_addr(u8 cmd, u32 addr)
{
	cts_tx[0] = cmd;
	cts_tx[1] = addr >> 16;
	cts_tx[2] = addr >> 8;
	cts_tx[3] = addr;
}

static int cts_prog_write(u32 addr, const u8 *data, u32 len)
{
	u32 n;

	while (len) {
		n = len > CTS_CHUNK ? CTS_CHUNK : len;
		cts_prog_addr(CTS_PROG_WRITE, addr);
		memcpy(&cts_tx[4], data, n);
		if (cts_xfer(n + 4))
			return -1;
		addr += n;
		data += n;
		len -= n;
	}

	return 0;
}

static int cts_prog_writeb(u32 addr, u8 val)
{
	return cts_prog_write(addr, &val, 1);
}

static int cts_prog_writel(u32 addr, u32 val)
{
	u8 buf[4] = { val, val >> 8, val >> 16, val >> 24 };

	return cts_prog_write(addr, buf, sizeof(buf));
}

/* len <= 4; returns 0 on SPI failure */
static u32 cts_prog_read(u32 addr, u32 len)
{
	u32 val = 0;
	u32 i;

	memset(cts_tx, 0, len + 5);
	cts_prog_addr(CTS_PROG_READ, addr);
	if (cts_xfer(len + 5))
		return 0;

	for (i = 0; i < len; i++)
		val |= (u32)cts_rx[5 + i] << (8 * i);

	return val;
}

static void cts_pads_init(void)
{
	mt_reg_sync_writel(CTS_INFRA_CG_SPI2, CTS_INFRA_CG_CLR);

	mt_set_gpio_mode(GPIO17, GPIO_MODE_02);	/* SPI2_MO  */
	mt_set_gpio_dir(GPIO17, GPIO_DIR_OUT);

	mt_set_gpio_mode(GPIO18, GPIO_MODE_02);	/* SPI2_CLK */
	mt_set_gpio_dir(GPIO18, GPIO_DIR_OUT);

	mt_set_gpio_mode(GPIO19, GPIO_MODE_02);	/* SPI2_MI  */
	mt_set_gpio_dir(GPIO19, GPIO_DIR_IN);
	mt_set_gpio_pull_enable(GPIO19, GPIO_PULL_ENABLE);
	mt_set_gpio_pull_select(GPIO19, GPIO_PULL_DOWN);

	mt_set_gpio_mode(GPIO20, GPIO_MODE_02);	/* SPI2_CSB */
	mt_set_gpio_dir(GPIO20, GPIO_DIR_OUT);

	mt_set_gpio_mode(CTS_INT_GPIO, GPIO_MODE_GPIO);
	mt_set_gpio_dir(CTS_INT_GPIO, GPIO_DIR_IN);
	mt_set_gpio_pull_enable(CTS_INT_GPIO, GPIO_PULL_ENABLE);
	mt_set_gpio_pull_select(CTS_INT_GPIO, GPIO_PULL_UP);
}

static void cts_reset(void)
{
	mt_set_gpio_mode(CTS_RST_GPIO, GPIO_MODE_GPIO);
	mt_set_gpio_dir(CTS_RST_GPIO, GPIO_DIR_OUT);
	mt_set_gpio_out(CTS_RST_GPIO, GPIO_OUT_ZERO);
	mdelay(1);
	mt_set_gpio_out(CTS_RST_GPIO, GPIO_OUT_ONE);
	mdelay(50);
}

/* Reset, write the firmware to RAM and start it. */
static int cts_load_firmware(void)
{
	static const u8 magic[] = { 0xCC, 0x33, 0x55, 0x5A };
	const u8 *fw;
	u32 fw_size, fw_crc, hwid, mode, crc;
	int boe = cts_panel_is_boe();
	int i;

	if (boe) {
		fw = cts_fw_boe;
		fw_size = CTS_BOE_FW_SIZE;
		fw_crc = CTS_BOE_FW_CRC;
	} else {
		fw = cts_fw;
		fw_size = CTS_FW_SIZE;
		fw_crc = CTS_FW_CRC;
	}

	DIAG.stage = TPD_STAGE_RESET;
	cts_reset();

	DIAG.stage = TPD_STAGE_LINK;
	memcpy(cts_tx, magic, sizeof(magic));
	if (cts_xfer(sizeof(magic)))
		return -1;

	mode = cts_prog_read(CTS_HW_REG_CUR_MODE, 1) & 7;
	hwid = cts_prog_read(CTS_HW_REG_HWID, 4) & 0xFFFFFFF0;
	dprintf(CRITICAL, "tpd: icnl9911c program mode %d hwid %06x\n",
		mode, hwid);
	if (mode != CTS_MODE_SPI_PROGRAM || hwid != CTS_HWID_ICNL9911C)
		return -1;

	/* HCLK and serial flash block setup, needed for the CRC engine */
	cts_prog_writeb(CTS_HW_REG_DIVA, 0x0C);
	cts_prog_writeb(CTS_HW_REG_RESET_CFG, 0xFB);
	mdelay(2);

	dprintf(CRITICAL, "tpd: icnl9911c loading %s firmware (%u bytes)\n",
		boe ? "boe" : "dj", fw_size);
	if (cts_prog_writel(0x00FFFC, fw_crc) ||
	    cts_prog_writel(0x00FFF8, fw_size) ||
	    cts_prog_write(0, fw, fw_size))
		return -1;

	cts_prog_writel(CTS_SF_SRAM_ADDR, 0);
	cts_prog_writel(CTS_SF_DATA_LENGTH, fw_size);
	cts_prog_writeb(CTS_SF_SRAM_CRC_START, 1);
	for (i = 0; i < 1000; i++) {
		mdelay(1);
		if (cts_prog_read(CTS_SF_BUSY, 1) == 0)
			break;
	}
	crc = cts_prog_read(CTS_SF_CRC_RESULT, 4);
	dprintf(CRITICAL, "tpd: icnl9911c ram crc %08x want %08x\n",
		crc, fw_crc);
	if (crc != fw_crc)
		return -1;

	cts_prog_writel(0x015FF0, 0xCC33555A);
	cts_prog_writel(0x015FF8, fw_crc);
	cts_prog_writel(0x015FFC, fw_size);
	if (cts_prog_writeb(CTS_HW_REG_BOOT_MODE, CTS_MODE_SRAM))
		return -1;
	mdelay(30);

	DIAG.fw_loaded = 1;
	return 0;
}

int chipone_spi_tpd_load_firmware(void)
{
	if (!cts_ready)
		return -1;
	return cts_load_firmware();
}

int chipone_spi_tpd_probe(u32 *product_id)
{
	struct mtk_spi_bus_config cfg;
	u8 id[2], ver[2];
	u32 fwid = 0;
	int attempt;

	cts_ready = 0;
	memset(&DIAG, 0, sizeof(DIAG));
	DIAG.last_cnt = 0xff;

	DIAG.stage = TPD_STAGE_PADS;
	cts_pads_init();

	if (cts_bus < 0) {
		DIAG.stage = TPD_STAGE_SPI;
		memset(&cfg, 0, sizeof(cfg));
		cfg.spi_mode = 0;
		cfg.msb_first = 1;
		cts_bus = init_spi_bus_by_reg(CTS_SPI_REG_BASE, 0, &cfg);
		if (cts_bus < 0) {
			DIAG.err = TPD_ERR_NO_SPI;
			return -1;
		}
	}

	/*
	 * The controller has no flash, so load the firmware matching the
	 * detected panel into SRAM on every LK boot.  Uploading the DJ image
	 * on a BOE panel shifts Y cyclically by -294 px; the old cold-boot
	 * fallback did exactly that.
	 */
	for (attempt = 1; attempt <= CTS_RETRY; attempt++) {
		DIAG.attempts = attempt;
		if (cts_load_firmware())
			continue;

		/* an all-zero reply has a valid CRC, so check the content */
		id[0] = id[1] = ver[0] = ver[1] = 0;
		if (!cts_read(CTS_REG_CHIP_TYPE, id, sizeof(id)) &&
		    !cts_read(CTS_REG_VERSION, ver, sizeof(ver))) {
			fwid = ((u32)id[0] << 8) | id[1];
			if (fwid || ver[0] || ver[1]) {
				dprintf(CRITICAL,
					"tpd: icnl9911c ready id %04x fw %02x%02x\n",
					fwid, ver[1], ver[0]);
				break;
			}
		}
	}

	DIAG.id = fwid;
	if (attempt > CTS_RETRY) {
		DIAG.err = TPD_ERR_NO_CHIP;
		return -1;
	}

	DIAG.link_ok = 1;
	DIAG.stage = TPD_STAGE_READY;
	DIAG.err = TPD_ERR_NONE;
	cts_ready = 1;
	if (product_id)
		*product_id = fwid;

	return 0;
}

int chipone_spi_tpd_dump_raw(u8 *buf, u32 len)
{
	if (!cts_ready || !buf || len > 200)
		return -1;
	return cts_read(CTS_REG_TOUCH_INFO, buf, len);
}

int chipone_spi_tpd_reg_read(u16 reg, u8 *buf, u32 len)
{
	if (!cts_ready || !buf || len > 200)
		return -1;
	return cts_read(reg, buf, len);
}

int chipone_spi_tpd_reg_write(u16 reg, const u8 *buf, u32 len)
{
	if (!cts_ready || !buf || len < 1 || len > 128)
		return -1;
	return cts_write(reg, buf, len);
}

static u8 tcs_last_ecode;
static u16 tcs_last_cmd;
static u16 tcs_last_crc_recv;
static u16 tcs_last_crc_calc;

void chipone_spi_tpd_tcs_status(u8 *ecode, u16 *cmd_recv,
				u16 *crc_recv, u16 *crc_calc)
{
	*ecode = tcs_last_ecode;
	*cmd_recv = tcs_last_cmd;
	*crc_recv = tcs_last_crc_recv;
	*crc_calc = tcs_last_crc_calc;
}

static int cts_xfer_rx(u32 len, int deassert)
{
	struct spi_transfer xfer;

	memset(cts_tx, 0, len > sizeof(cts_tx) ? sizeof(cts_tx) : len);
	memset(&xfer, 0, sizeof(xfer));
	xfer.tx_buf = cts_tx;
	xfer.rx_buf = cts_rx;
	xfer.len = len;
	xfer.speed_hz = CTS_SPI_SPEED_HZ;
	xfer.cs_change = deassert ? 1 : 0;

	if (spi_sync(cts_bus, &xfer)) {
		DIAG.xfer_errors++;
		return -1;
	}
	return 0;
}

/*
 * Stock TCS command framing (cts_tcs_spi_read / cts_tcs_spi_read_1_cs):
 *   7-byte head: F1, cmd_lo, cmd_hi, len_lo, len_hi, crc16_lo, crc16_hi
 *   one_cs : single transfer of max(7, len); crc16 at rx[len-2..len-1]
 *   two_cs : head, 100 us, pure rx of len + 5 (ecode, cmd, crc16)
 */
int chipone_spi_tpd_tcs_read(u16 cmd, u8 *data, u32 len, int one_cs)
{
	u16 crc;
	u32 rxlen;
	int i;

	if (!cts_ready || !data || len < 1 || (one_cs && len < 3) ||
	    len + 5 > sizeof(cts_tx))
		return -1;

	for (i = 0; i < CTS_RETRY; i++) {
		rxlen = one_cs ? (len > CTS_CMD_LEN ? len : CTS_CMD_LEN) : len + 5;
		memset(cts_tx, 0, rxlen);
		/* Stock cts_tcs_spi_read_pack() clears the TCS write bit (0x2000). */
		cmd &= ~0x2000u;
		cts_tx[0] = CTS_ADDR_READ;
		cts_tx[1] = cmd & 0xFF;
		cts_tx[2] = cmd >> 8;
		cts_tx[3] = len & 0xFF;
		cts_tx[4] = len >> 8;
		crc = cts_crc16(cts_tx, 5);
		cts_tx[5] = crc & 0xFF;
		cts_tx[6] = crc >> 8;

		if (one_cs) {
			if (cts_xfer(rxlen))
				continue;
			tcs_last_ecode = cts_rx[rxlen - 5];
			tcs_last_cmd = (u16)(cts_rx[rxlen - 4] |
					     (cts_rx[rxlen - 3] << 8));
			tcs_last_crc_calc = cts_crc16(cts_rx, rxlen - 2);
			tcs_last_crc_recv = (u16)(cts_rx[rxlen - 2] |
						  (cts_rx[rxlen - 1] << 8));
			if (tcs_last_crc_recv != tcs_last_crc_calc) {
				DIAG.bad_frames++;
				continue;
			}
		} else {
			/* Keep CS low between the command head and the pure RX
			 * frame (stock cts_tcs_spi_xtrans sends both transfers
			 * inside one spi_message). */
			if (cts_xfer_cs(CTS_CMD_LEN, 0))
				continue;
			udelay(CTS_CMD_TO_DATA_US);
			if (cts_xfer_rx(rxlen, 1))
				continue;
			tcs_last_ecode = cts_rx[rxlen - 5];
			tcs_last_cmd = (u16)(cts_rx[rxlen - 4] |
					     (cts_rx[rxlen - 3] << 8));
			tcs_last_crc_calc = cts_crc16(cts_rx, rxlen - 2);
			tcs_last_crc_recv = (u16)(cts_rx[rxlen - 2] |
						  (cts_rx[rxlen - 1] << 8));
			if (tcs_last_crc_recv != tcs_last_crc_calc) {
				DIAG.bad_frames++;
				continue;
			}
		}

		memcpy(data, cts_rx, len);
		return 0;
	}

	return -1;
}

int chipone_spi_tpd_read_event(int *x, int *y)
{
	static int logged;
	u8 buf[CTS_TOUCH_LEN];
	int i, num;

	if (!cts_ready)
		return -1;

	DIAG.int_level = mt_get_gpio_in(CTS_INT_GPIO);

	if (cts_read(CTS_REG_TOUCH_INFO, buf, sizeof(buf)))
		return -1;

	DIAG.frames++;
	num = buf[1];
	DIAG.last_cnt = num;
	if (num > CTS_MAX_POINTS) {
		DIAG.bad_frames++;
		return 0;
	}

	for (i = 0; i < num; i++) {
		const u8 *p = &buf[2 + i * CTS_POINT_LEN];
		int event = p[6];

		/* down, move and stay all mean the finger is on the glass */
		if (event < CTS_EVENT_DOWN || event > CTS_EVENT_STAY)
			continue;

		*x = p[1] | (p[2] << 8);
		*y = p[3] | (p[4] << 8);
		DIAG.raw_x = *x;
		DIAG.raw_y = *y;
		DIAG.touch_frames++;
		if (logged < 8) {
			logged++;
			dprintf(CRITICAL, "tpd: touch %d,%d ev %d\n",
				*x, *y, event);
		}
		return 1;
	}

	DIAG.idle_frames++;
	return 0;
}
