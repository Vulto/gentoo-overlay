#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#ifdef XINERAMA
#include <X11/extensions/Xinerama.h>
#endif
#include <X11/Xft/Xft.h>
#include <X11/extensions/Xrender.h>

#define CONFIG_BLOCK_POPUP
#include "config.h"
#include "theme.h"
#include "util.h"
#include "popup.h"

#define OPAQUE 0xffu
#define POPUP_NAMED_FONTS 4

static const char *default_fonts[] = { FONT_DWM, FONT_FA };
static const unsigned int alphas[PopupLast][2] = {
	[PopupNorm] = { OPAQUE, BAR_ALPHA },
	[PopupSel]  = { OPAQUE, BAR_ALPHA },
};

struct Popup {
	PopupCfg cfg;
	Display *dpy;
	Window root, win;
	int screen;
	Visual *visual;
	int depth;
	Colormap cmap;
	Drw *drw;
	Clr *scheme[PopupLast];
	const char *colornames[PopupLast][2];
	Theme theme;
	XIC xic;
	Atom dwmcolormode, dwmblock, dwmpopup;
	int running;
	int x, y;
	unsigned int w, h, rowh, pad;
	int lockfd;
	struct {
		char name[128];
		XftFont *xf;
	} named[POPUP_NAMED_FONTS];
	int nnamed;
};

Drw *
popup_drw(Popup *p)
{
	return p->drw;
}

Clr *
popup_scheme(Popup *p, int i)
{
	if (i < 0 || i >= PopupLast)
		i = PopupNorm;
	return p->scheme[i];
}

unsigned int
popup_w(Popup *p)
{
	return p->w;
}

unsigned int
popup_h(Popup *p)
{
	return p->h;
}

unsigned int
popup_rowh(Popup *p)
{
	return p->rowh;
}

unsigned int
popup_pad(Popup *p)
{
	return p->pad;
}

Display *
popup_dpy(Popup *p)
{
	return p->dpy;
}

Window
popup_root(Popup *p)
{
	return p->root;
}

void
popup_close(Popup *p)
{
	p->running = 0;
}

int
popup_clicked(void)
{
	const char *btn = getenv("BLOCK_BUTTON");

	return btn && atoi(btn) == 1;
}

static void
popup_poke(const char *name)
{
	Display *dpy;
	Atom a;

	if (!name || !name[0])
		return;
	dpy = XOpenDisplay(NULL);
	if (!dpy)
		return;
	a = XInternAtom(dpy, "_DWM_POPUP", False);
	XChangeProperty(dpy, DefaultRootWindow(dpy), a, XA_STRING, 8,
	    PropModeReplace, (unsigned char *)name, (int)strlen(name) + 1);
	XFlush(dpy);
	XCloseDisplay(dpy);
}

static void
popup_refresh(Popup *p)
{
	if (p->cfg.refresh)
		p->cfg.refresh(p);
	else if (p->cfg.setup)
		p->cfg.setup(p);
	popup_redraw(p);
}

void
popup_spawn(const char *fallback)
{
	pid_t pid;
	char self[PATH_MAX];
	ssize_t n;
	int fd;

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
	fd = open("/dev/null", O_RDWR);
	if (fd >= 0) {
		dup2(fd, STDIN_FILENO);
		dup2(fd, STDOUT_FILENO);
		dup2(fd, STDERR_FILENO);
		if (fd > 2)
			close(fd);
	}
	n = readlink("/proc/self/exe", self, sizeof self - 1);
	if (n > 0) {
		self[n] = '\0';
		execl(self, self, "-w", (char *)NULL);
	}
	if (fallback)
		execlp(fallback, fallback, "-w", (char *)NULL);
	_exit(1);
}

static XftFont *
named_font(Popup *p, const char *name)
{
	int i;
	XftFont *xf;

	if (!p || !name || !p->dpy)
		return NULL;
	for (i = 0; i < p->nnamed; i++)
		if (!strcmp(p->named[i].name, name))
			return p->named[i].xf;
	if (p->nnamed >= POPUP_NAMED_FONTS)
		return NULL;
	xf = XftFontOpenName(p->dpy, p->screen, name);
	if (!xf)
		return NULL;
	snprintf(p->named[p->nnamed].name, sizeof p->named[p->nnamed].name, "%s", name);
	p->named[p->nnamed].xf = xf;
	p->nnamed++;
	return xf;
}

