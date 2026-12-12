/* Full bar surface: dwm state, tray glyphs, and command blocks. */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/Xft/Xft.h>
#include <X11/extensions/Xrender.h>

#include "config.h"
#include "blocks/wifi/wifi.h"
#include "blocks/eth/eth.h"
#include "blocks/usb/usb.h"
#include "blocks/bluetooth/bluetooth.h"
#include "blocks/battery/battery.h"
#include "blocks/clock/clock.h"
#include "blocks/tasks/tasks.h"
#include "drw.h"
#include "barlogo.h"
#include "status.h"
#include "strip.h"
#include "systray.h"
#include "theme.h"
#include "util.h"

#define OPAQUE 0xffu

static const char *stripfonts[] = { FONT_DWM, FONT_FA, FONT_FA_BRANDS };

static const PopupCfg *
popup_for_signal(unsigned int signal)
{
	if (signal == 2)
		return blk_wifi_popup_cfg();
	if (signal == 6)
		return blk_eth_popup_cfg();
	if (signal == USB_SIGNAL)
		return blk_usb_popup_cfg();
	if (signal == BT_SIGNAL)
		return blk_bt_popup_cfg();
	if (signal == 3)
		return blk_battery_popup_cfg();
	if (signal == 4)
		return blk_clock_popup_cfg();
	if (signal == TASK_SIGNAL)
		return blk_tasks_popup_cfg();
	return NULL;
}

static void
spawn_popup(const PopupCfg *cfg)
{
	pid_t pid;

	pid = fork();
	if (pid < 0)
		return;
	if (pid > 0) {
		int st;
		waitpid(pid, &st, 0);
		return;
	}
	setsid();
	pid = fork();
	if (pid > 0)
		_exit(0);
	popup_open(cfg);
	_exit(0);
}
/* Keep these labels in the same order as dwm/config.h's tags/alttags. */
static const char *bar_tags[] = {" ", " ", " ", " ", " "};
/* Logo glyph and cell metrics live in barlogo.h (shared with dwm). */
static unsigned bar_logow;
static const char *bar_alttags[] = {" ", " ", " ", " ", " "};


static Display *dpy;
static int screen;
static Window root, strip, barinput;
static Visual *visual;
static int depth;
static Colormap cmap;
static Drw *drw;
static Clr *scheme;
static Theme theme;
static Atom a_bar, a_colormode, a_block, a_barstate, a_bartitle;
static volatile sig_atomic_t running = 1;
static int drawing;
static int mapped;
static int barx, bary, barw, barh;
static int stripw;
static int textx;
static long barstate[35];
static char bartitle[512];

static void redraw(void);

int
strip_visible(void)
{
	return barh > 0 && barw > 0;
}

void
strip_blocks_changed(void)
{
	redraw();
}

static int
xerr(Display *d, XErrorEvent *ee)
{
	(void)d;
	(void)ee;
	return 0;
}

static void
onterm(int sig)
{
	(void)sig;
	running = 0;
}

static void
xinitvisual(void)
{
	XVisualInfo tpl = {
		.screen = screen,
		.depth = 32,
		.class = TrueColor
	};
	long masks = VisualScreenMask | VisualDepthMask | VisualClassMask;
	XVisualInfo *infos;
	XRenderPictFormat *fmt;
	int nitems, i;

	infos = XGetVisualInfo(dpy, masks, &tpl, &nitems);
	visual = NULL;
	for (i = 0; infos && i < nitems; i++) {
		fmt = XRenderFindVisualFormat(dpy, infos[i].visual);
		if (fmt && fmt->type == PictTypeDirect && fmt->direct.alphaMask) {
			visual = infos[i].visual;
			depth = infos[i].depth;
			cmap = XCreateColormap(dpy, root, visual, AllocNone);
			break;
		}
	}
	if (infos)
		XFree(infos);
	if (!visual) {
		visual = DefaultVisual(dpy, screen);
		depth = DefaultDepth(dpy, screen);
		cmap = DefaultColormap(dpy, screen);
	}
}

