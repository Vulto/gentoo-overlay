#ifndef BLOCKS_WIFI_H
#define BLOCKS_WIFI_H

/* Wi-Fi block: single-header library. Radio / IP / signal / internet, plus
 * share QR popup. All functions static inline; popup callbacks use
 * file-local state (only meaningful in the TU that opens the popup). */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <ifaddrs.h>
#include <limits.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>
#include <net/if.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <qrencode.h>
#include <X11/keysym.h>

#include "ifutil.h"
#include "popup.h"

static const char *WIFI_DISABLED = "󰤮";
static const char *WIFI_NO_IP = "󰤭";
static const char *WIFI_ON[] = {"󰤯", "󰤟", "󰤢", "󰤥", "󰤨"};
static const char *WIFI_NOINT[] = {"󰤫", "󰤠", "󰤣", "󰤦", "󰤩"};
static const char *NET_QR_ICON = "󰐲";

static const int NET_RSSI_BARS[] = {-80, -70, -60, -50}; /* 1..4 bars at or above */

struct Wifi {
	char name[IFNAMSIZ];
	int rfkill_present;
	int blocked;
	int have;
	int rssi;
	int have_rssi;
	int hidden;
	char ssid[64];
	char security[32];
	char ip[64];
	char icon[32];
	char status[32];
};

static inline int
blk_wifi_rfkill(int *present, int *blocked)
{
	DIR *d = opendir("/sys/class/rfkill");
	struct dirent *de;

	*present = 0;
	*blocked = 0;
	if (!d)
		return 0;
	while ((de = readdir(d))) {
		char path[PATH_MAX], type[32], state[8];

		if (de->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "/sys/class/rfkill/%s/type", de->d_name);
		if (!read_file_trim(path, type, sizeof(type)))
			continue;
		if (strcmp(type, "wlan") != 0)
			continue;
		*present = 1;
		snprintf(path, sizeof(path), "/sys/class/rfkill/%s/state", de->d_name);
		if (read_file_trim(path, state, sizeof(state)) && strcmp(state, "1") != 0) {
			*blocked = 1;
			break;
		}
	}
	closedir(d);
	return 1;
}

#ifndef NLA_OK
#define NLA_OK(nla, rem) \
	((rem) >= (int)sizeof(struct nlattr) \
	 && (nla)->nla_len >= sizeof(struct nlattr) \
	 && (nla)->nla_len <= (rem))
#define NLA_NEXT(nla, rem) \
	((rem) -= NLA_ALIGN((nla)->nla_len), \
	 (struct nlattr *)((char *)(nla) + NLA_ALIGN((nla)->nla_len)))
#define NLA_DATA(nla) ((void *)((char *)(nla) + NLA_HDRLEN))
#define NLA_PAYLOAD(nla) ((int)((nla)->nla_len - NLA_HDRLEN))
#endif

static inline int
blk_wifi_nla_add(struct nlmsghdr *n, size_t maxlen, uint16_t type,
    const void *data, uint16_t dlen)
{
	uint16_t tlen = NLA_HDRLEN + dlen;
	struct nlattr *nla;

	if (NLMSG_ALIGN(n->nlmsg_len) + NLA_ALIGN(tlen) > maxlen)
		return -1;
	nla = (struct nlattr *)((char *)n + NLMSG_ALIGN(n->nlmsg_len));
	nla->nla_type = type;
	nla->nla_len = tlen;
	if (dlen)
		memcpy((char *)nla + NLA_HDRLEN, data, dlen);
	n->nlmsg_len = NLMSG_ALIGN(n->nlmsg_len) + NLA_ALIGN(tlen);
	return 0;
}

static inline int
blk_wifi_nl_open(void)
{
	int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
	struct sockaddr_nl sa = { .nl_family = AF_NETLINK };
	struct timeval tv = { .tv_usec = 200000 };

	if (fd < 0)
		return -1;
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		close(fd);
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	return fd;
}

