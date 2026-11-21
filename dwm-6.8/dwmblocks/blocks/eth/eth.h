#ifndef BLOCKS_ETH_H
#define BLOCKS_ETH_H

/* Ethernet block: single-header library. */

#include <stdio.h>
#include <string.h>

#include "ifutil.h"
#include "popup.h"

static const char *ETH_UNPLUGGED = "󰈀";
static const char *ETH_PLUGGED = "";

struct Eth {
	int have;
	int carrier;
	int speed;
	char name[IFNAMSIZ];
	char ip[64];
	char icon[32];
	char status[32];
};

static inline void
blk_eth_collect(struct Eth *e)
{
	memset(e, 0, sizeof *e);
	e->speed = -1;
	if (!find_iface(name_is_ethernet, e->name, sizeof e->name))
		return;
	e->have = 1;
	e->carrier = has_carrier(e->name);
	e->speed = iface_speed(e->name);
	iface_ipv4(e->name, e->ip, sizeof e->ip);
	icon_copy(e->icon, sizeof e->icon,
	    e->carrier ? ETH_PLUGGED : ETH_UNPLUGGED);
	if (!e->carrier)
		snprintf(e->status, sizeof e->status, "unplugged");
	else if (e->ip[0])
		snprintf(e->status, sizeof e->status, "connected");
	else
		snprintf(e->status, sizeof e->status, "plugged");
}

/* --- bar render --- */

static inline int
blk_eth_render(char *buf, size_t n, const struct Eth *e)
{
	if (!e->have || !e->carrier || !e->icon[0])
		return 0;
	return snprintf(buf, n, "%s", e->icon);
}

/* --- popup --- */

static struct Eth blk_eth_popup;
static unsigned int blk_eth_iconw, blk_eth_iconh, blk_eth_labw, blk_eth_staty;

static inline void
blk_eth_popup_put_kv(Popup *p, int y, const char *k, const char *v)
{
	Drw *drw = popup_drw(p);
	unsigned int bh = popup_rowh(p), w = popup_w(p);
	unsigned int pad = popup_pad(p) / 2;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_text(drw, (int)pad, y, blk_eth_labw, bh, 0, k, 0);
	drw_text(drw, (int)(pad + blk_eth_labw), y, w - pad - blk_eth_labw - pad, bh, 0, v, 0);
}

static inline void
blk_eth_on_setup(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int pad = popup_pad(p) / 2;
	unsigned int cw, valw, winw;

	blk_eth_collect(&blk_eth_popup);
	blk_eth_iconh = popup_font_h(p, FONT_NF_LG);
	blk_eth_iconw = blk_eth_popup.icon[0] ? popup_font_w(p, FONT_NF_LG, blk_eth_popup.icon) : blk_eth_iconh;
	if (blk_eth_iconw < blk_eth_iconh)
		blk_eth_iconw = blk_eth_iconh;
	cw = drw_fontset_getwidth(drw, "0");
	if (!cw)
		cw = 8;
	blk_eth_labw = cw * 8;
	valw = drw_fontset_getwidth(drw, "192.168.255.255");
	winw = pad + blk_eth_labw + valw + pad;
	if (winw < blk_eth_iconw + 2 * pad)
		winw = blk_eth_iconw + 2 * pad;
	blk_eth_staty = pad + blk_eth_iconh + pad;
	popup_set_size(p, winw, blk_eth_staty + popup_rowh(p) * 3 + pad);
}

static inline void
blk_eth_on_draw(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int w = popup_w(p), h = popup_h(p), bh = popup_rowh(p);
	unsigned int pad = popup_pad(p) / 2;
	char val[64];
	int y, ix;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, 0, 0, w, h, 1, 1);

	ix = ((int)w - (int)blk_eth_iconw) / 2;
	if (ix < (int)pad)
		ix = (int)pad;
	if (blk_eth_popup.icon[0])
		popup_text_font(p, FONT_NF_LG, PopupNorm, ix, (int)pad, blk_eth_iconw, blk_eth_iconh, blk_eth_popup.icon);

	if (!blk_eth_popup.have) {
		blk_eth_popup_put_kv(p, (int)blk_eth_staty, "ether", "unavailable");
		return;
	}

	y = (int)blk_eth_staty;
	blk_eth_popup_put_kv(p, y, "ether", blk_eth_popup.status);
	y += (int)bh;
	if (blk_eth_popup.speed >= 1000 && blk_eth_popup.speed % 1000 == 0)
		snprintf(val, sizeof val, "%d Gb/s", blk_eth_popup.speed / 1000);
	else if (blk_eth_popup.speed > 0)
		snprintf(val, sizeof val, "%d Mb/s", blk_eth_popup.speed);
	else
		snprintf(val, sizeof val, "—");
	blk_eth_popup_put_kv(p, y, "speed", val);
	y += (int)bh;
	blk_eth_popup_put_kv(p, y, "ip", blk_eth_popup.ip[0] ? blk_eth_popup.ip : "—");
}

static inline void
blk_eth_on_key(Popup *p, XKeyEvent *ev)
{
	char buf[32];
	KeySym ksym = NoSymbol;
	Status status;

	popup_lookup(p, ev, buf, sizeof buf, &ksym, &status);
	if ((ev->state & ControlMask) && (ksym == XK_c || ksym == XK_g))
		ksym = XK_Escape;
	if (ksym == XK_Escape)
		popup_close(p);
}

static inline const PopupCfg *
blk_eth_popup_cfg(void)
{
	static const PopupCfg cfg = {
		.name = "eth",
		.setup = blk_eth_on_setup,
		.refresh = blk_eth_on_setup,
		.draw = blk_eth_on_draw,
		.key = blk_eth_on_key,
	};
	return &cfg;
}

#endif /* BLOCKS_ETH_H */
