#include <stdlib.h>
#include <string.h>
#include <printf.h>
#include <sys/types.h>
#include <platform/mt_typedefs.h>
#include <platform/boot_mode.h>
#include <platform/mtk_key.h>
#include <platform/mt_leds.h>
#include <platform/mt_gpt.h>
#include <platform/mt_rtc.h>
#include <platform/timer.h>
#include <platform/mt6370_pmu_fled.h>
#include <target/cust_key.h>
#include <boot_menu.h>
#include <log_store_lk.h>
#ifdef MTK_TPD_SUPPORT
#include <dev/tpd.h>
#include <target/cust_tpd.h>
#endif
#include "lock_store.h"
#include "nova_gfx.h"
#include "nova_input.h"
#include "nova_apps.h"

#ifndef MTK_PMIC_PWR_KEY
#define MTK_PMIC_PWR_KEY 8
#endif

extern char sn_buf[];
extern int get_bat_volt(int times);
extern int primary_display_get_programmed_refresh_centi(void);
extern unsigned get_unlocked_status(void);
extern kal_bool pmic_chrdet_status(void);
extern int partition_get_name(int index, char **p_name);
extern u64 partition_get_size(int index);
extern ssize_t partition_read(const char *part_name, off_t offset, u8 *data, size_t size);
extern const char *get_suffix(void);
extern int set_active_slot(const char *suffix);
extern int ram_console_pstore_info_safe(u32 *addr, u32 *size, u32 *console_size, u32 *pmsg_size);

static void app_frame_bg(const char *title, struct nova_rect *back_btn, int touch_ok)
{
	const struct nova_theme *t = gfx_theme();
	int hy = gfx_status_bar_h() + 14;

	gfx_draw_wallpaper();
	gfx_draw_status_bar(NULL, touch_ok);

	back_btn->x = 22;
	back_btn->y = hy;
	back_btn->w = 136;
	back_btn->h = 56;
	gfx_draw_glass_panel(back_btn, 18, 175, 0);
	gfx_draw_icon(ICON_BACK, back_btn->x + 28, back_btn->y + back_btn->h / 2, 22, t->accent);
	gfx_draw_text_fit_left(back_btn->x + 48, back_btn->y + back_btn->h / 2,
			      back_btn->x + back_btn->w - 8 - (back_btn->x + 48),
			      2, 0xFFFFFF, "BACK");

	gfx_draw_text_fit_center(gfx_width() / 2, hy + 5,
				 gfx_width() - 2 * (back_btn->x + back_btn->w + 12),
				 3, 0xFFFFFF, 1, title);
}

static int check_back(int ev, int x, int y, const struct nova_rect *back_btn)
{
	if (ev & NEV_PWR)
		return 1;
	if ((ev & NEV_TAP) && nova_inside(back_btn, x, y)) {
		nova_haptic_tick();
		return 1;
	}
	return 0;
}

static void info_preloader_fallback(char *out, int outsz)
{
	static const char tag[] = "MTK_BLOADER_INFO_";
	static const char *const parts[] = { "preloader", "preloader_a", "preloader_b" };
	static u8 chunk[4096] __attribute__((aligned(64)));
	int p, off, i, j, n;
	ssize_t rd, r2;

	out[0] = '\0';
	for (p = 0; p < 3; p++) {
		for (off = 0; off < 0x40000; off += sizeof(chunk)) {
			rd = partition_read(parts[p], off, chunk, sizeof(chunk));
			if (rd <= 0)
				break;
			for (i = 0; i + (int)sizeof(tag) - 1 <= rd; i++) {
				u8 name[48];

				if (memcmp(chunk + i, tag, sizeof(tag) - 1) != 0)
					continue;
				r2 = partition_read(parts[p], off + i + sizeof(tag) - 1,
						    name, sizeof(name) - 1);
				if (r2 <= 0)
					continue;
				n = 0;
				j = 0;
				while (j < r2 && name[j] >= 0x20 && name[j] < 0x7f)
					j++;
				while (j < r2 && (name[j] < 0x20 || name[j] >= 0x7f))
					j++;
				while (j < r2 && name[j] >= 0x20 && name[j] < 0x7f &&
				       n < outsz - 1)
					out[n++] = (char)name[j++];
				out[n] = '\0';
				if (n >= 4)
					return;
				out[0] = '\0';
			}
		}
	}
}

static void info_draw_all(struct nova_rect *back_btn, int touch_ok)
{
	const struct nova_theme *t = gfx_theme();
	int W = gfx_width();
	int mv = get_bat_volt(1);
	int pct = nova_battery_percent(mv);
	int chg = (pmic_chrdet_status() == KAL_TRUE);
	u32 ram = nova_ram_total_mb();
	unsigned unlocked = get_unlocked_status();
	struct rtc_time tm;
	struct nova_rect c1, c2, c3;
	char buf[48], pl[32];
	int y, i;

	app_frame_bg("SYSTEM INFO", back_btn, touch_ok);

	c1.x = 24; c1.y = 160; c1.w = W - 48; c1.h = 174;
	gfx_draw_glass_panel(&c1, 26, 185, 0);
	gfx_draw_text(c1.x + 24, c1.y + 18, 2, t->accent, "POWER & BATTERY");
	if (pct < 0)
		pct = 0;
	snprintf(buf, sizeof(buf), "%d%%", pct);
	gfx_draw_text_shadow(c1.x + 24, c1.y + 58, 4, chg ? t->ok : 0xFFFFFF, buf);
	snprintf(buf, sizeof(buf), "%d mV   %s", mv > 0 ? mv : 0,
		 chg ? "CHARGING" : "DISCHARGING");
	gfx_draw_text_right(c1.x + c1.w - 24, c1.y + 72, 2,
			    chg ? t->ok : t->text_dim, buf);
	gfx_draw_progress(c1.x + 24, c1.y + 136, c1.w - 48, 16, pct,
			  t->border, chg ? t->ok : t->accent);

	c2.x = 24; c2.y = 356; c2.w = W - 48; c2.h = 446;
	gfx_draw_glass_panel(&c2, 26, 180, 0);
	gfx_draw_text(c2.x + 24, c2.y + 18, 2, t->accent, "HARDWARE & PLATFORM");

	y = c2.y + 66;
	gfx_draw_text(c2.x + 24, y, 2, t->text_dim, "DEVICE");
	gfx_draw_text_right(c2.x + c2.w - 24, y, 2, 0xFFFFFF, COSMICLK_DEVICE_FULL);
	y += 50;

	gfx_draw_text(c2.x + 24, y, 2, t->text_dim, "SOC / REV");
	snprintf(buf, sizeof(buf), "MT6765  0x%04X / 0x%04X",
		 mt_get_chip_hw_ver(), mt_get_chip_sw_ver());
	gfx_draw_text_right(c2.x + c2.w - 24, y, 2, 0xFFFFFF, buf);
	y += 50;

	gfx_draw_text(c2.x + 24, y, 2, t->text_dim, "MEMORY");
	snprintf(buf, sizeof(buf), "%u MB RAM", (unsigned)ram);
	gfx_draw_text_right(c2.x + c2.w - 24, y, 2, 0xFFFFFF, buf);
	y += 50;

	gfx_draw_text(c2.x + 24, y, 2, t->text_dim, "BOOTLOADER");
	gfx_draw_text_right(c2.x + c2.w - 24, y, 2,
			    unlocked ? t->ok : t->warn,
			    unlocked ? "UNLOCKED" : "LOCKED");
	y += 50;

	pl[0] = '\0';
	if (g_boot_arg) {
		for (i = 0; i < (int)sizeof(pl) - 1 &&
			    i < (int)sizeof(g_boot_arg->pl_version) &&
			    g_boot_arg->pl_version[i] >= 0x20 &&
			    g_boot_arg->pl_version[i] < 0x7f; i++)
			pl[i] = (char)g_boot_arg->pl_version[i];
		pl[i] = '\0';
	}
	if (!pl[0])
		info_preloader_fallback(pl, sizeof(pl));
	gfx_draw_text(c2.x + 24, y, 2, t->text_dim, "PRELOADER");
	gfx_draw_text_right(c2.x + c2.w - 24, y, 2, 0xFFFFFF, pl[0] ? pl : "N/A");
	y += 50;

	gfx_draw_text(c2.x + 24, y, 2, t->text_dim, "SERIAL");
	gfx_draw_text_right(c2.x + c2.w - 24, y, 2, 0xFFFFFF,
			    (sn_buf[0] && strcmp(sn_buf, "0123456789ABCDEF") != 0) ?
			    sn_buf : "UNAVAILABLE");
	y += 50;

	gfx_draw_text(c2.x + 24, y, 2, t->text_dim, "DISPLAY");
	snprintf(buf, sizeof(buf), "%d x %d  %d%% BL",
		 W, gfx_height(), novalk_backlight_get_percent());
	gfx_draw_text_right(c2.x + c2.w - 24, y, 2, 0xFFFFFF, buf);

	c3.x = 24; c3.y = 824; c3.w = W - 48; c3.h = 310;
	gfx_draw_glass_panel(&c3, 26, 180, 0);
	gfx_draw_text(c3.x + 24, c3.y + 18, 2, t->accent, "RUNTIME & SECURITY");

	y = c3.y + 66;
	gfx_draw_text(c3.x + 24, y, 2, t->text_dim, "TOUCH IC");
#ifdef MTK_TPD_SUPPORT
	if (tpd_available()) {
		snprintf(buf, sizeof(buf), "%s  %s", tpd_name(),
			 tpd_get_diag()->handshake_ok ? "OK" : "ACTIVE");
		gfx_draw_text_right(c3.x + c3.w - 24, y, 2, t->ok, buf);
	} else {
		gfx_draw_text_right(c3.x + c3.w - 24, y, 2, t->danger, "OFFLINE");
	}
#else
	gfx_draw_text_right(c3.x + c3.w - 24, y, 2, t->text_dim, "DISABLED");
#endif
	y += 50;

	gfx_draw_text(c3.x + 24, y, 2, t->text_dim, "MENU LOCK");
	gfx_draw_text_right(c3.x + c3.w - 24, y, 2,
			    lockstore_enabled() ? t->ok : t->text_dim,
			    lockstore_enabled() ?
			    (lockstore_type() == LOCK_PATTERN ? "PATTERN" : "PIN") : "OFF");
	y += 50;

	gfx_draw_text(c3.x + 24, y, 2, t->text_dim, "UPTIME");
	nova_fmt_hms(buf, sizeof(buf), nova_uptime_s());
	gfx_draw_text_right(c3.x + c3.w - 24, y, 2, 0xFFFFFF, buf);
	y += 50;

	memset(&tm, 0, sizeof(tm));
	gfx_draw_text(c3.x + 24, y, 2, t->text_dim, "RTC CLOCK");
	if (nova_time_local(&tm)) {
		char clk[24];

		nova_fmt_clock(clk, sizeof(clk), &tm, 1);
		snprintf(buf, sizeof(buf), "%04u-%02u-%02u %s",
			 (unsigned)tm.tm_year, (unsigned)tm.tm_mon, (unsigned)tm.tm_mday,
			 clk);
		gfx_draw_text_right(c3.x + c3.w - 24, y, 2, t->accent, buf);
	} else {
		gfx_draw_text_right(c3.x + c3.w - 24, y, 2, t->danger, "OFFLINE");
	}
}

void nova_app_info(int touch_ok)
{
	struct nova_input in;
	struct nova_rect back_btn;
	int x = 0, y = 0, touching;
	ulong last = get_timer(0);

	nova_input_init(&in, touch_ok);
	info_draw_all(&back_btn, touch_ok);
	gfx_transition_slide(1);

	while (1) {
		int ev = nova_input_poll(&in, &x, &y, &touching);

		if (check_back(ev, x, y, &back_btn))
			return;
		if (get_timer(last) >= 1000) {
			last = get_timer(0);
			info_draw_all(&back_btn, touch_ok);
			gfx_present();
		}
		mdelay(10);
	}
}

#define PART_MAX	128
#define PART_ROW_H	64

