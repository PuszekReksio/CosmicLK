/*
 * Interactive touch alignment wizard for borag (Motorola Moto E22).
 * Invoked with `fastboot oem touch-wizard`.
 *
 * Draws numbered green targets on screen; the user touches each one (or
 * presses VOL+ to skip).  A red cross shows where the controller actually
 * reports the touch.  At the end a least-squares fit of raw -> target is
 * printed over fastboot so the exact coordinate correction can be applied.
 */

#include <string.h>
#include <printf.h>
#include <platform/mt_typedefs.h>
#include <platform/timer.h>
#include <platform/mtk_key.h>
#include <platform/vboot_keypad.h>
#include <dev/tpd.h>
#include <target/cust_tpd.h>
#include <boot_menu.h>
#include "nova_gfx.h"

extern void fastboot_info(const char *reason);
extern void fastboot_okay(const char *info);
extern void fastboot_fail(const char *reason);
extern struct tpd_diag g_tpd_diag;
extern void novalk_fastboot_ui_busy(int busy);
extern void novalk_fastboot_ui_show(void);

#define WIZARD_STEPS 11

static const int wizard_targets[WIZARD_STEPS][2] = {
	{ 360,   20 },
	{ 360, 1580 },
	{ 360,  100 },
	{  80,  800 },
	{ 640,  800 },
	{ 360,  800 },
	{ 360, 1450 },
	{  80,  200 },
	{ 640,  200 },
	{  80, 1400 },
	{ 640, 1400 },
};

static void wizard_cross(int cx, int cy, u32 color, int sz)
{
	gfx_fill_rect(cx - sz, cy - 2, sz * 2 + 1, 4, color);
	gfx_fill_rect(cx - 2, cy - sz, 4, sz * 2 + 1, color);
}

static void wizard_ring(int cx, int cy, u32 color, int r)
{
	gfx_fill_rect(cx - r, cy - r, r * 2, 3, color);
	gfx_fill_rect(cx - r, cy + r - 2, r * 2, 3, color);
	gfx_fill_rect(cx - r, cy - r, 3, r * 2, color);
	gfx_fill_rect(cx + r - 2, cy - r, 3, r * 2, color);
}

static void wizard_draw(int step, int gx, int gy, int dx, int dy, int have)
{
	char msg[96];
	const struct nova_theme *t = gfx_theme();

	gfx_clear_bg();
	gfx_fill_vgrad(0, 0, gfx_width(), gfx_height(), 0x08101c, 0x050810);

	/* grid every 100 px */
	{
		int x, y;

		for (x = 0; x < gfx_width(); x += 100)
			gfx_fill_rect(x, 0, 1, gfx_height(), 0x142238);
		for (y = 0; y < gfx_height(); y += 100)
			gfx_fill_rect(0, y, gfx_width(), 1, 0x142238);
	}

	/* target in green, raw point in yellow, mapped point in red */
	if (gx >= 0) {
		wizard_cross(gx, gy, 0x00ff66, 28);
		wizard_ring(gx, gy, 0x00ff66, 22);
	}
	if (have) {
		int rx = g_tpd_diag.raw_x, ry = g_tpd_diag.raw_y;
		int cdx = dx < 0 ? 0 : (dx >= gfx_width() ? gfx_width() - 1 : dx);
		int cdy = dy < 0 ? 0 : (dy >= gfx_height() ? gfx_height() - 1 : dy);

		/* raw coordinates drawn directly (no clamp) to show the envelope */
		if (rx >= 0 && rx < gfx_width() && ry >= 0 && ry < gfx_height())
			wizard_ring(rx, ry, 0xffdd33, 18);
		wizard_ring(cdx, cdy, 0xff3344, 26);
		if (dx < 0 || dy < 0 || dx >= TPD_PANEL_WIDTH ||
		    dy >= TPD_PANEL_HEIGHT)
			gfx_draw_text(20, 134, 2, 0xff3344, "OUT OF PANEL!");
		/* Vertical position gauge: yellow = raw_y, red = mapped_y */
		{
			int bx = gfx_width() - 90;
			int by_raw = ry < 0 ? 0 : (ry >= TPD_PANEL_HEIGHT ? TPD_PANEL_HEIGHT - 1 : ry);

			gfx_fill_rect(bx, 0, 40, TPD_PANEL_HEIGHT, 0x0c1828);
			gfx_fill_rect(bx, by_raw - 2, 40, 5, 0xffdd33);
			gfx_fill_rect(bx, cdy - 1, 40, 3, 0xff3344);
			gfx_draw_text(bx - 140, 20, 2, 0xffdd33, "NOTCH");
			gfx_draw_text(bx - 140, TPD_PANEL_HEIGHT - 40, 2, 0x00ff66, "BOTTOM");
		}
	}

	snprintf(msg, sizeof(msg), "TOUCH %s  [VOL+ = EXIT]",
		 gx >= 0 ? "WIZARD" : "RANGE");
	gfx_draw_text(20, 20, 2, t ? t->text : 0xffffff, msg);
	if (gx >= 0) {
		snprintf(msg, sizeof(msg), "STEP %d/%d TARGET %d,%d",
			 step + 1, WIZARD_STEPS, gx, gy);
		gfx_draw_text(20, 58, 2, t ? t->text_dim : 0xaaaaaa, msg);
	}
	snprintf(msg, sizeof(msg), "RAW %d,%d  MAP %d,%d",
		 g_tpd_diag.raw_x, g_tpd_diag.raw_y,
		 have ? dx : -1, have ? dy : -1);
	gfx_draw_text(20, 96, 2, 0xffdd33, msg);
	gfx_draw_text(20, 168, 2, 0x00ff66, "Touch from notch to bottom");
	gfx_present();
}