static inline int
blk_wifi_nl_family_id(int fd)
{
	struct {
		struct nlmsghdr n;
		struct genlmsghdr g;
		char attr[64];
	} req;
	char buf[4096];
	ssize_t nr;
	struct nlmsghdr *nh;
	struct genlmsghdr *gh;
	struct nlattr *a;
	int rem;
	const char name[] = "nl80211";

	memset(&req, 0, sizeof(req));
	req.n.nlmsg_len = NLMSG_LENGTH(sizeof(req.g));
	req.n.nlmsg_type = GENL_ID_CTRL;
	req.n.nlmsg_flags = NLM_F_REQUEST;
	req.n.nlmsg_seq = 1;
	req.g.cmd = CTRL_CMD_GETFAMILY;
	req.g.version = 1;
	if (blk_wifi_nla_add(&req.n, sizeof(req), CTRL_ATTR_FAMILY_NAME, name, sizeof(name)) < 0)
		return -1;
	if (send(fd, &req, req.n.nlmsg_len, 0) < 0)
		return -1;
	nr = recv(fd, buf, sizeof(buf), 0);
	if (nr < 0)
		return -1;
	nh = (struct nlmsghdr *)buf;
	if (!NLMSG_OK(nh, (unsigned)nr) || nh->nlmsg_type == NLMSG_ERROR)
		return -1;
	gh = NLMSG_DATA(nh);
	rem = NLMSG_PAYLOAD(nh, sizeof(*gh));
	for (a = (struct nlattr *)(gh + 1); NLA_OK(a, rem); a = NLA_NEXT(a, rem)) {
		if ((a->nla_type & NLA_TYPE_MASK) == CTRL_ATTR_FAMILY_ID
		    && NLA_PAYLOAD(a) >= 2)
			return *(uint16_t *)NLA_DATA(a);
	}
	return -1;
}

static inline int
blk_wifi_nl_parse_signal(struct nlattr *sta, int *rssi)
{
	int rem = NLA_PAYLOAD(sta);
	int have_avg = 0, have = 0, avg = 0, sig = 0;
	struct nlattr *s;

	for (s = NLA_DATA(sta); NLA_OK(s, rem); s = NLA_NEXT(s, rem)) {
		uint16_t t = s->nla_type & NLA_TYPE_MASK;

		if (t == NL80211_STA_INFO_SIGNAL_AVG && NLA_PAYLOAD(s) >= 1) {
			avg = *(int8_t *)NLA_DATA(s);
			have_avg = 1;
		} else if (t == NL80211_STA_INFO_SIGNAL && NLA_PAYLOAD(s) >= 1) {
			sig = *(int8_t *)NLA_DATA(s);
			have = 1;
		}
	}
	if (have_avg) {
		*rssi = avg;
		return 1;
	}
	if (have) {
		*rssi = sig;
		return 1;
	}
	return 0;
}

static inline int
blk_wifi_nl_station_rssi(int fd, int family, unsigned ifindex, int *rssi)
{
	struct {
		struct nlmsghdr n;
		struct genlmsghdr g;
		char attr[64];
	} req;
	uint32_t idx = ifindex;
	int found = 0;

	memset(&req, 0, sizeof(req));
	req.n.nlmsg_len = NLMSG_LENGTH(sizeof(req.g));
	req.n.nlmsg_type = (uint16_t)family;
	req.n.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
	req.n.nlmsg_seq = 2;
	req.g.cmd = NL80211_CMD_GET_STATION;
	if (blk_wifi_nla_add(&req.n, sizeof(req), NL80211_ATTR_IFINDEX, &idx, sizeof(idx)) < 0)
		return 0;
	if (send(fd, &req, req.n.nlmsg_len, 0) < 0)
		return 0;

	for (;;) {
		char buf[8192];
		ssize_t nr = recv(fd, buf, sizeof(buf), 0);
		int rem;
		struct nlmsghdr *nh;

		if (nr < 0)
			break;
		rem = (int)nr;
		for (nh = (struct nlmsghdr *)buf; NLMSG_OK(nh, (unsigned)rem); nh = NLMSG_NEXT(nh, rem)) {
			struct genlmsghdr *gh;
			struct nlattr *a;
			int arem;

			if (nh->nlmsg_type == NLMSG_DONE)
				return found;
			if (nh->nlmsg_type == NLMSG_ERROR)
				return found;
			if (nh->nlmsg_type != (uint16_t)family)
				continue;
			gh = NLMSG_DATA(nh);
			arem = NLMSG_PAYLOAD(nh, sizeof(*gh));
			for (a = (struct nlattr *)(gh + 1); NLA_OK(a, arem); a = NLA_NEXT(a, arem)) {
				if ((a->nla_type & NLA_TYPE_MASK) == NL80211_ATTR_STA_INFO
				    && blk_wifi_nl_parse_signal(a, rssi))
					found = 1;
			}
		}
	}
	return found;
}