#if NOVALK_DEBUG
static void storage_inspect_part(const char *name, u64 size, int touch_ok)
{
	static u8 dump[128] __attribute__((aligned(64)));
	struct nova_input in;
	struct nova_rect back_btn, meta, hex;
	int W = gfx_width();
	ssize_t rd;
	char buf[64];
	int r, c, x = 0, y = 0, touching;

	memset(dump, 0, sizeof(dump));
	rd = partition_read(name, 0, dump, sizeof(dump));

	app_frame_bg("INSPECT", &back_btn, touch_ok);

	meta.x = 24; meta.y = 160; meta.w = W - 48; meta.h = 220;
	gfx_draw_glass_panel(&meta, 24, 185, 1);
	gfx_draw_text(meta.x + 24, meta.y + 20, 3, gfx_theme()->accent, name);
	nova_fmt_size(buf, sizeof(buf), size);
	gfx_draw_text(meta.x + 24, meta.y + 84, 2, 0xFFFFFF, "SIZE");
	gfx_draw_text_right(meta.x + meta.w - 24, meta.y + 84, 2, 0xFFFFFF, buf);
	snprintf(buf, sizeof(buf), "%llu bytes", (unsigned long long)size);
	gfx_draw_text(meta.x + 24, meta.y + 126, 2, gfx_theme()->text_dim, "EXACT");
	gfx_draw_text_right(meta.x + meta.w - 24, meta.y + 126, 2, gfx_theme()->text_dim, buf);
	snprintf(buf, sizeof(buf), "%llu sectors (512B)", (unsigned long long)(size / 512ULL));
	gfx_draw_text(meta.x + 24, meta.y + 168, 2, gfx_theme()->text_dim, "BLOCKS");
	gfx_draw_text_right(meta.x + meta.w - 24, meta.y + 168, 2, gfx_theme()->text_dim, buf);

	hex.x = 24; hex.y = 404; hex.w = W - 48; hex.h = 620;
	gfx_draw_glass_panel(&hex, 24, 190, 0);
	gfx_draw_text(hex.x + 24, hex.y + 18, 2, gfx_theme()->accent,
		      "HEADER HEX DUMP (FIRST 128 BYTES)");

	if (rd <= 0) {
		gfx_draw_text_center(W / 2, hex.y + 260, 2, gfx_theme()->danger,
				     "Partition read unavailable");
	} else {
		for (r = 0; r < 16; r++) {
			char line[64];
			int o = 0;

			o += snprintf(line + o, sizeof(line) - o, "%02X: ", r * 8);
			for (c = 0; c < 8; c++)
				o += snprintf(line + o, sizeof(line) - o, "%02X ", dump[r * 8 + c]);
			o += snprintf(line + o, sizeof(line) - o, " ");
			for (c = 0; c < 8 && o < (int)sizeof(line) - 2; c++) {
				u8 v = dump[r * 8 + c];
				line[o++] = (v >= 0x20 && v < 0x7f) ? (char)v : '.';
			}
			line[o] = '\0';
			gfx_draw_text(hex.x + 24, hex.y + 68 + r * 32, 1, 0xE2ECFF, line);
		}
	}

	gfx_transition_slide(1);
	nova_input_init(&in, touch_ok);

	while (1) {
		int ev = nova_input_poll(&in, &x, &y, &touching);
		if (check_back(ev, x, y, &back_btn))
			return;
		mdelay(10);
	}
}
#endif

static void storage_draw_list(const struct nova_rect *card,
			      int count, char names[][28], char sizestr[][24],
			      int rows_vis, int scroll, int max_scroll,
			      const struct nova_theme *t)
{
	int rows_top = card->y + 14;
	int rows_bottom = rows_top + rows_vis * PART_ROW_H;
	int first = scroll / PART_ROW_H;
	int off = scroll % PART_ROW_H;
	int r;

	gfx_set_clip_y(rows_top, rows_bottom);
	for (r = 0; r <= rows_vis && first + r < count; r++) {
		int idx = first + r;
		int ry = rows_top + r * PART_ROW_H - off;
		int div_y = ry + PART_ROW_H - 2;

		if (ry + 14 >= rows_bottom)
			break;
		gfx_draw_text_clip(card->x + 26, ry + 14, 340, 2, 0xFFFFFF, names[idx]);
		gfx_draw_text_right(card->x + card->w - 44, ry + 14, 2, t->accent, sizestr[idx]);
		if (idx + 1 < count && div_y >= rows_top && div_y < rows_bottom)
			gfx_fill_rect(card->x + 24, div_y, card->w - 60, 1, t->border);
	}
	gfx_set_clip_y(0, gfx_height());

	if (count > rows_vis) {
		int sb_h = card->h - 48;
		int thumb_h = (sb_h * rows_vis) / count;
		int thumb_y = card->y + 24;

		if (thumb_h < 36) thumb_h = 36;
		if (max_scroll > 0)
			thumb_y += ((sb_h - thumb_h) * scroll) / max_scroll;
		gfx_fill_rrect(card->x + card->w - 18, card->y + 24,
			       6, sb_h, 3, t->border);
		gfx_fill_rrect(card->x + card->w - 18, thumb_y,
			       6, thumb_h, 3, t->accent);
	}
}

static int storage_clip_width(const char *s, int max_w, int scale)
{
	int cw = 8 * scale;
	int max_ch, len;

	if (!s || scale < 1 || max_w < cw)
		return 0;
	max_ch = max_w / cw;
	len = (int)strlen(s);
	if (len > max_ch)
		len = max_ch;
	return len * cw;
}

static void storage_restore_rect(const u32 *snap, const struct nova_rect *view,
				 int x, int y, int w, int h)
{
	int x0 = x, y0 = y, x1 = x + w, y1 = y + h;

	if (x0 < view->x) x0 = view->x;
	if (y0 < view->y) y0 = view->y;
	if (x1 > view->x + view->w) x1 = view->x + view->w;
	if (y1 > view->y + view->h) y1 = view->y + view->h;
	if (x0 >= x1 || y0 >= y1)
		return;
	gfx_restore_rect_stride(x0, y0, x1 - x0, y1 - y0,
				snap + (size_t)(y0 - view->y) * (size_t)view->w +
				(size_t)(x0 - view->x), view->w);
}

static void storage_erase_list(const struct nova_rect *card,
			       int count, char names[][28], char sizestr[][24],
			       int rows_vis, int scroll,
			       const struct nova_rect *view, const u32 *snap)
{
	int rows_top = card->y + 14;
	int rows_bottom = rows_top + rows_vis * PART_ROW_H;
	int first = scroll / PART_ROW_H;
	int off = scroll % PART_ROW_H;
	int r;

	for (r = 0; r <= rows_vis && first + r < count; r++) {
		int idx = first + r;
		int ry = rows_top + r * PART_ROW_H - off;
		int div_y = ry + PART_ROW_H - 2;
		int nw, sw;

		if (ry + 14 >= rows_bottom)
			break;
		nw = storage_clip_width(names[idx], 340, 2);
		if (nw > 0)
			storage_restore_rect(snap, view, card->x + 26, ry + 14,
					     nw, 32);
		sw = (int)strlen(sizestr[idx]) * 16;
		if (sw > 0)
			storage_restore_rect(snap, view,
					     card->x + card->w - 44 - sw,
					     ry + 14, sw, 32);
		if (idx + 1 < count && div_y >= rows_top && div_y < rows_bottom)
			storage_restore_rect(snap, view, card->x + 24, div_y,
					     card->w - 60, 1);
	}
}

void nova_app_storage(int touch_ok)
{
	static char names[PART_MAX][28];
	static char sizestr[PART_MAX][24];
	static u64 sizes[PART_MAX];
	struct nova_input in;
	struct nova_rect back_btn, list_card, up_btn, dn_btn, view;
	int W = gfx_width(), H = gfx_height();
	int count = 0, scroll = 0, max_scroll, rows_vis, i;
	int drag_y = 0, drag_scroll = 0, dragging = 0, drag_moved = 0;
	int drawn_scroll = 0;
	int up_dis, dn_dis, last_up_dis = 0, last_dn_dis = 0;
	int x = 0, y = 0, touching;
	u64 total = 0;
	char summary[48], tot[24];
	u32 *snap;

	for (i = 0; i < PART_MAX; i++) {
		char *nm = NULL;
		if (partition_get_name(i, &nm) != 0 || !nm)
			continue;
		snprintf(names[count], sizeof(names[count]), "%s", nm);
		sizes[count] = partition_get_size(i);
		if ((s64)sizes[count] < 0)
			sizes[count] = 0;
		nova_fmt_size(sizestr[count], sizeof(sizestr[count]), sizes[count]);
		total += sizes[count];
		count++;
	}

	nova_fmt_size(tot, sizeof(tot), total);
	snprintf(summary, sizeof(summary), "%d GPT partitions   Total %s", count, tot);

	list_card.x = 24;
	list_card.y = 216;
	list_card.w = W - 48;
	list_card.h = H - 366;
	rows_vis = (list_card.h - 24) / PART_ROW_H;
	max_scroll = count > rows_vis ? (count - rows_vis) * PART_ROW_H : 0;
	view.x = list_card.x + 20;
	view.y = list_card.y + 14;
	view.w = list_card.w - 24;
	view.h = list_card.h - 28;

	up_btn.w = dn_btn.w = 240;
	up_btn.h = dn_btn.h = 74;
	up_btn.y = dn_btn.y = H - 120;
	up_btn.x = W / 2 - 240 - 16;
	dn_btn.x = W / 2 + 16;

	nova_input_init(&in, touch_ok);
	snap = (u32 *)malloc((size_t)view.w * (size_t)view.h * 4u);

	for (i = 0; ; i++) {
		const struct nova_theme *t = gfx_theme();

		app_frame_bg("STORAGE", &back_btn, touch_ok);
		gfx_draw_text_center(W / 2, 166, 2, t->text_dim, summary);
		gfx_draw_glass_panel(&list_card, 26, 178, 0);
		if (snap)
			gfx_save_rect(view.x, view.y, view.w, view.h, snap);
		storage_draw_list(&list_card, count, names, sizestr, rows_vis,
				  scroll, max_scroll, t);
		drawn_scroll = scroll;
		up_dis = scroll <= 0;
		dn_dis = scroll >= max_scroll;
		gfx_draw_button(&up_btn, "PAGE UP", 2, 0, 0, up_dis);
		gfx_draw_button(&dn_btn, "PAGE DOWN", 2, 0, 0, dn_dis);
		last_up_dis = up_dis;
		last_dn_dis = dn_dis;

		if (i == 0)
			gfx_transition_slide(1);
		else
			gfx_present();

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);
			int dirty = 0;

			if (check_back(ev, x, y, &back_btn)) {
				gfx_sync_shadow();
				free(snap);
				return;
			}

			if (ev & NEV_VOLUP) {
				if (scroll > 0) {
					scroll -= PART_ROW_H;
					if (scroll < 0) scroll = 0;
					dirty = 1;
				}
			}
			if (ev & NEV_VOLDN) {
				if (scroll < max_scroll) {
					scroll += PART_ROW_H;
					if (scroll > max_scroll) scroll = max_scroll;
					dirty = 1;
				}
			}

			if (ev & NEV_PRESS) {
				if (nova_inside(&list_card, x, y)) {
					dragging = 1;
					drag_y = y;
					drag_scroll = scroll;
					drag_moved = 0;
				}
			}

			if (ev & NEV_TAP) {
				if (!dragging && nova_inside(&up_btn, x, y) && scroll > 0) {
					nova_haptic_tick();
					scroll -= (rows_vis - 1) * PART_ROW_H;
					if (scroll < 0) scroll = 0;
					dirty = 1;
				} else if (!dragging && nova_inside(&dn_btn, x, y) &&
					   scroll < max_scroll) {
					nova_haptic_tick();
					scroll += (rows_vis - 1) * PART_ROW_H;
					if (scroll > max_scroll) scroll = max_scroll;
					dirty = 1;
				} else if (dragging && !drag_moved &&
					   nova_inside(&list_card, x, y)) {
#if NOVALK_DEBUG
					int rows_top = list_card.y + 14;
					int rows_bottom = rows_top + rows_vis * PART_ROW_H;

					if (y >= rows_top && y < rows_bottom) {
						int first = scroll / PART_ROW_H;
						int off = scroll % PART_ROW_H;
						int slot = (y - rows_top + off) / PART_ROW_H;
						int idx = first + slot;

						if (slot >= 0 && slot < rows_vis && idx < count) {
							nova_haptic_tick();
							dragging = 0;
							storage_inspect_part(names[idx], sizes[idx],
									     touch_ok);
							nova_input_init(&in, touch_ok);
							i = 1;
							break;
						}
					}
#endif
				}
			}

			if (dragging && touching) {
				int dy = drag_y - y;
				int ns;

				if (dy > 8)
					dy -= 8;
				else if (dy < -8)
					dy += 8;
				else
					dy = 0;
				if (dy != 0)
					drag_moved = 1;
				ns = drag_scroll + dy;
				if (ns < 0) ns = 0;
				if (ns > max_scroll) ns = max_scroll;
				if (ns != scroll) {
					scroll = ns;
					dirty = 1;
				}
			} else if (!touching) {
				if (dragging) {
					dragging = 0;
					gfx_sync_shadow();
				}
			}

			if (dirty) {
				if (!snap || !(dragging && touching))
					break;
				gfx_set_direct(1);
				storage_erase_list(&list_card, count, names, sizestr,
						   rows_vis, drawn_scroll, &view, snap);
				storage_draw_list(&list_card, count, names, sizestr,
						  rows_vis, scroll, max_scroll, t);
				drawn_scroll = scroll;
				up_dis = scroll <= 0;
				dn_dis = scroll >= max_scroll;
				if (up_dis != last_up_dis || dn_dis != last_dn_dis) {
					gfx_draw_button(&up_btn, "PAGE UP", 2, 0, 0,
							up_dis);
					gfx_draw_button(&dn_btn, "PAGE DOWN", 2, 0, 0,
							dn_dis);
					last_up_dis = up_dis;
					last_dn_dis = dn_dis;
				}
				gfx_present();
				gfx_set_direct(0);
			}
			mdelay(dragging ? 1 : 8);
		}
	}
}