void fastboot_touch_wizard(void)
{
	int gx[WIZARD_STEPS], gy[WIZARD_STEPS];
	int dx[WIZARD_STEPS], dy[WIZARD_STEPS];
	int have[WIZARD_STEPS];
	int step, i, n = 0;
	int last_x = -1, last_y = -1, stable = 0;
	u32 last_frame;
	char msg[96];

	if (!tpd_available()) {
		fastboot_fail("touch not ready");
		return;
	}

	/* Hide the fastboot buttons and stop its touch thread while calibrating. */
	novalk_fastboot_ui_busy(1);
	if (gfx_init(1))
		gfx_init(0);

	memset(have, 0, sizeof(have));

	for (step = 0; step < WIZARD_STEPS; step++) {
		int tx = wizard_targets[step][0];
		int ty = wizard_targets[step][1];
		int cx = -1, cy = -1;
		int done = 0;
		int armed = 0;

		wizard_draw(step, tx, ty, -1, -1, 0);

		/* Require a clean, sustained finger lift before arming. */
		armed = 0;
		stable = 0;
		while (!armed) {
			int x = 0, y = 0;

			if (mtk_detect_key(VBOOT_KEYPAD_VOL_UP)) {
				fastboot_info("SKIP step");
				mdelay(250);
				break;
			}
			if (tpd_read(&x, &y) != 1) {
				if (++stable >= 8)
					armed = 1;
			} else {
				stable = 0;
			}
			wizard_draw(step, tx, ty, -1, -1, 0);
			if (stable < 8)
				gfx_draw_text(20, 206, 2, 0xffdd33, "LIFT FINGER");
			gfx_present();
			mdelay(20);
		}
		if (!armed)
			continue;
		stable = 0;
		last_x = last_y = -1;
		last_frame = tpd_get_diag()->frames;

		while (!done) {
			int x = 0, y = 0, r;

			/* VOL+ skips the current target */
			if (mtk_detect_key(VBOOT_KEYPAD_VOL_UP)) {
				fastboot_info("SKIP step");
				mdelay(250);
				break;
			}

			r = tpd_read(&x, &y);
			if (armed && r == 1 && tpd_get_diag()->frames != last_frame) {
				if (x == last_x && y == last_y) {
					if (++stable >= 4) {
						/* store raw chip coordinates for the fit */
						cx = g_tpd_diag.raw_x;
						cy = g_tpd_diag.raw_y;
						done = 1;
					}
				} else {
					stable = 0;
				}
				last_x = x;
				last_y = y;
				last_frame = tpd_get_diag()->frames;
			} else if (r <= 0) {
				stable = 0;
			}
			wizard_draw(step, tx, ty, cx >= 0 ? cx : x,
				    cy >= 0 ? cy : y, r == 1);
			mdelay(20);
		}

		if (done) {
			gx[n] = tx;
			gy[n] = ty;
			dx[n] = cx;
			dy[n] = cy;
			have[n] = 1;
			n++;
			{
				int mx = cx, my = cy;

				tpd_map_point(&mx, &my);
				snprintf(msg, sizeof(msg),
					 "step %d target %d,%d -> raw %d,%d map %d,%d",
					 step + 1, tx, ty, cx, cy, mx, my);
				fastboot_info(msg);
				wizard_draw(step, tx, ty, mx, my, 1);
			}
			mdelay(350);
		}
	}

	/* Integer least-squares fit: target_y = (a_num/a_den)*detected_y + b */
	if (n >= 2) {
		long long sx = 0, sy = 0, sxx = 0, sxy = 0;
		long long a_num, a_den, b;

		for (i = 0; i < n; i++) {
			sx += dy[i];
			sy += gy[i];
			sxx += (long long)dy[i] * dy[i];
			sxy += (long long)dy[i] * gy[i];
		}
		a_den = (long long)n * sxx - sx * sx;
		if (a_den != 0) {
			a_num = (long long)n * sxy - sx * sy;
			b = (sy * a_den - a_num * sx) / ((long long)n * a_den);
			snprintf(msg, sizeof(msg),
				 "FIT y = %lld/%lld * raw_y + %lld (n=%d)",
				 a_num, a_den, b, n);
			fastboot_info(msg);
		}
	}

	/* Search the best cyclic offset: target = (raw + shift) mod size */
	if (n >= 2) {
		int axis, shift;

		for (axis = 0; axis < 2; axis++) {
			int size = axis ? TPD_PANEL_HEIGHT : TPD_PANEL_WIDTH;
			const int *raw = axis ? dy : dx;
			const int *tgt = axis ? gy : gx;
			int best_shift = 0, best_err = 1 << 30;

			for (shift = 0; shift < size; shift++) {
				int err = 0, k;

				for (k = 0; k < n; k++) {
					int v = (raw[k] + shift) % size;
					int d = v - tgt[k];

					err += d < 0 ? -d : d;
				}
				if (err < best_err) {
					best_err = err;
					best_shift = shift;
				}
			}
			snprintf(msg, sizeof(msg),
				 "CYCLIC %s shift +%d mod %d, mean err %d px (n=%d)",
				 axis ? "y" : "x", best_shift, size,
				 best_err / n, n);
			fastboot_info(msg);
		}
	}

	gfx_shutdown();
	novalk_fastboot_ui_busy(0);
	novalk_fastboot_ui_show();
	fastboot_okay("");
}

