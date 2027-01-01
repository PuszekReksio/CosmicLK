#include <stdlib.h>
#include <string.h>
#include <printf.h>
#include <sys/types.h>
#include <platform/mt_typedefs.h>
#include <platform/mt_leds.h>
#include <platform/boot_mode.h>
#include <platform/mtk_key.h>
#include <video.h>
#include <boot_menu.h>
#include <env.h>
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
extern int zunzip(unsigned char *src, unsigned long *lenp, void *dst,
		  int dstlen, int offset);

#define FB_INFO_MAX	7
#define FB_LOG_MAX	3

struct fb_info_row {
	const char *label;
	char value[40];
	u32 color;
};

enum { FB_BTN_MENU = 0, FB_BTN_RECOVERY = 1, FB_BTN_POWEROFF = 2, FB_BTN_COUNT = 3 };

static int g_ui_shown;
static int g_ui_usb;
static int g_w, g_h;

/* Inflated "fastboot oem cat" picture (RGB565), kept out of the image. */
static unsigned short cat_pix[CAT_W * CAT_H];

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
static u32 g_xfer_last_idx;
static unsigned g_xfer_final_ms;
static unsigned g_xfer_final_speed10;
static char g_xfer_msg[40];
static u64 g_flash_plan_total;
static int g_xfer_multipart;
static int g_xfer_scale2;
static char g_flash_part[40];
static int g_xfer_total_parts;
static int g_xfer_parts_done;
static int g_xfer_downloading;
static ulong g_xfer_job_t0;
static u64 g_xfer_job_total;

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

/* Boot-menu shine, cloned parameters (boot_menu.c menu_shine_tick). */
/* ponytail: snapshot buffers are fixed-size-per-button / per hero card
 * rect; all buttons share one size, the title rect grows only on show(). */
#define FB_SHINE_PERIOD_MS	2600u
#define FB_SHINE_SWEEP_MS	1100u
#define FB_SHINE_PEAK_A		100
#define FB_SHINE_HALF_W		110
#define FB_SHINE_HALF_H		44
static u32 *g_btn_shine_bg;
static int g_btn_shine_alloc;
static int g_btn_shine_valid;
static int g_btn_shine_dirty;
static int g_btn_shine_sel = -1;
static int g_btn_shine_dead;
static u32 g_btn_shine_last_idx;
static struct nova_rect g_title_card_r;
static u32 *g_title_shine_bg;
static int g_title_shine_alloc;
static int g_title_shine_valid;
static int g_title_shine_dirty;
static u32 g_title_shine_last_idx;

/* Jumper-cat scene under the buttons (ported from boot_menu.c). */
#define FB_SCENE_H	210
#define FB_SCENE_TICKS	28

static struct nova_rect g_fb_scene_r;
static int g_fb_scene_ok;
static int g_fb_scene_on;
static u32 *g_fb_scene_bg;	/* malloc'd snapshot, kept for life */
static unsigned g_fb_scene_phase_ms;
static unsigned g_fb_scene_cycle;
static int g_fb_scene_hit;
static u32 g_fb_scene_last_idx;

static u16 g_fb_coins;
static unsigned g_fb_coins_dirty;

/* Soft fastboot exit (no reset): requester sets mode/flags, the handler
 * thread notices within one tick, signals done, and mt_boot_init takes
 * over on the main thread (menu / system / recovery). */
volatile int g_fastboot_exit_request;
volatile int g_fastboot_exit_to_menu;
volatile int g_fastboot_handler_done;
static volatile int g_fb_ui_active;
static int g_fb_star_played;

#define FB_COIN_POP_MS	300u
#define FB_STAR_STEP_MS	90u
static ulong g_fb_coin_pop_t0;	/* 0 = inactive */
static int g_fb_coin_pop_shown;	/* latch: last painted frame was a pop */

/* Previous-frame dirty-rect state for the bbox redraw in fb_scene_tick(). */
static struct nova_rect g_fb_prev_cat;
static int g_fb_prev_cat_ok;
static int g_fb_prev_phase = -2;	/* -1: no coin phase, -2: invalid */
static int g_fb_prev_coins = -1;	/* -1: invalid */

/* Short hop: crouch close to the block, impact still at idx 10. */
static const int fb_cat_x[FB_SCENE_TICKS] = {
	-34, 18, 64, 92, 100, 112, 126, 140,
	150, 154, 158, 168, 180, 192, 202, 210,
	264, 318, 372, 426, 480, 534, 588, 642,
	696, 750, 750, 750
};
static const int fb_cat_rise[FB_SCENE_TICKS] = {
	0, 0, 0, 0, 0, 0, 16, 30,
	40, 46, 50, 38, 26, 14, 5, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0
};
static const int fb_cat_pose[FB_SCENE_TICKS] = {
	5, 4, 5, 0, 1, 2, 3, 3,
	3, 3, 3, 4, 4, 4, 4, 5,
	4, 5, 4, 5, 4, 5, 4, 5,
	4, 5, 5, 5
};

static int fb_rect_empty(const struct nova_rect *r)
{
	return r->w <= 0 || r->h <= 0;
}

static struct nova_rect fb_rect_intersect(struct nova_rect a, struct nova_rect b)
{
	struct nova_rect r;
	int x0 = a.x > b.x ? a.x : b.x;
	int y0 = a.y > b.y ? a.y : b.y;
	int x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
	int y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;

	if (x1 <= x0 || y1 <= y0) {
		r.x = x0;
		r.y = y0;
		r.w = 0;
		r.h = 0;
		return r;
	}
	r.x = x0;
	r.y = y0;
	r.w = x1 - x0;
	r.h = y1 - y0;
	return r;
}

static struct nova_rect fb_rect_union(struct nova_rect a, struct nova_rect b)
{
	struct nova_rect r;
	int x0, y0, x1, y1;

	if (fb_rect_empty(&a))
		return b;
	if (fb_rect_empty(&b))
		return a;
	x0 = a.x < b.x ? a.x : b.x;
	y0 = a.y < b.y ? a.y : b.y;
	x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
	y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
	r.x = x0;
	r.y = y0;
	r.w = x1 - x0;
	r.h = y1 - y0;
	return r;
}

static int fb_rect_intersects(const struct nova_rect *a, const struct nova_rect *b)
{
	if (fb_rect_empty(a) || fb_rect_empty(b))
		return 0;
	return a->x < b->x + b->w && b->x < a->x + a->w &&
	       a->y < b->y + b->h && b->y < a->y + a->h;
}

static int fb_rect_contains(const struct nova_rect *outer, const struct nova_rect *inner)
{
	return !fb_rect_empty(inner) &&
	       inner->x >= outer->x && inner->y >= outer->y &&
	       inner->x + inner->w <= outer->x + outer->w &&
	       inner->y + inner->h <= outer->y + outer->h;
}

/* Virtual key outside the table: ghost before idx 0, extrapolated past the end. */
static int fb_cat_key(const int *tab, int k)
{
	if (k < 0)
		return 2 * tab[0] - tab[1];
	if (k >= FB_SCENE_TICKS)
		return tab[FB_SCENE_TICKS - 1] +
		       (k - (FB_SCENE_TICKS - 1)) *
		       (tab[FB_SCENE_TICKS - 1] - tab[FB_SCENE_TICKS - 2]);
	return tab[k];
}

/* Catmull-Rom (Hermite, tangents (P[i+1]-P[i-1])/2) clamped to the segment. */
static int fb_cat_interp(const int *tab, int idx, int frac)
{
	int p_m1 = fb_cat_key(tab, idx - 1);
	int p0 = tab[idx];
	int p1 = (idx == FB_SCENE_TICKS - 1) ? p0 : tab[idx + 1];
	int p2 = fb_cat_key(tab, idx + 2);
	int m0 = p1 - p_m1;	/* doubled tangents */
	int m1 = p2 - p0;
	long long f = frac;
	long long f2 = f * f;
	long long f3 = f2 * f;
	long long h00 = 2 * f3 - 300 * f2 + 1000000LL;
	long long h10 = f3 - 200 * f2 + 10000 * f;
	long long h01 = -2 * f3 + 300 * f2;
	long long h11 = f3 - 100 * f2;
	long long v = (h00 * p0 + h01 * p1) * 2 + h10 * m0 + h11 * m1;
	int r = (int)(v / 2000000LL);
	int lo = p0 < p1 ? p0 : p1;
	int hi = p0 < p1 ? p1 : p0;

	if (r < lo)
		r = lo;
	if (r > hi)
		r = hi;
	return r;
}

static void fb_cat_pos(int idx, int frac, int *x, int *rise, int *pose)
{
	/* idx 27 stays flat: p1 == p0 there, never sweep back to the wrap key. */
	*x = fb_cat_interp(fb_cat_x, idx, frac);
	*rise = fb_cat_interp(fb_cat_rise, idx, frac);
	*pose = fb_cat_pose[idx];
}