#if NOVALK_DEBUG
#define LOG_MAX_LINES	180
#define LOG_LINE_LEN	76

/* Parse the last 32 KiB of a text buffer into fixed-width lines. */
static int logs_parse(const char *p, u32 sz, char lines[LOG_MAX_LINES][LOG_LINE_LEN])
{
	int total = 0, col = 0;
	u32 pos = 0;

	if (!p || !sz)
		return 0;
	if (sz > 32768u)
		pos = sz - 32768u;

	while (pos < sz) {
		char ch = p[pos++];

		if (ch == '\r')
			continue;
		if (ch == '\n' || col >= LOG_LINE_LEN - 1) {
			if (col > 0) {
				lines[total % LOG_MAX_LINES][col] = '\0';
				total++;
				col = 0;
			}
			if (ch != '\n' && ch >= 0x20 && ch < 0x7f)
				lines[total % LOG_MAX_LINES][col++] = ch;
		} else if (ch >= 0x20 && ch < 0x7f) {
			lines[total % LOG_MAX_LINES][col++] = ch;
		}
	}
	if (col > 0) {
		lines[total % LOG_MAX_LINES][col] = '\0';
		total++;
	}
	return total;
}

/* Locate the last kernel boot record inside the ramoops region: from
 * its "Booting Linux"/"Linux version" line until the text runs into
 * the ring-buffer wrap (a long run of non-text bytes). The region tail
 * is usually a stale/garbage zone, so parsing the last bytes of the
 * whole region shows the wrong record. */
static int logs_boot_segment(const char *p, u32 sz, const char **seg,
			     u32 *seglen)
{
	static const char needle[] = "Linux version ";
	const char *hit = NULL;
	u32 i, start, end, bad;

	for (i = 0; i + sizeof(needle) - 1 <= sz; i++) {
		if (!memcmp(p + i, needle, sizeof(needle) - 1))
			hit = p + i;
	}
	if (!hit)
		return 0;

	start = (u32)(hit - p);
	while (start > 0 && p[start - 1] != '\n')
		start--;

	/* The next record slot starts with a DBGC dump header; kernel
	 * log text never contains that signature. Skip the first KiB so
	 * a header sitting just before the "Linux version" line (its
	 * own record header) is not mistaken for the record end. */
	end = sz;
	for (i = start + 1024; i + 4 <= sz; i++) {
		if (!memcmp(p + i, "DBGC", 4)) {
			end = i;
			break;
		}
	}

	bad = 0;
	for (i = start; i < end; i++) {
		unsigned char c = (unsigned char)p[i];

		if ((c >= 32 && c <= 126) || c == '\t' || c == '\n' || c == '\r')
			bad = 0;
		else if (++bad > 64)
			break;
	}
	end = i;
	if (end <= start)
		return 0;
	*seg = p + start;
	*seglen = end - start;
	return 1;
}

static int logs_load(int ramoops, char lines[LOG_MAX_LINES][LOG_LINE_LEN],
		     int *no_pstore)
{
	*no_pstore = 0;
	if (!ramoops) {
#ifdef LOG_STORE_SUPPORT
		u32 addr = current_buf_addr_get();
		u32 sz = current_buf_pl_lk_log_size_get();

		if (addr >= 0x40000000u && addr < 0xF0000000u && sz > 0 && sz <= 0x200000u)
			return logs_parse((const char *)(unsigned long)addr, sz, lines);
#endif
		return 0;
	}
	{
		u32 addr = 0, size = 0, console_size = 0, pmsg_size = 0;

		if (!ram_console_pstore_info_safe(&addr, &size,
						   &console_size, &pmsg_size) ||
		    !addr || !size) {
			*no_pstore = 1;
			return 0;
		}
		{
			const char *seg;
			u32 seglen;

			if (logs_boot_segment((const char *)(unsigned long)addr,
					      size, &seg, &seglen))
				return logs_parse(seg, seglen, lines);
		}
		return logs_parse((const char *)(unsigned long)addr, size, lines);
	}
}

void nova_app_logs(int touch_ok)
{
	static char lines[LOG_MAX_LINES][LOG_LINE_LEN];
	struct nova_input in;
	struct nova_rect back_btn, card, btn_up, btn_dn, btn_end, btn_src;
	int W = gfx_width(), H = gfx_height();
	int total = 0, top = 0, vis, first = 1;
	int use_ramoops = 0, no_pstore = 0;
	int x = 0, y = 0, touching;

	total = logs_load(use_ramoops, lines, &no_pstore);

	card.x = 20;
	card.y = 160;
	card.w = W - 40;
	card.h = H - 300;
	vis = (card.h - 32) / 24;

	btn_up.w = btn_dn.w = btn_end.w = 196;
	btn_up.h = btn_dn.h = btn_end.h = 72;
	btn_up.y = btn_dn.y = btn_end.y = H - 114;
	btn_up.x = 34;
	btn_dn.x = 34 + 196 + 32;
	btn_end.x = W - 34 - 196;

	btn_src.w = 168;
	btn_src.h = 56;
	btn_src.x = W - 24 - btn_src.w;
	btn_src.y = gfx_status_bar_h() + 14;

	{
		int stored = total > LOG_MAX_LINES ? LOG_MAX_LINES : total;
		top = stored > vis ? stored - vis : 0;
	}

	nova_input_init(&in, touch_ok);

	for (;;) {
		const struct nova_theme *t = gfx_theme();
		int stored = total > LOG_MAX_LINES ? LOG_MAX_LINES : total;
		int base = total > LOG_MAX_LINES ? (total - LOG_MAX_LINES) : 0;
		int r;

		app_frame_bg("BOOT LOGS", &back_btn, touch_ok);
		gfx_draw_text_center(W / 2, 140, 1, t->text_dim,
				     "Last kernel boot  -  download via USB: fastboot fetch ramoops");
		gfx_draw_button(&btn_src, use_ramoops ? "RAMOOPS" : "LK LOG", 2, 0,
				use_ramoops, 0);
		gfx_draw_glass_panel(&card, 22, 215, 0);

		if (stored == 0) {
			gfx_draw_text_center(W / 2, card.y + card.h / 2 - 16, 2,
					     no_pstore ? t->warn : t->text_dim,
					     no_pstore ? "RAMOOPS: NO PSTORE" :
					     "No RAM boot log available");
		} else {
			for (r = 0; r < vis && top + r < stored; r++) {
				const char *s = lines[(base + top + r) % LOG_MAX_LINES];
				u32 col = 0xD8E4F8;

				if (strstr(s, "ERR") || strstr(s, "FAIL") || strstr(s, "fail"))
					col = t->danger;
				else if (strstr(s, "COSMIC") || strstr(s, "BOOTMENU"))
					col = t->accent;
				else if (strstr(s, "OK") || strstr(s, "READY"))
					col = t->ok;

				gfx_draw_text_clip(card.x + 18, card.y + 18 + r * 24,
						   card.w - 36, 1, col, s);
			}
		}

		gfx_draw_button(&btn_up, "UP", 2, 0, 0, top <= 0);
		gfx_draw_button(&btn_dn, "DOWN", 2, 0, 0, top + vis >= stored);
		gfx_draw_button(&btn_end, "LATEST", 2, 0, 1, 0);

		if (first) {
			first = 0;
			gfx_transition_slide(1);
		} else {
			gfx_present();
		}

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);

			if (check_back(ev, x, y, &back_btn))
				return;
			if ((ev & NEV_VOLUP) && top > 0) {
				top = top > 8 ? top - 8 : 0;
				break;
			}
			if ((ev & NEV_VOLDN) && top + vis < stored) {
				top += 8;
				if (top + vis > stored) top = stored - vis;
				break;
			}
			if (ev & NEV_TAP) {
				if (nova_inside(&btn_up, x, y) && top > 0) {
					nova_haptic_tick();
					top -= vis - 4;
					if (top < 0) top = 0;
					break;
				}
				if (nova_inside(&btn_dn, x, y) && top + vis < stored) {
					nova_haptic_tick();
					top += vis - 4;
					if (top + vis > stored) top = stored - vis;
					break;
				}
				if (nova_inside(&btn_end, x, y)) {
					nova_haptic_tick();
					top = stored > vis ? stored - vis : 0;
					break;
				}
				if (nova_inside(&btn_src, x, y)) {
					int st;

					nova_haptic_tick();
					use_ramoops = !use_ramoops;
					total = logs_load(use_ramoops, lines,
							    &no_pstore);
					st = total > LOG_MAX_LINES ?
						 LOG_MAX_LINES : total;
					top = st > vis ? st - vis : 0;
					break;
				}
			}
			mdelay(10);
		}
	}
}
#endif /* NOVALK_DEBUG */

static void diag_display_test(int touch_ok)
{
	static const u32 cols[5] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF, 0x000000 };
	struct nova_input in;
	int W = gfx_width(), H = gfx_height();
	int mode = 0;
	int x = 0, y = 0, touching;

	nova_input_init(&in, touch_ok);

	while (mode < 7) {
		if (mode < 5) {
			gfx_fill_rect(0, 0, W, H, cols[mode]);
		} else if (mode == 5) {
			gfx_fill_vgrad(0, 0, W, H / 2, 0x2563EB, 0xEC4899);
			gfx_fill_vgrad(0, H / 2, W, H - H / 2, 0xEC4899, 0xFACC15);
		} else {
			int r, c;
			for (r = 0; r < H; r += 80)
				for (c = 0; c < W; c += 80)
					gfx_fill_rect(c, r, 80, 80,
						      (((r / 80) + (c / 80)) & 1) ? 0xFFFFFF : 0x111827);
		}
		gfx_draw_pill((W - 360) / 2, H - 120, 360, 56, 0x0B1324, 0xFFFFFF,
			      "TAP NEXT  -  POWER EXIT", 2);
		gfx_present_full();

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);
			if (ev & NEV_PWR)
				return;
			if (ev & (NEV_TAP | NEV_VOLUP | NEV_VOLDN)) {
				nova_haptic_tick();
				mode++;
				break;
			}
			mdelay(10);
		}
	}
}

