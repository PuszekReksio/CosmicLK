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

#include <compiler.h>
#include <debug.h>
#include <err.h>
#include <string.h>
#include <stdlib.h>
#include <printf.h>
#include <sys/types.h>
#include <platform/mt_typedefs.h>
#include <platform/boot_mode.h>
#include <platform/mtk_key.h>
#include <platform/mt_leds.h>
#include <platform/mt_gpt.h>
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
static struct nova_rect g_dock_panel;
static struct nova_rect g_dock_btn[4];
static int g_brand_y, g_timer_y, g_hint_y;

#define BOOT_SCENE_W	560
#define BOOT_SCENE_H	210
#define BOOT_SCENE_TICKS	24

static int g_scene_tick;
static u32 *g_scene_bg;	/* malloc'd snapshot of the wallpaper under the scene */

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

	nova_haptic_stop();
	gfx_clear_bg();
	gfx_draw_text_center(g_w / 2, g_h / 2 - 24, 3, gfx_theme()->text, "POWERING OFF...");
	gfx_present_full();

	rtc_bbpu_power_down();
	for (i = 0; i < 10; i++) {
		mdelay(100);
		if (pmic_chrdet_status() == KAL_TRUE)
			break;
	}
	mtk_arch_reset(0);
}

static void menu_draw_card(int idx, int selected)
{
	const struct nova_theme *t = gfx_theme();
	const struct nova_rect *r = &g_cards[idx];
	int isz = 98;
	int ix = r->x + 28;
	int iy = r->y + (r->h - isz) / 2;
	int tx = ix + isz + 28;
	int ty = r->y + 34;

	gfx_draw_glass_panel(r, 28, selected ? 205 : 148, selected);
	if (selected)
		gfx_fill_rrect(r->x + 8, r->y + 34, 6, r->h - 68, 3, t->accent);

	gfx_draw_app_icon(ix, iy, isz, ui_entry[idx].icon,
			  ui_entry[idx].c_top, ui_entry[idx].c_bot, 0);

	gfx_draw_text_shadow(tx, ty, 3, 0xFFFFFF, ui_entry[idx].label);
	gfx_draw_text(tx, ty + 56, 2, selected ? t->accent : t->text_dim,
		      ui_entry[idx].desc);

	if (selected)
		gfx_draw_icon(ICON_CHEVRON, r->x + r->w - 34, r->y + r->h / 2, 26, t->accent);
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

static int boot_scene_rect(struct nova_rect *r)
{
	if (g_w < BOOT_SCENE_W)
		return 0;
	r->x = 0;
	r->y = g_timer_y + 86;
	r->w = g_w;
	r->h = BOOT_SCENE_H;
	return r->y >= 0 && r->y + BOOT_SCENE_H < g_dock_panel.y - 12;
}

/* Own pixel cat, ~44x48. pose: 0 idle, 1 blink, 2 crouch, 3 jump, 4 fall, 5 run. */
static void draw_jumper(int x, int y, int pose)
{
	u32 fur = 0xE8913A, cream = 0xFFE8C7, dark = 0x7C4A21, pink = 0xFF9FB2;
	int dy = (pose == 2) ? 5 : 0;

	/* tail (streams back/down when airborne) */
	if (pose == 3 || pose == 4 || pose == 5) {
		gfx_fill_rect(x - 11, y + 30 + dy, 11, 6, fur);
		gfx_fill_rect(x - 13, y + 30 + dy, 4, 6, cream);
	} else {
		gfx_fill_rect(x - 9, y + 24 + dy, 9, 6, fur);
		gfx_fill_rect(x - 11, y + 14 + dy, 6, 12, fur);
		gfx_fill_rect(x - 11, y + 14 + dy, 6, 4, cream);
	}

	/* body */
	gfx_fill_rect(x + 7, y + 30 + dy, 30, 12, fur);
	gfx_fill_rect(x + 16, y + 34 + dy, 12, 8, cream);

	/* legs per pose */
	if (pose == 2) { /* crouch: splayed */
		gfx_fill_rect(x + 5, y + 42, 13, 6, fur);
		gfx_fill_rect(x + 26, y + 42, 13, 6, fur);
		gfx_fill_rect(x + 5, y + 46, 13, 2, dark);
		gfx_fill_rect(x + 26, y + 46, 13, 2, dark);
	} else if (pose == 3) { /* jump: tucked/trailing */
		gfx_fill_rect(x + 2, y + 38, 15, 6, fur);
		gfx_fill_rect(x + 27, y + 40, 11, 6, fur);
		gfx_fill_rect(x + 2, y + 41, 4, 3, dark);
		gfx_fill_rect(x + 34, y + 43, 4, 3, dark);
	} else if (pose == 4) { /* fall: dangling */
		gfx_fill_rect(x + 9, y + 40, 8, 8, fur);
		gfx_fill_rect(x + 27, y + 40, 8, 8, fur);
		gfx_fill_rect(x + 9, y + 45, 8, 3, dark);
		gfx_fill_rect(x + 27, y + 45, 8, 3, dark);
	} else if (pose == 5) { /* run: foreleg extended, hind tucked */
		gfx_fill_rect(x + 5, y + 38, 10, 6, fur);
		gfx_fill_rect(x + 27, y + 40, 13, 6, fur);
		gfx_fill_rect(x + 5, y + 41, 4, 3, dark);
		gfx_fill_rect(x + 36, y + 43, 4, 3, dark);
	} else { /* idle/blink */
		gfx_fill_rect(x + 10, y + 40, 9, 8, fur);
		gfx_fill_rect(x + 26, y + 40, 9, 8, fur);
		gfx_fill_rect(x + 10, y + 45, 9, 3, dark);
		gfx_fill_rect(x + 26, y + 45, 9, 3, dark);
	}

	/* ears + head */
	gfx_fill_rect(x + 5, y + 1 + dy, 10, 9, fur);
	gfx_fill_rect(x + 29, y + 1 + dy, 10, 9, fur);
	gfx_fill_rect(x + 8, y + 4 + dy, 4, 5, pink);
	gfx_fill_rect(x + 32, y + 4 + dy, 4, 5, pink);
	gfx_fill_rect(x + 3, y + 9 + dy, 38, 22, fur);
	gfx_fill_rect(x + 16, y + 9 + dy, 4, 5, dark);
	gfx_fill_rect(x + 24, y + 9 + dy, 4, 5, dark);

	/* muzzle, nose, eyes */
	gfx_fill_rect(x + 15, y + 23 + dy, 14, 8, cream);
	gfx_fill_rect(x + 20, y + 23 + dy, 4, 3, pink);
	if (pose == 1) {
		gfx_fill_rect(x + 11, y + 19 + dy, 5, 2, dark);
		gfx_fill_rect(x + 28, y + 19 + dy, 5, 2, dark);
	} else {
		gfx_fill_rect(x + 11, y + 16 + dy, 5, 7, dark);
		gfx_fill_rect(x + 28, y + 16 + dy, 5, 7, dark);
		gfx_fill_rect(x + 13, y + 17 + dy, 2, 2, 0xFFFFFF);
		gfx_fill_rect(x + 30, y + 17 + dy, 2, 2, 0xFFFFFF);
	}
}

static void draw_boot_scene(int tick)
{
	static const int cat_x[BOOT_SCENE_TICKS] = {
		-30, 20, 60, 90, 90, 90, 140, 200,
		260, 310, 346, 366, 396, 426, 456, 486,
		526, 566, 606, 646, 686, 726, 766, 806
	};
	static const int cat_rise[BOOT_SCENE_TICKS] = {
		0, 0, 0, 0, 0, 0, 16, 30,
		40, 46, 50, 38, 26, 14, 5, 0,
		0, 0, 0, 0, 0, 0, 0, 0
	};
	static const int cat_pose[BOOT_SCENE_TICKS] = {
		5, 4, 5, 0, 1, 2, 3, 3,
		3, 3, 3, 4, 4, 4, 4, 5,
		4, 5, 4, 5, 4, 5, 5, 5
	};
	struct nova_rect sr;
	int bx, by, bdy, ccx, qw;

	tick %= BOOT_SCENE_TICKS;
	if (!boot_scene_rect(&sr))
		return;

	/* ground */
	gfx_fill_rect(sr.x, sr.y + 186, sr.w, 24, 0x4A3520);
	gfx_fill_rect(sr.x, sr.y + 186, sr.w, 8, 0x3FA46A);
	gfx_fill_rect(sr.x + sr.w / 6, sr.y + 198, 14, 4, 0x33241A);
	gfx_fill_rect(sr.x + sr.w / 2, sr.y + 200, 14, 4, 0x33241A);
	gfx_fill_rect(sr.x + 5 * sr.w / 6, sr.y + 198, 14, 4, 0x33241A);

	bx = sr.x + 340;
	bdy = (tick == 10) ? -8 : (tick == 11) ? -3 : 0;
	by = sr.y + 40 + bdy;
	ccx = bx + 28;

	/* coin: pops out on impact, spins, then sparkles away */
	if (tick == 10 || tick == 11) {
		int cy = sr.y + ((tick == 10) ? 26 : 20);

		gfx_fill_circle(ccx, cy, 13, 0xFFC93C);
		gfx_draw_circle(ccx, cy, 9, 2, 0xB97E10);
		gfx_fill_circle(ccx - 4, cy - 4, 3, 0xFFF3D6);
	} else if (tick == 12) {
		int cy = sr.y + 18;

		gfx_fill_rect(ccx - 5, cy - 11, 10, 22, 0xFFC93C);
		gfx_fill_circle(ccx, cy - 11, 5, 0xFFC93C);
		gfx_fill_circle(ccx, cy + 11, 5, 0xFFC93C);
		gfx_fill_rect(ccx - 1, cy - 13, 2, 26, 0xB97E10);
	} else if (tick == 13) {
		gfx_draw_star_accent(ccx, sr.y + 18, 11, 0xFFD76A);
	}

	/* '?' block */
	gfx_fill_rrect(bx, by, 56, 56, 6, 0xD98324);
	gfx_stroke_rrect(bx, by, 56, 56, 6, 3, 0x8A5514);
	gfx_fill_rect(bx + 6, by + 6, 5, 5, 0x8A5514);
	gfx_fill_rect(bx + 45, by + 6, 5, 5, 0x8A5514);
	gfx_fill_rect(bx + 6, by + 45, 5, 5, 0x8A5514);
	gfx_fill_rect(bx + 45, by + 45, 5, 5, 0x8A5514);
	qw = gfx_text_width(2, "?");
	gfx_draw_text(bx + (56 - qw) / 2, by + 17, 2, 0xFFF3D6, "?");

	/* cat */
	draw_jumper(sr.x + cat_x[tick], sr.y + 186 - 48 - cat_rise[tick],
		    cat_pose[tick]);
}

static void menu_draw_all(int select, int power_armed, int timeout_rem_ms, int timeout_tot_ms,
			  int show_diag, int auto_boot_dest)
{
	const struct nova_theme *t = gfx_theme();
	int nova_w, lk_w, x, i;
	int pw, nw, cx;

	gfx_draw_wallpaper();
	gfx_draw_status_bar("BOOTLOADER", g_touch_ok);

	nova_w = gfx_text_width(5, COSMICLK_BRAND_A);
	lk_w = gfx_text_width(5, COSMICLK_BRAND_B);
	x = (g_w - (nova_w + lk_w)) / 2;
	gfx_draw_text_shadow(x, g_brand_y, 5, t->accent, COSMICLK_BRAND_A);
	gfx_draw_text_shadow(x + nova_w, g_brand_y, 5, 0xFFFFFF, COSMICLK_BRAND_B);
	gfx_draw_star_accent(x + nova_w + lk_w + 18, g_brand_y + 34, 14, t->accent);

	gfx_draw_pill((g_w - 420) / 2, g_brand_y + 92, 420, 42,
		      0x142038, 0xE2ECFF, COSMICLK_DEVICE, 2);

	pw = gfx_text_width(2, NOVALK_CREDIT_PREFIX);
	nw = gfx_text_width(2, NOVALK_CREDIT_NAME);
	cx = (g_w - (pw + nw)) / 2;
	gfx_draw_text(cx, g_brand_y + 148, 2, t->text_dim, NOVALK_CREDIT_PREFIX);
	gfx_draw_text(cx + pw, g_brand_y + 148, 2, t->accent, NOVALK_CREDIT_NAME);

	gfx_fill_hgrad((g_w - 160) / 2, g_brand_y + 194, 160, 4, t->accent, 0x8B5CF6);

	for (i = 0; i < BOOT_MENU_ENTRIES; i++)
		menu_draw_card(i, i == select);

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

	{
		struct nova_rect sr;

		if (boot_scene_rect(&sr)) {
			struct novalk_prefs prefs;

			if (!g_scene_bg)
				g_scene_bg = (u32 *)malloc((size_t)sr.w * (size_t)sr.h * 4u);
			if (g_scene_bg)
				gfx_save_rect(sr.x, sr.y, sr.w, sr.h, g_scene_bg);
			if (select >= 0 && select < BOOT_MENU_ENTRIES &&
			    ui_entry[select].boot_mode == FASTBOOT) {
				lockstore_get_prefs(&prefs);
				if (novalk_cat_anim_enabled(&prefs))
					draw_boot_scene(g_scene_tick);
			}
		}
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
	ulong last_scene = 0;
	int scene_tick = 0;
	int last_sec = -1;
	int x = 0, y = 0, touching;
	int i;

	dprintf(INFO, "\n[BOOTMENU] CosmicLK V1.1 boot menu\n");

	lockstore_init();
	lockstore_get_prefs(&prefs);
	nova_haptic_set_enabled(prefs.haptics);
	/* stock power-on vibration; skip on warm reboots */
	{ int bv_lvl = novalk_boot_vib_level_eff(&prefs); int bv_ms = novalk_boot_vib_ms_eff(&prefs); if (prefs.boot_vib != NOVALK_BOOT_VIB_OFF && prefs.haptics && bv_lvl > 0 && !rtc_2sec_boot_check() && mtk_wdt_boot_check() == WDT_NOT_WDT_REBOOT) { nova_haptic_pulse_ex(bv_ms, bv_lvl); mdelay(bv_ms); nova_haptic_service(); } }

	/* Touch is the first subsystem brought up for CosmicLK. */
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

	mt_set_serial_num();

#ifdef MTK_KPD_CTRL_SUPPORT
	mtk_keypad_init();
#endif

	gfx_set_language(prefs.language);
	gfx_set_theme(prefs.theme_id);
	novalk_backlight_set_percent(prefs.brightness);

	if (gfx_init(1) != 0)
		return;

	novalk_lock_gate(g_touch_ok);

	lockstore_get_prefs(&prefs);
	gfx_set_language(prefs.language);
	gfx_set_theme(prefs.theme_id);
	nova_haptic_set_enabled(prefs.haptics);
	novalk_backlight_set_percent(prefs.brightness);
	select = (prefs.auto_boot_dest == NOVALK_AUTOBOOT_FASTBOOT) ? 0 :
		 BOOT_MENU_DEFAULT_ENTRY;

	menu_layout();
	nova_input_wait_release(g_touch_ok, 1000);
	nova_input_init(&in, g_touch_ok);

	if (prefs.boot_timeout > 0) {
		timeout_tot_ms = (int)prefs.boot_timeout * 1000;
		timeout_active = 1;
		timeout_start = get_timer(0);
	}

	menu_draw_all(select, power_armed, timeout_tot_ms, timeout_tot_ms,
		      prefs.touch_diag, prefs.auto_boot_dest);
	gfx_present_full();
	last_tick = get_timer(0);
	last_scene = get_timer(0);

	while (1) {
		int ev = nova_input_poll(&in, &x, &y, &touching);
		int redraw = 0;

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
							nova_haptic_confirm();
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
					novalk_backlight_set_percent(prefs.brightness);
					menu_layout();
					nova_input_wait_release(g_touch_ok, 800);
					nova_input_init(&in, g_touch_ok);
					menu_draw_all(select, 0, 0, 0, prefs.touch_diag, prefs.auto_boot_dest);
					gfx_transition_slide(-1);
					last_tick = get_timer(0);
					last_scene = get_timer(0);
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
						gfx_draw_glass_panel(&g_cards[i], 28, 240, 1);
						gfx_present();
						mdelay(60);
						goto confirm_boot;
					}
					select = i;
					nova_haptic_tick();
					redraw = 1;
					break;
				}
			}
		}

		if (power_armed && get_timer(power_armed_at) >= 3500) {
			power_armed = 0;
			redraw = 1;
		}

		if (g_scene_bg && ui_entry[select].boot_mode == FASTBOOT &&
		    novalk_cat_anim_enabled(&prefs) && get_timer(last_scene) >= 100) {
			struct nova_rect sr;

			last_scene = get_timer(0);
			scene_tick = (scene_tick + 1) % BOOT_SCENE_TICKS;
			g_scene_tick = scene_tick;
			if (boot_scene_rect(&sr)) {
				gfx_restore_rect(sr.x, sr.y, sr.w, sr.h, g_scene_bg);
				draw_boot_scene(scene_tick);
				gfx_present();
			}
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
					menu_draw_all(select, power_armed, rem,
						      timeout_tot_ms, prefs.touch_diag,
						      prefs.auto_boot_dest);
					gfx_present();
					continue;
				}
			}
		} else if (get_timer(last_tick) >= 1000) {
			last_tick = get_timer(0);
			gfx_draw_status_bar("BOOTLOADER", g_touch_ok);
			gfx_present();
		}

		if (redraw) {
			menu_draw_all(select, power_armed, 0, 0, prefs.touch_diag, prefs.auto_boot_dest);
			gfx_present();
		}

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
