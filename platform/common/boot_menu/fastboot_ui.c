#include <string.h>
#include <printf.h>
#include <sys/types.h>
#include <platform/mt_typedefs.h>
#include <platform/mt_leds.h>
#include <platform/boot_mode.h>
#include <video.h>
#include <boot_menu.h>
#include <platform/mt_rtc.h>
#include <platform/mtk_wdt.h>
#include <platform/timer.h>
#include <platform/mt_gpt.h>
#include <dev/udc.h>
#ifdef MTK_TPD_SUPPORT
#include <kernel/thread.h>
#include <dev/tpd.h>
#include <target/cust_tpd.h>
#endif
#include "lock_store.h"
#include "nova_gfx.h"
#include "nova_input.h"
#include "nova_cat.h"

extern char sn_buf[];
extern int get_bat_volt(int times);
extern unsigned get_unlocked_status(void);
extern kal_bool pmic_chrdet_status(void);

#define FB_INFO_MAX	7
#define FB_LOG_MAX	3

struct fb_info_row {
	const char *label;
	char value[40];
	u32 color;
};

enum { FB_BTN_SYSTEM = 0, FB_BTN_RECOVERY = 1, FB_BTN_POWEROFF = 2, FB_BTN_COUNT = 3 };

static int g_ui_shown;
static int g_ui_usb;
static int g_w, g_h;

enum {
	FB_XFER_IDLE = 0,
	FB_XFER_ACTIVE,
	FB_XFER_DONE,
	FB_XFER_FAILED
};

static int g_xfer_state;
static u64 g_xfer_done;
static u64 g_xfer_total;
static ulong g_xfer_t0;
static ulong g_xfer_last_paint;
static unsigned g_xfer_final_ms;
static unsigned g_xfer_final_speed10;
static char g_xfer_msg[40];

/* Last status-bar clock drawn by the periodic tick. */
static char g_clock_text[16];
static int g_clock_text_ok;
static int g_clock_prefs_id;
static ulong g_clock_last_check;
static unsigned g_clock_paints;
static unsigned g_xfer_paints;
static unsigned g_xfer_events;

/*
 * Set while a fastboot command runs.  A tap must never reset the phone in the
 * middle of a flash, nor between the download/flash pairs of a split image,
 * so the buttons also stay dead for a moment afterwards.
 */
#define FB_IDLE_MS	3000
static volatile int g_busy;
static ulong g_idle_since;

void novalk_fastboot_ui_busy(int busy)
{
	g_busy = busy;
	if (!busy)
		g_idle_since = get_timer(0);
}

static int fb_touch_blocked(void)
{
	return g_busy || (g_idle_since && get_timer(g_idle_since) < FB_IDLE_MS);
}

static struct fb_info_row g_info[FB_INFO_MAX];
static int g_info_count;

static char g_cmd_log[FB_LOG_MAX][44];
static int g_cmd_count;

static struct nova_rect g_hero_r;
static struct nova_rect g_info_r;
static struct nova_rect g_usb_r;
static struct nova_rect g_log_r;
static struct nova_rect g_btn_r[FB_BTN_COUNT];

static void fb_copy_str(char *out, int out_len, const char *in, int in_len)
{
	int i;

	for (i = 0; i < in_len && i < out_len - 1; i++) {
		char c = in[i];

		if (!c)
			break;
		if (c < 0x20 || c > 0x7e)
			c = ' ';
		out[i] = c;
	}
	while (i > 0 && out[i - 1] == ' ')
		i--;
	out[i] = '\0';
}

static void fb_info_add(const char *label, const char *val, u32 col)
{
	if (g_info_count >= FB_INFO_MAX || !val || !val[0])
		return;
	g_info[g_info_count].label = label;
	g_info[g_info_count].color = col;
	snprintf(g_info[g_info_count].value, sizeof(g_info[g_info_count].value), "%s", val);
	g_info_count++;
}

