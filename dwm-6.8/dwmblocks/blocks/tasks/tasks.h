#ifndef BLOCKS_TASKS_H
#define BLOCKS_TASKS_H

/* Tasks block: single-header library. */

#define _GNU_SOURCE

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <X11/keysym.h>

#include "popup.h"

#define TASK_MAX 64
#define TASK_TEXT_MAX 256
#define TASK_WIN_W 360
#define TASK_ROWS 12

static const char *TASK_ICON = "";
static const char *TASK_OPEN = "⚬";
static const char *TASK_DONE = "";
static const char *TASK_CLOSE = "";
static const char *TASK_FILE_REL = "dwm/tasks";

struct Task {
	int done;
	char *text;
};

struct Tasks {
	struct Task tasks[TASK_MAX];
	int ntasks;
	int view[TASK_MAX];
	int nview;
	int sel;
	int scroll;
	int vis;
	unsigned int closew;
	char input[TASK_TEXT_MAX];
	size_t cursor;
	Popup *cur;
};

static inline int
blk_tasks_task_path(struct Tasks *t, char *buf, size_t n)
{
	(void)t;
	const char *data = getenv("XDG_DATA_HOME");
	const char *home = getenv("HOME");
	int r;

	if (data && data[0])
		r = snprintf(buf, n, "%s/%s", data, TASK_FILE_REL);
	else if (home && home[0])
		r = snprintf(buf, n, "%s/.config/local/share/%s", home, TASK_FILE_REL);
	else
		return -1;
	if (r < 0 || (size_t)r >= n)
		return -1;
	return 0;
}

static inline int
blk_tasks_ensure_dir(struct Tasks *t)
{
	char path[PATH_MAX], *slash, *p;

	(void)t;
	if (blk_tasks_task_path(t, path, sizeof path) < 0)
		return -1;
	slash = strrchr(path, '/');
	if (!slash)
		return -1;
	*slash = '\0';
	for (p = path + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		mkdir(path, 0755);
		*p = '/';
	}
	if (mkdir(path, 0755) < 0 && errno != EEXIST)
		return -1;
	return 0;
}

static inline int
blk_tasks_count_open(struct Tasks *t)
{
	char path[PATH_MAX], line[TASK_TEXT_MAX + 8];
	FILE *f;
	int n = 0;

	(void)t;
	if (blk_tasks_task_path(t, path, sizeof path) < 0)
		return 0;
	f = fopen(path, "r");
	if (!f)
		return 0;
	while (fgets(line, sizeof line, f)) {
		size_t len = strlen(line);

		while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
			line[--len] = '\0';
		if (line[0] == '0' && line[1] == '\t' && line[2])
			n++;
	}
	fclose(f);
	return n;
}

static inline void
blk_tasks_load_tasks(struct Tasks *t)
{
	char path[PATH_MAX], line[TASK_TEXT_MAX + 8];
	FILE *f;

	if (blk_tasks_task_path(t, path, sizeof path) < 0)
		return;
	t->ntasks = 0;
	f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof line, f) && t->ntasks < TASK_MAX) {
		size_t n = strlen(line);

		while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
			line[--n] = '\0';
		if ((line[0] != '0' && line[0] != '1') || line[1] != '\t' || !line[2])
			continue;
		t->tasks[t->ntasks].done = line[0] == '1';
		t->tasks[t->ntasks].text = strdup(line + 2);
		if (!t->tasks[t->ntasks].text)
			break;
		t->ntasks++;
	}
	fclose(f);
}

static inline void
blk_tasks_save_tasks(struct Tasks *t)
{
	char path[PATH_MAX], tmp[PATH_MAX + 8];
	FILE *f;
	int i;

	if (blk_tasks_task_path(t, path, sizeof path) < 0 || blk_tasks_ensure_dir(t) < 0)
		return;
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	f = fopen(tmp, "w");
	if (!f)
		return;
	for (i = 0; i < t->ntasks; i++)
		fprintf(f, "%d\t%s\n", t->tasks[i].done, t->tasks[i].text);
	if (fclose(f) != 0) {
		unlink(tmp);
		return;
	}
	if (rename(tmp, path) == 0 && t->cur)
		popup_notify_block(t->cur, 5); /* TASK_SIGNAL */
}

