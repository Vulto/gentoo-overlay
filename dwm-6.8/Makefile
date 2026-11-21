# dwm - dynamic window manager
# See LICENSE file for copyright and license details.

include config.mk

THEME_FILES = $(wildcard themes/*)

SRC = desktop.c dwm.c drw.c util.c
OBJ = desktop.o dwm.o drw.o util.o

all: theme_builtins.h dwm

theme_builtins.h: ${THEME_FILES} Makefile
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

.c.o:
	${CC} -c ${CFLAGS} $<

desktop.o: desktop.c
	${CC} -c ${CFLAGS} -o $@ desktop.c

dwm.o: dwm.c config.h config.mk theme.h theme_builtins.h
	${CC} -c ${CFLAGS} -o $@ dwm.c

drw.o: drw.c drw.h util.h
	${CC} -c ${CFLAGS} -o $@ drw.c

util.o: util.c util.h
	${CC} -c ${CFLAGS} -o $@ util.c

config.h:
	cp config.def.h $@

dwm: ${OBJ}
	${CC} -o $@ ${OBJ} ${LDFLAGS}

clean:
	rm -f dwm ${OBJ} dwm-${VERSION}.tar.gz theme_builtins.h theme_builtins.h.tmp

dist: clean
	mkdir -p dwm-${VERSION}
	cp -R LICENSE Makefile README config.def.h config.mk\
		dwm.1 drw.h util.h desktop.c dwm.c drw.c util.c dwm.png transient.c dwm-${VERSION}
	tar -cf dwm-${VERSION}.tar dwm-${VERSION}
	gzip dwm-${VERSION}.tar
	rm -rf dwm-${VERSION}

install: all
	mkdir -p ${DESTDIR}${PREFIX}/bin
	cp -f dwm theme-apply ${DESTDIR}${PREFIX}/bin
	chmod 755 ${DESTDIR}${PREFIX}/bin/dwm ${DESTDIR}${PREFIX}/bin/theme-apply
	mkdir -p ${DESTDIR}${MANPREFIX}/man1
	sed "s/VERSION/${VERSION}/g" < dwm.1 > ${DESTDIR}${MANPREFIX}/man1/dwm.1
	chmod 644 ${DESTDIR}${MANPREFIX}/man1/dwm.1

uninstall:
	rm -f ${DESTDIR}${PREFIX}/bin/dwm \
		${DESTDIR}${PREFIX}/bin/theme-apply \
		${DESTDIR}${MANPREFIX}/man1/dwm.1

.PHONY: all clean dist install uninstall
