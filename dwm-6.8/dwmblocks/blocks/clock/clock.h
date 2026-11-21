#ifndef BLOCKS_CLOCK_H
#define BLOCKS_CLOCK_H

/* Clock block: single-header library. Include in any TU; all functions are
 * static inline and stateless except popup callbacks which use file-local
 * state (only meaningful in the TU that opens the popup). */

#include <langinfo.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "popup.h"

#define CLOCK_FMT "%H:%M"

struct Clock {
	int year, month;        /* month 0–11 */
	int today_y, today_m, today_d;
	unsigned int cellw, gridw;
};

static inline int
blk_clock_isleap(int y)
{
	return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static inline int
blk_clock_mdays(int y, int m)
{
	static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

	if (m == 1 && blk_clock_isleap(y))
		return 29;
	return d[m];
}

static inline int
blk_clock_week_start(void)
{
#ifdef _NL_TIME_FIRST_WEEKDAY
	const char *s = nl_langinfo(_NL_TIME_FIRST_WEEKDAY);

	if (s && s[0] >= 1 && s[0] <= 7)
		return s[0] - 1;
#endif
	return 0;
}

static inline int
blk_clock_first_wday(int y, int m)
{
	struct tm t = {
		.tm_year = y - 1900,
		.tm_mon = m,
		.tm_mday = 1,
		.tm_hour = 12,
		.tm_isdst = -1,
	};

	if (mktime(&t) == (time_t)-1)
		return 0;
	return t.tm_wday;
}

static inline int
blk_clock_grid_offset(struct Clock *c)
{
	return (blk_clock_first_wday(c->year, c->month) - blk_clock_week_start() + 7) % 7;
}

static inline int
blk_clock_week_rows(struct Clock *c)
{
	return (blk_clock_grid_offset(c) + blk_clock_mdays(c->year, c->month) + 6) / 7;
}

static inline void
blk_clock_twochar(const char *src, char *dst, size_t n)
{
	size_t i = 0, o = 0;
	int chars = 0;

	if (!n)
		return;
	while (src[i] && chars < 2 && o + 1 < n) {
		unsigned char c = (unsigned char)src[i];
		int len = 1;

		if ((c & 0x80) == 0)
			len = 1;
		else if ((c & 0xe0) == 0xc0)
			len = 2;
		else if ((c & 0xf0) == 0xe0)
			len = 3;
		else if ((c & 0xf8) == 0xf0)
			len = 4;
		if (o + (size_t)len >= n)
			break;
		memcpy(dst + o, src + i, (size_t)len);
		o += (size_t)len;
		i += (size_t)len;
		chars++;
	}
	dst[o] = '\0';
}

static inline void
blk_clock_set_today(struct Clock *c)
{
	time_t now = time(NULL);
	struct tm *t = localtime(&now);

	if (!t)
		return;
	c->today_y = t->tm_year + 1900;
	c->today_m = t->tm_mon;
	c->today_d = t->tm_mday;
}

static inline void
blk_clock_sync_size(Popup *p, struct Clock *c)
{
	Drw *drw = popup_drw(p);
	unsigned int pad = popup_pad(p) / 2;
	unsigned int space = drw_fontset_getwidth(drw, " ");

	c->cellw = drw_fontset_getwidth(drw, "00") + space;
	c->gridw = 7 * c->cellw;
	popup_set_size(p, c->gridw + 2 * pad, popup_rowh(p) * (unsigned)(2 + blk_clock_week_rows(c)));
}

static inline void
blk_clock_shift_month(Popup *p, struct Clock *c, int delta)
{
	c->month += delta;
	while (c->month < 0) {
		c->month += 12;
		c->year--;
	}
	while (c->month > 11) {
		c->month -= 12;
		c->year++;
	}
	blk_clock_sync_size(p, c);
	popup_redraw(p);
}

/* --- bar render --- */

static inline int
blk_clock_collect(struct Clock *c)
{
	blk_clock_set_today(c);
	c->year = c->today_y;
	c->month = c->today_m;
	return 0;
}

static inline int
blk_clock_render(char *buf, size_t n, const struct Clock *c)
{
	(void)c;
	time_t now;
	struct tm *t;

	now = time(NULL);
	t = localtime(&now);
	if (!t)
		return -1;
	if (strftime(buf, n, CLOCK_FMT, t) == 0)
		return -1;
	return (int)strlen(buf);
}

/* --- popup callbacks --- */

static struct Clock blk_clock_popup;
static unsigned int blk_clock_cellw, blk_clock_gridw;

static inline void
blk_clock_popup_sync_size(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int pad = popup_pad(p) / 2;
	unsigned int space = drw_fontset_getwidth(drw, " ");

	blk_clock_cellw = drw_fontset_getwidth(drw, "00") + space;
	blk_clock_gridw = 7 * blk_clock_cellw;
	popup_set_size(p, blk_clock_gridw + 2 * pad, popup_rowh(p) * (unsigned)(2 + blk_clock_week_rows(&blk_clock_popup)));
}

static inline void
blk_clock_popup_shift_month(Popup *p, int delta)
{
	blk_clock_popup.month += delta;
	while (blk_clock_popup.month < 0) {
		blk_clock_popup.month += 12;
		blk_clock_popup.year--;
	}
	while (blk_clock_popup.month > 11) {
		blk_clock_popup.month -= 12;
		blk_clock_popup.year++;
	}
	blk_clock_popup_sync_size(p);
	popup_redraw(p);
}

static inline void
blk_clock_on_setup(Popup *p)
{
	blk_clock_set_today(&blk_clock_popup);
	blk_clock_popup.year = blk_clock_popup.today_y;
	blk_clock_popup.month = blk_clock_popup.today_m;
	blk_clock_popup_sync_size(p);
}

static inline void
blk_clock_on_refresh(Popup *p)
{
	(void)p;
	blk_clock_set_today(&blk_clock_popup);
}

static inline void
blk_clock_on_draw(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int w = popup_w(p), h = popup_h(p), bh = popup_rowh(p);
	unsigned int pad = popup_pad(p) / 2;
	char title[64], cell[8], head[8];
	struct tm t = { .tm_year = blk_clock_popup.year - 1900, .tm_mon = blk_clock_popup.month, .tm_mday = 1 };
	int col, day, start, dim, y;
	int ws = blk_clock_week_start();

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, 0, 0, w, h, 1, 1);

	strftime(title, sizeof title, "%B %Y", &t);
	{
		unsigned int tw = drw_fontset_getwidth(drw, title);
		int tx = (int)(w - tw) / 2;

		if (tx < 0)
			tx = 0;
		drw_text(drw, tx, 0, w - (unsigned)tx, bh, 0, title, 0);
	}

	for (col = 0; col < 7; col++) {
		int wd = (ws + col) % 7;
		const char *ab = nl_langinfo(ABDAY_1 + wd);

		blk_clock_twochar(ab ? ab : "", head, sizeof head);
		drw_setscheme(drw, popup_scheme(p, PopupNorm));
		drw_text(drw, (int)(pad + col * blk_clock_cellw), (int)bh, blk_clock_cellw, bh, 0, head, 0);
	}

	start = blk_clock_grid_offset(&blk_clock_popup);
	dim = blk_clock_mdays(blk_clock_popup.year, blk_clock_popup.month);
	day = 1;
	for (y = 0; y < blk_clock_week_rows(&blk_clock_popup); y++) {
		for (col = 0; col < 7; col++) {
			int idx = y * 7 + col;
			int x = (int)(pad + col * blk_clock_cellw);
			int rowy = (int)bh * (2 + y);
			int today;

			if (idx < start || day > dim)
				continue;
			today = (blk_clock_popup.year == blk_clock_popup.today_y && blk_clock_popup.month == blk_clock_popup.today_m && day == blk_clock_popup.today_d);
			snprintf(cell, sizeof cell, "%2d", day);
			drw_setscheme(drw, popup_scheme(p, today ? PopupSel : PopupNorm));
			drw_text(drw, x, rowy, blk_clock_cellw, bh, 0, cell, 0);
			day++;
		}
	}
}

