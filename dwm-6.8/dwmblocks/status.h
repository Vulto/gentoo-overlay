#ifndef STATUS_H
#define STATUS_H

#include <X11/Xlib.h>
#include <sys/select.h>

void status_init(Display *dpy, Window root);
void status_tick(int t);
void status_click(unsigned int signal, int btn);
void status_refresh(unsigned int signal);
void status_watch_set(fd_set *fds, int *maxfd);
void status_watch_run(const fd_set *fds);
const char *status_text(void);

#endif