static void diag_draw_torch_power(const struct nova_rect *card,
				  const struct nova_rect *slider, int pct,
				  u32 *snap)
{
	const struct nova_theme *t = gfx_theme();
	char b[32];

	gfx_draw_glass_panel(card, 26, 180, 0);
	gfx_draw_text(card->x + 26, card->y + 22, 2, t->accent,
		      "FLASHLIGHT POWER");
	if (snap)
		gfx_save_rect(card->x, card->y, card->w, card->h, snap);
	snprintf(b, sizeof(b), "%u%%", (unsigned)pct);
	gfx_draw_text_right(card->x + card->w - 24, card->y + 20, 2, 0xFFFFFF, b);
	gfx_draw_slider(slider->x, slider->y, slider->w, slider->h, pct);
}

void nova_app_diag(int touch_ok)
{
	struct nova_input in;
	struct nova_rect back_btn, tabs[3], canvas, btn_lcd, btn_vib, btn_torch, btn_clr;
	struct nova_rect torch_card, slider_torch;
	int W = gfx_width(), H = gfx_height();
	int tab = 0, first = 1;
	int torch_on = 0;
	int torch_pct = 100;
	int dragging_torch = 0;
	int px = -1, py = -1, last_x = -1, last_y = -1;
	int x = 0, y = 0, touching;
	ulong last_hw = 0;
	ulong last_hz = 0;
	int hz_now = 0, hz_min = 0, hz_max = 0;
	int i;
	u32 *snap_torch = NULL;

	for (i = 0; i < 3; i++) {
		tabs[i].w = (W - 48 - 24) / 3;
		tabs[i].h = 62;
		tabs[i].x = 24 + i * (tabs[i].w + 12);
		tabs[i].y = 158;
	}

	canvas.x = 24;
	canvas.y = 242;
	canvas.w = W - 48;
	canvas.h = H - 480;

	btn_clr.w = 240; btn_clr.h = 66;
	btn_clr.x = (W - 240) / 2; btn_clr.y = H - 110;

	btn_lcd.w = W - 96; btn_lcd.h = 110;
	btn_lcd.x = 48; btn_lcd.y = 320;

	btn_vib.w = W - 96; btn_vib.h = 110;
	btn_vib.x = 48; btn_vib.y = 740;

	btn_torch.w = W - 96; btn_torch.h = 110;
	btn_torch.x = 48; btn_torch.y = 870;

	torch_card.x = 24; torch_card.y = 1000;
	torch_card.w = W - 48; torch_card.h = 140;

	slider_torch.x = 48; slider_torch.y = 1056;
	slider_torch.w = W - 96; slider_torch.h = 64;

	nova_input_init(&in, touch_ok);
	snap_torch = (u32 *)malloc((size_t)(W - 48) * 140u * 4u);

	for (;;) {
		const struct nova_theme *t = gfx_theme();
		static const char *const tlbl[3] = { "TOUCH", "DISPLAY", "HARDWARE" };

		app_frame_bg("DIAGNOSTICS", &back_btn, touch_ok);
		for (i = 0; i < 3; i++)
			gfx_draw_button(&tabs[i], tlbl[i], 2, 0, i == tab, 0);

		if (tab == 0) {
			char l0[104], l1[104];

			gfx_draw_glass_panel(&canvas, 24, 195, 0);
			gfx_draw_text_center(W / 2, canvas.y + 20, 2, t->text_dim,
					     "Touch or drag anywhere inside box");
#ifdef MTK_TPD_SUPPORT
			tpd_diag_line(0, l0, sizeof(l0));
			tpd_diag_line(1, l1, sizeof(l1));
			gfx_draw_text_center(W / 2, canvas.y + canvas.h + 18, 2, t->accent, l0);
			gfx_draw_text_clip(24, canvas.y + canvas.h + 60, W - 48, 1, t->text_dim, l1);
#else
			(void)l0; (void)l1;
#endif
			gfx_draw_button(&btn_clr, "CLEAR CANVAS", 2, 0, 0, 0);
			px = -1; py = -1;
		} else if (tab == 1) {
			struct nova_rect card = { 24, 242, W - 48, 300 };
			char b[56];

			gfx_draw_glass_panel(&card, 26, 180, 0);
			gfx_draw_text_center(W / 2, 268, 2, t->text_dim,
					     "Full-screen RGB, gradient & grid check");
			gfx_draw_button(&btn_lcd, "START DISPLAY TEST", 3, 0, 1, 0);

			/* Panel refresh (centi-Hz programmed from the live
			 * LCM timings/PLL, re-read 1/s): current + min/max
			 * seen in this app session. The IRQ vsync measure
			 * returns 0 in the menu (direct-fb path), hence
			 * the programmed-rate helper. */
			if (!hz_now || get_timer(last_hz) >= 1000) {
				int hz = primary_display_get_programmed_refresh_centi();

				last_hz = get_timer(0);
				if (hz >= 1000 && hz <= 24000) {
					hz_now = hz;
					if (!hz_min || hz < hz_min)
						hz_min = hz;
					if (hz > hz_max)
						hz_max = hz;
				}
			}
			if (hz_now) {
				snprintf(b, sizeof(b), "Refresh: %d.%02d Hz",
					 hz_now / 100, hz_now % 100);
				gfx_draw_text(card.x + 28, card.y + 210, 2,
					      0xFFFFFF, b);
				snprintf(b, sizeof(b),
					 "Min %d.%02d Hz  Max %d.%02d Hz",
					 hz_min / 100, hz_min % 100,
					 hz_max / 100, hz_max % 100);
				gfx_draw_text(card.x + 28, card.y + 258, 2,
					      t->text_dim, b);
			} else {
				gfx_draw_text(card.x + 28, card.y + 210, 2,
					      t->danger, "Refresh: -- Hz");
			}
		} else {
			struct nova_rect card = { 24, 242, W - 48, 450 };
			int up_k = mtk_detect_key(MT65XX_MENU_SELECT_KEY);
			int dn_k = mtk_detect_key(MT65XX_MENU_OK_KEY);
			int pw_k = mtk_detect_key(MTK_PMIC_PWR_KEY);
			int mv = get_bat_volt(1);
			char b[48];

			gfx_draw_glass_panel(&card, 26, 180, 0);
			gfx_draw_text(card.x + 28, card.y + 24, 2, t->accent, "LIVE HARDWARE KEYS");
			gfx_draw_pill(card.x + 28, card.y + 76, 186, 62,
				      up_k ? t->ok : t->surface_hi, 0xFFFFFF, "VOL +", 2);
			gfx_draw_pill(card.x + 242, card.y + 76, 186, 62,
				      dn_k ? t->ok : t->surface_hi, 0xFFFFFF, "VOL -", 2);
			gfx_draw_pill(card.x + 456, card.y + 76, 186, 62,
				      pw_k ? t->ok : t->surface_hi, 0xFFFFFF, "POWER", 2);

			gfx_draw_text(card.x + 28, card.y + 188, 2, t->accent, "PMIC SENSORS");
			snprintf(b, sizeof(b), "Battery: %d mV (%d%%)", mv, nova_battery_percent(mv));
			gfx_draw_text(card.x + 28, card.y + 236, 2, 0xFFFFFF, b);
			snprintf(b, sizeof(b), "Charger: %s",
				 pmic_chrdet_status() == KAL_TRUE ? "CONNECTED" : "DISCONNECTED");
			gfx_draw_text(card.x + 28, card.y + 284, 2,
				      pmic_chrdet_status() == KAL_TRUE ? t->ok : t->text_dim, b);
			snprintf(b, sizeof(b), "Backlight DBV: %d%%", novalk_backlight_get_percent());
			gfx_draw_text(card.x + 28, card.y + 332, 2, 0xFFFFFF, b);

			gfx_draw_button(&btn_vib, "TEST HAPTIC MOTOR", 3, 0, 1, 0);

			gfx_draw_glass_panel(&btn_torch, 26, 180, 0);
			gfx_draw_text(btn_torch.x + 26, btn_torch.y + 22, 2, 0xFFFFFF,
				      "FLASHLIGHT");
			gfx_draw_text(btn_torch.x + 26, btn_torch.y + 58, 2, t->text_dim,
				      torch_on ?
				      "ON - tap to turn off" :
				      "OFF - tap to turn on");
			gfx_draw_toggle(btn_torch.x + btn_torch.w - 116,
					btn_torch.y + 30, 90, 48, torch_on);

			diag_draw_torch_power(&torch_card, &slider_torch,
					      torch_pct, snap_torch);
		}

		if (first) {
			first = 0;
			gfx_transition_slide(1);
		} else {
			gfx_present();
		}

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);

			if (check_back(ev, x, y, &back_btn)) {
				if (torch_on) {
					torch_on = 0;
					mt6370_fled_torch(0, 0);
				}
				free(snap_torch);
				return;
			}

			if (ev & NEV_PRESS) {
				if (tab == 2 && nova_inside(&slider_torch, x, y))
					dragging_torch = 1;
			}

			if (ev & NEV_TAP) {
				int switched = 0;
				for (i = 0; i < 3; i++) {
					if (nova_inside(&tabs[i], x, y) && i != tab) {
						if (torch_on) {
							torch_on = 0;
							mt6370_fled_torch(0, 0);
						}
						dragging_torch = 0;
						tab = i;
						nova_haptic_tick();
						switched = 1;
						break;
					}
				}
				if (switched)
					break;

				if (tab == 0 && nova_inside(&btn_clr, x, y)) {
					nova_haptic_tick();
					break;
				}
				if (tab == 1 && nova_inside(&btn_lcd, x, y)) {
					nova_haptic_tick();
					diag_display_test(touch_ok);
					nova_input_init(&in, touch_ok);
					break;
				}
				if (tab == 2 && nova_inside(&btn_vib, x, y)) {
					nova_haptic_pulse(90);
				}
				if (tab == 2 && nova_inside(&btn_torch, x, y)) {
					torch_on = !torch_on;
					mt6370_fled_torch(torch_on, torch_pct);
					nova_haptic_tick();
					break;
				}
			}

			if (dragging_torch && tab == 2) {
				if (touching) {
					int pct = ((x - slider_torch.x) * 100) /
						  slider_torch.w;
					if (pct < 5) pct = 5;
					if (pct > 100) pct = 100;
					if (pct != torch_pct) {
						torch_pct = pct;
						if (torch_on)
							mt6370_fled_torch(1, pct);
						if (!snap_torch)
							break;
						gfx_restore_rect(torch_card.x,
								 torch_card.y,
								 torch_card.w,
								 torch_card.h,
								 snap_torch);
						diag_draw_torch_power(&torch_card,
								      &slider_torch,
								      pct,
								      snap_torch);
						gfx_present();
					}
				} else {
					dragging_torch = 0;
				}
			}

			if (tab == 0 && touching && nova_inside(&canvas, x, y)) {
				char pt[40];

				if (px >= 0)
					gfx_draw_capsule(px, py, x, y, 5, t->accent);
				else
					gfx_fill_circle(x, y, 6, 0xFFFFFF);
				px = x;
				py = y;
				last_x = x;
				last_y = y;

				gfx_fill_rect(canvas.x + 12, canvas.y + canvas.h - 42,
					      canvas.w - 24, 34, 0x0B1324);
				snprintf(pt, sizeof(pt), "X=%d   Y=%d", last_x, last_y);
				gfx_draw_text_center(W / 2, canvas.y + canvas.h - 40, 2, 0xFFFFFF, pt);
				gfx_present();
			} else if (tab == 0 && !touching) {
				px = -1;
				py = -1;
			}

			if ((tab == 2 && get_timer(last_hw) >= 150) ||
			    (tab == 1 && get_timer(last_hz) >= 1000)) {
				last_hw = get_timer(0);
				break;
			}
			mdelay(8);
		}
	}
}

#define TZ_COUNT	(((NOVALK_TZ_MAX_MIN - NOVALK_TZ_MIN_MIN) / NOVALK_TZ_STEP_MIN) + 1)