static inline int
blk_wifi_rssi_nl80211(const char *ifname, int *rssi)
{
	unsigned ifindex = if_nametoindex(ifname);
	int fd, family, ok;

	if (!ifindex)
		return 0;
	fd = blk_wifi_nl_open();
	if (fd < 0)
		return 0;
	family = blk_wifi_nl_family_id(fd);
	if (family < 0) {
		close(fd);
		return 0;
	}
	ok = blk_wifi_nl_station_rssi(fd, family, ifindex, rssi);
	close(fd);
	return ok;
}

static inline int
blk_wifi_parse_dbm(const char *line, int *out)
{
	const char *p = line;
	char *end;
	long v;

	while (*p && *p != '-' && (*p < '0' || *p > '9'))
		p++;
	if (!*p)
		return 0;
	v = strtol(p, &end, 10);
	if (end == p)
		return 0;
	*out = (int)v;
	return 1;
}

static inline int
blk_wifi_rssi_iwctl(const char *ifname, int *rssi)
{
	char cmd[128], line[256];
	FILE *f;
	int avg = 0, inst = 0, have_avg = 0, have_inst = 0;

	if (!ifname_ok(ifname))
		return 0;
	snprintf(cmd, sizeof(cmd), "iwctl station %s show 2>/dev/null", ifname);
	f = popen(cmd, "r");
	if (!f)
		return 0;
	while (fgets(line, sizeof(line), f)) {
		if (strstr(line, "AverageRSSI")) {
			if (blk_wifi_parse_dbm(line, &avg))
				have_avg = 1;
		} else if (strstr(line, "RSSI")) {
			if (blk_wifi_parse_dbm(line, &inst))
				have_inst = 1;
		}
	}
	pclose(f);
	if (have_avg) {
		*rssi = avg;
		return 1;
	}
	if (have_inst) {
		*rssi = inst;
		return 1;
	}
	return 0;
}

static inline int
blk_wifi_rssi(const char *ifname)
{
	int rssi = 0;

	if (blk_wifi_rssi_nl80211(ifname, &rssi) || blk_wifi_rssi_iwctl(ifname, &rssi))
		return rssi;
	return -100;
}

static inline int
blk_wifi_rssi_bars(int dbm)
{
	if (dbm >= NET_RSSI_BARS[3])
		return 4;
	if (dbm >= NET_RSSI_BARS[2])
		return 3;
	if (dbm >= NET_RSSI_BARS[1])
		return 2;
	if (dbm >= NET_RSSI_BARS[0])
		return 1;
	return 0;
}

