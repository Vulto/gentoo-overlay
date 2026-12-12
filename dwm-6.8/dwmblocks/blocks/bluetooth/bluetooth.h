#ifndef BLOCKS_BLUETOOTH_H
#define BLOCKS_BLUETOOTH_H

/* Bluetooth block: single-header library.
 * No device-specific logic, no auto-connect, no hardcoded MAC, and no
 * helper or status file.
 *
 * bluetoothctl NEVER runs in the X event loop. Every query or action runs
 * in a forked worker (its own process group) that sends one struct Bt back
 * over a pipe; the bar and the popup add that pipe to their select() and
 * apply the result when it arrives. A watchdog SIGKILLs the whole worker
 * group if it overruns, so a hung bluetoothctl (e.g. bluetoothd stopped)
 * can neither stall the bar nor a popup that holds the keyboard/pointer
 * grab. The popup lists every `bluetoothctl devices` entry with
 * Connect/Disconnect buttons styled like the USB mount menu (PopupSel). */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "popup.h"

#ifndef BT_SIGNAL
#define BT_SIGNAL 8
#endif

#define BT_MAX_DEVS 12

/* nf-md-bluetooth-off U+F00B2, Terminess Nerd Font / Symbols Nerd Font */
static const char *BT_ICON_OFF = "󰂲";
/* nf-fa-bluetooth_b U+F294, Terminess Nerd Font */
static const char *BT_ICON_ON = "";

struct BtDev {
	char addr[24];
	char alias[64];
	int connected;
	int paired;
	int trusted;
	int battery; /* -1 if unknown */
};

struct Bt {
	int have;
	int powered;
	int connected;
	int battery; /* -1 if unknown; only for an actually connected device */
	char alias[64];
	char addr[24];
	char icon[32];
	char status[32];
	char err[192];
	int daemon_ok; /* bluetoothd answered `show` */
	int ndevs;
	struct BtDev devs[BT_MAX_DEVS];
};

static inline void blk_bt_refresh_bar(struct Bt *b);
static inline void blk_bt_apply_icon(struct Bt *b);

static inline void
blk_bt_copy(char *dst, size_t n, const char *src)
{
	if (!dst || n == 0)
		return;
	if (!src)
		src = "";
	snprintf(dst, n, "%s", src);
}

static inline int
blk_bt_rfkill_powered(void)
{
	DIR *d;
	struct dirent *de;
	int found = 0, powered = 0;

	d = opendir("/sys/class/rfkill");
	if (!d)
		return -1;
	while ((de = readdir(d))) {
		char path[320], type[64], state[16];
		FILE *f;
		int st;

		if (de->d_name[0] == '.')
			continue;
		snprintf(path, sizeof path, "/sys/class/rfkill/%s/type", de->d_name);
		f = fopen(path, "r");
		if (!f)
			continue;
		if (!fgets(type, sizeof type, f)) {
			fclose(f);
			continue;
		}
		fclose(f);
		if (strncmp(type, "bluetooth", 9) != 0)
			continue;
		snprintf(path, sizeof path, "/sys/class/rfkill/%s/state", de->d_name);
		f = fopen(path, "r");
		if (!f)
			continue;
		if (!fgets(state, sizeof state, f)) {
			fclose(f);
			continue;
		}
		fclose(f);
		st = atoi(state);
		found = 1;
		if (st == 1)
			powered = 1;
	}
	closedir(d);
	if (!found)
		return -1;
	return powered;
}

static inline void
blk_bt_apply_icon(struct Bt *b)
{
	const char *icon;

	if (!b->have)
		blk_bt_copy(b->status, sizeof b->status, "unavailable");
	else if (!b->powered)
		blk_bt_copy(b->status, sizeof b->status, "off");
	else if (b->connected)
		blk_bt_copy(b->status, sizeof b->status, "connected");
	else
		blk_bt_copy(b->status, sizeof b->status, "on");

	icon = (b->have && b->powered) ? BT_ICON_ON : BT_ICON_OFF;
	blk_bt_copy(b->icon, sizeof b->icon, icon);
}

/* --- bar render (icon only; names belong in the popup) --- */

static inline int
blk_bt_render(char *buf, size_t n, const struct Bt *b)
{
	if (!b->icon[0])
		return 0;
	return snprintf(buf, n, "%s", b->icon);
}

/* --- bluetoothctl, always under timeout(1); worker processes only --- */

static inline void
blk_bt_trim(char *s)
{
	size_t i;

	if (!s)
		return;
	i = strlen(s);
	while (i && (s[i - 1] == '\n' || s[i - 1] == '\r' || s[i - 1] == ' '
	    || s[i - 1] == '\t'))
		s[--i] = '\0';
}

