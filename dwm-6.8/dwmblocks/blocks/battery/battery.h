#ifndef BLOCKS_BATTERY_H
#define BLOCKS_BATTERY_H

/* Battery block: single-header library. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "popup.h"

#define CapacityPath "/sys/class/power_supply/BAT0/capacity"
#define StatusPath "/sys/class/power_supply/BAT0/status"

#define BatDir "/sys/class/power_supply/BAT0"
#define AcOnlinePath "/sys/class/power_supply/AC/online"

static const char *BAT_FULL = "🔋";
static const char *BAT_FA_PLUG = "󰚥";
static const char *BAT_ICON[] = {"", "", "", "", ""}; /* <20, 20, 40, 60, 80 */
static const int BAT_LEVEL[] = {20, 40, 60, 80};
static const char *BAT_CRITICAL __attribute__((unused)) = "herbe Battery Critical!";

struct Bat {
	int ok;
	int cap;
	int ac;
	int limit;
	int cycles;
	long long energy_now, energy_full, energy_design, power, voltage;
	char status[32];
	char tech[32];
	char mfr[32];
	char model[64];
};

static inline int
blk_battery_read_str(const char *path, char *buf, size_t n)
{
	FILE *f = fopen(path, "r");
	size_t len;

	if (!f)
		return 0;
	if (!fgets(buf, (int)n, f)) {
		fclose(f);
		return 0;
	}
	fclose(f);
	len = strlen(buf);
	while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
		buf[--len] = '\0';
	return 1;
}

static inline int
blk_battery_read_int(const char *path, int *out)
{
	char buf[64];

	if (!blk_battery_read_str(path, buf, sizeof buf))
		return 0;
	*out = atoi(buf);
	return 1;
}

static inline int
blk_battery_read_ll(const char *path, long long *out)
{
	char buf[64];
	char *end;
	long long v;

	if (!blk_battery_read_str(path, buf, sizeof buf))
		return 0;
	v = strtoll(buf, &end, 10);
	if (end == buf)
		return 0;
	*out = v;
	return 1;
}

static inline void
blk_battery_sysf(char *buf, size_t n, const char *name)
{
	snprintf(buf, n, "%s/%s", BatDir, name);
}

static inline int
blk_battery_load_bat(struct Bat *b)
{
	char path[128];

	memset(b, 0, sizeof *b);
	b->limit = 100;
	b->cycles = -1;
	if (!blk_battery_read_int(CapacityPath, &b->cap) || !blk_battery_read_str(StatusPath, b->status, sizeof b->status))
		return 0;
	blk_battery_read_int(AcOnlinePath, &b->ac);
	blk_battery_sysf(path, sizeof path, "energy_now");
	blk_battery_read_ll(path, &b->energy_now);
	blk_battery_sysf(path, sizeof path, "energy_full");
	blk_battery_read_ll(path, &b->energy_full);
	blk_battery_sysf(path, sizeof path, "energy_full_design");
	blk_battery_read_ll(path, &b->energy_design);
	blk_battery_sysf(path, sizeof path, "power_now");
	blk_battery_read_ll(path, &b->power);
	blk_battery_sysf(path, sizeof path, "voltage_now");
	blk_battery_read_ll(path, &b->voltage);
	blk_battery_sysf(path, sizeof path, "cycle_count");
	if (!blk_battery_read_int(path, &b->cycles))
		b->cycles = -1;
	blk_battery_sysf(path, sizeof path, "technology");
	blk_battery_read_str(path, b->tech, sizeof b->tech);
	blk_battery_sysf(path, sizeof path, "manufacturer");
	blk_battery_read_str(path, b->mfr, sizeof b->mfr);
	blk_battery_sysf(path, sizeof path, "model_name");
	blk_battery_read_str(path, b->model, sizeof b->model);
	blk_battery_sysf(path, sizeof path, "charge_control_end_threshold");
	if (!blk_battery_read_int(path, &b->limit)) {
		blk_battery_sysf(path, sizeof path, "charge_stop_threshold");
		if (!blk_battery_read_int(path, &b->limit))
			b->limit = 100;
	}
	b->ok = 1;
	return 1;
}