unsigned int
popup_font_h(Popup *p, const char *fontname)
{
	XftFont *xf = named_font(p, fontname);

	return xf ? (unsigned)(xf->ascent + xf->descent) : 0;
}

unsigned int
popup_font_w(Popup *p, const char *fontname, const char *text)
{
	XftFont *xf = named_font(p, fontname);
	XGlyphInfo ext;

	if (!xf || !text)
		return 0;
	XftTextExtentsUtf8(p->dpy, xf, (FcChar8 *)text, (int)strlen(text), &ext);
	return (unsigned)ext.xOff;
}

void
popup_text_font(Popup *p, const char *fontname, int scheme,
    int x, int y, unsigned int w, unsigned int h, const char *text)
{
	XftFont *xf = named_font(p, fontname);
	Clr *sc = popup_scheme(p, scheme);
	XftDraw *d;
	XGlyphInfo ext;
	int ty, tx;

	if (!xf || !p->drw || !text || !w || !h)
		return;
	XSetForeground(p->dpy, p->drw->gc, sc[ColBg].pixel);
	XFillRectangle(p->dpy, p->drw->drawable, p->drw->gc, x, y, w, h);
	XftTextExtentsUtf8(p->dpy, xf, (FcChar8 *)text, (int)strlen(text), &ext);
	tx = x + ((int)w - (int)ext.xOff) / 2;
	ty = y + ((int)h - (xf->ascent + xf->descent)) / 2 + xf->ascent;
	if (tx < x)
		tx = x;
	d = XftDrawCreate(p->dpy, p->drw->drawable, p->drw->visual, p->drw->cmap);
	if (!d)
		return;
	XftDrawStringUtf8(d, &sc[ColFg], xf, tx, ty, (FcChar8 *)text, (int)strlen(text));
	XftDrawDestroy(d);
}

void
popup_notify_block(Popup *p, unsigned int signal)
{
	long sig = signal;

	if (!p || !p->dpy || !p->dwmblock)
		return;
	XChangeProperty(p->dpy, p->root, p->dwmblock, XA_CARDINAL, 32,
	    PropModeReplace, (unsigned char *)&sig, 1);
	XFlush(p->dpy);
}

int
popup_lookup(Popup *p, XKeyEvent *ev, char *buf, int bufsz,
    KeySym *ksym, Status *status)
{
	int len;

	*ksym = NoSymbol;
	if (p->xic) {
		len = XmbLookupString(p->xic, ev, buf, bufsz, ksym, status);
	} else {
		len = XLookupString(ev, buf, bufsz, ksym, NULL);
		*status = len > 0 ? XLookupBoth : XLookupKeySym;
	}
	return len;
}