static void nova_tz_picker(struct novalk_prefs *prefs, int touch_ok)
{
	struct nova_input in;
	struct nova_rect back_btn;
	const int cols = 4;
	const int rows = (TZ_COUNT + cols - 1) / cols;
	int W = gfx_width();
	int mx = 24, gap = 8, y0 = 200;
	int cw = (W - 2 * mx - (cols - 1) * gap) / cols;
	int ch = 76;
	int cur = ((int)prefs->tz_offset_min - NOVALK_TZ_MIN_MIN) / NOVALK_TZ_STEP_MIN;
	int x = 0, y = 0, touching, i;
	int first = 1;

	if (cur < 0)
		cur = 0;
	if (cur >= TZ_COUNT)
		cur = TZ_COUNT - 1;

	nova_input_init(&in, touch_ok);

	for (;;) {
		const struct nova_theme *t = gfx_theme();

		app_frame_bg("TIME ZONE", &back_btn, touch_ok);
		gfx_draw_text_center(W / 2, 156, 2, t->text_dim,
				     "RTC runs on UTC - select local offset");

		for (i = 0; i < TZ_COUNT; i++) {
			int r = i / cols, c = i % cols;
			int cx = mx + c * (cw + gap);
			int cy = y0 + r * (ch + gap);
			int off = NOVALK_TZ_MIN_MIN + i * NOVALK_TZ_STEP_MIN;
			int sel = (i == cur);
			char lab[16];

			nova_fmt_tz(lab, sizeof(lab), off);
			if (sel) {
				gfx_fill_rrect_vgrad(cx, cy, cw, ch, 20,
						     t->accent, t->accent_dim);
				gfx_stroke_rrect(cx, cy, cw, ch, 20, 3, 0xFFFFFF);
			} else {
				gfx_fill_rrect_vgrad(cx, cy, cw, ch, 20,
						     t->surface_hi, t->bg_bot);
				gfx_stroke_rrect(cx, cy, cw, ch, 20, 1, t->border);
			}
			gfx_draw_text(cx + (cw - gfx_text_width(2, lab)) / 2,
				      cy + (ch - 32) / 2, 2,
				      sel ? t->bg_top : 0xFFFFFF, lab);
		}

		gfx_draw_text_center(W / 2, y0 + rows * (ch + gap) + 16, 2,
				     t->text_dim, "Tap a zone to apply");

		if (first) {
			first = 0;
			gfx_transition_slide(1);
		} else {
			gfx_present();
		}

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);

			if (check_back(ev, x, y, &back_btn)) {
				nova_input_wait_release(touch_ok, 800);
				return;
			}

			if (ev & NEV_TAP) {
				for (i = 0; i < TZ_COUNT; i++) {
					int r = i / cols, c = i % cols;
					int cx = mx + c * (cw + gap);
					int cy = y0 + r * (ch + gap);

					if (x < cx || x >= cx + cw ||
					    y < cy || y >= cy + ch)
						continue;
					prefs->tz_offset_min = (s16)
						(NOVALK_TZ_MIN_MIN + i * NOVALK_TZ_STEP_MIN);
					lockstore_save_prefs(prefs);
					nova_haptic_confirm();
					nova_input_wait_release(touch_ok, 800);
					return;
				}
			}
			mdelay(10);
		}
	}
}

static int system_vib_level_disp(struct novalk_prefs *prefs)
{
	int lvl = novalk_boot_vib_level_eff(prefs);

	if (lvl)
		return lvl;
	return (prefs->boot_vib_level >= 15 && prefs->boot_vib_level <= 100) ?
		prefs->boot_vib_level : 15;
}

static void system_draw_vib_rows(struct novalk_prefs *prefs,
				 const struct nova_rect *slider_lvl,
				 const struct nova_rect *slider_ms)
{
	const struct nova_theme *t = gfx_theme();
	int off = prefs->boot_vib == NOVALK_BOOT_VIB_OFF;
	u32 col = off ? t->text_dim : 0xFFFFFF;
	int lvl = system_vib_level_disp(prefs);
	int ms = novalk_boot_vib_ms_eff(prefs);
	int pct_l = (lvl - 15) * 100 / 85;
	int pct_t = (ms - 10) * 100 / 290;
	char b[32];

	if (pct_l < 0) pct_l = 0;
	if (pct_l > 100) pct_l = 100;
	if (pct_t < 0) pct_t = 0;
	if (pct_t > 100) pct_t = 100;

	gfx_draw_text(slider_lvl->x, slider_lvl->y - 20, 2, col,
		      "Boot Vibration Level");
	snprintf(b, sizeof(b), "%u%%", (unsigned)lvl);
	gfx_draw_text_right(slider_lvl->x + slider_lvl->w, slider_lvl->y - 20,
			    2, col, b);
	gfx_draw_slider(slider_lvl->x, slider_lvl->y, slider_lvl->w,
			slider_lvl->h, pct_l);

	gfx_draw_text(slider_ms->x, slider_ms->y - 20, 2, col,
		      "Boot Vibration Time");
	snprintf(b, sizeof(b), "%u ms", (unsigned)ms);
	gfx_draw_text_right(slider_ms->x + slider_ms->w, slider_ms->y - 20,
			    2, col, b);
	gfx_draw_slider(slider_ms->x, slider_ms->y, slider_ms->w,
			slider_ms->h, pct_t);
}

static void nova_system_page(struct novalk_prefs *prefs, int touch_ok)
{
	struct nova_input in;
	struct nova_rect back_btn, lang_card, slot_card, esd_card, esd_toggle;
	struct nova_rect vib_card, vib_toggle, bv_band;
	struct nova_rect slider_bvl, slider_bvt;
	struct nova_rect lang_btn[3], slot_btn[2];
	u32 *snap_bv = NULL;
	const char *suf;
	int W = gfx_width();
	int x = 0, y = 0, touching, i;
	int first = 1, slot_err = 0;
	int dragging_bvl = 0, dragging_bvt = 0;
	int gap = 20, lw, sw;
	int active;
	char act[32];

	lang_card.x = 24; lang_card.y = 210; lang_card.w = W - 48; lang_card.h = 310;
	slot_card.x = 24; slot_card.y = 540; slot_card.w = W - 48; slot_card.h = 340;
	esd_card.x = 24; esd_card.y = 900; esd_card.w = W - 48; esd_card.h = 180;
	esd_toggle.x = esd_card.x + esd_card.w - 116;
	esd_toggle.y = esd_card.y + 30;
	esd_toggle.w = 90; esd_toggle.h = 48;
	vib_card.x = 24; vib_card.y = 1100; vib_card.w = W - 48; vib_card.h = 364;
	vib_toggle.x = vib_card.x + vib_card.w - 116;
	vib_toggle.y = vib_card.y + 30;
	vib_toggle.w = 90; vib_toggle.h = 48;
	bv_band.x = vib_card.x; bv_band.y = vib_card.y + 90;
	bv_band.w = W - 48; bv_band.h = 194;
	slider_bvl.x = 48; slider_bvl.y = vib_card.y + 118;
	slider_bvl.w = W - 96; slider_bvl.h = 64;
	slider_bvt.x = 48; slider_bvt.y = vib_card.y + 212;
	slider_bvt.w = W - 96; slider_bvt.h = 64;
	lw = (lang_card.w - 48 - 2 * gap) / 3;
	sw = (slot_card.w - 48 - gap) / 2;
	for (i = 0; i < 3; i++) {
		lang_btn[i].x = lang_card.x + 24 + i * (lw + gap);
		lang_btn[i].y = lang_card.y + 128;
		lang_btn[i].w = lw;
		lang_btn[i].h = 112;
	}
	for (i = 0; i < 2; i++) {
		slot_btn[i].x = slot_card.x + 24 + i * (sw + gap);
		slot_btn[i].y = slot_card.y + 128;
		slot_btn[i].w = sw;
		slot_btn[i].h = 112;
	}

	nova_input_init(&in, touch_ok);
	snap_bv = (u32 *)malloc((size_t)(W - 48) * 194u * 4u);

	suf = get_suffix();
	if (suf && (suf[0] == '_' || suf[0] == '-') &&
	    (suf[1] == 'a' || suf[1] == 'A'))
		active = 0;
	else if (suf && (suf[0] == '_' || suf[0] == '-') &&
		 (suf[1] == 'b' || suf[1] == 'B'))
		active = 1;
	else if (prefs->boot_slot <= 1)
		active = (int)prefs->boot_slot;
	else
		active = -1;

	for (;;) {
		const struct nova_theme *t = gfx_theme();

		app_frame_bg("SYSTEM", &back_btn, touch_ok);
		gfx_draw_text_center(W / 2, 156, 2, t->text_dim,
				     "Essential system options");

		gfx_draw_glass_panel(&lang_card, 26, 180, 0);
		gfx_draw_text(lang_card.x + 24, lang_card.y + 20, 2, t->accent,
			      "LANGUAGE");
		gfx_draw_text(lang_card.x + 24, lang_card.y + 58, 2, t->text_dim,
			      "Interface language");
		gfx_draw_button(&lang_btn[0], "English", 2, 0,
				prefs->language == 0, 0);
		gfx_draw_button(&lang_btn[1], "Espa\244ol", 2, 0,
				prefs->language == 1, 0);
		gfx_draw_button(&lang_btn[2], "Polski", 2, 0,
				prefs->language == 2, 0);
		gfx_draw_text_center(lang_card.x + lang_card.w / 2,
				     lang_card.y + 270, 1, t->text_dim,
				     "Choose the language for all CosmicLK menus");

		gfx_draw_glass_panel(&slot_card, 26, 180, 0);
		gfx_draw_text(slot_card.x + 24, slot_card.y + 20, 2, t->accent,
			      "BOOT SLOT");
		gfx_draw_text(slot_card.x + 24, slot_card.y + 58, 2, t->text_dim,
			      "Active A/B boot partition");
		if (active >= 0)
			snprintf(act, sizeof(act), "%s %c",
				 nova_tr("Active"), active ? 'B' : 'A');
		else
			snprintf(act, sizeof(act), "%s", nova_tr("Unknown"));
		gfx_draw_pill(slot_card.x + slot_card.w - 24 - 170,
			      slot_card.y + 18, 170, 48, t->accent, t->bg_top,
			      act, 2);
		gfx_draw_button(&slot_btn[0], "SLOT A", 2, 0, active == 0, 0);
		gfx_draw_button(&slot_btn[1], "SLOT B", 2, 0, active == 1, 0);
		if (slot_err)
			gfx_draw_text_center(W / 2, slot_card.y + slot_card.h - 64,
					     2, t->danger,
					     "Could not change boot slot");
		else
			gfx_draw_text_center(W / 2, slot_card.y + slot_card.h - 64,
					     2, t->text_dim,
					     "Changes persist across reboots");

		gfx_draw_glass_panel(&esd_card, 26, 180, 0);
		gfx_draw_text(esd_card.x + 26, esd_card.y + 22, 2, 0xFFFFFF, "ESD Check");
		gfx_draw_text(esd_card.x + 26, esd_card.y + 58, 2, t->text_dim,
			      "Fix panel flicker / black screen");
		gfx_draw_text(esd_card.x + 26, esd_card.y + 130, 2, t->text_dim,
			      "Reboot Android to apply");
		gfx_draw_toggle(esd_toggle.x, esd_toggle.y, esd_toggle.w,
				esd_toggle.h, prefs->esd_disable);

		gfx_draw_glass_panel(&vib_card, 26, 180, 0);
		gfx_draw_text(vib_card.x + 26, vib_card.y + 22, 2,
			      prefs->boot_vib == NOVALK_BOOT_VIB_OFF ?
			      t->text_dim : 0xFFFFFF, "Boot Vibration");
		gfx_draw_text(vib_card.x + 26, vib_card.y + 58, 2, t->text_dim,
			      "Vibrate on power-on (stock)");
		if (snap_bv)
			gfx_save_rect(bv_band.x, bv_band.y, bv_band.w, bv_band.h,
				      snap_bv);
		system_draw_vib_rows(prefs, &slider_bvl, &slider_bvt);
		gfx_draw_text(vib_card.x + 26, vib_card.y + 292, 2, t->text_dim,
			      "Requires Haptic Motor on");
		gfx_draw_toggle(vib_toggle.x, vib_toggle.y, vib_toggle.w,
				vib_toggle.h, prefs->boot_vib != NOVALK_BOOT_VIB_OFF);

		gfx_draw_text_center(W / 2, 1500, 2, t->text_dim,
				     lockstore_writable() ?
				     "Settings persist across reboots" :
				     "Session mode (flash read-only)");

		if (first) {
			first = 0;
			gfx_transition_slide(1);
		} else {
			gfx_present();
		}

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);

			if (check_back(ev, x, y, &back_btn)) {
				nova_input_wait_release(touch_ok, 800);
				free(snap_bv);
				return;
			}

			if (ev & NEV_PRESS) {
				if (nova_inside(&slider_bvl, x, y))
					dragging_bvl = 1;
				else if (nova_inside(&slider_bvt, x, y))
					dragging_bvt = 1;
			}

			if (ev & NEV_TAP) {
				int hit = 0;

				if (nova_inside(&vib_card, x, y) &&
				    !nova_inside(&slider_bvl, x, y) &&
				    !nova_inside(&slider_bvt, x, y) &&
				    !dragging_bvl && !dragging_bvt) {
					prefs->boot_vib =
						(prefs->boot_vib == NOVALK_BOOT_VIB_OFF) ?
						NOVALK_BOOT_VIB_ON : NOVALK_BOOT_VIB_OFF;
					lockstore_save_prefs(prefs);
					if (prefs->boot_vib != NOVALK_BOOT_VIB_OFF)
						nova_haptic_pulse_ex(novalk_boot_vib_ms_eff(prefs),
								     novalk_boot_vib_level_eff(prefs));
					else
						nova_haptic_tick();
					break;
				}

				if (nova_inside(&esd_card, x, y)) {
					prefs->esd_disable = prefs->esd_disable ? 0 : 1;
					lockstore_save_prefs(prefs);
					nova_haptic_tick();
					break;
				}

				for (i = 0; i < 3; i++) {
					if (!nova_inside(&lang_btn[i], x, y))
						continue;
					hit = 1;
					if (prefs->language != (u8)i) {
						prefs->language = (u8)i;
						gfx_set_language(i);
						lockstore_save_prefs(prefs);
					}
					nova_haptic_tick();
					break;
				}
				if (hit)
					break;

				for (i = 0; i < 2; i++) {
					if (!nova_inside(&slot_btn[i], x, y))
						continue;
					hit = 1;
					if (set_active_slot(i == 0 ? "_a" : "_b") == 0) {
						prefs->boot_slot = (u8)i;
						active = i;
						lockstore_save_prefs(prefs);
						slot_err = 0;
						nova_haptic_confirm();
					} else {
						slot_err = 1;
						nova_haptic_error();
					}
					break;
				}
				if (hit)
					break;
			}

			if (dragging_bvl) {
				if (touching) {
					int pct = ((x - slider_bvl.x) * 100) /
						  slider_bvl.w;
					int lvl;

					if (pct < 0) pct = 0;
					if (pct > 100) pct = 100;
					lvl = 15 + pct * 85 / 100;
					if (lvl != system_vib_level_disp(prefs)) {
						prefs->boot_vib_level = (u8)lvl;
						nova_haptic_pulse_ex(35, lvl);
						if (!snap_bv)
							break;
						gfx_restore_rect(bv_band.x, bv_band.y,
								 bv_band.w, bv_band.h,
								 snap_bv);
						system_draw_vib_rows(prefs, &slider_bvl,
								     &slider_bvt);
						gfx_present();
					}
				} else {
					dragging_bvl = 0;
					lockstore_save_prefs(prefs);
					if (prefs->boot_vib != NOVALK_BOOT_VIB_OFF)
						nova_haptic_pulse_ex(novalk_boot_vib_ms_eff(prefs),
								     novalk_boot_vib_level_eff(prefs));
				}
			}

			if (dragging_bvt) {
				if (touching) {
					int pct = ((x - slider_bvt.x) * 100) /
						  slider_bvt.w;
					int ms;

					if (pct < 0) pct = 0;
					if (pct > 100) pct = 100;
					ms = 10 + pct * 290 / 100;
					if (ms != novalk_boot_vib_ms_eff(prefs)) {
						prefs->boot_vib_ms = (u16)ms;
						if (!snap_bv)
							break;
						gfx_restore_rect(bv_band.x, bv_band.y,
								 bv_band.w, bv_band.h,
								 snap_bv);
						system_draw_vib_rows(prefs, &slider_bvl,
								     &slider_bvt);
						gfx_present();
					}
				} else {
					dragging_bvt = 0;
					lockstore_save_prefs(prefs);
					if (prefs->boot_vib != NOVALK_BOOT_VIB_OFF)
						nova_haptic_pulse_ex(novalk_boot_vib_ms_eff(prefs),
								     novalk_boot_vib_level_eff(prefs));
				}
			}
			mdelay(8);
		}
	}
}