static void fb_info_collect(void)
{
	const struct nova_theme *t = gfx_theme();
	char buf[48];
	unsigned unlocked;
	u32 hw, ram;
	int mv, pct;

	g_info_count = 0;

	unlocked = get_unlocked_status();
	if (unlocked <= 1)
		fb_info_add("BOOTLOADER", unlocked ? "UNLOCKED" : "LOCKED",
			    unlocked ? t->ok : t->warn);

	if (sn_buf[0] && strcmp(sn_buf, "0123456789ABCDEF") != 0)
		fb_info_add("SERIAL", sn_buf, 0xFFFFFF);

	if (g_boot_arg) {
		fb_copy_str(buf, sizeof(buf), g_boot_arg->pl_version,
			    sizeof(g_boot_arg->pl_version));
		if (buf[0])
			fb_info_add("PRELOADER", buf, 0xFFFFFF);
	}

	ram = nova_ram_total_mb();
	if (ram > 0) {
		snprintf(buf, sizeof(buf), "%u MB LPDDR", (unsigned)ram);
		fb_info_add("MEMORY", buf, 0xFFFFFF);
	}

	hw = mt_get_chip_hw_ver();
	if (hw) {
		snprintf(buf, sizeof(buf), "MT6765  0x%04X / 0x%04X",
			 hw, mt_get_chip_sw_ver());
		fb_info_add("CHIPSET", buf, 0xFFFFFF);
	}

	mv = get_bat_volt(1);
	if (mv > 0) {
		pct = nova_battery_percent(mv);
		snprintf(buf, sizeof(buf), "%d mV (%d%%)%s", mv, pct,
			 pmic_chrdet_status() == KAL_TRUE ? " CHG" : "");
		fb_info_add("BATTERY", buf,
			    pmic_chrdet_status() == KAL_TRUE ? t->ok : 0xFFFFFF);
	}

	fb_info_add("MENU LOCK",
		    lockstore_enabled() ?
		    (lockstore_type() == LOCK_PATTERN ? "PATTERN" : "PIN") : "DISABLED",
		    lockstore_enabled() ? t->ok : t->text_dim);
}

static void fb_card_solid(const struct nova_rect *r, int rad, int highlighted)
{
	const struct nova_theme *t = gfx_theme();
	u32 top = highlighted ? t->surface_sel : t->surface_hi;
	u32 bot = highlighted ? t->surface : t->bg_bot;

	gfx_fill_rrect_vgrad(r->x, r->y, r->w, r->h, rad, top, bot);
	gfx_fill_rrect_alpha(r->x + 2, r->y + 2, r->w - 4, r->h / 3,
			     rad > 2 ? rad - 2 : 0, 0xFFFFFF, 14);
	gfx_stroke_rrect(r->x, r->y, r->w, r->h, rad,
			 highlighted ? 2 : 1, highlighted ? t->accent : 0x5B7399);
}

static void fb_paint_usb(int online)
{
	const struct nova_theme *t = gfx_theme();
	const struct nova_rect *r = &g_usb_r;
	u32 dot_col = online ? t->ok : t->text_dim;

	fb_card_solid(r, 24, online);
	gfx_fill_circle(r->x + 42, r->y + r->h / 2, 14, online ? 0x0D4029 : 0x1E293B);
	gfx_fill_circle(r->x + 42, r->y + r->h / 2, 8, dot_col);

	gfx_draw_text(r->x + 76, r->y + 22, 2, online ? t->ok : 0xFFFFFF,
		      online ? "USB HOST CONNECTED" : "WAITING FOR USB CABLE");
	gfx_draw_text(r->x + 76, r->y + 62, 2, t->text_dim,
		      online ? "Ready for fastboot commands"
			     : "Connect phone to PC via USB");
}

static void fb_fmt_mb(char *buf, int len, u64 bytes)
{
	u64 tenths = (bytes * 10ULL + (1ULL << 19)) >> 20;

	snprintf(buf, len, "%u.%u MB",
		 (unsigned)(tenths / 10ULL), (unsigned)(tenths % 10ULL));
}