static inline void
blk_clock_on_key(Popup *p, XKeyEvent *ev)
{
	char buf[32];
	KeySym ksym = NoSymbol;
	Status status;

	popup_lookup(p, ev, buf, sizeof buf, &ksym, &status);
	if (ev->state & ControlMask) {
		switch (ksym) {
		case XK_c:
		case XK_g:
			ksym = XK_Escape;
			break;
		case XK_n:
			ksym = XK_Right;
			break;
		case XK_p:
			ksym = XK_Left;
			break;
		default:
			return;
		}
	}
	switch (ksym) {
	case XK_Escape:
		popup_close(p);
		break;
	case XK_Left:
	case XK_p:
		blk_clock_popup_shift_month(p, -1);
		break;
	case XK_Right:
	case XK_n:
		blk_clock_popup_shift_month(p, 1);
		break;
	case XK_Home:
		blk_clock_popup.year = blk_clock_popup.today_y;
		blk_clock_popup.month = blk_clock_popup.today_m;
		blk_clock_popup_sync_size(p);
		popup_redraw(p);
		break;
	}
}

static inline const PopupCfg *
blk_clock_popup_cfg(void)
{
	static const PopupCfg cfg = {
		.name = "clock",
		.setup = blk_clock_on_setup,
		.refresh = blk_clock_on_refresh,
		.draw = blk_clock_on_draw,
		.key = blk_clock_on_key,
	};
	return &cfg;
}

#endif /* BLOCKS_CLOCK_H */
