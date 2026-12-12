/* XEmbed tray. The app windows are children of a default-visual host placed
 * over the tray cells. There is no compositor, so _NET_WM_WINDOW_OPACITY does
 * nothing: the host is kept above the strip and each icon shows its own
 * content. An icon whose window is one flat color has no picture of its own;
 * its cell is cut out of the host with the Shape extension so the Nerd Font
 * glyph drawn on the strip shows through. Clicks still land on the icon
 * windows and are forwarded by tray_button. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/Xcomposite.h>

#include "config.h"
#include "strip.h"
#include "systray.h"
#include "util.h"

#define SYSTEM_TRAY_REQUEST_DOCK 0
#define XEMBED_EMBEDDED_NOTIFY 0
#define XEMBED_WINDOW_ACTIVATE 1
#define XEMBED_MAPPED (1 << 0)
#define XEMBED_EMBEDDED_VERSION 0

typedef struct Icon Icon;
struct Icon {
	Window win;
	Window parent;
	const char *glyph;
	char klass[64];
	int rank;
	int embed_mapped;
	int veiled;
	int native;
	int cx, cw, ch;
	Icon *next;
};

static Display *dpy;
static Window root, host;
static int screen;
static int hostdepth;
static int shape_ok;
static int comp_ok;
static int rankseq = 1000;
static int hostx = -1000, hosty = -1000, hostw = 1, hosth = 1;
static int hostveiled, hostmapped;
static Icon *icons;

static Atom a_tray, a_opcode, a_orient, a_horz, a_xembed, a_xembedinfo, a_manager;
static Atom a_wmtype, a_dock, a_normal, a_opacity, a_shadow;
static Atom a_bypass;

static Icon *
findicon(Window w)
{
	Icon *ic;

	for (ic = icons; ic; ic = ic->next)
		if (ic->win == w)
			return ic;
	return NULL;
}

static void
xsend(Window w, Atom type, long d0, long d1, long d2, long d3, long d4)
{
	XEvent ev = {0};

	ev.xclient.type = ClientMessage;
	ev.xclient.window = w;
	ev.xclient.message_type = type;
	ev.xclient.format = 32;
	ev.xclient.data.l[0] = d0;
	ev.xclient.data.l[1] = d1;
	ev.xclient.data.l[2] = d2;
	ev.xclient.data.l[3] = d3;
	ev.xclient.data.l[4] = d4;
	XSendEvent(dpy, w, False, NoEventMask, &ev);
}

static void
set_opacity(Window w, unsigned long opacity)
{
	if (!a_opacity || !w)
		return;
	XChangeProperty(dpy, w, a_opacity, XA_CARDINAL, 32, PropModeReplace,
	    (unsigned char *)&opacity, 1);
	if (a_shadow) {
		unsigned long shadow = 0;
		XChangeProperty(dpy, w, a_shadow, XA_CARDINAL, 32, PropModeReplace,
		    (unsigned char *)&shadow, 1);
	}
}

/* Drop an empty bounding region left on the icon. An empty bounding region
 * makes the window miss clicks. */
static void
unshape(Window w)
{
	if (!shape_ok || !w)
		return;
	XShapeCombineMask(dpy, w, ShapeBounding, 0, 0, None, ShapeSet);
	XShapeCombineMask(dpy, w, ShapeInput, 0, 0, None, ShapeSet);
}

static void
veil(Window w)
{
	Window dummy, parent, *ch = NULL;
	unsigned int i, n = 0;

	set_opacity(w, 0);
	unshape(w);
	if (!XQueryTree(dpy, w, &dummy, &parent, &ch, &n))
		return;
	for (i = 0; i < n; i++)
		veil(ch[i]);
	if (ch)
		XFree(ch);
}

static void
unveil(Window w)
{
	Window dummy, parent, *children = NULL;
	unsigned int i, n = 0;

	if (!w)
		return;
	XDeleteProperty(dpy, w, a_opacity);
	XDeleteProperty(dpy, w, a_shadow);
	unshape(w);
	if (!XQueryTree(dpy, w, &dummy, &parent, &children, &n))
		return;
	for (i = 0; i < n; i++)
		unveil(children[i]);
	if (children)
		XFree(children);
}