static inline int
blk_bt_run(char *out, size_t outn, char *err, size_t errn, char *const argv[])
{
	int pfd[2], st, fd;
	pid_t pid;
	ssize_t n, tot = 0;

	if (out && outn)
		out[0] = '\0';
	if (err && errn)
		err[0] = '\0';
	if (pipe(pfd) < 0)
		return 0;
	pid = fork();
	if (pid < 0) {
		close(pfd[0]);
		close(pfd[1]);
		return 0;
	}
	if (pid == 0) {
		close(pfd[0]);
		dup2(pfd[1], STDOUT_FILENO);
		dup2(pfd[1], STDERR_FILENO);
		if (pfd[1] > 2)
			close(pfd[1]);
		fd = open("/dev/null", O_RDONLY);
		if (fd >= 0) {
			dup2(fd, STDIN_FILENO);
			if (fd > 2)
				close(fd);
		}
		execvp(argv[0], argv);
		_exit(127);
	}
	close(pfd[1]);
	if (out && outn) {
		while (tot + 1 < (ssize_t)outn) {
			n = read(pfd[0], out + tot, outn - 1 - (size_t)tot);
			if (n <= 0)
				break;
			tot += n;
		}
		out[tot] = '\0';
		blk_bt_trim(out);
	} else {
		char drop[256];

		while (read(pfd[0], drop, sizeof drop) > 0)
			;
	}
	close(pfd[0]);
	if (waitpid(pid, &st, 0) < 0)
		return 0;
	if (WIFEXITED(st) && WEXITSTATUS(st) == 0)
		return 1;
	if (err && errn) {
		if (WIFEXITED(st) && WEXITSTATUS(st) == 127)
			snprintf(err, errn, "%s: not found", argv[0]);
		else if (out && out[0])
			snprintf(err, errn, "%s", out);
		else
			snprintf(err, errn, "%s failed", argv[0]);
		blk_bt_trim(err);
	}
	return 0;
}

static inline int
blk_bt_ctl(char *out, size_t outn, char *err, size_t errn,
    const char *cmd, const char *arg, unsigned timeout_s)
{
	char secs[16];
	char *argv[12];
	int i = 0;

	snprintf(secs, sizeof secs, "%u", timeout_s ? timeout_s : 2);
	/* --foreground keeps timeout in the worker's process group so the
	 * watchdog's killpg() reaches it; -k escalates to SIGKILL. */
	argv[i++] = "timeout";
	argv[i++] = "--foreground";
	argv[i++] = "-k";
	argv[i++] = "1";
	argv[i++] = secs;
	argv[i++] = "bluetoothctl";
	argv[i++] = (char *)cmd;
	if (arg && arg[0])
		argv[i++] = (char *)arg;
	argv[i] = NULL;
	return blk_bt_run(out, outn, err, errn, argv);
}

/* Pick a short, readable line from bluetoothctl's (possibly ANSI-heavy) output. */
static inline void
blk_bt_pick_err(char *dst, size_t n, const char *out, const char *fallback)
{
	const char *keys[] = {
		"Failed to connect:", "Failed to pair:", "Failed to disconnect:",
		"Failed to set", "Failed to", "org.bluez.Error.", NULL
	};
	const char *hit = NULL, *nl;
	size_t len;
	char buf[192];
	int k;

	if (!dst || n == 0)
		return;
	dst[0] = '\0';
	if (out) {
		for (k = 0; keys[k]; k++) {
			hit = strstr(out, keys[k]);
			if (hit)
				break;
		}
		if (hit) {
			nl = strchr(hit, '\n');
			len = nl ? (size_t)(nl - hit) : strlen(hit);
			if (len >= sizeof buf)
				len = sizeof buf - 1;
			memcpy(buf, hit, len);
			buf[len] = '\0';
			/* Drop a trailing CR and compress spaces from cursor junk. */
			blk_bt_trim(buf);
			blk_bt_copy(dst, n, buf);
			return;
		}
	}
	blk_bt_copy(dst, n, fallback);
}

/*
 * Interactive bluetoothctl with an auto-accepting agent.
 *
 * A one-shot `bluetoothctl connect ADDR` is NON_INTERACTIVE: BlueZ 5.87
 * never registers an agent in that mode (client/main.c, proxy_added),
 * even with --agent. Interactive `bluetoothctl` (what Jefferson used)
 * does register an agent. We stay interactive: no command on argv,
 * `--agent auto` (auto-accepts confirmation; a click is the consent),
 * commands in --init-script. stdin is a held-open pipe so the script's
 * EOF cannot hang up the shell while pair/connect is still in flight.
 */
