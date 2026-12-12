/* Status line: render blocks directly via single-header libraries,
 * plus kernel change watchers that poke blocks on change. */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <sys/socket.h>

#include "config.h"
#include "blocks/wifi/wifi.h"
#include "blocks/eth/eth.h"
#include "blocks/usb/usb.h"
#include "blocks/bluetooth/bluetooth.h"
#include "blocks/battery/battery.h"
#include "blocks/clock/clock.h"
#include "blocks/tasks/tasks.h"
#include "strip.h"
#include "util.h"

static Display *dpy;
static Window root;
static Atom dwmpopupatom;
static char stext[512];

static void status_watch_init(void);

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

#define CMDLENGTH 50
#define STATUSLENGTH (LENGTH(blocks) * CMDLENGTH + 1)

static char statusbar[LENGTH(blocks)][CMDLENGTH];
static char statusstr[2][STATUSLENGTH];
static char statusbtn[2];

/* Per-block state (collected each tick / signal). */
static struct Wifi blk_wifi_state;
static struct Eth blk_eth_state;
static struct USB blk_usb_state;
static struct Bt blk_bt_state;
static struct Bat blk_bat_state;
static struct Clock blk_clock_state;
static struct Tasks blk_tasks_state;

typedef int (*BlockRender)(char *output, size_t size);

typedef struct {
	const char *command;
	BlockRender render;
} BlockRenderer;

static int
render_wifi(char *output, size_t size)
{
	blk_wifi_collect(&blk_wifi_state);
	return blk_wifi_render(output, size, &blk_wifi_state);
}

static int
render_eth(char *output, size_t size)
{
	blk_eth_collect(&blk_eth_state);
	return blk_eth_render(output, size, &blk_eth_state);
}

static int
render_usb(char *output, size_t size)
{
	blk_usb_collect(&blk_usb_state);
	return blk_usb_render(output, size, &blk_usb_state);
}

static int
render_bluetooth(char *output, size_t size)
{
	blk_bt_collect(&blk_bt_state);
	return blk_bt_render(output, size, &blk_bt_state);
}

static int
render_battery(char *output, size_t size)
{
	blk_battery_collect(&blk_bat_state);
	return blk_battery_render(output, size, &blk_bat_state);
}

static int
render_clock(char *output, size_t size)
{
	blk_clock_collect(&blk_clock_state);
	return blk_clock_render(output, size, &blk_clock_state);
}

static int
render_tasks(char *output, size_t size)
{
	int nopen = blk_tasks_collect(&blk_tasks_state);

	return blk_tasks_render(output, size, nopen);
}

static const BlockRenderer block_renderers[] = {
	{ "wifi", render_wifi },
	{ "eth", render_eth },
	{ "usb", render_usb },
	{ "bluetooth", render_bluetooth },
	{ "battery", render_battery },
	{ "clock", render_clock },
	{ "tasks", render_tasks },
};

static int
render_block(const char *command, char *output, size_t size)
{
	size_t i;

	for (i = 0; i < LENGTH(block_renderers); i++)
		if (!strcmp(command, block_renderers[i].command))
			return block_renderers[i].render(output, size);
	return 0;
}

static void
notify_popup(const Block *block)
{
	const char *name = block->command;

	if (!dpy || !name || !name[0])
		return;
	if (!dwmpopupatom)
		dwmpopupatom = XInternAtom(dpy, "_DWM_POPUP", False);
	XChangeProperty(dpy, root, dwmpopupatom, XA_STRING, 8,
	    PropModeReplace, (unsigned char *)name, (int)strlen(name) + 1);
	XFlush(dpy);
}

static void
getblock(const Block *block, char *output)
{
	char tempstatus[CMDLENGTH] = { 0 };
	int off = 0;
	int rendered;
	int poke = !statusbtn[0];
	int siglen;

	if (block->signal)
		tempstatus[off++] = (char)block->signal;
	siglen = off;

	rendered = render_block(block->command, tempstatus + off,
	    CMDLENGTH - (size_t)off);

	if (rendered <= 0) {
		output[0] = '\0';
		if (poke)
			notify_popup(block);
		return;
	}

	/* Advance past what we wrote (render returns bytes written). */
	off += rendered;

	/* Trim trailing whitespace from visible content (not the signal byte). */
	while (off > siglen && (tempstatus[off - 1] == ' ' || tempstatus[off - 1] == '\t' || tempstatus[off - 1] == '\n'))
		tempstatus[--off] = '\0';
	tempstatus[off] = '\0';

	/* No visible content: omit the block entirely (frees its space). */
	if (off == siglen) {
		output[0] = '\0';
		if (poke)
			notify_popup(block);
		return;
	}

	strcpy(output, tempstatus);
	if (poke)
		notify_popup(block);
}