static void
loadtheme(void)
{
	char name[THEME_VAL];
	const char *colors[2];
	unsigned int alphas[2] = { OPAQUE, STRIP_ALPHA };

	theme_current_name(name, sizeof name);
	if (theme_load(&theme, name) < 0)
		theme_load(&theme, "nord");
	colors[ColFg] = theme.fg;
	colors[ColBg] = theme.bg;
	if (scheme)
		drw_scm_free(drw, scheme, 2);
	scheme = drw_scm_create(drw, colors, alphas, 2);
}

static unsigned
textw(const char *s)
{
	if (!s || !s[0] || !drw)
		return 0;
	return drw_fontset_getwidth(drw, s);
}

static unsigned int
blocklpad(const char *s, unsigned int cellw)
{
	unsigned int ink_w, tw = textw(s);
	int ink_x, pad;

	if (drw_fontset_getinkbounds(drw, s, &ink_x, &ink_w) && ink_w <= cellw)
		pad = ((int)cellw - (int)ink_w) / 2 - ink_x;
	else
		pad = ((int)cellw - (int)tw) / 2;
	return pad > 0 ? (unsigned int)pad : 0;
}

static unsigned
blockglyphw(const char *s)
{
	unsigned int ink_w, tw = textw(s);
	int ink_x;

	if (drw_fontset_getinkbounds(drw, s, &ink_x, &ink_w) && ink_w > tw)
		tw = ink_w;
	return tw;
}

static unsigned
blockcellw(void)
{
	static unsigned cellw;
	size_t i;
	unsigned gw;

	if (cellw)
		return cellw;
	for (i = 0; i < LENGTH(BAT_ICON); i++) {
		gw = blockglyphw(BAT_ICON[i]);
		if (gw > cellw)
			cellw = gw;
	}
	if (!cellw)
		cellw = BLOCKSEG_FALLBACK_W;
	return cellw;
}

static unsigned
bartextw(const char *s)
{
	return textw(s) + (drw && drw->fonts ? drw->fonts->h : 0);
}

static unsigned
blockswidth(const char *s)
{
	char buf[512];
	char *text, *p, ch;
	unsigned tw = 0;
	unsigned cellw = blockcellw();
	unsigned int sig = 0;
	int ncells = 0;

	snprintf(buf, sizeof buf, "%s", s ? s : "");
	for (text = p = buf; *p; p++) {
		if ((unsigned char)*p < ' ') {
			ch = *p;
			*p = '\0';
			if (sig && sig != 4 && textw(text))
				ncells++;
			*p = ch;
			sig = (unsigned char)ch;
			text = p + 1;
		}
	}
	/* Last segment (clock) uses its natural width. */
	tw = textw(text);

	/* Visible non-clock blocks use battery-sized cells; empty blocks use no
	 * space. The clock keeps its natural width. */
	return (unsigned)ncells * (cellw + BLOCKSEG_GAP) + tw + 5u;
}



static void
drawtext(const char *s, int x, int h)
{
	char buf[512];
	char *text, *p, ch;
	unsigned cellw = blockcellw();
	unsigned int sig = 0;
	unsigned tw;

	snprintf(buf, sizeof buf, "%s", s ? s : "");
	drw_setscheme(drw, scheme);
	for (text = p = buf; *p; p++) {
		if ((unsigned char)*p < ' ') {
			ch = *p;
			*p = '\0';
			tw = textw(text);
			if (sig && sig != 4) {
				if (tw) {
					unsigned lpad = blocklpad(text, cellw);
					drw_text(drw, x, 0, cellw, (unsigned)h, lpad, text, 0);
				}
				x += (int)cellw + BLOCKSEG_GAP;
			}
			*p = ch;
			sig = (unsigned char)ch;
			text = p + 1;
		}
	}
	/* Clock: right-aligned at bar edge with 5px margin. */
	tw = textw(text);
	if (tw) {
		int cx = (int)barw - 5 - (int)tw;
		if (cx < x)
			cx = x;
		drw_text(drw, cx, 0, tw, (unsigned)h, 0, text, 0);
	}
}