static inline int
blk_bt_ctl_agent(char *out, size_t outn, char *err, size_t errn,
    const char *script, unsigned timeout_s)
{
	char secs[16], path[128], *argv[14];
	const char *runtime;
	int pfd[2], infd[2], fd, i = 0, st, ok = 0;
	pid_t pid;
	ssize_t n, tot = 0;

	if (out && outn)
		out[0] = '\0';
	if (err && errn)
		err[0] = '\0';
	if (!script || !script[0])
		return 0;
	runtime = getenv("XDG_RUNTIME_DIR");
	if (runtime && runtime[0])
		snprintf(path, sizeof path, "%s/dwmblocks-bt.XXXXXX", runtime);
	else
		snprintf(path, sizeof path, "/tmp/dwmblocks-bt.XXXXXX");
	fd = mkstemp(path);
	if (fd < 0)
		return 0;
	if (write(fd, script, strlen(script)) != (ssize_t)strlen(script)
	    || write(fd, "\n", 1) != 1) {
		close(fd);
		unlink(path);
		return 0;
	}
	close(fd);
	snprintf(secs, sizeof secs, "%u", timeout_s ? timeout_s : 25);
	argv[i++] = "timeout";
	argv[i++] = "--foreground";
	argv[i++] = "-k";
	argv[i++] = "2";
	argv[i++] = secs;
	argv[i++] = "bluetoothctl";
	argv[i++] = "--agent";
	argv[i++] = "auto";
	argv[i++] = "--init-script";
	argv[i++] = path;
	argv[i] = NULL;
	pfd[0] = pfd[1] = infd[0] = infd[1] = -1;
	if (pipe(pfd) < 0 || pipe(infd) < 0) {
		if (pfd[0] >= 0)
			close(pfd[0]);
		if (pfd[1] >= 0)
			close(pfd[1]);
		if (infd[0] >= 0)
			close(infd[0]);
		if (infd[1] >= 0)
			close(infd[1]);
		unlink(path);
		return 0;
	}
	pid = fork();
	if (pid < 0) {
		close(pfd[0]); close(pfd[1]);
		close(infd[0]); close(infd[1]);
		unlink(path);
		return 0;
	}
	if (pid == 0) {
		close(pfd[0]);
		close(infd[1]);
		dup2(infd[0], STDIN_FILENO);
		if (infd[0] > 2)
			close(infd[0]);
		dup2(pfd[1], STDOUT_FILENO);
		dup2(pfd[1], STDERR_FILENO);
		if (pfd[1] > 2)
			close(pfd[1]);
		execvp(argv[0], argv);
		_exit(127);
	}
	close(pfd[1]);
	close(infd[0]);
	/* Keep infd[1] open until the child exits so stdin never EOF's. */
	if (out && outn) {
		while (tot + 1 < (ssize_t)outn) {
			n = read(pfd[0], out + tot, outn - 1 - (size_t)tot);
			if (n <= 0)
				break;
			tot += n;
		}
		out[tot] = '\0';
		blk_bt_trim(out);
	} else {
		char drop[256];

		while (read(pfd[0], drop, sizeof drop) > 0)
			;
	}
	close(pfd[0]);
	close(infd[1]);
	if (waitpid(pid, &st, 0) < 0)
		st = 0;
	unlink(path);
	if (out && (strstr(out, "Connection successful")
	    || strstr(out, "Disconnection successful")
	    || strstr(out, "Pairing successful")))
		ok = 1;
	else if (WIFEXITED(st) && WEXITSTATUS(st) == 0)
		ok = 1;
	if (!ok && err && errn) {
		if (WIFEXITED(st) && WEXITSTATUS(st) == 127)
			snprintf(err, errn, "timeout/bluetoothctl: not found");
		else
			blk_bt_pick_err(err, errn, out, "bluetoothctl failed");
	}
	return ok;
}


static inline int
blk_bt_parse_battery(const char *info)
{
	const char *p, *q;
	int v;

	if (!info)
		return -1;
	p = strstr(info, "Battery Percentage:");
	if (!p)
		p = strstr(info, "battery percentage:");
	if (!p)
		return -1;
	q = strchr(p, '(');
	if (q)
		return atoi(q + 1);
	for (p += 19; *p; p++) {
		if (*p >= '0' && *p <= '9') {
			v = atoi(p);
			if (v >= 0 && v <= 100)
				return v;
		}
	}
	return -1;
}

static inline int
blk_bt_info_flag(const char *info, const char *key)
{
	const char *p;

	if (!info || !key)
		return 0;
	p = strstr(info, key);
	if (!p)
		return 0;
	p += strlen(key);
	while (*p == ' ' || *p == '\t')
		p++;
	return !strncmp(p, "yes", 3);
}

static inline void
blk_bt_sort_connected_first(struct Bt *b)
{
	struct BtDev tmp[BT_MAX_DEVS];
	int n = 0, i;

	for (i = 0; i < b->ndevs; i++)
		if (b->devs[i].connected)
			tmp[n++] = b->devs[i];
	for (i = 0; i < b->ndevs; i++)
		if (!b->devs[i].connected)
			tmp[n++] = b->devs[i];
	for (i = 0; i < n; i++)
		b->devs[i] = tmp[i];
}

static inline void
blk_bt_load_devices(struct Bt *b)
{
	char list[4096], info[2048], err[192];
	char *line, *nl, *sp, *alias;

	b->ndevs = 0;
	err[0] = '\0';
	/* List every known device, not only already-paired ones. */
	if (!blk_bt_ctl(list, sizeof list, err, sizeof err, "devices", NULL, 2)) {
		if (err[0] && !b->err[0])
			blk_bt_copy(b->err, sizeof b->err, err);
		return;
	}
	for (line = list; line && *line; line = nl ? nl + 1 : NULL) {
		struct BtDev *d;
		char *p;

		nl = strchr(line, '\n');
		if (nl)
			*nl = '\0';
		if (strncmp(line, "Device ", 7) != 0)
			continue;
		p = line + 7;
		sp = strchr(p, ' ');
		if (!sp)
			continue;
		*sp = '\0';
		if (strlen(p) >= sizeof b->devs[0].addr)
			continue;
		if (b->ndevs >= BT_MAX_DEVS)
			break;
		d = &b->devs[b->ndevs];
		memset(d, 0, sizeof *d);
		d->battery = -1;
		blk_bt_copy(d->addr, sizeof d->addr, p);
		alias = sp + 1;
		while (*alias == ' ')
			alias++;
		blk_bt_copy(d->alias, sizeof d->alias, *alias ? alias : p);
		if (blk_bt_ctl(info, sizeof info, NULL, 0, "info", d->addr, 2)) {
			d->connected = blk_bt_info_flag(info, "Connected:");
			d->paired = blk_bt_info_flag(info, "Paired:");
			d->trusted = blk_bt_info_flag(info, "Trusted:");
			d->battery = blk_bt_parse_battery(info);
		}
		b->ndevs++;
	}
	blk_bt_sort_connected_first(b);
}