static inline const char *
blk_battery_icon_for(int cap, const char *status)
{
	if (!strcmp(status, "Full"))
		return BAT_FULL;
	if (!strcmp(status, "Charging") || !strcmp(status, "Not charging"))
		return BAT_FA_PLUG;
	if (cap >= BAT_LEVEL[3])
		return BAT_ICON[4];
	if (cap >= BAT_LEVEL[2])
		return BAT_ICON[3];
	if (cap >= BAT_LEVEL[1])
		return BAT_ICON[2];
	if (cap >= BAT_LEVEL[0])
		return BAT_ICON[1];
	return BAT_ICON[0];
}

static inline const char *
blk_battery_icon_large(int cap, const char *status)
{
	if (!strcmp(status, "Charging") || !strcmp(status, "Not charging")
	 || !strcmp(status, "Full"))
		return BAT_FA_PLUG;
	if (cap >= BAT_LEVEL[3])
		return BAT_ICON[4];
	if (cap >= BAT_LEVEL[2])
		return BAT_ICON[3];
	if (cap >= BAT_LEVEL[1])
		return BAT_ICON[2];
	if (cap >= BAT_LEVEL[0])
		return BAT_ICON[1];
	return BAT_ICON[0];
}

static inline const char *
blk_battery_status_label(const struct Bat *b)
{
	if (!strcmp(b->status, "Charging"))
		return "charging";
	if (!strcmp(b->status, "Full"))
		return "full";
	if (!strcmp(b->status, "Not charging"))
		return b->ac ? "plugged" : "idle";
	if (!strcmp(b->status, "Discharging"))
		return "discharging";
	return b->status;
}

static inline void
blk_battery_fmt_volts(char *dst, size_t n, long long uv)
{
	if (uv <= 0)
		snprintf(dst, n, "—");
	else
		snprintf(dst, n, "%.2f V", uv / 1e6);
}

static inline int
blk_battery_health_pct(const struct Bat *b)
{
	if (b->energy_design <= 0 || b->energy_full <= 0)
		return -1;
	return (int)((b->energy_full * 100) / b->energy_design);
}

/* --- bar render --- */

static inline int
blk_battery_collect(struct Bat *b)
{
	return blk_battery_load_bat(b);
}

static inline int
blk_battery_render(char *buf, size_t n, const struct Bat *b)
{
	const char *icon;

	if (!b->ok)
		return snprintf(buf, n, "?");
	icon = blk_battery_icon_for(b->cap, b->status);
	return snprintf(buf, n, "%s", icon);
}

/* --- popup --- */

static struct Bat blk_battery_popup_bat;
static const char *blk_battery_popup_icon_lg;
static unsigned int blk_battery_popup_iconw, blk_battery_popup_iconh, blk_battery_popup_labw, blk_battery_popup_staty;

static inline void
blk_battery_popup_put_kv(Popup *p, int y, const char *k, const char *v, int emphasize)
{
	Drw *drw = popup_drw(p);
	unsigned int bh = popup_rowh(p), w = popup_w(p);
	unsigned int pad = popup_pad(p) / 2;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_text(drw, (int)pad, y, blk_battery_popup_labw, bh, 0, k, 0);
	drw_setscheme(drw, popup_scheme(p, emphasize ? PopupSel : PopupNorm));
	drw_text(drw, (int)(pad + blk_battery_popup_labw), y, w - pad - blk_battery_popup_labw - pad, bh, 0, v, 0);
}

