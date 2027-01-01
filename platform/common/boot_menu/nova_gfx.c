#include <stdlib.h>
#include <string.h>
#include <printf.h>
#include <video.h>
#include <platform/mt_typedefs.h>
#include <platform/boot_mode.h>
#include <platform/mt_gpt.h>
#include <platform/mt_rtc.h>
#include <platform/timer.h>
#include "lock_store.h"
#include "nova_gfx.h"

extern int get_bat_volt(int times);
extern int primary_display_get_vsync_interval(void);
extern kal_bool pmic_chrdet_status(void);

static const struct nova_theme g_themes[NOVALK_THEME_COUNT] = {
	{
		"NEBULA BLUE",
		0x070C17, 0x0E1629, 0x0A1120,
		0x131D32, 0x1A2844, 0x0E364D,
		0x223352, 0x35507A,
		0x2ED3FF, 0x126B8A, 0x0D4D6B,
		0xF2F7FF, 0x8CA4C4,
		0x3CE08A, 0xFFB84D, 0xFF5A6E
	},
	{
		"AURORA GREEN",
		0x06120F, 0x0C201A, 0x081612,
		0x10251F, 0x18362D, 0x0F4232,
		0x1F4439, 0x2F6655,
		0x34E596, 0x157A4F, 0x0E5236,
		0xF0FFF8, 0x88B8A4,
		0x4DE89E, 0xFFC257, 0xFF5E72
	},
	{
		"SOLAR FLARE",
		0x130D08, 0x20150D, 0x17100A,
		0x261B12, 0x342519, 0x452D14,
		0x4A3422, 0x6E4D31,
		0xFFB547, 0x9E6414, 0x6B420D,
		0xFFF8F0, 0xC4A78A,
		0x4DE08A, 0xFFD166, 0xFF5A6E
	},
	{
		"CRIMSON NEBULA",
		0x14080D, 0x210E17, 0x180A10,
		0x28131E, 0x361B29, 0x4A182B,
		0x4C2436, 0x70344F,
		0xFF5478, 0x99203B, 0x691428,
		0xFFF2F6, 0xC494A4,
		0x44E08C, 0xFFBD59, 0xFF4763
	},
	{
		"QUANTUM VIOLET",
		0x0B0817, 0x16102B, 0x0E0A1D,
		0x1C1536, 0x261E47, 0x31205C,
		0x352B5C, 0x52428A,
		0xB27CFF, 0x6638B5, 0x472485,
		0xF6F2FF, 0xA698C7,
		0x44E096, 0xFFC057, 0xFF5E7E
	},
	{
		"ASTRO BLACK",
		0x1B1C20, 0x0E0F12, 0x141519,
		0x22242B, 0x2C2F38, 0x2A3548,
		0x343842, 0x55617A,
		0x7E93B3, 0x46586E, 0x2C3A4F,
		0xF4F6F8, 0x9AA3B2,
		0x3CE08A, 0xFFB84D, 0xFF5A6E
	},
	{
		"CRYSTAL BLUE",
		0x14324A, 0x0C2233, 0x102B3F,
		0x1C4258, 0x26536F, 0x4A89B8,
		0x2E5A78, 0x4A7FA6,
		0xA8D4F0, 0x2C5A7A, 0x2E6EA8,
		0xF2F8FF, 0x9FC0D8,
		0x3CE08A, 0xFFB84D, 0xFF5A6E
	}
};

static const s16 g_sin60[60] = {
	    0,   107,   213,   316,   416,   512,   602,   685,   761,   828,
	  887,   935,   974,  1002,  1018,  1024,  1018,  1002,   974,   935,
	  887,   828,   761,   685,   602,   512,   416,   316,   213,   107,
	    0,  -107,  -213,  -316,  -416,  -512,  -602,  -685,  -761,  -828,
	 -887,  -935,  -974, -1002, -1018, -1024, -1018, -1002,  -974,  -935,
	 -887,  -828,  -761,  -685,  -602,  -512,  -416,  -316,  -213,  -107
};

static int g_theme_id;
static int g_w, g_h;
static u32 *g_shadow;
static u32 *g_fb;
static unsigned int g_fb_stride;
static unsigned int g_bpp;
static int g_dirty_y0, g_dirty_y1;
static int g_init_depth;
static int g_clip_y0, g_clip_y1;
static int g_direct;

static u32 isqrt32(u32 n)
{
	u32 x = n;
	u32 y = (x + 1u) >> 1;

	if (n <= 1u)
		return n;

	while (y < x) {
		x = y;
		y = (x + n / x) >> 1;
	}
	return x;
}

int gfx_sin60(int idx)
{
	idx %= 60;
	if (idx < 0)
		idx += 60;
	return g_sin60[idx];
}

int gfx_cos60(int idx)
{
	return gfx_sin60(idx + 15);
}

int nova_inside(const struct nova_rect *r, int x, int y)
{
	return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

int gfx_init(int use_backbuffer)
{
	g_w = video_screen_width();
	g_h = video_screen_height();
	g_fb = (u32 *)video_fb_addr();
	g_bpp = video_fb_bpp();
	g_fb_stride = video_fb_pitch() / 4u;

	if (g_w <= 0 || g_h <= 0 || !g_fb)
		return -1;

	g_init_depth++;
	if (use_backbuffer && !g_shadow && g_bpp == 4u) {
		g_shadow = (u32 *)malloc((size_t)g_w * (size_t)g_h * 4u);
		if (g_shadow)
			memset(g_shadow, 0, (size_t)g_w * (size_t)g_h * 4u);
	}

	g_dirty_y0 = g_h;
	g_dirty_y1 = 0;
	g_clip_y0 = 0;
	g_clip_y1 = g_h;
	g_direct = 0;
	return 0;
}

void gfx_shutdown(void)
{
	if (g_init_depth > 0)
		g_init_depth--;
	if (g_init_depth == 0 && g_shadow) {
		free(g_shadow);
		g_shadow = NULL;
	}
}

int gfx_width(void)
{
	return g_w;
}

int gfx_height(void)
{
	return g_h;
}

const struct nova_theme *gfx_theme(void)
{
	return &g_themes[g_theme_id];
}

const struct nova_theme *gfx_theme_by_id(int id)
{
	if (id < 0 || id >= NOVALK_THEME_COUNT)
		id = 0;
	return &g_themes[id];
}

void gfx_set_theme(int id)
{
	if (id < 0 || id >= NOVALK_THEME_COUNT)
		id = 0;
	g_theme_id = id;
}

int gfx_get_theme_id(void)
{
	return g_theme_id;
}

void gfx_mark_dirty(int y0, int y1)
{
	if (y0 < 0)
		y0 = 0;
	if (y1 > g_h)
		y1 = g_h;
	if (y0 >= y1)
		return;
	if (y0 < g_dirty_y0)
		g_dirty_y0 = y0;
	if (y1 > g_dirty_y1)
		g_dirty_y1 = y1;
}

void gfx_set_direct(int on)
{
	g_direct = on ? 1 : 0;
}

void gfx_sync_shadow(void)
{
	int y;

	if (!g_shadow || !g_fb || g_bpp != 4u || g_w <= 0 || g_h <= 0)
		return;
	if (g_fb_stride == (unsigned int)g_w) {
		memcpy(g_shadow, g_fb, (size_t)g_w * (size_t)g_h * 4u);
	} else {
		for (y = 0; y < g_h; y++)
			memcpy(g_shadow + (size_t)y * (size_t)g_w,
			       g_fb + (size_t)y * (size_t)g_fb_stride,
			       (size_t)g_w * 4u);
	}
}

static inline u32 *gfx_row_ptr(int y)
{
	if (g_shadow && !g_direct)
		return g_shadow + (size_t)y * (size_t)g_w;
	return g_fb + (size_t)y * (size_t)g_fb_stride;
}

void gfx_set_clip_y(int y0, int y1)
{
	if (y0 < 0)
		y0 = 0;
	if (y1 > g_h)
		y1 = g_h;
	if (y0 > y1)
		y0 = y1;
	g_clip_y0 = y0;
	g_clip_y1 = y1;
}

void gfx_save_rect(int x, int y, int w, int h, u32 *buf)
{
	int x0 = x, x1 = x + w;
	int y0 = y, y1 = y + h;
	int row;

	if (!buf || w <= 0 || h <= 0)
		return;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > g_w) x1 = g_w;
	if (y1 > g_h) y1 = g_h;
	for (row = y0; row < y1; row++)
		memcpy(buf + (size_t)(row - y) * (size_t)w + (size_t)(x0 - x),
		       gfx_row_ptr(row) + x0, (size_t)(x1 - x0) * 4u);
}

void gfx_restore_rect(int x, int y, int w, int h, const u32 *buf)
{
	int x0 = x, x1 = x + w;
	int y0 = y, y1 = y + h;
	int row;

	if (!buf || w <= 0 || h <= 0)
		return;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > g_w) x1 = g_w;
	if (y1 > g_h) y1 = g_h;
	if (x0 >= x1 || y0 >= y1)
		return;
	for (row = y0; row < y1; row++)
		memcpy(gfx_row_ptr(row) + x0,
		       buf + (size_t)(row - y) * (size_t)w + (size_t)(x0 - x),
		       (size_t)(x1 - x0) * 4u);
	gfx_mark_dirty(y0, y1);
}

void gfx_restore_rect_stride(int x, int y, int w, int h, const u32 *buf, int stride)
{
	int x0 = x, x1 = x + w;
	int y0 = y, y1 = y + h;
	int row;

	if (!buf || w <= 0 || h <= 0 || stride < w)
		return;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > g_w) x1 = g_w;
	if (y1 > g_h) y1 = g_h;
	if (x0 >= x1 || y0 >= y1)
		return;
	buf += (size_t)(y0 - y) * (size_t)stride + (size_t)(x0 - x);
	for (row = y0; row < y1; row++) {
		memcpy(gfx_row_ptr(row) + x0, buf, (size_t)(x1 - x0) * 4u);
		buf += stride;
	}
	gfx_mark_dirty(y0, y1);
}

/* Shared frame clock: measured once from the panel vsync (centi-Hz). */
static u32 g_fperiod_us;
static u32 g_fperiod_ms;
static unsigned g_stat_presents;
static unsigned g_stat_vsync_waits;
static unsigned g_stat_vsync_timeouts;
static unsigned g_stat_max_present_ms;

u32 gfx_frame_period_ms(void)
{
	int fps_centi;

	if (!g_fperiod_us) {
		fps_centi = primary_display_get_vsync_interval();
		if (fps_centi >= 5000 && fps_centi <= 20000)
			g_fperiod_us = (u32)(100000000 / fps_centi);
		else
			g_fperiod_us = 11000u;
		g_fperiod_ms = g_fperiod_us / 1000u;
	}
	return g_fperiod_ms;
}

u32 gfx_frame_index(void)
{
	(void)gfx_frame_period_ms();
	return (u32)(((u64)get_timer(0) * 1000u) / g_fperiod_us);
}

int gfx_frame_due(u32 *last_idx)
{
	u32 idx = gfx_frame_index();

	if (idx != *last_idx) {
		*last_idx = idx;
		return 1;
	}
	return 0;
}

unsigned gfx_present_count(void)
{
	return g_stat_presents;
}

unsigned gfx_vsync_waits(void)
{
	return g_stat_vsync_waits;
}

unsigned gfx_vsync_timeouts(void)
{
	return g_stat_vsync_timeouts;
}

unsigned gfx_max_present_ms(void)
{
	return g_stat_max_present_ms;
}

void gfx_present(void)
{
	int y0, y1;
	unsigned long t0;
	unsigned dt;

	if (g_w <= 0 || g_h <= 0 || !g_fb)
		return;
	if (g_dirty_y0 >= g_dirty_y1)
		return;

	t0 = get_timer(0);
	y0 = g_dirty_y0;
	y1 = g_dirty_y1;
	g_dirty_y0 = g_h;
	g_dirty_y1 = 0;

	if (g_shadow && g_bpp == 4u && !g_direct) {
		/* No RDMA wait in present: its timeout dumps DDP regs in the fastboot thread and hangs fetch. */
		if (g_fb_stride == (unsigned int)g_w) {
			memcpy(g_fb + (size_t)y0 * (size_t)g_w,
			       g_shadow + (size_t)y0 * (size_t)g_w,
			       (size_t)(y1 - y0) * (size_t)g_w * 4u);
		} else {
			int y;
			for (y = y0; y < y1; y++)
				memcpy(g_fb + (size_t)y * (size_t)g_fb_stride,
				       g_shadow + (size_t)y * (size_t)g_w,
				       (size_t)g_w * 4u);
		}
	}

	video_flush_region(y0, y1 - y0);
	g_stat_presents++;
	dt = (unsigned)get_timer(t0);
	if (dt > g_stat_max_present_ms)
		g_stat_max_present_ms = dt;
}

void gfx_present_full(void)
{
	gfx_mark_dirty(0, g_h);
	gfx_present();
}

void gfx_transition_slide(int dir)
{
	int step, y;

	if (!g_shadow || !g_fb || g_bpp != 4u || g_w <= 0 || g_h <= 0) {
		gfx_present_full();
		return;
	}

	for (step = 1; step <= 5; step++) {
		int rem = 6 - step;
		int frac_inv = (rem * rem * g_w) / 36;

		if (dir >= 0) {
			int x0 = frac_inv;
			int copy_w = g_w - x0;

			for (y = 0; y < g_h; y++) {
				u32 *dst = g_fb + (size_t)y * (size_t)g_fb_stride;
				u32 *src = g_shadow + (size_t)y * (size_t)g_w;

				if (copy_w > 0)
					memcpy(dst + x0, src, (size_t)copy_w * 4u);
				if (x0 >= 4) {
					dst[x0 - 1] = gfx_blend_color(dst[x0 - 1], 0x000000, 150);
					dst[x0 - 2] = gfx_blend_color(dst[x0 - 2], 0x000000, 95);
					dst[x0 - 3] = gfx_blend_color(dst[x0 - 3], 0x000000, 45);
				}
			}
		} else {
			int vis_w = g_w - frac_inv;
			int src_off = g_w - vis_w;

			for (y = 0; y < g_h; y++) {
				u32 *dst = g_fb + (size_t)y * (size_t)g_fb_stride;
				u32 *src = g_shadow + (size_t)y * (size_t)g_w;

				if (vis_w > 0)
					memcpy(dst, src + src_off, (size_t)vis_w * 4u);
				if (vis_w + 3 < g_w) {
					dst[vis_w] = gfx_blend_color(dst[vis_w], 0x000000, 150);
					dst[vis_w + 1] = gfx_blend_color(dst[vis_w + 1], 0x000000, 95);
					dst[vis_w + 2] = gfx_blend_color(dst[vis_w + 2], 0x000000, 45);
				}
			}
		}
		video_flush_region(0, g_h);
		mdelay(8);
	}

	gfx_present_full();
}