static inline void
blk_tasks_rebuild_view(struct Tasks *t)
{
	int i;

	t->nview = 0;
	for (i = 0; i < t->ntasks; i++)
		if (!t->tasks[i].done)
			t->view[t->nview++] = i;
	for (i = 0; i < t->ntasks; i++)
		if (t->tasks[i].done)
			t->view[t->nview++] = i;
	if (t->sel >= t->nview)
		t->sel = t->nview - 1;
	t->vis = t->nview < TASK_ROWS ? t->nview : TASK_ROWS;
	if (t->sel >= 0 && t->vis > 0) {
		if (t->sel < t->scroll)
			t->scroll = t->sel;
		if (t->sel >= t->scroll + t->vis)
			t->scroll = t->sel - t->vis + 1;
	}
	if (t->vis && t->scroll > t->nview - t->vis)
		t->scroll = t->nview - t->vis;
	if (t->scroll < 0)
		t->scroll = 0;
}

static inline void
blk_tasks_relayout(Popup *p, struct Tasks *t)
{
	blk_tasks_rebuild_view(t);
	popup_set_size(p, popup_w(p), popup_rowh(p) * (unsigned)(1 + t->vis));
}

static inline size_t
blk_tasks_nextrune(const char *input, size_t cursor, int inc)
{
	ssize_t n;

	for (n = (ssize_t)cursor + inc; n + inc >= 0 && (input[n] & 0xc0) == 0x80; n += inc)
		;
	return n < 0 ? 0 : (size_t)n;
}

static inline void
blk_tasks_insert(char *input, size_t *cursor, const char *str, ssize_t n)
{
	size_t len = strlen(input);

	if (n <= 0 || len + (size_t)n >= TASK_TEXT_MAX)
		return;
	memmove(input + *cursor + n, input + *cursor, len - *cursor + 1);
	memcpy(input + *cursor, str, (size_t)n);
	*cursor += (size_t)n;
}

static inline void
blk_tasks_trim_copy(char *dst, size_t dstsz, const char *src)
{
	size_t n;
	char *p;

	while (*src == ' ' || *src == '\t')
		src++;
	snprintf(dst, dstsz, "%s", src);
	n = strlen(dst);
	while (n && (dst[n - 1] == ' ' || dst[n - 1] == '\t'))
		dst[--n] = '\0';
	for (p = dst; *p; p++)
		if (*p == '\t' || *p == '\n' || *p == '\r')
			*p = ' ';
}

static inline void
blk_tasks_add_task(struct Tasks *t)
{
	char buf[TASK_TEXT_MAX];

	blk_tasks_trim_copy(buf, sizeof buf, t->input);
	if (!buf[0] || t->ntasks >= TASK_MAX)
		return;
	t->tasks[t->ntasks].done = 0;
	t->tasks[t->ntasks].text = strdup(buf);
	if (!t->tasks[t->ntasks].text)
		return;
	t->ntasks++;
	t->input[0] = '\0';
	t->cursor = 0;
	t->sel = -1;
	blk_tasks_save_tasks(t);
	blk_tasks_rebuild_view(t);
}

static inline void
blk_tasks_toggle_sel(struct Tasks *t)
{
	int fi, id, i;

	if (t->sel < 0 || t->sel >= t->nview)
		return;
	fi = t->view[t->sel];
	id = fi;
	t->tasks[fi].done = !t->tasks[fi].done;
	blk_tasks_save_tasks(t);
	blk_tasks_rebuild_view(t);
	for (i = 0; i < t->nview; i++) {
		if (t->view[i] == id) {
			t->sel = i;
			break;
		}
	}
	blk_tasks_rebuild_view(t);
}

static inline void
blk_tasks_delete_sel(struct Tasks *t)
{
	int fi, i;

	if (t->sel < 0 || t->sel >= t->nview)
		return;
	fi = t->view[t->sel];
	free(t->tasks[fi].text);
	for (i = fi; i < t->ntasks - 1; i++)
		t->tasks[i] = t->tasks[i + 1];
	t->ntasks--;
	blk_tasks_save_tasks(t);
	blk_tasks_rebuild_view(t);
}

/* --- bar render --- */

static inline int
blk_tasks_collect(struct Tasks *t)
{
	return blk_tasks_count_open(t);
}

static inline int
blk_tasks_render(char *buf, size_t n, int nopen)
{
	if (nopen)
		return snprintf(buf, n, "%s%d", TASK_ICON, nopen);
	return snprintf(buf, n, "%s\n", TASK_ICON);
}

/* --- popup --- */

static struct Tasks blk_tasks_popup;

static inline void
blk_tasks_on_setup(Popup *p)
{
	blk_tasks_popup.cur = p;
	blk_tasks_load_tasks(&blk_tasks_popup);
	blk_tasks_rebuild_view(&blk_tasks_popup);
	popup_set_size(p, TASK_WIN_W, popup_rowh(p) * (unsigned)(1 + blk_tasks_popup.vis));
}

static inline void
blk_tasks_on_refresh(Popup *p)
{
	blk_tasks_load_tasks(&blk_tasks_popup);
	blk_tasks_relayout(p, &blk_tasks_popup);
}