static void
getblocks(int time)
{
	unsigned int i;

	for (i = 0; i < LENGTH(blocks); i++)
		if ((blocks[i].interval != 0 && time % (int)blocks[i].interval == 0)
		    || time == -1)
			getblock(blocks + i, statusbar[i]);
}

static void
getsigblocks(unsigned int signal)
{
	unsigned int i;

	for (i = 0; i < LENGTH(blocks); i++)
		if (blocks[i].signal == signal)
			getblock(blocks + i, statusbar[i]);
}

static int
assemblestatus(char *str, char *last)
{
	unsigned int i;
	size_t used = 0;

	strcpy(last, str);
	str[0] = '\0';
	for (i = 0; i < LENGTH(blocks); i++) {
		size_t len = strlen(statusbar[i]);

		if (!len)
			continue;
		memcpy(str + used, statusbar[i], len);
		used += len;
	}
	str[used] = '\0';
	return strcmp(str, last);
}

static void
writestatus(void)
{
	if (!assemblestatus(statusstr[0], statusstr[1]))
		return;
	snprintf(stext, sizeof stext, "%s", statusstr[0]);
	strip_blocks_changed();
}

void
status_init(Display *d, Window r)
{
	dpy = d;
	root = r;
	status_watch_init();
	getblocks(-1);
	writestatus();
}

void
status_tick(int t)
{
	if (!strip_visible())
		return;
	getblocks(t);
	writestatus();
}

void
status_click(unsigned int signal, int btn)
{
	if (btn)
		statusbtn[0] = (char)('0' + (btn & 0xff));
	getsigblocks((unsigned)signal);
	writestatus();
}

void
status_refresh(unsigned int signal)
{
	getsigblocks(signal);
	writestatus();
}

/* --- kernel change watchers: rtnetlink, uevent, nl80211 CQM --- */

static int rtnlfd = -1, uevfd = -1, genlfd = -1;
static int nl80211_fam = -1, nl80211_mlme = -1;
static unsigned cqm_ifindex;
static int poke_wifi, poke_eth, poke_bat, poke_usb;

static unsigned
block_sig(const char *cmd)
{
	unsigned i;

	for (i = 0; i < LENGTH(blocks); i++)
		if (!strcmp(blocks[i].command, cmd))
			return blocks[i].signal;
	return 0;
}