u32 gfx_blend_color(u32 dst, u32 src, u8 alpha)
{
	u32 a, ia, rb, g;

	if (alpha == 255u)
		return 0xFF000000u | (src & 0x00FFFFFFu);
	if (alpha == 0u)
		return 0xFF000000u | (dst & 0x00FFFFFFu);

	a = (u32)alpha + ((u32)alpha >> 7);
	ia = 256u - a;
	rb = (((src & 0x00FF00FFu) * a + (dst & 0x00FF00FFu) * ia + 0x00800080u) >> 8) & 0x00FF00FFu;
	g = (((src & 0x0000FF00u) * a + (dst & 0x0000FF00u) * ia + 0x00008000u) >> 8) & 0x0000FF00u;
	return 0xFF000000u | rb | g;
}

u32 gfx_lerp_color(u32 a, u32 b, int num, int den)
{
	int ar, ag, ab, br, bg, bb;
	int r, g, bl;

	if (den <= 0 || num <= 0)
		return a & 0x00FFFFFFu;
	if (num >= den)
		return b & 0x00FFFFFFu;

	ar = (int)((a >> 16) & 0xFFu);
	ag = (int)((a >> 8) & 0xFFu);
	ab = (int)(a & 0xFFu);
	br = (int)((b >> 16) & 0xFFu);
	bg = (int)((b >> 8) & 0xFFu);
	bb = (int)(b & 0xFFu);

	r = ar + ((br - ar) * num) / den;
	g = ag + ((bg - ag) * num) / den;
	bl = ab + ((bb - ab) * num) / den;

	return ((u32)r << 16) | ((u32)g << 8) | (u32)bl;
}

static inline void fill_span32(u32 *p, int n, u32 c32)
{
	while (n >= 4) {
		p[0] = c32;
		p[1] = c32;
		p[2] = c32;
		p[3] = c32;
		p += 4;
		n -= 4;
	}
	while (n-- > 0)
		*p++ = c32;
}

static inline void blend_span32(u32 *p, int n, u32 src, u8 alpha)
{
	int i;

	if (alpha == 255u) {
		fill_span32(p, n, 0xFF000000u | (src & 0x00FFFFFFu));
		return;
	}
	if (alpha == 0u)
		return;

	for (i = 0; i < n; i++)
		p[i] = gfx_blend_color(p[i], src, alpha);
}

void gfx_put_pixel(int x, int y, u32 color)
{
	if (x < 0 || y < 0 || x >= g_w || y >= g_h || g_bpp != 4u)
		return;
	gfx_row_ptr(y)[x] = 0xFF000000u | (color & 0x00FFFFFFu);
	gfx_mark_dirty(y, y + 1);
}

void gfx_blend_pixel(int x, int y, u32 color, u8 alpha)
{
	u32 *row;

	if (x < 0 || y < 0 || x >= g_w || y >= g_h || g_bpp != 4u || alpha == 0u)
		return;
	row = gfx_row_ptr(y);
	row[x] = gfx_blend_color(row[x], color, alpha);
	gfx_mark_dirty(y, y + 1);
}

void gfx_fill_rect(int x, int y, int w, int h, u32 color)
{
	int row;
	u32 c32;

	if (w <= 0 || h <= 0)
		return;
	if (g_bpp != 4u) {
		video_fill_rect(color, x, y, w, h);
		gfx_mark_dirty(y, y + h);
		return;
	}

	if (x < 0) {
		w += x;
		x = 0;
	}
	if (y < 0) {
		h += y;
		y = 0;
	}
	if (x >= g_w || y >= g_h)
		return;
	if (x + w > g_w)
		w = g_w - x;
	if (y + h > g_h)
		h = g_h - y;
	if (w <= 0 || h <= 0)
		return;

	c32 = 0xFF000000u | (color & 0x00FFFFFFu);
	for (row = 0; row < h; row++)
		fill_span32(gfx_row_ptr(y + row) + x, w, c32);

	gfx_mark_dirty(y, y + h);
}

void gfx_fill_rect_alpha(int x, int y, int w, int h, u32 color, u8 alpha)
{
	int row;

	if (w <= 0 || h <= 0 || alpha == 0u)
		return;
	if (alpha == 255u || g_bpp != 4u) {
		gfx_fill_rect(x, y, w, h, color);
		return;
	}

	if (x < 0) {
		w += x;
		x = 0;
	}
	if (y < 0) {
		h += y;
		y = 0;
	}
	if (x >= g_w || y >= g_h)
		return;
	if (x + w > g_w)
		w = g_w - x;
	if (y + h > g_h)
		h = g_h - y;
	if (w <= 0 || h <= 0)
		return;

	for (row = 0; row < h; row++)
		blend_span32(gfx_row_ptr(y + row) + x, w, color, alpha);

	gfx_mark_dirty(y, y + h);
}

void gfx_fill_vgrad(int x, int y, int w, int h, u32 c_top, u32 c_bot)
{
	int row, y0, y1, x0, x1, span;

	if (w <= 0 || h <= 0)
		return;
	if (g_bpp != 4u) {
		video_fill_rect(c_top, x, y, w, h);
		gfx_mark_dirty(y, y + h);
		return;
	}

	x0 = x < 0 ? 0 : x;
	x1 = x + w > g_w ? g_w : x + w;
	y0 = y < 0 ? 0 : y;
	y1 = y + h > g_h ? g_h : y + h;
	span = x1 - x0;
	if (span <= 0 || y0 >= y1)
		return;

	for (row = y0; row < y1; row++) {
		u32 c = gfx_lerp_color(c_top, c_bot, row - y, h > 1 ? h - 1 : 1);
		fill_span32(gfx_row_ptr(row) + x0, span, 0xFF000000u | c);
	}

	gfx_mark_dirty(y0, y1);
}

void gfx_fill_hgrad(int x, int y, int w, int h, u32 c_left, u32 c_right)
{
	int row, col, x0, x1, y0, y1;

	if (w <= 0 || h <= 0)
		return;
	if (g_bpp != 4u) {
		video_fill_rect(c_left, x, y, w, h);
		gfx_mark_dirty(y, y + h);
		return;
	}

	x0 = x < 0 ? 0 : x;
	x1 = x + w > g_w ? g_w : x + w;
	y0 = y < 0 ? 0 : y;
	y1 = y + h > g_h ? g_h : y + h;
	if (x0 >= x1 || y0 >= y1)
		return;

	for (col = x0; col < x1; col++) {
		u32 c32 = 0xFF000000u | gfx_lerp_color(c_left, c_right, col - x, w > 1 ? w - 1 : 1);
		for (row = y0; row < y1; row++)
			gfx_row_ptr(row)[col] = c32;
	}

	gfx_mark_dirty(y0, y1);
}

void gfx_clear_bg(void)
{
	const struct nova_theme *t = gfx_theme();

	gfx_fill_vgrad(0, 0, g_w, g_h, t->bg_top, t->bg_bot);
}

struct wp_palette {
	u32 top;
	u32 mid;
	u32 bot;
	u32 orb1;
	u32 orb2;
	u32 orb3;
	u32 star;
	u32 planet;
	u32 planet_hi;
	u32 ring;
};

static const struct wp_palette g_wallpapers[NOVALK_THEME_COUNT] = {
	{ 0x060B22, 0x101A42, 0x070F2B, 0x2E8BFF, 0x8B5CF6, 0x22D3EE, 0xDCEBFF, 0x232A6B, 0x5B6BD8, 0x8FA8FF },
	{ 0x041A17, 0x0B2F28, 0x05141F, 0x10B981, 0x06B6D4, 0x84CC16, 0xDCFFF2, 0x14443B, 0x3BB39A, 0x9AF5D0 },
	{ 0x1B0D18, 0x321828, 0x120B1F, 0xF97316, 0xEC4899, 0xFACC15, 0xFFF1DC, 0x5A2418, 0xC96A3A, 0xFFD08A },
	{ 0x1A0817, 0x30102A, 0x110A1E, 0xF43F5E, 0xA855F7, 0xFB923C, 0xFFE4EC, 0x4A1233, 0xB84672, 0xFF9AB8 },
	{ 0x0B0824, 0x1B1248, 0x091333, 0x8B5CF6, 0x3B82F6, 0xEC4899, 0xEFE8FF, 0x2B1F6B, 0x7A62D8, 0xC4B2FF },
	{ 0x14151A, 0x1B1C20, 0x0C0D10, 0x5A6B82, 0x3A4152, 0x7E93B3, 0xE8EEF6, 0x23262E, 0x4A5262, 0x93A7C4 },
	{ 0x0E2C42, 0x17456B, 0x0A1E30, 0x4A89B8, 0x7FB2D9, 0x2E6EA8, 0xEAF6FF, 0x1D4A6B, 0x4A89B8, 0xA8D4F0 }
};

static u32 wp_hash(u32 x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

static void draw_soft_orb(int cx, int cy, int rad, u32 col, int max_a)
{
	int x0, x1, y0, y1, y, x;
	u32 r2;

	if (g_bpp != 4u || rad <= 0)
		return;

	x0 = cx - rad;
	x1 = cx + rad;
	y0 = cy - rad;
	y1 = cy + rad;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > g_w) x1 = g_w;
	if (y1 > g_h) y1 = g_h;
	if (x0 >= x1 || y0 >= y1)
		return;

	r2 = (u32)rad * (u32)rad;
	for (y = y0; y < y1; y++) {
		int dy = y - cy;
		u32 dy2 = (u32)(dy * dy);
		u32 *dst = gfx_row_ptr(y);

		for (x = x0; x < x1; x++) {
			int dx = x - cx;
			u32 d2 = (u32)(dx * dx) + dy2;

			if (d2 < r2) {
				u32 rem = r2 - d2;
				u32 t = (rem * 255u) / r2;
				u32 q = (t * t) >> 8;
				u8 a = (u8)((q * (u32)max_a) >> 8);
				if (a > 0u)
					dst[x] = gfx_blend_color(dst[x], col, a);
			}
		}
	}
	gfx_mark_dirty(y0, y1);
}

static u32 *g_glow_bg;
static int g_glow_cx, g_glow_cy, g_glow_star, g_glow_dirty;
static unsigned long g_glow_last;
static u32 g_glow_last_idx;

static void draw_glow(int cx, int cy, unsigned long now, int star)
{
	const struct nova_theme *t = gfx_theme();
	int s = gfx_sin60((int)((now / 20ul) % 60ul));
	int p = (s + 1024) / 2;

	draw_soft_orb(cx, cy, 20 + p * 6 / 1024, t->accent_glow, 30 + p * 70 / 1024);
	draw_soft_orb(cx, cy, 12 + p * 4 / 1024, t->accent, 60 + p * 110 / 1024);
	if (star)
		gfx_draw_star_accent(cx, cy, 14, t->accent);
	else
		gfx_fill_circle(cx, cy, 6, 0xFFFFFF);
}

void gfx_glow_begin(int cx, int cy, int star)
{
	if (!g_glow_bg)
		g_glow_bg = (u32 *)malloc((size_t)GLOW_BOX * (size_t)GLOW_BOX * 4u);
	g_glow_cx = cx;
	g_glow_cy = cy;
	g_glow_star = star;
	g_glow_last = 0;
	g_glow_dirty = 0;
	gfx_save_rect(cx - GLOW_BOX / 2, cy - GLOW_BOX / 2, GLOW_BOX, GLOW_BOX, g_glow_bg);
}

void gfx_glow_tick(void)
{
	struct novalk_prefs prefs;

	if (!g_glow_bg || g_direct)
		return;
	lockstore_get_prefs(&prefs);
	if (!novalk_glow_enabled(&prefs)) {
		if (g_glow_dirty) {
			gfx_restore_rect(g_glow_cx - GLOW_BOX / 2, g_glow_cy - GLOW_BOX / 2,
					 GLOW_BOX, GLOW_BOX, g_glow_bg);
			gfx_present();
			g_glow_dirty = 0;
		}
		return;
	}
	if (!gfx_frame_due(&g_glow_last_idx))
		return;
	g_glow_last = get_timer(0);
	gfx_restore_rect(g_glow_cx - GLOW_BOX / 2, g_glow_cy - GLOW_BOX / 2,
			 GLOW_BOX, GLOW_BOX, g_glow_bg);
	draw_glow(g_glow_cx, g_glow_cy, g_glow_last, g_glow_star);
	g_glow_dirty = 1;
	gfx_present();
}

static void draw_star_field(const struct wp_palette *wp, int count)
{
	int i;
	u32 seed = (u32)g_theme_id * 977u + 0x9E3779B9u;

	if (g_bpp != 4u)
		return;

	for (i = 0; i < count; i++) {
		u32 h = wp_hash(seed + (u32)i * 2654435761u);
		u32 h2 = wp_hash(h ^ 0xA5A5A5A5u);
		int x = (int)(h % (u32)g_w);
		int y = (int)((h >> 12) % (u32)((g_h * 76) / 100));
		int kind = (int)(h2 & 0x0Fu);
		u8 a = (u8)(80 + ((h2 >> 4) & 0x9Fu));

		if (kind == 0) {
			/* bright twinkling four-point star */
			gfx_fill_circle(x, y, 2, wp->star);
			gfx_blend_pixel(x + 3, y, wp->star, 160);
			gfx_blend_pixel(x - 3, y, wp->star, 160);
			gfx_blend_pixel(x, y + 3, wp->star, 160);
			gfx_blend_pixel(x, y - 3, wp->star, 160);
		} else if (kind == 1) {
			gfx_fill_circle(x, y, 1, wp->star);
		} else {
			gfx_blend_pixel(x, y, wp->star, a);
		}
	}
}

static void draw_ring_arc(int cx, int cy, int rx, int ry, u32 col, int front, u8 alpha)
{
	int x;
	u32 rx2 = (u32)rx * (u32)rx;

	if (g_bpp != 4u || rx <= 0 || ry <= 0)
		return;

	for (x = -rx; x <= rx; x++) {
		u32 rem = rx2 - (u32)(x * x);
		u32 ratio = (rem * 1024u) / rx2;
		int y_out = (int)(((u32)ry * (u32)isqrt32(ratio * 1024u)) >> 10);
		int y_in = (y_out * 88) / 100;
		int y;

		if (y_out <= 0)
			continue;

		if (front) {
			for (y = y_in; y <= y_out; y++) {
				u8 a = (y > y_in + (y_out - y_in) / 2) ? alpha
								      : (u8)(alpha / 2);
				gfx_blend_pixel(cx + x, cy + y, col, a);
			}
		} else {
			for (y = -y_out; y <= -y_in; y++) {
				u8 a = (y < -y_in - (y_out - y_in) / 2) ? alpha
								       : (u8)(alpha / 2);
				gfx_blend_pixel(cx + x, cy + y, col, a);
			}
		}
	}
}

static void draw_ringed_planet(int cx, int cy, int r, u32 body, u32 body_hi, u32 ring)
{
	int rx = r * 21 / 10;
	int ry = r * 11 / 20;
	int y, x;

	if (g_bpp != 4u || r <= 0)
		return;

	/* back half of the ring */
	draw_ring_arc(cx, cy, rx, ry, ring, 0, 130);

	/* planet disc with a soft lit terminator (opaque over the nebula) */
	for (y = -r; y <= r; y++) {
		int span = (int)isqrt32((u32)(r * r - y * y));
		int den = span > 0 ? span * 2 : 1;

		for (x = -span; x <= span; x++) {
			int t = (x + span) * 255 / den;
			u32 c = gfx_lerp_color(body_hi, body, t, 255);

			gfx_put_pixel(cx + x, cy + y, c);
		}
	}

	/* front half of the ring crossing over the lower disc */
	draw_ring_arc(cx, cy, rx, ry, ring, 1, 185);
}