static inline int
blk_wifi_iface_default_route(const char *ifname)
{
	FILE *f;
	char line[256], name[IFNAMSIZ];
	unsigned dest, flags;

	if (!ifname || !ifname[0])
		return 0;
	f = fopen("/proc/net/route", "r");
	if (!f)
		return 0;
	if (!fgets(line, sizeof line, f)) {
		fclose(f);
		return 0;
	}
	while (fgets(line, sizeof line, f)) {
		if (sscanf(line, "%15s %x %*x %x", name, &dest, &flags) != 3)
			continue;
		if (dest == 0 && (flags & 0x1) && !strcmp(name, ifname)) {
			fclose(f);
			return 1;
		}
	}
	fclose(f);
	return 0;
}

static inline void
blk_wifi_strip_ansi(char *s)
{
	char *r = s, *w = s;

	while (*r) {
		if (*r == '\033' && r[1] == '[') {
			r += 2;
			while (*r && *r != 'm')
				r++;
			if (*r == 'm')
				r++;
			continue;
		}
		*w++ = *r++;
	}
	*w = '\0';
}

static inline int
blk_wifi_field_after(const char *line, const char *key, char *out, size_t n)
{
	const char *p = strstr(line, key);

	if (!p)
		return 0;
	p += strlen(key);
	while (*p == ' ' || *p == '\t')
		p++;
	if (!*p)
		return 0;
	snprintf(out, n, "%s", p);
	rtrim(out);
	return out[0] != '\0';
}

static inline int
blk_wifi_station_info(const char *ifname, char *ssid, size_t nssid,
    char *sec, size_t nsec)
{
	char cmd[128], line[256];
	FILE *f;

	ssid[0] = sec[0] = '\0';
	if (!ifname_ok(ifname))
		return 0;
	snprintf(cmd, sizeof cmd, "iwctl station %s show 2>/dev/null", ifname);
	f = popen(cmd, "r");
	if (!f)
		return 0;
	while (fgets(line, sizeof line, f)) {
		blk_wifi_strip_ansi(line);
		blk_wifi_field_after(line, "Connected network", ssid, nssid);
		blk_wifi_field_after(line, "Security", sec, nsec);
	}
	pclose(f);
	return ssid[0] != '\0';
}

static inline int
blk_wifi_is_hidden(const char *ssid)
{
	char cmd[256], line[256], val[32];
	FILE *f;
	int hidden = 0;

	if (!ssid[0])
		return 0;
	for (const char *p = ssid; *p; p++) {
		if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')
		    || (*p >= '0' && *p <= '9') || *p == ' ' || *p == '_'
		    || *p == '-' || *p == '.'))
			return 0;
	}
	snprintf(cmd, sizeof cmd, "iwctl known-networks \"%s\" show 2>/dev/null", ssid);
	f = popen(cmd, "r");
	if (!f)
		return 0;
	while (fgets(line, sizeof line, f)) {
		blk_wifi_strip_ansi(line);
		if (blk_wifi_field_after(line, "Hidden", val, sizeof val)
		 && !strcasecmp(val, "yes"))
			hidden = 1;
	}
	pclose(f);
	return hidden;
}

static inline const char *
blk_wifi_icon(const char *ifname, int blocked)
{
	int bars;

	if (!ifname[0] || blocked || !iface_admin_up(ifname))
		return WIFI_DISABLED;
	if (!iface_has_global_ip(ifname))
		return WIFI_NO_IP;
	bars = blk_wifi_rssi_bars(blk_wifi_rssi(ifname));
	if (blk_wifi_iface_default_route(ifname)) {
		if (bars < 1)
			bars = 1;
		return WIFI_ON[bars - 1];
	}
	return WIFI_NOINT[bars];
}

/* --- collect --- */

