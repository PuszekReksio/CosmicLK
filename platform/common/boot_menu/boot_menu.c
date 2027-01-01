/* Copyright Statement:
*
* This software/firmware and related documentation ("MediaTek Software") are
* protected under relevant copyright laws. The information contained herein
* is confidential and proprietary to MediaTek Inc. and/or its licensors.
* Without the prior written permission of MediaTek inc. and/or its licensors,
* any reproduction, modification, use or disclosure of MediaTek Software,
* and information contained herein, in whole or in part, shall be strictly prohibited.
*/
/* MediaTek Inc. (C) 2019. All rights reserved. */

#include <stdlib.h>
#include <compiler.h>
#include <debug.h>
#include <err.h>
#include <string.h>
#include <printf.h>
#include <sys/types.h>
#include <platform/mt_typedefs.h>
#include <platform/boot_mode.h>
#include <platform/mtk_key.h>
#include <platform/mt_leds.h>
#include <platform/mt_gpt.h>
#include <platform/mt_pmic.h>
#include <platform/mt_rtc.h>
#include <platform/mtk_wdt.h>
#include <platform/timer.h>
#include <target/cust_key.h>
#include <video.h>
#include <boot_menu.h>
#ifdef MTK_TPD_SUPPORT
#include <dev/tpd.h>
#include <target/cust_tpd.h>
#endif
#include "lock_store.h"
#include "nova_gfx.h"
#include "nova_input.h"

extern kal_bool pmic_chrdet_status(void);
extern void mt_set_serial_num(void);
extern int mtk_wdt_boot_check(void);
extern bool rtc_2sec_boot_check(void);

struct boot_menu_entry {
	u8 boot_mode;
	int icon;
	u32 c_top;
	u32 c_bot;
	const char *label;
	const char *desc;
};

static const struct boot_menu_entry ui_entry[] = {
	{
		FASTBOOT, ICON_FASTBOOT, 0x2563EB, 0x06B6D4,
		"Fastboot Mode", "USB flashing & bootloader"
	},
	{
		NORMAL_BOOT, ICON_SYSTEM, 0x22C55E, 0x059669,
		"Boot to System", "Start Android normally"
	},
	{
		RECOVERY_BOOT, ICON_RECOVERY, 0xF59E0B, 0xEA580C,
		"Recovery Mode", "System recovery & tools"
	},
};

#define BOOT_MENU_ENTRIES	((int)countof(ui_entry))
#define BOOT_MENU_DEFAULT_ENTRY	1

struct dock_item {
	int icon;
	u32 c_top;
	u32 c_bot;
	const char *label;
};

static const struct dock_item g_dock[4] = {
	{ ICON_NOVAOS,   0x6366F1, 0xA855F7, "CosmicOS" },
	{ ICON_PACMAN,   0x1E293B, 0x0F172A, "Pac-Man" },
	{ ICON_SECURITY, 0x10B981, 0x047857, "Lock" },
	{ ICON_POWER,    0xEF4444, 0xB91C1C, "Power" },
};

static int g_w, g_h;
static int g_touch_ok;
static struct nova_rect g_cards[BOOT_MENU_ENTRIES];
static u32 *g_shine_bg;
static int g_shine_idx = -1, g_shine_dirty, g_shine_alloc;
static u32 g_shine_last_idx;
static u32 g_timeout_last_idx;
static u32 *g_card_bg[BOOT_MENU_ENTRIES];
static int g_card_bg_valid[BOOT_MENU_ENTRIES];
static int g_card_bg_alloc;
static u32 *g_timer_bg;
static int g_timer_bg_valid, g_timer_bg_alloc;
#define MENU_TRANS_MS	180u
#define SHINE_PERIOD_MS	2600u
#define SHINE_SWEEP_MS	1100u
#define SHINE_HALF_W	110
#define SHINE_PEAK_A	100
static struct nova_rect g_dock_panel;
static struct nova_rect g_dock_btn[4];
static int g_brand_y, g_timer_y, g_hint_y;

static void menu_layout(void)
{
	int cw, cx, cy, ch, gap, i;
	int dw, dx, dy, dh, dgap;

	g_w = gfx_width();
	g_h = gfx_height();

	g_brand_y = gfx_status_bar_h() + 34;

	cw = g_w - 64;
	if (cw > 656)
		cw = 656;
	cx = (g_w - cw) / 2;
	ch = 166;
	gap = 24;
	cy = g_brand_y + 236;

	for (i = 0; i < BOOT_MENU_ENTRIES; i++) {
		g_cards[i].x = cx;
		g_cards[i].y = cy + i * (ch + gap);
		g_cards[i].w = cw;
		g_cards[i].h = ch;
	}

	g_timer_y = g_cards[BOOT_MENU_ENTRIES - 1].y + ch + 34;

	g_dock_panel.w = cw;
	g_dock_panel.h = 176;
	g_dock_panel.x = cx;
	g_dock_panel.y = g_h - 270;

	dw = 114;
	dh = 114;
	dgap = (g_dock_panel.w - 4 * dw) / 5;
	dy = g_dock_panel.y + 18;
	for (i = 0; i < 4; i++) {
		dx = g_dock_panel.x + dgap + i * (dw + dgap);
		g_dock_btn[i].x = dx;
		g_dock_btn[i].y = dy;
		g_dock_btn[i].w = dw;
		g_dock_btn[i].h = dh;
	}

	g_hint_y = g_dock_panel.y + g_dock_panel.h + 28;
}

