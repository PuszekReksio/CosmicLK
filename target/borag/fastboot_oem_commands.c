#include <boot_menu.h>
#include <debug.h>
#include <reg.h>
#include <string.h>
#include <stdlib.h>
#include <printf.h>
#include <libfdt.h>
#include <lk_builtin_dtb.h>
#include <target.h>
#include <platform/mt_typedefs.h>
#include <platform/mt_reg_base.h>
#include <platform/boot_mode.h>
#include <platform/mt_leds.h>
#include <platform/mt_rtc.h>
#include <platform/mtk_wdt.h>
#include <platform/mt_gpt.h>
#include <platform/timer.h>
#include <platform/ram_console.h>
#include <dev/udc.h>
#include <dev/mrdump.h>
#include <env.h>
#ifdef MTK_AB_OTA_UPDATER
#include <bootctrl.h>
extern int set_active_slot(const char *suffix);
#endif
#include "../../platform/common/boot_menu/lock_store.h"
#include "../../platform/common/boot_menu/nova_gfx.h"
#ifdef MTK_TPD_SUPPORT
#include <dev/tpd.h>
#include <target/cust_tpd.h>
#include "../../../platform/common/touch/tpd_chipone.h"
#endif

extern void fastboot_register(const char *prefix,
			      void (*handle)(const char *arg, void *data, unsigned sz),
			      unsigned allowed_when_security_on,
			      unsigned forbidden_when_lock_on);
extern void fastboot_info(const char *reason);
extern void fastboot_okay(const char *info);
extern void fastboot_fail(const char *reason);
extern int get_bat_volt(int times);
extern void novalk_fastboot_ui_busy(int busy);
extern unsigned get_unlocked_status(void);
extern kal_bool pmic_chrdet_status(void);
extern unsigned int borag_lcm_reg_f6;
extern const char *mt_disp_get_lcm_id(void);
extern unsigned int borag_lcm_probe_dj_id1;
extern unsigned int borag_lcm_probe_dj_id3;
extern unsigned int borag_lcm_probe_boe_id1;
extern unsigned int borag_lcm_probe_boe_id3;

static int fb_bat_pct(int mv)
{
	if (mv <= 3400)
		return 0;
	if (mv >= 4300)
		return 100;
	return ((mv - 3400) * 100) / 900;
}

static void cmd_oem_novalk_info(const char *arg, void *data, unsigned sz)
{
	char msg[60];
	int mv = get_bat_volt(1);
	u32 ram = nova_ram_total_mb();

	(void)arg;
	(void)data;
	(void)sz;

	fastboot_info("CosmicLK V1.1 - Motorola Moto E22 (borag)");
	fastboot_info("Author: Puszek/elmendezz");
	snprintf(msg, sizeof(msg), "SoC: MT6765 HW=0x%04X SW=0x%04X",
		 mt_get_chip_hw_ver(), mt_get_chip_sw_ver());
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "RAM: %u MB  State: %s",
		 (unsigned)ram, get_unlocked_status() ? "UNLOCKED" : "LOCKED");
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "Battery: %d mV (%d%%) Charger: %s",
		 mv, fb_bat_pct(mv),
		 pmic_chrdet_status() == KAL_TRUE ? "ON" : "OFF");
	fastboot_info(msg);
#ifdef MTK_TPD_SUPPORT
	snprintf(msg, sizeof(msg), "Touch: %s (%s)",
		 tpd_available() ? tpd_name() : "NONE",
		 tpd_available() ? "READY" : "OFFLINE");
	fastboot_info(msg);
#endif
	snprintf(msg, sizeof(msg), "Backlight: %d%%", novalk_backlight_get_percent());
	fastboot_info(msg);

	fastboot_okay("");
}

static void cmd_oem_rtc_info(const char *arg, void *data, unsigned sz)
{
	struct rtc_time raw, tm, local;
	struct novalk_prefs prefs;
	char msg[60], tz[16], clk[24];
	int local_ok;

	(void)arg;
	(void)data;
	(void)sz;

	memset(&raw, 0, sizeof(raw));
	memset(&tm, 0, sizeof(tm));
	rtc_get_raw_time(&raw);
	rtc_get_time(&tm);

	snprintf(msg, sizeof(msg), "RTC raw: sec=%04X min=%04X hou=%04X dom=%04X",
		 (unsigned)raw.tm_sec, (unsigned)raw.tm_min,
		 (unsigned)raw.tm_hour, (unsigned)raw.tm_mday);
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "RTC raw: mth=%04X yea=%04X",
		 (unsigned)raw.tm_mon, (unsigned)raw.tm_year);
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "RTC %04u-%02u-%02u %02u:%02u:%02u valid=%u",
		 (unsigned)tm.tm_year, (unsigned)tm.tm_mon, (unsigned)tm.tm_mday,
		 (unsigned)tm.tm_hour, (unsigned)tm.tm_min, (unsigned)tm.tm_sec,
		 rtc_time_valid(&tm) ? 1u : 0u);
	fastboot_info(msg);

	lockstore_get_prefs(&prefs);
	local_ok = nova_time_local(&local);
	nova_fmt_tz(tz, sizeof(tz), prefs.tz_offset_min);
	snprintf(msg, sizeof(msg), "Clock prefs: tz=%s 12h=%u",
		 tz, prefs.clock_12h ? 1u : 0u);
	fastboot_info(msg);
	if (local_ok) {
		nova_fmt_clock(clk, sizeof(clk), &local, 1);
		snprintf(msg, sizeof(msg), "Local %04u-%02u-%02u %s",
			 (unsigned)local.tm_year, (unsigned)local.tm_mon,
			 (unsigned)local.tm_mday, clk);
		fastboot_info(msg);
	} else {
		fastboot_info("Local RTC OFFLINE");
	}
	snprintf(msg, sizeof(msg), "UI clock: draws=%u last=%s",
		 novalk_fastboot_ui_clock_paints(),
		 novalk_fastboot_ui_clock_last());
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "UI xfer: draws=%u events=%u",
		 novalk_fastboot_ui_transfer_paints(),
		 novalk_fastboot_ui_transfer_events());
	fastboot_info(msg);
	fastboot_okay("");
}

