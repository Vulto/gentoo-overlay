# Status blocks for the dwm bar. All block logic lives in blocks/ as
# single-header libraries included by dwmblocks. dwmblocks is the single binary.

PREFIX = /usr/local
CC = cc
INCS = -I. -I.. -I/usr/X11R6/include -I/usr/include/freetype2
CPPFLAGS = -D_DEFAULT_SOURCE -D_BSD_SOURCE -D_XOPEN_SOURCE=700L -DXINERAMA
CFLAGS = -Wall -Wextra -std=c23 ${INCS} ${CPPFLAGS}
LIBS = -L/usr/X11R6/lib -lX11 -lXext -lXinerama -lXcomposite -lfontconfig -lXft -lXrender
QR = $(shell pkg-config --cflags --libs libqrencode)

THEME_FILES = $(wildcard ../themes/*)
SRCS = dwmblocks.c status.c systray.c drw.c util.c popup.c

all: theme_builtins.h dwmblocks

theme_builtins.h: ${THEME_FILES}
	@set -e; \
	{ \
		echo '/* generated from themes/ — do not edit */'; \
		echo '#ifndef THEME_BUILTINS_H'; \
		echo '#define THEME_BUILTINS_H'; \
		echo 'static const struct { const char *name; const char *body; } theme_builtins[] = {'; \
		for f in ${THEME_FILES}; do \
			name=$${f##*/}; \
			echo "	{ \"$$name\","; \
			sed 's/\\/\\\\/g; s/"/\\"/g; s/.*/		"&\\n"/' "$$f"; \
			echo '	},'; \
		done; \
		echo '};'; \
		echo '#endif'; \
	} > $@.tmp && mv $@.tmp $@

dwmblocks: ${SRCS} config.h theme_builtins.h ../theme.h
	${CC} ${CFLAGS} -o $@ ${SRCS} ${LIBS} ${QR}

install: all
	mkdir -p ${DESTDIR}${PREFIX}/bin
	cp -f dwmblocks ${DESTDIR}${PREFIX}/bin
	chmod 755 ${DESTDIR}${PREFIX}/bin/dwmblocks

uninstall:
	rm -f ${DESTDIR}${PREFIX}/bin/dwmblocks

clean:
	rm -f dwmblocks theme_builtins.h theme_builtins.h.tmp

.PHONY: all install uninstall clean