static int
mkdir_p(char *path)
{
	char *p;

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

static int
lock_path(char *buf, size_t n, const char *name)
{
	const char *data = getenv("XDG_DATA_HOME");
	const char *home = getenv("HOME");
	int r;

	if (!name || !name[0])
		return -1;
	if (data && data[0])
		r = snprintf(buf, n, "%s/dwm/%s.lock", data, name);
	else if (home && home[0])
		r = snprintf(buf, n, "%s/.config/local/share/dwm/%s.lock", home, name);
	else
		return -1;
	if (r < 0 || (size_t)r >= n)
		return -1;
	return 0;
}

static int
instance_lock(Popup *p)
{
	char path[PATH_MAX], dir[PATH_MAX], *slash;

	if (lock_path(path, sizeof path, p->cfg.name) < 0)
		return 0;
	snprintf(dir, sizeof dir, "%s", path);
	slash = strrchr(dir, '/');
	if (slash) {
		*slash = '\0';
		mkdir_p(dir);
	}
	p->lockfd = open(path, O_CREAT | O_RDWR, 0644);
	if (p->lockfd < 0)
		return 0;
	if (flock(p->lockfd, LOCK_EX | LOCK_NB) < 0) {
		close(p->lockfd);
		p->lockfd = -1;
		popup_poke(p->cfg.name);
		return 0;
	}
	return 1;
}

static void
applytheme(Popup *p)
{
	char name[THEME_VAL];
	int i;

	theme_current_name(name, sizeof name);
	if (theme_load(&p->theme, name) < 0)
		theme_load(&p->theme, "nord");
	p->colornames[PopupNorm][ColFg] = p->theme.fg;
	p->colornames[PopupNorm][ColBg] = p->theme.bg;
	p->colornames[PopupSel][ColFg] = p->theme.sel_fg;
	p->colornames[PopupSel][ColBg] = p->theme.sel_bg;
	if (!p->drw)
		return;
	for (i = 0; i < PopupLast; i++) {
		if (p->scheme[i])
			drw_scm_free(p->drw, p->scheme[i], 2);
		p->scheme[i] = drw_scm_create(p->drw, p->colornames[i], alphas[i], 2);
	}
	if (p->win) {
		XSetWindowBackground(p->dpy, p->win, p->scheme[PopupNorm][ColBg].pixel);
		XSetWindowBorder(p->dpy, p->win, p->scheme[PopupSel][ColBg].pixel);
	}
}

static void
xinitvisual(Popup *p)
{
	XVisualInfo *infos;
	XRenderPictFormat *fmt;
	XVisualInfo tpl = {
		.screen = p->screen,
		.depth = 32,
		.class = TrueColor
	};
	long masks = VisualScreenMask | VisualDepthMask | VisualClassMask;
	int nitems, i;

	infos = XGetVisualInfo(p->dpy, masks, &tpl, &nitems);
	p->visual = NULL;
	for (i = 0; i < nitems; i++) {
		fmt = XRenderFindVisualFormat(p->dpy, infos[i].visual);
		if (fmt && fmt->type == PictTypeDirect && fmt->direct.alphaMask) {
			p->visual = infos[i].visual;
			p->depth = infos[i].depth;
			p->cmap = XCreateColormap(p->dpy, p->root, p->visual, AllocNone);
			break;
		}
	}
	XFree(infos);
	if (!p->visual) {
		p->visual = DefaultVisual(p->dpy, p->screen);
		p->depth = DefaultDepth(p->dpy, p->screen);
		p->cmap = DefaultColormap(p->dpy, p->screen);
	}
}

static void
place(Popup *p)
{
	int mx = 0, my = 0, mw, mh, hpad, px, py, di;
	unsigned int du;
	Window dw;

	mw = DisplayWidth(p->dpy, p->screen);
	mh = DisplayHeight(p->dpy, p->screen);
#ifdef XINERAMA
	{
		int n, i = 0;
		XineramaScreenInfo *info = XineramaQueryScreens(p->dpy, &n);

		if (info) {
			if (XQueryPointer(p->dpy, p->root, &dw, &dw, &px, &py, &di, &di, &du)) {
				for (i = 0; i < n; i++)
					if (px >= info[i].x_org && px < info[i].x_org + info[i].width
					 && py >= info[i].y_org && py < info[i].y_org + info[i].height)
						break;
				if (i >= n)
					i = 0;
			}
			mx = info[i].x_org;
			my = info[i].y_org;
			mw = info[i].width;
			mh = info[i].height;
			XFree(info);
		}
	}
#endif
	(void)mh;
	hpad = mw * (100 - MIN(BARW, 100)) / 200;
	p->x = mx + mw - hpad - (int)p->w;
	if (p->x < mx + hpad)
		p->x = mx + hpad;
	p->y = my + (int)BARPADV + (int)POPUP_BARH + (int)POPUP_GAP;
}

static int
pointer_in_win(Popup *p, int rx, int ry)
{
	int b = (int)POPUP_BORDER;

	return rx >= p->x - b && rx < p->x + (int)p->w + b
	    && ry >= p->y - b && ry < p->y + (int)p->h + b;
}

static void
waitmapped(Popup *p)
{
	XWindowAttributes wa;
	XEvent ev;

	for (;;) {
		XGetWindowAttributes(p->dpy, p->win, &wa);
		if (wa.map_state == IsViewable)
			return;
		XMaskEvent(p->dpy, StructureNotifyMask, &ev);
	}
}

static void
grabinput(Popup *p)
{
	struct timespec ts = { .tv_sec = 0, .tv_nsec = 1000000 };
	int i, gotk = 0, gotp = 0;

	for (i = 0; i < 1000; i++) {
		if (!gotk && XGrabKeyboard(p->dpy, p->win, True, GrabModeAsync,
		    GrabModeAsync, CurrentTime) == GrabSuccess)
			gotk = 1;
		if (!gotp && XGrabPointer(p->dpy, p->win, False,
		    ButtonPressMask | ButtonReleaseMask,
		    GrabModeAsync, GrabModeAsync, None, None, CurrentTime) == GrabSuccess)
			gotp = 1;
		if (gotk && gotp)
			break;
		nanosleep(&ts, NULL);
	}
	XSetInputFocus(p->dpy, p->win, RevertToParent, CurrentTime);
}

void
popup_redraw(Popup *p)
{
	if (p->cfg.draw)
		p->cfg.draw(p);
	if (p->drw && p->win)
		drw_map(p->drw, p->win, 0, 0, p->w, p->h);
}

void
popup_set_size(Popup *p, unsigned int w, unsigned int h)
{
	if (w)
		p->w = w;
	if (h)
		p->h = h;
	if (!p->win)
		return;
	place(p);
	XMoveResizeWindow(p->dpy, p->win, p->x, p->y, p->w, p->h);
	drw_resize(p->drw, p->w, p->h);
}

int
popup_open(const PopupCfg *cfg)
{
	Popup p = { 0 };
	XSetWindowAttributes swa;
	XClassHint ch;
	XIM xim;
	XEvent ev;
	int i;
	const char **fonts;
	size_t nfonts;

	if (!cfg || !cfg->name)
		return 1;
	p.cfg = *cfg;
	p.w = cfg->w;
	p.h = cfg->h;
	p.lockfd = -1;
	p.running = 1;

	if (!instance_lock(&p))
		return 0;
	if (!setlocale(LC_ALL, "") || !XSupportsLocale())
		fputs("warning: no locale support\n", stderr);
	XSetLocaleModifiers("");
	if (!(p.dpy = XOpenDisplay(NULL)))
		die("cannot open display");
	p.screen = DefaultScreen(p.dpy);
	p.root = RootWindow(p.dpy, p.screen);
	xinitvisual(&p);
	applytheme(&p);

	p.drw = drw_create(p.dpy, p.screen, p.root, p.w ? p.w : 1,
	    DisplayHeight(p.dpy, p.screen), p.visual, p.depth, p.cmap);
	fonts = default_fonts;
	nfonts = LENGTH(default_fonts);
	if (!drw_fontset_create(p.drw, fonts, nfonts))
		die("no fonts could be loaded.");
	p.pad = p.drw->fonts->h;
	p.rowh = p.drw->fonts->h + 8;
	applytheme(&p);

	if (p.cfg.setup)
		p.cfg.setup(&p);
	if (!p.w)
		p.w = 200;
	if (!p.h)
		p.h = p.rowh;
	place(&p);

	ch.res_name = (char *)p.cfg.name;
	ch.res_class = (char *)p.cfg.name;
	swa.override_redirect = True;
	swa.background_pixel = p.scheme[PopupNorm][ColBg].pixel;
	swa.border_pixel = p.scheme[PopupSel][ColBg].pixel;
	swa.colormap = p.cmap;
	swa.event_mask = ExposureMask | KeyPressMask | ButtonPressMask
	    | VisibilityChangeMask | FocusChangeMask | StructureNotifyMask;
	p.win = XCreateWindow(p.dpy, p.root, p.x, p.y, p.w, p.h, 0,
	    p.depth, CopyFromParent, p.visual,
	    CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWColormap | CWEventMask,
	    &swa);
	XSetWindowBorderWidth(p.dpy, p.win, 0);
	XSetClassHint(p.dpy, p.win, &ch);

	xim = XOpenIM(p.dpy, NULL, NULL, NULL);
	if (xim)
		p.xic = XCreateIC(xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
		    XNClientWindow, p.win, XNFocusWindow, p.win, NULL);

	p.dwmcolormode = XInternAtom(p.dpy, "_DWM_COLORMODE", False);
	p.dwmblock = XInternAtom(p.dpy, "_DWM_BLOCK", False);
	p.dwmpopup = XInternAtom(p.dpy, "_DWM_POPUP", False);
	XSelectInput(p.dpy, p.root, PropertyChangeMask);
	XMapRaised(p.dpy, p.win);
	waitmapped(&p);
	grabinput(&p);
	drw_resize(p.drw, p.w, p.h);
	popup_redraw(&p);

	{
		int xfd = ConnectionNumber(p.dpy);
		time_t last = time(NULL);

		while (p.running) {
			while (XPending(p.dpy)) {
				XNextEvent(p.dpy, &ev);
				if (XFilterEvent(&ev, p.win))
					continue;
				switch (ev.type) {
				case Expose:
					if (ev.xexpose.count == 0)
						popup_redraw(&p);
					break;
				case KeyPress:
					if (p.cfg.key)
						p.cfg.key(&p, &ev.xkey);
					break;
				case ButtonPress:
					if (!pointer_in_win(&p, ev.xbutton.x_root, ev.xbutton.y_root)) {
						if (ev.xbutton.button != Button4 && ev.xbutton.button != Button5)
							p.running = 0;
						break;
					}
					if (p.cfg.button)
						p.cfg.button(&p, &ev.xbutton);
					break;
				case VisibilityNotify:
					if (ev.xvisibility.state != VisibilityUnobscured)
						XRaiseWindow(p.dpy, p.win);
					break;
				case FocusOut:
					if (ev.xfocus.window == p.win && ev.xfocus.mode == NotifyNormal)
						p.running = 0;
					break;
				case PropertyNotify:
					if (ev.xproperty.window != p.root)
						break;
					if (ev.xproperty.atom == p.dwmcolormode) {
						applytheme(&p);
						popup_redraw(&p);
					} else if (ev.xproperty.atom == p.dwmpopup) {
						Atom actual;
						int fmt;
						unsigned long n, extra;
						unsigned char *prop = NULL;

						if (XGetWindowProperty(p.dpy, p.root, p.dwmpopup, 0, 64, False,
						    XA_STRING, &actual, &fmt, &n, &extra, &prop) == Success && prop) {
							if (!strcmp((char *)prop, p.cfg.name))
								popup_refresh(&p);
							XFree(prop);
						}
					}
					break;
				}
			}
			if (!p.running)
				break;
			{
				fd_set rfds;
				struct timeval tv, *tvp = NULL;
				int maxfd = xfd, pfd = -1;
				time_t now = time(NULL);

				if (p.cfg.interval) {
					time_t due = last + (time_t)p.cfg.interval;

					if (due <= now) {
						popup_refresh(&p);
						last = now;
						continue;
					}
					tv.tv_sec = due - now;
					tv.tv_usec = 0;
					tvp = &tv;
				}
				FD_ZERO(&rfds);
				FD_SET(xfd, &rfds);
				if (p.cfg.pollfd && (pfd = p.cfg.pollfd(&p)) >= 0) {
					FD_SET(pfd, &rfds);
					if (pfd > maxfd)
						maxfd = pfd;
				}
				if (p.cfg.pollrun && (!tvp || tv.tv_sec > 1)) {
					tv.tv_sec = 1; /* watchdog cadence */
					tv.tv_usec = 0;
					tvp = &tv;
				}
				select(maxfd + 1, &rfds, NULL, NULL, tvp);
				if (p.cfg.pollrun)
					p.cfg.pollrun(&p);
			}
		}
	}

	if (p.cfg.cleanup)
		p.cfg.cleanup(&p);
	XUngrabKeyboard(p.dpy, CurrentTime);
	XUngrabPointer(p.dpy, CurrentTime);
	for (i = 0; i < p.nnamed; i++)
		XftFontClose(p.dpy, p.named[i].xf);
	for (i = 0; i < PopupLast; i++)
		drw_scm_free(p.drw, p.scheme[i], 2);
	drw_free(p.drw);
	XDestroyWindow(p.dpy, p.win);
	XCloseDisplay(p.dpy);
	if (p.lockfd >= 0)
		close(p.lockfd);
	return 0;
}