static inline void
blk_wifi_collect(struct Wifi *w)
{
	const char *wi;

	memset(w, 0, sizeof *w);
	w->rssi = -100;
	find_iface(is_wireless, w->name, sizeof w->name);
	blk_wifi_rfkill(&w->rfkill_present, &w->blocked);
	w->have = w->name[0] || w->rfkill_present;
	if (!w->have)
		return;

	int up = w->name[0] && iface_admin_up(w->name);
	int i, noint = 0;

	wi = blk_wifi_icon(w->name, w->blocked);
	icon_copy(w->icon, sizeof w->icon, wi);
	for (i = 0; i < 5; i++)
		if (wi == WIFI_NOINT[i])
			noint = 1;
	if (w->blocked)
		snprintf(w->status, sizeof w->status, "blocked");
	else if (wi == WIFI_DISABLED)
		snprintf(w->status, sizeof w->status, "disabled");
	else if (wi == WIFI_NO_IP)
		snprintf(w->status, sizeof w->status, "no ip");
	else if (noint)
		snprintf(w->status, sizeof w->status, "no internet");
	else
		snprintf(w->status, sizeof w->status, "connected");
	if (up) {
		int r = blk_wifi_rssi(w->name);

		if (r > -100) {
			w->rssi = r;
			w->have_rssi = 1;
		}
		blk_wifi_station_info(w->name, w->ssid, sizeof w->ssid,
		    w->security, sizeof w->security);
		w->hidden = blk_wifi_is_hidden(w->ssid);
		iface_ipv4(w->name, w->ip, sizeof w->ip);
	}
}

/* --- bar render --- */

static inline int
blk_wifi_render(char *buf, size_t n, const struct Wifi *w)
{
	if (!w->have || !w->icon[0])
		return snprintf(buf, n, "?");
	return snprintf(buf, n, "%s", w->icon);
}

/* --- popup --- */

static struct Wifi blk_wifi_popup;
static unsigned int blk_wifi_iconw, blk_wifi_iconh, blk_wifi_labw, blk_wifi_staty, blk_wifi_sepy, blk_wifi_qry;

static inline void
blk_wifi_popup_put_kv(Popup *p, int y, const char *k, const char *v)
{
	Drw *drw = popup_drw(p);
	unsigned int bh = popup_rowh(p), w = popup_w(p);
	unsigned int pad = popup_pad(p) / 2;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_text(drw, (int)pad, y, blk_wifi_labw, bh, 0, k, 0);
	drw_text(drw, (int)(pad + blk_wifi_labw), y, w - pad - blk_wifi_labw - pad, bh, 0, v, 0);
}

static inline void
blk_wifi_popup_layout_stats(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int pad = popup_pad(p) / 2;
	unsigned int cw, valw, winw, h, iw, qw;
	int rows;

	blk_wifi_iconh = popup_font_h(p, FONT_NF_LG);
	iw = blk_wifi_popup.icon[0] ? popup_font_w(p, FONT_NF_LG, blk_wifi_popup.icon) : 0;
	qw = popup_font_w(p, FONT_NF_LG, NET_QR_ICON);
	blk_wifi_iconw = iw > qw ? iw : qw;
	if (blk_wifi_iconw < blk_wifi_iconh)
		blk_wifi_iconw = blk_wifi_iconh;
	cw = drw_fontset_getwidth(drw, "0");
	if (!cw)
		cw = 8;
	blk_wifi_labw = cw * 8;
	valw = drw_fontset_getwidth(drw, "192.168.255.255");
	winw = pad + blk_wifi_labw + valw + pad;
	if (winw < blk_wifi_iconw + 2 * pad)
		winw = blk_wifi_iconw + 2 * pad;
	blk_wifi_staty = pad + blk_wifi_iconh + pad;
	rows = blk_wifi_popup.have ? 4 : 1;
	blk_wifi_sepy = blk_wifi_staty + popup_rowh(p) * (unsigned)rows + pad;
	blk_wifi_qry = blk_wifi_sepy + 1 + pad;
	h = blk_wifi_qry + blk_wifi_iconh + pad;
	popup_set_size(p, winw, h);
}

static inline void
blk_wifi_esc(const char *in, char *out, size_t n)
{
	size_t o = 0;

	for (; *in && o + 2 < n; in++) {
		if (*in == '\\' || *in == ';' || *in == ',' || *in == ':' || *in == '"')
			out[o++] = '\\';
		out[o++] = *in;
	}
	out[o] = '\0';
}

