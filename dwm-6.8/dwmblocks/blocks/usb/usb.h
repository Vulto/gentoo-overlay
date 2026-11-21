#ifndef BLOCKS_USB_H
#define BLOCKS_USB_H

/* USB block: single-header library. */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#include <X11/keysym.h>

#include "popup.h"

#define USB_ICON "󰕓"

#define USB_MAX 8
#define USB_ROWS 3

enum { ActMount, ActOpen, ActUnmount };

struct Part {
	char name[32];
	char node[64];
	char model[64];
	char label[64];
	char fstype[32];
	char mnt[256];
	unsigned long long bytes, avail;
	int mounted;
};

struct Hit {
	int x0, x1, y0, y1;
	int part;
	int act;
};

struct USB {
	struct Part parts[USB_MAX];
	int nparts;
	char usb_err[192];
	unsigned int iconw, iconh, labw, actw, staty;
	struct Hit hits[USB_MAX * 2];
	int nhits;
};

static inline int
blk_usb_skip_name(const char *n)
{
	return !strncmp(n, "loop", 4) || !strncmp(n, "ram", 3)
	    || !strncmp(n, "zram", 4) || !strncmp(n, "dm-", 3)
	    || !strncmp(n, "md", 2);
}

static inline int
blk_usb_is_usb_disk(const char *disk)
{
	char path[PATH_MAX], real[PATH_MAX], rel[PATH_MAX];
	ssize_t n;

	snprintf(path, sizeof path, "/sys/block/%s/device", disk);
	if (realpath(path, real) && strstr(real, "/usb"))
		return 1;
	n = readlink(path, rel, sizeof rel - 1);
	if (n > 0) {
		rel[n] = '\0';
		if (strstr(rel, "usb"))
			return 1;
	}
	return 0;
}

static inline int
blk_usb_read_trim(const char *path, char *out, size_t n)
{
	FILE *f = fopen(path, "r");
	size_t L;

	if (!f)
		return 0;
	if (!fgets(out, (int)n, f)) {
		fclose(f);
		return 0;
	}
	fclose(f);
	L = strlen(out);
	while (L && (out[L - 1] == '\n' || out[L - 1] == '\r'
	    || out[L - 1] == ' ' || out[L - 1] == '\t'))
		out[--L] = '\0';
	return 1;
}

static inline unsigned long long
blk_usb_read_ull(const char *path)
{
	char buf[64];
	char *end;
	unsigned long long v;

	if (!blk_usb_read_trim(path, buf, sizeof buf))
		return 0;
	v = strtoull(buf, &end, 10);
	return end == buf ? 0 : v;
}

static inline void
blk_usb_udev_field(const char *devnode, const char *key, char *out, size_t n)
{
	char path[64], line[256], majmin[32];
	FILE *f;
	size_t klen;

	out[0] = '\0';
	snprintf(path, sizeof path, "/sys/class/block/%s/dev",
	    devnode[0] == '/' ? strrchr(devnode, '/') + 1 : devnode);
	if (!blk_usb_read_trim(path, majmin, sizeof majmin) || !majmin[0])
		return;
	snprintf(path, sizeof path, "/run/udev/data/b%s", majmin);
	f = fopen(path, "r");
	if (!f)
		return;
	klen = strlen(key);
	while (fgets(line, sizeof line, f)) {
		size_t L = strlen(line);

		while (L && (line[L - 1] == '\n' || line[L - 1] == '\r'))
			line[--L] = '\0';
		if (strncmp(line, "E:", 2) != 0)
			continue;
		if (strncmp(line + 2, key, klen) != 0 || line[2 + klen] != '=')
			continue;
		snprintf(out, n, "%s", line + 3 + klen);
		break;
	}
	fclose(f);
}

static inline void
blk_usb_find_mount(const char *node, char *out, size_t n)
{
	FILE *f;
	char line[512], dev[64], mnt[256];

	out[0] = '\0';
	f = fopen("/proc/mounts", "r");
	if (!f)
		return;
	while (fgets(line, sizeof line, f)) {
		if (sscanf(line, "%63s %255s", dev, mnt) != 2)
			continue;
		if (!strcmp(dev, node)) {
			snprintf(out, n, "%s", mnt);
			break;
		}
	}
	fclose(f);
}

