#include <string.h>
#include <platform/mt_typedefs.h>
#include <platform/mtk_key.h>
#include <platform/mt_gpt.h>
#include <platform/timer.h>
#include <platform/upmu_common.h>
#include <target/cust_key.h>
#include <video.h>
#ifdef MTK_TPD_SUPPORT
#include <dev/tpd.h>
#include <target/cust_tpd.h>
#endif
#include "lock_store.h"
#include "nova_input.h"

#ifndef MTK_PMIC_PWR_KEY
#define MTK_PMIC_PWR_KEY 8
#endif

#define SWIPE_THRESHOLD	56
#define TAP_SLOP	24
#define RELEASE_FRAMES	2
#define HAPTIC_LEVEL_MIN	15
#define HAPTIC_LEVEL_DEF	80

/*
 * MT6357 RG_VIBR_VOSEL codes with datasheet output voltages:
 * 0x0=1.2V 0x1=1.3V 0x2=1.5V 0x4=1.8V 0x5=2.0V 0x9=2.8V 0xB=3.0V 0xD=3.3V
 */
static const u8 vibr_vosel_tbl[] = {
	0x0, 0x1, 0x2, 0x4, 0x5, 0x9, 0xB, 0xD
};

static int g_haptic_enabled = 1;
static int g_haptic_level = -1;
static int g_haptic_level_ovr = -1;
static int g_haptic_active;
static int g_haptic_phase;
static ulong g_haptic_start;
static ulong g_haptic_dur;
static int g_vibr_on = -1;
static u8 g_vibr_vosel = 0xFF;

static int haptic_level_get(void)
{
	int lvl = g_haptic_level;

	if (lvl < 0) {
		struct novalk_prefs p;

		lockstore_get_prefs(&p);
		lvl = p.haptic_level;
		if (lvl > 100)
			lvl = HAPTIC_LEVEL_DEF;
		g_haptic_level = lvl;
	}
	return lvl;
}

static u8 vibr_vosel(void)
{
	int lvl = g_haptic_level_ovr >= 0 ? g_haptic_level_ovr : haptic_level_get();

	if (lvl < HAPTIC_LEVEL_MIN)
		lvl = HAPTIC_LEVEL_MIN;
	if (lvl > 100)
		lvl = 100;
	return vibr_vosel_tbl[((lvl - HAPTIC_LEVEL_MIN) * 7 + 42) / 85];
}

static void vibr_hw_set(int on)
{
	if (on) {
		u8 vosel = vibr_vosel();

		if (g_vibr_vosel != vosel) {
			pmic_set_register_value(PMIC_RG_VIBR_VOSEL, vosel);
			g_vibr_vosel = vosel;
		}
		if (g_vibr_on != 1) {
			pmic_set_register_value(PMIC_RG_LDO_VIBR_EN, 1);
			g_vibr_on = 1;
		}
	} else if (g_vibr_on != 0) {
		pmic_set_register_value(PMIC_RG_LDO_VIBR_EN, 0);
		g_vibr_on = 0;
	}
}

void nova_haptic_set_level(int pct)
{
	g_haptic_level_ovr = -1;
	if (pct < 0)
		pct = 0;
	if (pct > 100)
		pct = 100;
	g_haptic_level = pct;
	if (pct == 0) {
		nova_haptic_stop();
		return;
	}
	if (g_haptic_active)
		vibr_hw_set(1);
}

void nova_haptic_set_enabled(int enabled)
{
	g_haptic_enabled = enabled ? 1 : 0;
	if (!g_haptic_enabled)
		nova_haptic_stop();
}

int nova_haptic_get_enabled(void)
{
	return g_haptic_enabled;
}

void nova_haptic_pulse(int ms)
{
	if (!g_haptic_enabled || ms <= 0 || haptic_level_get() <= 0)
		return;
	if (ms > 120)
		ms = 120;

	vibr_hw_set(1);
	g_haptic_active = 1;
	g_haptic_phase = 0;
	g_haptic_start = get_timer(0);
	g_haptic_dur = (ulong)ms;
}

void nova_haptic_pulse_ex(int ms, int level_pct)
{
	if (ms <= 0 || level_pct <= 0 || !g_haptic_enabled)
		return;
	if (level_pct > 100)
		level_pct = 100;
	if (ms > 300)
		ms = 300;

	g_haptic_level_ovr = level_pct;
	vibr_hw_set(1);
	g_haptic_active = 1;
	g_haptic_phase = 0;
	g_haptic_start = get_timer(0);
	g_haptic_dur = (ulong)ms;
}

void nova_haptic_tick(void)
{
	/* 28ms like confirm: at 16ms the pulse was only felt before
	 * because slow repaints after the tick kept the motor on past
	 * nominal; serviced loops now stop it right at expiry. */
	nova_haptic_pulse(28);
}

void nova_haptic_confirm(void)
{
	nova_haptic_pulse(28);
}

void nova_haptic_error(void)
{
	if (!g_haptic_enabled || haptic_level_get() <= 0)
		return;
	vibr_hw_set(1);
	g_haptic_active = 1;
	g_haptic_phase = 1;
	g_haptic_start = get_timer(0);
	g_haptic_dur = 26;
}