static void menu_power_off(void)
{
	int i;
	struct novalk_prefs p;

	gfx_clear_bg();
	gfx_draw_text_center(g_w / 2, g_h / 2 - 24, 3, gfx_theme()->text, "POWERING OFF...");
	gfx_present_full();

	lockstore_get_prefs(&p);
	nova_haptic_set_enabled(p.haptics);
	nova_haptic_set_level(p.haptic_level);
	{ int bv_ms = novalk_boot_vib_ms_eff(&p); int bv_lvl = novalk_boot_vib_level_eff(&p); if (p.boot_vib != NOVALK_BOOT_VIB_OFF && p.haptics && bv_lvl > 0) { nova_haptic_pulse_ex(bv_ms, bv_lvl); { ulong t0 = get_timer(0); while (get_timer(t0) < (ulong)bv_ms) { nova_haptic_service(); mdelay(10); } } nova_haptic_stop(); } }

	rtc_bbpu_power_down();
	for (i = 0; i < 10; i++) {
		mdelay(100);
		if (pmic_chrdet_status() == KAL_TRUE)
			break;
	}
	mtk_arch_reset(0);
}

static void menu_draw_card_amt(int idx, int amt)
{
	const struct nova_theme *t = gfx_theme();
	const struct nova_rect *r = &g_cards[idx];
	int isz = 98;
	int ix = r->x + 28;
	int iy = r->y + (r->h - isz) / 2;
	int tx = ix + isz + 28;
	int ty = r->y + 34;
	u32 fill_col = gfx_lerp_color(0x0B1324, t->surface_sel, amt, 255);

	gfx_draw_shadow(r->x, r->y, r->w, r->h, 28, 5 + 2 * amt / 255);
	gfx_fill_rrect_alpha(r->x, r->y, r->w, r->h, 28, fill_col,
			     (u8)(148 + 57 * amt / 255));
	gfx_fill_rrect_alpha(r->x + 2, r->y + 2, r->w - 4, r->h / 3, 26,
			     0xFFFFFF, 16);
	gfx_stroke_rrect(r->x, r->y, r->w, r->h, 28, amt > 128 ? 2 : 1,
			 gfx_lerp_color(0x5B7399, t->accent, amt, 255));
	if (amt)
		gfx_fill_rrect_alpha(r->x + 8, r->y + 34, 6, r->h - 68, 3,
				     t->accent, (u8)amt);

	gfx_draw_app_icon(ix, iy, isz, ui_entry[idx].icon,
			  ui_entry[idx].c_top, ui_entry[idx].c_bot, 0);

	gfx_draw_text_shadow(tx, ty, 3, 0xFFFFFF, ui_entry[idx].label);
	gfx_draw_text(tx, ty + 56, 2,
		      gfx_lerp_color(t->text_dim, t->accent, amt, 255),
		      ui_entry[idx].desc);

	gfx_draw_icon(ICON_CHEVRON, r->x + r->w - 34, r->y + r->h / 2, 26,
		      gfx_lerp_color(fill_col, t->accent, amt, 255));
}

static void menu_draw_card(int idx, int selected)
{
	menu_draw_card_amt(idx, selected ? 255 : 0);
}

static void menu_card_expanded(int idx, struct nova_rect *er)
{
	const struct nova_rect *r = &g_cards[idx];

	er->x = r->x - 8;
	er->y = r->y - 8;
	er->w = r->w + 16;
	er->h = r->h + 24;
}

static void menu_timer_expanded(struct nova_rect *er)
{
	er->x = g_cards[0].x - 8;
	er->y = g_timer_y - 8;
	er->w = g_cards[0].w + 16;
	er->h = 96;
}

static void menu_card_bg_capture(int idx)
{
	struct nova_rect er;
	int need;

	menu_card_expanded(idx, &er);
	need = er.w * er.h;
	if (!g_card_bg[idx] || need > g_card_bg_alloc) {
		if (need > g_card_bg_alloc) {
			int i;

			for (i = 0; i < BOOT_MENU_ENTRIES; i++) {
				free(g_card_bg[i]);
				g_card_bg[i] = NULL;
				g_card_bg_valid[i] = 0;
			}
			g_card_bg_alloc = 0;
		}
		if (!g_card_bg[idx]) {
			g_card_bg[idx] = (u32 *)malloc((size_t)need * 4u);
			if (!g_card_bg[idx]) {
				g_card_bg_valid[idx] = 0;
				return;
			}
			g_card_bg_alloc = need;
		}
	}
	gfx_save_rect(er.x, er.y, er.w, er.h, g_card_bg[idx]);
	g_card_bg_valid[idx] = 1;
}

static void menu_timer_bg_capture(void)
{
	struct nova_rect er;
	int need;

	menu_timer_expanded(&er);
	need = er.w * er.h;
	if (!g_timer_bg || need > g_timer_bg_alloc) {
		free(g_timer_bg);
		g_timer_bg = NULL;
		g_timer_bg_valid = 0;
		g_timer_bg_alloc = 0;
		g_timer_bg = (u32 *)malloc((size_t)need * 4u);
		if (!g_timer_bg)
			return;
		g_timer_bg_alloc = need;
	}
	gfx_save_rect(er.x, er.y, er.w, er.h, g_timer_bg);
	g_timer_bg_valid = 1;
}