static void cmd_oem_novalk_battery(const char *arg, void *data, unsigned sz)
{
	char msg[60];
	int mv = get_bat_volt(1);

	(void)arg;
	(void)data;
	(void)sz;

	snprintf(msg, sizeof(msg), "voltage=%dmV percent=%d%% charger=%s",
		 mv, fb_bat_pct(mv),
		 pmic_chrdet_status() == KAL_TRUE ? "connected" : "none");
	fastboot_info(msg);
	fastboot_okay("");
}

#if NOVALK_DEBUG
#ifdef MTK_TPD_SUPPORT
static void cmd_oem_touch_debug(const char *arg, void *data, unsigned sz)
{
	const struct tpd_diag *d;
	char msg[80];
	int tx = 0, ty = 0, i;

	(void)arg;
	(void)data;
	(void)sz;

	/*
	 * Sample the controller directly for up to 3s until a fresh touch
	 * appears (fastboot UI may block its own touch thread while busy).
	 */
	if (tpd_available()) {
		const struct tpd_diag *before = tpd_get_diag();
		u32 frame0 = before->frames;
		for (i = 0; i < 150; i++) {
			if (tpd_read(&tx, &ty) == 1 &&
			    tpd_get_diag()->frames != frame0)
				break;
			mdelay(20);
		}
	}

	d = tpd_get_diag();
	snprintf(msg, sizeof(msg), "touch=%s/%s id=%06x",
		 tpd_available() ? "READY" : "OFFLINE",
		 tpd_name(), d->id);
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "raw=%d,%d mapped=%d,%d",
		 d->raw_x, d->raw_y, d->x, d->y);
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "frames=%u touch=%u bad=%u int=%d fw_loaded=%d",
		 (unsigned)d->frames, (unsigned)d->touch_frames,
		 (unsigned)d->bad_frames, d->int_level, d->fw_loaded);
	fastboot_info(msg);
	fastboot_okay("");
}
#endif

#ifdef MTK_TPD_SUPPORT
static void cmd_oem_touch_cal(const char *arg, void *data, unsigned sz)
{
	char msg[96];
	int raw, x, y;
	int i;

	(void)arg;
	(void)data;
	(void)sz;

	/* Deterministic sweep of the mapping: no finger needed. */
	fastboot_info("raw_y -> mapped_y (synthetic sweep)");
	for (raw = 0; raw <= TPD_PANEL_HEIGHT; raw += 100) {
		x = 360;
		y = raw;
		tpd_map_point(&x, &y);
		snprintf(msg, sizeof(msg), "%4d -> %4d", raw, y);
		fastboot_info(msg);
	}

	fastboot_okay("");
}
#endif

#ifdef MTK_TPD_SUPPORT
static void cmd_oem_dtbo_touch(const char *arg, void *data, unsigned sz)
{
	void *fdt = get_lk_overlayed_dtb();
	int node = -1;
	char msg[96];

	(void)arg;
	(void)data;
	(void)sz;

	if (!fdt) {
		fastboot_fail("no overlayed dtb");
		return;
	}

	while ((node = fdt_next_node(fdt, node, NULL)) >= 0) {
		const char *compat = fdt_getprop(fdt, node, "compatible", NULL);
		const char *name = fdt_get_name(fdt, node, NULL);
		int prop;

		if (!compat || !name)
			continue;
		if (!strstr(name, "touch") && !strstr(name, "tpd") &&
		    !strstr(compat, "chipone") && !strstr(compat, "focaltech") &&
		    !strstr(compat, "ilitek") && !strstr(compat, "tddi"))
			continue;

		snprintf(msg, sizeof(msg), "NODE %s [%s]", name, compat);
		fastboot_info(msg);

		fdt_for_each_property_offset(prop, fdt, node) {
			const char *pname = NULL;
			const void *data;
			int len = 0, i;

			data = fdt_getprop_by_offset(fdt, prop, &pname, &len);
			if (!data || !pname)
				continue;
			if (len <= 60 &&
			    (strstr(pname, "cal") || strstr(pname, "magnify") ||
			     strstr(pname, "res") || strstr(pname, "offset") ||
			     strstr(pname, "coord") || strstr(pname, "swap") ||
			     strstr(pname, "invert") || strstr(pname, "mode") ||
			     strstr(pname, "max") || strstr(pname, "gpio") ||
			     strstr(pname, "compatible"))) {
				if (len > 0 && ((const char *)data)[len - 1] == 0 &&
				    (strstr(pname, "compatible") ||
				     strstr(pname, "gpio"))) {
					snprintf(msg, sizeof(msg), "  %s = %s",
						 pname, (const char *)data);
					fastboot_info(msg);
				} else {
					char hex[128] = { 0 };
					int n = len > 40 ? 40 : len;

					for (i = 0; i < n; i++)
						snprintf(hex + i * 3, 4, "%02x ",
							 ((const u8 *)data)[i]);
					snprintf(msg, sizeof(msg), "  %s (%d) = %s",
						 pname, len, hex);
					fastboot_info(msg);
				}
			}
		}
	}
	fastboot_okay("");
}
#endif