static void draw_comet(int x0, int y0, int x1, int y1, u32 col)
{
	int i, dx, dy;
	const int n = 34;

	if (g_bpp != 4u)
		return;

	for (i = 0; i < n; i++) {
		int x = x0 + ((x1 - x0) * i) / (n - 1);
		int y = y0 + ((y1 - y0) * i) / (n - 1);
		int rad = (i >= n - 3) ? 3 : (i >= n - 10 ? 2 : 1);
		u8 a = (u8)(24 + (i * 200) / (n - 1));

		for (dy = -rad; dy <= rad; dy++) {
			for (dx = -rad; dx <= rad; dx++) {
				if (dx * dx + dy * dy <= rad * rad)
					gfx_blend_pixel(x + dx, y + dy, col, a);
			}
		}
	}
}

void gfx_draw_wallpaper(void)
{
	const struct wp_palette *wp = &g_wallpapers[g_theme_id];
	int mid = (g_h * 45) / 100;
	int px = (g_w * 82) / 100;
	int py = (g_h * 20) / 100;
	int pr = (g_w * 15) / 100;

	if (pr < 48)
		pr = 48;

	gfx_fill_vgrad(0, 0, g_w, mid, wp->top, wp->mid);
	gfx_fill_vgrad(0, mid, g_w, g_h - mid, wp->mid, wp->bot);

	/* deep-space glow */
	draw_soft_orb(g_w / 6, g_h / 5, 340, wp->orb1, 92);
	draw_soft_orb((g_w * 5) / 6, (g_h * 44) / 100, 360, wp->orb2, 86);
	draw_soft_orb(g_w / 4, (g_h * 82) / 100, 350, wp->orb3, 74);

	/* starfield */
	draw_star_field(wp, 180);

	/* ringed planet and a crossing comet */
	draw_ringed_planet(px, py, pr, wp->planet, wp->planet_hi, wp->ring);
	draw_comet((g_w * 12) / 100, (g_h * 50) / 100,
		   (g_w * 34) / 100, (g_h * 41) / 100, wp->star);
}

void gfx_draw_star_accent(int cx, int cy, int r, u32 color)
{
	int t;

	if (r < 4)
		return;

	t = r / 6;
	if (t < 2)
		t = 2;

	gfx_draw_line(cx - r, cy, cx + r, cy, t, color);
	gfx_draw_line(cx, cy - r, cx, cy + r, t, color);
	gfx_draw_line(cx - r / 3, cy - r / 3, cx + r / 3, cy + r / 3,
		      t > 2 ? t - 1 : 2, color);
	gfx_draw_line(cx - r / 3, cy + r / 3, cx + r / 3, cy - r / 3,
		      t > 2 ? t - 1 : 2, color);
	gfx_fill_circle(cx, cy, r / 3, 0xFFFFFF);
}

void gfx_draw_glass_panel(const struct nova_rect *r, int radius, u8 fill_alpha, int highlighted)
{
	const struct nova_theme *t = gfx_theme();

	gfx_draw_shadow(r->x, r->y, r->w, r->h, radius, highlighted ? 7 : 5);
	gfx_fill_rrect_alpha(r->x, r->y, r->w, r->h, radius,
			     highlighted ? t->surface_sel : 0x0B1324, fill_alpha);
	gfx_fill_rrect_alpha(r->x + 2, r->y + 2, r->w - 4, r->h / 3,
			     radius > 2 ? radius - 2 : 0, 0xFFFFFF, 16);
	gfx_stroke_rrect(r->x, r->y, r->w, r->h, radius,
			 highlighted ? 2 : 1, highlighted ? t->accent : 0x5B7399);
}

void gfx_draw_app_icon(int x, int y, int sz, int icon, u32 c_top, u32 c_bot, int pressed)
{
	int rad = (sz * 24) / 100;
	int inset = pressed ? 4 : 0;
	int ix = x + inset;
	int iy = y + inset;
	int isz = sz - inset * 2;

	if (isz < 24)
		return;

	gfx_draw_shadow(ix, iy + 2, isz, isz, rad, pressed ? 2 : 5);
	gfx_fill_rrect_vgrad(ix, iy, isz, isz, rad, c_top, c_bot);
	gfx_fill_rrect_alpha(ix + 4, iy + 3, isz - 8, (isz * 38) / 100,
			     rad > 4 ? rad - 4 : 4, 0xFFFFFF, pressed ? 42 : 28);
	gfx_stroke_rrect(ix, iy, isz, isz, rad, 1,
			 pressed ? 0xFFFFFF : gfx_lerp_color(c_top, 0xFFFFFF, 1, 3));

	gfx_draw_icon(icon, ix + isz / 2, iy + isz / 2, (isz * 54) / 100, 0xFFFFFF);
}

static u8 corner_alpha(int dx, int dy, int r)
{
	u32 u = (u32)(dx * 2 + 1);
	u32 v = (u32)(dy * 2 + 1);
	u32 r2 = (u32)(r * 2);
	u32 d2 = u * u + v * v;
	u32 inner = (r2 > 2u) ? (r2 - 2u) : 0u;
	u32 outer = r2 + 2u;
	u32 dist;

	if (d2 <= inner * inner)
		return 255u;
	if (d2 >= outer * outer)
		return 0u;

	dist = isqrt32(d2 * 16u);
	if (dist <= inner * 4u)
		return 255u;
	if (dist >= outer * 4u)
		return 0u;

	return (u8)(((outer * 4u - dist) * 255u) / ((outer - inner) * 4u));
}

static void rrect_fill_internal(int x, int y, int w, int h, int r,
				u32 c_top, u32 c_bot, int is_grad, u8 alpha)
{
	int row, col, y0, y1, x0, x1;

	if (w <= 0 || h <= 0 || alpha == 0u)
		return;
	if (r < 0)
		r = 0;
	if (r * 2 > w)
		r = w / 2;
	if (r * 2 > h)
		r = h / 2;

	if (r == 0) {
		if (is_grad && alpha == 255u)
			gfx_fill_vgrad(x, y, w, h, c_top, c_bot);
		else
			gfx_fill_rect_alpha(x, y, w, h, c_top, alpha);
		return;
	}
	if (g_bpp != 4u) {
		video_fill_rect(c_top, x, y, w, h);
		gfx_mark_dirty(y, y + h);
		return;
	}

	y0 = y < 0 ? 0 : y;
	y1 = y + h > g_h ? g_h : y + h;
	x0 = x < 0 ? 0 : x;
	x1 = x + w > g_w ? g_w : x + w;
	if (x0 >= x1 || y0 >= y1)
		return;

	for (row = y0; row < y1; row++) {
		int ry = row - y;
		int in_top = (ry < r);
		int in_bot = (ry >= h - r);
		u32 col_row = is_grad ? gfx_lerp_color(c_top, c_bot, ry, h > 1 ? h - 1 : 1) : c_top;
		u32 *dst = gfx_row_ptr(row);

		if (!in_top && !in_bot) {
			blend_span32(dst + x0, x1 - x0, col_row, alpha);
		} else {
			int dy = in_top ? (r - 1 - ry) : (ry - (h - r));
			int mid_x0 = x + r;
			int mid_x1 = x + w - r;
			int lx0 = x0;
			int lx1 = mid_x0 < x1 ? mid_x0 : x1;
			int rx0 = mid_x1 > x0 ? mid_x1 : x0;
			int rx1 = x1;

			for (col = lx0; col < lx1; col++) {
				int dx = r - 1 - (col - x);
				u8 ca = corner_alpha(dx, dy, r);
				if (ca) {
					u8 eff = (alpha == 255u) ? ca : (u8)(((u32)ca * alpha) / 255u);
					dst[col] = gfx_blend_color(dst[col], col_row, eff);
				}
			}
			if (mid_x0 < x0)
				mid_x0 = x0;
			if (mid_x1 > x1)
				mid_x1 = x1;
			if (mid_x0 < mid_x1)
				blend_span32(dst + mid_x0, mid_x1 - mid_x0, col_row, alpha);

			for (col = rx0; col < rx1; col++) {
				int dx = (col - x) - (w - r);
				u8 ca = corner_alpha(dx, dy, r);
				if (ca) {
					u8 eff = (alpha == 255u) ? ca : (u8)(((u32)ca * alpha) / 255u);
					dst[col] = gfx_blend_color(dst[col], col_row, eff);
				}
			}
		}
	}

	gfx_mark_dirty(y0, y1);
}

void gfx_fill_rrect(int x, int y, int w, int h, int r, u32 color)
{
	rrect_fill_internal(x, y, w, h, r, color, color, 0, 255u);
}

void gfx_fill_rrect_alpha(int x, int y, int w, int h, int r, u32 color, u8 alpha)
{
	rrect_fill_internal(x, y, w, h, r, color, color, 0, alpha);
}

void gfx_fill_rrect_vgrad(int x, int y, int w, int h, int r, u32 c_top, u32 c_bot)
{
	rrect_fill_internal(x, y, w, h, r, c_top, c_bot, 1, 255u);
}

void gfx_stroke_rrect(int x, int y, int w, int h, int r, int thick, u32 color)
{
	int row, col, y0, y1, x0, x1;
	int ir;

	if (w <= 0 || h <= 0 || thick <= 0)
		return;
	if (r < 0)
		r = 0;
	if (r * 2 > w)
		r = w / 2;
	if (r * 2 > h)
		r = h / 2;

	if (r == 0 || g_bpp != 4u) {
		gfx_fill_rect(x, y, w, thick, color);
		gfx_fill_rect(x, y + h - thick, w, thick, color);
		gfx_fill_rect(x, y, thick, h, color);
		gfx_fill_rect(x + w - thick, y, thick, h, color);
		return;
	}

	ir = r - thick;
	if (ir < 0)
		ir = 0;

	y0 = y < 0 ? 0 : y;
	y1 = y + h > g_h ? g_h : y + h;
	x0 = x < 0 ? 0 : x;
	x1 = x + w > g_w ? g_w : x + w;
	if (x0 >= x1 || y0 >= y1)
		return;

	for (row = y0; row < y1; row++) {
		int ry = row - y;
		u32 *dst = gfx_row_ptr(row);
		int in_top = (ry < r);
		int in_bot = (ry >= h - r);

		if (!in_top && !in_bot) {
			int lx0 = x0;
			int lx1 = x + thick < x1 ? x + thick : x1;
			int rx0 = x + w - thick > x0 ? x + w - thick : x0;
			int rx1 = x1;

			if (lx0 < lx1)
				fill_span32(dst + lx0, lx1 - lx0, 0xFF000000u | color);
			if (rx0 < rx1)
				fill_span32(dst + rx0, rx1 - rx0, 0xFF000000u | color);
		} else {
			int dy = in_top ? (r - 1 - ry) : (ry - (h - r));
			int is_hbar = (ry < thick) || (ry >= h - thick);
			int mid_x0 = x + r;
			int mid_x1 = x + w - r;
			int lx0 = x0;
			int lx1 = mid_x0 < x1 ? mid_x0 : x1;
			int rx0 = mid_x1 > x0 ? mid_x1 : x0;
			int rx1 = x1;

			for (col = lx0; col < lx1; col++) {
				int dx = r - 1 - (col - x);
				u8 oa = corner_alpha(dx, dy, r);
				u8 ia = ir > 0 ? corner_alpha(dx, dy, ir) : 0u;
				u8 a = oa > ia ? (u8)(oa - ia) : 0u;
				if (a)
					dst[col] = gfx_blend_color(dst[col], color, a);
			}
			if (is_hbar) {
				if (mid_x0 < x0)
					mid_x0 = x0;
				if (mid_x1 > x1)
					mid_x1 = x1;
				if (mid_x0 < mid_x1)
					fill_span32(dst + mid_x0, mid_x1 - mid_x0, 0xFF000000u | color);
			}
			for (col = rx0; col < rx1; col++) {
				int dx = (col - x) - (w - r);
				u8 oa = corner_alpha(dx, dy, r);
				u8 ia = ir > 0 ? corner_alpha(dx, dy, ir) : 0u;
				u8 a = oa > ia ? (u8)(oa - ia) : 0u;
				if (a)
					dst[col] = gfx_blend_color(dst[col], color, a);
			}
		}
	}

	gfx_mark_dirty(y0, y1);
}

void gfx_draw_shadow(int x, int y, int w, int h, int r, int spread)
{
	int i;

	if (g_bpp != 4u || spread <= 0)
		return;

	for (i = spread; i >= 1; i--) {
		u8 a = (u8)((spread - i + 1) * 18 / spread);
		gfx_fill_rrect_alpha(x - i, y + i / 2 + 2, w + i * 2, h + i,
				     r + i / 2, 0x000000, a);
	}
}

void gfx_fill_circle(int cx, int cy, int r, u32 color)
{
	int x0, x1, y0, y1, y, x;
	u32 r2, inner, outer;

	if (r <= 0)
		return;
	if (g_bpp != 4u) {
		video_fill_rect(color, cx - r, cy - r, r * 2, r * 2);
		gfx_mark_dirty(cy - r, cy + r);
		return;
	}

	x0 = cx - r - 1;
	x1 = cx + r + 1;
	y0 = cy - r - 1;
	y1 = cy + r + 1;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 >= g_w) x1 = g_w - 1;
	if (y1 >= g_h) y1 = g_h - 1;
	if (x0 > x1 || y0 > y1)
		return;

	r2 = (u32)(r * 2);
	inner = r2 > 2u ? r2 - 2u : 0u;
	outer = r2 + 2u;

	for (y = y0; y <= y1; y++) {
		int dy = (y - cy) * 2;
		u32 dy2 = (u32)(dy * dy);
		u32 *dst = gfx_row_ptr(y);

		for (x = x0; x <= x1; x++) {
			int dx = (x - cx) * 2;
			u32 d2 = (u32)(dx * dx) + dy2;

			if (d2 <= inner * inner) {
				dst[x] = 0xFF000000u | color;
			} else if (d2 < outer * outer) {
				u32 dist = isqrt32(d2 * 16u);
				if (dist < outer * 4u) {
					u8 a = dist <= inner * 4u ? 255u :
					       (u8)(((outer * 4u - dist) * 255u) / ((outer - inner) * 4u));
					dst[x] = gfx_blend_color(dst[x], color, a);
				}
			}
		}
	}

	gfx_mark_dirty(y0, y1 + 1);
}

