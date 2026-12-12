/* Shared override-redirect popup for status blocks (tasks, clock, …). */

#ifndef BLOCKS_POPUP_H
#define BLOCKS_POPUP_H

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xft/Xft.h>

#include "drw.h"

enum { PopupNorm, PopupSel, PopupLast };

typedef struct Popup Popup;

typedef struct {
	const char *name; /* class hint and lock file stem */
	unsigned int w, h;
	unsigned int interval; /* seconds; 0 = follow the bar via _DWM_POPUP */
	void (*setup)(Popup *p);
	void (*refresh)(Popup *p); /* reload data; falls back to setup */
	void (*draw)(Popup *p);
	void (*key)(Popup *p, XKeyEvent *ev);
	void (*button)(Popup *p, XButtonEvent *ev);
	void (*cleanup)(Popup *p);
	/* Optional background work, never blocking the loop: pollfd returns an
	 * fd to watch (or -1); pollrun runs after every wake-up (fd ready or
	 * the 1s cap) and must not block. */
	int (*pollfd)(Popup *p);
	void (*pollrun)(Popup *p);
} PopupCfg;

int popup_open(const PopupCfg *cfg);
void popup_close(Popup *p);
void popup_redraw(Popup *p);
void popup_set_size(Popup *p, unsigned int w, unsigned int h);

Drw *popup_drw(Popup *p);
Clr *popup_scheme(Popup *p, int i);
unsigned int popup_w(Popup *p);
unsigned int popup_h(Popup *p);
unsigned int popup_rowh(Popup *p);
unsigned int popup_pad(Popup *p);
Display *popup_dpy(Popup *p);
Window popup_root(Popup *p);

int popup_lookup(Popup *p, XKeyEvent *ev, char *buf, int bufsz,
    KeySym *ksym, Status *status);
void popup_notify_block(Popup *p, unsigned int signal);
unsigned int popup_font_h(Popup *p, const char *fontname);
unsigned int popup_font_w(Popup *p, const char *fontname, const char *text);
void popup_text_font(Popup *p, const char *fontname, int scheme,
    int x, int y, unsigned int w, unsigned int h, const char *text);

int popup_clicked(void);
void popup_spawn(const char *fallback);

#endif