#ifdef MTK_TPD_SUPPORT
static void cmd_oem_touch_range(const char *arg, void *data, unsigned sz)
{
	const struct tpd_diag *d = tpd_get_diag();
	char msg[96];
	int raw, x, y;

	(void)arg;
	(void)data;
	(void)sz;

	fastboot_info("raw envelope observed:");
	snprintf(msg, sizeof(msg), "  x %d..%d  y %d..%d (frames=%u touch=%u)",
		 d->min_x, d->max_x, d->min_y, d->max_y,
		 (unsigned)d->frames, (unsigned)d->touch_frames);
	fastboot_info(msg);

	x = d->min_y;
	tpd_map_point(&x, &y);
	snprintf(msg, sizeof(msg), "  raw_y_min %d -> y %d", d->min_y, y);
	fastboot_info(msg);
	x = d->max_y;
	tpd_map_point(&x, &y);
	snprintf(msg, sizeof(msg), "  raw_y_max %d -> y %d", d->max_y, y);
	fastboot_info(msg);

	fastboot_info("synthetic map raw_y -> y:");
	for (raw = 0; raw <= TPD_PANEL_HEIGHT; raw += 100) {
		x = 360;
		y = raw;
		tpd_map_point(&x, &y);
		snprintf(msg, sizeof(msg), "  %4d -> %4d", raw, y);
		fastboot_info(msg);
	}
	fastboot_okay("");
}
#endif

#ifdef MTK_TPD_SUPPORT
static void cmd_oem_touch_dump(const char *arg, void *data, unsigned sz)
{
	u8 buf[72];
	char msg[120];
	int k, i;

	(void)arg;
	(void)data;
	(void)sz;

	novalk_fastboot_ui_busy(1);
	fastboot_info("Touch and hold when prompted");
	for (k = 0; k < 3; k++) {
		int x = 0, y = 0, tries;
		u32 f0 = tpd_get_diag()->frames;

		fastboot_info("WAIT FOR TOUCH");
		for (tries = 0; tries < 750; tries++) {
			if (tpd_read(&x, &y) == 1 &&
			    tpd_get_diag()->frames != f0)
				break;
			mdelay(20);
		}
		snprintf(msg, sizeof(msg), "tpd_read x=%d y=%d frames=%u",
			 x, y, (unsigned)tpd_get_diag()->frames);
		fastboot_info(msg);
		if (chipone_spi_tpd_dump_raw(buf, sizeof(buf)) != 0) {
			fastboot_info("read failed");
			break;
		}
		/* print full 72 bytes in 3 lines */
		for (i = 0; i < 72; i += 24) {
			snprintf(msg, sizeof(msg),
				 "%02x %02x %02x %02x %02x %02x %02x %02x "
				 "%02x %02x %02x %02x %02x %02x %02x %02x "
				 "%02x %02x %02x %02x %02x %02x %02x %02x",
				 buf[i], buf[i+1], buf[i+2], buf[i+3],
				 buf[i+4], buf[i+5], buf[i+6], buf[i+7],
				 buf[i+8], buf[i+9], buf[i+10], buf[i+11],
				 buf[i+12], buf[i+13], buf[i+14], buf[i+15],
				 buf[i+16], buf[i+17], buf[i+18], buf[i+19],
				 buf[i+20], buf[i+21], buf[i+22], buf[i+23]);
			fastboot_info(msg);
		}
		fastboot_info("---");
	}
	novalk_fastboot_ui_busy(0);
	fastboot_okay("");
}
#endif

#ifdef MTK_TPD_SUPPORT
static void tcs_hex_info(const char *tag, const u8 *buf, int len)
{
	char msg[120];
	int i, k;

	snprintf(msg, sizeof(msg), "%s (%d):", tag, len);
	fastboot_info(msg);
	for (k = 0; k < len && k < 72; k += 24) {
		char *p = msg;

		p += snprintf(p, sizeof(msg) - (p - msg), "  ");
		for (i = 0; i < 24 && k + i < len; i++)
			p += snprintf(p, sizeof(msg) - (p - msg),
				      "%02x ", buf[k + i]);
		fastboot_info(msg);
	}
}