static void nova_glow_page(struct novalk_prefs *prefs, int touch_ok)
{
	struct nova_input in;
	struct nova_rect back_btn, glow_card, glow_toggle;
	int W = gfx_width();
	int x = 0, y = 0, touching;
	int first = 1;

	glow_card.x = 24; glow_card.y = 210; glow_card.w = W - 48; glow_card.h = 180;
	glow_toggle.x = glow_card.x + glow_card.w - 116;
	glow_toggle.y = glow_card.y + 30;
	glow_toggle.w = 90; glow_toggle.h = 48;

	nova_input_init(&in, touch_ok);

	for (;;) {
		const struct nova_theme *t = gfx_theme();

		app_frame_bg("TITLE GLOW", &back_btn, touch_ok);
		gfx_draw_text_center(W / 2, 156, 2, t->text_dim,
				     "Pulsing light beside every title");

		gfx_draw_glass_panel(&glow_card, 26, 180, 0);
		gfx_draw_text(glow_card.x + 26, glow_card.y + 22, 2, 0xFFFFFF, "Title Glow");
		gfx_draw_text(glow_card.x + 26, glow_card.y + 58, 2, t->text_dim,
			      "Glow pulse beside every title");
		gfx_draw_text(glow_card.x + 26, glow_card.y + 130, 2, t->text_dim,
			      "No restart; applies instantly");
		gfx_draw_toggle(glow_toggle.x, glow_toggle.y, glow_toggle.w,
				glow_toggle.h, novalk_glow_enabled(prefs));

		if (first) {
			first = 0;
			gfx_transition_slide(1);
		} else {
			gfx_present();
		}

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);

			if (check_back(ev, x, y, &back_btn)) {
				nova_input_wait_release(touch_ok, 800);
				return;
			}

			if (ev & NEV_TAP) {
				if (nova_inside(&glow_card, x, y)) {
					prefs->title_glow = novalk_glow_enabled(prefs) ?
						NOVALK_GLOW_OFF : NOVALK_GLOW_ON;
					lockstore_save_prefs(prefs);
					nova_haptic_tick();
					break;
				}
			}

			mdelay(8);
		}
	}
}

static const char *const keyact_lbl[] = {
	"NONE", "SYSTEM", "RECOVERY", "FASTBOOT", "MENU"
};

/* Power alone is fixed (opens/confirms in the boot menu) unless the
 * POWER CONFIG danger toggle is armed, which makes the row below it
 * live; the Power+Vol combos held at power-on can always be remapped. */
static void nova_keys_page(struct novalk_prefs *prefs, int touch_ok)
{
	struct nova_input in;
	struct nova_rect back_btn, rows[5];
	u8 *field[4];
	int W = gfx_width();
	int first = 1, i;
	int x = 0, y = 0, touching;
	int save_failed = 0;

	static const char *const titles[5] = {
		"POWER CONFIG", "POWER", "POWER + VOL+", "POWER + VOL-",
		"POWER + VOL+ + VOL-"
	};
	static const char *const subs[5] = {
		"",
		"",
		"Held at power-on",
		"Held at power-on",
		"Both vols at power-on"
	};

	field[0] = &prefs->key_pwr;
	field[1] = &prefs->key_pwr_volup;
	field[2] = &prefs->key_pwr_voldn;
	field[3] = &prefs->key_pwr_both;

	for (i = 0; i < 5; i++) {
		rows[i].x = 24;
		rows[i].y = 186 + i * 108;
		rows[i].w = W - 48;
		rows[i].h = 92;
	}

	nova_input_init(&in, touch_ok);

	for (;;) {
		const struct nova_theme *t = gfx_theme();

		app_frame_bg("KEYS", &back_btn, touch_ok);
		gfx_draw_text_center(W / 2, 156, 2, t->text_dim,
				     "Action when keys are held at power-on");

		for (i = 0; i < 5; i++) {
			int dangerous = prefs->key_pwr_dangerous ? 1 : 0;
			const char *lbl = "FIXED";
			const char *sub = subs[i];
			u32 title_col = 0xFFFFFF;
			u32 pill_bg = t->accent;
			u32 pill_fg = t->bg_top;

			if (i == 0) {
				title_col = dangerous ? t->danger : 0xFFFFFF;
				sub = dangerous ?
					"ARMED - POWER row is live" :
					"Enables POWER remap below";
				lbl = dangerous ? "ON" : "OFF";
				pill_bg = dangerous ? t->danger : t->surface;
				pill_fg = dangerous ? 0xFFFFFF : t->text_dim;
			} else if (i == 1 && !dangerous) {
				title_col = t->text_dim;
				sub = "Fixed - opens menu";
				pill_bg = t->surface;
				pill_fg = t->text_dim;
			} else {
				int v = *field[i - 1];

				if (v >= NOVALK_KEYACT_COUNT)
					v = NOVALK_KEYACT_NONE;
				lbl = keyact_lbl[v];
				if (i == 1)
					sub = (v == NOVALK_KEYACT_SYSTEM) ?
						"Power-on skips menu (lock stays)" :
						"At power-on - DANGEROUS";
			}
			gfx_draw_glass_panel(&rows[i], 24, 180, 0);
			gfx_draw_text(rows[i].x + 26, rows[i].y + 16, 2,
				      title_col, titles[i]);
			gfx_draw_text(rows[i].x + 26, rows[i].y + 50, 2,
				      t->text_dim, sub);
			gfx_draw_pill(rows[i].x + rows[i].w - 176, rows[i].y + 20,
				      150, 52,
				      pill_bg, pill_fg, lbl, 2);
		}

		gfx_draw_text_center(W / 2, 740, 2, t->text_dim,
				     save_failed ?
				     "NOT SAVED - session only" :
				     (lockstore_writable() ?
				     "Settings persist across reboots" :
				     "Session only - flash read-only"));

		if (first) {
			first = 0;
			gfx_transition_slide(1);
		} else {
			gfx_present();
		}

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);

			if (check_back(ev, x, y, &back_btn)) {
				lockstore_save_prefs(prefs);
				nova_input_wait_release(touch_ok, 800);
				return;
			}

			if (ev & NEV_TAP) {
				int tapped = -1;

				if (nova_inside(&rows[0], x, y)) {
					int on = prefs->key_pwr_dangerous ? 0 : 1;

					prefs->key_pwr_dangerous = on ? 1 : 0;
					if (!on)
						prefs->key_pwr = NOVALK_KEYACT_NONE;
					if (lockstore_save_prefs(prefs) == 0) {
						save_failed = 0;
						if (on)
							nova_haptic_error();
						else
							nova_haptic_tick();
					} else {
						save_failed = 1;
						nova_haptic_error();
					}
					break;
				}
				if (nova_inside(&rows[1], x, y) &&
				    !prefs->key_pwr_dangerous) {
					nova_haptic_error();
				} else {
					for (i = 1; i < 5; i++) {
						if (nova_inside(&rows[i], x, y)) {
							tapped = i;
							break;
						}
					}
				}
				if (tapped > 0) {
					u8 *f = field[tapped - 1];
					int v = *f;

					if (v >= NOVALK_KEYACT_COUNT)
						v = NOVALK_KEYACT_NONE;
					*f = (u8)((v + 1) % NOVALK_KEYACT_COUNT);
					if (lockstore_save_prefs(prefs) == 0) {
						save_failed = 0;
						nova_haptic_tick();
					} else {
						save_failed = 1;
						nova_haptic_error();
					}
					break;
				}
			}
			mdelay(8);
		}
	}
}

static void settings_draw_bl(const struct nova_rect *card,
			     const struct nova_rect *slider, int pct)
{
	char b[32];

	snprintf(b, sizeof(b), "%u%%", (unsigned)pct);
	gfx_draw_text_right(card->x + card->w - 24, card->y + 20, 2, 0xFFFFFF, b);
	gfx_draw_slider(slider->x, slider->y, slider->w, slider->h, pct);
}