static void menu_shine_snapshot(int idx)
{
	const struct nova_rect *r;

	if (idx < 0 || idx >= BOOT_MENU_ENTRIES)
		return;
	r = &g_cards[idx];
	if (!g_shine_bg) {
		g_shine_bg = (u32 *)malloc((size_t)r->w * (size_t)r->h * 4u);
		if (g_shine_bg)
			g_shine_alloc = r->w * r->h;
	}
	if (g_shine_bg && r->w * r->h <= g_shine_alloc) {
		gfx_save_rect(r->x, r->y, r->w, r->h, g_shine_bg);
		g_shine_idx = idx;
		g_shine_dirty = 0;
	}
}

static void menu_draw_dock(int power_armed)
{
	const struct nova_theme *t = gfx_theme();
	int i;

	gfx_draw_glass_panel(&g_dock_panel, 38, 138, 0);

	for (i = 0; i < 4; i++) {
		const struct nova_rect *b = &g_dock_btn[i];
		const char *lbl = (i == 3 && power_armed) ? "CONFIRM" : g_dock[i].label;
		u32 fg = (i == 3 && power_armed) ? t->danger : 0xFFFFFF;

		gfx_draw_app_icon(b->x, b->y, b->w, g_dock[i].icon,
				  g_dock[i].c_top, g_dock[i].c_bot,
				  (i == 3 && power_armed));
		gfx_draw_text_center(b->x + b->w / 2, b->y + b->h + 10, 2, fg, lbl);
	}
}

static void menu_draw_all(int select, int power_armed, int timeout_rem_ms, int timeout_tot_ms,
			  int show_diag, int auto_boot_dest)
{
	const struct nova_theme *t = gfx_theme();
	int nova_w, lk_w, x, i;
	int pw, nw, cx;

	gfx_draw_wallpaper();
	gfx_draw_status_bar(NULL, g_touch_ok);

	nova_w = gfx_text_width(5, COSMICLK_BRAND_A);
	lk_w = gfx_text_width(5, COSMICLK_BRAND_B);
	x = (g_w - (nova_w + lk_w)) / 2;
	gfx_draw_text_shadow(x, g_brand_y, 5, t->accent, COSMICLK_BRAND_A);
	gfx_draw_text_shadow(x + nova_w, g_brand_y, 5, 0xFFFFFF, COSMICLK_BRAND_B);
	gfx_draw_star_accent(x + nova_w + lk_w + 18, g_brand_y + 34, 14, t->accent);
	gfx_glow_begin(x + nova_w + lk_w + 18, g_brand_y + 34, 1);

	gfx_draw_pill((g_w - 420) / 2, g_brand_y + 92, 420, 42,
		      0x142038, 0xE2ECFF, COSMICLK_DEVICE, 2);

	pw = gfx_text_width(2, NOVALK_CREDIT_PREFIX);
	nw = gfx_text_width(2, NOVALK_CREDIT_NAME);
	cx = (g_w - (pw + nw)) / 2;
	gfx_draw_text(cx, g_brand_y + 148, 2, t->text_dim, NOVALK_CREDIT_PREFIX);
	gfx_draw_text(cx + pw, g_brand_y + 148, 2, t->accent, NOVALK_CREDIT_NAME);

	gfx_fill_hgrad((g_w - 160) / 2, g_brand_y + 194, 160, 4, t->accent, 0x8B5CF6);

	for (i = 0; i < BOOT_MENU_ENTRIES; i++)
		menu_card_bg_capture(i);

	for (i = 0; i < BOOT_MENU_ENTRIES; i++)
		menu_draw_card(i, i == select);

	menu_shine_snapshot(select);

	menu_timer_bg_capture();

	if (timeout_tot_ms > 0 && timeout_rem_ms > 0) {
		char tb[48];
		int pct = (timeout_rem_ms * 100) / timeout_tot_ms;
		int sec = (timeout_rem_ms + 999) / 1000;
		struct nova_rect tr = { g_cards[0].x, g_timer_y, g_cards[0].w, 72 };

		gfx_draw_glass_panel(&tr, 20, 145, 0);
		snprintf(tb, sizeof(tb), "%s %ds",
			 nova_tr(auto_boot_dest == NOVALK_AUTOBOOT_FASTBOOT ?
				 "Auto-booting Fastboot in" :
				 "Auto-booting System in"), sec);
		gfx_draw_text_center(g_w / 2, tr.y + 12, 2, 0xFFFFFF, tb);
		gfx_draw_progress(tr.x + 28, tr.y + 50, tr.w - 56, 10, pct,
				  t->border, t->accent);
	}

	if (g_touch_ok) {
		menu_draw_dock(power_armed);
		gfx_draw_text_center(g_w / 2, g_hint_y, 2, t->text_dim,
				     "Tap card twice or use VOL / POWER");
	} else {
		gfx_draw_text_center(g_w / 2, g_hint_y, 2, t->text_dim,
				     "VOL+/- move    POWER confirm");
	}

#ifdef MTK_TPD_SUPPORT
	if (show_diag) {
		char dl[104];

		tpd_diag_line(0, dl, sizeof(dl));
		gfx_draw_text_center(g_w / 2, g_hint_y + 38, 1, t->accent, dl);
	}
#else
	(void)show_diag;
#endif
}