static void
park(Icon *ic)
{
	if (!ic)
		return;
	if (ic->parent != host) {
		XReparentWindow(dpy, ic->win, host, 0, 0);
		ic->parent = host;
	}
	XUnmapWindow(dpy, ic->win);
	ic->cx = ic->cw = ic->ch = -1;
}

static int
sameclass(const char *a, const char *b)
{
	return a && b && a[0] && b[0] && !strcasecmp(a, b);
}

static const char *
pickglyph(const char *klass, const char *name, int *rank)
{
	int i;

	for (i = 0; i < (int)LENGTH(trayglyphs); i++) {
		if (sameclass(klass, trayglyphs[i].klass) || sameclass(name, trayglyphs[i].klass)) {
			*rank = i;
			return trayglyphs[i].glyph;
		}
	}
	*rank = rankseq++;
	return tray_fallback;
}

static int
readmapped(Window w)
{
	Atom actual;
	int format;
	unsigned long n, left;
	unsigned char *p = NULL;
	int mapped = 1;

	if (XGetWindowProperty(dpy, w, a_xembedinfo, 0, 2, False, a_xembedinfo,
	    &actual, &format, &n, &left, &p) == Success && p) {
		if (n >= 2)
			mapped = (((unsigned long *)p)[1] & XEMBED_MAPPED) != 0;
		XFree(p);
	}
	return mapped;
}


/* Does the icon window draw a picture of its own? Read its Composite pixmap
 * (works even when the window is covered or shaped out) and see whether it
 * holds more than one color. A flat window, like ffs-tray, has none. */
static int
has_picture(Window w)
{
	XWindowAttributes wa;
	Pixmap pm;
	XImage *im;
	unsigned long first;
	int x, y, found = 0;

	if (!comp_ok || !XGetWindowAttributes(dpy, w, &wa) || wa.width < 1 || wa.height < 1)
		return 0;
	pm = XCompositeNameWindowPixmap(dpy, w);
	if (!pm)
		return 0;
	im = XGetImage(dpy, pm, 0, 0, (unsigned)wa.width, (unsigned)wa.height, AllPlanes, ZPixmap);
	if (im) {
		first = XGetPixel(im, 0, 0);
		/* One flat color that is not black is still a picture. */
		found = (first & 0xffffff) != 0;
		for (y = 0; y < wa.height && !found; y++)
			for (x = 0; x < wa.width; x++)
				if (XGetPixel(im, x, y) != first) {
					found = 1;
					break;
				}
		XDestroyImage(im);
	}
	XFreePixmap(dpy, pm);
	return found;
}

/* Re-check every icon. Returns 1 if any icon switched between its own
 * picture and the glyph. */
static int
scan_pictures(void)
{
	Icon *ic;
	int changed = 0, nat;

	for (ic = icons; ic; ic = ic->next) {
		nat = has_picture(ic->win);
		if (nat != ic->native) {
			ic->native = nat;
			changed = 1;
		}
	}
	return changed;
}

static int
is_normal_app_window(Window w)
{
	Atom actual;
	int format;
	unsigned long n, left, i;
	unsigned char *p = NULL;
	int found = 0;

	if (!a_wmtype || !a_normal)
		return 0;
	if (XGetWindowProperty(dpy, w, a_wmtype, 0, 8, False, XA_ATOM,
	    &actual, &format, &n, &left, &p) != Success || !p)
		return 0;
	for (i = 0; i < n; i++) {
		if (((Atom *)p)[i] == a_normal) {
			found = 1;
			break;
		}
	}
	XFree(p);
	return found;
}

static void
inserticon(Icon *ic)
{
	Icon **pp;

	for (pp = &icons; *pp; pp = &(*pp)->next)
		if (ic->rank < (*pp)->rank)
			break;
	ic->next = *pp;
	*pp = ic;
}