static inline void
blk_bt_refresh_bar(struct Bt *b)
{
	char show[2048], conn[2048], info[2048], err[192];
	char *line, *sp, *p;
	int rf;

	err[0] = '\0';
	if (blk_bt_ctl(show, sizeof show, err, sizeof err, "show", NULL, 1)) {
		b->daemon_ok = 1;
		b->have = strstr(show, "Controller ") != NULL;
		p = strstr(show, "Powered:");
		if (p) {
			p += 8;
			while (*p == ' ' || *p == '\t')
				p++;
			b->powered = !strncmp(p, "yes", 3);
		}
	} else {
		rf = blk_bt_rfkill_powered();
		if (rf < 0) {
			b->have = 0;
			blk_bt_apply_icon(b);
			return;
		}
		b->have = 1;
		b->powered = rf;
		blk_bt_apply_icon(b);
		return; /* bluetoothd is not answering; skip the other calls */
	}
	b->connected = 0;
	b->alias[0] = '\0';
	b->addr[0] = '\0';
	b->battery = -1;
	if (blk_bt_ctl(conn, sizeof conn, NULL, 0, "devices", "Connected", 1)) {
		for (line = conn; line && *line; ) {
			char *nl = strchr(line, '\n');
			if (nl)
				*nl = '\0';
			if (!strncmp(line, "Device ", 7)) {
				p = line + 7;
				sp = strchr(p, ' ');
				if (sp) {
					*sp = '\0';
					blk_bt_copy(b->addr, sizeof b->addr, p);
					p = sp + 1;
					while (*p == ' ')
						p++;
					blk_bt_copy(b->alias, sizeof b->alias, p);
				} else {
					blk_bt_copy(b->addr, sizeof b->addr, p);
					blk_bt_copy(b->alias, sizeof b->alias, p);
				}
				b->connected = 1;
				if (b->addr[0] && blk_bt_ctl(info, sizeof info, NULL, 0,
				    "info", b->addr, 1))
					b->battery = blk_bt_parse_battery(info);
				break;
			}
			line = nl ? nl + 1 : NULL;
		}
	}
	blk_bt_apply_icon(b);
}

static inline void
blk_bt_refresh_live(struct Bt *b)
{
	char show[2048], err[192];
	char *p;

	/* Keep bar-file state, then overlay a live adapter + device list. */
	if (blk_bt_ctl(show, sizeof show, err, sizeof err, "show", NULL, 2)) {
		b->have = strstr(show, "Controller ") != NULL;
		p = strstr(show, "Powered:");
		if (p) {
			p += 8;
			while (*p == ' ' || *p == '\t')
				p++;
			b->powered = !strncmp(p, "yes", 3);
		}
	}
	blk_bt_load_devices(b);
	b->connected = 0;
	b->alias[0] = '\0';
	b->addr[0] = '\0';
	b->battery = -1;
	for (int i = 0; i < b->ndevs; i++) {
		if (!b->devs[i].connected)
			continue;
		b->connected = 1;
		if (!b->alias[0]) {
			blk_bt_copy(b->alias, sizeof b->alias, b->devs[i].alias);
			blk_bt_copy(b->addr, sizeof b->addr, b->devs[i].addr);
			b->battery = b->devs[i].battery;
		}
	}
	blk_bt_apply_icon(b);
}

/* --- async worker: bluetoothctl never runs in an X event loop --- */

enum { BtJobBar, BtJobQuery, BtJobConnect, BtJobPower };

struct BtReq {
	int kind;
	int paired, trusted, powered;
	char addr[24];
	char cmd[12];
};

struct BtJob {
	pid_t pid; /* worker; also its process group id. <= 0: idle */
	int fd;    /* non-blocking read end of the result pipe */
	int kind;
	time_t deadline;
	size_t got;
	struct Bt res;
};

