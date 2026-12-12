/* Shared bar logo metrics for dwm (click hit testing) and dwmblocks (drawing).
 *
 * Glyph: nf-dev-gentoo U+E7E6, from the official Nerd Fonts glyphnames.json
 * (https://raw.githubusercontent.com/ryanoasis/nerd-fonts/master/glyphnames.json,
 * version 3.5.1, matching media-fonts/symbols-nerd-font-3.5.1).
 *
 * Cell height is the bar height bh. Vertical margin m is the integer top:
 *   top    = (bh - ink_h) / 2
 *   bottom = bh - ink_h - top   (equals top when even, top+1 when odd)
 * Cell width is ink_w + 2*m so left = right = m = top.
 */

#ifndef BARLOGO_H
#define BARLOGO_H

enum { BarLogoCodepoint = 0xE7E6 };
static const char bar_logo[] = "\ue7e6";

static inline Fnt *
bar_logo_font(Drw *drw, XGlyphInfo *ext)
{
	Fnt *f;

	if (!drw || !ext)
		return NULL;
	for (f = drw->fonts; f; f = f->next) {
		if (XftCharExists(drw->dpy, f->xfont, BarLogoCodepoint)) {
			XftTextExtentsUtf8(drw->dpy, f->xfont,
			    (XftChar8 *)bar_logo, (int)strlen(bar_logo), ext);
			return f;
		}
	}
	return NULL;
}

static inline unsigned
bar_logo_cell(Drw *drw, int bh, int *left, int *right, int *top, int *bottom,
    Fnt **font, XGlyphInfo *ext)
{
	XGlyphInfo e;
	Fnt *f;
	int t, b, m, cellw;

	if (!ext)
		ext = &e;
	f = bar_logo_font(drw, ext);
	if (font)
		*font = f;
	if (!f || bh <= 0) {
		if (left)
			*left = 0;
		if (right)
			*right = 0;
		if (top)
			*top = 0;
		if (bottom)
			*bottom = 0;
		return bh > 0 ? (unsigned)bh : 0;
	}
	t = (bh - (int)ext->height) / 2;
	if (t < 0)
		t = 0;
	b = bh - (int)ext->height - t;
	m = t;
	cellw = (int)ext->width + 2 * m;
	if (cellw < 0)
		cellw = 0;
	if (left)
		*left = m;
	if (right)
		*right = m;
	if (top)
		*top = t;
	if (bottom)
		*bottom = b;
	return (unsigned)cellw;
}

#endif /* BARLOGO_H */