static inline void
blk_usb_fill_usage(struct Part *p)
{
	struct statvfs st;

	p->avail = 0;
	if (!p->mnt[0] || statvfs(p->mnt, &st) < 0)
		return;
	p->avail = (unsigned long long)st.f_bavail * st.f_frsize;
}

static inline void
blk_usb_fmt_bytes(char *dst, size_t n, unsigned long long b)
{
	const char *u[] = { "B", "K", "M", "G", "T" };
	int i = 0;
	double v = (double)b;

	while (v >= 1024.0 && i < 4) {
		v /= 1024.0;
		i++;
	}
	if (i == 0)
		snprintf(dst, n, "%llu %s", b, u[i]);
	else
		snprintf(dst, n, "%.1f %s", v, u[i]);
}

static inline int
blk_usb_add_part(struct USB *u, const char *disk, const char *part, const char *model)
{
	struct Part *p;
	char path[PATH_MAX];
	unsigned long long sec;

	if (u->nparts >= USB_MAX)
		return 0;
	p = &u->parts[u->nparts];
	memset(p, 0, sizeof *p);
	snprintf(p->name, sizeof p->name, "%s", part);
	snprintf(p->node, sizeof p->node, "/dev/%s", part);
	if (model && model[0])
		snprintf(p->model, sizeof p->model, "%s", model);
	snprintf(path, sizeof path, "/sys/block/%s/%s/size", disk, part);
	sec = blk_usb_read_ull(path);
	if (!sec) {
		snprintf(path, sizeof path, "/sys/block/%s/size", disk);
		sec = blk_usb_read_ull(path);
	}
	p->bytes = sec * 512ULL;
	blk_usb_udev_field(p->node, "ID_FS_TYPE", p->fstype, sizeof p->fstype);
	blk_usb_udev_field(p->node, "ID_FS_LABEL", p->label, sizeof p->label);
	if (!p->model[0])
		blk_usb_udev_field(p->node, "ID_MODEL", p->model, sizeof p->model);
	blk_usb_find_mount(p->node, p->mnt, sizeof p->mnt);
	p->mounted = p->mnt[0] != '\0';
	if (p->mounted)
		blk_usb_fill_usage(p);
	if (!p->bytes && !p->fstype[0] && !p->mounted)
		return 0;
	u->nparts++;
	return 1;
}

static inline void
blk_usb_scan_disk(struct USB *u, const char *disk)
{
	DIR *d;
	struct dirent *de;
	char path[PATH_MAX], model[64];
	int nbefore;

	nbefore = u->nparts;
	model[0] = '\0';
	snprintf(path, sizeof path, "/sys/block/%s/device/model", disk);
	if (blk_usb_read_trim(path, model, sizeof model)) {
		char *s = model;

		while (*s == ' ')
			s++;
		if (s != model)
			memmove(model, s, strlen(s) + 1);
	}
	snprintf(path, sizeof path, "/sys/block/%s", disk);
	d = opendir(path);
	if (!d)
		return;
	while ((de = readdir(d))) {
		char pfile[PATH_MAX];

		if (de->d_name[0] == '.')
			continue;
		snprintf(pfile, sizeof pfile, "/sys/block/%s/%s/partition",
		    disk, de->d_name);
		if (access(pfile, F_OK) != 0)
			continue;
		blk_usb_add_part(u, disk, de->d_name, model);
	}
	closedir(d);
	if (u->nparts == nbefore)
		blk_usb_add_part(u, disk, disk, model);
}

static inline void
blk_usb_collect(struct USB *u)
{
	DIR *d;
	struct dirent *de;

	u->nparts = 0;
	d = opendir("/sys/block");
	if (!d)
		return;
	while ((de = readdir(d))) {
		if (de->d_name[0] == '.' || blk_usb_skip_name(de->d_name))
			continue;
		if (!blk_usb_is_usb_disk(de->d_name))
			continue;
		blk_usb_scan_disk(u, de->d_name);
	}
	closedir(d);
}

static inline void
blk_usb_trim_err(struct USB *u)
{
	size_t i;

	for (i = 0; u->usb_err[i]; i++) {
		if (u->usb_err[i] == '\n' || u->usb_err[i] == '\r') {
			u->usb_err[i] = '\0';
			break;
		}
	}
	while (i && u->usb_err[i - 1] == ' ')
		u->usb_err[--i] = '\0';
}