static void cmd_oem_touch_tcs(const char *arg, void *data, unsigned sz)
{
	u8 buf[128], ecode;
	u16 cmd_recv, crc_recv, crc_calc;
	char msg[120];
	int r;

	(void)arg;
	(void)data;
	(void)sz;

	if (!tpd_available()) {
		fastboot_fail("touch not ready");
		return;
	}

	snprintf(msg, sizeof(msg), "LCM reg 0xf6 = 0x%02x", borag_lcm_reg_f6);
	fastboot_info(msg);

#define TCS_STATUS(tag, res) do { \
	chipone_spi_tpd_tcs_status(&ecode, &cmd_recv, &crc_recv, &crc_calc); \
	snprintf(msg, sizeof(msg), \
		 "%s ecode=%02x cmd=%04x crc=%04x/%04x", \
		 tag, ecode, cmd_recv, crc_recv, crc_calc); \
	fastboot_info(msg); \
} while (0)

	/* Controller orientation/resolution as reported by TCS commands */
	r = chipone_spi_tpd_tcs_read(0x4007, buf, 10, 0);
	snprintf(msg, sizeof(msg), "TCS 4007 %s: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x",
		 r ? "FAIL" : "OK", buf[0], buf[1], buf[2], buf[3],
		 buf[4], buf[5], buf[6], buf[7], buf[8], buf[9]);
	fastboot_info(msg);
	TCS_STATUS("  4007 tail", r);

	r = chipone_spi_tpd_tcs_read(0x6702, buf, 1, 0);
	snprintf(msg, sizeof(msg), "TCS 6702 flip_x %s = %02x",
		 r ? "FAIL" : "OK", buf[0]);
	fastboot_info(msg);
	TCS_STATUS("  6702 tail", r);
	r = chipone_spi_tpd_tcs_read(0x6703, buf, 1, 0);
	snprintf(msg, sizeof(msg), "TCS 6703 flip_y %s = %02x",
		 r ? "FAIL" : "OK", buf[0]);
	fastboot_info(msg);
	TCS_STATUS("  6703 tail", r);
	r = chipone_spi_tpd_tcs_read(0x6704, buf, 1, 0);
	snprintf(msg, sizeof(msg), "TCS 6704 swap_axes %s = %02x",
		 r ? "FAIL" : "OK", buf[0]);
	fastboot_info(msg);
	TCS_STATUS("  6704 tail", r);
	r = chipone_spi_tpd_tcs_read(0x6242, buf, 1, 0);
	snprintf(msg, sizeof(msg), "TCS 6242 panel_dir %s = %02x",
		 r ? "FAIL" : "OK", buf[0]);
	fastboot_info(msg);
	TCS_STATUS("  6242 tail", r);

	/* Firmware config registers */
	r = chipone_spi_tpd_reg_read(0x8090, buf, 2);
	snprintf(msg, sizeof(msg), "REG 8090 x_res %s = %d",
		 r ? "FAIL" : "OK", buf[0] | (buf[1] << 8));
	fastboot_info(msg);
	r = chipone_spi_tpd_reg_read(0x8092, buf, 2);
	snprintf(msg, sizeof(msg), "REG 8092 y_res %s = %d",
		 r ? "FAIL" : "OK", buf[0] | (buf[1] << 8));
	fastboot_info(msg);
	r = chipone_spi_tpd_reg_read(0x8094, buf, 1);
	snprintf(msg, sizeof(msg), "REG 8094 swap %s = %02x",
		 r ? "FAIL" : "OK", buf[0]);
	fastboot_info(msg);

	/* Compare touch info through all three framing variants */
	r = chipone_spi_tpd_reg_read(0x1000, buf, sizeof(buf));
	if (r)
		fastboot_info("REG 1000 (112) FAIL");
	else
		tcs_hex_info("REG 1000 (112)", buf, 112);

	r = chipone_spi_tpd_tcs_read(0x4103, buf, 117, 1);
	if (r)
		fastboot_info("TCS 4103 1cs (117) FAIL");
	else
		tcs_hex_info("TCS 4103 1cs (117)", buf, 117);
	TCS_STATUS("  4103 1cs tail", r);

	r = chipone_spi_tpd_tcs_read(0x4103, buf, 117, 0);
	if (r)
		fastboot_info("TCS 4103 2cs (117) FAIL");
	else
		tcs_hex_info("TCS 4103 2cs (117)", buf, 117);
	TCS_STATUS("  4103 2cs tail", r);

#undef TCS_STATUS
	fastboot_okay("");
}

static void cmd_oem_touch_para(const char *arg, void *data, unsigned sz)
{
	u8 buf[128];
	char msg[120];
	int r, n;
	u32 reg, len, i;
	char *end;

	(void)data;
	(void)sz;

	if (!tpd_available()) {
		fastboot_fail("touch not ready");
		return;
	}

	while (arg && *arg == ' ')
		arg++;
	if (!arg || !*arg) {
		for (reg = 0x8000; reg <= 0x8180; reg += 64) {
			r = chipone_spi_tpd_reg_read(reg, buf, 64);
			snprintf(msg, sizeof(msg), "PARA %04x %s", reg,
				 r ? "FAIL" : "OK");
			fastboot_info(msg);
			if (!r)
				tcs_hex_info("  ", buf, 64);
		}
		fastboot_okay("");
		return;
	}

	if (!strncmp(arg, "fwload", 6)) {
		r = chipone_spi_tpd_load_firmware();
		snprintf(msg, sizeof(msg), "FWLOAD %s", r ? "FAIL" : "OK");
		fastboot_info(msg);
		fastboot_okay("");
		return;
	}

	if (!strncmp(arg, "r ", 2)) {
		reg = (u32)strtoul(arg + 2, &end, 16);
		while (end && *end == ' ')
			end++;
		len = (u32)strtoul(end, NULL, 16);
		if (len < 1 || len > sizeof(buf)) {
			fastboot_fail("bad len");
			return;
		}
		r = chipone_spi_tpd_reg_read(reg, buf, len);
		snprintf(msg, sizeof(msg), "READ %04x %d %s", reg, (int)len,
			 r ? "FAIL" : "OK");
		fastboot_info(msg);
		if (!r)
			tcs_hex_info("  ", buf, len);
		fastboot_okay("");
		return;
	}

	if (!strncmp(arg, "w ", 2)) {
		reg = (u32)strtoul(arg + 2, &end, 16);
		n = 0;
		while (end && *end && n < (int)sizeof(buf)) {
			while (*end == ' ')
				end++;
			if (!*end)
				break;
			buf[n++] = (u8)strtoul(end, &end, 16);
		}
		if (n < 1) {
			fastboot_fail("no data");
			return;
		}
		r = chipone_spi_tpd_reg_write(reg, buf, n);
		snprintf(msg, sizeof(msg), "WRITE %04x %d %s", reg, n,
			 r ? "FAIL" : "OK");
		fastboot_info(msg);
		if (!r) {
			u8 v[128];
			if (!chipone_spi_tpd_reg_read(reg, v, n))
				tcs_hex_info("  verify", v, n);
		}
		fastboot_okay("");
		return;
	}

	if (!strncmp(arg, "cmd ", 4)) {
		buf[0] = (u8)strtoul(arg + 4, NULL, 16);
		r = chipone_spi_tpd_reg_write(0x0004, buf, 1);
		snprintf(msg, sizeof(msg), "CMD %02x %s", buf[0],
			 r ? "FAIL" : "OK");
		fastboot_info(msg);
		fastboot_okay("");
		return;
	}

	fastboot_fail("usage: touch-para [r reg len | w reg bytes | cmd val]");
}
#endif
#endif