void gfx_draw_circle(int cx, int cy, int r, int thick, u32 color)
{
	int x0, x1, y0, y1, y, x;
	int ir;
	u32 or2, oin, oout, ir2, iin, iout;

	if (r <= 0 || thick <= 0)
		return;
	if (thick >= r) {
		gfx_fill_circle(cx, cy, r, color);
		return;
	}
	if (g_bpp != 4u) {
		gfx_stroke_rrect(cx - r, cy - r, r * 2, r * 2, 0, thick, color);
		return;
	}

	ir = r - thick;
	x0 = cx - r - 1;
	x1 = cx + r + 1;
	y0 = cy - r - 1;
	y1 = cy + r + 1;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 >= g_w) x1 = g_w - 1;
	if (y1 >= g_h) y1 = g_h - 1;
	if (x0 > x1 || y0 > y1)
		return;

	or2 = (u32)(r * 2);
	oin = or2 > 2u ? or2 - 2u : 0u;
	oout = or2 + 2u;
	ir2 = (u32)(ir * 2);
	iin = ir2 > 2u ? ir2 - 2u : 0u;
	iout = ir2 + 2u;

	for (y = y0; y <= y1; y++) {
		int dy = (y - cy) * 2;
		u32 dy2 = (u32)(dy * dy);
		u32 *dst = gfx_row_ptr(y);

		for (x = x0; x <= x1; x++) {
			int dx = (x - cx) * 2;
			u32 d2 = (u32)(dx * dx) + dy2;
			u8 oa, ia;

			if (d2 >= oout * oout || d2 <= iin * iin)
				continue;

			if (d2 <= oin * oin) {
				oa = 255u;
			} else {
				u32 dist = isqrt32(d2 * 16u);
				oa = dist >= oout * 4u ? 0u :
				     (u8)(((oout * 4u - dist) * 255u) / ((oout - oin) * 4u));
			}

			if (d2 >= iout * iout) {
				ia = 0u;
			} else {
				u32 dist = isqrt32(d2 * 16u);
				ia = dist <= iin * 4u ? 255u :
				     (u8)(((iout * 4u - dist) * 255u) / ((iout - iin) * 4u));
			}

			if (oa > ia)
				dst[x] = gfx_blend_color(dst[x], color, (u8)(oa - ia));
		}
	}

	gfx_mark_dirty(y0, y1 + 1);
}

void gfx_draw_capsule(int x0, int y0, int x1, int y1, int r, u32 color)
{
	int dx = x1 - x0;
	int dy = y1 - y0;
	int adx = dx < 0 ? -dx : dx;
	int ady = dy < 0 ? -dy : dy;
	int step = r / 2;
	int n, i;

	if (r < 1)
		r = 1;
	if (step < 1)
		step = 1;
	n = (adx > ady ? adx : ady) / step;
	if (n < 1) {
		gfx_fill_circle(x0, y0, r, color);
		return;
	}

	for (i = 0; i <= n; i++)
		gfx_fill_circle(x0 + (dx * i) / n, y0 + (dy * i) / n, r, color);
}

void gfx_draw_line(int x0, int y0, int x1, int y1, int thick, u32 color)
{
	int r = thick / 2;

	if (r < 1)
		r = 1;
	gfx_draw_capsule(x0, y0, x1, y1, r, color);
}

static int g_language = 0;
static const char *g_tr_last_en;
static int g_tr_last_lang = -1;
static const char *g_tr_last_tr;

struct nova_tr_entry {
	u16 en;
	u16 es;
	u16 pl;
};