static int hp_snap(int lvl)
{
	static const int reps[9] = { 0, 15, 27, 39, 51, 63, 75, 87, 97 };
	int best = reps[0];
	int best_dist;
	int i;

	if (lvl < 0)
		lvl = 0;
	if (lvl > 100)
		lvl = 100;
	best_dist = lvl - best;
	if (best_dist < 0)
		best_dist = -best_dist;
	for (i = 1; i < 9; i++) {
		int d = lvl - reps[i];

		if (d < 0)
			d = -d;
		if (d < best_dist) {
			best_dist = d;
			best = reps[i];
		}
	}
	return best;
}

static void settings_draw_hp(const struct nova_rect *card,
			     const struct nova_rect *toggle,
			     const struct nova_rect *slider, int pct)
{
	char b[32];

	snprintf(b, sizeof(b), "%u%%", (unsigned)pct);
	gfx_draw_text_right(toggle->x - 16, card->y + 20, 2, 0xFFFFFF, b);
	gfx_draw_slider(slider->x, slider->y, slider->w, slider->h, pct);
}

static void settings_draw_sb(const struct nova_rect *card,
			     const struct nova_rect *slider, int px)
{
	char b[32];

	snprintf(b, sizeof(b), "%u PX", (unsigned)px);
	gfx_draw_text_right(card->x + card->w - 24, card->y + 20, 2, 0xFFFFFF, b);
	gfx_draw_slider(slider->x, slider->y, slider->w, slider->h, px);
}

void nova_app_settings(int touch_ok)
{
	struct novalk_prefs prefs;
	struct nova_input in;
	struct nova_rect back_btn, sw[NOVALK_THEME_COUNT];
	struct nova_rect slider_r, row_hap, row_tmo, row_diag, row_ab;
	struct nova_rect row_fmt, row_tz, sb_card, slider_sb;
	struct nova_rect toggle_hp, slider_hp, btn_sys, btn_glow, btn_keys, strip;
	u32 *snap_bl, *snap_hp, *snap_sb;
	int W = gfx_width(), H = gfx_height();
	int first = 1, i;
	int x = 0, y = 0, touching;
	int dragging_bl = 0;
	int dragging_sb = 0;
	int dragging_hp = 0;

	lockstore_get_prefs(&prefs);
	gfx_set_language(prefs.language);
	nova_haptic_set_level(prefs.haptic_level);

	for (i = 0; i < NOVALK_THEME_COUNT; i++) {
		int sw_w = (W - 96 - (NOVALK_THEME_COUNT - 1) * 8) /
			   NOVALK_THEME_COUNT;

		if (sw_w > 104)
			sw_w = 104;
		int gap = (W - 96 - NOVALK_THEME_COUNT * sw_w) / (NOVALK_THEME_COUNT - 1);
		sw[i].x = 48 + i * (sw_w + gap);
		sw[i].y = 256;
		sw[i].w = sw_w;
		sw[i].h = 104;
	}

	slider_r.x = 48; slider_r.y = 492; slider_r.w = W - 96; slider_r.h = 64;

	row_hap.x = 24; row_hap.y = 620; row_hap.w = W - 48; row_hap.h = 194;
	row_tmo.x = 24; row_tmo.y = 822; row_tmo.w = W - 48; row_tmo.h = 100;
	row_diag.x = 24; row_diag.y = 930; row_diag.w = W - 48; row_diag.h = 100;
	row_ab.x = 24; row_ab.y = 1038; row_ab.w = W - 48; row_ab.h = 100;
	row_fmt.x = 24; row_fmt.y = 1146; row_fmt.w = W - 48; row_fmt.h = 100;
	row_tz.x = 24; row_tz.y = 1254; row_tz.w = W - 48; row_tz.h = 100;
	sb_card.x = 24; sb_card.y = 1362; sb_card.w = W - 48; sb_card.h = 150;
	slider_sb.x = 48; slider_sb.y = 1434; slider_sb.w = W - 96; slider_sb.h = 64;
	toggle_hp.x = row_hap.x + row_hap.w - 24 - 90;
	toggle_hp.y = row_hap.y + 8;
	toggle_hp.w = 90; toggle_hp.h = 48;
	slider_hp.x = 48; slider_hp.y = 700; slider_hp.w = W - 96; slider_hp.h = 64;
	int bw = (W - 48 - 24) / 3;

	strip.x = 12;
	strip.y = H - 80;
	strip.w = W - 24;
	strip.h = 72;
	btn_sys.x = 24;
	btn_sys.y = H - 72;
	btn_sys.w = bw;
	btn_sys.h = 56;
	btn_glow.x = 24 + bw + 12;
	btn_glow.y = H - 72;
	btn_glow.w = bw;
	btn_glow.h = 56;
	btn_keys.x = 24 + 2 * (bw + 12);
	btn_keys.y = H - 72;
	btn_keys.w = bw;
	btn_keys.h = 56;

	snap_bl = (u32 *)malloc((size_t)(W - 48) * 194u * 4u);
	snap_hp = (u32 *)malloc((size_t)(W - 48) * 194u * 4u);
	snap_sb = (u32 *)malloc((size_t)(W - 48) * 170u * 4u);
	nova_input_init(&in, touch_ok);

	for (;;) {
		const struct nova_theme *t = gfx_theme();
		struct nova_rect theme_card = { 24, 160, W - 48, 232 };
		struct nova_rect bl_card = { 24, 412, W - 48, 194 };
		char b[32];

		app_frame_bg("SETTINGS", &back_btn, touch_ok);

		gfx_draw_glass_panel(&theme_card, 26, 180, 0);
		gfx_draw_text(theme_card.x + 24, theme_card.y + 20, 2, t->accent,
			      "WALLPAPER & ACCENT THEME");
		gfx_draw_text_right(theme_card.x + theme_card.w - 24, theme_card.y + 20,
				    2, 0xFFFFFF, t->name);
		for (i = 0; i < NOVALK_THEME_COUNT; i++) {
			const struct nova_theme *ti = gfx_theme_by_id(i);
			int sel = (i == (int)prefs.theme_id);

			gfx_fill_rrect_vgrad(sw[i].x, sw[i].y, sw[i].w, sw[i].h, 24,
					     ti->accent, ti->accent_dim);
			gfx_stroke_rrect(sw[i].x, sw[i].y, sw[i].w, sw[i].h, 24,
					 sel ? 4 : 1, sel ? 0xFFFFFF : ti->border_hi);
			if (sel)
				gfx_fill_circle(sw[i].x + sw[i].w / 2,
						sw[i].y + sw[i].h / 2, 12, 0xFFFFFF);
		}

		gfx_draw_glass_panel(&bl_card, 26, 180, 0);
		gfx_draw_text(bl_card.x + 24, bl_card.y + 20, 2, t->accent, "SCREEN BRIGHTNESS");
		if (snap_bl)
			gfx_save_rect(bl_card.x, bl_card.y, bl_card.w, bl_card.h, snap_bl);
		settings_draw_bl(&bl_card, &slider_r, (int)prefs.brightness);

		gfx_draw_glass_panel(&row_hap, 24, 180, 0);
		gfx_draw_text(row_hap.x + 24, row_hap.y + 20, 2, t->accent, "HAPTIC MOTOR");
		if (snap_hp)
			gfx_save_rect(row_hap.x, row_hap.y, row_hap.w, row_hap.h, snap_hp);
		gfx_draw_toggle(toggle_hp.x, toggle_hp.y, toggle_hp.w,
				toggle_hp.h, prefs.haptics);
		settings_draw_hp(&row_hap, &toggle_hp, &slider_hp,
				 (int)prefs.haptic_level);

		gfx_draw_glass_panel(&row_tmo, 24, 180, 0);
		gfx_draw_text(row_tmo.x + 26, row_tmo.y + 22, 2, 0xFFFFFF, "Auto-Boot Timer");
		gfx_draw_text(row_tmo.x + 26, row_tmo.y + 58, 2, t->text_dim,
			      "Boot Android automatically");
		if (prefs.boot_timeout)
			snprintf(b, sizeof(b), "%u SEC", (unsigned)prefs.boot_timeout);
		else
			snprintf(b, sizeof(b), "OFF");
		gfx_draw_pill(row_tmo.x + row_tmo.w - 140, row_tmo.y + 28, 114, 52,
			      prefs.boot_timeout ? t->accent : t->surface_hi,
			      prefs.boot_timeout ? t->bg_top : 0xFFFFFF, b, 2);

		gfx_draw_glass_panel(&row_diag, 24, 180, 0);
		gfx_draw_text(row_diag.x + 26, row_diag.y + 22, 2, 0xFFFFFF, "Boot Touch Diag");
		gfx_draw_text(row_diag.x + 26, row_diag.y + 58, 2, t->text_dim,
			      "Show sensor line on boot menu");
		gfx_draw_toggle(row_diag.x + row_diag.w - 116, row_diag.y + 30,
				90, 48, prefs.touch_diag);

		gfx_draw_glass_panel(&row_ab, 24, 180, 0);
		gfx_draw_text(row_ab.x + 26, row_ab.y + 22, 2, 0xFFFFFF,
			      "Auto-Boot Destination");
		gfx_draw_text(row_ab.x + 26, row_ab.y + 58, 2, t->text_dim,
			      "Destination when timer expires");
		snprintf(b, sizeof(b), "%s",
			 prefs.auto_boot_dest == NOVALK_AUTOBOOT_FASTBOOT ?
			 "FASTBOOT" : "SYSTEM");
		gfx_draw_pill(row_ab.x + row_ab.w - 176, row_ab.y + 28, 150, 52,
			      t->accent, t->bg_top, b, 2);

				gfx_draw_glass_panel(&row_fmt, 24, 180, 0);
		gfx_draw_text(row_fmt.x + 26, row_fmt.y + 22, 2, 0xFFFFFF, "Clock Format");
		gfx_draw_text(row_fmt.x + 26, row_fmt.y + 58, 2, t->text_dim,
			      "12-hour AM/PM or 24-hour");
		gfx_draw_pill(row_fmt.x + row_fmt.w - 24 - 168, row_fmt.y + 28,
			      168, 52,
			      prefs.clock_12h ? t->accent : t->surface_hi,
			      prefs.clock_12h ? t->bg_top : 0xFFFFFF,
			      prefs.clock_12h ? "12H AM/PM" : "24 HOUR", 2);

		gfx_draw_glass_panel(&row_tz, 24, 180, 0);
		gfx_draw_text(row_tz.x + 26, row_tz.y + 22, 2, 0xFFFFFF, "Time Zone");
		gfx_draw_text(row_tz.x + 26, row_tz.y + 58, 2, t->text_dim,
			      "Local offset from UTC");
		nova_fmt_tz(b, sizeof(b), prefs.tz_offset_min);
		gfx_draw_pill(row_tz.x + row_tz.w - 24 - 168, row_tz.y + 28,
			      168, 52, t->accent, t->bg_top, b, 2);

		gfx_draw_glass_panel(&sb_card, 26, 180, 0);
		gfx_draw_text(sb_card.x + 24, sb_card.y + 20, 2, t->accent, "TOP BAR OFFSET");
		if (snap_sb)
			gfx_save_rect(sb_card.x, sb_card.y, sb_card.w, sb_card.h, snap_sb);
		settings_draw_sb(&sb_card, &slider_sb, (int)prefs.status_bar_offset);

		/* Bottom nav bar; footer removed (band reused). */
		gfx_draw_glass_panel(&strip, 22, 175, 0);
		gfx_draw_glass_panel(&btn_sys, 18, 175, 0);
		gfx_draw_text_center(btn_sys.x + btn_sys.w / 2,
				     btn_sys.y + (btn_sys.h - 32) / 2,
				     2, t->accent, "SYS");
		gfx_draw_glass_panel(&btn_glow, 18, 175, 0);
		gfx_draw_text_center(btn_glow.x + btn_glow.w / 2,
				      btn_glow.y + (btn_glow.h - 32) / 2,
				      2, t->accent, "GLOW");
		gfx_draw_glass_panel(&btn_keys, 18, 175, 0);
		gfx_draw_text_center(btn_keys.x + btn_keys.w / 2,
				     btn_keys.y + (btn_keys.h - 32) / 2,
				     2, t->accent, "KEYS");

		if (first) {
			first = 0;
			gfx_transition_slide(1);
		} else {
			gfx_present();
		}

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);

			if (check_back(ev, x, y, &back_btn)) {
				lockstore_save_prefs(&prefs);
				free(snap_bl);
				free(snap_hp);
				free(snap_sb);
				return;
			}

			if (ev & NEV_PRESS) {
				if (nova_inside(&slider_r, x, y))
					dragging_bl = 1;
				else if (nova_inside(&slider_sb, x, y))
					dragging_sb = 1;
				else if (nova_inside(&slider_hp, x, y))
					dragging_hp = 1;
			}

			if (ev & NEV_TAP) {
				int changed = 0;

				if (nova_inside(&btn_sys, x, y)) {
					lockstore_save_prefs(&prefs);
					nova_haptic_tick();
					nova_system_page(&prefs, touch_ok);
					lockstore_get_prefs(&prefs);
					gfx_set_language(prefs.language);
					nova_haptic_set_enabled(prefs.haptics);
					nova_haptic_set_level(prefs.haptic_level);
					nova_input_init(&in, touch_ok);
					break;
				}

				if (nova_inside(&btn_glow, x, y)) {
					lockstore_save_prefs(&prefs);
					nova_haptic_tick();
					nova_glow_page(&prefs, touch_ok);
					lockstore_get_prefs(&prefs);
					gfx_set_language(prefs.language);
					nova_haptic_set_enabled(prefs.haptics);
					nova_haptic_set_level(prefs.haptic_level);
					nova_input_init(&in, touch_ok);
					break;
				}

				if (nova_inside(&btn_keys, x, y)) {
					lockstore_save_prefs(&prefs);
					nova_haptic_tick();
					nova_keys_page(&prefs, touch_ok);
					lockstore_get_prefs(&prefs);
					gfx_set_language(prefs.language);
					nova_haptic_set_enabled(prefs.haptics);
					nova_haptic_set_level(prefs.haptic_level);
					nova_input_init(&in, touch_ok);
					break;
				}

				for (i = 0; i < NOVALK_THEME_COUNT; i++) {
					if (nova_inside(&sw[i], x, y)) {
						prefs.theme_id = (u8)i;
						gfx_set_theme(i);
						lockstore_save_prefs(&prefs);
						nova_haptic_tick();
						changed = 1;
						break;
					}
				}
				if (changed)
					break;

				if (nova_inside(&toggle_hp, x, y)) {
					if (prefs.haptics) {
						prefs.haptics = 0;
						nova_haptic_set_enabled(0);
					} else {
						if (prefs.haptic_level == 0)
							prefs.haptic_level = 15;
						prefs.haptics = 1;
						nova_haptic_set_level(prefs.haptic_level);
						nova_haptic_set_enabled(1);
						nova_haptic_confirm();
					}
					lockstore_save_prefs(&prefs);
					break;
				} else if (nova_inside(&row_tmo, x, y)) {
					if (prefs.boot_timeout == 0) prefs.boot_timeout = 5;
					else if (prefs.boot_timeout == 5) prefs.boot_timeout = 10;
					else if (prefs.boot_timeout == 10) prefs.boot_timeout = 15;
					else prefs.boot_timeout = 0;
					nova_haptic_tick();
					lockstore_save_prefs(&prefs);
					break;
				} else if (nova_inside(&row_diag, x, y)) {
					prefs.touch_diag = prefs.touch_diag ? 0 : 1;
					nova_haptic_tick();
					lockstore_save_prefs(&prefs);
					break;
				} else if (nova_inside(&row_ab, x, y)) {
					prefs.auto_boot_dest = (u8)((prefs.auto_boot_dest + 1) %
								     NOVALK_AUTOBOOT_COUNT);
					nova_haptic_tick();
					lockstore_save_prefs(&prefs);
					break;
} else if (nova_inside(&row_fmt, x, y)) {
					prefs.clock_12h = prefs.clock_12h ? 0 : 1;
					nova_haptic_tick();
					lockstore_save_prefs(&prefs);
					break;
				} else if (nova_inside(&row_tz, x, y)) {
					nova_haptic_tick();
					nova_tz_picker(&prefs, touch_ok);
					lockstore_get_prefs(&prefs);
					nova_input_init(&in, touch_ok);
					break;
				}
			}

			if (dragging_bl) {
				if (touching) {
					int pct = 1 + ((x - slider_r.x) * 99) / slider_r.w;
					if (pct < 1) pct = 1;
					if (pct > 100) pct = 100;
					if (pct != (int)prefs.brightness) {
						prefs.brightness = (u8)pct;
						novalk_backlight_set_percent(pct);
						if (!snap_bl)
							break;
						gfx_restore_rect(bl_card.x, bl_card.y,
								 bl_card.w, bl_card.h, snap_bl);
						settings_draw_bl(&bl_card, &slider_r, pct);
						gfx_present();
					}
				} else {
					dragging_bl = 0;
					lockstore_save_prefs(&prefs);
				}
			}

			if (dragging_sb) {
				if (touching) {
					int px = ((x - slider_sb.x) * 100) / slider_sb.w;
					if (px < 0) px = 0;
					if (px > 100) px = 100;
					if (px != (int)prefs.status_bar_offset) {
						prefs.status_bar_offset = (u8)px;
						gfx_set_status_bar_offset(px);
						if (!snap_sb)
							break;
						gfx_restore_rect(sb_card.x, sb_card.y,
								 sb_card.w, sb_card.h, snap_sb);
						settings_draw_sb(&sb_card, &slider_sb, px);
						gfx_present();
					}
				} else {
					dragging_sb = 0;
					lockstore_save_prefs(&prefs);
					break;
				}
			}

			if (dragging_hp) {
				if (touching) {
					int pct = ((x - slider_hp.x) * 100) / slider_hp.w;
					if (pct < 0) pct = 0;
					if (pct > 100) pct = 100;
					pct = hp_snap(pct);
					if (pct != (int)prefs.haptic_level) {
						int was_zero = prefs.haptic_level == 0;

						prefs.haptic_level = (u8)pct;
						if (pct == 0) {
							prefs.haptics = 0;
							nova_haptic_set_level(0);
							nova_haptic_set_enabled(0);
						} else {
							nova_haptic_set_level(pct);
							if (was_zero) {
								prefs.haptics = 1;
								nova_haptic_set_enabled(1);
							}
							if (prefs.haptics)
								nova_haptic_tick();
						}
						if (!snap_hp)
							break;
						gfx_restore_rect(row_hap.x, row_hap.y,
								 row_hap.w, row_hap.h, snap_hp);
						gfx_draw_toggle(toggle_hp.x, toggle_hp.y,
								toggle_hp.w, toggle_hp.h,
								prefs.haptics);
						settings_draw_hp(&row_hap, &toggle_hp,
								 &slider_hp, pct);
						gfx_present();
					}
				} else {
					dragging_hp = 0;
					lockstore_save_prefs(&prefs);
				}
			}

			mdelay(6);
		}
	}
}