static void menu_shine_clean(const struct nova_rect *r)
{
	gfx_restore_rect(r->x, r->y, r->w, r->h, g_shine_bg);
	gfx_present();
	g_shine_dirty = 0;
}

static void menu_shine_tick(int select)
{
	struct novalk_prefs prefs;
	const struct nova_rect *r;
	unsigned long ph = 0;
	int a_peak, cx, y;

	if (!g_shine_bg || g_shine_idx != select ||
	    select < 0 || select >= BOOT_MENU_ENTRIES)
		return;
	r = &g_cards[select];

	lockstore_get_prefs(&prefs);
	if (!novalk_glow_enabled(&prefs)) {
		if (g_shine_dirty)
			menu_shine_clean(r);
		return;
	}
	if (!gfx_frame_due(&g_shine_last_idx))
		return;

	ph = get_timer(0) % SHINE_PERIOD_MS;
	if (ph >= SHINE_SWEEP_MS) {
		if (g_shine_dirty)
			menu_shine_clean(r);
		return;
	}

	if (ph < 180)
		a_peak = (int)ph * 255 / 180 * SHINE_PEAK_A / 255;
	else if (ph > 900)
		a_peak = (int)(SHINE_SWEEP_MS - ph) * 255 / 200 * SHINE_PEAK_A / 255;
	else
		a_peak = SHINE_PEAK_A;
	if (a_peak == 0) {
		if (g_shine_dirty)
			menu_shine_clean(r);
		return;
	}

	cx = (r->x - 158) + (r->w + 316) * (int)ph / (int)SHINE_SWEEP_MS;

	gfx_restore_rect(r->x, r->y, r->w, r->h, g_shine_bg);
	for (y = r->y; y < r->y + r->h; y++) {
		int row_cx = cx + (y - (r->y + r->h / 2)) / 2;
		int t = y - r->y;
		int b = r->y + r->h - 1 - y;
		int m = t < b ? t : b;
		int ins, s;

		if (m > 28)
			m = 28;
		ins = 28 - m;
		if (ins < 0)
			ins = 0;

		for (s = -SHINE_HALF_W; s < SHINE_HALF_W; s += 16) {
			int d = s + 8;
			int a, x0, x1;

			if (d < 0)
				d = -d;
			a = a_peak * (SHINE_HALF_W - d) * (SHINE_HALF_W - d) /
			    (SHINE_HALF_W * SHINE_HALF_W);
			x0 = row_cx + s;
			if (x0 < r->x + ins)
				x0 = r->x + ins;
			x1 = row_cx + s + 16;
			if (x1 > r->x + r->w - ins)
				x1 = r->x + r->w - ins;
			if (a > 0 && x1 > x0)
				gfx_fill_rect_alpha(x0, y, x1 - x0, 1,
						    0xFFFFFF, (u8)a);
		}
	}
	gfx_present();
	g_shine_dirty = 1;
}

static void menu_trans_paint_pair(int from, int to, int amt_from, int amt_to)
{
	struct nova_rect er;

	if (from >= 0 && from < BOOT_MENU_ENTRIES && g_card_bg_valid[from]) {
		menu_card_expanded(from, &er);
		gfx_restore_rect(er.x, er.y, er.w, er.h, g_card_bg[from]);
	}
	menu_draw_card_amt(from, amt_from);
	if (to >= 0 && to < BOOT_MENU_ENTRIES && g_card_bg_valid[to]) {
		menu_card_expanded(to, &er);
		gfx_restore_rect(er.x, er.y, er.w, er.h, g_card_bg[to]);
	}
	menu_draw_card_amt(to, amt_to);
}

static void menu_trans_land(int from, int to, int snapshot)
{
	menu_trans_paint_pair(from, to, 0, 255);
	gfx_present();
	if (snapshot)
		menu_shine_snapshot(to);
}

static void menu_trans_begin(int from, int to, int erase_timer,
			     int *trans_active, int *trans_from, int *trans_to,
			     ulong *trans_start, u32 *trans_last_idx)
{
	if (*trans_active)
		menu_trans_land(*trans_from, *trans_to, 0);
	if (erase_timer && g_timer_bg_valid) {
		struct nova_rect er;

		menu_timer_expanded(&er);
		gfx_restore_rect(er.x, er.y, er.w, er.h, g_timer_bg);
	}
	*trans_from = from;
	*trans_to = to;
	*trans_start = get_timer(0);
	*trans_last_idx = gfx_frame_index();
	*trans_active = 1;
}

static void novalk_boot_vib(const struct novalk_prefs *p)
{
	nova_haptic_set_enabled(p->haptics);
	nova_haptic_set_level(p->haptic_level);
	/* stock power-on vibration; skip on warm reboots */
	{ int bv_lvl = novalk_boot_vib_level_eff(p); int bv_ms = novalk_boot_vib_ms_eff(p); if (p->boot_vib != NOVALK_BOOT_VIB_OFF && p->haptics && bv_lvl > 0 && !rtc_2sec_boot_check() && mtk_wdt_boot_check() == WDT_NOT_WDT_REBOOT) { nova_haptic_pulse_ex(bv_ms, bv_lvl); mdelay(bv_ms); nova_haptic_service(); } }
}

#ifdef NOVALK_UNDERVOLTAGE_GUARD
#ifndef BATTERY_LOWVOL_THRESOLD
#define BATTERY_LOWVOL_THRESOLD	3450
#endif
extern int get_bat_volt(int times);