static inline int
blk_usb_run_wait_err(struct USB *u, char *const argv[])
{
	int out[2], st, fd;
	pid_t pid;
	ssize_t n, tot = 0;

	u->usb_err[0] = '\0';
	if (pipe(out) < 0)
		return 0;
	pid = fork();
	if (pid < 0) {
		close(out[0]);
		close(out[1]);
		return 0;
	}
	if (pid == 0) {
		close(out[0]);
		dup2(out[1], STDOUT_FILENO);
		dup2(out[1], STDERR_FILENO);
		if (out[1] > 2)
			close(out[1]);
		fd = open("/dev/null", O_RDONLY);
		if (fd >= 0) {
			dup2(fd, STDIN_FILENO);
			if (fd > 2)
				close(fd);
		}
		execvp(argv[0], argv);
		_exit(127);
	}
	close(out[1]);
	while (tot + 1 < (ssize_t)sizeof u->usb_err) {
		n = read(out[0], u->usb_err + tot, sizeof u->usb_err - 1 - (size_t)tot);
		if (n <= 0)
			break;
		tot += n;
	}
	u->usb_err[tot] = '\0';
	close(out[0]);
	if (waitpid(pid, &st, 0) < 0)
		return 0;
	blk_usb_trim_err(u);
	if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
		u->usb_err[0] = '\0';
		return 1;
	}
	if (WIFEXITED(st) && WEXITSTATUS(st) == 127)
		snprintf(u->usb_err, sizeof u->usb_err, "%s: not found", argv[0]);
	else if (!u->usb_err[0])
		snprintf(u->usb_err, sizeof u->usb_err, "%s failed", argv[0]);
	return 0;
}

static inline int
blk_usb_do_mount(struct USB *u, const char *node)
{
	char first[192];
	char *udisks[] = { "udisksctl", "mount", "-b", (char *)node, NULL };
	char *gio[] = { "gio", "mount", "-d", (char *)node, NULL };

	if (blk_usb_run_wait_err(u, udisks))
		return 1;
	snprintf(first, sizeof first, "%s", u->usb_err);
	if (blk_usb_run_wait_err(u, gio))
		return 1;
	if (first[0])
		snprintf(u->usb_err, sizeof u->usb_err, "%s", first);
	else if (!u->usb_err[0])
		snprintf(u->usb_err, sizeof u->usb_err, "mount failed");
	return 0;
}

static inline int
blk_usb_do_unmount(struct USB *u, const struct Part *p)
{
	char *udisks[] = { "udisksctl", "unmount", "-b", (char *)p->node, NULL };
	char *gio[] = { "gio", "mount", "-u", (char *)p->mnt, NULL };

	if (blk_usb_run_wait_err(u, udisks))
		return 1;
	if (p->mnt[0] && blk_usb_run_wait_err(u, gio))
		return 1;
	if (!u->usb_err[0])
		snprintf(u->usb_err, sizeof u->usb_err, "unmount failed");
	return 0;
}

static inline void
blk_usb_open_cfl(struct USB *u, Popup *p, const char *mnt)
{
	(void)u;
	pid_t pid;
	char dir[PATH_MAX];

	if (!mnt || !mnt[0])
		return;
	snprintf(dir, sizeof dir, "%s", mnt);
	popup_close(p);
	pid = fork();
	if (pid < 0)
		return;
	if (pid > 0) {
		waitpid(pid, NULL, 0);
		return;
	}
	setsid();
	if (fork() > 0)
		_exit(0);
	execlp("st", "st", "-t", "cfl", "-g", "120x35", "-e", "cfl", dir, (char *)NULL);
	execl("/usr/local/bin/st", "st", "-t", "cfl", "-g", "120x35",
	    "-e", "cfl", dir, (char *)NULL);
	_exit(1);
}

static struct USB blk_usb_popup;

static inline void
blk_usb_popup_put_kv(Popup *p, int y, const char *k, const char *v)
{
	Drw *drw = popup_drw(p);
	unsigned int bh = popup_rowh(p), w = popup_w(p);
	unsigned int pad = popup_pad(p) / 2;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_text(drw, (int)pad, y, blk_usb_popup.labw, bh, 0, k, 0);
	drw_text(drw, (int)(pad + blk_usb_popup.labw), y, w > pad + blk_usb_popup.labw + pad
	    ? w - pad - blk_usb_popup.labw - pad : 1, bh, 0, v, 0);
}