static void
draw_bar_logo(void)
{
	XGlyphInfo ext;
	Fnt *f;
	XftDraw *xd;
	int left, right, top, bottom, dx, dy;

	bar_logow = bar_logo_cell(drw, barh, &left, &right, &top, &bottom, &f, &ext);
	if (!bar_logow || !f)
		return;
	dx = left + ext.x;
	dy = top + ext.y;
	xd = XftDrawCreate(drw->dpy, drw->drawable, visual, cmap);
	if (!xd)
		return;
	XftDrawStringUtf8(xd, &scheme[ColFg], f->xfont, dx, dy,
	    (XftChar8 *)bar_logo, (int)strlen(bar_logo));
	XftDrawDestroy(xd);
}

static void
redraw(void)
{
	const char *st;
	int n, i, x, total, trayw, tagsw, titlew, avail;
	int local_layout[2][16];
	int *layout = NULL, *xs = NULL, *ws = NULL;
	unsigned gw;

	if (drawing || !drw)
		return;
	drawing = 1;
	tray_prune();
	tray_scan();
	n = tray_count();
	st = status_text();
	if (!st)
		st = "";
	if (n > 0) {
		if (n <= (int)LENGTH(local_layout[0])) {
			xs = local_layout[0];
			ws = local_layout[1];
		} else if ((layout = calloc((size_t)n, 2 * sizeof *layout))) {
			xs = layout;
			ws = layout + n;
		}
	}
	x = 0;
	for (i = 0; i < n; i++) {
		gw = textw(tray_glyph(i));
		if (!gw)
			gw = barh > 0 ? (unsigned)barh / 2 : 12;
		if (gw < BLOCKSEG_FALLBACK_W)
			gw = BLOCKSEG_FALLBACK_W;
		if (xs && ws) {
			xs[i] = x;
			ws[i] = (int)gw;
		}
		x += (int)gw;
		if (i + 1 < n)
			x += BLOCKSEG_GAP;
		else if (st[0])
			x += TRAY_STATUS_GAP;
	}
	trayw = x;
	if (n > 0 && (!xs || !ws)) {
		trayw = 0;
	}
	total = trayw + (int)blockswidth(st);
	if (!strip_visible() || barw <= 0 || barh <= 0) {
		if (mapped) {
			XUnmapWindow(dpy, strip);
			mapped = 0;
		}
		tray_place(0, 0, NULL, NULL, 0, 0);
		stripw = 0;
		textx = 0;
		free(layout);
		drawing = 0;
		return;
	}
	if (total > barw)
		total = barw;
	if (trayw > total)
		trayw = total;
	textx = barw - total + trayw;
	stripw = barw;
	drw_resize(drw, (unsigned)barw, (unsigned)barh);
	{
		static int lx = -1, ly, lw, lh;

		if (barx != lx || bary != ly || barw != lw || barh != lh) {
			XMoveResizeWindow(dpy, strip, barx, bary, (unsigned)barw, (unsigned)barh);
			lx = barx;
			ly = bary;
			lw = barw;
			lh = barh;
		}
	}

	/* This is the only visible bar surface. */
	drw_setscheme(drw, scheme);
	drw_rect(drw, 0, 0, (unsigned)barw, (unsigned)barh, 1, 1);
	x = 0;
	draw_bar_logo();
	tagsw = (int)bar_logow;
	for (i = 0; i < (int)barstate[3] && i < (int)(sizeof bar_tags / sizeof bar_tags[0]); i++) {
		const char *label = (barstate[0] & (1L << i)) ? bar_alttags[i] : bar_tags[i];
		gw = bartextw(label);
		drw_text(drw, tagsw, 0, gw, (unsigned)barh, (drw->fonts->h / 2), label,
			barstate[1] & (1L << i));
		{
			int ntags = (int)barstate[3];
			int focuspos = (int)barstate[4 + ntags + i];
			for (x = 0; x < barstate[4 + i] && x < 30; x++)
				drw_rect(drw, tagsw, 1 + (unsigned)x * 2,
					focuspos >= 0 && x == focuspos ? DOT_W_SEL :
					focuspos >= 0 ? DOT_W_UNFOC : DOT_W_OTHER,
					1, 1, barstate[1] & (1L << i));
		}
		tagsw += (int)gw;
	}
	avail = barw - total - tagsw;
	if (avail > barh) {
		if (bartitle[0]) {
			titlew = (int)bartextw(bartitle);
			drw_text(drw, tagsw, 0, (unsigned)avail, (unsigned)barh,
				(barw - titlew) / 2 - tagsw, bartitle, 0);
			if (barstate[34]) {
				unsigned iw = textw(bar_floatindicator);
				drw_text(drw, tagsw, 0, iw, (unsigned)barh, 0, bar_floatindicator, 0);
			}
		} else {
			drw_rect(drw, tagsw, 0, (unsigned)avail, (unsigned)barh, 1, 1);
		}
	}
	x = barw - total;
	for (i = 0; i < n; i++) {
		const char *g = tray_glyph(i);
		unsigned cellw, lpad = 0;
		gw = textw(g);
		if (!gw)
			gw = barh > 0 ? (unsigned)barh / 2 : 12;
		cellw = gw < BLOCKSEG_FALLBACK_W ? BLOCKSEG_FALLBACK_W : gw;
		if (gw < cellw)
			lpad = (cellw - gw) / 2;
		if (!tray_native(i))
			drw_text(drw, x + (xs ? xs[i] : 0), 0, cellw, (unsigned)barh, lpad, g, 0);
	}
	drawtext(st, textx, barh);
	drw_map(drw, strip, 0, 0, (unsigned)barw, (unsigned)barh);
	if (!mapped) {
		XMapRaised(dpy, strip);
		mapped = 1;
	}
	if (n > 0 && xs && ws)
		tray_place(barx + barw - total, bary, xs, ws, n, barh);
	else
		tray_place(0, 0, NULL, NULL, 0, 0);
	free(layout);
	drawing = 0;
}