static unsigned fb_calc_speed10(u64 bytes, unsigned ms)
{
	u64 bps;

	if (!ms || !bytes)
		return 0;
	bps = (bytes * 1000ULL) / (u64)ms;
	return (unsigned)((bps * 10ULL + (1ULL << 19)) >> 20);
}

static void fb_fmt_time(char *buf, int len, unsigned ms)
{
	unsigned tenths = (ms + 50u) / 100u;

	snprintf(buf, len, "%u.%u s", tenths / 10u, tenths % 10u);
}

static void fb_log_add(const char *line)
{
	int i;

	if (!line || !line[0])
		return;

	if (g_cmd_count < FB_LOG_MAX) {
		snprintf(g_cmd_log[g_cmd_count], sizeof(g_cmd_log[0]), "%s", line);
		g_cmd_count++;
	} else {
		for (i = 0; i < FB_LOG_MAX - 1; i++)
			memcpy(g_cmd_log[i], g_cmd_log[i + 1], sizeof(g_cmd_log[0]));
		snprintf(g_cmd_log[FB_LOG_MAX - 1], sizeof(g_cmd_log[0]), "%s", line);
	}
}

static void fb_paint_console(void)
{
	const struct nova_theme *t = gfx_theme();
	const struct nova_rect *r = &g_log_r;
	int i;

	fb_card_solid(r, 24, 0);
	gfx_draw_text(r->x + 24, r->y + 18, 2, t->accent, "ACTIVITY CONSOLE");

	if (g_xfer_state != FB_XFER_IDLE) {
		char line[72], left[24], right[24];
		const char *status;
		u32 status_col;
		unsigned elapsed, speed10, pct = 0;

		if (g_xfer_state == FB_XFER_ACTIVE) {
			elapsed = (unsigned)(get_timer(0) - g_xfer_t0);
			speed10 = fb_calc_speed10(g_xfer_done, elapsed);
			status = "TRANSFERRING";
			status_col = t->accent;
		} else {
			elapsed = g_xfer_final_ms;
			speed10 = g_xfer_final_speed10;
			status = (g_xfer_state == FB_XFER_DONE) ? "COMPLETE" : "FAILED";
			status_col = (g_xfer_state == FB_XFER_DONE) ? t->ok : t->danger;
		}

		if (g_xfer_total)
			pct = (unsigned)((g_xfer_done * 100ULL) / g_xfer_total);
		if (pct > 100u)
			pct = 100u;

		gfx_draw_text_right(r->x + r->w - 24, r->y + 18, 2,
				    status_col, status);

		if (g_xfer_state == FB_XFER_ACTIVE) {
			fb_fmt_mb(left, sizeof(left), g_xfer_done);
			fb_fmt_mb(right, sizeof(right), g_xfer_total);
			snprintf(line, sizeof(line), "Transferring %s / %s (%u%%)",
				 left, right, pct);
		} else if (g_xfer_state == FB_XFER_DONE) {
			fb_fmt_mb(left, sizeof(left), g_xfer_done);
			snprintf(line, sizeof(line), "Transfer complete %s", left);
		} else {
			fb_fmt_mb(left, sizeof(left), g_xfer_done);
			fb_fmt_mb(right, sizeof(right), g_xfer_total);
			snprintf(line, sizeof(line), "Failed %s / %s: %s",
				 left, right, g_xfer_msg);
		}
		gfx_draw_text_clip(r->x + 24, r->y + 54, r->w - 48, 2,
				   g_xfer_state == FB_XFER_FAILED ? t->danger : 0xFFFFFF,
				   line);

		gfx_draw_progress(r->x + 24, r->y + 96, r->w - 48, 16, (int)pct,
				  t->border, status_col);

		fb_fmt_time(left, sizeof(left), elapsed);
		snprintf(line, sizeof(line), "Speed %u.%u MB/s  Time %s",
			 speed10 / 10u, speed10 % 10u, left);
		gfx_draw_text_clip(r->x + 24, r->y + 124, r->w - 48, 2,
				   t->text_dim, line);
		return;
	}

	if (!g_cmd_count) {
		gfx_draw_text(r->x + 24, r->y + 62, 2, t->text_dim,
			      "> fastboot devices");
		gfx_draw_text(r->x + 24, r->y + 98, 2, t->text_dim,
			      "> fastboot oem cosmic-info");
		return;
	}

	for (i = 0; i < g_cmd_count && i < FB_LOG_MAX; i++) {
		char line[50];
		int is_latest = (i == g_cmd_count - 1);

		snprintf(line, sizeof(line), "> %s", g_cmd_log[i]);
		gfx_draw_text_clip(r->x + 24, r->y + 56 + i * 36, r->w - 48, 2,
				   is_latest ? t->ok : t->text_dim, line);
	}
}