static inline void
blk_tasks_on_draw(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int w = popup_w(p), h = popup_h(p), bh = popup_rowh(p);
	unsigned int pad = popup_pad(p) / 2, curpos, prew;
	char line[TASK_TEXT_MAX + 32];
	char prefix[64];
	int i, y;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, 0, 0, w, h, 1, 1);

	snprintf(line, sizeof line, "%s  %s", TASK_ICON, blk_tasks_popup.input);
	drw_setscheme(drw, popup_scheme(p, blk_tasks_popup.sel < 0 ? PopupSel : PopupNorm));
	drw_text(drw, 0, 0, w, bh, pad, line, 0);

	snprintf(prefix, sizeof prefix, "%s ", TASK_ICON);
	prew = drw_fontset_getwidth(drw, prefix);
	curpos = prew + drw_fontset_getwidth(drw, blk_tasks_popup.input)
		- drw_fontset_getwidth(drw, blk_tasks_popup.input + blk_tasks_popup.cursor);
	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, (int)(pad + curpos), 2, 2, bh > 4 ? bh - 4 : 1, 1, 0);

	blk_tasks_popup.closew = drw_fontset_getwidth(drw, TASK_CLOSE) + pad * 2;
	if (blk_tasks_popup.closew < bh)
		blk_tasks_popup.closew = bh;

	for (i = 0; i < blk_tasks_popup.vis; i++) {
		int vi = blk_tasks_popup.scroll + i;
		int ti;
		unsigned int tw;

		if (vi >= blk_tasks_popup.nview)
			break;
		ti = blk_tasks_popup.view[vi];
		snprintf(line, sizeof line, "%s  %s",
			blk_tasks_popup.tasks[ti].done ? TASK_DONE : TASK_OPEN, blk_tasks_popup.tasks[ti].text);
		y = (int)bh * (1 + i);
		tw = w > blk_tasks_popup.closew ? w - blk_tasks_popup.closew : w;
		drw_setscheme(drw, popup_scheme(p, blk_tasks_popup.sel == vi ? PopupSel : PopupNorm));
		drw_text(drw, 0, y, tw, bh, pad, line, 0);
		drw_setscheme(drw, popup_scheme(p, PopupNorm));
		drw_text(drw, (int)tw, y, blk_tasks_popup.closew, bh, pad / 2, TASK_CLOSE, 0);
	}
}