static void
readbar(void)
{
	Atom actual;
	int format;
	unsigned long n, extra;
	unsigned char *p = NULL;
	long *v;

	if (XGetWindowProperty(dpy, root, a_bar, 0, 5, False, XA_CARDINAL,
	    &actual, &format, &n, &extra, &p) != Success || !p || n < 5) {
		if (p)
			XFree(p);
		return;
	}
	v = (long *)p;
	if (barx != (int)v[0] || bary != (int)v[1] || barw != (int)v[2]
	    || barh != (int)v[3] || barinput != (Window)v[4]) {
		barx = (int)v[0];
		bary = (int)v[1];
		barw = (int)v[2];
		barh = (int)v[3];
		barinput = (Window)v[4];
		XFree(p);
		redraw();
		return;
	}
	XFree(p);
}

static int
readbarstate(void)
{
	Atom actual;
	int format;
	unsigned long n, extra, i;
	unsigned char *p = NULL;
	int changed = 0;

	if (XGetWindowProperty(dpy, root, a_barstate, 0, 35, False, XA_CARDINAL,
	    &actual, &format, &n, &extra, &p) == Success && p) {
		if (n >= 35) {
			for (i = 0; i < 35; i++) {
				long value = ((long *)p)[i];

				if (barstate[i] != value) {
					barstate[i] = value;
					changed = 1;
				}
			}
		}
		XFree(p);
	}
	return changed;
}

static void
readbartext(Atom atom, char *dst, size_t size)
{
	Atom actual;
	int format;
	unsigned long n, extra;
	unsigned char *p = NULL;

	if (!size)
		return;
	dst[0] = '\0';
	if (XGetWindowProperty(dpy, root, atom, 0, (long)((size + 3) / 4), False,
	    AnyPropertyType, &actual, &format, &n, &extra, &p) == Success && p) {
		if (format == 8) {
			snprintf(dst, size, "%.*s", (int)MIN(n, size - 1), p);
		}
		XFree(p);
	}
}

static void
onblock(void)
{
	Atom actual;
	int format;
	unsigned long n, extra;
	unsigned char *p = NULL;

	if (XGetWindowProperty(dpy, root, a_block, 0, 1, False, XA_CARDINAL,
	    &actual, &format, &n, &extra, &p) == Success && p) {
		if (n)
			status_refresh((unsigned)*(long *)p);
		XFree(p);
	}
}