/* Runs in the forked worker only. */
static inline void
blk_bt_work(const struct BtReq *rq, struct Bt *r)
{
	char out[4096], err[192];
	int ok = 1;

	err[0] = '\0';
	if (rq->kind == BtJobConnect) {
		if (rq->cmd[0] == 'd') {
			/* Disconnect does not need an agent. */
			ok = blk_bt_ctl(out, sizeof out, err, sizeof err,
			    "disconnect", rq->addr, 10);
		} else {
			char script[384];

			/* Same path as an interactive bluetoothctl: register an
			 * auto-accept agent, then pair/trust/connect in one session
			 * so a Just-Works HID device can actually complete. */
			snprintf(script, sizeof script,
			    "default-agent\n"
			    "pair %s\n"
			    "trust %s\n"
			    "connect %s\n"
			    "quit\n",
			    rq->addr, rq->addr, rq->addr);
			ok = blk_bt_ctl_agent(out, sizeof out, err, sizeof err,
			    script, 25);
		}
	} else if (rq->kind == BtJobPower) {
		ok = blk_bt_ctl(out, sizeof out, err, sizeof err, "power",
		    rq->powered ? "off" : "on", 4);
	}
	memset(r, 0, sizeof *r);
	r->battery = -1;
	blk_bt_refresh_bar(r);
	if (rq->kind != BtJobBar && r->daemon_ok)
		blk_bt_refresh_live(r);
	if (rq->kind == BtJobConnect && rq->addr[0] && r->daemon_ok) {
		int connected = 0, i;

		for (i = 0; i < r->ndevs; i++)
			if (!strcmp(r->devs[i].addr, rq->addr))
				connected = r->devs[i].connected;
		if (!connected && r->connected && !strcmp(r->addr, rq->addr))
			connected = 1;
		if (rq->cmd[0] == 'd')
			ok = !connected;
		else
			ok = connected;
		if (ok)
			err[0] = '\0';
		else if (!err[0])
			blk_bt_pick_err(err, sizeof err, out,
			    rq->cmd[0] == 'd' ? "disconnect failed" : "connect failed");
	}
	if (!ok) {
		if (err[0])
			blk_bt_copy(r->err, sizeof r->err, err);
		else
			snprintf(r->err, sizeof r->err, "%s failed",
			    rq->kind == BtJobPower ? "power" : rq->cmd);
	} else if (rq->kind != BtJobBar && !r->daemon_ok && !r->err[0]) {
		blk_bt_copy(r->err, sizeof r->err, "bluetoothd not responding");
	}
}

static inline void
blk_bt_job_end(struct BtJob *j, int kill_it)
{
	if (j->pid <= 0)
		return;
	if (kill_it)
		killpg(j->pid, SIGKILL); /* worker, timeout and bluetoothctl */
	if (j->fd >= 0)
		close(j->fd);
	waitpid(j->pid, NULL, 0); /* worker exits at once: result sent or SIGKILLed */
	j->pid = 0;
	j->fd = -1;
	j->got = 0;
}