static void
dock(Window w)
{
	Icon *ic;
	XClassHint hint = {0};
	XWindowAttributes wa;
	char klass[64] = "", name[64] = "";
	int rank, duplicate = 0;

	if (!w || w == host || w == root || findicon(w))
		return;
	if (!XGetWindowAttributes(dpy, w, &wa))
		return;
	if (wa.depth != hostdepth)
		return;
	if (is_normal_app_window(w))
		return;
	if (XGetClassHint(dpy, w, &hint)) {
		if (hint.res_class)
			snprintf(klass, sizeof klass, "%s", hint.res_class);
		if (hint.res_name)
			snprintf(name, sizeof name, "%s", hint.res_name);
		for (ic = icons; ic; ic = ic->next) {
			if (sameclass(ic->klass, klass) || sameclass(ic->klass, name)) {
				duplicate = 1;
				break;
			}
		}
		if (hint.res_name)
			XFree(hint.res_name);
		if (hint.res_class)
			XFree(hint.res_class);
		if (duplicate)
			return;
	}

	ic = ecalloc(1, sizeof *ic);
	ic->win = w;
	ic->parent = None;
	ic->cx = ic->cw = ic->ch = -1;
	snprintf(ic->klass, sizeof ic->klass, "%s", klass[0] ? klass : name);
	ic->glyph = pickglyph(klass, name, &rank);
	ic->rank = rank;
	ic->embed_mapped = readmapped(w);
	inserticon(ic);
	if (comp_ok)
		XCompositeRedirectWindow(dpy, w, CompositeRedirectAutomatic);
	ic->native = has_picture(w);

	XSelectInput(dpy, w, StructureNotifyMask | PropertyChangeMask);
	XSetWindowBorderWidth(dpy, w, 0);
	XAddToSaveSet(dpy, w);
	XReparentWindow(dpy, w, host, 0, 0);
	ic->parent = host;
	veil(w);
	ic->veiled = 1;
	xsend(w, a_xembed, CurrentTime, XEMBED_EMBEDDED_NOTIFY, 0, host, XEMBED_EMBEDDED_VERSION);
	xsend(w, a_xembed, CurrentTime, XEMBED_WINDOW_ACTIVATE, 0, host, XEMBED_EMBEDDED_VERSION);
	if (ic->embed_mapped)
		XMapWindow(dpy, w);
	strip_blocks_changed();
}

static void
adopt(void)
{
	Window dummy, parent, *children = NULL;
	unsigned int i, n = 0;

	if (!XQueryTree(dpy, root, &dummy, &parent, &children, &n))
		return;
	for (i = 0; i < n; i++) {
		Atom actual;
		int format;
		unsigned long ni, bytes;
		unsigned char *info = NULL;

		if (XGetWindowProperty(dpy, children[i], a_xembedinfo, 0, 2, False,
		    a_xembedinfo, &actual, &format, &ni, &bytes, &info) == Success && info) {
			if (ni >= 2 && !is_normal_app_window(children[i]))
				dock(children[i]);
			XFree(info);
		}
	}
	if (children)
		XFree(children);
}