static int
if_wireless(const char *name)
{
	char path[128];
	struct stat st;

	if (!name || !name[0])
		return 0;
	snprintf(path, sizeof path, "/sys/class/net/%s/wireless", name);
	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int
if_ethernet(const char *name)
{
	return name && (strncmp(name, "en", 2) == 0 || strncmp(name, "eth", 3) == 0);
}

static void
if_classify(const char *name)
{
	if (!name[0] || !strcmp(name, "lo"))
		return;
	if (if_wireless(name))
		poke_wifi = 1;
	else if (if_ethernet(name))
		poke_eth = 1;
}

static int
watch_nla_put(struct nlmsghdr *n, size_t maxlen, uint16_t type,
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

static struct nlattr *
watch_nest_start(struct nlmsghdr *n, size_t maxlen, uint16_t type)
{
	struct nlattr *nla;

	if (NLMSG_ALIGN(n->nlmsg_len) + NLA_HDRLEN > maxlen)
		return NULL;
	nla = (struct nlattr *)((char *)n + NLMSG_ALIGN(n->nlmsg_len));
	nla->nla_type = type;
	nla->nla_len = NLA_HDRLEN;
	n->nlmsg_len = NLMSG_ALIGN(n->nlmsg_len) + NLA_HDRLEN;
	return nla;
}

static void
watch_nest_end(struct nlmsghdr *n, struct nlattr *nla)
{
	nla->nla_len = (uint16_t)((char *)n + n->nlmsg_len - (char *)nla);
}

static int
watch_open(int proto, uint32_t groups)
{
	int fd, rcv = 256 * 1024;
	struct sockaddr_nl sa = { .nl_family = AF_NETLINK, .nl_groups = groups };

	fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, proto);
	if (fd < 0)
		return -1;
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof rcv);
	if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static int
nl80211_resolve(int fd)
{
	struct {
		struct nlmsghdr n;
		struct genlmsghdr g;
		char attr[256];
	} req;
	char buf[4096];
	ssize_t nr;
	struct nlmsghdr *nh;
	struct genlmsghdr *gh;
	struct nlattr *a;
	int rem;
	const char name[] = "nl80211";
	struct timeval tv = { .tv_usec = 200000 };

	memset(&req, 0, sizeof req);
	req.n.nlmsg_len = NLMSG_LENGTH(sizeof req.g);
	req.n.nlmsg_type = GENL_ID_CTRL;
	req.n.nlmsg_flags = NLM_F_REQUEST;
	req.n.nlmsg_seq = 1;
	req.g.cmd = CTRL_CMD_GETFAMILY;
	if (watch_nla_put(&req.n, sizeof req, CTRL_ATTR_FAMILY_NAME, name, sizeof name) < 0)
		return -1;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	if (send(fd, &req, req.n.nlmsg_len, 0) < 0)
		return -1;
	nr = recv(fd, buf, sizeof buf, 0);
	tv.tv_usec = 0;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	if (nr < 0)
		return -1;
	for (nh = (struct nlmsghdr *)buf; NLMSG_OK(nh, (unsigned)nr); nh = NLMSG_NEXT(nh, nr)) {
		if (nh->nlmsg_type == NLMSG_ERROR || nh->nlmsg_type == NLMSG_DONE)
			continue;
		gh = NLMSG_DATA(nh);
		rem = NLMSG_PAYLOAD(nh, sizeof(*gh));
		for (a = (struct nlattr *)(gh + 1); NLA_OK(a, rem); a = NLA_NEXT(a, rem)) {
			uint16_t t = a->nla_type & NLA_TYPE_MASK;

			if (t == CTRL_ATTR_FAMILY_ID && NLA_PAYLOAD(a) >= 2)
				nl80211_fam = *(uint16_t *)NLA_DATA(a);
			else if (t == CTRL_ATTR_MCAST_GROUPS) {
				struct nlattr *g;
				int grem = NLA_PAYLOAD(a);

				for (g = NLA_DATA(a); NLA_OK(g, grem); g = NLA_NEXT(g, grem)) {
					struct nlattr *f;
					int frem = NLA_PAYLOAD(g);
					const char *gn = NULL;
					uint32_t gid = 0;

					for (f = NLA_DATA(g); NLA_OK(f, frem); f = NLA_NEXT(f, frem)) {
						uint16_t ft = f->nla_type & NLA_TYPE_MASK;

						if (ft == CTRL_ATTR_MCAST_GRP_NAME)
							gn = NLA_DATA(f);
						else if (ft == CTRL_ATTR_MCAST_GRP_ID && NLA_PAYLOAD(f) >= 4)
							gid = *(uint32_t *)NLA_DATA(f);
					}
					if (gn && !strcmp(gn, "mlme"))
						nl80211_mlme = (int)gid;
				}
			}
		}
	}
	return nl80211_fam > 0 ? 0 : -1;
}

static void
nl80211_cqm_arm(unsigned ifindex)
{
	struct {
		struct nlmsghdr n;
		struct genlmsghdr g;
		char attr[128];
	} req;
	struct nlattr *cqm;
	int32_t th[] = { -80, -70, -60, -50 };
	uint32_t hyst = 4, idx = ifindex;

	if (genlfd < 0 || nl80211_fam < 0 || !ifindex)
		return;
	memset(&req, 0, sizeof req);
	req.n.nlmsg_len = NLMSG_LENGTH(sizeof req.g);
	req.n.nlmsg_type = (uint16_t)nl80211_fam;
	req.n.nlmsg_flags = NLM_F_REQUEST;
	req.g.cmd = NL80211_CMD_SET_CQM;
	if (watch_nla_put(&req.n, sizeof req, NL80211_ATTR_IFINDEX, &idx, sizeof idx) < 0)
		return;
	cqm = watch_nest_start(&req.n, sizeof req, NL80211_ATTR_CQM);
	if (!cqm)
		return;
	if (watch_nla_put(&req.n, sizeof req, NL80211_ATTR_CQM_RSSI_HYST, &hyst, sizeof hyst) < 0)
		return;
	if (watch_nla_put(&req.n, sizeof req, NL80211_ATTR_CQM_RSSI_THOLD, th, sizeof th) < 0)
		return;
	watch_nest_end(&req.n, cqm);
	if (send(genlfd, &req, req.n.nlmsg_len, 0) >= 0)
		cqm_ifindex = ifindex;
}

static void
nl80211_cqm_scan(void)
{
	DIR *d = opendir("/sys/class/net");
	struct dirent *de;

	if (!d)
		return;
	while ((de = readdir(d))) {
		unsigned idx;

		if (de->d_name[0] == '.' || !if_wireless(de->d_name))
			continue;
		idx = if_nametoindex(de->d_name);
		if (idx)
			nl80211_cqm_arm(idx);
	}
	closedir(d);
}

static void
watch_flush(void)
{
	unsigned sig;

	if (!strip_visible()) {
		poke_wifi = poke_eth = poke_bat = poke_usb = 0;
		return;
	}

	if (poke_wifi && (sig = block_sig("wifi")))
		getsigblocks(sig);
	if (poke_eth && (sig = block_sig("eth")))
		getsigblocks(sig);
	if (poke_bat && (sig = block_sig("battery")))
		getsigblocks(sig);
	if (poke_usb && (sig = block_sig("usb")))
		getsigblocks(sig);
	if (poke_wifi || poke_eth || poke_bat || poke_usb)
		writestatus();
	poke_wifi = poke_eth = poke_bat = poke_usb = 0;
}

static void
watch_rtnl(void)
{
	for (;;) {
		char buf[8192];
		ssize_t nr = recv(rtnlfd, buf, sizeof buf, 0);
		int rem;
		struct nlmsghdr *nh;

		if (nr < 0) {
			if (errno == ENOBUFS) {
				poke_wifi = poke_eth = 1;
				nl80211_cqm_scan();
			}
			break;
		}
		if (nr == 0)
			break;
		rem = (int)nr;
		for (nh = (struct nlmsghdr *)buf; NLMSG_OK(nh, (unsigned)rem); nh = NLMSG_NEXT(nh, rem)) {
			char name[IFNAMSIZ] = "";

			if (nh->nlmsg_type == NLMSG_DONE || nh->nlmsg_type == NLMSG_ERROR)
				continue;
			if (nh->nlmsg_type == RTM_NEWLINK || nh->nlmsg_type == RTM_DELLINK) {
				struct ifinfomsg *ifi = NLMSG_DATA(nh);
				struct rtattr *rta;
				int rlen = IFLA_PAYLOAD(nh);

				for (rta = IFLA_RTA(ifi); RTA_OK(rta, rlen); rta = RTA_NEXT(rta, rlen))
					if (rta->rta_type == IFLA_IFNAME && RTA_PAYLOAD(rta) > 0)
						snprintf(name, sizeof name, "%s", (char *)RTA_DATA(rta));
				if (!name[0])
					if_indextoname(ifi->ifi_index, name);
				if_classify(name);
				if (nh->nlmsg_type == RTM_NEWLINK && if_wireless(name)
				    && (ifi->ifi_flags & IFF_UP))
					nl80211_cqm_arm(ifi->ifi_index);
				else if (ifi->ifi_index == (int)cqm_ifindex
				    && (!(ifi->ifi_flags & IFF_UP) || nh->nlmsg_type == RTM_DELLINK))
					cqm_ifindex = 0;
			} else if (nh->nlmsg_type == RTM_NEWADDR || nh->nlmsg_type == RTM_DELADDR) {
				struct ifaddrmsg *ifa = NLMSG_DATA(nh);

				if_indextoname(ifa->ifa_index, name);
				if_classify(name);
			} else if (nh->nlmsg_type == RTM_NEWROUTE || nh->nlmsg_type == RTM_DELROUTE) {
				struct rtmsg *rtm = NLMSG_DATA(nh);

				if (rtm->rtm_family == AF_INET && rtm->rtm_dst_len == 0)
					poke_wifi = 1;
			}
		}
	}
}

static void
watch_uevent(void)
{
	for (;;) {
		char buf[8192];
		ssize_t nr = recv(uevfd, buf, sizeof buf - 1, 0);
		char *p, *end;
		int bat = 0, usb = 0;

		if (nr < 0) {
			if (errno == ENOBUFS) {
				poke_bat = 1;
				poke_usb = 1;
			}
			break;
		}
		if (nr == 0)
			break;
		buf[nr] = '\0';
		end = buf + nr;
		if (strstr(buf, "power_supply"))
			bat = 1;
		if (strstr(buf, "/block/") || strstr(buf, "SUBSYSTEM=block"))
			usb = 1;
		for (p = buf; p < end && *p; p += strlen(p) + 1) {
			if (!strncmp(p, "SUBSYSTEM=power_supply", 22))
				bat = 1;
			if (!strncmp(p, "SUBSYSTEM=block", 15))
				usb = 1;
		}
		if (bat)
			poke_bat = 1;
		if (usb)
			poke_usb = 1;
	}
}

static void
watch_nl80211(void)
{
	for (;;) {
		char buf[8192];
		ssize_t nr = recv(genlfd, buf, sizeof buf, 0);
		int rem;
		struct nlmsghdr *nh;

		if (nr < 0) {
			if (errno == ENOBUFS)
				poke_wifi = 1;
			break;
		}
		if (nr == 0)
			break;
		rem = (int)nr;
		for (nh = (struct nlmsghdr *)buf; NLMSG_OK(nh, (unsigned)rem); nh = NLMSG_NEXT(nh, rem)) {
			struct genlmsghdr *gh;

			if (nh->nlmsg_type != (uint16_t)nl80211_fam)
				continue;
			gh = NLMSG_DATA(nh);
			switch (gh->cmd) {
			case NL80211_CMD_NOTIFY_CQM:
			case NL80211_CMD_CONNECT:
			case NL80211_CMD_DISCONNECT:
			case NL80211_CMD_ROAM:
			case NL80211_CMD_ASSOCIATE:
			case NL80211_CMD_DEAUTHENTICATE:
			case NL80211_CMD_DISASSOCIATE:
				poke_wifi = 1;
				break;
			}
		}
	}
}

static void
status_watch_init(void)
{
	int fl;

	rtnlfd = watch_open(NETLINK_ROUTE,
	    RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV4_ROUTE);
	uevfd = watch_open(NETLINK_KOBJECT_UEVENT, 1);
	genlfd = watch_open(NETLINK_GENERIC, 0);
	if (genlfd >= 0) {
		fl = fcntl(genlfd, F_GETFL);
		if (fl >= 0)
			fcntl(genlfd, F_SETFL, fl & ~O_NONBLOCK);
		if (nl80211_resolve(genlfd) < 0) {
			close(genlfd);
			genlfd = -1;
		} else {
			if (fl >= 0)
				fcntl(genlfd, F_SETFL, fl | O_NONBLOCK);
			if (nl80211_mlme >= 0)
				setsockopt(genlfd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP,
				    &nl80211_mlme, sizeof nl80211_mlme);
			nl80211_cqm_scan();
		}
	}
}

void
status_watch_set(fd_set *fds, int *maxfd)
{
	int btfd;

	if (rtnlfd >= 0) {
		FD_SET(rtnlfd, fds);
		if (rtnlfd > *maxfd)
			*maxfd = rtnlfd;
	}
	if (uevfd >= 0) {
		FD_SET(uevfd, fds);
		if (uevfd > *maxfd)
			*maxfd = uevfd;
	}
	if (genlfd >= 0) {
		FD_SET(genlfd, fds);
		if (genlfd > *maxfd)
			*maxfd = genlfd;
	}
	btfd = blk_bt_bar_fd();
	if (btfd >= 0) {
		FD_SET(btfd, fds);
		if (btfd > *maxfd)
			*maxfd = btfd;
	}
}

void
status_watch_run(const fd_set *fds)
{
	if (rtnlfd >= 0 && FD_ISSET(rtnlfd, fds))
		watch_rtnl();
	if (uevfd >= 0 && FD_ISSET(uevfd, fds))
		watch_uevent();
	if (genlfd >= 0 && FD_ISSET(genlfd, fds))
		watch_nl80211();
	if (poke_wifi || poke_eth || poke_bat || poke_usb)
		watch_flush();
	/* Bluetooth worker result (or watchdog): runs every wake-up, <= 1s. */
	if (blk_bt_bar_poll())
		status_refresh(block_sig("bluetooth"));
}

const char *
status_text(void)
{
	return stext;
}