/* Compact translation pool: 0 means "return the English input". */
static const char g_tr_pool[] =
	"\0"
	"12-hour AM/PM or 24-hour\0"
	"12 horas AM/PM o 24 horas\0"
	"12-godzinny AM/PM lub 24-godzinny\0"
	"12H AM/PM\0"
	"24 HOUR\0"
	"24 HORAS\0"
	"24 GODZINY\0"
	"ACTIVE\0"
	"ACTIVO\0"
	"AKTYWNE\0"
	"ACTIVITY CONSOLE\0"
	"CONSOLA DE ACTIVIDAD\0"
	"KONSOLA AKTYWNO\300CI\0"
	"ALIVE\0"
	"Active\0"
	"Activa\0"
	"Aktywny\0"
	"Active A/B boot partition\0"
	"Partici\242n activa A/B\0"
	"Aktywna partycja startowa A/B\0"
	"Applied immediately and persists across reboots\0"
	"Aplicado al instante y persiste al reiniciar\0"
	"Zastosowano od razu i zachowano po restarcie\0"
	"At least 4 digits\0"
	"Al menos 4 d\241gitos\0"
	"Co najmniej 4 cyfry\0"
	"Aurora Green\0"
	"Auto-Boot Timer\0"
	"Temporizador de arranque\0"
	"Czas autostartu\0"
	"Auto-booting System in\0"
	"Arranque autom\240tico del sistema en\0"
	"Automatyczny start systemu za\0"
	"BACK\0"
	"VOLVER\0"
	"WSTECZ\0"
	"BATTERY\0"
	"BATER\326A\0"
	"BATERIA\0"
	"BLOCKS\0"
	"BLOQUES\0"
	"BLOKI\0"
	"BOOT LOADER\0"
	"CARGADOR DE ARRANQUE\0"
	"BOOTLOADER\0"
	"BOOT LOGS\0"
	"REGISTROS DE ARRANQUE\0"
	"LOGI STARTU\0"
	"BOOT SLOT\0"
	"RANURA DE ARRANQUE\0"
	"SLOT STARTOWY\0"
	"Boot Android automatically\0"
	"Inicia Android autom\240ticamente\0"
	"Uruchamiaj Androida automatycznie\0"
	"Boot Android recovery\0"
	"Recovery de Android\0"
	"Uruchom recovery Androida\0"
	"Boot Touch Diag\0"
	"Diag. t\240ctil de arranque\0"
	"Diagnostyka dotyku przy starcie\0"
	"Boot menu is now protected\0"
	"El men\243 de arranque est\240 protegido\0"
	"Menu startowe jest teraz chronione\0"
	"Boot menu is now unlocked\0"
	"El men\243 de arranque est\240 desbloqueado\0"
	"Menu startowe jest teraz odblokowane\0"
	"Boot to Android\0"
	"Arrancar Android\0"
	"Uruchom Androida\0"
	"Boot to System\0"
	"Arrancar sistema\0"
	"Uruchom system\0"
	"CALCULATOR\0"
	"CALCULADORA\0"
	"KALKULATOR\0"
	"CANCEL\0"
	"CANCELAR\0"
	"ANULUJ\0"
	"CHANGE PASSWORD\0"
	"CAMBIAR CLAVE\0"
	"ZMIE\276 HAS\274O\0"
	"CHARGING\0"
	"CARGANDO\0"
	"\274ADOWANIE\0"
	"CHIPSET\0"
	"CLEAR\0"
	"LIMPIAR\0"
	"WYCZY\300\270\0"
	"CLEAR CANVAS\0"
	"BORRAR LIENZO\0"
	"WYCZY\300\270 P\274\340TNO\0"
	"CLOCK\0"
	"RELOJ\0"
	"ZEGAR\0"
	"COMPLETE\0"
	"COMPLETADO\0"
	"ZAKO\276CZONO\0"
	"CONFIRM\0"
	"CONFIRMAR\0"
	"POTWIERD\302\0"
	"CONNECTED\0"
	"CONECTADO\0"
	"PO\274\266CZONO\0"
	"CONNSYS ALIVE\0"
	"CONNSYS ACTIVO\0"
	"CONNSYS AKTYWNY\0"
	"CONNSYS BRING-UP\0"
	"INICIO CONNSYS\0"
	"URUCHAMIANIE CONNSYS\0"
	"CONNSYS MCU\0"
	"MCU CONNSYS\0"
	"Calc\0"
	"Kalk\0"
	"Changes persist across reboots\0"
	"Los cambios persisten al reiniciar\0"
	"Zmiany zachowuj\267 si\273 po restarcie\0"
	"Choose the language for all CosmicLK menus\0"
	"Elige el idioma de todos los men\243s de CosmicLK\0"
	"Wybierz j\273zyk dla wszystkich menu CosmicLK\0"
	"Choose unlock method\0"
	"Elige el m\202todo de desbloqueo\0"
	"Wybierz metod\273 odblokowania\0"
	"Clock\0"
	"Reloj\0"
	"Zegar\0"
	"Clock Format\0"
	"Formato de reloj\0"
	"Format zegara\0"
	"Connect at least 4 dots\0"
	"Conecta al menos 4 puntos\0"
	"Po\275\267cz co najmniej 4 kropki\0"
	"Connect phone to PC via USB\0"
	"Conecta el tel\202fono al PC por USB\0"
	"Pod\275\267cz telefon do PC przez USB\0"
	"Continuing unprotected\0"
	"Continuando sin protecci\242n\0"
	"Kontynuowanie bez ochrony\0"
	"Could not change boot slot\0"
	"No se pudo cambiar la ranura\0"
	"Nie mo\305na zmieni\271 slotu startowego\0"
	"Crimson Nebula\0"
	"DEVICE\0"
	"DISPOSITIVO\0"
	"URZ\266DZENIE\0"
	"DEVICE TELEMETRY\0"
	"TELEMETR\326A DEL EQUIPO\0"
	"TELEMETRIA URZ\266DZENIA\0"
	"DIAGNOSTICS\0"
	"DIAGN\340STICO\0"
	"DIAGNOSTYKA\0"
	"DISABLED\0"
	"DESACTIVADO\0"
	"WY\274\266CZONE\0"
	"DISCHARGING\0"
	"DESCARGANDO\0"
	"ROZ\274ADOWANIE\0"
	"DISCONNECTED\0"
	"DESCONECTADO\0"
	"ROZ\274\266CZONO\0"
	"DISPLAY\0"
	"PANTALLA\0"
	"EKRAN\0"
	"DOWN\0"
	"ABAJO\0"
	"D\340\274\0"
	"Diag\0"
	"Dot already used\0"
	"Punto ya usado\0"
	"Kropka ju\305 u\305yta\0"
	"Draw current pattern\0"
	"Dibuja el patr\242n actual\0"
	"Narysuj bie\305\267cy wz\242r\0"
	"Draw new pattern\0"
	"Dibuja el patr\242n nuevo\0"
	"Narysuj nowy wz\242r\0"
	"Draw pattern again\0"
	"Repite el patr\242n\0"
	"Narysuj wz\242r ponownie\0"
	"Draw pattern to unlock\0"
	"Dibuja el patr\242n para desbloquear\0"
	"Narysuj wz\242r, aby odblokowa\271\0"
	"ERROR\0"
	"B\274\266D\0"
	"EXACT\0"
	"EXACTO\0"
	"DOK\274ADNIE\0"
	"Enter PIN again\0"
	"Repite el PIN\0"
	"Wprowad\303 PIN ponownie\0"
	"Enter PIN to unlock\0"
	"Introduce el PIN para desbloquear\0"
	"Wprowad\303 PIN, aby odblokowa\271\0"
	"Enter USB bootloader mode\0"
	"Entrar en modo bootloader USB\0"
	"Wejd\303 w tryb bootloadera USB\0"
	"Enter current PIN\0"
	"Introduce el PIN actual\0"
	"Wprowad\303 bie\305\267cy PIN\0"
	"Enter new PIN\0"
	"Introduce el PIN nuevo\0"
	"Wprowad\303 nowy PIN\0"
	"Essential system options\0"
	"Opciones esenciales del sistema\0"
	"Podstawowe opcje systemu\0"
	"Exit CosmicOS and start OS\0"
	"Salir de CosmicOS e iniciar Android\0"
	"Wyjd\303 z CosmicOS i uruchom Android\0"
	"FAILED\0"
	"FALL\340\0"
	"NIE UDA\274O SI\272\0"
	"FASTBOOT MODE\0"
	"MODO FASTBOOT\0"
	"TRYB FASTBOOT\0"
	"FULL\0"
	"LLENO\0"
	"PE\274NE\0"
	"Failed to clear lock\0"
	"No se pudo borrar el bloqueo\0"
	"Nie uda\275o si\273 usun\267\271 blokady\0"
	"Fastboot Mode\0"
	"Modo Fastboot\0"
	"Tryb Fastboot\0"
	"Flash storage read-only\0"
	"Almacenamiento flash solo lectura\0"
	"Pami\273\271 flash tylko do odczytu\0"
	"Flash store unavailable\0"
	"Almac\202n flash no disponible\0"
	"Pami\273\271 flash niedost\273pna\0"
	"GAME OVER\0"
	"FIN DEL JUEGO\0"
	"KONIEC GRY\0"
	"HAPTIC MOTOR\0"
	"MOTOR H\265PTICO\0"
	"SILNIK WIBRACJI\0"
	"HARDWARE\0"
	"SPRZ\272T\0"
	"HARDWARE & PLATFORM\0"
	"HARDWARE Y PLATAFORMA\0"
	"SPRZ\272T I PLATFORMA\0"
	"HEADER HEX DUMP (FIRST 128 BYTES)\0"
	"VOLCADO HEX DE CABECERA (128 BYTES)\0"
	"ZRZUT HEX NAG\274\340WKA (128 BAJT\340W)\0"
	"Hold POWER 10s if hardware stalls\0"
	"Mant\202n POWER 10s si se bloquea\0"
	"Przytrzymaj POWER 10s, je\301li system si\273 zawiesi\0"
	"INSPECT\0"
	"INSPECCIONAR\0"
	"SPRAWD\302\0"
	"Info\0"
	"Inputs did not match\0"
	"Las entradas no coinciden\0"
	"Wprowadzone dane si\273 nie zgadzaj\267\0"
	"Interface language\0"
	"Idioma de la interfaz\0"
	"J\273zyk interfejsu\0"
	"LANGUAGE\0"
	"IDIOMA\0"
	"J\272ZYK\0"
	"LAP\0"
	"VUELTA\0"
	"OKR\266\304ENIE\0"
	"LATEST\0"
	"\340LTIMO\0"
	"NAJNOWSZE\0"
	"LOCK ACTIVE\0"
	"BLOQUEO ACTIVO\0"
	"BLOKADA AKTYWNA\0"
	"LOCK ENABLED\0"
	"BLOQUEO ACTIVADO\0"
	"BLOKADA W\274\266CZONA\0"
	"LOCK REMOVED\0"
	"BLOQUEO ELIMINADO\0"
	"BLOKADA USUNI\272TA\0"
	"LOCK TYPE\0"
	"TIPO DE BLOQUEO\0"
	"TYP BLOKADY\0"
	"LOCK UNREADABLE\0"
	"BLOQUEO ILEGIBLE\0"
	"BLOKADA NIEODCZYTANA\0"
	"LOCKED\0"
	"BLOQUEADO\0"
	"ZABLOKOWANE\0"
	"LOGS\0"
	"REGISTROS\0"
	"LOGI\0"
	"Local offset from UTC\0"
	"Desfase local respecto a UTC\0"
	"Lokalne przesuni\273cie od UTC\0"
	"Lock\0"
	"Bloqueo\0"
	"Blokada\0"
	"Logs\0"
	"Registros\0"
	"Logi\0"
	"MCU ANSWERED\0"
	"MCU RESPONDI\340\0"
	"MCU ODPOWIEDZIA\274\0"
	"MCU NOT READY\0"
	"MCU NO LISTA\0"
	"MCU NIE GOTOWY\0"
	"MCU RUNNING\0"
	"MCU EN EJECUCI\340N\0"
	"MCU DZIA\274A\0"
	"MEMORY\0"
	"MEMORIA\0"
	"PAMI\272\270\0"
	"MENU LOCK\0"
	"BLOQUEO DEL MEN\351\0"
	"BLOKADA MENU\0"
	"NEW\0"
	"NUEVO\0"
	"NOWE\0"
	"NEW LOCK\0"
	"NUEVO BLOQUEO\0"
	"NOWA BLOKADA\0"
	"NO ANSWER YET\0"
	"A\351N SIN RESPUESTA\0"
	"BRAK ODPOWIEDZI\0"
	"NO MOVES\0"
	"SIN MOVIMIENTOS\0"
	"BRAK RUCH\340W\0"
	"NO VALID ID\0"
	"SIN ID V\265LIDO\0"
	"BRAK PRAWID\274OWEGO ID\0"
	"NOT SAVED\0"
	"NO GUARDADO\0"
	"NIE ZAPISANO\0"
	"Nebula Blue\0"
	"No boot lock configured\0"
	"Sin bloqueo de arranque configurado\0"
	"Brak skonfigurowanej blokady startu\0"
	"Nothing was changed\0"
	"No se cambi\242 nada\0"
	"Nic nie zmieniono\0"
	"OFF\0"
	"APAGADO\0"
	"WY\274.\0"
	"OFFLINE\0"
	"SIN CONEXI\340N\0"
	"OK\0"
	"ON\0"
	"ENCENDIDO\0"
	"W\274.\0"
	"PAGE DOWN\0"
	"P\265GINA SIG.\0"
	"STRONA W D\340\274\0"
	"PAGE UP\0"
	"P\265GINA ANT.\0"
	"STRONA W G\340R\272\0"
	"PAINT STUDIO\0"
	"ESTUDIO DE PINTURA\0"
	"STUDIO MALOWANIA\0"
	"PATTERN\0"
	"PATR\340N\0"
	"WZ\340R\0"
	"PIN\0"
	"PIN CODE\0"
	"C\340DIGO PIN\0"
	"KOD PIN\0"
	"PLAY AGAIN\0"
	"JUGAR DE NUEVO\0"
	"ZAGRAJ PONOWNIE\0"
	"PMIC SENSORS\0"
	"SENSORES PMIC\0"
	"CZUJNIKI PMIC\0"
	"POWER & BATTERY\0"
	"ENERG\326A Y BATER\326A\0"
	"ZASILANIE I BATERIA\0"
	"POWER OFF\0"
	"APAGAR\0"
	"WY\274\266CZ\0"
	"POWER with nothing entered: cancel\0"
	"POWER sin nada introducido: cancelar\0"
	"POWER bez wprowadzonych danych: anuluj\0"
	"POWERED ON\0"
	"W\274\266CZONE\0"
	"POWERING OFF...\0"
	"APAGANDO...\0"
	"WY\274\266CZANIE...\0"
	"PRELOADER\0"
	"Paint\0"
	"Pintura\0"
	"Malowanie\0"
	"Partition read unavailable\0"
	"Lectura de partici\242n no disponible\0"
	"Odczyt partycji niedost\273pny\0"
	"Power\0"
	"Energ\241a\0"
	"Zasilanie\0"
	"Power Off\0"
	"Apagar\0"
	"Wy\275\267cz\0"
	"Quantum Violet\0"
	"READY\0"
	"LISTO\0"
	"GOTOWE\0"
	"REMOVE PASSWORD\0"
	"QUITAR CLAVE\0"
	"USU\276 HAS\274O\0"
	"RESET\0"
	"REINICIAR\0"
	"RESETUJ\0"
	"RESULT: CONNSYS ANSWERS\0"
	"RESULTADO: CONNSYS RESPONDE\0"
	"WYNIK: CONNSYS ODPOWIADA\0"
	"RESULT: FUNC_ON FAILED\0"
	"RESULTADO: FUNC_ON FALL\340\0"
	"WYNIK: FUNC_ON NIE UDA\274O SI\272\0"
	"RESULT: MCU ANSWERED\0"
	"RESULTADO: MCU RESPONDI\340\0"
	"WYNIK: MCU ODPOWIEDZIA\274\0"
	"RESULT: MCU NOT READY\0"
	"RESULTADO: MCU NO LISTA\0"
	"WYNIK: MCU NIE GOTOWY\0"
	"RESULT: MCU RUNNING\0"
	"RESULTADO: MCU EN EJECUCI\340N\0"
	"WYNIK: MCU DZIA\274A\0"
	"RESULT: NO ANSWER YET\0"
	"RESULTADO: A\351N SIN RESPUESTA\0"
	"WYNIK: BRAK ODPOWIEDZI\0"
	"RESULT: NO VALID ID\0"
	"RESULTADO: SIN ID V\265LIDO\0"
	"WYNIK: BRAK PRAWID\274OWEGO ID\0"
	"RESULT: WI-FI CORE POWERED ON\0"
	"RESULTADO: N\351CLEO WIFI ENCENDIDO\0"
	"WYNIK: RDZE\276 WI-FI W\274\266CZONY\0"
	"RTC CLOCK\0"
	"RELOJ RTC\0"
	"ZEGAR RTC\0"
	"RTC OFFLINE\0"
	"RTC SIN CONEXI\340N\0"
	"RTC runs on UTC - select local offset\0"
	"RTC en UTC: elige el desfase local\0"
	"RTC dzia\275a na UTC - wybierz lokalne przesuni\273cie\0"
	"RUNNING...\0"
	"EJECUTANDO...\0"
	"DZIA\274A...\0"
	"RUNTIME & SECURITY\0"
	"EJECUCI\340N Y SEGURIDAD\0"
	"DZIA\274ANIE I BEZPIECZE\276STWO\0"
	"Ready for fastboot commands\0"
	"Listo para comandos fastboot\0"
	"Gotowy na polecenia fastboot\0"
	"Reboot Device\0"
	"Reiniciar dispositivo\0"
	"Uruchom urz\267dzenie ponownie\0"
	"Recovery Mode\0"
	"Modo Recovery\0"
	"Tryb Recovery\0"
	"Restart system cleanly\0"
	"Reinicia el sistema limpiamente\0"
	"Uruchom system ponownie\0"
	"SCREEN BRIGHTNESS\0"
	"BRILLO DE PANTALLA\0"
	"JASNO\300\270 EKRANU\0"
	"SECURITY\0"
	"SEGURIDAD\0"
	"BEZPIECZE\276STWO\0"
	"SERIAL\0"
	"SERIE\0"
	"NUMER SERYJNY\0"
	"SET PASSWORD\0"
	"ESTABLECER CLAVE\0"
	"USTAW HAS\274O\0"
	"SETTINGS\0"
	"AJUSTES\0"
	"USTAWIENIA\0"
	"SIZE\0"
	"TAMA\245O\0"
	"ROZMIAR\0"
	"SLOT A\0"
	"RANURA A\0"
	"SLOT B\0"
	"RANURA B\0"
	"SOC / REV\0"
	"START\0"
	"INICIAR\0"
	"STOP\0"
	"PARAR\0"
	"STOPWATCH\0"
	"CRON\340METRO\0"
	"STOPER\0"
	"STORAGE\0"
	"ALMACENAMIENTO\0"
	"SUCCESS\0"
	"\220XITO\0"
	"SUKCES\0"
	"SYSTEM\0"
	"SISTEMA\0"
	"SYSTEM INFO\0"
	"INFO DEL SISTEMA\0"
	"INFO O SYSTEMIE\0"
	"Select active A/B boot slot\0"
	"Elige la ranura de arranque A/B\0"
	"Wybierz aktywny slot startowy A/B\0"
	"Session mode (flash read-only)\0"
	"Modo sesi\242n (flash solo lectura)\0"
	"Tryb sesji (flash tylko do odczytu)\0"
	"Settings\0"
	"Ajustes\0"
	"Ustawienia\0"
	"Settings persist across reboots\0"
	"Ajustes persistentes entre reinicios\0"
	"Ustawienia s\267 zapisywane mi\273dzy restartami\0"
	"Show sensor line on boot menu\0"
	"Muestra l\241nea de sensores al inicio\0"
	"Poka\305 lini\273 czujnik\242w w menu startowym\0"
	"Shut down hardware now\0"
	"Apaga el hardware ahora\0"
	"Wy\275\267cz sprz\273t teraz\0"
	"Solar Flare\0"
	"Start Android normally\0"
	"Inicia Android normalmente\0"
	"Uruchom Androida normalnie\0"
	"Storage\0"
	"Memoria\0"
	"Pami\273\271\0"
	"System recovery & tools\0"
	"Recuperaci\242n y herramientas\0"
	"Recovery systemu i narz\273dzia\0"
	"TAP AGAIN\0"
	"TOCA OTRA VEZ\0"
	"DOTKNIJ PONOWNIE\0"
	"TEST HAPTIC MOTOR\0"
	"PROBAR MOTOR H\265PTICO\0"
	"TEST WIBRACJI\0"
	"TIME ZONE\0"
	"ZONA HORARIA\0"
	"STREFA CZASOWA\0"
	"TIMEOUT\0"
	"TIEMPO AGOTADO\0"
	"KONIEC CZASU\0"
	"TOO MANY ATTEMPTS\0"
	"DEMASIADOS INTENTOS\0"
	"ZBYT WIELE PR\340B\0"
	"TOO MANY TRIES\0"
	"TOP BAR OFFSET\0"
	"MARGEN DE BARRA SUPERIOR\0"
	"PRZESUNI\272CIE G\340RNEGO PASA\0"
	"TOUCH\0"
	"T\265CTIL\0"
	"DOTYK\0"
	"TOUCH IC\0"
	"CHIP T\265CTIL\0"
	"UK\274AD DOTYKU\0"
	"TRANSFERRING\0"
	"TRANSFIRIENDO\0"
	"PRZESY\274ANIE\0"
	"Tap NEW to restart\0"
	"Toca NUEVO para reiniciar\0"
	"Dotknij NOWE, aby ponownie uruchomi\271\0"
	"Tap a zone to apply\0"
	"Toca una zona para aplicar\0"
	"Dotknij strefy, aby zastosowa\271\0"
	"Tap card twice or use VOL / POWER\0"
	"Toca la tarjeta dos veces o usa VOL / POWER\0"
	"Dotknij karty dwa razy lub u\305yj VOL / POWER\0"
	"Tap twice to confirm action\0"
	"Toca dos veces para confirmar\0"
	"Dotknij dwa razy, aby potwierdzi\271\0"
	"Time Zone\0"
	"Zona horaria\0"
	"Strefa czasowa\0"
	"Too short\0"
	"Demasiado corto\0"
	"Za kr\242tki\0"
	"UNAVAILABLE\0"
	"NO DISPONIBLE\0"
	"NIEDOST\272PNE\0"
	"UNLOCKED\0"
	"DESBLOQUEADO\0"
	"ODBLOKOWANE\0"
	"UP\0"
	"ARRIBA\0"
	"G\340RA\0"
	"UPTIME\0"
	"TIEMPO ACTIVO\0"
	"CZAS DZIA\274ANIA\0"
	"USB FASTBOOT\0"
	"FASTBOOT USB\0"
	"USB HOST CONNECTED\0"
	"HOST USB CONECTADO\0"
	"HOST USB PO\274\266CZONY\0"
	"USB flashing & bootloader\0"
	"Flasheo USB y bootloader\0"
	"Flashowanie USB i bootloader\0"
	"Unknown\0"
	"Desconocido\0"
	"Nieznany\0"
	"VERIFY\0"
	"VERIFICAR\0"
	"WERYFIKUJ\0"
	"VOL+/- move    POWER confirm\0"
	"VOL+/- mover    POWER confirmar\0"
	"VOL+/- ruch    POWER potwierd\303\0"
	"WAITING FOR USB CABLE\0"
	"ESPERANDO CABLE USB\0"
	"OCZEKIWANIE NA KABEL USB\0"
	"WALLPAPER & ACCENT THEME\0"
	"FONDO Y TEMA DE ACENTO\0"
	"TAPETA I MOTYW AKCENTU\0"
	"WALLS\0"
	"PAREDES\0"
	"\300CIANY\0"
	"WI-FI CONSYS\0"
	"WIFI CORE ON\0"
	"N\351CLEO WIFI ENCENDIDO\0"
	"RDZE\276 WIFI W\274\266CZONY\0"
	"WRAP\0"
	"REBOTE\0"
	"ODBICIA\0"
	"YOU WIN\0"
	"\255GANASTE!\0"
	"WYGRA\274E\300!\0"
	"Auto-booting Fastboot in\0"
	"Arrancando en Fastboot en\0"
	"Uruchamianie Fastboot za\0"
	"Boot Vibration\0"
	"Vibraci\242n de arranque\0"
	"Wibracja przy starcie\0"
	"Boot Vibration Level\0"
	"Nivel de vibraci\242n\0"
	"Poziom wibracji\0"
	"Boot Vibration Time\0"
	"Duraci\242n de vibraci\242n\0"
	"Czas wibracji\0"
	"FLASHLIGHT\0"
	"LINTERNA\0"
	"LATARKA\0"
	"FLASHLIGHT POWER\0"
	"POTENCIA DE LINTERNA\0"
	"MOC LATARKI\0"
	"OFF - tap to turn on\0"
	"APAGADO - toca para encender\0"
	"WY\274. - dotknij aby wl\275\267czy\271\0"
	"ON - tap to turn off\0"
	"ENCENDIDO - toca para apagar\0"
	"W\275\267cz. - dotknij aby wy\275\267czy\271\0"
	"Requires Haptic Motor on\0"
	"Requiere el motor h\240ptico activo\0"
	"Wymaga silnika wibracji\0"
	"Vibrate on power-on (stock)\0"
	"Vibrar al encender (stock)\0"
	"Wibracja przy starcie (stock)\0";

