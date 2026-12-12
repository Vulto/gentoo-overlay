#ifndef SYSTRAY_H
#define SYSTRAY_H

#include <X11/Xlib.h>

void tray_init(Display *dpy, int screen, Window root);
void tray_cleanup(void);
int tray_clientmessage(XClientMessageEvent *ev);
void tray_destroy(Window w);
void tray_prune(void);
void tray_reparent(Window w, Window newparent);
void tray_unmap(Window w);
void tray_property(XPropertyEvent *ev);
int tray_count(void);
int tray_scan(void);
int tray_native(int index);
const char *tray_glyph(int index);
/* Move the tray host over the glyph span. x,y are screen coordinates.
 * xs/ws are cell positions relative to that span. n is tray_count().
 * n <= 0 parks the host off-screen. */
void tray_place(int x, int y, const int *xs, const int *ws, int n, int h);
void tray_raise(void);
void tray_event(const XEvent *ev);
int  tray_button(XButtonEvent *ev);

#endif