static void cmd_oem_lcm_info(const char *arg, void *data, unsigned sz)
{
	const char *lcm = mt_disp_get_lcm_id();
	char msg[96];

	(void)arg;
	(void)data;
	(void)sz;

	snprintf(msg, sizeof(msg), "LCM: %s", lcm ? lcm : "(none)");
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "DJ probe: id1=0x%02x id3=0x%02x",
		 borag_lcm_probe_dj_id1, borag_lcm_probe_dj_id3);
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "BOE probe: id1=0x%02x id3=0x%02x",
		 borag_lcm_probe_boe_id1, borag_lcm_probe_boe_id3);
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "LCM reg 0xf6 = 0x%02x", borag_lcm_reg_f6);
	fastboot_info(msg);
	fastboot_okay("");
}

extern void borag_lcm_dj_bias_write(unsigned char reg, unsigned char val);
extern void borag_lcm_dj_reinit(void);

static void cmd_oem_lcm_bias(const char *arg, void *data, unsigned sz)
{
	char *end;
	unsigned long reg, val;
	char msg[64];

	(void)data;
	(void)sz;
	while (arg && *arg == ' ')
		arg++;
	if (!arg || !*arg) {
		fastboot_fail("usage: oem lcm-bias <reg> <val>");
		return;
	}
	reg = strtoul(arg, &end, 0);
	while (end && *end == ' ')
		end++;
	if (!end || !*end) {
		fastboot_fail("usage: oem lcm-bias <reg> <val>");
		return;
	}
	val = strtoul(end, NULL, 0);
	borag_lcm_dj_bias_write((unsigned char)reg, (unsigned char)val);
	snprintf(msg, sizeof(msg), "bias 0x%02x = 0x%02x",
		 (unsigned)reg, (unsigned)val);
	fastboot_info(msg);
	fastboot_okay("");
}

static void cmd_oem_lcm_reinit(const char *arg, void *data, unsigned sz)
{
	(void)arg;
	(void)data;
	(void)sz;
	borag_lcm_dj_reinit();
	fastboot_info("lcm dj reinit done");
	fastboot_okay("");
}

static void cmd_oem_cat(const char *arg, void *data, unsigned sz)
{
	const char *end;
	struct novalk_prefs prefs;
	int on, r;

	(void)data;
	(void)sz;

	while (arg && *arg == ' ')
		arg++;
	if (!arg || !*arg) {
		fastboot_info(" /\\_/\\");
		fastboot_info("( o.o )  meow");
		fastboot_info(" > ^ <");
		novalk_fastboot_ui_cat();
		fastboot_okay("");
		return;
	}

	end = arg + strlen(arg);
	while (end > arg && end[-1] == ' ')
		end--;

	if ((size_t)(end - arg) == 2 && !strncmp(arg, "on", 2))
		on = 1;
	else if ((size_t)(end - arg) == 3 && !strncmp(arg, "off", 3))
		on = 0;
	else {
		fastboot_fail("usage: oem cat [on|off]");
		return;
	}

	lockstore_init();
	lockstore_get_prefs(&prefs);
	prefs.boot_cat_anim = on ? NOVALK_CAT_ANIM_ON : NOVALK_CAT_ANIM_OFF;
	r = lockstore_save_prefs(&prefs);
	if (on)
		fastboot_info(r == 0 ? "cat anim: ON" :
				    "cat anim: ON (session-only)");
	else
		fastboot_info(r == 0 ? "cat anim: OFF" :
				    "cat anim: OFF (session-only)");
	fastboot_okay("");
}