static const struct nova_tr_entry g_tr_table[] = {
	{1, 26, 52}, /* 12-hour AM/PM or 24-hour */
	{96, 104, 113}, /* 24 HOUR */
	{124, 131, 138}, /* ACTIVE */
	{146, 163, 184}, /* ACTIVITY CONSOLE */
	{203, 131, 138}, /* ALIVE */
	{209, 216, 223}, /* Active */
	{231, 257, 278}, /* Active A/B boot partition */
	{308, 356, 401}, /* Applied immediately and persists across reboots */
	{446, 464, 483}, /* At least 4 digits */
	{516, 532, 557}, /* Auto-Boot Timer */
	{10281, 10306, 10332}, /* Auto-booting Fastboot in */
	{573, 596, 631}, /* Auto-booting System in */
	{661, 666, 673}, /* BACK */
	{680, 688, 696}, /* BATTERY */
	{704, 711, 719}, /* BLOCKS */
	{725, 737, 758}, /* BOOT LOADER */
	{769, 779, 801}, /* BOOT LOGS */
	{813, 823, 842}, /* BOOT SLOT */
	{856, 883, 914}, /* Boot Android automatically */
	{948, 970, 990}, /* Boot Android recovery */
	{1016, 1032, 1057}, /* Boot Touch Diag */
	{10357, 10372, 10394}, /* Boot Vibration */
	{10416, 10437, 10456}, /* Boot Vibration Level */
	{10472, 10492, 10514}, /* Boot Vibration Time */
	{1089, 1116, 1151}, /* Boot menu is now protected */
	{1186, 1212, 1250}, /* Boot menu is now unlocked */
	{1287, 1303, 1320}, /* Boot to Android */
	{1337, 1352, 1369}, /* Boot to System */
	{1384, 1395, 1407}, /* CALCULATOR */
	{1418, 1425, 1434}, /* CANCEL */
	{1441, 1457, 1471}, /* CHANGE PASSWORD */
	{1483, 1492, 1501}, /* CHARGING */
	{1519, 1525, 1533}, /* CLEAR */
	{1541, 1554, 1568}, /* CLEAR CANVAS */
	{1583, 1589, 1595}, /* CLOCK */
	{1601, 1610, 1621}, /* COMPLETE */
	{1632, 1640, 1650}, /* CONFIRM */
	{1660, 1670, 1680}, /* CONNECTED */
	{1690, 1704, 1719}, /* CONNSYS ALIVE */
	{1735, 1752, 1767}, /* CONNSYS BRING-UP */
	{1788, 1800, 1800}, /* CONNSYS MCU */
	{1812, 0, 1817}, /* Calc */
	{1822, 1853, 1888}, /* Changes persist across reboots */
	{1922, 1965, 2012}, /* Choose the language for all CosmicLK menus */
	{2055, 2076, 2106}, /* Choose unlock method */
	{2134, 2140, 2146}, /* Clock */
	{2152, 2165, 2182}, /* Clock Format */
	{2196, 2220, 2246}, /* Connect at least 4 dots */
	{2274, 2302, 2336}, /* Connect phone to PC via USB */
	{2368, 2391, 2418}, /* Continuing unprotected */
	{2444, 2471, 2500}, /* Could not change boot slot */
	{2550, 2557, 2569}, /* DEVICE */
	{2580, 2597, 2619}, /* DEVICE TELEMETRY */
	{2641, 2653, 2665}, /* DIAGNOSTICS */
	{2677, 2686, 2698}, /* DISABLED */
	{2708, 2720, 2732}, /* DISCHARGING */
	{2745, 2758, 2771}, /* DISCONNECTED */
	{2782, 2790, 2799}, /* DISPLAY */
	{2805, 2810, 2816}, /* DOWN */
	{2825, 2842, 2857}, /* Dot already used */
	{2874, 2895, 2919}, /* Draw current pattern */
	{2940, 2957, 2980}, /* Draw new pattern */
	{2998, 3017, 3034}, /* Draw pattern again */
	{3056, 3079, 3113}, /* Draw pattern to unlock */
	{3142, 0, 3148}, /* ERROR */
	{3153, 3159, 3166}, /* EXACT */
	{3176, 3192, 3206}, /* Enter PIN again */
	{3228, 3248, 3282}, /* Enter PIN to unlock */
	{3311, 3337, 3367}, /* Enter USB bootloader mode */
	{3396, 3414, 3438}, /* Enter current PIN */
	{3459, 3473, 3496}, /* Enter new PIN */
	{3514, 3539, 3571}, /* Essential system options */
	{3596, 3623, 3659}, /* Exit CosmicOS and start OS */
	{3694, 3701, 3707}, /* FAILED */
	{3721, 3735, 3749}, /* FASTBOOT MODE */
	{10528, 10539, 10548}, /* FLASHLIGHT */
	{10556, 10573, 10594}, /* FLASHLIGHT POWER */
	{3763, 3768, 3774}, /* FULL */
	{3780, 3801, 3830}, /* Failed to clear lock */
	{3859, 3873, 3887}, /* Fastboot Mode */
	{3901, 3925, 3959}, /* Flash storage read-only */
	{3989, 4013, 4041}, /* Flash store unavailable */
	{4066, 4076, 4090}, /* GAME OVER */
	{4101, 4114, 4128}, /* HAPTIC MOTOR */
	{4144, 0, 4153}, /* HARDWARE */
	{4160, 4180, 4202}, /* HARDWARE & PLATFORM */
	{4221, 4255, 4291}, /* HEADER HEX DUMP (FIRST 128 BYTES) */
	{4323, 4357, 4388}, /* Hold POWER 10s if hardware stalls */
	{4436, 4444, 4457}, /* INSPECT */
	{4470, 4491, 4517}, /* Inputs did not match */
	{4551, 4570, 4592}, /* Interface language */
	{4609, 4618, 4625}, /* LANGUAGE */
	{4631, 4635, 4642}, /* LAP */
	{4652, 4659, 4666}, /* LATEST */
	{4676, 4688, 4703}, /* LOCK ACTIVE */
	{4719, 4732, 4749}, /* LOCK ENABLED */
	{4766, 4779, 4797}, /* LOCK REMOVED */
	{4814, 4824, 4840}, /* LOCK TYPE */
	{4852, 4868, 4885}, /* LOCK UNREADABLE */
	{4906, 4913, 4923}, /* LOCKED */
	{4935, 4940, 4950}, /* LOGS */
	{4955, 4977, 5006}, /* Local offset from UTC */
	{5034, 5039, 5047}, /* Lock */
	{5055, 5060, 5070}, /* Logs */
	{5075, 5088, 5102}, /* MCU ANSWERED */
	{5119, 5133, 5146}, /* MCU NOT READY */
	{5161, 5173, 5190}, /* MCU RUNNING */
	{5201, 5208, 5216}, /* MEMORY */
	{5223, 5233, 5250}, /* MENU LOCK */
	{5263, 5267, 5273}, /* NEW */
	{5278, 5287, 5301}, /* NEW LOCK */
	{5314, 5328, 5346}, /* NO ANSWER YET */
	{5362, 5371, 5387}, /* NO MOVES */
	{5399, 5411, 5425}, /* NO VALID ID */
	{5446, 5456, 5468}, /* NOT SAVED */
	{5493, 5517, 5553}, /* No boot lock configured */
	{5589, 5609, 5627}, /* Nothing was changed */
	{5645, 5649, 5657}, /* OFF */
	{10606, 10627, 10656}, /* OFF - tap to turn on */
	{5662, 5670, 0}, /* OFFLINE */
	{5686, 5689, 5699}, /* ON */
	{10684, 10705, 10734}, /* ON - tap to turn off */
	{5703, 5713, 5725}, /* PAGE DOWN */
	{5738, 5746, 5758}, /* PAGE UP */
	{5772, 5785, 5804}, /* PAINT STUDIO */
	{5821, 5829, 5836}, /* PATTERN */
	{5845, 5854, 5865}, /* PIN CODE */
	{5873, 5884, 5899}, /* PLAY AGAIN */
	{5915, 5928, 5942}, /* PMIC SENSORS */
	{5956, 5972, 5990}, /* POWER & BATTERY */
	{6010, 6020, 6027}, /* POWER OFF */
	{6034, 6069, 6106}, /* POWER with nothing entered: cancel */
	{6145, 5689, 6156}, /* POWERED ON */
	{6165, 6181, 6193}, /* POWERING OFF... */
	{6217, 6223, 6231}, /* Paint */
	{6241, 6268, 6303}, /* Partition read unavailable */
	{6331, 6337, 6345}, /* Power */
	{6355, 6365, 6372}, /* Power Off */
	{6394, 6400, 6406}, /* READY */
	{6413, 6429, 6442}, /* REMOVE PASSWORD */
	{6453, 6459, 6469}, /* RESET */
	{6477, 6501, 6529}, /* RESULT: CONNSYS ANSWERS */
	{6554, 6577, 6602}, /* RESULT: FUNC_ON FAILED */
	{6631, 6652, 6677}, /* RESULT: MCU ANSWERED */
	{6701, 6723, 6747}, /* RESULT: MCU NOT READY */
	{6769, 6789, 6817}, /* RESULT: MCU RUNNING */
	{6835, 6857, 6886}, /* RESULT: NO ANSWER YET */
	{6909, 6929, 6954}, /* RESULT: NO VALID ID */
	{6982, 7012, 7045}, /* RESULT: WI-FI CORE POWERED ON */
	{7073, 7083, 7093}, /* RTC CLOCK */
	{7103, 7115, 0}, /* RTC OFFLINE */
	{7132, 7170, 7205}, /* RTC runs on UTC - select local offset */
	{7254, 7265, 7279}, /* RUNNING... */
	{7289, 7308, 7330}, /* RUNTIME & SECURITY */
	{7357, 7385, 7414}, /* Ready for fastboot commands */
	{7443, 7457, 7479}, /* Reboot Device */
	{7507, 7521, 7535}, /* Recovery Mode */
	{10764, 10789, 10822}, /* Requires Haptic Motor on */
	{7549, 7572, 7604}, /* Restart system cleanly */
	{7628, 7646, 7665}, /* SCREEN BRIGHTNESS */
	{7680, 7689, 7699}, /* SECURITY */
	{7714, 7721, 7727}, /* SERIAL */
	{7741, 7754, 7771}, /* SET PASSWORD */
	{7783, 7792, 7800}, /* SETTINGS */
	{7811, 7816, 7823}, /* SIZE */
	{7831, 7838, 0}, /* SLOT A */
	{7847, 7854, 0}, /* SLOT B */
	{7873, 7879, 0}, /* START */
	{7887, 7892, 0}, /* STOP */
	{7898, 7908, 7919}, /* STOPWATCH */
	{7926, 7934, 5216}, /* STORAGE */
	{7949, 7957, 7963}, /* SUCCESS */
	{7970, 7977, 0}, /* SYSTEM */
	{7985, 7997, 8014}, /* SYSTEM INFO */
	{8030, 8058, 8090}, /* Select active A/B boot slot */
	{8124, 8155, 8188}, /* Session mode (flash read-only) */
	{8224, 8233, 8241}, /* Settings */
	{8252, 8284, 8321}, /* Settings persist across reboots */
	{8364, 8394, 8430}, /* Show sensor line on boot menu */
	{8469, 8492, 8516}, /* Shut down hardware now */
	{8548, 8571, 8598}, /* Start Android normally */
	{8625, 8633, 8641}, /* Storage */
	{8648, 8672, 8700}, /* System recovery & tools */
	{8729, 8739, 8753}, /* TAP AGAIN */
	{8770, 8788, 8809}, /* TEST HAPTIC MOTOR */
	{8823, 8833, 8846}, /* TIME ZONE */
	{8861, 8869, 8884}, /* TIMEOUT */
	{8897, 8915, 8935}, /* TOO MANY ATTEMPTS */
	{8951, 8915, 8935}, /* TOO MANY TRIES */
	{8966, 8981, 9006}, /* TOP BAR OFFSET */
	{9032, 9038, 9045}, /* TOUCH */
	{9051, 9060, 9072}, /* TOUCH IC */
	{9085, 9098, 9112}, /* TRANSFERRING */
	{9124, 9143, 9169}, /* Tap NEW to restart */
	{9206, 9226, 9253}, /* Tap a zone to apply */
	{9284, 9318, 9362}, /* Tap card twice or use VOL / POWER */
	{9406, 9434, 9464}, /* Tap twice to confirm action */
	{9498, 9508, 9521}, /* Time Zone */
	{9536, 9546, 9562}, /* Too short */
	{9572, 9584, 9598}, /* UNAVAILABLE */
	{9610, 9619, 9632}, /* UNLOCKED */
	{9644, 9647, 9654}, /* UP */
	{9659, 9666, 9680}, /* UPTIME */
	{9695, 9708, 9708}, /* USB FASTBOOT */
	{9721, 9740, 9759}, /* USB HOST CONNECTED */
	{9778, 9804, 9829}, /* USB flashing & bootloader */
	{9858, 9866, 9878}, /* Unknown */
	{9887, 9894, 9904}, /* VERIFY */
	{9914, 9943, 9975}, /* VOL+/- move    POWER confirm */
	{10846, 10874, 10901}, /* Vibrate on power-on (stock) */
	{10006, 10028, 10048}, /* WAITING FOR USB CABLE */
	{10073, 10098, 10121}, /* WALLPAPER & ACCENT THEME */
	{10144, 10150, 10158}, /* WALLS */
	{10178, 10191, 10213}, /* WIFI CORE ON */
	{10233, 10238, 10245}, /* WRAP */
	{10253, 10261, 10271}, /* YOU WIN */
};

void gfx_set_language(int lang)
{
	if (lang < 0 || lang > 2)
		lang = 0;
	g_language = lang;
	g_tr_last_en = 0;
	g_tr_last_lang = -1;
	g_tr_last_tr = 0;
}

int gfx_get_language(void)
{
	return g_language;
}

const char *nova_tr(const char *s)
{
	int lo = 0;
	int hi = (int)(sizeof(g_tr_table) / sizeof(g_tr_table[0])) - 1;

	if (!s || !g_language)
		return s;
	if (s == g_tr_last_en && g_language == g_tr_last_lang)
		return g_tr_last_tr;
	while (lo <= hi) {
		int mid = (lo + hi) >> 1;
		const char *key = g_tr_pool + g_tr_table[mid].en;
		int c = strcmp(s, key);
		if (c < 0) {
			hi = mid - 1;
		} else if (c > 0) {
			lo = mid + 1;
		} else {
			u16 off = (g_language == 1) ? g_tr_table[mid].es :
				g_tr_table[mid].pl;
			g_tr_last_en = s;
			g_tr_last_lang = g_language;
			g_tr_last_tr = off ? (g_tr_pool + off) : s;
			return g_tr_last_tr;
		}
	}
	return s;
}
int gfx_text_width(int scale, const char *s)
{
	s = nova_tr(s);
	if (!s || scale < 1)
		return 0;
	return (int)strlen(s) * 8 * scale;
}

static const unsigned char *nova_custom_glyph(unsigned char ch,
					      unsigned char out[16])
{
	const unsigned char *font = video_font_data();
	unsigned char base, kind;

	if (!font)
		return 0;
	switch (ch) {
	case 0xB5: base = 'A'; kind = 1; break; /* Á */
	case 0xD6: base = 'I'; kind = 1; break; /* Í */
	case 0xE0: base = 'O'; kind = 1; break; /* Ó */
	case 0xE9: base = 'U'; kind = 1; break; /* Ú */
	case 0xB8: base = 'C'; kind = 1; break; /* Ć */
	case 0xB9: base = 'c'; kind = 1; break; /* ć */
	case 0xBE: base = 'N'; kind = 1; break; /* Ń */
	case 0xBF: base = 'n'; kind = 1; break; /* ń */
	case 0xC0: base = 'S'; kind = 1; break; /* Ś */
	case 0xC1: base = 's'; kind = 1; break; /* ś */
	case 0xC2: base = 'Z'; kind = 1; break; /* Ź */
	case 0xC3: base = 'z'; kind = 1; break; /* ź */
	case 0xB6: base = 'A'; kind = 2; break; /* Ą */
	case 0xB7: base = 'a'; kind = 2; break; /* ą */
	case 0xBA: base = 'E'; kind = 2; break; /* Ę */
	case 0xBB: base = 'e'; kind = 2; break; /* ę */
	case 0xBC: base = 'L'; kind = 3; break; /* Ł */
	case 0xBD: base = 'l'; kind = 3; break; /* ł */
	case 0xC4: base = 'Z'; kind = 4; break; /* Ż */
	case 0xC5: base = 'z'; kind = 4; break; /* ż */
	case 0xB0:
		memset(out, 0, 16);
		out[1] = 0x18;
		out[2] = 0x24;
		out[3] = 0x24;
		out[4] = 0x18;
		return out;
	default: return 0;
	}
	memcpy(out, font + (unsigned int)base * 16u, 16);
	if (kind == 1) {
		if (base >= 'a') {
			out[3] |= 0x0C; out[4] |= 0x18;
		} else {
			out[0] |= 0x0C; out[1] |= 0x18;
		}
	} else if (kind == 2) {
		out[13] |= 0x10; out[14] |= 0x30; out[15] |= 0x20;
	} else if (kind == 3) {
		out[7] |= 0x0E; out[8] |= 0x1C;
	} else {
		if (base >= 'a') {
			out[3] |= 0x18; out[4] |= 0x18;
		} else {
			out[0] |= 0x18; out[1] |= 0x18;
		}
	}
	return out;
}