void
tray_init(Display *d, int scr, Window r)
{
	XSetWindowAttributes wa;
	char sel[32];
	long orient;
	int evbase, errbase;
	int depth;
	Visual *visual;
	Colormap cmap;

	dpy = d;
	root = r;
	screen = scr;
	/* Tray clients are depth 24. The argb strip cannot be their parent. */
	depth = hostdepth = DefaultDepth(dpy, screen);
	visual = DefaultVisual(dpy, screen);
	cmap = DefaultColormap(dpy, screen);
	snprintf(sel, sizeof sel, "_NET_SYSTEM_TRAY_S%d", screen);
	a_tray = XInternAtom(dpy, sel, False);
	a_opcode = XInternAtom(dpy, "_NET_SYSTEM_TRAY_OPCODE", False);
	a_orient = XInternAtom(dpy, "_NET_SYSTEM_TRAY_ORIENTATION", False);
	a_horz = XInternAtom(dpy, "_NET_SYSTEM_TRAY_ORIENTATION_HORZ", False);
	a_xembed = XInternAtom(dpy, "_XEMBED", False);
	a_xembedinfo = XInternAtom(dpy, "_XEMBED_INFO", False);
	a_manager = XInternAtom(dpy, "MANAGER", False);
	a_wmtype = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
	a_dock = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DOCK", False);
	a_normal = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_NORMAL", False);
	a_opacity = XInternAtom(dpy, "_NET_WM_WINDOW_OPACITY", False);
	a_shadow = XInternAtom(dpy, "_COMPTON_SHADOW", False);
	shape_ok = XShapeQueryExtension(dpy, &evbase, &errbase);
	comp_ok = shape_ok && XCompositeQueryExtension(dpy, &evbase, &errbase);
	a_bypass = XInternAtom(dpy, "_NET_WM_BYPASS_COMPOSITOR", False);

	wa.override_redirect = True;
	wa.background_pixel = 0;
	wa.border_pixel = 0;
	wa.colormap = cmap;
	wa.event_mask = SubstructureNotifyMask | StructureNotifyMask | ButtonPressMask | VisibilityChangeMask;
	host = XCreateWindow(dpy, root, -1000, -1000, 1, 1, 0, depth, InputOutput, visual,
	    CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWColormap | CWEventMask, &wa);
	XChangeProperty(dpy, host, a_wmtype, XA_ATOM, 32, PropModeReplace,
	    (unsigned char *)&a_dock, 1);
	XSetClassHint(dpy, host, &(XClassHint){"dwmblocks", "dwmblocks"});
	{
		unsigned long bypass = 1;
		XChangeProperty(dpy, host, a_bypass, XA_CARDINAL, 32, PropModeReplace,
		    (unsigned char *)&bypass, 1);
	}
	orient = (long)a_horz;
	XChangeProperty(dpy, host, a_orient, XA_CARDINAL, 32, PropModeReplace,
	    (unsigned char *)&orient, 1);
	XSetSelectionOwner(dpy, a_tray, host, CurrentTime);
	if (XGetSelectionOwner(dpy, a_tray) != host) {
		fprintf(stderr, "dwmblocks: could not own the system tray\n");
		return;
	}
	XMapWindow(dpy, host);
	set_opacity(host, 0);
	hostveiled = 1;
	xsend(root, a_manager, CurrentTime, a_tray, host, 0, 0);
	adopt();
}


int
tray_button(XButtonEvent *src)
{
	Icon *ic;
	XEvent ev = {0};
	int hx, hy, x, y;

	if (!host || !src || hostw < 1 || hosth < 1)
		return 0;
	if (src->x_root < hostx || src->x_root >= hostx + hostw
	    || src->y_root < hosty || src->y_root >= hosty + hosth)
		return 0;
	hx = src->x_root - hostx;
	hy = src->y_root - hosty;
	for (ic = icons; ic; ic = ic->next) {
		if (!ic->embed_mapped || ic->cx < 0)
			continue;
		if (hx < ic->cx || hx >= ic->cx + ic->cw)
			continue;
		x = hx - ic->cx;
		y = hy;
		if (y < 0)
			y = 0;
		ev.xbutton.type = ButtonPress;
		ev.xbutton.serial = src->serial;
		ev.xbutton.send_event = True;
		ev.xbutton.display = dpy;
		ev.xbutton.window = ic->win;
		ev.xbutton.root = root;
		ev.xbutton.subwindow = None;
		ev.xbutton.time = src->time;
		ev.xbutton.x = x;
		ev.xbutton.y = y;
		ev.xbutton.x_root = src->x_root;
		ev.xbutton.y_root = src->y_root;
		ev.xbutton.state = src->state;
		ev.xbutton.button = src->button;
		ev.xbutton.same_screen = True;
		XSendEvent(dpy, ic->win, False, ButtonPressMask, &ev);
		ev.xbutton.type = ButtonRelease;
		ev.xbutton.state = src->state | (Button1Mask << (src->button - Button1));
		XSendEvent(dpy, ic->win, False, ButtonReleaseMask, &ev);
		XFlush(dpy);
		return 1;
	}
	return 0;
}

/* The strip was raised over the host: put the host back on top. */
void
tray_event(const XEvent *ev)
{
	if (ev->type == VisibilityNotify && ev->xvisibility.window == host)
		tray_raise();
}