static void cmd_oem_ramoops(const char *arg, void *data, unsigned sz)
{
	u32 addr = 0, size = 0, console_size = 0, pmsg_size = 0;
	const unsigned char *p;
	u32 cap = 32768, i;
	u32 base = 0, region, nwins, w, good, wl, start;
	static unsigned char wins[2048];

	char line[57];
	int n = 0, v;

	(void)data;
	(void)sz;

	while (arg && *arg == ' ')
		arg++;
	if (arg && *arg) {
		v = atoi(arg);
		if (v != 0) {
			if (v < 1024)
				cap = 1024;
			else if (v > 131072)
				cap = 131072;
			else
				cap = (u32)v;
		}
	}

	if (!ram_console_pstore_info_safe(&addr, &size, &console_size, &pmsg_size)) {
		fastboot_fail("ramoops: no pstore");
		return;
	}

	if (cap > size)
		cap = size;
	p = (const unsigned char *)(unsigned long)addr;
	/* Zone layout is not exposed and trailing zones are binary or
	 * zero-filled, so only scan 1 KiB windows that look like text
	 * (>=90% printable). Walk backwards over those windows to find
	 * the last cap printable bytes, then print forwards. */
	fastboot_info("--- ramoops ---");
	region = size;
	if (region > 2048 * 1024) {
		base = region - 2048 * 1024;
		region = 2048 * 1024;
	}
	nwins = (region + 1023) / 1024;
	for (w = 0; w < nwins; w++) {
		u32 ws = w * 1024;

		wl = region - ws;
		if (wl > 1024)
			wl = 1024;
		good = 0;
		for (i = 0; i < wl; i++) {
			unsigned char c = p[base + ws + i];

			if ((c >= 32 && c <= 126) || c == '\t' ||
			    c == '\n' || c == '\r')
				good++;
		}
		wins[w] = (good * 10 >= wl * 9);
	}
	start = region;
	while (start > 0 && cap > 0) {
		unsigned char c = p[base + start - 1];

		if (wins[(start - 1) >> 10] &&
		    ((c >= 32 && c <= 126) || c == '\t'))
			cap--;
		start--;
	}
	/* Align to a line boundary: the backward scan can stop mid-line
	 * (or at the ring-buffer wrap seam), which would print a leading
	 * fragment as a garbage first line. */
	if (start > 0 && start < region && p[base + start - 1] != '\n') {
		while (start < region && p[base + start] != '\n')
			start++;
		if (start < region)
			start++; /* consume the newline itself */
	}
	for (i = start; i < region; i++) {
		unsigned char c;

		if (!wins[i >> 10]) {
			if (n > 0) {
				line[n] = '\0';
				fastboot_info(line);
				n = 0;
			}
			continue;
		}
		c = p[base + i];

		if (c == '\n' || c == '\r') {
			if (n > 0) {
				line[n] = '\0';
				fastboot_info(line);
				n = 0;
			}
			continue;
		}
		if (c == '\t')
			c = ' ';
		if (c < 32 || c > 126)
			continue;
		line[n++] = (char)c;
		if (n == 56) {
			line[n] = '\0';
			fastboot_info(line);
			n = 0;
		}
	}
	if (n > 0) {
		line[n] = '\0';
		fastboot_info(line);
	}
	fastboot_okay("");
}

static void cmd_oem_ramoops_info(const char *arg, void *data, unsigned sz)
{
	char msg[60];
	u32 addr = 0, size = 0, console_size = 0, pmsg_size = 0;

	(void)arg;
	(void)data;
	(void)sz;

	if (!ram_console_pstore_info_safe(&addr, &size, &console_size, &pmsg_size)) {
		fastboot_info("no pstore");
		fastboot_okay("");
		return;
	}
	snprintf(msg, sizeof(msg), "addr=0x%08x size=0x%08x",
		 (unsigned)addr, (unsigned)size);
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "console=0x%08x pmsg=0x%08x",
		 (unsigned)console_size, (unsigned)pmsg_size);
	fastboot_info(msg);
	fastboot_okay("");
}

static void cmd_oem_ramoops_hex(const char *arg, void *data, unsigned sz)
{
	u32 addr = 0, size = 0, console_size = 0, pmsg_size = 0;
	const unsigned char *p;
	u32 off = 0, len = 0, i, j, chunk;
	char line[57];
	const char *sp;
	static const char hexd[] = "0123456789abcdef";

	(void)data;
	(void)sz;

	while (arg && *arg == ' ')
		arg++;
	if (arg && *arg) {
		off = (u32)atoi(arg);
		sp = strchr(arg, ' ');
		if (sp && sp[1])
			len = (u32)atoi(sp + 1);
	}

	if (!ram_console_pstore_info_safe(&addr, &size, &console_size, &pmsg_size)) {
		fastboot_fail("ramoops: no pstore");
		return;
	}
	if (off >= size) {
		fastboot_okay("");
		return;
	}
	if (len == 0 || len > size - off)
		len = size - off;
	p = (const unsigned char *)(unsigned long)addr + off;
	for (i = 0; i < len; i += chunk) {
		chunk = len - i;
		if (chunk > 28)
			chunk = 28;
		for (j = 0; j < chunk; j++) {
			line[j * 2] = hexd[(p[i + j] >> 4) & 0xF];
			line[j * 2 + 1] = hexd[p[i + j] & 0xF];
		}
		line[chunk * 2] = '\0';
		fastboot_info(line);
	}
	fastboot_okay("");
}

static void cmd_fetch_ramoops(const char *arg, void *data, unsigned sz)
{
	u32 addr = 0, size = 0, console_size = 0, pmsg_size = 0;
	u32 off = 0, req_len = 0, len = 0, done = 0;
	const char *colon;
	char *endp;
	char msg[60];
	char hdr[16];
	const unsigned char *p;
	int ret;

	(void)data;
	(void)sz;

	while (arg && *arg == ' ')
		arg++;
	if (!arg || !*arg) {
		fastboot_fail("unknown partition");
		return;
	}
	colon = strchr(arg, ':');
	if ((colon ? (u32)(colon - arg) : (u32)strlen(arg)) != 7 ||
	    strncmp(arg, "ramoops", 7)) {
		fastboot_fail("unknown partition");
		return;
	}
	if (colon && colon[1]) {
		off = (u32)strtoul(colon + 1, &endp, 0);
		if (endp && *endp == ':')
			req_len = (u32)strtoul(endp + 1, NULL, 0);
	}

	if (!ram_console_pstore_info_safe(&addr, &size, &console_size, &pmsg_size)) {
		fastboot_fail("no pstore");
		return;
	}
	if (off >= size) {
		fastboot_fail("offset out of range");
		return;
	}
	len = req_len == 0 ? size - off :
		(req_len < size - off ? req_len : size - off);
	if (len == 0) {
		fastboot_fail("empty range");
		return;
	}
	if (len > 0x100000) {
		fastboot_fail("fetch too large");
		return;
	}

	snprintf(msg, sizeof(msg), "ramoops fetch off=0x%08x len=0x%08x",
		 off, len);
	fastboot_info(msg);

	snprintf(hdr, sizeof(hdr), "DATA%08x", len);
	ret = usb_write_with_timeout(hdr, strlen(hdr), 5000);
	if (ret != (int)strlen(hdr)) {
		fastboot_fail("usb write failed");
		return;
	}

	p = (const unsigned char *)(unsigned long)addr + off;
	while (done < len) {
		u32 chunk = len - done;

		if (chunk > 16383)	/* not a 512 multiple: no trailing ZLP */
			chunk = 16383;
		ret = usb_write_with_timeout((void *)(p + done), chunk, 5000);
		if (ret != (int)chunk) {
			fastboot_fail("usb write failed");
			return;
		}
		done += chunk;
	}
	fastboot_okay("");
}