static void
forwardbarclick(XButtonEvent *src)
{
	XEvent ev = {0};

	if (!barinput)
		return;
	ev.xbutton.type = ButtonPress;
	ev.xbutton.display = dpy;
	ev.xbutton.window = barinput;
	ev.xbutton.root = root;
	ev.xbutton.subwindow = None;
	ev.xbutton.time = src->time;
	ev.xbutton.x = src->x;
	ev.xbutton.y = src->y;
	ev.xbutton.x_root = src->x_root;
	ev.xbutton.y_root = src->y_root;
	ev.xbutton.state = src->state;
	ev.xbutton.button = src->button;
	ev.xbutton.same_screen = True;
	XSendEvent(dpy, barinput, False, ButtonPressMask, &ev);
}

static void
onbutton(XButtonEvent *ev)
{
	char buf[512];
	char *text, *s, ch;
	int x = textx;
	unsigned int sig = 0;
	int clicked = 0;
	unsigned tw, cellw;

	if (ev->x < textx)
		return;
	snprintf(buf, sizeof buf, "%s", status_text());
	cellw = blockcellw();
	for (text = s = buf; *s; s++) {
		if ((unsigned char)*s < ' ') {
			ch = *s;
			*s = '\0';
			tw = textw(text);
			/* Segment `text` is drawn in cell [x, x+cellw).
			 * Its signal is the previous control char, held in `sig`. */
			if (tw && sig && sig != 4 && ev->x >= x && ev->x < x + (int)cellw) {
				clicked = 1;
				*s = ch;
				break;
			}
			if (sig && sig != 4)
				x += (int)cellw + BLOCKSEG_GAP;
			sig = (unsigned char)ch; /* this control char starts the next segment */
			*s = ch;
			text = s + 1;
		}
	}
	if (!clicked) {
		sig = 0;
		/* Clock: right-aligned at bar edge with 5px margin. */
		char *last = buf;
		char *p;
		for (p = buf; *p; p++)
			if ((unsigned char)*p < ' ')
				last = p + 1;
		if (*last) {
			tw = textw(last);
			int cx = (int)barw - 5 - (int)tw;
			if (ev->x >= cx && ev->x < cx + (int)tw)
				sig = 4u; /* clock signal: see config.h blocks[] */
		}
	}
	if (sig) {
		status_click(sig, ev->button);
		if (ev->button == Button1) {
			const PopupCfg *pcfg = popup_for_signal(sig);
			if (pcfg)
				spawn_popup(pcfg);
		}
	}
}

static void
handle(XEvent *ev)
{
	tray_event(ev);
	switch (ev->type) {
	case Expose:
		if (ev->xexpose.count == 0 && ev->xexpose.window == strip && stripw > 0 && barh > 0)
			drw_map(drw, strip, 0, 0, (unsigned)stripw, (unsigned)barh);
		break;
	case ButtonPress:
		if (tray_button(&ev->xbutton))
			break;
		if (ev->xbutton.window == strip) {
			if (ev->xbutton.x >= textx)
				onbutton(&ev->xbutton);
			else if (ev->xbutton.x < (int)bar_logow)
				; /* logo: no action */
			else
				forwardbarclick(&ev->xbutton);
		}
		break;
	case VisibilityNotify:
		if (ev->xvisibility.window == strip
		    && ev->xvisibility.state == VisibilityFullyObscured && strip_visible()) {
			XRaiseWindow(dpy, strip);
			tray_raise();
		}
		break;
	case ClientMessage:
		tray_clientmessage(&ev->xclient);
		break;
	case DestroyNotify:
		tray_destroy(ev->xdestroywindow.window);
		break;
	case ReparentNotify:
		tray_reparent(ev->xreparent.window, ev->xreparent.parent);
		break;
	case UnmapNotify:
		if (ev->xunmap.window != strip)
			tray_unmap(ev->xunmap.window);
		break;
	case PropertyNotify:
		if (ev->xproperty.window == root) {
			if (ev->xproperty.atom == a_bar)
				readbar();
			else if (ev->xproperty.atom == a_barstate) {
				if (readbarstate())
					redraw();
			} else if (ev->xproperty.atom == a_bartitle) {
				readbartext(a_bartitle, bartitle, sizeof bartitle);
				redraw();
			} else if (ev->xproperty.atom == a_colormode) {
				loadtheme();
				redraw();
			} else if (ev->xproperty.atom == a_block)
				onblock();
		} else
			tray_property(&ev->xproperty);
		break;
	default:
		break;
	}
}

