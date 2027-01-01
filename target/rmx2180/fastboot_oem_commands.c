#include <boot_menu.h>
#include <debug.h>
#include <reg.h>
#include <string.h>
#include <stdlib.h>
#include <printf.h>
#include <target.h>
#include <platform/mt_typedefs.h>
#include <platform/mt_reg_base.h>
#include <platform/boot_mode.h>
#include <platform/mt_leds.h>
#include <platform/mt_rtc.h>
#include <platform/mtk_wdt.h>
#include <platform/mt_gpt.h>
#include <platform/ram_console.h>
#include <dev/udc.h>
#include <dev/mrdump.h>
#include <env.h>
#include "../../platform/common/boot_menu/lock_store.h"
#ifdef MTK_TPD_SUPPORT
#include <dev/tpd.h>
#endif

extern void fastboot_register(const char *prefix,
			      void (*handle)(const char *arg, void *data, unsigned sz),
			      unsigned allowed_when_security_on,
			      unsigned forbidden_when_lock_on);
extern void fastboot_info(const char *reason);
extern void fastboot_okay(const char *info);
extern void fastboot_fail(const char *reason);
extern int get_bat_volt(int times);
extern unsigned get_unlocked_status(void);
extern kal_bool pmic_chrdet_status(void);

static int fb_bat_pct(int mv)
{
	if (mv <= 3400)
		return 0;
	if (mv >= 4300)
		return 100;
	return ((mv - 3400) * 100) / 900;
}

static u32 fb_ram_mb(void)
{
	u64 total = 0;
	u32 i;

	if (!g_boot_arg)
		return 0;
	for (i = 0; i < g_boot_arg->dram_rank_num && i < 4; i++)
		total += g_boot_arg->dram_rank_size[i];
	return (u32)(total >> 20);
}

static void cmd_oem_novalk_info(const char *arg, void *data, unsigned sz)
{
	char msg[60];
	int mv = get_bat_volt(1);
	u32 ram = fb_ram_mb();

	(void)arg;
	(void)data;
	(void)sz;

	fastboot_info("CosmicLK V1.1 - Realme C21 (RMX3201)");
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
	if (pct < 10 || pct > 100) {
		fastboot_fail("range must be 10..100");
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

static void cmd_oem_cat(const char *arg, void *data, unsigned sz)
{
	const char *end;
	struct novalk_prefs p;
	int on;
	int save_ret;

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
	lockstore_get_prefs(&p);
	p.boot_cat_anim = on ? NOVALK_CAT_ANIM_ON : NOVALK_CAT_ANIM_OFF;
	save_ret = lockstore_save_prefs(&p);
	if (on)
		fastboot_info(save_ret ?
			      "cat anim: ON (session-only)" :
			      "cat anim: ON");
	else
		fastboot_info(save_ret ?
			      "cat anim: OFF (session-only)" :
			      "cat anim: OFF");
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
	u32 off = 0, len = 0, chunk, done;
	unsigned char *p;
	const char *sep;
	char *end;
	char msg[48];
	char hdr[16];
	int ret;

	(void)data;
	(void)sz;

	while (arg && *arg == ' ')
		arg++;
	if (!arg || !*arg) {
		fastboot_fail("unknown partition");
		return;
	}
	sep = strchr(arg, ':');
	if (!sep)
		sep = arg + strlen(arg);
	if ((u32)(sep - arg) != 7 || strncmp(arg, "ramoops", 7)) {
		fastboot_fail("unknown partition");
		return;
	}
	if (*sep == ':') {
		sep++;
		if (*sep) {
			off = (u32)strtoul(sep, &end, 0);
			sep = end;
			if (*sep == ':') {
				sep++;
				if (*sep)
					len = (u32)strtoul(sep, NULL, 0);
			}
		}
	}

	if (!ram_console_pstore_info_safe(&addr, &size, &console_size,
					   &pmsg_size)) {
		fastboot_fail("no pstore");
		return;
	}
	if (off >= size) {
		fastboot_fail("offset out of range");
		return;
	}
	if (len == 0 || len > size - off)
		len = size - off;
	if (len == 0) {
		fastboot_fail("empty range");
		return;
	}
	if (len > 0x100000) {
		fastboot_fail("fetch too large");
		return;
	}

	snprintf(msg, sizeof(msg), "ramoops fetch off=0x%08x len=0x%08x",
		 (unsigned)off, (unsigned)len);
	fastboot_info(msg);

	snprintf(hdr, sizeof(hdr), "DATA%08x", (unsigned)len);
	ret = usb_write_with_timeout(hdr, strlen(hdr), 5000);
	if (ret != (int)strlen(hdr)) {
		fastboot_fail("usb write failed");
		return;
	}
	p = (unsigned char *)(unsigned long)addr + off;
	for (done = 0; done < len; done += chunk) {
		chunk = len - done;
		if (chunk > 16383)	/* not a 512 multiple: no trailing ZLP */
			chunk = 16383;
		ret = usb_write_with_timeout(p + done, chunk, 5000);
		if (ret != (int)chunk) {
			fastboot_fail("usb write failed");
			return;
		}
	}
	fastboot_okay("");
}

void fastboot_oem_register(void)
{
	fastboot_register("oem cosmic-info", cmd_oem_novalk_info, TRUE, FALSE);
	fastboot_register("oem novalk-info", cmd_oem_novalk_info, TRUE, FALSE);
	fastboot_register("oem battery", cmd_oem_novalk_battery, TRUE, FALSE);
	fastboot_register("oem backlight", cmd_oem_novalk_backlight, TRUE, FALSE);
	fastboot_register("oem reboot-menu", cmd_oem_novalk_reboot_menu, TRUE, FALSE);
	fastboot_register("oem reboot-system", cmd_oem_reboot_system, TRUE, FALSE);
	fastboot_register("oem boot-system", cmd_oem_boot_system, TRUE, FALSE);
	fastboot_register("oem boot-recovery", cmd_oem_boot_recovery, TRUE, FALSE);
	fastboot_register("oem boot-menu", cmd_oem_boot_menu, TRUE, FALSE);
	fastboot_register("oem ramoops", cmd_oem_ramoops, TRUE, FALSE);
	fastboot_register("oem ramoops-info", cmd_oem_ramoops_info, TRUE, FALSE);
	fastboot_register("oem ramoops-hex", cmd_oem_ramoops_hex, TRUE, FALSE);
	fastboot_register("fetch:", cmd_fetch_ramoops, TRUE, FALSE);
	fastboot_register("oem cat", cmd_oem_cat, TRUE, FALSE);
}