void nova_haptic_service(void)
{
	if (!g_haptic_active)
		return;

	if (get_timer(g_haptic_start) < g_haptic_dur)
		return;

	if (g_haptic_phase == 1) {
		vibr_hw_set(0);
		g_haptic_phase = 2;
		g_haptic_start = get_timer(0);
		g_haptic_dur = 35;
	} else if (g_haptic_phase == 2) {
		vibr_hw_set(1);
		g_haptic_phase = 0;
		g_haptic_start = get_timer(0);
		g_haptic_dur = 28;
	} else {
		vibr_hw_set(0);
		g_haptic_level_ovr = -1;
		g_haptic_active = 0;
	}
}

void nova_haptic_stop(void)
{
	vibr_hw_set(0);
	g_haptic_level_ovr = -1;
	g_haptic_active = 0;
	g_haptic_phase = 0;
}

static int input_read_touch(int *px, int *py)
{
#ifdef MTK_TPD_SUPPORT
	int tx = 0, ty = 0;
	int w = video_screen_width();
	int h = video_screen_height();

	if (tpd_read(&tx, &ty) == 1 && w > 0 && h > 0) {
		*px = tx * w / TPD_PANEL_WIDTH;
		*py = ty * h / TPD_PANEL_HEIGHT;
		return 1;
	}
#else
	(void)px;
	(void)py;
#endif
	return 0;
}

void nova_input_init(struct nova_input *in, int touch_ok)
{
	memset(in, 0, sizeof(*in));
	in->touch_ok = touch_ok;
	in->up = mtk_detect_key(MT65XX_MENU_SELECT_KEY);
	in->dn = mtk_detect_key(MT65XX_MENU_OK_KEY);
	in->pwr = mtk_detect_key(MTK_PMIC_PWR_KEY);
	if (touch_ok) {
		int px = 0, py = 0;

		if (input_read_touch(&px, &py)) {
			/* Ignore the gesture already in progress when we enter. */
			in->down = 1;
			in->swiped = 1;
			in->sx = in->lx = px;
			in->sy = in->ly = py;
		}
	}
}

void nova_input_wait_release(int touch_ok, int max_ms)
{
#ifdef MTK_TPD_SUPPORT
	if (touch_ok) {
		int tx, ty;
		ulong t0 = get_timer(0);

		while (tpd_read(&tx, &ty) == 1 && get_timer(t0) < (ulong)max_ms) {
			nova_haptic_service();
			mdelay(12);
		}
	}
#else
	(void)touch_ok;
	(void)max_ms;
#endif
}

int nova_input_poll(struct nova_input *in, int *x, int *y, int *touching)
{
	int ev = 0;
	int up = mtk_detect_key(MT65XX_MENU_SELECT_KEY);
	int dn = mtk_detect_key(MT65XX_MENU_OK_KEY);
	int pwr = mtk_detect_key(MTK_PMIC_PWR_KEY);

	nova_haptic_service();

	if (up && !in->up)
		ev |= NEV_VOLUP;
	if (dn && !in->dn)
		ev |= NEV_VOLDN;
	if (pwr && !in->pwr)
		ev |= NEV_PWR;
	in->up = up;
	in->dn = dn;
	in->pwr = pwr;

	if (touching)
		*touching = 0;

#ifdef MTK_TPD_SUPPORT
	if (in->touch_ok) {
		int px = 0, py = 0;

		if (input_read_touch(&px, &py)) {
			if (x) *x = px;
			if (y) *y = py;
			if (touching) *touching = 1;
			in->lx = px;
			in->ly = py;
			in->miss = 0;

			if (!in->down) {
				in->down = 1;
				in->sx = px;
				in->sy = py;
				in->swiped = 0;
				ev |= NEV_PRESS;
			} else if (!in->swiped) {
				int dx = px - in->sx;
				int dy = py - in->sy;
				int adx = dx < 0 ? -dx : dx;
				int ady = dy < 0 ? -dy : dy;

				if (adx >= SWIPE_THRESHOLD || ady >= SWIPE_THRESHOLD) {
					if (adx > ady)
						ev |= (dx > 0) ? NEV_SWIPE_RIGHT : NEV_SWIPE_LEFT;
					else
						ev |= (dy > 0) ? NEV_SWIPE_DOWN : NEV_SWIPE_UP;
					in->swiped = 1;
				}
			}
		} else if (in->down) {
			if (++in->miss >= RELEASE_FRAMES) {
				int was_swiped = in->swiped;
				int dx = in->lx - in->sx;
				int dy = in->ly - in->sy;

				in->down = 0;
				in->swiped = 0;
				if (x) *x = in->lx;
				if (y) *y = in->ly;
				ev |= NEV_RELEASE;
				if (!was_swiped &&
				    dx * dx + dy * dy <= TAP_SLOP * TAP_SLOP)
					ev |= NEV_TAP;
			}
		}
	}
#else
	(void)x;
	(void)y;
#endif

	return ev;
}