static void fb_paint_button(int idx, int pressed)
{
	static const char *const lbl[FB_BTN_COUNT] = { "SYSTEM", "RECOVERY", "POWER OFF" };
	static const int ico[FB_BTN_COUNT] = { ICON_SYSTEM, ICON_RECOVERY, ICON_POWER };
	static const u32 top[FB_BTN_COUNT] = { 0x22C55E, 0xF59E0B, 0xEF4444 };
	static const u32 bot[FB_BTN_COUNT] = { 0x059669, 0xEA580C, 0xB91C1C };
	const struct nova_rect *r = &g_btn_r[idx];

	fb_card_solid(r, 24, pressed);
	gfx_draw_app_icon(r->x + (r->w - 64) / 2, r->y + 16, 64,
			  ico[idx], top[idx], bot[idx], pressed);
	gfx_draw_text_center(r->x + r->w / 2, r->y + 92, 2, 0xFFFFFF, lbl[idx]);
}

#ifdef MTK_TPD_SUPPORT
static void fb_action(int idx)
{
	int i;

	nova_haptic_confirm();
	udc_stop();
	mdelay(100);
	nova_haptic_stop();
	mdelay(300);

	if (idx == FB_BTN_SYSTEM) {
		Set_Clr_RTC_PDN1_bit13(false);
		Set_RTC_Recovery_Mode(false);
		mtk_arch_reset(1);
		return;
	}

	if (idx == FB_BTN_RECOVERY) {
		Set_RTC_Recovery_Mode(1);
		Set_Clr_RTC_PDN1_bit13(true);
		mtk_arch_reset(1);
		return;
	}

	rtc_bbpu_power_down();
	for (i = 0; i < 10; i++) {
		mdelay(100);
		if (pmic_chrdet_status() == KAL_TRUE)
			break;
	}
	mtk_arch_reset(0);
}

static int fb_touch_thread(void *arg)
{
	int latched = 1;
	int miss = 0;
	int tx, ty, i;

	(void)arg;

	if (tpd_init() != 0)
		return 0;

	for (;;) {
		nova_haptic_service();
		if (fb_touch_blocked()) {
			/* the finger has to lift again afterwards */
			latched = 1;
			miss = 0;
			thread_sleep(16);
			continue;
		}
		if (tpd_read(&tx, &ty) == 1) {
			miss = 0;
			if (!latched) {
				int sx = tx * g_w / TPD_PANEL_WIDTH;
				int sy = ty * g_h / TPD_PANEL_HEIGHT;

				latched = 1;
				for (i = 0; i < FB_BTN_COUNT; i++) {
					if (!nova_inside(&g_btn_r[i], sx, sy))
						continue;
					fb_paint_button(i, 1);
					gfx_present();
					fb_action(i);
					break;
				}
			}
		} else if (latched && ++miss >= 4) {
			latched = 0;
		}
		thread_sleep(16);
	}

	return 0;
}

static void fb_touch_start(void)
{
	static int started;
	thread_t *t;

	if (started)
		return;

	t = thread_create("novalk_fb_touch", fb_touch_thread, NULL,
			  DEFAULT_PRIORITY, 16 * 1024);
	if (!t)
		return;

	started = 1;
	thread_resume(t);
}
#endif