static void cmd_oem_novalk_backlight(const char *arg, void *data, unsigned sz)
{
	char msg[48];
	int pct;

	(void)data;
	(void)sz;

	while (arg && *arg == ' ')
		arg++;
	if (!arg || !*arg) {
		snprintf(msg, sizeof(msg), "backlight=%d%%",
			 novalk_backlight_get_percent());
		fastboot_info(msg);
		fastboot_okay("");
		return;
	}

	pct = atoi(arg);
	if (pct < 1 || pct > 100) {
		fastboot_fail("range must be 1..100");
		return;
	}
	novalk_backlight_set_percent(pct);
	snprintf(msg, sizeof(msg), "backlight set to %d%%", pct);
	fastboot_info(msg);
	fastboot_okay("");
}

static void cmd_oem_novalk_reboot_menu(const char *arg, void *data, unsigned sz)
{
	(void)arg;
	(void)data;
	(void)sz;

	/* show the boot menu next (soft exit, no reset) */
	set_env("cosmic_skip_menu", "0");
	Set_Clr_RTC_PDN1_bit13(false);
	Set_RTC_Recovery_Mode(false);
	fastboot_okay("");
	novalk_fastboot_soft_exit(NOVALK_FB_EXIT_MENU);
}

static void cmd_oem_reboot_system(const char *arg, void *data, unsigned sz)
{
	(void)arg;
	(void)data;
	(void)sz;

	/* platform-tools rejects "reboot system"/"--no-menu" host-side; this
	 * oem command is the reachable path to the same skip-menu flag. */
	set_env("cosmic_skip_menu", "1");
	Set_Clr_RTC_PDN1_bit13(false);
	Set_RTC_Recovery_Mode(false);
	novalk_combo_direct_boot = 1;
	fastboot_okay("");
	novalk_fastboot_soft_exit(NORMAL_BOOT);
}

static void cmd_oem_boot_system(const char *arg, void *data, unsigned sz)
{
	(void)data;
	(void)sz;

	while (arg && *arg == ' ')
		arg++;
	if (arg && *arg) {
#ifdef MTK_AB_OTA_UPDATER
		int r;

		if (!strcmp(arg, "a"))
			r = set_active_slot(BOOTCTRL_SUFFIX_A);
		else if (!strcmp(arg, "b"))
			r = set_active_slot(BOOTCTRL_SUFFIX_B);
		else {
			fastboot_fail("usage: oem boot-system [a|b]");
			return;
		}
		if (r) {
			fastboot_fail("set_active failed");
			return;
		}
#else
		fastboot_fail("not A/B");
		return;
#endif
	}
	Set_Clr_RTC_PDN1_bit13(false);
	Set_RTC_Recovery_Mode(false);
	novalk_combo_direct_boot = 1;
	fastboot_okay("");
	novalk_fastboot_soft_exit(NORMAL_BOOT);
}

static void cmd_oem_boot_recovery(const char *arg, void *data, unsigned sz)
{
	(void)arg;
	(void)data;
	(void)sz;

	Set_Clr_RTC_PDN1_bit13(false);
	Set_RTC_Recovery_Mode(false);
	fastboot_okay("");
	novalk_fastboot_soft_exit(RECOVERY_BOOT);
}

static void cmd_oem_boot_menu(const char *arg, void *data, unsigned sz)
{
	cmd_oem_novalk_reboot_menu(arg, data, sz);
}

#if NOVALK_DEBUG
#ifdef MTK_TPD_SUPPORT
extern void fastboot_touch_wizard(void);
extern void fastboot_touch_range_ui(const char *arg);
#endif

#define CONSYS_LINES 24
#define CONSYS_LINE_LEN 46
extern int novalk_consys_probe(char (*lines)[CONSYS_LINE_LEN], int max, int *count);
extern int novalk_consys_stage2(char (*lines)[CONSYS_LINE_LEN], int max, int *count);
extern int novalk_consys_stage3(char (*lines)[CONSYS_LINE_LEN], int max, int *count);
extern int novalk_consys_stage4(char (*lines)[CONSYS_LINE_LEN], int max, int *count);