/* Smoothstep (s = t*t*(3-2*t)) interpolation between two keys, clamped outside. */
static int fb_interp_ss(int p, int t0, int v0, int t1, int v1)
{
	int den, num, s_num, s_den;

	if (p <= t0)
		return v0;
	if (p >= t1)
		return v1;
	den = t1 - t0;
	num = p - t0;
	s_num = num * num * (3 * den - 2 * num);
	s_den = den * den * den;
	return (v0 * (s_den - s_num) + v1 * s_num) / s_den;
}

/* Linear interpolation between two keys, clamped outside. */
static int fb_interp_lin(int p, int t0, int v0, int t1, int v1)
{
	if (p <= t0)
		return v0;
	if (p >= t1)
		return v1;
	return (v0 * (t1 - p) + v1 * (p - t0)) / (t1 - t0);
}

/* Crouch bump inside the pose-2 interval: keys (500,0) (550,5) (600,0). */
static int fb_crouch_dy(int p_ciclo)
{
	if (p_ciclo < 550)
		return fb_interp_ss(p_ciclo, 500, 0, 550, 5);
	return fb_interp_ss(p_ciclo, 550, 5, 600, 0);
}

/* Sprite box [catx-13, catx+45) x [caty, caty+48), clipped to the scene. */
static struct nova_rect fb_cat_bbox(int catx, int rise)
{
	struct nova_rect r = g_fb_scene_r;
	struct nova_rect raw;

	raw.x = r.x + catx - 13;
	raw.y = r.y + 186 - 48 - rise;
	raw.w = 58;
	raw.h = 48;
	return fb_rect_intersect(raw, r);
}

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

static void fb_card_solid_amt(const struct nova_rect *r, int rad, int amt)
{
	const struct nova_theme *t = gfx_theme();
	u32 stroke;

	gfx_fill_rrect_vgrad(r->x, r->y, r->w, r->h, rad,
			     gfx_lerp_color(t->surface_hi, t->surface_sel, amt, 255),
			     gfx_lerp_color(t->bg_bot, t->surface, amt, 255));
	gfx_fill_rrect_alpha(r->x + 2, r->y + 2, r->w - 4, r->h / 3,
			     rad > 2 ? rad - 2 : 0, 0xFFFFFF, 14);
	stroke = gfx_lerp_color(0x5B7399, t->accent, amt, 255);
	gfx_stroke_rrect(r->x, r->y, r->w, r->h, rad,
			 amt > 128 ? 2 : 1, stroke);
}