void novalk_fastboot_ui_show(void)
{
	const struct nova_theme *t;
	struct novalk_prefs prefs;
	int mx = 32, cw, y, i;
	int bw, gap = 16;

	g_xfer_state = FB_XFER_IDLE;
	g_clock_text_ok = 0;
	g_clock_last_check = 0;
	g_clock_paints = 0;
	g_xfer_paints = 0;
	g_xfer_events = 0;
	mt65xx_backlight_on();
	lockstore_init();
	lockstore_get_prefs(&prefs);
	gfx_set_theme(prefs.theme_id);
	nova_haptic_set_enabled(prefs.haptics);
	novalk_backlight_set_percent(prefs.brightness);

	if (gfx_init(0) != 0)
		return;

	t = gfx_theme();
	g_w = gfx_width();
	g_h = gfx_height();
	cw = g_w - 2 * mx;

	fb_info_collect();

	gfx_draw_wallpaper();
	gfx_draw_status_bar("FASTBOOT", 0);

	y = NOVA_STATUS_BAR_H + 22;
	{
		int nw = gfx_text_width(4, COSMICLK_BRAND_A);
		int lw = gfx_text_width(4, COSMICLK_BRAND_B);
		int bx = (g_w - (nw + lw)) / 2;
		int pw = gfx_text_width(2, NOVALK_CREDIT_PREFIX);
		int cw2 = gfx_text_width(2, NOVALK_CREDIT_NAME);
		int cx = (g_w - (pw + cw2)) / 2;

		gfx_draw_text_shadow(bx, y, 4, t->accent, COSMICLK_BRAND_A);
		gfx_draw_text_shadow(bx + nw, y, 4, 0xFFFFFF, COSMICLK_BRAND_B);
		gfx_draw_star_accent(bx + nw + lw + 14, y + 26, 11, t->accent);
		y += 72;
		gfx_draw_text(cx, y, 2, t->text_dim, NOVALK_CREDIT_PREFIX);
		gfx_draw_text(cx + pw, y, 2, t->accent, NOVALK_CREDIT_NAME);
		y += 46;
	}

	g_hero_r.x = mx;
	g_hero_r.y = y;
	g_hero_r.w = cw;
	g_hero_r.h = 136;
	gfx_draw_glass_panel(&g_hero_r, 26, 195, 1);
	gfx_draw_app_icon(g_hero_r.x + 24, g_hero_r.y + 24, 88,
			  ICON_FASTBOOT, 0x2563EB, 0x06B6D4, 0);
	gfx_draw_text_shadow(g_hero_r.x + 134, g_hero_r.y + 26, 3, 0xFFFFFF, "FASTBOOT MODE");
	gfx_draw_text(g_hero_r.x + 134, g_hero_r.y + 82, 2, t->accent,
		      COSMICLK_DEVICE_SHORT "  -  USB FASTBOOT");
	y += g_hero_r.h + 22;

	g_info_r.x = mx;
	g_info_r.y = y;
	g_info_r.w = cw;
	g_info_r.h = 68 + g_info_count * 42 + 16;
	gfx_draw_glass_panel(&g_info_r, 26, 175, 0);
	gfx_draw_text(g_info_r.x + 24, g_info_r.y + 20, 2, t->accent, "DEVICE TELEMETRY");
	for (i = 0; i < g_info_count; i++) {
		int ry = g_info_r.y + 64 + i * 42;

		gfx_draw_text(g_info_r.x + 24, ry, 2, t->text_dim, g_info[i].label);
		gfx_draw_text_right(g_info_r.x + g_info_r.w - 24, ry, 2,
				    g_info[i].color, g_info[i].value);
	}
	y += g_info_r.h + 22;

	g_usb_r.x = mx;
	g_usb_r.y = y;
	g_usb_r.w = cw;
	g_usb_r.h = 114;
	fb_paint_usb(g_ui_usb);
	y += g_usb_r.h + 22;

	g_log_r.x = mx;
	g_log_r.y = y;
	g_log_r.w = cw;
	g_log_r.h = 176;
	fb_paint_console();
	y += g_log_r.h + 26;

	bw = (cw - (FB_BTN_COUNT - 1) * gap) / FB_BTN_COUNT;
	for (i = 0; i < FB_BTN_COUNT; i++) {
		g_btn_r[i].x = mx + i * (bw + gap);
		g_btn_r[i].y = y;
		g_btn_r[i].w = bw;
		g_btn_r[i].h = 136;
		fb_paint_button(i, 0);
	}

	gfx_present_full();
	g_ui_shown = 1;

#ifdef MTK_TPD_SUPPORT
	fb_touch_start();
#endif
}