static void cmd_oem_consys(const char *arg, void *data, unsigned sz)
{
	char lines[CONSYS_LINES][CONSYS_LINE_LEN];
	char msg[80];
	int count = 0, ok, i, stage = 2;

	(void)data;
	(void)sz;
	while (arg && *arg == ' ')
		arg++;
	if (arg && *arg >= '1' && *arg <= '4')
		stage = *arg - '0';

	memset(lines, 0, sizeof(lines));
	if (stage == 1)
		ok = novalk_consys_probe(lines, CONSYS_LINES, &count);
	else if (stage == 2)
		ok = novalk_consys_stage2(lines, CONSYS_LINES, &count);
	else if (stage == 3)
		ok = novalk_consys_stage3(lines, CONSYS_LINES, &count);
	else
		ok = novalk_consys_stage4(lines, CONSYS_LINES, &count);

	snprintf(msg, sizeof(msg), "CONSYS stage %d ok=%d lines=%d", stage, ok, count);
	fastboot_info(msg);
	for (i = 0; i < count && i < CONSYS_LINES; i++)
		fastboot_info(lines[i]);
	fastboot_okay(ok ? "ok" : "fail");
}
#endif

static void cmd_oem_help(const char *arg, void *data, unsigned sz)
{
	(void)arg;
	(void)data;
	(void)sz;

	fastboot_info("CosmicLK OEM commands:");
	fastboot_info("  oem cosmic-info | novalk-info");
	fastboot_info("  oem battery");
	fastboot_info("  oem rtc-info");
	fastboot_info("  oem backlight [1-100]");
	fastboot_info("  oem reboot-menu");
	fastboot_info("  oem reboot-system    reboot to system without boot menu");
	fastboot_info("  oem boot-system [a|b]  boot system now (no reboot)");
	fastboot_info("  oem boot-recovery      boot recovery now (no reboot)");
	fastboot_info("  oem boot-menu          show boot menu (no reboot)");
	fastboot_info("  oem lcm-info");
#if NOVALK_DEBUG
#ifdef MTK_TPD_SUPPORT
	fastboot_info("  oem touch-debug | touch-cal | dtbo-touch");
	fastboot_info("  oem touch-wizard | touch-range | touch-range-ui");
	fastboot_info("  oem touch-live:live | touch-dump | touch-tcs");
	fastboot_info("  oem touch-para [fwload|r|w|cmd ...]");
#endif
	fastboot_info("  oem consys [1-4]");
#endif
	fastboot_info("  oem ramoops [bytes]");
	fastboot_info("  oem ramoops-info");
	fastboot_info("  oem ramoops-hex [off] [bytes]");
	fastboot_info("  fetch ramoops[:off:size]   download pstore (binary)");
	fastboot_info("  oem cat [on|off]");
	fastboot_info("  oem help");
	fastboot_okay("");
}

void fastboot_oem_register(void)
{
	fastboot_register("oem cosmic-info", cmd_oem_novalk_info, TRUE, FALSE);
	fastboot_register("oem novalk-info", cmd_oem_novalk_info, TRUE, FALSE);
	fastboot_register("oem battery", cmd_oem_novalk_battery, TRUE, FALSE);
	fastboot_register("oem rtc-info", cmd_oem_rtc_info, TRUE, FALSE);
	fastboot_register("oem backlight", cmd_oem_novalk_backlight, TRUE, FALSE);
	fastboot_register("oem reboot-menu", cmd_oem_novalk_reboot_menu, TRUE, FALSE);
	fastboot_register("oem reboot-system", cmd_oem_reboot_system, TRUE, FALSE);
	fastboot_register("oem boot-system", cmd_oem_boot_system, TRUE, FALSE);
	fastboot_register("oem boot-recovery", cmd_oem_boot_recovery, TRUE, FALSE);
	fastboot_register("oem boot-menu", cmd_oem_boot_menu, TRUE, FALSE);
#if NOVALK_DEBUG
#ifdef MTK_TPD_SUPPORT
	fastboot_register("oem touch-debug", cmd_oem_touch_debug, TRUE, FALSE);
	fastboot_register("oem touch-cal", cmd_oem_touch_cal, TRUE, FALSE);
	fastboot_register("oem dtbo-touch", cmd_oem_dtbo_touch, TRUE, FALSE);
	fastboot_register("oem touch-wizard", fastboot_touch_wizard, TRUE, FALSE);
	fastboot_register("oem touch-range", cmd_oem_touch_range, TRUE, FALSE);
	fastboot_register("oem touch-range-ui", fastboot_touch_range_ui, TRUE, FALSE);
	fastboot_register("oem touch-live:live", fastboot_touch_range_ui, TRUE, FALSE);
	fastboot_register("oem touch-dump", cmd_oem_touch_dump, TRUE, FALSE);
	fastboot_register("oem touch-tcs", cmd_oem_touch_tcs, TRUE, FALSE);
	fastboot_register("oem touch-para", cmd_oem_touch_para, TRUE, FALSE);
#endif
#endif
	fastboot_register("oem lcm-info", cmd_oem_lcm_info, TRUE, FALSE);
	fastboot_register("oem lcm-reinit", cmd_oem_lcm_reinit, TRUE, FALSE);
	fastboot_register("oem lcm-bias", cmd_oem_lcm_bias, TRUE, FALSE);
#if NOVALK_DEBUG
	fastboot_register("oem consys", cmd_oem_consys, TRUE, FALSE);
#endif
	fastboot_register("oem ramoops", cmd_oem_ramoops, TRUE, FALSE);
	fastboot_register("oem ramoops-info", cmd_oem_ramoops_info, TRUE, FALSE);
	fastboot_register("oem ramoops-hex", cmd_oem_ramoops_hex, TRUE, FALSE);
	fastboot_register("fetch:", cmd_fetch_ramoops, TRUE, FALSE);
	fastboot_register("oem cat", cmd_oem_cat, TRUE, FALSE);
	fastboot_register("oem help", cmd_oem_help, TRUE, FALSE);
}