static void draw_glyph32(int x, int y, int scale, u32 fg, unsigned char ch)
{
	const unsigned char *font = video_font_data();
	unsigned char custom[16];
	const unsigned char *glyph;
	int row, col, dy, dx;
	u32 fg32 = 0xFF000000u | (fg & 0x00FFFFFFu);
	int gy0 = g_h, gy1 = 0;

	if (!font || x >= g_w || y >= g_h ||
	    x + 8 * scale <= 0 || y + 16 * scale <= 0)
		return;

	glyph = nova_custom_glyph(ch, custom);
	if (!glyph)
		glyph = font + (unsigned int)ch * 16u;
	for (row = 0; row < 16; row++) {
		unsigned char bits = glyph[row];
		if (!bits)
			continue;

		for (dy = 0; dy < scale; dy++) {
			int py = y + row * scale + dy;
			u32 *dst;

			if (py < g_clip_y0 || py >= g_clip_y1 ||
			    py < 0 || py >= g_h)
				continue;
			if (py < gy0) gy0 = py;
			if (py + 1 > gy1) gy1 = py + 1;

			dst = gfx_row_ptr(py);
			for (col = 0; col < 8; col++) {
				int px0;
				if (!(bits & (0x80u >> col)))
					continue;
				px0 = x + col * scale;
				if (px0 >= 0 && px0 + scale <= g_w) {
					for (dx = 0; dx < scale; dx++)
						dst[px0 + dx] = fg32;
				} else {
					for (dx = 0; dx < scale; dx++) {
						int px = px0 + dx;
						if (px >= 0 && px < g_w)
							dst[px] = fg32;
					}
				}
			}
		}
	}

	if (gy0 < gy1)
		gfx_mark_dirty(gy0, gy1);
}

static void gfx_draw_text_raw(int x, int y, int scale, u32 fg, const char *s)
{
	int i;

	if (!s || scale < 1)
		return;
	if (g_bpp != 4u) {
		video_draw_text_transparent(x, y, scale, fg, s);
		gfx_mark_dirty(y, y + 16 * scale);
		return;
	}

	for (i = 0; s[i]; i++)
		draw_glyph32(x + i * 8 * scale, y, scale, fg, (unsigned char)s[i]);
}

void gfx_draw_text(int x, int y, int scale, u32 fg, const char *s)
{
	gfx_draw_text_raw(x, y, scale, fg, nova_tr(s));
}

void gfx_draw_text_shadow(int x, int y, int scale, u32 fg, const char *s)
{
	int off = scale >= 3 ? 2 : 1;

	gfx_draw_text(x + off, y + off, scale, 0x050810, s);
	gfx_draw_text(x, y, scale, fg, s);
}

void gfx_draw_text_center(int cx, int y, int scale, u32 fg, const char *s)
{
	gfx_draw_text(cx - gfx_text_width(scale, s) / 2, y, scale, fg, s);
}

void gfx_draw_text_right(int rx, int y, int scale, u32 fg, const char *s)
{
	gfx_draw_text(rx - gfx_text_width(scale, s), y, scale, fg, s);
}

void gfx_draw_text_clip(int x, int y, int max_w, int scale, u32 fg, const char *s)
{
	char buf[96];
	int cw = 8 * scale;
	int max_ch, len;

	s = nova_tr(s);
	if (!s || scale < 1 || max_w < cw)
		return;
	max_ch = max_w / cw;
	if (max_ch >= (int)sizeof(buf))
		max_ch = (int)sizeof(buf) - 1;
	len = (int)strlen(s);
	if (len <= max_ch) {
		gfx_draw_text(x, y, scale, fg, s);
		return;
	}
	if (max_ch <= 2) {
		memcpy(buf, s, (size_t)max_ch);
		buf[max_ch] = '\0';
	} else {
		memcpy(buf, s, (size_t)(max_ch - 2));
		buf[max_ch - 2] = '.';
		buf[max_ch - 1] = '.';
		buf[max_ch] = '\0';
	}
	gfx_draw_text(x, y, scale, fg, buf);
}

static const char *gfx_text_fit_prepare(const char *s, int max_w, int *scale,
					char *buf, int bufsz)
{
	int len, max_ch;

	s = nova_tr(s);
	if (!s || *scale < 1 || max_w <= 0)
		return NULL;
	len = (int)strlen(s);
	while (*scale > 1 && len * 8 * (*scale) > max_w)
		(*scale)--;
	max_ch = max_w / (8 * (*scale));
	if (max_ch >= bufsz)
		max_ch = bufsz - 1;
	if (len <= max_ch)
		return s;
	if (max_ch <= 0)
		return NULL;
	if (max_ch <= 2) {
		memcpy(buf, s, (size_t)max_ch);
		buf[max_ch] = '\0';
	} else {
		memcpy(buf, s, (size_t)(max_ch - 2));
		buf[max_ch - 2] = '.';
		buf[max_ch - 1] = '.';
		buf[max_ch] = '\0';
	}
	return buf;
}

void gfx_draw_text_fit_center(int cx, int y, int max_w, int scale, u32 fg,
			      int shadow, const char *s)
{
	char buf[96];
	const char *out;
	int x, off;

	out = gfx_text_fit_prepare(s, max_w, &scale, buf, (int)sizeof(buf));
	if (!out)
		return;
	x = cx - (int)strlen(out) * 8 * scale / 2;
	if (shadow) {
		off = scale >= 3 ? 2 : 1;
		gfx_draw_text_raw(x + off, y + off, scale, 0x050810, out);
	}
	gfx_draw_text_raw(x, y, scale, fg, out);
}

void gfx_draw_text_fit_left(int x, int cy, int max_w, int scale, u32 fg,
			    const char *s)
{
	char buf[96];
	const char *out;

	out = gfx_text_fit_prepare(s, max_w, &scale, buf, (int)sizeof(buf));
	if (!out)
		return;
	gfx_draw_text_raw(x, cy - 8 * scale, scale, fg, out);
}

void gfx_draw_card(const struct nova_rect *r, int radius, int selected, int pressed)
{
	const struct nova_theme *t = gfx_theme();
	u32 top, bot, border;

	if (pressed) {
		top = t->accent_glow;
		bot = t->surface_sel;
		border = t->accent;
	} else if (selected) {
		top = t->surface_sel;
		bot = t->surface;
		border = t->accent;
	} else {
		top = t->surface_hi;
		bot = t->surface;
		border = t->border;
	}

	gfx_draw_shadow(r->x, r->y, r->w, r->h, radius, selected ? 6 : 4);
	gfx_fill_rrect_vgrad(r->x, r->y, r->w, r->h, radius, top, bot);
	gfx_stroke_rrect(r->x, r->y, r->w, r->h, radius, selected ? 2 : 1, border);
}

void gfx_draw_button(const struct nova_rect *r, const char *label, int scale,
		     int pressed, int accent, int disabled)
{
	const struct nova_theme *t = gfx_theme();
	int rad = r->h >= 90 ? 22 : (r->h >= 60 ? 16 : 12);
	u32 top, bot, border, fg;

	if (disabled) {
		top = t->surface;
		bot = t->bg_bot;
		border = t->border;
		fg = t->border_hi;
	} else if (pressed) {
		top = t->accent;
		bot = t->accent_dim;
		border = t->text;
		fg = t->bg_top;
	} else if (accent) {
		top = t->accent_glow;
		bot = t->surface_sel;
		border = t->accent;
		fg = t->text;
	} else {
		top = t->surface_hi;
		bot = t->surface;
		border = t->border_hi;
		fg = t->text;
	}

	gfx_fill_rrect_vgrad(r->x, r->y, r->w, r->h, rad, top, bot);
	gfx_stroke_rrect(r->x, r->y, r->w, r->h, rad, accent || pressed ? 2 : 1, border);
	if (label)
		gfx_draw_text_center(r->x + r->w / 2,
				     r->y + (r->h - 16 * scale) / 2,
				     scale, fg, label);
}

void gfx_draw_pill(int x, int y, int w, int h, u32 bg, u32 fg, const char *label, int scale)
{
	gfx_fill_rrect(x, y, w, h, h / 2, bg);
	if (label)
		gfx_draw_text_center(x + w / 2, y + (h - 16 * scale) / 2, scale, fg, label);
}

void gfx_draw_progress(int x, int y, int w, int h, int pct, u32 track, u32 fill)
{
	int fw;

	if (pct < 0) pct = 0;
	if (pct > 100) pct = 100;

	gfx_fill_rrect(x, y, w, h, h / 2, track);
	fw = (w * pct) / 100;
	if (fw > 0) {
		if (fw < h)
			fw = h;
		if (fw > w)
			fw = w;
		gfx_fill_rrect(x, y, fw, h, h / 2, fill);
	}
}

void gfx_draw_toggle(int x, int y, int w, int h, int on)
{
	const struct nova_theme *t = gfx_theme();
	int kr = (h - 10) / 2;
	int kx = on ? (x + w - kr - 5) : (x + kr + 5);

	gfx_fill_rrect(x, y, w, h, h / 2, on ? t->accent : t->border);
	gfx_fill_circle(kx, y + h / 2, kr, on ? t->bg_top : t->text_dim);
}

void gfx_draw_slider(int x, int y, int w, int h, int pct)
{
	const struct nova_theme *t = gfx_theme();
	int tr_h = 12;
	int tr_y = y + (h - tr_h) / 2;
	int kr = h / 2 - 4;
	int kx;

	if (pct < 0) pct = 0;
	if (pct > 100) pct = 100;
	if (kr < 12) kr = 12;

	gfx_draw_progress(x, tr_y, w, tr_h, pct, t->border, t->accent);
	kx = x + kr + ((w - 2 * kr) * pct) / 100;
	gfx_fill_circle(kx, y + h / 2, kr + 3, t->accent_glow);
	gfx_fill_circle(kx, y + h / 2, kr, t->text);
	gfx_fill_circle(kx, y + h / 2, kr / 2, t->accent);
}