static void
init_display(void)
{
	XSetWindowAttributes swa;
	XClassHint ch = {"dwmblocks", "dwmblocks"};
	struct sigaction sa;

	XSetErrorHandler(xerr);
	screen = DefaultScreen(dpy);
	root = RootWindow(dpy, screen);
	xinitvisual();
	drw = drw_create(dpy, screen, root, DisplayWidth(dpy, screen), 32,
	    visual, depth, cmap);
	if (!drw_fontset_create(drw, stripfonts, LENGTH(stripfonts)))
		die("dwmblocks: no fonts could be loaded.");
	loadtheme();

	a_bar = XInternAtom(dpy, "_DWM_BAR", False);
	a_colormode = XInternAtom(dpy, "_DWM_COLORMODE", False);
	a_block = XInternAtom(dpy, "_DWM_BLOCK", False);
	a_barstate = XInternAtom(dpy, "_DWM_BAR_STATE", False);
	a_bartitle = XInternAtom(dpy, "_DWM_BAR_TITLE", False);

	swa.override_redirect = True;
	swa.background_pixel = 0;
	swa.border_pixel = 0;
	swa.colormap = cmap;
	swa.event_mask = ExposureMask | ButtonPressMask | VisibilityChangeMask;
	swa.cursor = XCreateFontCursor(dpy, XC_left_ptr);
	strip = XCreateWindow(dpy, root, 0, 0, 1, 1, 0, depth, InputOutput,
	    visual, CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWColormap
	    | CWEventMask | CWCursor, &swa);
	XSetClassHint(dpy, strip, &ch);
	XSelectInput(dpy, root, PropertyChangeMask);

	memset(&sa, 0, sizeof sa);
	sa.sa_handler = onterm;
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	tray_init(dpy, screen, root);
	readbarstate();
	readbartext(a_bartitle, bartitle, sizeof bartitle);
	readbar();
	status_init(dpy, root);
}

static void
run(void)
{
	XEvent ev;
	fd_set rfds;
	struct timeval tv;
	time_t last;
	int xfd, tick = 0, maxfd;

	xfd = ConnectionNumber(dpy);
	last = time(NULL);
	while (running) {
		while (XPending(dpy)) {
			XNextEvent(dpy, &ev);
			handle(&ev);
			if (!running)
				break;
		}
		if (!running)
			break;
		if (time(NULL) != last) {
			last = time(NULL);
			status_tick(++tick);
			/* Icons may draw their picture after docking. */
			if (tray_scan())
				redraw();
		}
		FD_ZERO(&rfds);
		FD_SET(xfd, &rfds);
		maxfd = xfd;
		status_watch_set(&rfds, &maxfd);
		tv.tv_sec = 1;
		tv.tv_usec = 0;
		if (select(maxfd + 1, &rfds, NULL, NULL, &tv) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		status_watch_run(&rfds);
	}
}

static void
cleanup(void)
{
	tray_cleanup();
	if (strip)
		XDestroyWindow(dpy, strip);
	XCloseDisplay(dpy);
}

int
main(void)
{
	static int lockfd;
	char lockpath[PATH_MAX];
	const char *xdg = getenv("XDG_RUNTIME_DIR");

	if (xdg && xdg[0])
		snprintf(lockpath, sizeof lockpath, "%s/dwmblocks.lock", xdg);
	else
		snprintf(lockpath, sizeof lockpath, "/tmp/dwmblocks-%d.lock", getuid());
	lockfd = open(lockpath, O_CREAT | O_RDWR, 0644);
	if (lockfd < 0 || flock(lockfd, LOCK_EX | LOCK_NB) < 0) {
		if (lockfd >= 0)
			close(lockfd);
		fprintf(stderr, "dwmblocks: another instance is running\n");
		return EXIT_FAILURE;
	}

	if (!setlocale(LC_CTYPE, "") || !XSupportsLocale())
		fputs("dwmblocks: no locale support\n", stderr);
	if (!(dpy = XOpenDisplay(NULL)))
		die("dwmblocks: cannot open display");
	init_display();
	run();
	cleanup();
	return 0;
}