/* --- bar render --- */

static inline int
blk_usb_render(char *buf, size_t n, const struct USB *u)
{
	if (!u->nparts)
		return -1;
	return snprintf(buf, n, "%s", USB_ICON);
}

/* --- popup --- */

static inline void
blk_usb_popup_hit_add(int x0, int x1, int y, unsigned int bh, int part, int act)
{
	if (blk_usb_popup.nhits >= (int)(sizeof blk_usb_popup.hits / sizeof blk_usb_popup.hits[0]) || x1 <= x0)
		return;
	blk_usb_popup.hits[blk_usb_popup.nhits++] = (struct Hit){
		.x0 = x0, .x1 = x1, .y0 = y, .y1 = y + (int)bh,
		.part = part, .act = act,
	};
}

static inline void
blk_usb_popup_draw_actions(Popup *p, int y, int part, int mounted)
{
	Drw *drw = popup_drw(p);
	unsigned int bh = popup_rowh(p), w = popup_w(p);
	unsigned int pad = popup_pad(p) / 2;
	unsigned int ow, uw, mw, x;

	ow = drw_fontset_getwidth(drw, " open ");
	uw = drw_fontset_getwidth(drw, " unmount ");
	mw = drw_fontset_getwidth(drw, " mount ");
	drw_setscheme(drw, popup_scheme(p, PopupSel));
	if (mounted) {
		x = w - pad - uw;
		drw_text(drw, (int)x, y, uw, bh, 0, " unmount ", 0);
		blk_usb_popup_hit_add((int)x, (int)(x + uw), y, bh, part, ActUnmount);
		x -= pad + ow;
		drw_text(drw, (int)x, y, ow, bh, 0, " open ", 0);
		blk_usb_popup_hit_add((int)x, (int)(x + ow), y, bh, part, ActOpen);
	} else {
		x = w - pad - mw;
		drw_text(drw, (int)x, y, mw, bh, 0, " mount ", 0);
		blk_usb_popup_hit_add((int)x, (int)(x + mw), y, bh, part, ActMount);
	}
}

static inline void
blk_usb_popup_layout(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int pad = popup_pad(p) / 2;
	unsigned int cw, valw, winw, rows;

	blk_usb_popup.iconh = popup_font_h(p, FONT_NF_LG);
	blk_usb_popup.iconw = popup_font_w(p, FONT_NF_LG, USB_ICON);
	if (blk_usb_popup.iconw < blk_usb_popup.iconh)
		blk_usb_popup.iconw = blk_usb_popup.iconh;
	cw = drw_fontset_getwidth(drw, "0");
	if (!cw)
		cw = 8;
	blk_usb_popup.labw = cw * 8;
	valw = drw_fontset_getwidth(drw, "/run/media/xxxxxxxxxxxxxxxx");
	blk_usb_popup.actw = drw_fontset_getwidth(drw, " open ")
	    + drw_fontset_getwidth(drw, " unmount ") + pad * 2;
	winw = pad + blk_usb_popup.labw + valw + blk_usb_popup.actw + pad;
	if (winw < blk_usb_popup.iconw + 2 * pad)
		winw = blk_usb_popup.iconw + 2 * pad;
	blk_usb_popup.staty = pad + blk_usb_popup.iconh + pad;
	rows = blk_usb_popup.nparts ? (unsigned)blk_usb_popup.nparts * USB_ROWS : 1;
	if (blk_usb_popup.usb_err[0])
		rows++;
	popup_set_size(p, winw, blk_usb_popup.staty + popup_rowh(p) * rows + pad);
}

static inline void
blk_usb_on_setup(Popup *p)
{
	blk_usb_collect(&blk_usb_popup);
	blk_usb_popup_layout(p);
}