/* Easter egg: show the cat for a few seconds, then bring the UI back. */
void novalk_fastboot_ui_cat(void)
{
	int x0, y0, x, y;

	if (!g_ui_shown)
		return;

	x0 = (g_w - CAT_W * 2) / 2;
	y0 = (g_h - CAT_H * 2) / 2;

	gfx_fill_rect(0, 0, g_w, g_h, 0x000000);
	for (y = 0; y < CAT_H; y++) {
		for (x = 0; x < CAT_W; x++) {
			u32 p = cat_pix[y * CAT_W + x];
			u32 r = (p >> 11) << 3;
			u32 g = ((p >> 5) & 0x3F) << 2;
			u32 b = (p & 0x1F) << 3;

			gfx_fill_rect(x0 + x * 2, y0 + y * 2, 2, 2,
				      (r << 16) | (g << 8) | b);
		}
	}
	gfx_draw_text_center(g_w / 2, y0 + CAT_H * 2 + 30, 4, 0xFFFFFF, "meow");
	gfx_present_full();

	{
		ulong t0 = get_timer(0);

		while (get_timer(t0) < 5000) {
			nova_haptic_service();
			mdelay(20);
		}
	}
	novalk_fastboot_ui_show();
}

void novalk_fastboot_ui_usb(int online)
{
	if (!g_ui_shown)
		return;

	online = online ? 1 : 0;
	if (online == g_ui_usb)
		return;

	g_ui_usb = online;
	fb_paint_usb(online);
	gfx_present();
}

void novalk_fastboot_ui_cmd(const char *cmd)
{
	if (!cmd || !cmd[0])
		return;

	fb_log_add(cmd);

	g_xfer_state = FB_XFER_IDLE;

	if (!g_ui_shown)
		return;

	fb_paint_console();
	gfx_present();
}

int novalk_fastboot_ui_active(void)
{
	return g_ui_shown;
}

/*
 * Refresh the status-bar clock while the fastboot UI is waiting for USB.
 * Called from the command loop's idle waits (see app/mt_boot/fastboot.c).
 * The legacy boot path never repaints the status bar, so the clock used to
 * stay frozen at the minute the mode was entered.  The screen is only
 * repainted when the rendered time (or the clock preferences) changes.
 */
void novalk_fastboot_ui_tick(void)
{
	struct rtc_time tm;
	struct novalk_prefs prefs;
	char clk[16];
	ulong now = get_timer(0);
	int prefs_id;

	if (!g_ui_shown)
		return;
	if (g_clock_last_check &&
	    (unsigned long)(now - g_clock_last_check) < 400u)
		return;
	g_clock_last_check = now ? now : 1;

	if (nova_time_local(&tm)) {
		nova_fmt_clock(clk, sizeof(clk), &tm, 0);
	} else {
		u32 up = nova_uptime_s();
		snprintf(clk, sizeof(clk), "%02u:%02u",
			 (unsigned)((up / 3600u) % 100u),
			 (unsigned)((up / 60u) % 60u));
	}

	lockstore_get_prefs(&prefs);
	prefs_id = ((int)prefs.tz_offset_min << 1) | (prefs.clock_12h ? 1 : 0);

	if (g_clock_text_ok && prefs_id == g_clock_prefs_id &&
	    strcmp(clk, g_clock_text) == 0)
		return;

	snprintf(g_clock_text, sizeof(g_clock_text), "%s", clk);
	g_clock_prefs_id = prefs_id;
	g_clock_text_ok = 1;

	gfx_draw_status_bar("FASTBOOT", 0);
	gfx_present();
	g_clock_paints++;
}