void
tray_raise(void)
{
	if (host && hostw > 1 && hostx > -1000)
		XRaiseWindow(dpy, host);
}

void
tray_cleanup(void)
{
	Icon *ic;

	if (!dpy || !host)
		return;
	XSetSelectionOwner(dpy, a_tray, None, CurrentTime);
	for (ic = icons; ic; ic = ic->next) {
		unveil(ic->win);
		if (comp_ok)
			XCompositeUnredirectWindow(dpy, ic->win, CompositeRedirectAutomatic);
		XReparentWindow(dpy, ic->win, root, 0, 0);
		XMapWindow(dpy, ic->win);
	}
	XDestroyWindow(dpy, host);
	host = None;
}

int
tray_clientmessage(XClientMessageEvent *ev)
{
	if (!host || ev->message_type != a_opcode)
		return 0;
	if (ev->data.l[1] != SYSTEM_TRAY_REQUEST_DOCK)
		return 0;
	if (ev->window != host)
		return 0;
	dock((Window)ev->data.l[2]);
	return 1;
}

void
tray_destroy(Window w)
{
	Icon **pp, *ic;

	for (pp = &icons; *pp && (*pp)->win != w; pp = &(*pp)->next);
	if (!*pp)
		return;
	ic = *pp;
	*pp = ic->next;
	free(ic);
	strip_blocks_changed();
}

void
tray_reparent(Window w, Window newparent)
{
	Icon *ic = findicon(w);

	if (!ic)
		return;
	ic->parent = newparent;
	if (newparent != host)
		tray_destroy(w);
}

void
tray_unmap(Window w)
{
	Icon *ic = findicon(w);

	if (ic && ic->embed_mapped)
		XMapRaised(dpy, ic->win);
}


static int
window_alive(Window w)
{
	XWindowAttributes wa;

	if (!w)
		return 0;
	return XGetWindowAttributes(dpy, w, &wa) != 0;
}

static void
refresh_klass(Icon *ic)
{
	XClassHint hint = {0};
	char klass[64] = "", name[64] = "";
	int rank;

	if (!XGetClassHint(dpy, ic->win, &hint))
		return;
	if (hint.res_class)
		snprintf(klass, sizeof klass, "%s", hint.res_class);
	if (hint.res_name)
		snprintf(name, sizeof name, "%s", hint.res_name);
	if (hint.res_name)
		XFree(hint.res_name);
	if (hint.res_class)
		XFree(hint.res_class);
	if (!klass[0] && !name[0])
		return;
	snprintf(ic->klass, sizeof ic->klass, "%s", klass[0] ? klass : name);
	ic->glyph = pickglyph(klass[0] ? klass : ic->klass, name, &rank);
	ic->rank = rank;
}

void
tray_prune(void)
{
	Icon *ic, *next;
	Icon **pp;

	for (ic = icons; ic; ic = next) {
		next = ic->next;
		if (window_alive(ic->win))
			continue;
		for (pp = &icons; *pp && *pp != ic; pp = &(*pp)->next);
		if (*pp)
			*pp = ic->next;
		free(ic);
	}
}

void
tray_property(XPropertyEvent *ev)
{
	Icon *ic = findicon(ev->window);
	int mapped;

	if (!ic)
		return;
	if (ev->atom == XA_WM_CLASS) {
		refresh_klass(ic);
		strip_blocks_changed();
		return;
	}
	if (ev->atom != a_xembedinfo)
		return;
	mapped = readmapped(ic->win);
	if (mapped == ic->embed_mapped)
		return;
	ic->embed_mapped = mapped;
	if (mapped)
		XMapWindow(dpy, ic->win);
	else
		park(ic);
	strip_blocks_changed();
}

int
tray_scan(void)
{
	return scan_pictures();
}

int
tray_count(void)
{
	Icon *ic;
	int n = 0;

	for (ic = icons; ic; ic = ic->next)
		if (ic->embed_mapped)
			n++;
	return n;
}