void gfx_draw_icon(int icon, int cx, int cy, int sz, u32 color)
{
	int r = sz / 2;
	int s = sz / 4;
	int t = sz >= 48 ? 4 : 3;

	switch (icon) {
	case ICON_FASTBOOT:
		gfx_draw_line(cx + s / 2, cy - r + 2, cx - s, cy + 2, t, color);
		gfx_draw_line(cx - s, cy + 2, cx + s, cy + 2, t, color);
		gfx_draw_line(cx + s, cy + 2, cx - s / 2, cy + r - 2, t, color);
		break;

	case ICON_SYSTEM:
		gfx_draw_circle(cx, cy, r - 2, t, color);
		gfx_draw_line(cx - s / 2, cy - s, cx + s, cy, t, color);
		gfx_draw_line(cx + s, cy, cx - s / 2, cy + s, t, color);
		gfx_draw_line(cx - s / 2, cy - s, cx - s / 2, cy + s, t, color);
		break;

	case ICON_RECOVERY:
		gfx_stroke_rrect(cx - r + 4, cy - r + 4, sz - 8, sz - 8, 8, t, color);
		gfx_fill_rect(cx - s, cy - t / 2, s * 2, t, color);
		gfx_fill_rect(cx - t / 2, cy - s, t, s * 2, color);
		break;

	case ICON_NOVAOS:
		gfx_fill_rrect(cx - r + 4, cy - r + 4, r - 7, r - 7, 4, color);
		gfx_fill_rrect(cx + 3, cy - r + 4, r - 7, r - 7, 4, color);
		gfx_fill_rrect(cx - r + 4, cy + 3, r - 7, r - 7, 4, color);
		gfx_stroke_rrect(cx + 3, cy + 3, r - 7, r - 7, 4, 3, color);
		break;

	case ICON_INFO:
		gfx_draw_circle(cx, cy, r - 2, t, color);
		gfx_fill_circle(cx, cy - s, t, color);
		gfx_fill_rrect(cx - t / 2, cy - 2, t, s + 6, 2, color);
		break;

	case ICON_STORAGE:
		gfx_stroke_rrect(cx - r + 4, cy - r + 4, sz - 8, r - 4, 6, t, color);
		gfx_stroke_rrect(cx - r + 4, cy + 2, sz - 8, r - 6, 6, t, color);
		gfx_fill_circle(cx + r - 12, cy - r / 2 + 2, 3, color);
		gfx_fill_circle(cx + r - 12, cy + r / 2 - 1, 3, color);
		break;

	case ICON_LOGS:
		gfx_stroke_rrect(cx - r + 2, cy - r + 6, sz - 4, sz - 12, 6, t, color);
		gfx_draw_line(cx - s - 2, cy - 5, cx - 2, cy + 1, 3, color);
		gfx_draw_line(cx - 2, cy + 1, cx - s - 2, cy + 7, 3, color);
		gfx_fill_rect(cx + 4, cy + 5, s + 2, 3, color);
		break;

	case ICON_DIAG:
		gfx_stroke_rrect(cx - r + 2, cy - r + 6, sz - 4, sz - 12, 6, t, color);
		gfx_draw_line(cx - r + 8, cy + 2, cx - 8, cy + 2, 3, color);
		gfx_draw_line(cx - 8, cy + 2, cx - 2, cy - s, 3, color);
		gfx_draw_line(cx - 2, cy - s, cx + 4, cy + s, 3, color);
		gfx_draw_line(cx + 4, cy + s, cx + 10, cy + 2, 3, color);
		gfx_draw_line(cx + 10, cy + 2, cx + r - 8, cy + 2, 3, color);
		break;

	case ICON_CLOCK:
		gfx_draw_circle(cx, cy, r - 2, t, color);
		gfx_draw_line(cx, cy, cx, cy - r / 2 - 2, 3, color);
		gfx_draw_line(cx, cy, cx + r / 2 - 2, cy + 4, 3, color);
		gfx_fill_circle(cx, cy, 3, color);
		break;

	case ICON_CALC:
		gfx_stroke_rrect(cx - r + 4, cy - r + 2, sz - 8, sz - 4, 6, t, color);
		gfx_fill_rect(cx - s - 2, cy - r + 10, s * 2 + 4, 6, color);
		gfx_fill_circle(cx - s / 2 - 2, cy + 2, 3, color);
		gfx_fill_circle(cx + s / 2 + 2, cy + 2, 3, color);
		gfx_fill_circle(cx - s / 2 - 2, cy + s + 2, 3, color);
		gfx_fill_circle(cx + s / 2 + 2, cy + s + 2, 3, color);
		break;

	case ICON_PAINT:
		gfx_draw_circle(cx, cy, r - 3, t, color);
		gfx_fill_circle(cx - s / 2, cy - s / 2, 4, color);
		gfx_fill_circle(cx + s / 2, cy - s / 2, 4, color);
		gfx_fill_circle(cx - s / 2, cy + s / 2, 4, color);
		gfx_fill_circle(cx + s / 2, cy + s / 2, 5, color);
		break;

	case ICON_WIFI:
		gfx_fill_circle(cx, cy + r - 8, 5, color);
		gfx_draw_line(cx - s, cy + 4, cx, cy - 4, 3, color);
		gfx_draw_line(cx, cy - 4, cx + s, cy + 4, 3, color);
		gfx_draw_line(cx - r + 4, cy - 4, cx, cy - r + 8, 3, color);
		gfx_draw_line(cx, cy - r + 8, cx + r - 4, cy - 4, 3, color);
		break;

	case ICON_SNAKE:
		gfx_fill_rrect(cx - r + 4, cy - s - 4, sz - 12, 8, 4, color);
		gfx_fill_rrect(cx + r - 12, cy - s - 4, 8, s + 8, 4, color);
		gfx_fill_rrect(cx - r + 8, cy, sz - 12, 8, 4, color);
		gfx_fill_rrect(cx - r + 8, cy, 8, s + 6, 4, color);
		gfx_fill_circle(cx + r - 8, cy + s + 4, 5, 0xFF4757);
		break;

	case ICON_PACMAN: {
		int yk, xk;
		int pr = r - 3;

		for (yk = -pr; yk <= pr; yk++) {
			int ay = yk < 0 ? -yk : yk;
			for (xk = -pr; xk <= pr; xk++) {
				if (xk * xk + yk * yk <= pr * pr) {
					if (xk > 0 && ay * 10 < xk * 7)
						continue;
					gfx_put_pixel(cx - 3 + xk, cy + yk, 0xFACC15);
				}
			}
		}
		gfx_fill_circle(cx - 2, cy - pr / 2, 3, 0x0F172A);
		gfx_fill_circle(cx + pr / 2 + 2, cy, 4, 0xFFFFFF);
		gfx_fill_circle(cx + pr + 4, cy, 3, 0x38BDF8);
		break;
	}

	case ICON_2048:
		gfx_fill_rrect(cx - r + 4, cy - r + 4, r - 6, r - 6, 5, 0xFFF7ED);
		gfx_fill_rrect(cx + 2, cy - r + 4, r - 6, r - 6, 5, 0xFDE047);
		gfx_fill_rrect(cx - r + 4, cy + 2, r - 6, r - 6, 5, 0xFB923C);
		gfx_fill_rrect(cx + 2, cy + 2, r - 6, r - 6, 5, 0xFFFFFF);
		break;

	case ICON_SECURITY:
	case ICON_LOCK:
		gfx_draw_circle(cx, cy - s / 2 - 2, s, t, color);
		gfx_fill_rrect(cx - r + 6, cy - 2, sz - 12, r + 2, 6, color);
		gfx_fill_circle(cx, cy + s / 2 + 2, 4, 0x0B1324);
		break;

	case ICON_SETTINGS:
		gfx_fill_rect(cx - r + 4, cy - s - 2, sz - 8, 4, color);
		gfx_fill_rect(cx - r + 4, cy - 2, sz - 8, 4, color);
		gfx_fill_rect(cx - r + 4, cy + s - 2, sz - 8, 4, color);
		gfx_fill_circle(cx - s / 2, cy - s, 6, color);
		gfx_fill_circle(cx + s / 2, cy, 6, color);
		gfx_fill_circle(cx - s / 2 + 2, cy + s, 6, color);
		break;

	case ICON_POWER: {
		int a;
		int pr = r - 4;

		for (a = 6; a <= 54; a++) {
			int x0 = cx + (gfx_sin60(a) * pr) / 1024;
			int y0 = cy + 2 - (gfx_cos60(a) * pr) / 1024;
			gfx_fill_circle(x0, y0, t / 2 + 1, color);
		}
		gfx_fill_rrect(cx - t / 2, cy - r + 1, t, r + 1, 2, color);
		break;
	}

	case ICON_REBOOT:
		gfx_draw_circle(cx, cy, r - 4, t, color);
		gfx_draw_line(cx + r - 8, cy - s, cx + r - 2, cy, 3, color);
		gfx_draw_line(cx + r - 12, cy - 2, cx + r - 2, cy, 3, color);
		break;

	case ICON_BACK:
		gfx_draw_line(cx + 6, cy - s, cx - 6, cy, t, color);
		gfx_draw_line(cx - 6, cy, cx + 6, cy + s, t, color);
		break;

	case ICON_CHEVRON:
		gfx_draw_line(cx - 5, cy - s, cx + 6, cy, t, color);
		gfx_draw_line(cx + 6, cy, cx - 5, cy + s, t, color);
		break;

	default:
		break;
	}
}

int nova_battery_percent(int mv)
{
	if (mv <= 0)
		return -1;
	if (mv <= 3400)
		return 0;
	if (mv >= 4300)
		return 100;
	if (mv < 3680)
		return (mv - 3400) * 15 / 280;
	if (mv < 3850)
		return 15 + (mv - 3680) * 35 / 170;
	if (mv < 4100)
		return 50 + (mv - 3850) * 35 / 250;
	return 85 + (mv - 4100) * 15 / 200;
}

u32 nova_ram_total_mb(void)
{
	u64 total = 0;
	u32 i;

	if (!g_boot_arg)
		return 0;

	/* orig_dram_info is what the rest of LK trusts for the DRAM layout */
	for (i = 0; i < g_boot_arg->orig_dram_info.rank_num && i < 4; i++)
		total += g_boot_arg->orig_dram_info.rank_info[i].size;

	if (!total) {
		for (i = 0; i < g_boot_arg->dram_rank_num && i < 4; i++)
			total += g_boot_arg->dram_rank_size[i];
	}
	dprintf(CRITICAL, "ram: %u MB (ranks %u, tag ranks %u, tag0 0x%llx)\n",
		(u32)(total >> 20), g_boot_arg->orig_dram_info.rank_num,
		g_boot_arg->dram_rank_num, g_boot_arg->dram_rank_size[0]);

	return (u32)(total >> 20);
}

u32 nova_uptime_s(void)
{
	return (u32)(get_timer(0) / 1000);
}

void nova_fmt_hms(char *buf, int len, u32 s)
{
	snprintf(buf, len, "%02u:%02u:%02u", (unsigned)(s / 3600u),
		 (unsigned)((s / 60u) % 60u), (unsigned)(s % 60u));
}

void nova_fmt_size(char *buf, int len, u64 b)
{
	if (b >= (1ULL << 30))
		snprintf(buf, len, "%u.%u GB", (unsigned)(b >> 30),
			 (unsigned)(((b * 10ULL) >> 30) % 10ULL));
	else if (b >= (1ULL << 20))
		snprintf(buf, len, "%u MB", (unsigned)(b >> 20));
	else if (b >= (1ULL << 10))
		snprintf(buf, len, "%u KB", (unsigned)(b >> 10));
	else
		snprintf(buf, len, "%u B", (unsigned)b);
}

int nova_time_local(struct rtc_time *tm)
{
	struct novalk_prefs prefs;
	int off, total, day, mon, year;

	if (!tm)
		return 0;

	memset(tm, 0, sizeof(*tm));
	rtc_get_time(tm);
	if (!rtc_time_valid(tm))
		return 0;

	lockstore_get_prefs(&prefs);
	off = (int)prefs.tz_offset_min;
	total = (int)tm->tm_hour * 60 + (int)tm->tm_min + off;
	day = (int)tm->tm_mday;
	mon = (int)tm->tm_mon;
	year = (int)tm->tm_year;

	while (total < 0) {
		total += 24 * 60;
		day--;
		if (day < 1) {
			mon--;
			if (mon < 1) {
				mon = 12;
				year--;
			}
			day = rtc_days_in_month((unsigned)year, (unsigned)mon);
		}
	}
	while (total >= 24 * 60) {
		total -= 24 * 60;
		day++;
		if (day > rtc_days_in_month((unsigned)year, (unsigned)mon)) {
			day = 1;
			mon++;
			if (mon > 12) {
				mon = 1;
				year++;
			}
		}
	}

	tm->tm_hour = (u16)(total / 60);
	tm->tm_min = (u16)(total % 60);
	tm->tm_mday = (u16)day;
	tm->tm_mon = (u16)mon;
	tm->tm_year = (u16)year;
	return 1;
}

void nova_fmt_clock(char *buf, int len, const struct rtc_time *tm, int with_sec)
{
	struct novalk_prefs prefs;
	unsigned h;
	const char *ampm;

	if (!buf || len <= 0 || !tm)
		return;

	lockstore_get_prefs(&prefs);
	h = (unsigned)tm->tm_hour;
	if (prefs.clock_12h) {
		ampm = h < 12u ? " AM" : " PM";
		h %= 12u;
		if (h == 0u)
			h = 12u;
		if (with_sec)
			snprintf(buf, len, "%u:%02u:%02u%s", h,
				 (unsigned)tm->tm_min, (unsigned)tm->tm_sec,
				 ampm);
		else
			snprintf(buf, len, "%u:%02u%s", h,
				 (unsigned)tm->tm_min, ampm);
	} else if (with_sec) {
		snprintf(buf, len, "%02u:%02u:%02u", h,
			 (unsigned)tm->tm_min, (unsigned)tm->tm_sec);
	} else {
		snprintf(buf, len, "%02u:%02u", h, (unsigned)tm->tm_min);
	}
}

void nova_fmt_tz(char *buf, int len, int off_min)
{
	char sign = off_min < 0 ? '-' : '+';
	int a = off_min < 0 ? -off_min : off_min;

	if (!buf || len <= 0)
		return;
	snprintf(buf, len, "UTC%c%02d:%02d", sign, a / 60, a % 60);
}

static int g_status_bar_offset = -1;

int gfx_status_bar_offset(void)
{
	struct novalk_prefs p;

	if (g_status_bar_offset < 0) {
		lockstore_get_prefs(&p);
		if (p.status_bar_offset > 100)
			p.status_bar_offset = 100;
		g_status_bar_offset = (int)p.status_bar_offset;
	}
	return g_status_bar_offset;
}

void gfx_set_status_bar_offset(int off)
{
	if (off < 0)
		off = 0;
	if (off > 100)
		off = 100;
	g_status_bar_offset = off;
}

int gfx_status_bar_h(void)
{
	return NOVA_STATUS_BAR_BASE_H + gfx_status_bar_offset();
}

void gfx_draw_status_bar_ex(const char *title, int touch_ok, const char *clk_override)
{
	const struct nova_theme *t = gfx_theme();
	struct rtc_time tm;
	char clk[24];
	char bat[16];
	int mv, pct, chg;
	int bx, by, bw, bh, fill_w;
	int off = gfx_status_bar_offset();
	int bar_h = NOVA_STATUS_BAR_BASE_H + off;
	u32 bat_col;

	gfx_fill_rect(0, 0, g_w, bar_h, t->bar_bg);
	gfx_fill_rect(0, bar_h - 1, g_w, 1, t->border);

	if (clk_override) {
		snprintf(clk, sizeof(clk), "%s", clk_override);
	} else if (nova_time_local(&tm)) {
		nova_fmt_clock(clk, sizeof(clk), &tm, 0);
	} else {
		u32 up = nova_uptime_s();
		snprintf(clk, sizeof(clk), "%02u:%02u",
			 (unsigned)((up / 3600u) % 100u),
			 (unsigned)((up / 60u) % 60u));
	}
	gfx_draw_text(24, 16 + off, 2, t->text, clk);

	if (lockstore_enabled())
		gfx_fill_circle(24 + gfx_text_width(2, clk) + 18, 32 + off, 6, t->ok);

	if (title) {
		gfx_draw_text_center(g_w / 2, 16 + off, 2, t->text_dim, title);
	}

	mv = get_bat_volt(1);
	pct = nova_battery_percent(mv);
	chg = (pmic_chrdet_status() == KAL_TRUE);

	bw = 44;
	bh = 22;
	bx = g_w - 24 - bw - 4;
	by = off + (NOVA_STATUS_BAR_BASE_H - bh) / 2;

	if (pct < 0)
		pct = 50;
	bat_col = chg ? t->ok : (pct <= 15 ? t->danger : (pct <= 30 ? t->warn : t->accent));

	gfx_stroke_rrect(bx, by, bw, bh, 5, 2, t->text_dim);
	gfx_fill_rect(bx + bw, by + 6, 4, bh - 12, t->text_dim);
	fill_w = ((bw - 8) * pct) / 100;
	if (fill_w < 3 && pct > 0)
		fill_w = 3;
	if (fill_w > 0)
		gfx_fill_rrect(bx + 4, by + 4, fill_w, bh - 8, 2, bat_col);

	snprintf(bat, sizeof(bat), "%d%%%s", pct, chg ? "+" : "");
	gfx_draw_text_right(bx - 12, 16 + off, 2, chg ? t->ok : t->text, bat);

	if (touch_ok)
		gfx_fill_circle(bx - 12 - gfx_text_width(2, bat) - 18, 32 + off, 5, t->accent);
}

void gfx_draw_status_bar(const char *title, int touch_ok)
{
	gfx_draw_status_bar_ex(title, touch_ok, NULL);
}

void gfx_draw_app_header(const char *title, struct nova_rect *back_btn, int touch_ok)
{
	const struct nova_theme *t = gfx_theme();
	int hy = gfx_status_bar_h() + 16;

	gfx_clear_bg();
	gfx_draw_status_bar(NULL, touch_ok);

	back_btn->x = 24;
	back_btn->y = hy;
	back_btn->w = 136;
	back_btn->h = 58;
	gfx_draw_button(back_btn, NULL, 2, 0, 0, 0);
	gfx_draw_icon(ICON_BACK, back_btn->x + 30, back_btn->y + back_btn->h / 2, 24, t->accent);
	gfx_draw_text_fit_left(back_btn->x + 50, back_btn->y + back_btn->h / 2,
			     back_btn->x + back_btn->w - 8 - (back_btn->x + 50),
			     2, t->text, "BACK");

	gfx_draw_text_fit_center(g_w / 2, hy + 6,
				  g_w - 2 * (back_btn->x + back_btn->w + 12),
				  3, t->accent, 0, title);
	gfx_fill_hgrad(24, hy + 72, g_w - 48, 2, t->accent, t->border);
}