static inline void
blk_wifi_unquote_pass(char *p)
{
	size_t L;

	if (*p != '"' && *p != '\'')
		return;
	{
		char q = *p;

		memmove(p, p + 1, strlen(p));
		L = strlen(p);
		if (L && p[L - 1] == q)
			p[L - 1] = '\0';
	}
}

static inline int
blk_wifi_read_pass_file(const char *path, char *out, size_t n)
{
	FILE *f;
	char line[512];
	int got = 0;

	out[0] = '\0';
	f = fopen(path, "r");
	if (!f)
		return 0;
	while (fgets(line, sizeof line, f)) {
		char *p;

		rtrim(line);
		if (!line[0] || line[0] == '#' || line[0] == '[')
			continue;
		if (!strncmp(line, "Passphrase=", 11)) {
			p = line + 11;
			blk_wifi_unquote_pass(p);
			snprintf(out, n, "%s", p);
			got = out[0] != '\0';
			break;
		}
		if (!strchr(line, '=')) {
			blk_wifi_unquote_pass(line);
			snprintf(out, n, "%s", line);
			got = out[0] != '\0';
			break;
		}
	}
	fclose(f);
	return got;
}

static inline int
blk_wifi_ssid_hex(const char *ssid, char *hex, size_t n)
{
	size_t i, h = 0;

	for (i = 0; ssid[i]; i++) {
		if (h + 3 > n)
			return 0;
		snprintf(hex + h, n - h, "%02x", (unsigned char)ssid[i]);
		h += 2;
	}
	if (h >= n)
		return 0;
	hex[h] = '\0';
	return 1;
}

static inline int
blk_wifi_passphrase(const char *ssid, char *out, size_t n)
{
	char path[PATH_MAX], hex[128];
	const char *home, *cfg;

	out[0] = '\0';
	if (!ssid[0] || strchr(ssid, '/'))
		return 0;
	snprintf(path, sizeof path, "/var/lib/iwd/%s.psk", ssid);
	if (blk_wifi_read_pass_file(path, out, n))
		return 1;
	if (blk_wifi_ssid_hex(ssid, hex, sizeof hex)) {
		snprintf(path, sizeof path, "/var/lib/iwd/=%s.psk", hex);
		if (blk_wifi_read_pass_file(path, out, n))
			return 1;
	}
	cfg = getenv("XDG_CONFIG_HOME");
	if (cfg && cfg[0] == '/') {
		snprintf(path, sizeof path, "%s/dwm/wifi/%s.psk", cfg, ssid);
		if (blk_wifi_read_pass_file(path, out, n))
			return 1;
	}
	home = getenv("HOME");
	if (home && home[0]) {
		snprintf(path, sizeof path, "%s/.config/dwm/wifi/%s.psk", home, ssid);
		if (blk_wifi_read_pass_file(path, out, n))
			return 1;
	}
	return 0;
}

static inline const char *
blk_wifi_auth(const char *sec)
{
	if (!sec[0] || strcasestr(sec, "open") || strcasestr(sec, "none"))
		return "nopass";
	if (strcasestr(sec, "WEP"))
		return "WEP";
	if (strcasestr(sec, "WPA3") || strcasestr(sec, "SAE"))
		return "SAE";
	return "WPA";
}

enum { QR_CELL = 8, QR_MARGIN = 4 };

static inline int
blk_wifi_mkdir_p(const char *path)
{
	char tmp[PATH_MAX];
	size_t i;

	if (!path || path[0] != '/')
		return 0;
	snprintf(tmp, sizeof tmp, "%s", path);
	for (i = 1; tmp[i]; i++) {
		if (tmp[i] != '/')
			continue;
		tmp[i] = '\0';
		if (mkdir(tmp, 0700) < 0 && errno != EEXIST)
			return 0;
		tmp[i] = '/';
	}
	if (mkdir(tmp, 0700) < 0 && errno != EEXIST)
		return 0;
	return 1;
}