static void fb_card_solid(const struct nova_rect *r, int rad, int highlighted)
{
	fb_card_solid_amt(r, rad, highlighted ? 255 : 0);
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

static u64 fb_shown_bytes(u64 bytes)
{
	return g_xfer_scale2 ? bytes / 2ULL : bytes;
}

static void fb_fmt_eta(char *buf, int len, unsigned sec)
{
	if (sec >= 3600u)
		snprintf(buf, len, "%u:%02u:%02u", sec / 3600u,
			 (sec / 60u) % 60u, sec % 60u);
	else
		snprintf(buf, len, "%u:%02u", sec / 60u, sec % 60u);
}

static void fb_draw_parts(const struct nova_theme *t, const struct nova_rect *r)
{
	int total = g_xfer_total_parts;
	int done = g_xfer_parts_done;
	int bars = total > 32 ? 32 : total;
	int gap = bars > 16 ? 3 : 4;
	int x0 = r->x + 24;
	int w = r->w - 48;
	int y = r->y + 156;
	int h = 10;
	int segw, i;

	if (total <= 0 || bars <= 0)
		return;
	if (done < 0)
		done = 0;
	if (done > total)
		done = total;

	segw = (w - (bars - 1) * gap) / bars;
	if (segw < 2) {
		gap = 1;
		segw = (w - (bars - 1)) / bars;
		if (segw < 1)
			return;
	}

	for (i = 0; i < bars; i++) {
		int p0 = (i * total) / bars;
		int p1 = ((i + 1) * total) / bars;
		u32 col;

		if (p1 <= p0)
			p1 = p0 + 1;
		if (done >= p1)
			col = t->ok;
		else if (g_xfer_state == FB_XFER_ACTIVE &&
			 done >= p0 && done < p1)
			col = t->accent;
		else
			col = t->border_hi;
		gfx_fill_rect(x0 + i * (segw + gap), y, segw, h, col);
	}
}

static void fb_xfer_labels(const char **status, u32 *status_col, char *line,
			   int line_len)
{
	const struct nova_theme *t = gfx_theme();
	u64 shown_done, shown_total;
	unsigned pct = 0;

	shown_done = fb_shown_bytes(g_xfer_done);
	shown_total = fb_shown_bytes(g_xfer_total);
	if (g_xfer_total)
		pct = (unsigned)((g_xfer_done * 100ULL) / g_xfer_total);
	if (pct > 100u)
		pct = 100u;

	if (g_xfer_state == FB_XFER_ACTIVE) {
		*status = (g_xfer_multipart && !g_xfer_downloading) ?
			  "FLASHING" : "TRANSFERRING";
		*status_col = t->accent;
	} else if (g_xfer_state == FB_XFER_DONE) {
		*status = g_xfer_multipart ? "FINISHED" : "COMPLETE";
		*status_col = t->ok;
	} else {
		*status = "FAILED";
		*status_col = t->danger;
	}

	if (g_xfer_state == FB_XFER_ACTIVE) {
		char left[24], right[24];

		if (g_xfer_multipart && !g_xfer_downloading &&
		    g_xfer_total_parts > 0) {
			int done = g_xfer_parts_done;
			int total = g_xfer_total_parts;

			if (done > total)
				done = total;
			snprintf(line, line_len,
				 "Sparse %d/%d  Restantes: %d",
				 done, total, total - done);
		} else {
			fb_fmt_mb(left, sizeof(left), shown_done);
			fb_fmt_mb(right, sizeof(right), shown_total);
			snprintf(line, line_len,
				 "Transferring %s / %s (%u%%)",
				 left, right, pct);
		}
	} else if (g_xfer_state == FB_XFER_DONE) {
		char left[24];

		fb_fmt_mb(left, sizeof(left), shown_done);
		snprintf(line, line_len,
			 g_xfer_multipart ? "All Finished - %s"
					  : "Transfer complete %s", left);
	} else {
		char left[24], right[24];

		fb_fmt_mb(left, sizeof(left), shown_done);
		fb_fmt_mb(right, sizeof(right), shown_total);
		snprintf(line, line_len,
			 g_xfer_multipart ? "Flash failed %s / %s: %s"
					  : "Failed %s / %s: %s",
			 left, right, g_xfer_msg);
	}
}

/* Dynamic progress area: safe to repaint at 90 Hz without redrawing the card. */
static void fb_paint_xfer_body(void)
{
	const struct nova_theme *t = gfx_theme();
	const struct nova_rect *r = &g_log_r;
	char line[72], left[24], eta[16];
	const char *status;
	u32 status_col;
	unsigned elapsed, speed10, pct = 0;
	int show_eta = 0;

	if (g_xfer_state == FB_XFER_ACTIVE) {
		u64 shown_done = fb_shown_bytes(g_xfer_done);

		elapsed = (unsigned)(get_timer(0) - g_xfer_t0);
		speed10 = fb_calc_speed10(shown_done, elapsed);
		if (g_xfer_downloading && g_xfer_done &&
		    g_xfer_total > g_xfer_done) {
			u64 eta_ms = (u64)elapsed *
				     (g_xfer_total - g_xfer_done) /
				     g_xfer_done;
			unsigned eta_s = (unsigned)((eta_ms + 999ULL) / 1000ULL);

			fb_fmt_eta(eta, sizeof(eta), eta_s);
			show_eta = 1;
		}
	} else {
		elapsed = g_xfer_final_ms;
		speed10 = g_xfer_final_speed10;
	}

	if (g_xfer_total)
		pct = (unsigned)((g_xfer_done * 100ULL) / g_xfer_total);
	if (pct > 100u)
		pct = 100u;

	fb_xfer_labels(&status, &status_col, line, sizeof(line));
	gfx_draw_text_clip(r->x + 24, r->y + 54, r->w - 48, 2,
			   g_xfer_state == FB_XFER_FAILED ? t->danger : 0xFFFFFF,
			   line);

	gfx_draw_progress(r->x + 24, r->y + 82, r->w - 48, 16, (int)pct,
			  t->border, status_col);

	fb_fmt_time(left, sizeof(left), elapsed);
	if (g_xfer_state == FB_XFER_ACTIVE) {
		if (!g_xfer_downloading)
			snprintf(line, sizeof(line),
				 "Speed %u.%u MB/s  Time %s",
				 speed10 / 10u, speed10 % 10u, left);
		else if (show_eta)
			snprintf(line, sizeof(line),
				 "Speed %u.%u MB/s  Time %s  ETA %s",
				 speed10 / 10u, speed10 % 10u, left, eta);
		else
			snprintf(line, sizeof(line),
				 "Speed %u.%u MB/s  Time %s  ETA --:--",
				 speed10 / 10u, speed10 % 10u, left);
	} else {
		snprintf(line, sizeof(line), "Speed %u.%u MB/s  Time %s",
			 speed10 / 10u, speed10 % 10u, left);
	}
	gfx_draw_text_clip(r->x + 24, r->y + 108, r->w - 48, 2,
			   t->text_dim, line);

	if (g_xfer_multipart && g_xfer_total_parts > 0)
		fb_draw_parts(t, r);
}

static void fb_paint_console_live(void)
{
	const struct nova_theme *t = gfx_theme();
	const struct nova_rect *r = &g_log_r;

	gfx_fill_vgrad(r->x + 14, r->y + 46, r->w - 28, 136,
		       t->surface_hi, t->surface);
	fb_paint_xfer_body();
}

static void fb_paint_console(void)
{
	const struct nova_theme *t = gfx_theme();
	const struct nova_rect *r = &g_log_r;
	int i;

	fb_card_solid(r, 24, 0);
	gfx_draw_text(r->x + 24, r->y + 18, 2, t->accent, "ACTIVITY CONSOLE");

	if (g_xfer_state == FB_XFER_DONE && g_xfer_multipart &&
	    g_xfer_total_parts > 0) {
		char part_line[64], time_line[32], tbuf[20];
		int done = g_xfer_parts_done;

		if (done > g_xfer_total_parts)
			done = g_xfer_total_parts;
		gfx_draw_text_right(r->x + r->w - 24, r->y + 18, 2,
				    t->ok, "FINISHED");
		snprintf(part_line, sizeof(part_line), "%d/%d Sparse",
			 done, g_xfer_total_parts);
		gfx_draw_text(r->x + 24, r->y + 62, 2, 0xFFFFFF,
			      part_line);
		fb_fmt_time(tbuf, sizeof(tbuf), g_xfer_final_ms);
		snprintf(time_line, sizeof(time_line), "Time: %s", tbuf);
		gfx_draw_text_right(r->x + r->w - 24, r->y + 62, 2,
				    t->text_dim, time_line);
		if (g_flash_part[0])
			snprintf(part_line, sizeof(part_line),
				 "Flashed %s", g_flash_part);
		else
			snprintf(part_line, sizeof(part_line), "Flashed");
		gfx_draw_text(r->x + 24, r->y + 104, 2, t->ok, part_line);
		return;
	}

	if (g_xfer_state != FB_XFER_IDLE) {
		char line[72];
		const char *status;
		u32 status_col;

		fb_xfer_labels(&status, &status_col, line, sizeof(line));
		gfx_draw_text_right(r->x + r->w - 24, r->y + 18, 2,
				    status_col, status);
		gfx_fill_vgrad(r->x + 14, r->y + 46, r->w - 28, 136,
			       t->surface_hi, t->surface);
		fb_paint_xfer_body();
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

static void fb_paint_button_amt(int idx, int amt)
{
	static const char *const lbl[FB_BTN_COUNT] = { "MENU", "RECOVERY", "POWER OFF" };
	static const int ico[FB_BTN_COUNT] = { ICON_BACK, ICON_RECOVERY, ICON_POWER };
	static const u32 top[FB_BTN_COUNT] = { 0x22C55E, 0xF59E0B, 0xEF4444 };
	static const u32 bot[FB_BTN_COUNT] = { 0x059669, 0xEA580C, 0xB91C1C };
	const struct nova_rect *r = &g_btn_r[idx];

	fb_card_solid_amt(r, 24, amt);
	gfx_draw_app_icon(r->x + (r->w - 64) / 2, r->y + 16, 64,
			  ico[idx], top[idx], bot[idx], amt > 128);
	gfx_draw_text_center(r->x + r->w / 2, r->y + 92, 2, 0xFFFFFF, lbl[idx]);
}

static void fb_paint_button(int idx, int pressed)
{
	fb_paint_button_amt(idx, pressed ? 255 : 0);
}

/* ---- shine: selected button (upward) + hero title (diagonal) ---- */

/* Envelope identical to boot_menu.c menu_shine_tick: 180ms in, plateau, 200ms out. */
static int fb_shine_a_peak(unsigned long ph)
{
	if (ph < 180)
		return (int)ph * 255 / 180 * FB_SHINE_PEAK_A / 255;
	if (ph > 900)
		return (int)(FB_SHINE_SWEEP_MS - ph) * 255 / 200 *
		       FB_SHINE_PEAK_A / 255;
	return FB_SHINE_PEAK_A;
}

static void fb_title_shine_clean(void)
{
	const struct nova_rect *r = &g_title_card_r;

	gfx_restore_rect(r->x, r->y, r->w, r->h, g_title_shine_bg);
	gfx_present();
	g_title_shine_dirty = 0;
}

static void fb_title_shine_tick(void)
{
	struct novalk_prefs prefs;
	const struct nova_rect *r;
	unsigned long ph = 0;
	int a_peak, cx, y;

	if (!g_title_shine_valid || !g_title_shine_bg)
		return;
	r = &g_title_card_r;
	if (g_busy) {
		if (g_title_shine_dirty)
			fb_title_shine_clean();
		return;
	}
	lockstore_get_prefs(&prefs);
	if (!novalk_glow_enabled(&prefs)) {
		if (g_title_shine_dirty)
			fb_title_shine_clean();
		return;
	}
	if (!gfx_frame_due(&g_title_shine_last_idx))
		return;
	ph = get_timer(0) % FB_SHINE_PERIOD_MS;
	if (ph >= FB_SHINE_SWEEP_MS) {
		if (g_title_shine_dirty)
			fb_title_shine_clean();
		return;
	}
	a_peak = fb_shine_a_peak(ph);
	if (a_peak == 0) {
		if (g_title_shine_dirty)
			fb_title_shine_clean();
		return;
	}

	cx = (r->x - 158) + (r->w + 316) * (int)ph / (int)FB_SHINE_SWEEP_MS;

	gfx_restore_rect(r->x, r->y, r->w, r->h, g_title_shine_bg);
	for (y = r->y; y < r->y + r->h; y++) {
		int row_cx = cx + (y - (r->y + r->h / 2)) / 2;
		/* Corner inset for the hero card radius (26, glass panel
		 * at show()): keep the band inside the rounded card. */
		int m = y - r->y;
		int mb = r->y + r->h - 1 - y;
		int ins, xlo, xhi, s;

		if (mb < m)
			m = mb;
		if (m > 26)
			m = 26;
		ins = 26 - m;
		xlo = r->x + ins;
		xhi = r->x + r->w - ins;
		for (s = -FB_SHINE_HALF_W; s < FB_SHINE_HALF_W; s += 16) {
			int d = s + 8;
			int a, x0, x1;

			if (d < 0)
				d = -d;
			a = a_peak * (FB_SHINE_HALF_W - d) *
			    (FB_SHINE_HALF_W - d) /
			    (FB_SHINE_HALF_W * FB_SHINE_HALF_W);
			x0 = row_cx + s;
			if (x0 < xlo)
				x0 = xlo;
			x1 = row_cx + s + 16;
			if (x1 > xhi)
				x1 = xhi;
			if (a > 0 && x1 > x0)
				gfx_fill_rect_alpha(x0, y, x1 - x0, 1,
						    0xFFFFFF, (u8)a);
		}
	}
	gfx_present();
	g_title_shine_dirty = 1;
}

#ifdef MTK_TPD_SUPPORT
static void fb_btn_shine_snapshot(int sel)
{
	const struct nova_rect *r = &g_btn_r[sel];
	int need = r->w * r->h;

	g_btn_shine_valid = 0;
	g_btn_shine_dirty = 0;
	g_btn_shine_sel = sel;
	if (g_btn_shine_dead)
		return;
	if (!g_btn_shine_bg) {
		g_btn_shine_bg = (u32 *)malloc((size_t)need * 4u);
		if (!g_btn_shine_bg) {
			g_btn_shine_dead = 1;	/* plain pressed paint fallback */
			return;
		}
		g_btn_shine_alloc = need;
	}
	if (need > g_btn_shine_alloc)
		return;
	gfx_save_rect(r->x, r->y, r->w, r->h, g_btn_shine_bg);
	g_btn_shine_valid = 1;
	g_btn_shine_last_idx = gfx_frame_index();
}

static void fb_btn_shine_clean(void)
{
	const struct nova_rect *r;

	if (!g_btn_shine_bg || g_btn_shine_sel < 0 ||
	    g_btn_shine_sel >= FB_BTN_COUNT) {
		g_btn_shine_dirty = 0;
		return;
	}
	r = &g_btn_r[g_btn_shine_sel];
	gfx_restore_rect(r->x, r->y, r->w, r->h, g_btn_shine_bg);
	g_btn_shine_dirty = 0;
}

static void fb_btn_shine_tick(int sel)
{
	struct novalk_prefs prefs;
	const struct nova_rect *r;
	unsigned long ph = 0;
	int a_peak, cy, x;

	if (g_btn_shine_sel != sel) {
		/* show() repainted every button unpressed (sel reset to -1):
		 * repaint pressed once and re-snapshot. */
		fb_paint_button(sel, 1);
		fb_btn_shine_snapshot(sel);
		if (!g_btn_shine_valid)
			return;
	}
	if (!g_btn_shine_valid || !g_btn_shine_bg)
		return;
	r = &g_btn_r[sel];

	lockstore_get_prefs(&prefs);
	if (!novalk_glow_enabled(&prefs)) {
		if (g_btn_shine_dirty)
			fb_btn_shine_clean();
		return;
	}
	if (!gfx_frame_due(&g_btn_shine_last_idx))
		return;
	ph = get_timer(0) % FB_SHINE_PERIOD_MS;
	if (ph >= FB_SHINE_SWEEP_MS) {
		if (g_btn_shine_dirty)
			fb_btn_shine_clean();
		return;
	}
	a_peak = fb_shine_a_peak(ph);
	if (a_peak == 0) {
		if (g_btn_shine_dirty)
			fb_btn_shine_clean();
		return;
	}

	/* Upward sweep: center starts 80px below the bottom, ends 80px above the top. */
	cy = (r->y + r->h + 80) - (r->h + 160) * (int)ph /
	     (int)FB_SHINE_SWEEP_MS;

	gfx_restore_rect(r->x, r->y, r->w, r->h, g_btn_shine_bg);
	for (x = r->x; x < r->x + r->w; x++) {
		int m = x - r->x;
		int mr = r->x + r->w - 1 - x;
		int ins, s, ylo, yhi;

		if (mr < m)
			m = mr;
		if (m > 24)
			m = 24;
		ins = 24 - m;
		ylo = r->y + ins;
		yhi = r->y + r->h - ins;
		for (s = -FB_SHINE_HALF_H; s < FB_SHINE_HALF_H; s += 8) {
			int d = s + 4;
			int a, y0, y1;

			if (d < 0)
				d = -d;
			a = a_peak * (FB_SHINE_HALF_H - d) *
			    (FB_SHINE_HALF_H - d) /
			    (FB_SHINE_HALF_H * FB_SHINE_HALF_H);
			y0 = cy + s;
			if (y0 < ylo)
				y0 = ylo;
			y1 = cy + s + 8;
			if (y1 > yhi)
				y1 = yhi;
			if (a > 0 && y1 > y0)
				gfx_fill_rect_alpha(x, y0, 1, y1 - y0,
						    0xFFFFFF, (u8)a);
		}
	}
	g_btn_shine_dirty = 1;
}
#endif

/* ---- jumper-cat scene (ported from boot_menu.c) ---- */

static void fb_coins_flush(void)
{
	struct novalk_prefs p;

	if (!g_fb_coins_dirty || g_busy)
		return;
	lockstore_get_prefs(&p);
	p.coins_total = g_fb_coins;
	if (lockstore_save_prefs(&p) == 0)
		g_fb_coins_dirty = 0;
}

void novalk_fastboot_soft_exit(int boot_mode)
{
	if (boot_mode == NOVALK_FB_EXIT_MENU) {
		g_fastboot_exit_to_menu = 1;
	} else {
		g_boot_mode = (BOOTMODE)boot_mode;
		g_fastboot_exit_to_menu = 0;
	}
	g_ui_shown = 0;
	g_fb_ui_active = 0;
	g_fastboot_exit_request = 1;
}

/* Release fastboot-only allocations (snapshots + shadow depth) before
 * re-entering the boot menu, so cycles do not leak gfx depth/heap. */
void novalk_fastboot_ui_hide(void)
{
	free(g_title_shine_bg);
	g_title_shine_bg = NULL;
	g_title_shine_alloc = 0;
	g_title_shine_valid = 0;
	g_title_shine_dirty = 0;
	free(g_btn_shine_bg);
	g_btn_shine_bg = NULL;
	g_btn_shine_alloc = 0;
	g_btn_shine_valid = 0;
	g_btn_shine_dirty = 0;
	g_btn_shine_dead = 0;
	free(g_fb_scene_bg);
	g_fb_scene_bg = NULL;
	g_fb_scene_ok = 0;
	gfx_shutdown();
}

/*
 * Star-powerup rhythm approximation: the vibrator has no pitch, so use
 * ascending voltage contour + rapid pulses. Blocking ~1s at an idle-only
 * milestone; tick-driven scheduler only if host timeouts ever observed.
 */
static void fb_star_powerup_vibrate(void)
{
	struct novalk_prefs p;
	int ceil_lvl, i, on, gap, lvl;
	ulong t0;

	if (!nova_haptic_get_enabled())
		return;
	lockstore_get_prefs(&p);
	ceil_lvl = p.haptic_level;
	if (ceil_lvl < 15)
		ceil_lvl = 15;
	else if (ceil_lvl > 100)
		ceil_lvl = 100;
	for (i = 0; i < 10; i++) {
		on = (i == 9) ? 45 : 40;
		gap = (i == 9) ? 50 : 30;
		lvl = 15 + (ceil_lvl - 15) * i / 9;
		t0 = get_timer(0);
		nova_haptic_pulse_ex(on, lvl);
		while (get_timer(t0) < (ulong)on) {
			nova_haptic_service();
			mdelay(10);
		}
		nova_haptic_service();	/* expire pulse: gap must be silent */
		mdelay(gap);
	}
	t0 = get_timer(0);
	nova_haptic_pulse_ex(240, ceil_lvl);
	while (get_timer(t0) < (ulong)240) {
		nova_haptic_service();
		mdelay(10);
	}
	nova_haptic_stop();
}

static const u32 fb_rainbow_pal[6] = { 0xFF0000, 0xFFFF00, 0x00FF00,
				    0x00FFFF, 0x0000FF, 0xFF00FF };

static u32 fb_rainbow_color(ulong now_ms)
{
	unsigned hue = (unsigned)((now_ms / 15u) % 360u);
	unsigned s = hue / 60u;
	unsigned f = hue % 60u;

	return gfx_lerp_color(fb_rainbow_pal[s], fb_rainbow_pal[(s + 1u) % 6u], (int)f, 60);
}

static void fb_draw_infinity(int cx, int cy, u32 col, int off, int rad, int halfdy)
{
	gfx_draw_circle(cx - off, cy, rad, 3, col);
	gfx_draw_circle(cx + off, cy, rad, 3, col);
	gfx_draw_line(cx - off, cy - halfdy, cx + off, cy + halfdy, 3, col);
	gfx_draw_line(cx - off, cy + halfdy, cx + off, cy - halfdy, 3, col);
}

static void fb_draw_counter(const struct nova_rect *sr, ulong phase_ms, ulong now)
{
	char buf[16];
	int rx = sr->x + sr->w - 16;
	int y = sr->y + 8;
	int pop = 0;
	int env = 0;
	u32 fg = 0xFFD76A;

	if (g_fb_coin_pop_t0) {
		ulong e = now - g_fb_coin_pop_t0;

		if (e < FB_COIN_POP_MS) {
			pop = 1;
			env = (int)((FB_COIN_POP_MS - e) * 1000u / FB_COIN_POP_MS);
		}
	}
	if (pop)
		fg = gfx_lerp_color(0xFFD76A, 0xFFF6C8, env, 1000);

	if (g_fb_coins < NOVALK_COINS_UNLIMITED) {
		snprintf(buf, sizeof(buf), "%u", (unsigned)g_fb_coins);
		int tw2 = gfx_text_width(2, buf);
		int tw3 = pop ? gfx_text_width(3, buf) : tw2;
		int scale = (pop && g_fb_coins < NOVALK_COINS_UNLIMITED && env > 500) ? 3 : 2;
		int lift = (pop && g_fb_coins < NOVALK_COINS_UNLIMITED) ? -(env * 4) / 1000 : 0;
		int top = y + lift;
		int tw = (scale == 3) ? tw3 : tw2;
		int cx = rx - tw2 - 18 -
			 (pop ? (scale == 3 ? (tw3 - tw2) :
					 (tw3 - tw2) * env / 500) : 0);
		int cy = top + 16;
		int r = pop ? 10 + (env * 4) / 1000 : 10;

		gfx_fill_circle(cx, cy, r, 0xFFC93C);
		gfx_draw_circle(cx, cy, r - 4, 2, 0xB97E10);
		gfx_draw_text_shadow(rx - tw, top, scale, fg, buf);
	} else {
		int off = 9 + (env * 3) / 1000;
		int rad = 8 + (env * 2) / 1000;
		int halfdy = 5 + (env * 2) / 1000;

		fb_draw_infinity(rx - 17, sr->y + 24, fb_rainbow_color(phase_ms),
				 off, rad, halfdy);
	}
}

/* Own pixel cat, ~44x48. pose: 0 idle, 1 blink, 2 crouch, 3 jump, 4 fall, 5 run. */
static void fb_draw_jumper(int x, int y, int pose, int dy, ulong phase_ms)
{
	u32 fur = 0xE8913A, cream = 0xFFE8C7, dark = 0x7C4A21, pink = 0xFF9FB2;

	if (g_fb_coins >= NOVALK_COINS_UNLIMITED) {
		unsigned step = (unsigned)((phase_ms / FB_STAR_STEP_MS) % 6u);
		fur = fb_rainbow_pal[step];
		pink = fb_rainbow_pal[(step + 3u) % 6u];
		cream = gfx_lerp_color(pink, 0xFFFFFF, 650, 1000);
		dark = gfx_lerp_color(fur, 0x140B06, 700, 1000);
	}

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

static void fb_fill_rect_clip(int x, int y, int w, int h, u32 col,
			      const struct nova_rect *d)
{
	struct nova_rect r = { x, y, w, h };
	struct nova_rect i = fb_rect_intersect(r, *d);

	if (!fb_rect_empty(&i))
		gfx_fill_rect(i.x, i.y, i.w, i.h, col);
}

static void fb_draw_ground_clip(const struct nova_rect *sr, const struct nova_rect *d)
{
	fb_fill_rect_clip(sr->x, sr->y + 186, sr->w, (g_h - (sr->y + 186)), 0x4A3520, d);
	fb_fill_rect_clip(sr->x, sr->y + 186, sr->w, 8, 0x3FA46A, d);
	fb_fill_rect_clip(sr->x + sr->w / 6, sr->y + 198, 14, 4, 0x33241A, d);
	fb_fill_rect_clip(sr->x + sr->w / 2, sr->y + 200, 14, 4, 0x33241A, d);
	fb_fill_rect_clip(sr->x + 5 * sr->w / 6, sr->y + 198, 14, 4, 0x33241A, d);
	{ /* earth texture: strata bands + deterministic speckles/pebbles */
		int gy, gx, y0, y1;

		fb_fill_rect_clip(sr->x, sr->y + 186 + 12, sr->w, 3, 0x3A2817, d);
		fb_fill_rect_clip(sr->x, sr->y + 186 + 22, sr->w, 2, 0x5A4028, d);
		y0 = sr->y + 186 + 9;
		if (y0 < d->y) y0 = d->y;
		y1 = g_h;
		if (y1 > d->y + d->h) y1 = d->y + d->h;
		for (gy = y0; gy < y1 - 2; gy += 7) {
			for (gx = sr->x + 3; gx < sr->x + sr->w - 3; gx += 11) {
				unsigned int v = (unsigned int)(gx * 374761393 + gy * 668265263);

				v = (v ^ (v >> 13)) * 1274126177u;
				if ((v & 7u) == 0u)
					fb_fill_rect_clip(gx, gy, 3, 2, (v & 16u) ? 0x33241A : 0x6B4E30, d);
				else if ((v & 255u) == 200u)
					fb_fill_rect_clip(gx, gy, 6, 3, 0x8A6F4D, d);
			}
		}
	}
}

static void fb_draw_block_coin(const struct nova_rect *sr, int p_ciclo)
{
	int bx, by, bdy, ccx, qw;

	bx = sr->x + 152;
	if (p_ciclo < 1050)
		bdy = fb_interp_ss(p_ciclo, 1000, 0, 1050, -8);
	else if (p_ciclo < 1150)
		bdy = fb_interp_ss(p_ciclo, 1050, -8, 1150, -3);
	else
		bdy = fb_interp_ss(p_ciclo, 1150, -3, 1250, 0);
	by = sr->y + 40 + bdy;
	ccx = bx + 28;

	/* coin: pops out on impact, spins, then sparkles away */
	if (p_ciclo >= 1000 && p_ciclo < 1400) {
		if (p_ciclo < 1300) {
			int cy_off, cy, rx;

			if (p_ciclo < 1060)
				cy_off = fb_interp_ss(p_ciclo, 1000, 34, 1060, 27);
			else if (p_ciclo < 1150)
				cy_off = fb_interp_ss(p_ciclo, 1060, 27, 1150, 21);
			else
				cy_off = fb_interp_ss(p_ciclo, 1150, 21, 1250, 18);
			cy = sr->y + cy_off;
			if (p_ciclo < 1150)
				rx = fb_interp_lin(p_ciclo, 1000, 13, 1150, 7);
			else
				rx = fb_interp_lin(p_ciclo, 1150, 7, 1300, 2);

			if (rx >= 10) {
				gfx_fill_circle(ccx, cy, 13, 0xFFC93C);
				gfx_draw_circle(ccx, cy, 9, 2, 0xB97E10);
				gfx_fill_circle(ccx - 4, cy - 4, 3, 0xFFF3D6);
			} else if (rx >= 4) {
				/* Vertical capsule, diameter kept at 26 like the circle. */
				int end = 13 - rx;

				gfx_fill_rect(ccx - rx, cy - end, 2 * rx, 2 * end,
					      0xFFC93C);
				gfx_fill_circle(ccx, cy - end, rx, 0xFFC93C);
				gfx_fill_circle(ccx, cy + end, rx, 0xFFC93C);
				gfx_fill_rect(ccx - 1, cy - 13, 2, 26, 0xB97E10);
			} else {
				gfx_fill_rect(ccx - 5, cy - 11, 10, 22, 0xFFC93C);
				gfx_fill_circle(ccx, cy - 11, 5, 0xFFC93C);
				gfx_fill_circle(ccx, cy + 11, 5, 0xFFC93C);
				gfx_fill_rect(ccx - 1, cy - 13, 2, 26, 0xB97E10);
			}
		} else {
			int srad = (p_ciclo < 1350) ?
				   (p_ciclo - 1300) * 11 / 50 :
				   (1400 - p_ciclo) * 11 / 50;

			if (srad > 0)
				gfx_draw_star_accent(ccx, sr->y + 18, srad, 0xFFD76A);
		}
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
}

/* Full-frame wrapper (D = whole scene), used for the initial draw in show(). */
static void fb_draw_scene(int idx, int frac, ulong phase_ms, ulong now)
{
	struct nova_rect sr = g_fb_scene_r;
	struct nova_rect d = sr;
	struct nova_rect counter_r = { sr.x + sr.w - 170, sr.y, 170, 72 };
	struct nova_rect cat;
	int catx, rise, pose;
	int p_ciclo = idx * 100 + frac;

	fb_cat_pos(idx, frac, &catx, &rise, &pose);
	cat = fb_cat_bbox(catx, rise);

	fb_draw_ground_clip(&sr, &d);
	fb_draw_block_coin(&sr, p_ciclo);
	if (fb_rect_contains(&d, &counter_r))
		fb_draw_counter(&sr, phase_ms, now);
	if (fb_rect_contains(&d, &cat))
		fb_draw_jumper(sr.x + catx, sr.y + 186 - 48 - rise, pose,
			       fb_crouch_dy(p_ciclo), phase_ms);
}

static void fb_scene_tick(ulong now)
{
	struct novalk_prefs prefs;
	struct nova_rect sr = g_fb_scene_r;
	struct nova_rect block_coin = { sr.x + 152, sr.y, 56, 98 };
	struct nova_rect counter_r = { sr.x + sr.w - 170, sr.y, 170, 72 };
	struct nova_rect cur, d;
	int enabled, idx, frac;
	int catx, rise, pose, fase;
	int need_counter, counter_pass;
	int p_ciclo, pop_active, pop_finish;
	u32 prev_idx;
	unsigned cyc;

	/* Lazy scene-bg retry: show() malloc may have failed; g_fb_scene_r
	 * was stored before that attempt, so retry here when layout fits. */
	if (!g_fb_scene_bg && g_w >= 560 && sr.y + FB_SCENE_H <= g_h &&
	    sr.w > 0 && sr.h > 0) {
		struct nova_rect tall = { sr.x, sr.y, sr.w, g_h - sr.y };

		g_fb_scene_bg = (u32 *)malloc((size_t)sr.w * (size_t)sr.h * 4u);
		if (g_fb_scene_bg) {
			fb_draw_ground_clip(&sr, &tall);
			gfx_save_rect(sr.x, sr.y, sr.w, sr.h, g_fb_scene_bg);
			g_fb_scene_ok = 1;
			g_fb_scene_phase_ms = 0;
			g_fb_scene_cycle = 0;
			g_fb_scene_hit = 0;
			g_fb_scene_last_idx = gfx_frame_index();
			g_fb_coin_pop_t0 = 0;
			g_fb_coin_pop_shown = 0;
			g_fb_prev_cat_ok = 0;
			g_fb_prev_coins = -1;
			g_fb_prev_phase = -2;
		}
	}

	if (!g_fb_scene_ok || !g_fb_scene_bg)
		return;

	lockstore_get_prefs(&prefs);
	enabled = novalk_cat_anim_enabled(&prefs);

	if (!enabled) {
		if (g_fb_scene_on) {
			gfx_restore_rect(g_fb_scene_r.x, g_fb_scene_r.y,
					 g_fb_scene_r.w, g_fb_scene_r.h,
					 g_fb_scene_bg);
			gfx_present();
			g_fb_scene_on = 0;
			g_fb_scene_phase_ms = 0;
			g_fb_scene_cycle = 0;
			g_fb_scene_hit = 0;
			g_fb_scene_last_idx = gfx_frame_index();
			g_fb_coin_pop_t0 = 0;
			g_fb_coin_pop_shown = 0;
		}
		return;
	}

	if (!g_fb_scene_on) {
		g_fb_scene_on = 1;
		g_fb_scene_phase_ms = 0;
		g_fb_scene_cycle = 0;
		g_fb_scene_hit = 0;
		g_fb_scene_last_idx = gfx_frame_index();
		g_fb_coin_pop_t0 = 0;
		g_fb_coin_pop_shown = 0;
		/* Force a full frame on the first paint after toggling on. */
		g_fb_prev_cat_ok = 0;
		g_fb_prev_coins = -1;
		g_fb_prev_phase = -2;
	}

	/* Block only during an ACTIVE transfer: cat resumes right after
	 * transfer ends; DONE/FAILED no longer freeze the scene. */
	if (g_busy || g_xfer_state == FB_XFER_ACTIVE) {
		/* Register idx without advancing phase: no catch-up after busy. */
		g_fb_scene_last_idx = gfx_frame_index();
		return;
	}

	/* One painted frame per vsync period; phase advances by frame-index delta. */
	prev_idx = g_fb_scene_last_idx;
	if (!gfx_frame_due(&g_fb_scene_last_idx))
		return;

	if (g_fb_coins_dirty >= 100u)
		fb_coins_flush();

	g_fb_scene_phase_ms += (g_fb_scene_last_idx - prev_idx) * gfx_frame_period_ms();
	cyc = g_fb_scene_phase_ms / (FB_SCENE_TICKS * 100u);
	if (cyc != g_fb_scene_cycle) {
		g_fb_scene_cycle = cyc;
		g_fb_scene_hit = 0;
	}
	idx = (int)((g_fb_scene_phase_ms / 100u) % FB_SCENE_TICKS);
	frac = (int)(g_fb_scene_phase_ms % 100u);
	p_ciclo = idx * 100 + frac;

	if (idx >= 10 && !g_fb_scene_hit) {
		g_fb_scene_hit = 1;
		if (g_fb_coins < 0xFFFFu) {
			g_fb_coins++;
			g_fb_coins_dirty++;
			g_fb_coin_pop_t0 = now ? now : 1;
		}
		if (g_fb_coins_dirty >= 100u || g_fb_coins == NOVALK_COINS_UNLIMITED)
			fb_coins_flush();
	}

	fb_cat_pos(idx, frac, &catx, &rise, &pose);
	cur = fb_cat_bbox(catx, rise);
	d = g_fb_prev_cat_ok ? fb_rect_union(g_fb_prev_cat, cur) : sr;
	fase = (p_ciclo >= 1000 && p_ciclo < 1400) ? p_ciclo : -1;
	if (fase != g_fb_prev_phase || fb_rect_intersects(&d, &block_coin))
		d = fb_rect_union(d, block_coin);

	pop_active = (g_fb_coin_pop_t0 &&
		      (now - g_fb_coin_pop_t0) < FB_COIN_POP_MS);
	pop_finish = (g_fb_coin_pop_shown && !pop_active);
	need_counter = ((int)g_fb_coins != g_fb_prev_coins || g_fb_coins >= NOVALK_COINS_UNLIMITED ||
			pop_active || pop_finish);
	counter_pass = need_counter && !fb_rect_contains(&d, &counter_r);

	if (fb_rect_empty(&d) && !counter_pass) {
		g_fb_prev_cat = cur;
		g_fb_prev_cat_ok = 1;
		g_fb_prev_coins = (int)g_fb_coins;
		g_fb_prev_phase = fase;
		return;
	}

	if (!fb_rect_empty(&d)) {
		gfx_restore_rect_stride(d.x, d.y, d.w, d.h,
					g_fb_scene_bg + (d.y - sr.y) * sr.w + (d.x - sr.x),
					sr.w);
		fb_draw_ground_clip(&sr, &d);
		if (fb_rect_contains(&d, &block_coin))
			fb_draw_block_coin(&sr, p_ciclo);
		if (fb_rect_contains(&d, &counter_r))
			fb_draw_counter(&sr, g_fb_scene_phase_ms, now);
		if (fb_rect_contains(&d, &cur))
			fb_draw_jumper(sr.x + catx, sr.y + 186 - 48 - rise, pose,
				       fb_crouch_dy(p_ciclo), g_fb_scene_phase_ms);
	}
	if (counter_pass) {
		gfx_restore_rect_stride(counter_r.x, counter_r.y, counter_r.w, counter_r.h,
					g_fb_scene_bg + (counter_r.y - sr.y) * sr.w +
					(counter_r.x - sr.x), sr.w);
		fb_draw_counter(&sr, g_fb_scene_phase_ms, now);
	}
	gfx_present();
	if (pop_active)
		g_fb_coin_pop_shown = 1;
	else if (pop_finish) {
		g_fb_coin_pop_shown = 0;
		g_fb_coin_pop_t0 = 0;
	}

	g_fb_prev_cat = cur;
	g_fb_prev_cat_ok = 1;
	g_fb_prev_coins = (int)g_fb_coins;
	g_fb_prev_phase = fase;
}

#ifdef MTK_TPD_SUPPORT
static void fb_action(int idx)
{
	int i;

	fb_coins_flush();

	/* MENU/RECOVERY exit fastboot softly (no reset, no udc_stop here):
	 * the handler thread notices the request, exits, and mt_boot_init
	 * continues on the main thread (menu loop / boot_linux). */
	if (idx == FB_BTN_MENU || idx == FB_BTN_RECOVERY) {
		nova_haptic_confirm();
		for (i = 0; i < 10; i++) {
			nova_haptic_service();
			mdelay(10);
		}
		nova_haptic_stop();
		Set_Clr_RTC_PDN1_bit13(false);
		Set_RTC_Recovery_Mode(false);
		if (idx == FB_BTN_MENU) {
			set_env("cosmic_skip_menu", "0");
			novalk_fastboot_soft_exit(NOVALK_FB_EXIT_MENU);
		} else {
			novalk_fastboot_soft_exit(RECOVERY_BOOT);
		}
		return;
	}

	if (idx == FB_BTN_POWEROFF) {
		struct novalk_prefs p;
		int bv_ms, bv_lvl;
		ulong t0;

		lockstore_get_prefs(&p);
		bv_ms = novalk_boot_vib_ms_eff(&p);
		bv_lvl = novalk_boot_vib_level_eff(&p);
		t0 = get_timer(0);
		nova_haptic_pulse_ex(bv_ms, bv_lvl);
		udc_stop();
		while (get_timer(t0) < (ulong)bv_ms) {
			nova_haptic_service();
			mdelay(10);
		}
	} else {
		nova_haptic_confirm();
		udc_stop();
		for (i = 0; i < 10; i++) {
			nova_haptic_service();
			mdelay(10);
		}
	}
	nova_haptic_stop();
	mdelay(300);

	/* MENU/RECOVERY handled softly at the top (no reset). */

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
	/* Physical-key selection: VOL+ / VOL- move, POWER confirms. */
	int sel = FB_BTN_MENU;
	unsigned prev_kmask = 0;
	int kmask_seeded = 0;
	/* VOL selection crossfade: 180ms, shine resumes after snapshot. */
	int trans_from = FB_BTN_MENU;
	int trans_to = FB_BTN_MENU;
	int trans_active = 0;
	ulong trans_start = 0;
	static u32 trans_last_idx;

	(void)arg;

	if (tpd_init() != 0)
		return 0;

	mtk_keypad_init();
	fb_paint_button(sel, 1);
	fb_btn_shine_snapshot(sel);

	for (;;) {
		unsigned kmask;
		unsigned kedge = 0;

		if (!g_fb_ui_active) {
			/* Parked outside fastboot (menu/boot in progress on
			 * the main thread): no key reads, no touch reads,
			 * no paints; only expire haptic pulses. */
			nova_haptic_service();
			kmask_seeded = 0;
			latched = 1;
			thread_sleep(50);
			continue;
		}
		kmask = mtk_keys_snapshot();
		nova_haptic_service();
		if (kmask_seeded)
			kedge = kmask & ~prev_kmask;
		prev_kmask = kmask;
		kmask_seeded = 1;
		if (fb_touch_blocked()) {
			/* the finger has to lift again afterwards */
			latched = 1;
			miss = 0;
			if (g_btn_shine_dirty)
				fb_btn_shine_clean();
			thread_sleep(16);
			continue;
		}
		/* Explicit all-buttons combo = menu request (matches the
		 * boot-time KEYC_PWR_VOL_BOTH -> MENU prefs action). Live
		 * mask plus a fresh PWR edge: a combo merely held across
		 * entry produces no edge (edges are seeded) and must not fire. */
		if (kmask == (KEY_BIT_PWR | KEY_BIT_VOLUP | KEY_BIT_VOLDN) &&
		    (kedge & KEY_BIT_PWR)) {
			fb_action(FB_BTN_MENU);
		} else if (kedge & KEY_BIT_PWR) {
			/* PWR acts on the crossfade target: land it first. */
			if (trans_active) {
				fb_paint_button_amt(trans_from, 0);
				fb_paint_button_amt(trans_to, 255);
				fb_btn_shine_snapshot(trans_to);
				trans_active = 0;
			}
			fb_paint_button(sel, 1);
			if (g_btn_shine_dirty)
				fb_btn_shine_clean();
			fb_action(sel);
		} else if (kedge & (KEY_BIT_VOLUP | KEY_BIT_VOLDN)) {
			int new_sel;

			/* Re-press mid-crossfade: land the old one first. */
			if (trans_active) {
				fb_paint_button_amt(trans_from, 0);
				fb_paint_button_amt(trans_to, 255);
				fb_btn_shine_snapshot(trans_to);
				trans_active = 0;
			}
			if (g_btn_shine_dirty)
				fb_btn_shine_clean();
			new_sel = (kedge & KEY_BIT_VOLUP) ?
				  (sel + FB_BTN_COUNT - 1) % FB_BTN_COUNT :
				  (sel + 1) % FB_BTN_COUNT;
			/* Invalidate like show(): shine tick stays off during
			 * the crossfade, snapshot resumes it at the target. */
			g_btn_shine_valid = 0;
			g_btn_shine_dirty = 0;
			g_btn_shine_sel = -1;
			trans_from = sel;
			trans_to = new_sel;
			sel = new_sel;
			trans_start = get_timer(0);
			trans_last_idx = gfx_frame_index();
			trans_active = 1;
			nova_haptic_tick();
		}
		/* 180ms crossfade old -> new; shine resumes after snapshot. */
		if (trans_active && gfx_frame_due(&trans_last_idx)) {
			ulong elapsed = get_timer(trans_start);

			if (elapsed >= 180) {
				fb_paint_button_amt(trans_from, 0);
				fb_paint_button_amt(trans_to, 255);
				fb_btn_shine_snapshot(trans_to);
				trans_active = 0;
			} else {
				int amt = (int)(elapsed * 255 / 180);

				fb_paint_button_amt(trans_from, 255 - amt);
				fb_paint_button_amt(trans_to, amt);
			}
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
					trans_active = 0;
					fb_paint_button(i, 1);
					fb_action(i);
					break;
				}
			}
		} else if (latched && ++miss >= 4) {
			latched = 0;
		}
		if (!trans_active)
			fb_btn_shine_tick(sel);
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
#ifdef MTK_TPD_SUPPORT
	/* Bring touch up before drawing the first frame. */
	(void)tpd_init();
#endif

	const struct nova_theme *t;
	struct novalk_prefs prefs;
	int mx = 32, cw, y, i;
	int bw, gap = 16;

	g_xfer_state = FB_XFER_IDLE;
	g_flash_plan_total = 0;
	g_xfer_multipart = 0;
	g_xfer_scale2 = 0;
	g_xfer_downloading = 0;
	g_xfer_total_parts = 0;
	g_xfer_parts_done = 0;
	g_xfer_done = 0;
	g_xfer_total = 0;
	g_xfer_t0 = 0;
	g_xfer_job_t0 = 0;
	g_xfer_job_total = 0;
	g_xfer_final_ms = 0;
	g_xfer_final_speed10 = 0;
	g_xfer_msg[0] = '\0';
	g_flash_part[0] = '\0';
	g_clock_text_ok = 0;
	g_clock_last_check = 0;
	g_clock_paints = 0;
	g_xfer_paints = 0;
	g_xfer_events = 0;
	mt65xx_backlight_on();
	lockstore_init();
	lockstore_get_prefs(&prefs);
	gfx_set_language(prefs.language);
	gfx_set_theme(prefs.theme_id);
	nova_haptic_set_enabled(prefs.haptics);
	nova_haptic_set_level(prefs.haptic_level);
	novalk_backlight_set_percent(prefs.brightness);

	/* Shadow backbuffer: multi-pass repaints (button transitions/shine)
	 * compose atomically before present instead of flashing
	 * intermediate states on the scanout FB. */
	if (gfx_init(1) != 0)
		return;

	t = gfx_theme();
	g_w = gfx_width();
	g_h = gfx_height();
	cw = g_w - 2 * mx;

	fb_info_collect();

	gfx_draw_wallpaper();
	gfx_draw_status_bar(NULL, 0);

	y = gfx_status_bar_h() + 22;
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
		gfx_glow_begin(bx + nw + lw + 14, y + 26, 1);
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
	{
		/* Diagonal shine covers the WHOLE hero card (panel + icon +
		 * title + tag), not just the text lines. */
		struct nova_rect tr = g_hero_r;
		int need = tr.w * tr.h;

		g_title_card_r = tr;
		g_title_shine_valid = 0;
		g_title_shine_dirty = 0;
		/* ponytail: card snapshot buffer grown only if a later show() needs more. */
		if (!g_title_shine_bg || need > g_title_shine_alloc) {
			free(g_title_shine_bg);
			g_title_shine_bg = (u32 *)malloc((size_t)need * 4u);
			g_title_shine_alloc = g_title_shine_bg ? need : 0;
		}
		if (g_title_shine_bg && need <= g_title_shine_alloc) {
			gfx_save_rect(tr.x, tr.y, tr.w, tr.h,
				      g_title_shine_bg);
			g_title_shine_valid = 1;
			g_title_shine_last_idx = gfx_frame_index();
		}
	}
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
	g_log_r.h = 192;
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
	/* Touch thread persists across show() re-entry: force its lazy
	 * repaint + re-snapshot of the selected button (band is gone). */
	g_btn_shine_valid = 0;
	g_btn_shine_dirty = 0;
	g_btn_shine_sel = -1;

	{
		struct nova_rect sr;

		sr.x = 0;
		sr.y = g_btn_r[0].y + 136 + 26;
		sr.w = g_w;
		sr.h = FB_SCENE_H;
		g_fb_scene_r = sr;
		g_fb_scene_ok = (g_w >= 560 && sr.y + FB_SCENE_H <= g_h);
		g_fb_scene_phase_ms = 0;
		g_fb_scene_cycle = 0;
		g_fb_scene_hit = 0;
		g_fb_scene_last_idx = gfx_frame_index();
		g_fb_coin_pop_t0 = 0;
		g_fb_coin_pop_shown = 0;
		g_fb_scene_on = novalk_cat_anim_enabled(&prefs);
		{ u16 prev = g_fb_coins; g_fb_coins = prefs.coins_total; if (prev >= NOVALK_COINS_UNLIMITED) g_fb_coins = prev; }
		g_fb_star_played = (g_fb_coins >= NOVALK_COINS_UNLIMITED);
		g_fb_coins_dirty = 0;
		g_fb_prev_cat_ok = 0;
		g_fb_prev_coins = -1;
		g_fb_prev_phase = -2;
		if (g_fb_scene_ok) {
			if (!g_fb_scene_bg)
				g_fb_scene_bg = (u32 *)malloc((size_t)sr.w * (size_t)sr.h * 4u);
			if (!g_fb_scene_bg) {
				g_fb_scene_ok = 0;
			} else {
				struct nova_rect tall = { sr.x, sr.y, sr.w, g_h - sr.y };

				fb_draw_ground_clip(&sr, &tall);
				gfx_save_rect(sr.x, sr.y, sr.w, sr.h, g_fb_scene_bg);
				if (g_fb_scene_on) {
					int catx, rise, pose;

					fb_draw_scene(0, 0, g_fb_scene_phase_ms, get_timer(0));
					fb_cat_pos(0, 0, &catx, &rise, &pose);
					g_fb_prev_cat = fb_cat_bbox(catx, rise);
					g_fb_prev_cat_ok = 1;
					g_fb_prev_coins = (int)g_fb_coins;
					g_fb_prev_phase = -1;
				}
			}
		}
	}

	gfx_present_full();
	g_ui_shown = 1;
	g_fb_ui_active = 1;

#ifdef MTK_TPD_SUPPORT
	fb_touch_start();
#endif
}

/* Easter egg: show the cat for a few seconds, then bring the UI back. */
void novalk_fastboot_ui_cat(void)
{
	int x0, y0, x, y;
	unsigned long rawlen = sizeof(cat_pix_z);

	if (!g_ui_shown)
		return;

	if (zunzip((unsigned char *)cat_pix_z, &rawlen, cat_pix,
		   (int)sizeof(cat_pix), 0) || rawlen != sizeof(cat_pix))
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
}

void novalk_fastboot_ui_cmd(const char *cmd)
{
	if (!cmd || !cmd[0])
		return;

	fb_coins_flush();

	/* Queries must be able to observe (not wipe) the flash result/plan,
	 * e.g. fastboot sends getvar:is-logical:<part> between resize and
	 * the first download. */
	if (!strncmp(cmd, "oem cosmic-info", 15) ||
	    !strncmp(cmd, "oem novalk-info", 15) ||
	    !strncmp(cmd, "oem rtc-info", 12) ||
	    !strncmp(cmd, "getvar:", 7))
		return;

	if (g_ui_shown) {
		if (g_xfer_state == FB_XFER_ACTIVE && g_xfer_multipart &&
		    (!strncmp(cmd, "download:", 9) || !strncmp(cmd, "flash:", 6)))
			return;
		if (g_flash_plan_total) {
			if (!strncmp(cmd, "download:", 9))
				return;
			g_flash_plan_total = 0;
		}
	}

	fb_log_add(cmd);
	g_xfer_state = FB_XFER_IDLE;
	g_xfer_multipart = 0;
	g_xfer_scale2 = 0;
	g_xfer_downloading = 0;
	g_xfer_total_parts = 0;
	g_xfer_parts_done = 0;

	if (!g_ui_shown)
		return;

	fb_paint_console();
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
	fb_title_shine_tick();
	if (g_busy) {
		gfx_present();
		return;
	}
	fb_scene_tick(now);
	if (!g_fb_star_played && g_fb_coins >= NOVALK_COINS_UNLIMITED) {
		g_fb_star_played = 1;
		fb_star_powerup_vibrate();
	}
	gfx_glow_tick();
	if (g_clock_last_check &&
	    (unsigned long)(now - g_clock_last_check) < 400u) {
		gfx_present();
		return;
	}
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
	    strcmp(clk, g_clock_text) == 0) {
		gfx_present();
		return;
	}

	snprintf(g_clock_text, sizeof(g_clock_text), "%s", clk);
	g_clock_prefs_id = prefs_id;
	g_clock_text_ok = 1;

	gfx_draw_status_bar(NULL, 0);
	gfx_present();
	g_clock_paints++;

	/* Single presenter: the touch thread paints into the shadow only;
	 * presents happen here on the fastboot handler thread. The early
	 * returns above flush the same way (empty band early-outs). */
	gfx_present();
}

unsigned novalk_fastboot_ui_clock_paints(void)
{
	return g_clock_paints;
}

const char *novalk_fastboot_ui_clock_last(void)
{
	return g_clock_text_ok ? g_clock_text : "-";
}

void novalk_fastboot_ui_flash_plan(u64 total, const char *name)
{
	if (!g_ui_shown || !total)
		return;
	g_flash_plan_total = total;
	if (name)
		snprintf(g_flash_part, sizeof(g_flash_part), "%s", name);
	else
		g_flash_part[0] = '\0';
}

void novalk_fastboot_ui_transfer_begin(u64 total)
{
	char mb[24], line[44];
	u64 plan;
	ulong now;

	if (!g_ui_shown)
		return;

	now = get_timer(0);

	/* Next download of the same split image: per-piece transfer screen. */
	if (g_xfer_state == FB_XFER_ACTIVE && g_xfer_multipart) {
		g_xfer_downloading = 1;
		g_xfer_scale2 = 0;
		g_xfer_done = 0;
		g_xfer_total = total;
		g_xfer_t0 = now;
		g_xfer_last_idx = 0;
		g_xfer_final_ms = 0;
		g_xfer_final_speed10 = 0;
		g_xfer_msg[0] = '\0';

		fb_paint_console_live();
		gfx_present();
		g_xfer_paints++;
		return;
	}

	if (g_flash_plan_total) {
		plan = g_flash_plan_total;
		g_flash_plan_total = 0;
		g_xfer_multipart = 1;
		g_xfer_scale2 = 0;
		g_xfer_downloading = 1;
		g_xfer_state = FB_XFER_ACTIVE;
		g_xfer_done = 0;
		g_xfer_total = total;
		g_xfer_job_total = plan;
		g_xfer_job_t0 = now;
		g_xfer_total_parts = 1;
		if (total && plan > total)
			g_xfer_total_parts =
				(int)((plan + total - 1ULL) / total);
		if (g_xfer_total_parts < 1)
			g_xfer_total_parts = 1;
		if (g_xfer_total_parts > 999)
			g_xfer_total_parts = 999;
		g_xfer_parts_done = 0;
		g_xfer_t0 = now;
		g_xfer_last_idx = 0;
		g_xfer_final_ms = 0;
		g_xfer_final_speed10 = 0;
		g_xfer_msg[0] = '\0';

		fb_fmt_mb(mb, sizeof(mb), plan);
		snprintf(line, sizeof(line), "Flashing %s", mb);
		fb_log_add(line);
		g_xfer_events++;

		fb_paint_console();
		gfx_present();
		g_xfer_paints++;
		return;
	}

	g_xfer_multipart = 0;
	g_xfer_scale2 = 0;
	g_xfer_downloading = 1;
	g_xfer_total_parts = 0;
	g_xfer_parts_done = 0;
	g_xfer_state = FB_XFER_ACTIVE;
	g_xfer_done = 0;
	g_xfer_total = total;
	g_xfer_t0 = now;
	g_xfer_job_t0 = now;
	g_xfer_job_total = total;
	g_xfer_last_idx = 0;
	g_xfer_final_ms = 0;
	g_xfer_final_speed10 = 0;
	g_xfer_msg[0] = '\0';

	fb_fmt_mb(mb, sizeof(mb), fb_shown_bytes(total));
	snprintf(line, sizeof(line), "Transferring %s", mb);
	fb_log_add(line);
	g_xfer_events++;

	fb_paint_console();
	gfx_present();
	g_xfer_paints++;
}

static int fb_xfer_can_paint(void)
{
	return gfx_frame_due(&g_xfer_last_idx);
}

void novalk_fastboot_ui_transfer_advance(u64 bytes)
{
	if (!g_ui_shown || g_xfer_state != FB_XFER_ACTIVE)
		return;
	/* During the piece write the sparse/end-of-transfer screen stays up. */
	if (g_xfer_multipart && !g_xfer_downloading)
		return;

	if (bytes) {
		g_xfer_done += bytes;
		if (g_xfer_total && g_xfer_done > g_xfer_total)
			g_xfer_done = g_xfer_total;
	}

	if (!fb_xfer_can_paint())
		return;

	fb_paint_console_live();
	gfx_present();
	g_xfer_paints++;
}

void novalk_fastboot_ui_transfer_update(u64 done, u64 total)
{
	if (!g_ui_shown || g_xfer_state != FB_XFER_ACTIVE || g_xfer_multipart)
		return;

	if (total)
		g_xfer_total = total;
	if (g_xfer_total && done > g_xfer_total)
		done = g_xfer_total;
	g_xfer_done = done;

	if (!fb_xfer_can_paint())
		return;

	fb_paint_console_live();
	gfx_present();
	g_xfer_paints++;
}

static void fb_finish_transfer(int ok, const char *msg)
{
	char mb[24], line[44];
	ulong now, t0;
	unsigned elapsed;
	u64 shown_done;

	if (g_xfer_multipart) {
		t0 = g_xfer_job_t0;
		shown_done = ok ? g_xfer_job_total : g_xfer_done;
	} else {
		if (ok)
			g_xfer_done = g_xfer_total;
		t0 = g_xfer_t0;
		shown_done = g_xfer_done;
	}

	now = get_timer(0);
	elapsed = (unsigned)(now - t0);
	shown_done = fb_shown_bytes(shown_done);
	g_xfer_final_ms = elapsed;
	g_xfer_final_speed10 = fb_calc_speed10(shown_done, elapsed);
	g_xfer_msg[0] = '\0';
	if (msg && msg[0])
		fb_copy_str(g_xfer_msg, (int)sizeof(g_xfer_msg),
			    msg, (int)strlen(msg));
	g_xfer_state = ok ? FB_XFER_DONE : FB_XFER_FAILED;

	fb_fmt_mb(mb, sizeof(mb), shown_done);
	if (g_xfer_multipart)
		snprintf(line, sizeof(line),
			 ok ? "All Finished %s" : "Flash failed %s", mb);
	else
		snprintf(line, sizeof(line),
			 ok ? "Transfer complete %s" : "Transfer failed %s", mb);
	fb_log_add(line);
	g_xfer_events++;

	fb_paint_console();
	gfx_present();
	g_xfer_paints++;
}

void novalk_fastboot_ui_transfer_end(int ok, const char *msg)
{
	if (!g_ui_shown || g_xfer_state != FB_XFER_ACTIVE)
		return;
	if (g_xfer_multipart && ok) {
		if (g_xfer_total_parts > 0 &&
		    g_xfer_parts_done < g_xfer_total_parts)
			g_xfer_parts_done++;
		g_xfer_done = g_xfer_total;
		g_xfer_downloading = 0;
		fb_paint_console_live();
		gfx_present();
		g_xfer_paints++;
		return;
	}
	fb_finish_transfer(ok, msg);
}

void novalk_fastboot_ui_flash_finish(void)
{
	if (!g_ui_shown || g_xfer_state != FB_XFER_ACTIVE ||
	    !g_xfer_multipart)
		return;

	/* Pieces were counted when each download completed; this call runs
	 * after the flash write of the piece, so the last one ends the job. */
	if (g_xfer_total_parts && g_xfer_parts_done >= g_xfer_total_parts) {
		fb_finish_transfer(1, "");
		return;
	}

	fb_paint_console_live();
	gfx_present();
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