#if NOVALK_DEBUG
void nova_app_wifi(int touch_ok)
{
	static char lines[20][46];
	struct nova_input in;
	struct nova_rect back_btn, card, btn[4];
	int stage_ok[4] = { -1, -1, -1, -1 };
	const char *title = NULL;
	int W = gfx_width(), H = gfx_height();
	int count = 0, ran = 0, ok = 0, first = 1;
	int x = 0, y = 0, touching, i;

	card.x = 24;
	card.y = 228;
	card.w = W - 48;
	card.h = H - 560;

	for (i = 0; i < 4; i++) {
		btn[i].w = (W - 48 - 20) / 2;
		btn[i].h = 92;
		btn[i].x = 24 + (i % 2) * (btn[i].w + 20);
		btn[i].y = H - 252 + (i / 2) * 112;
	}

	nova_input_init(&in, touch_ok);

	for (;;) {
		const struct nova_theme *t = gfx_theme();
		static const char *const slbl[4] = {
			"STAGE 1: PROBE", "STAGE 2: MCU", "STAGE 3: BTIF", "STAGE 4: WIFI ON"
		};

		app_frame_bg("WI-FI CONSYS", &back_btn, touch_ok);

		for (i = 0; i < 4; i++) {
			int pw = (W - 48 - 36) / 4;
			int px = 24 + i * (pw + 12);
			char tag[12];
			u32 bg = stage_ok[i] == 1 ? t->ok :
				 (stage_ok[i] == 0 ? t->danger : t->surface_hi);
			u32 fg = stage_ok[i] >= 0 ? t->bg_top : t->text_dim;

			snprintf(tag, sizeof(tag), "S%d", i + 1);
			gfx_draw_pill(px, 160, pw, 48, bg, fg, tag, 2);
		}

		gfx_draw_glass_panel(&card, 24, 195, 0);
		if (!ran) {
			gfx_draw_text_center(W / 2, card.y + 42, 3, t->warn, "CONNSYS BRING-UP");
			gfx_draw_text_center(W / 2, card.y + 112, 2, 0xFFFFFF,
					     "S1  Power connectivity & read ID");
			gfx_draw_text_center(W / 2, card.y + 154, 2, 0xFFFFFF,
					     "S2  Load ROM patches & start MCU");
			gfx_draw_text_center(W / 2, card.y + 196, 2, 0xFFFFFF,
					     "S3  Open BTIF & send STP query");
			gfx_draw_text_center(W / 2, card.y + 238, 2, 0xFFFFFF,
					     "S4  Send WMT Wi-Fi FUNC_ON");
			gfx_draw_text_center(W / 2, card.y + 320, 2, t->danger,
					     "Hold POWER 10s if hardware stalls");
		} else {
			gfx_draw_text_center(W / 2, card.y + 22, 3, ok ? t->ok : t->danger, title);
			for (i = 0; i < count; i++) {
				u32 col = 0xE2ECFF;

				if (strstr(lines[i], "SUCCESS") || strstr(lines[i], "ALIVE") ||
				    strstr(lines[i], "READY") || strstr(lines[i], "ANSWERED") ||
				    strstr(lines[i], "POWERED ON"))
					col = t->ok;
				else if (strstr(lines[i], "FAIL") || strstr(lines[i], "TIMEOUT") ||
					 strstr(lines[i], "NO "))
					col = t->danger;
				gfx_draw_text_clip(card.x + 20, card.y + 84 + i * 32,
						   card.w - 40, 2, col, lines[i]);
			}
		}

		for (i = 0; i < 4; i++)
			gfx_draw_button(&btn[i], slbl[i], 2, 0, i == 3, 0);

		if (first) {
			first = 0;
			gfx_transition_slide(1);
		} else {
			gfx_present();
		}

		for (;;) {
			int ev = nova_input_poll(&in, &x, &y, &touching);
			int run = 0;

			if (check_back(ev, x, y, &back_btn))
				return;

			if (ev & NEV_TAP) {
				for (i = 0; i < 4; i++) {
					if (nova_inside(&btn[i], x, y)) {
						nova_haptic_tick();
						run = i + 1;
						break;
					}
				}
			}

			if (run) {
				gfx_draw_pill((W - 260) / 2, H - 318, 260, 48,
					      t->accent, t->bg_top, "RUNNING...", 2);
				gfx_present();

				count = 0;
				if (run == 1) {
					ok = novalk_consys_probe(lines, 20, &count);
					title = ok ? "CONNSYS ALIVE" : "NO VALID ID";
				} else if (run == 2) {
					ok = novalk_consys_stage2(lines, 20, &count);
					title = ok ? "MCU RUNNING" : "MCU NOT READY";
				} else if (run == 3) {
					ok = novalk_consys_stage3(lines, 20, &count);
					title = ok ? "MCU ANSWERED" : "NO ANSWER YET";
				} else {
					ok = novalk_consys_stage4(lines, 20, &count);
					title = ok ? "WIFI CORE ON" : "FUNC_ON FAILED";
				}
				stage_ok[run - 1] = ok ? 1 : 0;
				if (ok)
					nova_haptic_confirm();
				else
					nova_haptic_error();
				ran = 1;
				nova_input_init(&in, touch_ok);
				break;
			}

			mdelay(10);
		}
	}
}
#endif