unsigned novalk_fastboot_ui_clock_paints(void)
{
	return g_clock_paints;
}

const char *novalk_fastboot_ui_clock_last(void)
{
	return g_clock_text_ok ? g_clock_text : "-";
}

void novalk_fastboot_ui_transfer_begin(u64 total)
{
	char mb[24], line[44];

	if (!g_ui_shown)
		return;

	g_xfer_state = FB_XFER_ACTIVE;
	g_xfer_done = 0;
	g_xfer_total = total;
	g_xfer_t0 = get_timer(0);
	g_xfer_last_paint = 0;
	g_xfer_final_ms = 0;
	g_xfer_final_speed10 = 0;
	g_xfer_msg[0] = '\0';

	fb_fmt_mb(mb, sizeof(mb), total);
	snprintf(line, sizeof(line), "Transferring %s", mb);
	fb_log_add(line);
	g_xfer_events++;

	fb_paint_console();
	gfx_present();
	g_xfer_paints++;
}

static int fb_xfer_can_paint(void)
{
	ulong now = get_timer(0);

	if (g_xfer_last_paint && (now - g_xfer_last_paint) < 80u)
		return 0;
	g_xfer_last_paint = now ? now : 1u;
	return 1;
}

void novalk_fastboot_ui_transfer_advance(u64 bytes)
{
	if (!g_ui_shown || g_xfer_state != FB_XFER_ACTIVE)
		return;

	if (bytes) {
		g_xfer_done += bytes;
		if (g_xfer_total && g_xfer_done > g_xfer_total)
			g_xfer_done = g_xfer_total;
	}

	if (!fb_xfer_can_paint())
		return;

	fb_paint_console();
	gfx_present();
	g_xfer_paints++;
}

void novalk_fastboot_ui_transfer_update(u64 done, u64 total)
{
	if (!g_ui_shown || g_xfer_state != FB_XFER_ACTIVE)
		return;

	if (total)
		g_xfer_total = total;
	if (g_xfer_total && done > g_xfer_total)
		done = g_xfer_total;
	g_xfer_done = done;

	if (!fb_xfer_can_paint())
		return;

	fb_paint_console();
	gfx_present();
	g_xfer_paints++;
}

void novalk_fastboot_ui_transfer_end(int ok, const char *msg)
{
	char mb[24], line[44];
	ulong now;
	unsigned elapsed;

	if (!g_ui_shown || g_xfer_state != FB_XFER_ACTIVE)
		return;

	if (ok)
		g_xfer_done = g_xfer_total;

	now = get_timer(0);
	elapsed = (unsigned)(now - g_xfer_t0);
	g_xfer_final_ms = elapsed;
	g_xfer_final_speed10 = fb_calc_speed10(g_xfer_done, elapsed);
	g_xfer_msg[0] = '\0';
	if (msg && msg[0])
		fb_copy_str(g_xfer_msg, (int)sizeof(g_xfer_msg),
			    msg, (int)strlen(msg));
	g_xfer_state = ok ? FB_XFER_DONE : FB_XFER_FAILED;

	fb_fmt_mb(mb, sizeof(mb), g_xfer_done);
	if (ok)
		snprintf(line, sizeof(line), "Transfer complete %s", mb);
	else
		snprintf(line, sizeof(line), "Transfer failed %s", mb);
	fb_log_add(line);
	g_xfer_events++;

	fb_paint_console();
	gfx_present_full();
	g_xfer_paints++;
}

unsigned novalk_fastboot_ui_transfer_paints(void)
{
	return g_xfer_paints;
}

unsigned novalk_fastboot_ui_transfer_events(void)
{
	return g_xfer_events;
}