static inline void
blk_tasks_on_key(Popup *p, XKeyEvent *ev)
{
	char buf[64];
	int len;
	KeySym ksym = NoSymbol;
	Status status;

	len = popup_lookup(p, ev, buf, sizeof buf, &ksym, &status);
	switch (status) {
	default:
		return;
	case XLookupChars:
		goto insertchars;
	case XLookupKeySym:
	case XLookupBoth:
		break;
	}

	if (ev->state & ControlMask) {
		switch (ksym) {
		case XK_c:
		case XK_g:
			ksym = XK_Escape;
			break;
		case XK_n:
			ksym = XK_Down;
			break;
		case XK_p:
			ksym = XK_Up;
			break;
		case XK_a:
			ksym = XK_Home;
			break;
		case XK_e:
			ksym = XK_End;
			break;
		case XK_b:
			ksym = XK_Left;
			break;
		case XK_f:
			ksym = XK_Right;
			break;
		case XK_h:
			ksym = XK_BackSpace;
			break;
		case XK_d:
			ksym = XK_Delete;
			break;
		case XK_m:
			ksym = XK_Return;
			break;
		case XK_u:
			blk_tasks_popup.input[0] = '\0';
			blk_tasks_popup.cursor = 0;
			popup_redraw(p);
			return;
		default:
			return;
		}
	}

	switch (ksym) {
	case XK_Escape:
		popup_close(p);
		return;
	case XK_Return:
	case XK_KP_Enter:
		if (blk_tasks_popup.input[0])
			blk_tasks_add_task(&blk_tasks_popup);
		else
			blk_tasks_toggle_sel(&blk_tasks_popup);
		blk_tasks_relayout(p, &blk_tasks_popup);
		popup_redraw(p);
		return;
	case XK_BackSpace:
		if (blk_tasks_popup.cursor) {
			size_t prev = blk_tasks_nextrune(blk_tasks_popup.input, blk_tasks_popup.cursor, -1);
			memmove(blk_tasks_popup.input + prev, blk_tasks_popup.input + blk_tasks_popup.cursor, strlen(blk_tasks_popup.input) - blk_tasks_popup.cursor + 1);
			blk_tasks_popup.cursor = prev;
			popup_redraw(p);
		}
		return;
	case XK_Delete:
	case XK_KP_Delete:
		if (blk_tasks_popup.sel >= 0) {
			blk_tasks_delete_sel(&blk_tasks_popup);
			blk_tasks_relayout(p, &blk_tasks_popup);
			popup_redraw(p);
		} else if (blk_tasks_popup.input[blk_tasks_popup.cursor]) {
			size_t next = blk_tasks_nextrune(blk_tasks_popup.input, blk_tasks_popup.cursor, +1);
			memmove(blk_tasks_popup.input + blk_tasks_popup.cursor, blk_tasks_popup.input + next, strlen(blk_tasks_popup.input) - next + 1);
			popup_redraw(p);
		}
		return;
	case XK_Left:
		if (blk_tasks_popup.cursor)
			blk_tasks_popup.cursor = blk_tasks_nextrune(blk_tasks_popup.input, blk_tasks_popup.cursor, -1);
		popup_redraw(p);
		return;
	case XK_Right:
		if (blk_tasks_popup.input[blk_tasks_popup.cursor])
			blk_tasks_popup.cursor = blk_tasks_nextrune(blk_tasks_popup.input, blk_tasks_popup.cursor, +1);
		popup_redraw(p);
		return;
	case XK_Home:
		blk_tasks_popup.cursor = 0;
		popup_redraw(p);
		return;
	case XK_End:
		blk_tasks_popup.cursor = strlen(blk_tasks_popup.input);
		popup_redraw(p);
		return;
	case XK_Up:
	case XK_ISO_Left_Tab:
		if (blk_tasks_popup.nview) {
			if (blk_tasks_popup.sel < 0)
				blk_tasks_popup.sel = blk_tasks_popup.nview - 1;
			else
				blk_tasks_popup.sel--;
			blk_tasks_rebuild_view(&blk_tasks_popup);
			popup_redraw(p);
		}
		return;
	case XK_Down:
	case XK_Tab:
		if (blk_tasks_popup.nview) {
			blk_tasks_popup.sel++;
			if (blk_tasks_popup.sel >= blk_tasks_popup.nview)
				blk_tasks_popup.sel = -1;
			blk_tasks_rebuild_view(&blk_tasks_popup);
			popup_redraw(p);
		}
		return;
	default:
		break;
	}

	if (status == XLookupKeySym)
		return;
insertchars:
	if (len > 0 && !iscntrl((unsigned char)buf[0])) {
		blk_tasks_insert(blk_tasks_popup.input, &blk_tasks_popup.cursor, buf, len);
		popup_redraw(p);
	}
}

static inline void
blk_tasks_on_button(Popup *p, XButtonEvent *ev)
{
	int row, vi;
	unsigned int bh = popup_rowh(p);

	if (ev->button == Button4) {
		if (blk_tasks_popup.scroll > 0) {
			blk_tasks_popup.scroll--;
			popup_redraw(p);
		}
		return;
	}
	if (ev->button == Button5) {
		if (blk_tasks_popup.vis && blk_tasks_popup.scroll < blk_tasks_popup.nview - blk_tasks_popup.vis) {
			blk_tasks_popup.scroll++;
			popup_redraw(p);
		}
		return;
	}
	if (ev->button != Button1)
		return;
	row = ev->y / (int)bh;
	if (row <= 0) {
		blk_tasks_popup.sel = -1;
		popup_redraw(p);
		return;
	}
	vi = blk_tasks_popup.scroll + row - 1;
	if (vi < 0 || vi >= blk_tasks_popup.nview)
		return;
	blk_tasks_popup.sel = vi;
	if (blk_tasks_popup.closew && ev->x >= (int)(popup_w(p) - blk_tasks_popup.closew))
		blk_tasks_delete_sel(&blk_tasks_popup);
	else
		blk_tasks_toggle_sel(&blk_tasks_popup);
	blk_tasks_relayout(p, &blk_tasks_popup);
	popup_redraw(p);
}

static inline void
blk_tasks_on_cleanup(Popup *p)
{
	int i;

	(void)p;
	for (i = 0; i < blk_tasks_popup.ntasks; i++)
		free(blk_tasks_popup.tasks[i].text);
	blk_tasks_popup.ntasks = 0;
	blk_tasks_popup.cur = NULL;
}

static inline const PopupCfg *
blk_tasks_popup_cfg(void)
{
	static const PopupCfg cfg = {
		.name = "tasks",
		.w = TASK_WIN_W,
		.setup = blk_tasks_on_setup,
		.refresh = blk_tasks_on_refresh,
		.draw = blk_tasks_on_draw,
		.key = blk_tasks_on_key,
		.button = blk_tasks_on_button,
		.cleanup = blk_tasks_on_cleanup,
	};
	return &cfg;
}

#endif /* BLOCKS_TASKS_H */