static inline int
blk_bt_job_start(struct BtJob *j, const struct BtReq *rq, int limit_s)
{
	int pfd[2];
	pid_t pid;

	if (j->pid > 0)
		blk_bt_job_end(j, 1);
	if (pipe(pfd) < 0)
		return 0;
	fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
	fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
	pid = fork();
	if (pid < 0) {
		close(pfd[0]);
		close(pfd[1]);
		return 0;
	}
	if (pid == 0) {
		static struct Bt r;
		size_t done = 0;
		ssize_t n;

		setpgid(0, 0);
		signal(SIGTERM, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		close(pfd[0]);
		blk_bt_work(rq, &r);
		while (done < sizeof r) {
			n = write(pfd[1], (char *)&r + done, sizeof r - done);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				break;
			done += (size_t)n;
		}
		_exit(0);
	}
	setpgid(pid, pid);
	close(pfd[1]);
	fcntl(pfd[0], F_SETFL, fcntl(pfd[0], F_GETFL) | O_NONBLOCK);
	j->pid = pid;
	j->fd = pfd[0];
	j->kind = rq->kind;
	j->got = 0;
	j->deadline = time(NULL) + limit_s;
	return 1;
}

/* Never blocks. 1: j->res is complete. -1: worker died or overran and was
 * killed. 0: nothing yet. Call after select() wakes or times out. */
static inline int
blk_bt_job_poll(struct BtJob *j)
{
	ssize_t n = 1;

	if (j->pid <= 0)
		return 0;
	while (j->got < sizeof j->res) {
		n = read(j->fd, (char *)&j->res + j->got, sizeof j->res - j->got);
		if (n > 0) {
			j->got += (size_t)n;
			continue;
		}
		if (n < 0 && errno == EINTR)
			continue;
		break;
	}
	if (j->got == sizeof j->res) {
		blk_bt_job_end(j, 0);
		return 1;
	}
	if (n == 0) {
		blk_bt_job_end(j, 1);
		return -1;
	}
	if (time(NULL) >= j->deadline) {
		blk_bt_job_end(j, 1);
		return -1;
	}
	return 0;
}

/* --- bar: cached result, refreshed by a worker (status.c polls the fd) --- */

static struct BtJob blk_bt_barjob = { .fd = -1 };
static struct Bt blk_bt_barcache;
static int blk_bt_barvalid, blk_bt_bararrived;

static inline void
blk_bt_collect(struct Bt *b)
{
	struct BtReq rq = { .kind = BtJobBar };
	int rf;

	if (blk_bt_barvalid) {
		*b = blk_bt_barcache;
	} else {
		/* Nothing yet: cheap sysfs guess until the first worker answers. */
		memset(b, 0, sizeof *b);
		b->battery = -1;
		rf = blk_bt_rfkill_powered();
		b->have = rf >= 0;
		b->powered = rf > 0;
		blk_bt_apply_icon(b);
	}
	/* A result just arrived and triggered this call: do not start another. */
	if (blk_bt_bararrived)
		blk_bt_bararrived = 0;
	else if (blk_bt_barjob.pid <= 0)
		blk_bt_job_start(&blk_bt_barjob, &rq, 6);
}

static inline int
blk_bt_bar_fd(void)
{
	return blk_bt_barjob.pid > 0 ? blk_bt_barjob.fd : -1;
}

/* 1 when a fresh result was stored and the block should be redrawn. */
static inline int
blk_bt_bar_poll(void)
{
	if (blk_bt_job_poll(&blk_bt_barjob) <= 0)
		return 0;
	blk_bt_barcache = blk_bt_barjob.res;
	blk_bt_barvalid = 1;
	blk_bt_bararrived = 1;
	return 1;
}

/* --- popup --- */

enum {
	BtBtnVInset = 2, /* top/bottom inset; 4px gap between button fills */
	BtBtnHInset = 2, /* left/right inset around the label fill */
	BtBtnGap = 8     /* space between device name and button */
};

static struct Bt blk_bt_popup;
static struct BtJob blk_bt_pjob = { .fd = -1 };
static int blk_bt_ploaded;
static unsigned int blk_bt_iconw, blk_bt_iconh, blk_bt_labw, blk_bt_staty, blk_bt_btnw;
static unsigned int blk_bt_dev_y[BT_MAX_DEVS], blk_bt_power_y;
static inline void
blk_bt_popup_put_kv(Popup *p, int y, const char *k, const char *v)
{
	Drw *drw = popup_drw(p);
	unsigned int bh = popup_rowh(p), w = popup_w(p);
	unsigned int pad = popup_pad(p) / 2;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_text(drw, (int)pad, y, blk_bt_labw, bh, 0, k, 0);
	drw_text(drw, (int)(pad + blk_bt_labw), y, w - pad - blk_bt_labw - pad, bh, 0, v, 0);
}

static inline void
blk_bt_layout(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int pad = popup_pad(p) / 2;
	unsigned int cw, valw, winw, rows, i, aliasw, btnw;

	blk_bt_iconh = popup_font_h(p, FONT_NF_LG);
	blk_bt_iconw = blk_bt_popup.icon[0]
	    ? popup_font_w(p, FONT_NF_LG, blk_bt_popup.icon)
	    : blk_bt_iconh;
	if (blk_bt_iconw < blk_bt_iconh)
		blk_bt_iconw = blk_bt_iconh;
	cw = drw_fontset_getwidth(drw, "0");
	if (!cw)
		cw = 8;
	/* Button fill is the longest label (Disconnect) plus the spaces
	 * already in the string; 2px insets sit outside that fill so the
	 * text is never clipped. */
	btnw = drw_fontset_getwidth(drw, " Disconnect ");
	if (btnw < drw_fontset_getwidth(drw, " Connect "))
		btnw = drw_fontset_getwidth(drw, " Connect ");
	if (!btnw)
		btnw = cw * 10;
	blk_bt_btnw = btnw + 2 * BtBtnHInset;
	blk_bt_labw = drw_fontset_getwidth(drw, "bluetooth");
	{
		static const char *keys[] = { "device", "battery", "error", "working" };
		for (i = 0; i < 4; i++) {
			unsigned int kw = drw_fontset_getwidth(drw, keys[i]);
			if (kw > blk_bt_labw)
				blk_bt_labw = kw;
		}
	}
	valw = 0;
	{
		const char *vals[9];
		char bat[16];
		int nval = 0;

		vals[nval++] = blk_bt_popup.status[0] ? blk_bt_popup.status : "unavailable";
		if (blk_bt_popup.connected && blk_bt_popup.alias[0])
			vals[nval++] = blk_bt_popup.alias;
		else if (blk_bt_popup.connected && blk_bt_popup.addr[0])
			vals[nval++] = blk_bt_popup.addr;
		else
			vals[nval++] = "—";
		if (blk_bt_popup.connected && blk_bt_popup.battery >= 0) {
			snprintf(bat, sizeof bat, "%d%%", blk_bt_popup.battery);
			vals[nval++] = bat;
		} else {
			vals[nval++] = "—";
		}
		vals[nval++] = blk_bt_popup.powered ? "Power off" : "Power on";
		vals[nval++] = "loading…";
		vals[nval++] = "no devices";
		if (blk_bt_popup.err[0])
			vals[nval++] = blk_bt_popup.err;
		for (i = 0; i < (unsigned)nval; i++) {
			unsigned int vw = drw_fontset_getwidth(drw, vals[i]);
			if (vw > valw)
				valw = vw;
		}
	}
	aliasw = 0;
	for (i = 0; i < (unsigned)blk_bt_popup.ndevs; i++) {
		unsigned int aw;
		char row[96];

		if (blk_bt_popup.devs[i].connected && blk_bt_popup.devs[i].battery >= 0)
			snprintf(row, sizeof row, "%s  %d%%",
			    blk_bt_popup.devs[i].alias, blk_bt_popup.devs[i].battery);
		else
			snprintf(row, sizeof row, "%s", blk_bt_popup.devs[i].alias);
		aw = drw_fontset_getwidth(drw, row);
		if (aw > aliasw)
			aliasw = aw;
	}
	/* Content width: the wider of the key/value rows and the
	 * name + gap + button rows, plus side margins. No fixed floor. */
	winw = pad + blk_bt_labw + valw + pad;
	{
		unsigned int devw = pad + aliasw + BtBtnGap + blk_bt_btnw + pad;
		if (devw > winw)
			winw = devw;
	}
	if (winw < blk_bt_iconw + 2 * pad)
		winw = blk_bt_iconw + 2 * pad;
	blk_bt_staty = pad + blk_bt_iconh + pad;
	/* status, device, battery, optional error, device rows, power */
	rows = 3 + (unsigned)(blk_bt_popup.ndevs > 0 ? blk_bt_popup.ndevs : 1) + 1;
	if (blk_bt_popup.err[0])
		rows++;
	popup_set_size(p, winw, blk_bt_staty + popup_rowh(p) * rows + pad);
}

static inline void
blk_bt_on_draw(Popup *p)
{
	Drw *drw = popup_drw(p);
	unsigned int w = popup_w(p), h = popup_h(p), bh = popup_rowh(p);
	unsigned int pad = popup_pad(p) / 2;
	char val[80];
	const char *btn, *act;
	int y, ix, i, bx;

	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_rect(drw, 0, 0, w, h, 1, 1);

	ix = ((int)w - (int)blk_bt_iconw) / 2;
	if (ix < (int)pad)
		ix = (int)pad;
	if (blk_bt_popup.icon[0])
		popup_text_font(p, FONT_NF_LG, PopupNorm, ix, (int)pad,
		    blk_bt_iconw, blk_bt_iconh, blk_bt_popup.icon);

	if (!blk_bt_popup.have) {
		blk_bt_popup_put_kv(p, (int)blk_bt_staty, "bluetooth", "unavailable");
		return;
	}

	y = (int)blk_bt_staty;
	blk_bt_popup_put_kv(p, y, "bluetooth", blk_bt_popup.status);
	y += (int)bh;
	if (blk_bt_popup.connected && blk_bt_popup.alias[0])
		snprintf(val, sizeof val, "%s", blk_bt_popup.alias);
	else if (blk_bt_popup.connected && blk_bt_popup.addr[0])
		snprintf(val, sizeof val, "%s", blk_bt_popup.addr);
	else
		snprintf(val, sizeof val, "—");
	blk_bt_popup_put_kv(p, y, "device", val);
	y += (int)bh;
	if (blk_bt_popup.connected && blk_bt_popup.battery >= 0)
		snprintf(val, sizeof val, "%d%%", blk_bt_popup.battery);
	else
		snprintf(val, sizeof val, "—");
	blk_bt_popup_put_kv(p, y, "battery", val);
	y += (int)bh;
	if (blk_bt_popup.err[0]) {
		blk_bt_popup_put_kv(p, y,
		    blk_bt_pjob.pid > 0 && blk_bt_pjob.kind >= BtJobConnect
		    ? "working" : "error", blk_bt_popup.err);
		y += (int)bh;
	}

	if (blk_bt_popup.ndevs == 0) {
		blk_bt_dev_y[0] = 0;
		drw_setscheme(drw, popup_scheme(p, PopupNorm));
		drw_text(drw, (int)pad, y, w - 2 * pad, bh, 0,
		    blk_bt_ploaded ? "no devices" : "loading…", 0);
		y += (int)bh;
	}
	for (i = 0; i < blk_bt_popup.ndevs; i++) {
		int namew;

		blk_bt_dev_y[i] = (unsigned)y;
		btn = blk_bt_popup.devs[i].connected ? " Disconnect " : " Connect ";
		bx = (int)w - (int)pad - (int)blk_bt_btnw;
		if (bx < (int)pad)
			bx = (int)pad;
		namew = bx - (int)pad - 4;
		if (namew < 0)
			namew = 0;
		drw_setscheme(drw, popup_scheme(p, PopupNorm));
		if (blk_bt_popup.devs[i].connected && blk_bt_popup.devs[i].battery >= 0)
			snprintf(val, sizeof val, "%s  %d%%",
			    blk_bt_popup.devs[i].alias, blk_bt_popup.devs[i].battery);
		else
			snprintf(val, sizeof val, "%s", blk_bt_popup.devs[i].alias);
		drw_text(drw, (int)pad, y, (unsigned)namew, bh, 0, val, 0);
		/* Same scheme as USB mount/unmount: PopupSel (theme sel_bg/sel_fg).
		 * Inset the fill so stacked buttons stay visually separate. */
		drw_setscheme(drw, popup_scheme(p, PopupSel));
		{
			int by = y + BtBtnVInset;
			int bw = (int)blk_bt_btnw - 2 * BtBtnHInset;
			unsigned int bth = bh > 2 * (unsigned)BtBtnVInset
			    ? bh - 2 * (unsigned)BtBtnVInset : bh;

			bx += BtBtnHInset;
			if (bw < 1)
				bw = (int)blk_bt_btnw;
			if ((unsigned)by + bth > (unsigned)y + bh)
				by = y;
			drw_text(drw, bx, by, (unsigned)bw, bth, 0, btn, 0);
		}
		y += (int)bh;
	}

	blk_bt_power_y = (unsigned)y;
	act = blk_bt_popup.powered ? "Power off" : "Power on";
	drw_setscheme(drw, popup_scheme(p, PopupNorm));
	drw_text(drw, (int)pad, y, w - 2 * pad, bh, 0, act, 0);
}

static inline void
blk_bt_pquery(void)
{
	struct BtReq rq = { .kind = BtJobQuery };

	if (blk_bt_pjob.pid <= 0)
		blk_bt_job_start(&blk_bt_pjob, &rq, 8);
}

static inline void
blk_bt_on_setup(Popup *p)
{
	int rf = blk_bt_rfkill_powered();

	/* Layout from a sysfs guess right away; the worker fills in devices. */
	memset(&blk_bt_popup, 0, sizeof blk_bt_popup);
	blk_bt_popup.battery = -1;
	blk_bt_popup.have = rf >= 0;
	blk_bt_popup.powered = rf > 0;
	blk_bt_apply_icon(&blk_bt_popup);
	blk_bt_ploaded = 0;
	blk_bt_pquery();
	blk_bt_layout(p);
}

static inline void
blk_bt_on_refresh(Popup *p)
{
	(void)p;
	blk_bt_pquery(); /* no-op while a worker (e.g. an action) is running */
}

static inline int
blk_bt_on_pollfd(Popup *p)
{
	(void)p;
	return blk_bt_pjob.pid > 0 ? blk_bt_pjob.fd : -1;
}

static inline void
blk_bt_on_poll(Popup *p)
{
	int kind = blk_bt_pjob.kind, r = blk_bt_job_poll(&blk_bt_pjob);

	if (r == 0)
		return;
	if (r > 0) {
		blk_bt_popup = blk_bt_pjob.res;
	} else {
		blk_bt_copy(blk_bt_popup.err, sizeof blk_bt_popup.err,
		    "bluetooth not responding");
	}
	blk_bt_ploaded = 1;
	blk_bt_layout(p);
	popup_redraw(p);
	if (kind >= BtJobConnect)
		popup_notify_block(p, BT_SIGNAL);
}

static inline void
blk_bt_on_cleanup(Popup *p)
{
	(void)p;
	/* Closing the popup drops a running refresh; an action is left to
	 * finish (its commands are bounded by timeout -k) so a click is not lost. */
	if (blk_bt_pjob.pid > 0 && blk_bt_pjob.kind < BtJobConnect)
		blk_bt_job_end(&blk_bt_pjob, 1);
}

static inline void
blk_bt_action(Popup *p, const struct BtReq *rq, const char *msg)
{
	/* Replaces a running query; the click handler returns at once. */
	if (blk_bt_job_start(&blk_bt_pjob, rq, 35))
		blk_bt_copy(blk_bt_popup.err, sizeof blk_bt_popup.err, msg);
	else
		blk_bt_copy(blk_bt_popup.err, sizeof blk_bt_popup.err,
		    "cannot start worker");
	blk_bt_layout(p);
	popup_redraw(p);
}

static inline void
blk_bt_on_button(Popup *p, XButtonEvent *ev)
{
	unsigned int bh = popup_rowh(p);
	int y = ev->y, i;
	struct BtReq rq;

	if (ev->button != Button1)
		return;
	/* A new click replaces a running action (it was easy to "lose" a
	 * Connect click while an earlier one, even on another row, was busy). */
	memset(&rq, 0, sizeof rq);
	for (i = 0; i < blk_bt_popup.ndevs; i++) {
		struct BtDev *d = &blk_bt_popup.devs[i];

		if (y < (int)blk_bt_dev_y[i] || y >= (int)(blk_bt_dev_y[i] + bh))
			continue;
		if (!blk_bt_popup.powered) {
			blk_bt_copy(blk_bt_popup.err, sizeof blk_bt_popup.err,
			    "power is off");
			blk_bt_layout(p);
			popup_redraw(p);
			return;
		}
		if (!d->addr[0])
			return;
		rq.kind = BtJobConnect;
		rq.paired = d->paired;
		rq.trusted = d->trusted;
		blk_bt_copy(rq.addr, sizeof rq.addr, d->addr);
		blk_bt_copy(rq.cmd, sizeof rq.cmd, d->connected ? "disconnect" : "connect");
		blk_bt_action(p, &rq, d->connected ? "disconnecting…" : "connecting…");
		return;
	}
	if (y >= (int)blk_bt_power_y && y < (int)(blk_bt_power_y + bh)) {
		rq.kind = BtJobPower;
		rq.powered = blk_bt_popup.powered;
		blk_bt_action(p, &rq, blk_bt_popup.powered ? "powering off…" : "powering on…");
	}
}

static inline void
blk_bt_on_key(Popup *p, XKeyEvent *ev)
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
blk_bt_popup_cfg(void)
{
	static const PopupCfg cfg = {
		.name = "bluetooth",
		.setup = blk_bt_on_setup,
		.refresh = blk_bt_on_refresh,
		.pollfd = blk_bt_on_pollfd,
		.pollrun = blk_bt_on_poll,
		.cleanup = blk_bt_on_cleanup,
		.draw = blk_bt_on_draw,
		.key = blk_bt_on_key,
		.button = blk_bt_on_button,
	};
	return &cfg;
}

#endif /* BLOCKS_BLUETOOTH_H */