/*
 * `fastboot oem touch-range-ui`: same calibration screen, no targets;
 * shows the live raw/mapped point and the raw envelope from notch to
 * bottom.  Press VOL+ to exit and print the measured range.
 */
void fastboot_touch_range_ui(const char *arg)
{
	int min_x = 9999, max_x = -1, min_y = 9999, max_y = -1;
	int first_x = -1, first_y = -1, last_x = -1, last_y = -1;
	int have = 0, dx = -1, dy = -1;
	int last_rx = -1, last_ry = -1;
	int live;
	u32 last_log = 0;
	char msg[96];

	/* Always stream live samples over fastboot in this mode. */
	live = 1;
	(void)arg;

	if (!tpd_available()) {
		fastboot_fail("touch not ready");
		return;
	}

	novalk_fastboot_ui_busy(1);
	if (gfx_init(1))
		gfx_init(0);

	for (;;) {
		int rx = g_tpd_diag.raw_x;
		int ry = g_tpd_diag.raw_y;
		int x = rx, y = ry, r;

		if (mtk_detect_key(VBOOT_KEYPAD_VOL_UP)) {
			mdelay(250);
			break;
		}

		r = tpd_read(&x, &y);
		/* Map raw directly so out-of-range taps are still visible. */
		if (r == 1) {
			int mx = rx, my = ry;

			tpd_map_point(&mx, &my);
			dx = mx;
			dy = my;
			have = 1;
			if (rx < min_x) min_x = rx;
			if (rx > max_x) max_x = rx;
			if (ry < min_y) min_y = ry;
			if (ry > max_y) max_y = ry;
			if (first_y < 0) {
				first_x = rx;
				first_y = ry;
			}
			last_x = rx;
			last_y = ry;
			if (rx != last_rx || ry != last_ry) {
				dprintf(CRITICAL,
					"tpd: LIVE raw %d,%d -> map %d,%d (r=%d)\n",
					rx, ry, dx, dy, r);
				if (live && get_timer(last_log) >= 40) {
					snprintf(msg, sizeof(msg),
						 "LIVE raw %d,%d -> map %d,%d",
						 rx, ry, dx, dy);
					fastboot_info(msg);
					last_log = get_timer(0);
				}
				last_rx = rx;
				last_ry = ry;
			}
		} else {
			have = 0;
			dx = dy = -1;
		}
		wizard_draw(-1, -1, -1, dx, dy, have);
		mdelay(20);
	}

	snprintf(msg, sizeof(msg), "RANGE raw x %d..%d y %d..%d",
		 min_x, max_x, min_y, max_y);
	fastboot_info(msg);
	snprintf(msg, sizeof(msg), "FIRST raw %d,%d  LAST raw %d,%d",
		 first_x, first_y, last_x, last_y);
	fastboot_info(msg);
	if (max_y >= min_y) {
		int x = min_y, y = min_y;
		tpd_map_point(&x, &y);
		snprintf(msg, sizeof(msg), "  raw_y_min %d -> %d", min_y, y);
		fastboot_info(msg);
		x = max_y;
		y = max_y;
		tpd_map_point(&x, &y);
		snprintf(msg, sizeof(msg), "  raw_y_max %d -> %d", max_y, y);
		fastboot_info(msg);
	}

	gfx_shutdown();
	novalk_fastboot_ui_busy(0);
	novalk_fastboot_ui_show();
	fastboot_okay("");
}