static inline int
blk_wifi_qr_out_path(char *out, size_t n, const char *ext)
{
	const char *cache = getenv("XDG_CACHE_HOME");
	const char *home = getenv("HOME");
	char dir[PATH_MAX];

	if (cache && cache[0] == '/')
		snprintf(dir, sizeof dir, "%s/dwm", cache);
	else if (home && home[0] == '/')
		snprintf(dir, sizeof dir, "%s/.cache/dwm", home);
	else
		snprintf(dir, sizeof dir, "/tmp");
	if (strcmp(dir, "/tmp") != 0 && !blk_wifi_mkdir_p(dir))
		snprintf(dir, sizeof dir, "/tmp");
	return snprintf(out, n, "%s/wifi-qr.%s", dir, ext) < (int)n;
}

static inline int
blk_wifi_qr_write_pgm(const char *path, const QRcode *qr)
{
	int n, dim, y, x, fd;
	unsigned char *row;
	FILE *f;

	if (!qr || qr->width <= 0)
		return 0;
	n = qr->width;
	dim = (n + 2 * QR_MARGIN) * QR_CELL;
	if (dim <= 0)
		return 0;
	row = malloc((size_t)dim);
	if (!row)
		return 0;
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0) {
		free(row);
		return 0;
	}
	f = fdopen(fd, "wb");
	if (!f) {
		close(fd);
		free(row);
		return 0;
	}
	fprintf(f, "P5\n%d %d\n255\n", dim, dim);
	for (y = 0; y < dim; y++) {
		int my = y / QR_CELL - QR_MARGIN;

		for (x = 0; x < dim; x++) {
			int mx = x / QR_CELL - QR_MARGIN;
			unsigned char pix = 255;

			if (mx >= 0 && mx < n && my >= 0 && my < n
			    && (qr->data[my * n + mx] & 1))
				pix = 0;
			row[x] = pix;
		}
		if (fwrite(row, 1, (size_t)dim, f) != (size_t)dim) {
			fclose(f);
			free(row);
			return 0;
		}
	}
	fclose(f);
	free(row);
	return 1;
}

static inline int
blk_wifi_qr_write_png_cli(const char *payload, const char *path)
{
	pid_t pid;
	int st;

	pid = fork();
	if (pid < 0)
		return 0;
	if (pid == 0) {
		execlp("qrencode", "qrencode",
		    "-o", path, "-t", "PNG", "-s", "8", "-l", "M", "-m", "2",
		    payload, (char *)NULL);
		_exit(127);
	}
	if (waitpid(pid, &st, 0) < 0)
		return 0;
	if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0))
		return 0;
	chmod(path, 0600);
	return 1;
}

static inline void
blk_wifi_spawn_nsxiv(const char *path)
{
	pid_t pid;

	pid = fork();
	if (pid < 0)
		return;
	if (pid > 0) {
		waitpid(pid, NULL, 0);
		return;
	}
	setsid();
	if (fork() > 0)
		_exit(0);
	execlp("nsxiv", "nsxiv", "-b", "-q", path, (char *)NULL);
	execl("/usr/local/bin/nsxiv", "nsxiv", "-b", "-q", path, (char *)NULL);
	_exit(1);
}

static inline int
blk_wifi_qr_payload(char *payload, size_t n)
{
	char pass[128], essid[160], epass[160];
	const char *auth;

	if (!blk_wifi_popup.ssid[0])
		return 0;
	auth = blk_wifi_auth(blk_wifi_popup.security);
	pass[0] = '\0';
	if (strcmp(auth, "nopass") != 0)
		blk_wifi_passphrase(blk_wifi_popup.ssid, pass, sizeof pass);
	blk_wifi_esc(blk_wifi_popup.ssid, essid, sizeof essid);
	blk_wifi_esc(pass, epass, sizeof epass);
	if (!strcmp(auth, "nopass"))
		return snprintf(payload, n, "WIFI:T:nopass;S:%s;H:%s;;",
		    essid, blk_wifi_popup.hidden ? "true" : "false") < (int)n;
	return snprintf(payload, n, "WIFI:T:%s;S:%s;P:%s;H:%s;;",
	    auth, essid, epass, blk_wifi_popup.hidden ? "true" : "false") < (int)n;
}