static inline void
blk_usb_on_draw(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int w = popup_w(p), h = popup_h(p), bh = popup_rowh(p);
	unsigned int pad = popup_pad(p) / 2;
	char val[128];
	int i, y, ix;

	blk_usb_popup.nhits = 0;
	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, 0, 0, w, h, 1, 1);

	ix = ((int)w - (int)blk_usb_popup.iconw) / 2;
	if (ix < (int)pad)
		ix = (int)pad;
	popup_text_font(p, FONT_NF_LG, PopupNorm, ix, (int)pad, blk_usb_popup.iconw, blk_usb_popup.iconh, USB_ICON);

	y = (int)blk_usb_popup.staty;
	if (!blk_usb_popup.nparts) {
		blk_usb_popup_put_kv(p, y, "usb", "no device");
		return;
	}
	for (i = 0; i < blk_usb_popup.nparts; i++) {
		struct Part *pt = &blk_usb_popup.parts[i];

		blk_usb_popup_put_kv(p, y, "device", pt->name);
		y += (int)bh;
		if (pt->label[0] && pt->fstype[0])
			snprintf(val, sizeof val, "%s  %s", pt->fstype, pt->label);
		else if (pt->fstype[0])
			snprintf(val, sizeof val, "%s", pt->fstype);
		else if (pt->label[0])
			snprintf(val, sizeof val, "%s", pt->label);
		else
			snprintf(val, sizeof val, "%s", pt->model[0] ? pt->model : "—");
		{
			char sz[32], extra[256];

			blk_usb_fmt_bytes(sz, sizeof sz, pt->bytes);
			if (pt->mounted && pt->avail) {
				char av[32];

				blk_usb_fmt_bytes(av, sizeof av, pt->avail);
				snprintf(extra, sizeof extra, "%s  %s  %s free", val, sz, av);
			} else
				snprintf(extra, sizeof extra, "%s  %s", val, sz);
			blk_usb_popup_put_kv(p, y, "fs", extra);
		}
		y += (int)bh;
		blk_usb_popup_put_kv(p, y, "path", pt->mounted && pt->mnt[0] ? pt->mnt : "unmounted");
		blk_usb_popup_draw_actions(p, y, i, pt->mounted);
		y += (int)bh;
	}
	if (blk_usb_popup.usb_err[0])
		blk_usb_popup_put_kv(p, y, "error", blk_usb_popup.usb_err);
}

static inline void
blk_usb_on_button(Popup *p, XButtonEvent *ev)
{
	int i;

	if (ev->button != Button1)
		return;
	for (i = 0; i < blk_usb_popup.nhits; i++) {
		if (ev->x < blk_usb_popup.hits[i].x0 || ev->x >= blk_usb_popup.hits[i].x1
		    || ev->y < blk_usb_popup.hits[i].y0 || ev->y >= blk_usb_popup.hits[i].y1)
			continue;
		if (blk_usb_popup.hits[i].part < 0 || blk_usb_popup.hits[i].part >= blk_usb_popup.nparts)
			return;
		switch (blk_usb_popup.hits[i].act) {
		case ActMount:
			blk_usb_do_mount(&blk_usb_popup, blk_usb_popup.parts[blk_usb_popup.hits[i].part].node);
			break;
		case ActUnmount:
			blk_usb_do_unmount(&blk_usb_popup, &blk_usb_popup.parts[blk_usb_popup.hits[i].part]);
			break;
		case ActOpen:
			blk_usb_open_cfl(&blk_usb_popup, p, blk_usb_popup.parts[blk_usb_popup.hits[i].part].mnt);
			return;
		}
		blk_usb_collect(&blk_usb_popup);
		blk_usb_popup_layout(p);
		popup_redraw(p);
		popup_notify_block(p, 7); /* USB_SIGNAL */
		return;
	}
}

static inline void
blk_usb_on_key(Popup *p, XKeyEvent *ev)
{
	char buf[32];
	KeySym ksym = NoSymbol;
	Status status;

	popup_lookup(p, ev, buf, sizeof buf, &ksym, &status);
	if ((ev->state & ControlMask) && (ksym == XK_c || ksym == XK_g))
		ksym = XK_Escape;
	if (ksym == XK_Escape)
		popup_close(p);
}

static inline const PopupCfg *
blk_usb_popup_cfg(void)
{
	static const PopupCfg cfg = {
		.name = "usb",
		.setup = blk_usb_on_setup,
		.refresh = blk_usb_on_setup,
		.draw = blk_usb_on_draw,
		.key = blk_usb_on_key,
		.button = blk_usb_on_button,
	};
	return &cfg;
}

#endif /* BLOCKS_USB_H */
