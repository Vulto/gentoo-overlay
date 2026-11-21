/* Shared sysfs / iface helpers for wifi and ethernet blocks. */

#ifndef BLOCKS_IFUTIL_H
#define BLOCKS_IFUTIL_H

#if defined(__GNUC__)
#define IFUTIL_UNUSED __attribute__((unused))
#else
#define IFUTIL_UNUSED
#endif

#include <arpa/inet.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static IFUTIL_UNUSED int
path_is_dir(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static IFUTIL_UNUSED int
read_file_trim(const char *path, char *buf, size_t bufsz)
{
	FILE *f = fopen(path, "r");
	size_t n;

	if (!f)
		return 0;
	n = fread(buf, 1, bufsz - 1, f);
	fclose(f);
	buf[n] = '\0';
	while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'
	    || buf[n - 1] == ' ' || buf[n - 1] == '\t'))
		buf[--n] = '\0';
	return 1;
}

static IFUTIL_UNUSED void
rtrim(char *s)
{
	size_t n = strlen(s);

	while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\n'))
		s[--n] = '\0';
}

static IFUTIL_UNUSED void
icon_copy(char *dst, size_t n, const char *s)
{
	snprintf(dst, n, "%s", s);
	rtrim(dst);
}

static IFUTIL_UNUSED int
is_wireless(const char *ifname)
{
	char path[256];

	snprintf(path, sizeof path, "/sys/class/net/%s/wireless", ifname);
	return path_is_dir(path);
}

static IFUTIL_UNUSED int
name_is_ethernet(const char *ifname)
{
	return strncmp(ifname, "en", 2) == 0 || strncmp(ifname, "eth", 3) == 0;
}

static IFUTIL_UNUSED int
ifname_ok(const char *s)
{
	if (!s || !*s || strlen(s) >= IFNAMSIZ)
		return 0;
	for (const char *p = s; *p; p++) {
		if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')
		    || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-' || *p == '.'))
			return 0;
	}
	return 1;
}

static IFUTIL_UNUSED int
iface_admin_up(const char *ifname)
{
	char path[256], s[32];
	unsigned long flags;

	snprintf(path, sizeof path, "/sys/class/net/%s/flags", ifname);
	if (!read_file_trim(path, s, sizeof s))
		return 0;
	flags = strtoul(s, NULL, 0);
	return (flags & IFF_UP) != 0;
}

static IFUTIL_UNUSED int
has_carrier(const char *ifname)
{
	char path[256], s[32];

	snprintf(path, sizeof path, "/sys/class/net/%s/carrier", ifname);
	if (!read_file_trim(path, s, sizeof s))
		return 0;
	return strcmp(s, "1") == 0;
}

static IFUTIL_UNUSED int
iface_has_global_ip(const char *ifname)
{
	struct ifaddrs *ifa, *p;
	int ok = 0;

	if (getifaddrs(&ifa) != 0)
		return 0;
	for (p = ifa; p; p = p->ifa_next) {
		if (!p->ifa_addr || strcmp(p->ifa_name, ifname) != 0)
			continue;
		if (p->ifa_addr->sa_family == AF_INET) {
			uint32_t a = ntohl(((struct sockaddr_in *)p->ifa_addr)->sin_addr.s_addr);

			if ((a >> 24) == 127)
				continue;
			if ((a & 0xffff0000u) == 0xa9fe0000u)
				continue;
			ok = 1;
			break;
		}
		if (p->ifa_addr->sa_family == AF_INET6) {
			const struct in6_addr *a = &((struct sockaddr_in6 *)p->ifa_addr)->sin6_addr;

			if (IN6_IS_ADDR_LOOPBACK(a) || IN6_IS_ADDR_LINKLOCAL(a))
				continue;
			ok = 1;
			break;
		}
	}
	freeifaddrs(ifa);
	return ok;
}

static IFUTIL_UNUSED int
iface_ipv4(const char *ifname, char *out, size_t n)
{
	struct ifaddrs *ifa, *p;

	out[0] = '\0';
	if (getifaddrs(&ifa) != 0)
		return 0;
	for (p = ifa; p; p = p->ifa_next) {
		struct sockaddr_in *sin;
		uint32_t a;

		if (!p->ifa_addr || strcmp(p->ifa_name, ifname) != 0)
			continue;
		if (p->ifa_addr->sa_family != AF_INET)
			continue;
		sin = (struct sockaddr_in *)p->ifa_addr;
		a = ntohl(sin->sin_addr.s_addr);
		if ((a >> 24) == 127 || (a & 0xffff0000u) == 0xa9fe0000u)
			continue;
		if (!inet_ntop(AF_INET, &sin->sin_addr, out, n))
			continue;
		freeifaddrs(ifa);
		return 1;
	}
	freeifaddrs(ifa);
	return 0;
}

static IFUTIL_UNUSED int
iface_speed(const char *ifname)
{
	char path[128], s[32];
	int v;

	snprintf(path, sizeof path, "/sys/class/net/%s/speed", ifname);
	if (!read_file_trim(path, s, sizeof s))
		return -1;
	v = atoi(s);
	return v > 0 ? v : -1;
}

static IFUTIL_UNUSED int
find_iface(int (*pred)(const char *), char *out, size_t n)
{
	DIR *root = opendir("/sys/class/net");
	struct dirent *de;

	out[0] = '\0';
	if (!root)
		return 0;
	while ((de = readdir(root))) {
		if (de->d_name[0] == '.' || strcmp(de->d_name, "lo") == 0)
			continue;
		if (!pred(de->d_name))
			continue;
		snprintf(out, n, "%s", de->d_name);
		closedir(root);
		return 1;
	}
	closedir(root);
	return 0;
}

#endif