static inline void
blk_wifi_qr_share(Popup *p)
{
	char payload[384], pgm[PATH_MAX], png[PATH_MAX];
	const char *path = NULL;
	QRcode *qr;

	if (!blk_wifi_qr_payload(payload, sizeof payload))
		return;
	qr = QRcode_encodeString8bit(payload, 0, QR_ECLEVEL_M);
	if (!qr)
		return;
	if (blk_wifi_qr_out_path(pgm, sizeof pgm, "pgm") && blk_wifi_qr_write_pgm(pgm, qr))
		path = pgm;
	QRcode_free(qr);
	if (blk_wifi_qr_out_path(png, sizeof png, "png") && blk_wifi_qr_write_png_cli(payload, png))
		path = png;
	if (!path)
		return;
	blk_wifi_spawn_nsxiv(path);
	popup_close(p);
}

static inline void
blk_wifi_on_setup(Popup *p)
{
	blk_wifi_collect(&blk_wifi_popup);
	blk_wifi_popup_layout_stats(p);
}

static inline void
blk_wifi_on_draw(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int w = popup_w(p), h = popup_h(p), bh = popup_rowh(p);
	unsigned int pad = popup_pad(p) / 2;
	char val[64];
	int y;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, 0, 0, w, h, 1, 1);

	if (blk_wifi_popup.icon[0])
		popup_text_font(p, FONT_NF_LG, PopupNorm,
		    0, (int)pad, w, blk_wifi_iconh, blk_wifi_popup.icon);

	if (!blk_wifi_popup.have) {
		blk_wifi_popup_put_kv(p, (int)blk_wifi_staty, "wifi", "unavailable");
	} else {
		y = (int)blk_wifi_staty;
		blk_wifi_popup_put_kv(p, y, "wifi", blk_wifi_popup.status);
		y += (int)bh;
		blk_wifi_popup_put_kv(p, y, "ssid", blk_wifi_popup.ssid[0] ? blk_wifi_popup.ssid : "—");
		y += (int)bh;
		if (blk_wifi_popup.have_rssi)
			snprintf(val, sizeof val, "%d dBm", blk_wifi_popup.rssi);
		else
			snprintf(val, sizeof val, "—");
		blk_wifi_popup_put_kv(p, y, "signal", val);
		y += (int)bh;
		blk_wifi_popup_put_kv(p, y, "ip", blk_wifi_popup.ip[0] ? blk_wifi_popup.ip : "—");
	}

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, (int)pad, (int)blk_wifi_sepy, w > 2 * pad ? w - 2 * pad : w, 1, 1, 0);
	popup_text_font(p, FONT_NF_LG, PopupNorm,
	    0, (int)blk_wifi_qry, w, blk_wifi_iconh, NET_QR_ICON);
}

static inline void
blk_wifi_on_button(Popup *p, XButtonEvent *ev)
{
	if (ev->button != Button1)
		return;
	if (ev->y >= (int)blk_wifi_qry)
		blk_wifi_qr_share(p);
}

static inline void
blk_wifi_on_key(Popup *p, XKeyEvent *ev)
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
blk_wifi_popup_cfg(void)
{
	static const PopupCfg cfg = {
		.name = "wifi",
		.setup = blk_wifi_on_setup,
		.refresh = blk_wifi_on_setup,
		.draw = blk_wifi_on_draw,
		.key = blk_wifi_on_key,
		.button = blk_wifi_on_button,
	};
	return &cfg;
}

#endif /* BLOCKS_WIFI_H */