static struct nova_input g_uv_in;
static struct nova_rect g_uv_btn;
static int g_uv_init_done;
static int g_uv_last_mv = -9999;
#ifdef NOVALK_AUTOBOOT_NO_KPOC
static int g_uv_suspended;
static int g_uv_last_charging = -1;
static ulong g_uv_idle_ms;
#endif

/* Undervoltage guard screen, polled ~1x/s from the charger loop in
 * mtk_charger.c while waiting for VBAT to recover. Returns 1 when the
 * user demands a force boot (big button, POWER or VOL+). */
int novalk_undervoltage_poll(void)
{
	int mv, pct, charging, ev, x = 0, y = 0, touching;

	if (!g_uv_init_done) {
		g_uv_init_done = 1;
#ifdef MTK_TPD_SUPPORT
		if (tpd_init() == 0)
			g_touch_ok = 1;
		else
			g_touch_ok = 0;
#else
		g_touch_ok = 0;
#endif
		mtk_keypad_init();
		gfx_init(1);
		nova_haptic_set_enabled(0);
		novalk_backlight_set_percent(35);
		nova_input_init(&g_uv_in, g_touch_ok);
#ifdef NOVALK_AUTOBOOT_NO_KPOC
		g_uv_idle_ms = get_timer(0);
#endif
	}
	mv = get_bat_volt(5);
	pct = (mv - 3000) * 100 / 1200;
	if (pct < 0)
		pct = 0;
	else if (pct > 100)
		pct = 100;
	charging = (upmu_is_chr_det() == KAL_TRUE);
	/* Recovered: leave the guard immediately (return 2) instead of
	 * waiting for the charger loop's end-of-iteration re-read -
	 * otherwise the screen lingers showing VBAT already above the
	 * minimum. Also avoids drawing at all on a spurious entry. */
	if (mv >= BATTERY_LOWVOL_THRESOLD)
		return 2;
	ev = nova_input_poll(&g_uv_in, &x, &y, &touching);
#ifdef NOVALK_AUTOBOOT_NO_KPOC
	/* Autoboot variant: after 10s idle, suspend the screen (never
	 * shut down); any key/touch or a charger insertion wakes it. */
	{
		ulong now = get_timer(0);
		int any_input = (ev & (NEV_PWR | NEV_VOLUP | NEV_VOLDN |
				       NEV_TAP | NEV_PRESS)) != 0;

		if (any_input)
			g_uv_idle_ms = now;
		if (g_uv_suspended &&
		    (any_input || (charging && !g_uv_last_charging))) {
			novalk_backlight_set_percent(35);
			g_uv_suspended = 0;
			g_uv_last_mv = -9999;
		}
		if (!g_uv_suspended && now - g_uv_idle_ms > 10000) {
			mt65xx_backlight_off();
			g_uv_suspended = 1;
		}
		g_uv_last_charging = charging;
	}
#endif
	if ((ev & NEV_PWR) || (ev & NEV_VOLUP))
		return 1;
	if ((ev & NEV_TAP) && nova_inside(&g_uv_btn, x, y))
		return 1;
#ifdef NOVALK_AUTOBOOT_NO_KPOC
	if (!g_uv_suspended &&
	    (mv - g_uv_last_mv >= 10 || g_uv_last_mv - mv >= 10)) {
#else
	if (mv - g_uv_last_mv >= 10 || g_uv_last_mv - mv >= 10) {
#endif
		int W = gfx_width(), H = gfx_height();
		struct nova_rect card = { 32, H / 2 - 260, W - 64, 520 };
		const struct nova_theme *t = gfx_theme();
		char buf[64];

		g_uv_btn.x = card.x + 24;
		g_uv_btn.y = card.y + card.h - 120;
		g_uv_btn.w = card.w - 48;
		g_uv_btn.h = 72;
		g_uv_last_mv = mv;
		gfx_draw_wallpaper();
		gfx_draw_glass_panel(&card, 28, 210, 1);
		gfx_draw_text_center(W / 2, card.y + 40, 3, t->danger,
				     "UNDERVOLTAGE PHONE");
		snprintf(buf, sizeof(buf), "VBAT %d mV (min %d mV)", mv,
			 BATTERY_LOWVOL_THRESOLD);
		gfx_draw_text_center(W / 2, card.y + 130, 2, 0xFFFFFF, buf);
		snprintf(buf, sizeof(buf), "%d%%", pct);
		gfx_draw_text_center(W / 2, card.y + 190, 3, t->accent, buf);
		gfx_draw_progress(card.x + 28, card.y + 280, card.w - 56, 14,
				  pct, t->border, t->accent);
		gfx_draw_text_center(W / 2, card.y + 330, 2, t->text_dim,
				     charging ? "Charging..." :
				     "No charger - connect power");
		gfx_draw_pill(g_uv_btn.x, g_uv_btn.y, g_uv_btn.w, g_uv_btn.h,
			      t->danger, 0xFFFFFF,
			      "FORCE BOOT AT YOUR OWN RISK", 2);
		gfx_present();
	}
	return 0;
}
#endif

int novalk_combo_direct_boot;

int novalk_combo_apply(void)
{
	struct novalk_prefs prefs;
	key_combo_t combo;
	u8 act;

	lockstore_init();
	lockstore_get_prefs(&prefs);
	combo = mtk_detect_boot_combo(300);
	/* Cold-boot synthesis: a cold boot always involved a Power press
	 * (that's how the device turned on; PL reports BR_POWER_KEY), but
	 * the user may have released Power during preloader, before any LK
	 * sampling. Charger presence substitutes for the Power press here:
	 * the user may insert the charger and hold a Vol combo without
	 * ever pressing Power, or PL reports BR_USB on charger boots.
	 * Promotion only fires on VOL_UP/VOL_DOWN/VOL_BOTH, so KEYC_NONE
	 * (plain charger boot, no combo) is never promoted and still falls
	 * through to KPOC charging mode. Promoted combos with prefs action
	 * NONE/MENU still return -1/-2 through the act switch below
	 * (legacy preserved for NONE). */
	if ((g_boot_arg != NULL && g_boot_arg->boot_reason == BR_POWER_KEY) ||
	    upmu_is_chr_det() == KAL_TRUE) {
		if (combo == KEYC_VOL_UP)
			combo = KEYC_PWR_VOL_UP;
		else if (combo == KEYC_VOL_DOWN)
			combo = KEYC_PWR_VOL_DOWN;
		else if (combo == KEYC_VOL_BOTH)
			combo = KEYC_PWR_VOL_BOTH;
	}
	/* Dangerous Power-alone remap: cold boot always involved a Power
	 * press, but it may have been released during preloader. Synthesize
	 * KEYC_POWER only from BR_POWER_KEY -- deliberately NOT from
	 * upmu_is_chr_det(): a plain charger insert (KEYC_NONE + BR_USB)
	 * must still reach KPOC charging boot. VOL-only promotion above
	 * already ran, so a held Vol still wins via its PWR_VOL_* prefs. */
	if (prefs.key_pwr_dangerous && combo == KEYC_NONE &&
	    g_boot_arg != NULL && g_boot_arg->boot_reason == BR_POWER_KEY)
		combo = KEYC_POWER;
	switch (combo) {
	case KEYC_PWR_VOL_UP:
		act = prefs.key_pwr_volup;
		break;
	case KEYC_PWR_VOL_DOWN:
		act = prefs.key_pwr_voldn;
		break;
	case KEYC_PWR_VOL_BOTH:
		act = prefs.key_pwr_both;
		break;
	case KEYC_POWER:
		if (!prefs.key_pwr_dangerous)
			return -1;	/* toggle off: today's fallthrough, untouched */
		act = prefs.key_pwr;
		break;
	default:
		/* NONE/POWER/vol-only: fall through to existing flow */
		return -1;
	}
	if (combo == KEYC_POWER &&
	    (act == NOVALK_KEYACT_SYSTEM || act == NOVALK_KEYACT_RECOVERY ||
	     act == NOVALK_KEYACT_FASTBOOT))
		novalk_boot_vib(&prefs);
	switch (act) {
	case NOVALK_KEYACT_SYSTEM:
		novalk_combo_direct_boot = 1;
		return NORMAL_BOOT;
	case NOVALK_KEYACT_RECOVERY:
		return RECOVERY_BOOT;
	case NOVALK_KEYACT_FASTBOOT:
		return FASTBOOT;
	case NOVALK_KEYACT_MENU:
		/* Explicit menu request: -2 tells boot_mode_select to skip
		 * the legacy RTC/BCB/key windows (which would reinterpret
		 * the still-held Vol keys, e.g. borag Vol+ -> recovery)
		 * and fall through to the boot menu. NONE keeps -1. */
		return -2;
	default:	/* NONE: fall through unchanged (legacy preserved) */
		return -1;
	}
}

void boot_menu_select(void)
{
	struct novalk_prefs prefs;
	struct nova_input in;
	int select = BOOT_MENU_DEFAULT_ENTRY;
	int power_armed = 0;
	ulong power_armed_at = 0;
	int timeout_tot_ms = 0;
	int timeout_active = 0;
	ulong timeout_start = 0;
	ulong last_tick = 0;
	int last_sec = -1;
	int trans_active = 0;
	int trans_from = -1, trans_to = -1;
	ulong trans_start = 0;
	u32 trans_last_idx = 0;
	int x = 0, y = 0, touching;
	int defer_touch = 0;
	int i;

	dprintf(INFO, "\n[BOOTMENU] CosmicLK V1.1 boot menu\n");

	lockstore_init();
	lockstore_get_prefs(&prefs);
	novalk_boot_vib(&prefs);

	/* Touch upload is slow; when the lock gate would early-return
	 * anyway (!enabled && !read_failed: its exact conditions in
	 * lock_ui.c) defer it until after the first frame is present,
	 * so a warm return to the menu is not black for ~0.5s. Locked
	 * or unreadable stores keep the original touch-first order. */
#ifdef MTK_TPD_SUPPORT
	defer_touch = !lockstore_enabled() && !lockstore_read_failed();
#endif
	if (!defer_touch) {
#ifdef MTK_TPD_SUPPORT
		if (tpd_init() == 0) {
			g_touch_ok = 1;
			dprintf(INFO, "[BOOTMENU] touch: %s\n", tpd_name());
		} else {
			g_touch_ok = 0;
			dprintf(INFO, "[BOOTMENU] touch: not available\n");
		}
#else
		g_touch_ok = 0;
#endif
	}

	mt_set_serial_num();

#ifdef MTK_KPD_CTRL_SUPPORT
	mtk_keypad_init();
#endif

	gfx_set_language(prefs.language);
	gfx_set_theme(prefs.theme_id);
	novalk_backlight_set_percent(prefs.brightness);

	if (gfx_init(1) != 0)
		return;
	trans_last_idx = gfx_frame_index();

	if (!defer_touch)
		novalk_lock_gate(g_touch_ok);

	lockstore_get_prefs(&prefs);
	gfx_set_language(prefs.language);
	gfx_set_theme(prefs.theme_id);
	nova_haptic_set_enabled(prefs.haptics);
	nova_haptic_set_level(prefs.haptic_level);
	novalk_backlight_set_percent(prefs.brightness);
	select = (prefs.auto_boot_dest == NOVALK_AUTOBOOT_FASTBOOT) ? 0 :
		 BOOT_MENU_DEFAULT_ENTRY;

	menu_layout();
	if (defer_touch) {
		nova_input_init(&in, 0);
	} else {
		nova_input_wait_release(g_touch_ok, 1000);
		nova_input_init(&in, g_touch_ok);
	}

	if (prefs.boot_timeout > 0) {
		timeout_tot_ms = (int)prefs.boot_timeout * 1000;
		timeout_active = 1;
		/* timeout_start/g_timeout_last_idx stamped after the
		 * first present below: budget starts when visible. */
	}
	/* Held-at-entry keys were seeded by nova_input_init and produce
	 * no event to cancel the timeout; mirror the in-loop cancel
	 * (timeout_active=0, tot=0 hides the bar) for this entry. */
	if (in.up || in.dn || in.pwr) {
		timeout_active = 0;
		timeout_tot_ms = 0;
	}

	menu_draw_all(select, power_armed, timeout_tot_ms, timeout_tot_ms,
		      prefs.touch_diag, prefs.auto_boot_dest);
	gfx_present_full();
	/* Budget starts when the menu becomes visible (first present),
	 * not while black / in touch init; held-key cancel above has
	 * already cleared timeout_active/tot when it fires. */
	if (timeout_active) {
		timeout_start = get_timer(0);
		g_timeout_last_idx = gfx_frame_index();
	}
	if (defer_touch) {
#ifdef MTK_TPD_SUPPORT
		if (tpd_init() == 0) {
			g_touch_ok = 1;
			dprintf(INFO, "[BOOTMENU] touch: %s\n", tpd_name());
		} else {
			g_touch_ok = 0;
			dprintf(INFO, "[BOOTMENU] touch: not available\n");
		}
#endif
		/* Still exactly once; early-returns (same store state
		 * that allowed deferring), now with touch ready. */
		novalk_lock_gate(g_touch_ok);
#ifdef MTK_TPD_SUPPORT
		if (g_touch_ok) {
			int rem = 0;

			nova_input_init(&in, 1);
			nova_input_wait_release(g_touch_ok, 1000);
			/* A key pressed during tpd_init and still held is
			 * seeded (no edge): re-run the held-key cancel so
			 * the countdown cannot expire under the finger. */
			if (timeout_active && (in.up || in.dn || in.pwr)) {
				timeout_active = 0;
				timeout_tot_ms = 0;
			}
			if (timeout_active) {
				rem = timeout_tot_ms -
				      (int)get_timer(timeout_start);
				if (rem < 0)
					rem = 0;
			}
			/* Redraw so dock/hint/status reflect touch;
			 * does not re-stamp the timeout. */
			menu_draw_all(select, power_armed, rem,
				      timeout_tot_ms, prefs.touch_diag,
				      prefs.auto_boot_dest);
			gfx_present_full();
		}
#endif
	}
	last_tick = get_timer(0);

	while (1) {
		int ev = nova_input_poll(&in, &x, &y, &touching);
		int redraw = 0;
		int prev_select = select;
		int was_timeout_active = timeout_active;

		if (ev & (NEV_TAP | NEV_PRESS | NEV_VOLUP | NEV_VOLDN | NEV_PWR)) {
			if (timeout_active) {
				timeout_active = 0;
				redraw = 1;
			}
		}

		if (ev & NEV_VOLUP) {
			select = (select + BOOT_MENU_ENTRIES - 1) % BOOT_MENU_ENTRIES;
			nova_haptic_tick();
			redraw = 1;
		}
		if (ev & NEV_VOLDN) {
			select = (select + 1) % BOOT_MENU_ENTRIES;
			nova_haptic_tick();
			redraw = 1;
		}
		if (prev_select != select &&
		    g_card_bg_valid[prev_select] && g_card_bg_valid[select]) {
			menu_trans_begin(prev_select, select,
					 was_timeout_active && !timeout_active,
					 &trans_active, &trans_from, &trans_to,
					 &trans_start, &trans_last_idx);
			redraw = 0;
		}
		if (ev & NEV_PWR) {
			nova_haptic_confirm();
			break;
		}

		if (ev & NEV_TAP) {
			int handled = 0;

			if (g_touch_ok) {
				for (i = 0; i < 4; i++) {
					struct nova_rect hitr = g_dock_btn[i];
					hitr.h += 42;
					if (!nova_inside(&hitr, x, y))
						continue;

					handled = 1;
					if (i == 3) {
						if (power_armed) {
							menu_power_off();
						} else {
							nova_haptic_tick();
							power_armed = 1;
							power_armed_at = get_timer(0);
							redraw = 1;
						}
						break;
					}

					power_armed = 0;
					nova_haptic_tick();
					if (i == 0) {
						int req = novalk_os_run_ex(g_touch_ok);
						if (req >= 0) {
							g_boot_mode = (BOOTMODE)req;
							goto done_direct;
						}
					} else if (i == 1) {
						novalk_pacman_play(g_touch_ok);
					} else if (i == 2) {
						novalk_lock_settings(g_touch_ok);
					}

					lockstore_get_prefs(&prefs);
					gfx_set_language(prefs.language);
					gfx_set_theme(prefs.theme_id);
					nova_haptic_set_enabled(prefs.haptics);
					nova_haptic_set_level(prefs.haptic_level);
					novalk_backlight_set_percent(prefs.brightness);
					menu_layout();
					nova_input_wait_release(g_touch_ok, 800);
					nova_input_init(&in, g_touch_ok);
					trans_active = 0;
					menu_draw_all(select, 0, 0, 0, prefs.touch_diag, prefs.auto_boot_dest);
					gfx_transition_slide(-1);
					last_tick = get_timer(0);
					break;
				}
			}

			if (!handled) {
				power_armed = 0;
				for (i = 0; i < BOOT_MENU_ENTRIES; i++) {
					if (!nova_inside(&g_cards[i], x, y))
						continue;

					if (i == select) {
						nova_haptic_confirm();
						if (trans_active) {
							menu_trans_land(trans_from, trans_to, 0);
							trans_active = 0;
						}
						gfx_draw_glass_panel(&g_cards[i], 28, 240, 1);
						gfx_present();
						mdelay(60);
						goto confirm_boot;
					}
					{
						int from_tap = select;

						select = i;
						nova_haptic_tick();
						if (g_card_bg_valid[from_tap] &&
						    g_card_bg_valid[select]) {
							menu_trans_begin(from_tap, select,
								 was_timeout_active && !timeout_active,
								 &trans_active, &trans_from, &trans_to,
								 &trans_start, &trans_last_idx);
							redraw = 0;
						} else {
							redraw = 1;
						}
					}
					break;
				}
			}
		}

		if (power_armed && get_timer(power_armed_at) >= 3500) {
			power_armed = 0;
			redraw = 1;
		}

		if (timeout_active) {
			ulong elapsed = get_timer(timeout_start);
			if ((int)elapsed >= timeout_tot_ms) {
				select = (prefs.auto_boot_dest ==
					  NOVALK_AUTOBOOT_FASTBOOT) ? 0 :
					 BOOT_MENU_DEFAULT_ENTRY;
				nova_haptic_confirm();
				break;
			}
			if (get_timer(last_tick) >= 120) {
				int rem = timeout_tot_ms - (int)elapsed;
				int sec = rem / 1000;

				last_tick = get_timer(0);
				if (sec != last_sec) {
					last_sec = sec;
					trans_active = 0;
					menu_draw_all(select, power_armed, rem,
						      timeout_tot_ms, prefs.touch_diag,
						      prefs.auto_boot_dest);
					gfx_present();
					continue;
				}
			} else if (gfx_frame_due(&g_timeout_last_idx)) {
				/* Bar-only per-frame update at panel rate
				 * (gfx_frame_due ~90Hz on borag); text/panel
				 * still refreshed by the 1s branch above.
				 * No snapshot needed: progress redraws the
				 * full track first. */
				int bar_w = g_cards[0].w - 56;
				int bar_x = g_cards[0].x + 28;
				int bar_y = g_timer_y + 50;
				int rem = timeout_tot_ms - (int)get_timer(timeout_start);

				if (rem > 0) {
					const struct nova_theme *t = gfx_theme();
					u32 fw = (u32)rem * (u32)bar_w / (u32)timeout_tot_ms;

					gfx_fill_rrect(bar_x, bar_y, bar_w, 10, 5, t->border);
					if (fw > 0)
						gfx_fill_rrect(bar_x, bar_y, fw < 10 ? 10 : (int)fw, 10, 5, t->accent);
					gfx_present();
				}
			}
		} else if (get_timer(last_tick) >= 1000) {
			last_tick = get_timer(0);
			gfx_draw_status_bar(NULL, g_touch_ok);
			gfx_present();
		}

		if (trans_active && gfx_frame_due(&trans_last_idx)) {
			ulong el = get_timer(trans_start);

			if (el >= MENU_TRANS_MS) {
				menu_trans_land(trans_from, trans_to, 1);
				trans_active = 0;
			} else {
				int amt = (int)el * 255 / (int)MENU_TRANS_MS;

				menu_trans_paint_pair(trans_from, trans_to,
						      255 - amt, amt);
				gfx_present();
			}
		}

		if (redraw) {
			trans_active = 0;
			menu_draw_all(select, power_armed, 0, 0, prefs.touch_diag, prefs.auto_boot_dest);
			gfx_present();
		}

		gfx_glow_tick();
		if (!trans_active)
			menu_shine_tick(select);
		mdelay(8);
	}

confirm_boot:
	g_boot_mode = ui_entry[select].boot_mode;
	dprintf(INFO, "[BOOTMENU] selected: %s\n", ui_entry[select].label);

done_direct:
	nova_haptic_stop();
	gfx_shutdown();
	video_clean_screen();
}