static inline void
blk_battery_on_setup(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int pad = popup_pad(p) / 2;
	unsigned int cw, valw, winw;

	blk_battery_load_bat(&blk_battery_popup_bat);
	blk_battery_popup_icon_lg = blk_battery_popup_bat.ok ? blk_battery_icon_large(blk_battery_popup_bat.cap, blk_battery_popup_bat.status) : BAT_ICON[0];
	blk_battery_popup_iconh = popup_font_h(p, FONT_NF_LG);
	blk_battery_popup_iconw = popup_font_w(p, FONT_NF_LG, blk_battery_popup_icon_lg);
	if (!blk_battery_popup_iconh || !blk_battery_popup_iconw) {
		blk_battery_popup_iconh = drw->fonts->h * 4;
		blk_battery_popup_iconw = drw_fontset_getwidth(drw, blk_battery_popup_icon_lg);
		if (!blk_battery_popup_iconw)
			blk_battery_popup_iconw = blk_battery_popup_iconh;
	}
	cw = drw_fontset_getwidth(drw, "0");
	if (!cw)
		cw = 8;
	blk_battery_popup_labw = cw * 11;
	valw = drw_fontset_getwidth(drw, "discharging");
	winw = pad + blk_battery_popup_labw + valw + pad;
	if (winw < blk_battery_popup_iconw + 2 * pad)
		winw = blk_battery_popup_iconw + 2 * pad;
	blk_battery_popup_staty = pad + blk_battery_popup_iconh + pad;
	popup_set_size(p, winw, blk_battery_popup_staty + popup_rowh(p) * 5 + pad);
}

static inline void
blk_battery_on_draw(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int w = popup_w(p), h = popup_h(p), bh = popup_rowh(p);
	unsigned int pad = popup_pad(p) / 2;
	char val[32];
	int y, health;
	int ix;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, 0, 0, w, h, 1, 1);

	ix = ((int)w - (int)blk_battery_popup_iconw) / 2;
	if (ix < (int)pad)
		ix = (int)pad;
	popup_text_font(p, FONT_NF_LG, PopupNorm, ix, (int)pad, blk_battery_popup_iconw, blk_battery_popup_iconh, blk_battery_popup_icon_lg);

	if (!blk_battery_popup_bat.ok) {
		blk_battery_popup_put_kv(p, (int)blk_battery_popup_staty, "battery", "unavailable", 1);
		return;
	}

	y = (int)blk_battery_popup_staty;
	blk_battery_popup_put_kv(p, y, "status", blk_battery_status_label(&blk_battery_popup_bat), 0);
	y += (int)bh;

	snprintf(val, sizeof val, "%d%%", blk_battery_popup_bat.cap);
	blk_battery_popup_put_kv(p, y, "charge", val, 0);
	y += (int)bh;

	blk_battery_fmt_volts(val, sizeof val, blk_battery_popup_bat.voltage);
	blk_battery_popup_put_kv(p, y, "voltage", val, 0);
	y += (int)bh;

	health = blk_battery_health_pct(&blk_battery_popup_bat);
	if (health >= 0)
		snprintf(val, sizeof val, "%d%%", health);
	else
		snprintf(val, sizeof val, "—");
	blk_battery_popup_put_kv(p, y, "health", val, 0);
	y += (int)bh;

	if (blk_battery_popup_bat.cycles >= 0)
		snprintf(val, sizeof val, "%d", blk_battery_popup_bat.cycles);
	else
		snprintf(val, sizeof val, "—");
	blk_battery_popup_put_kv(p, y, "cycles", val, 0);
}

static inline void
blk_battery_on_key(Popup *p, XKeyEvent *ev)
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
blk_battery_popup_cfg(void)
{
	static const PopupCfg cfg = {
		.name = "battery",
		.setup = blk_battery_on_setup,
		.refresh = blk_battery_on_setup,
		.draw = blk_battery_on_draw,
		.key = blk_battery_on_key,
	};
	return &cfg;
}

#endif /* BLOCKS_BATTERY_H */