/* 1 if tray item index draws its own picture (no glyph wanted). */
int
tray_native(int index)
{
	Icon *ic;
	int n = 0;

	for (ic = icons; ic; ic = ic->next) {
		if (!ic->embed_mapped)
			continue;
		if (n == index)
			return ic->native;
		n++;
	}
	return 0;
}

const char *
tray_glyph(int index)
{
	Icon *ic;
	int n = 0;

	for (ic = icons; ic; ic = ic->next) {
		if (!ic->embed_mapped)
			continue;
		if (n == index)
			return ic->glyph;
		n++;
	}
	return tray_fallback;
}

/* Keep the host's bounding shape over icons that draw their own picture and
 * cut out the cells of icons that rely on the glyph. The input shape stays
 * whole, so clicks still reach the icon windows. */
static void
tray_shape(const int *xs, const int *ws, int n, int h)
{
	XRectangle rects[64];
	XRectangle *r = rects;
	Icon *ic;
	int i = 0, nr = 0, cut = 0;

	if (!shape_ok || !comp_ok)
		return;
	if (n > (int)LENGTH(rects))
		r = calloc((size_t)n, sizeof *r);
	if (!r)
		return;
	for (ic = icons; ic; ic = ic->next) {
		if (!ic->embed_mapped || i >= n)
			continue;
		if (ic->native) {
			r[nr].x = (short)xs[i];
			r[nr].y = 0;
			r[nr].width = (unsigned short)(ws[i] > 0 ? ws[i] : 1);
			r[nr].height = (unsigned short)h;
			nr++;
		} else
			cut = 1;
		i++;
	}
	if (cut)
		XShapeCombineRectangles(dpy, host, ShapeBounding, 0, 0, r, nr, ShapeSet, Unsorted);
	else
		XShapeCombineMask(dpy, host, ShapeBounding, 0, 0, None, ShapeSet);
	if (r != rects)
		free(r);
}

void
tray_place(int x, int y, const int *xs, const int *ws, int n, int h)
{
	Icon *ic;
	int i = 0, span = 0, wi;

	if (!host)
		return;
	if (!xs || !ws || n <= 0 || h < 1) {
		if (hostmapped) {
			XUnmapWindow(dpy, host);
			hostmapped = 0;
		}
		if (hostx != -1000 || hosty != -1000 || hostw != 1 || hosth != 1) {
			XMoveResizeWindow(dpy, host, -1000, -1000, 1, 1);
			hostx = hosty = -1000;
			hostw = hosth = 1;
		}
		return;
	}
	span = xs[n - 1] + (ws[n - 1] > 0 ? ws[n - 1] : 1);
	if (span < 1)
		span = 1;
	if (hostx != x || hosty != y || hostw != span || hosth != h) {
		XMoveResizeWindow(dpy, host, x, y, (unsigned)span, (unsigned)h);
		hostx = x;
		hosty = y;
		hostw = span;
		hosth = h;
		hostveiled = 0;
	}
	if (!hostveiled) {
		set_opacity(host, 0);
		hostveiled = 1;
	}
	if (!hostmapped) {
		XMapWindow(dpy, host);
		XMapSubwindows(dpy, host);
		hostmapped = 1;
		tray_raise();
	}
	for (ic = icons; ic; ic = ic->next) {
		if (!ic->embed_mapped || i >= n)
			continue;
		wi = ws[i] > 0 ? ws[i] : 1;
		if (ic->parent != host) {
			XReparentWindow(dpy, ic->win, host, xs[i], 0);
			ic->parent = host;
			ic->cx = -1;
		}
		if (ic->cx != xs[i] || ic->cw != wi || ic->ch != h) {
			XMoveResizeWindow(dpy, ic->win, xs[i], 0, (unsigned)wi, (unsigned)h);
			XMapRaised(dpy, ic->win);
			ic->cx = xs[i];
			ic->cw = wi;
			ic->ch = h;
			ic->veiled = 0;
		}
		if (!ic->veiled) {
			veil(ic->win);
			ic->veiled = 1;
		}
		i++;
	}
	tray_shape(xs, ws, n, h);
	tray_raise();
}
