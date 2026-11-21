CFLAGS = -Wall -Wextra -pedantic -lX11 -lXft -I/usr/include/freetype2 -I. -I.. -pthread

PREFIX ?= /usr/local
CC ?= cc

THEME_FILES = $(wildcard ../themes/*)

all: herbe

config.h: config.def.h
	cp config.def.h config.h

theme_builtins.h: $(THEME_FILES)
	@set -e; \
	{ \
		echo '/* generated from themes/ — do not edit */'; \
		echo '#ifndef THEME_BUILTINS_H'; \
		echo '#define THEME_BUILTINS_H'; \
		echo 'static const struct { const char *name; const char *body; } theme_builtins[] = {'; \
		for f in $(THEME_FILES); do \
			name=$${f##*/}; \
			echo "	{ \"$$name\","; \
			sed 's/\\/\\\\/g; s/"/\\"/g; s/.*/		"&\\n"/' "$$f"; \
			echo '	},'; \
		done; \
		echo '};'; \
		echo '#endif'; \
	} > $@.tmp && mv $@.tmp $@

herbe: herbe.c config.h ../theme.h theme_builtins.h
	$(CC) herbe.c $(CFLAGS) -o herbe

install: herbe
	mkdir -p ${DESTDIR}${PREFIX}/bin
	cp -f herbe ${DESTDIR}${PREFIX}/bin

uninstall:
	rm -f ${DESTDIR}${PREFIX}/bin/herbe

clean:
	rm -f herbe theme_builtins.h theme_builtins.h.tmp

.PHONY: all install uninstall clean
