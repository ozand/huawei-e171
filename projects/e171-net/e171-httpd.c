// SPDX-License-Identifier: GPL-2.0-only
/*
 * e171-httpd: lightweight static HTTP/1.1 + mDNS (e171.local) server for Huawei E171.
 * Runs directly inside Linux 6.1.119 on usb0 (169.254.7.2/16 link-local):
 *   - mDNS responder: e171.local -> 169.254.7.2 (UDP 224.0.0.251:5353)
 *   - PIN / session-token auth (Cookie, Bearer, or X-E171-Pin; 401 without auth)
 *   - Offline desktop-style Web UI served from /www/index.html
 *   - REST JSON API: /api/auth/state, /api/login, /api/logout, /api/status,
 *     /api/files, /api/file, /api/upload, /api/exec, /api/reboot
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define REQ_BUF_MAX  65536
#define OUT_BUF_MAX  32768
#define E171_IP_BE   0x0207fea9U /* 169.254.7.2 */

static int g_keep_sent = 0;
static char g_pin[32];
static char g_sid[33];
static int g_auth_fails = 0;
static time_t g_auth_lock_until = 0;

static void ctl_net(const char *msg)
{
	int fd = open("/dev/e171net", O_WRONLY);
	if (fd >= 0) {
		ssize_t r = write(fd, msg, strlen(msg));
		(void)r;
		close(fd);
	}
}

static void send_resp_hdr(int cfd, const char *status, const char *ctype,
			  const char *extra_hdr, const void *body, size_t blen)
{
	char hdr[512];
	int hn = snprintf(hdr, sizeof(hdr),
		"HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
		"%sConnection: close\r\nCache-Control: no-store\r\n\r\n",
		status, ctype, blen, extra_hdr ? extra_hdr : "");
	ssize_t r;
	size_t off = 0;
	if (hn > 0) { r = write(cfd, hdr, (size_t)hn); (void)r; }
	while (off < blen) {
		r = write(cfd, (const char *)body + off, blen - off);
		if (r <= 0) break;
		off += (size_t)r;
	}
}

static void send_resp(int cfd, const char *status, const char *ctype,
		      const void *body, size_t blen)
{
	send_resp_hdr(cfd, status, ctype, NULL, body, blen);
}

static int ct_eq(const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b), i;
	unsigned char diff = (unsigned char)(la != lb);
	size_t n = la < lb ? la : lb;
	for (i = 0; i < n; i++) diff |= (unsigned char)(a[i] ^ b[i]);
	return diff == 0 && la > 0;
}

static void rand_hex(char *out, size_t bytes)
{
	static const char hx[] = "0123456789abcdef";
	unsigned char raw[16];
	size_t i;
	int fd = open("/dev/urandom", O_RDONLY);
	memset(raw, 0, sizeof(raw));
	if (bytes > sizeof(raw)) bytes = sizeof(raw);
	if (fd >= 0) { ssize_t r = read(fd, raw, bytes); (void)r; close(fd); }
	else {
		unsigned int s = (unsigned int)time(NULL) ^ (unsigned int)getpid();
		for (i = 0; i < bytes; i++) raw[i] = (unsigned char)((s = s * 1103515245U + 12345U) >> 16);
	}
	for (i = 0; i < bytes; i++) {
		out[i * 2] = hx[raw[i] >> 4];
		out[i * 2 + 1] = hx[raw[i] & 0xf];
	}
	out[bytes * 2] = '\0';
}

static void auth_init(void)
{
	const char *sources[] = { "/etc/e171.pin", "/tmp/e171.pin", NULL };
	int i;
	for (i = 0; sources[i]; i++) {
		int fd = open(sources[i], O_RDONLY);
		if (fd >= 0) {
			ssize_t n = read(fd, g_pin, sizeof(g_pin) - 1);
			close(fd);
			if (n > 0) {
				g_pin[n] = '\0';
				while (n > 0 && (g_pin[n - 1] == '\n' || g_pin[n - 1] == '\r' || g_pin[n - 1] == ' '))
					g_pin[--n] = '\0';
				if (g_pin[0]) return;
			}
		}
	}
	{
		const char *ep = getenv("E171_PIN");
		if (ep && ep[0]) { strncpy(g_pin, ep, sizeof(g_pin) - 1); return; }
	}
	{
		unsigned char r[4] = { 0, 0, 0, 0 };
		unsigned int v;
		int fd = open("/dev/urandom", O_RDONLY);
		if (fd >= 0) { ssize_t n = read(fd, r, 4); (void)n; close(fd); }
		memcpy(&v, r, 4);
		snprintf(g_pin, sizeof(g_pin), "%06u", v % 1000000U);
		fd = open("/tmp/e171.pin", O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (fd >= 0) { ssize_t n = write(fd, g_pin, strlen(g_pin)); (void)n; close(fd); }
	}
}

static int hdr_val(const char *req, const char *name, char *out, size_t cap)
{
	char needle[64];
	const char *p, *e;
	size_t n;
	snprintf(needle, sizeof(needle), "\r\n%s:", name);
	p = strcasestr(req, needle);
	if (!p) return 0;
	p += strlen(needle);
	while (*p == ' ' || *p == '\t') p++;
	e = strstr(p, "\r\n");
	n = e ? (size_t)(e - p) : strlen(p);
	if (n >= cap) n = cap - 1;
	memcpy(out, p, n); out[n] = '\0';
	return 1;
}

static int is_authed(const char *req)
{
	char val[256], *sc;
	if (!g_pin[0]) return 0;
	if (hdr_val(req, "X-E171-Pin", val, sizeof(val)) && ct_eq(val, g_pin))
		return 1;
	if (g_sid[0] && hdr_val(req, "Authorization", val, sizeof(val)) &&
	    !strncasecmp(val, "Bearer ", 7) && ct_eq(val + 7, g_sid))
		return 1;
	if (g_sid[0] && hdr_val(req, "Cookie", val, sizeof(val))) {
		sc = strstr(val, "e171_sid=");
		if (sc) {
			char tok[64];
			size_t i = 0;
			sc += 9;
			while (sc[i] && sc[i] != ';' && sc[i] != ' ' && i + 1 < sizeof(tok)) {
				tok[i] = sc[i]; i++;
			}
			tok[i] = '\0';
			if (ct_eq(tok, g_sid)) return 1;
		}
	}
	return 0;
}

static int mdns_open(void)
{
	int fd, yes = 1;
	struct sockaddr_in a;
	struct ip_mreq mr;
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) return -1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, "usb0", 5);
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(5353);
	a.sin_addr.s_addr = INADDR_ANY;
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0) { close(fd); return -1; }
	memset(&mr, 0, sizeof(mr));
	mr.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
	mr.imr_interface.s_addr = E171_IP_BE;
	setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof(mr));
	return fd;
}

static void mdns_handle(int mfd)
{
	uint8_t rx[512], tx[64];
	struct sockaddr_in from, mcast;
	socklen_t fl = sizeof(from);
	ssize_t n = recvfrom(mfd, rx, sizeof(rx), MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
	uint16_t qd, qtype, qclass;
	int pos = 12, match = 1;
	static const uint8_t want[] = { 4,'e','1','7','1',5,'l','o','c','a','l',0 };
	size_t i;

	if (n < 12 + (ssize_t)sizeof(want) + 4) return;
	if (rx[2] & 0x80) return; /* ignore responses */
	qd = (uint16_t)((rx[4] << 8) | rx[5]);
	if (qd < 1) return;
	for (i = 0; i < sizeof(want); i++) {
		if (tolower(rx[pos + i]) != want[i]) { match = 0; break; }
	}
	if (!match) return;
	pos += (int)sizeof(want);
	qtype = (uint16_t)((rx[pos] << 8) | rx[pos + 1]);
	qclass = (uint16_t)((rx[pos + 2] << 8) | rx[pos + 3]);
	if (qtype != 1 && qtype != 255) return; /* A or ANY */

	memset(tx, 0, sizeof(tx));
	tx[2] = 0x84; /* QR=1, AA=1 */
	tx[7] = 1;    /* ANCOUNT=1 */
	memcpy(tx + 12, want, sizeof(want));
	pos = 12 + (int)sizeof(want);
	tx[pos++] = 0; tx[pos++] = 1;    /* TYPE = A */
	tx[pos++] = 0x80; tx[pos++] = 1; /* CLASS = IN + cache-flush */
	tx[pos++] = 0; tx[pos++] = 0; tx[pos++] = 0; tx[pos++] = 120; /* TTL 120 s */
	tx[pos++] = 0; tx[pos++] = 4;    /* RDLENGTH = 4 */
	{ uint32_t ip = E171_IP_BE; memcpy(tx + pos, &ip, 4); pos += 4; }

	if (qclass & 0x8000) {
		sendto(mfd, tx, (size_t)pos, 0, (struct sockaddr *)&from, fl);
	}
	memset(&mcast, 0, sizeof(mcast));
	mcast.sin_family = AF_INET;
	mcast.sin_port = htons(5353);
	mcast.sin_addr.s_addr = inet_addr("224.0.0.251");
	sendto(mfd, tx, (size_t)pos, 0, (struct sockaddr *)&mcast, sizeof(mcast));
}

static size_t json_esc(char *dst, size_t cap, const char *src, size_t n)
{
	size_t o = 0, i;
	for (i = 0; i < n && o + 6 < cap; i++) {
		unsigned char c = (unsigned char)src[i];
		if (c == '"' || c == '\\') { dst[o++] = '\\'; dst[o++] = (char)c; }
		else if (c == '\n') { dst[o++] = '\\'; dst[o++] = 'n'; }
		else if (c == '\r') { dst[o++] = '\\'; dst[o++] = 'r'; }
		else if (c == '\t') { dst[o++] = '\\'; dst[o++] = 't'; }
		else if (c < 32) { o += (size_t)snprintf(dst + o, cap - o, "\\u%04x", c); }
		else dst[o++] = (char)c;
	}
	dst[o] = '\0';
	return o;
}

static int url_decode(char *dst, size_t cap, const char *src)
{
	size_t o = 0;
	while (*src && *src != '&' && o + 1 < cap) {
		if (*src == '%' && src[1] && src[2]) {
			char hx[3] = { src[1], src[2], 0 };
			dst[o++] = (char)strtol(hx, NULL, 16);
			src += 3;
		} else if (*src == '+') {
			dst[o++] = ' '; src++;
		} else {
			dst[o++] = *src++;
		}
	}
	dst[o] = '\0';
	return (int)o;
}

static int path_safe(const char *p, int write_mode)
{
	if (!p || p[0] != '/' || strstr(p, "..")) return 0;
	if (write_mode) return strncmp(p, "/tmp/", 5) == 0 && p[5] != '\0';
	return !strcmp(p, "/") || !strncmp(p, "/mnt", 4) || !strncmp(p, "/tmp", 4) ||
	       !strncmp(p, "/runtimes", 9) || !strncmp(p, "/www", 4);
}

static long read_small(const char *path, char *buf, size_t cap)
{
	int fd = open(path, O_RDONLY);
	long n;
	if (fd < 0) { buf[0] = '\0'; return -1; }
	n = read(fd, buf, cap - 1);
	close(fd);
	if (n < 0) n = 0;
	buf[n] = '\0';
	return n;
}

static void trim_at(char *s, int stop_space)
{
	while (*s && *s != '\n' && (!stop_space || *s != ' ')) s++;
	*s = '\0';
}

static void handle_status(int cfd)
{
	struct utsname u;
	char up[64], load[64], mem[512], rxb[32], txb[32], rxp[32], txp[32], body[1536];
	char al[16], up_esc[64], load_esc[64];
	int sd_ok = access("/mnt/bin/busybox", X_OK) == 0 || access("/mnt/bin/sh", X_OK) == 0;
	unsigned long mem_total = 0, mem_free = 0, mem_avail = 0;
	char *p;

	if (!g_keep_sent) { ctl_net("KEEP\n"); g_keep_sent = 1; }
	memset(&u, 0, sizeof(u));
	uname(&u);
	read_small("/proc/uptime", up, sizeof(up));
	read_small("/proc/loadavg", load, sizeof(load));
	read_small("/proc/meminfo", mem, sizeof(mem));
	read_small("/proc/cpu/alignment", al, sizeof(al));
	/* Wait: /proc/cpu/alignment is multi-line; read full buffer to extract User faults */
	{
		char alfull[256];
		read_small("/proc/cpu/alignment", alfull, sizeof(alfull));
		char *uf = strstr(alfull, "User faults:");
		snprintf(al, sizeof(al), "%d", uf ? atoi(uf + 12) : 0);
	}
	read_small("/sys/class/net/usb0/statistics/rx_bytes", rxb, sizeof(rxb));
	read_small("/sys/class/net/usb0/statistics/tx_bytes", txb, sizeof(txb));
	read_small("/sys/class/net/usb0/statistics/rx_packets", rxp, sizeof(rxp));
	read_small("/sys/class/net/usb0/statistics/tx_packets", txp, sizeof(txp));
	if ((p = strstr(mem, "MemTotal:"))) mem_total = strtoul(p + 9, NULL, 10);
	if ((p = strstr(mem, "MemFree:"))) mem_free = strtoul(p + 8, NULL, 10);
	if ((p = strstr(mem, "MemAvailable:"))) mem_avail = strtoul(p + 13, NULL, 10);
	trim_at(up, 1);
	trim_at(load, 0);
	trim_at(rxb, 0);
	trim_at(txb, 0);
	trim_at(rxp, 0);
	trim_at(txp, 0);
	json_esc(up_esc, sizeof(up_esc), up, strlen(up));
	json_esc(load_esc, sizeof(load_esc), load, strlen(load));
	int n = snprintf(body, sizeof(body),
		"{\"kernel\":\"%s\",\"arch\":\"%s\",\"uptime_s\":\"%s\",\"load\":\"%s\","
		"\"mem_total_kb\":%lu,\"mem_free_kb\":%lu,\"mem_avail_kb\":%lu,"
		"\"alignment\":%d,\"sd_ok\":%s,\"usb0\":{\"ip\":\"169.254.7.2\","
		"\"rx_bytes\":%lu,\"tx_bytes\":%lu,\"rx_pkts\":%lu,\"tx_pkts\":%lu}}",
		u.release, u.machine, up_esc, load_esc, mem_total, mem_free, mem_avail,
		atoi(al), sd_ok ? "true" : "false",
		strtoul(rxb, NULL, 10), strtoul(txb, NULL, 10),
		strtoul(rxp, NULL, 10), strtoul(txp, NULL, 10));
	send_resp(cfd, "200 OK", "application/json", body, (size_t)n);
}

static void handle_files(int cfd, const char *query)
{
	char path[256] = "/mnt", full[512], name_e[256];
	static char body[16384];
	DIR *d;
	struct dirent *de;
	struct stat st;
	int pos, first = 1;
	const char *qp = strstr(query, "path=");
	if (qp) url_decode(path, sizeof(path), qp + 5);
	if (!path_safe(path, 0)) {
		send_resp(cfd, "403 Forbidden", "application/json", "{\"error\":\"denied\"}", 18);
		return;
	}
	d = opendir(path);
	if (!d) {
		send_resp(cfd, "404 Not Found", "application/json", "{\"error\":\"not_found\"}", 21);
		return;
	}
	pos = snprintf(body, sizeof(body), "{\"path\":\"%s\",\"entries\":[", path);
	while ((de = readdir(d)) && pos < (int)sizeof(body) - 320) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
		snprintf(full, sizeof(full), "%s/%s", !strcmp(path, "/") ? "" : path, de->d_name);
		if (lstat(full, &st) != 0) memset(&st, 0, sizeof(st));
		json_esc(name_e, sizeof(name_e), de->d_name, strlen(de->d_name));
		pos += snprintf(body + pos, sizeof(body) - pos,
			"%s{\"name\":\"%s\",\"dir\":%s,\"size\":%llu}",
			first ? "" : ",", name_e,
			S_ISDIR(st.st_mode) ? "true" : "false",
			(unsigned long long)st.st_size);
		first = 0;
	}
	closedir(d);
	pos += snprintf(body + pos, sizeof(body) - pos, "]}");
	send_resp(cfd, "200 OK", "application/json", body, (size_t)pos);
}

static void handle_file_get(int cfd, const char *query, const char *override_path, const char *ctype)
{
	char path[256] = "";
	static char buf[OUT_BUF_MAX];
	struct stat st;
	int fd;
	const char *qp;
	if (override_path) {
		strncpy(path, override_path, sizeof(path) - 1);
	} else if ((qp = strstr(query, "path="))) {
		url_decode(path, sizeof(path), qp + 5);
	}
	if (!path_safe(path, 0)) {
		send_resp(cfd, "403 Forbidden", "application/json", "{\"error\":\"denied\"}", 18);
		return;
	}
	fd = open(path, O_RDONLY);
	if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		if (fd >= 0) close(fd);
		send_resp(cfd, "404 Not Found", "application/json", "{\"error\":\"not_found\"}", 21);
		return;
	}
	if (st.st_size > (off_t)sizeof(buf)) {
		char hdr[256];
		ssize_t n;
		int hn = snprintf(hdr, sizeof(hdr),
			"HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\n"
			"Connection: close\r\n\r\n", ctype, (long long)st.st_size);
		if (hn > 0) { n = write(cfd, hdr, (size_t)hn); (void)n; }
		while ((n = read(fd, buf, sizeof(buf))) > 0) {
			ssize_t w = 0;
			while (w < n) {
				ssize_t r = write(cfd, buf + w, (size_t)(n - w));
				if (r <= 0) { close(fd); return; }
				w += r;
			}
		}
		close(fd);
		return;
	}
	ssize_t n = read(fd, buf, sizeof(buf));
	close(fd);
	if (n < 0) n = 0;
	send_resp(cfd, "200 OK", ctype, buf, (size_t)n);
}

static void handle_upload(int cfd, const char *query, const char *body, size_t blen)
{
	char path[256] = "";
	const char *qp = strstr(query, "path=");
	int fd;
	size_t off = 0;
	if (qp) url_decode(path, sizeof(path), qp + 5);
	if (!path_safe(path, 1)) {
		send_resp(cfd, "403 Forbidden", "application/json", "{\"error\":\"only_/tmp_allowed\"}", 29);
		return;
	}
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
	if (fd < 0) {
		send_resp(cfd, "500 Error", "application/json", "{\"error\":\"open_failed\"}", 23);
		return;
	}
	while (off < blen) {
		ssize_t r = write(fd, body + off, blen - off);
		if (r <= 0) break;
		off += (size_t)r;
	}
	close(fd);
	send_resp(cfd, "200 OK", "application/json", "{\"ok\":true}", 11);
}

static int split_argv(char *s, char *argv[], int max_args)
{
	int argc = 0;
	while (*s && argc < max_args - 1) {
		while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
		if (!*s) break;
		argv[argc++] = s;
		while (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') s++;
		if (*s) *s++ = '\0';
	}
	argv[argc] = NULL;
	return argc;
}

static void handle_exec(int cfd, char *cmd)
{
	int pf[2], wstat = 0;
	pid_t pid;
	static char raw[16384], esc[24576], json[25600];
	size_t total = 0;
	int use_direct = 0;
	while (*cmd == ' ' || *cmd == '\t' || *cmd == '\r' || *cmd == '\n') cmd++;
	if (!*cmd) {
		send_resp(cfd, "400 Bad Request", "application/json", "{\"error\":\"empty\"}", 17);
		return;
	}
	if (!strncmp(cmd, "/runtimes/", 10) || !strncmp(cmd, "/bin/", 5) || !strncmp(cmd, "/tmp/", 5))
		use_direct = 1;
	if (!use_direct && access("/mnt/bin/sh", X_OK) != 0) {
		send_resp(cfd, "400 Bad Request", "application/json", "{\"error\":\"no_sd_sh\"}", 20);
		return;
	}
	if (pipe(pf) != 0) {
		send_resp(cfd, "500 Error", "application/json", "{\"error\":\"pipe\"}", 16);
		return;
	}
	pid = fork();
	if (pid == 0) {
		char *envp[] = { "PATH=/bin:/sbin:/runtimes:/mnt/bin:/mnt/sbin", NULL };
		close(pf[0]);
		dup2(pf[1], 1);
		dup2(pf[1], 2);
		close(pf[1]);
		if (use_direct) {
			char *argv[16];
			split_argv(cmd, argv, 16);
			execve(argv[0], argv, envp);
		} else if (chroot("/mnt") == 0 && chdir("/") == 0) {
			char *argv[] = { "/bin/sh", "-c", cmd, NULL };
			execve(argv[0], argv, envp);
		}
		_exit(127);
	}
	close(pf[1]);
	while (total < sizeof(raw) - 1) {
		ssize_t n = read(pf[0], raw + total, sizeof(raw) - 1 - total);
		if (n <= 0) break;
		total += (size_t)n;
	}
	close(pf[0]);
	if (pid > 0) waitpid(pid, &wstat, 0);
	raw[total] = '\0';
	json_esc(esc, sizeof(esc), raw, total);
	int rc = WIFEXITED(wstat) ? WEXITSTATUS(wstat) : -wstat;
	int jn = snprintf(json, sizeof(json), "{\"rc\":%d,\"out\":\"%s\"}", rc, esc);
	send_resp(cfd, "200 OK", "application/json", json, (size_t)jn);
}

static void handle_conn(int cfd)
{
	static char req[REQ_BUF_MAX + 1];
	size_t got = 0, hdr_end = 0, clen = 0;
	char method[16], target[512], path[256], *qmark, *cl, *body;

	while (got < REQ_BUF_MAX) {
		ssize_t n = read(cfd, req + got, REQ_BUF_MAX - got);
		if (n <= 0) break;
		got += (size_t)n;
		req[got] = '\0';
		if (!hdr_end) {
			char *e = strstr(req, "\r\n\r\n");
			if (e) {
				hdr_end = (size_t)(e + 4 - req);
				cl = strcasestr(req, "\r\nContent-Length:");
				if (cl) clen = strtoul(cl + 17, NULL, 10);
				if (hdr_end + clen > REQ_BUF_MAX) break;
			}
		}
		if (hdr_end && got >= hdr_end + clen) break;
	}
	if (!hdr_end) return;
	if (sscanf(req, "%15s %511s", method, target) != 2) return;
	qmark = strchr(target, '?');
	const char *query = qmark ? qmark + 1 : "";
	size_t plen = qmark ? (size_t)(qmark - target) : strlen(target);
	if (plen >= sizeof(path)) plen = sizeof(path) - 1;
	memcpy(path, target, plen); path[plen] = '\0';
	body = req + hdr_end;

	if (!strcmp(method, "GET") && (!strcmp(path, "/") || !strcmp(path, "/index.html"))) {
		if (!g_keep_sent) { ctl_net("KEEP\n"); g_keep_sent = 1; }
		handle_file_get(cfd, "", "/www/index.html", "text/html; charset=utf-8");
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/auth/state")) {
		const char *b = is_authed(req) ? "{\"authed\":true}" : "{\"authed\":false}";
		send_resp(cfd, "200 OK", "application/json", b, strlen(b));
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/login")) {
		char pin[32], xhdr[128], resp[96];
		size_t pi = 0, bi = 0, bl = got - hdr_end;
		time_t now = time(NULL);
		if (now < g_auth_lock_until) {
			send_resp(cfd, "429 Too Many Requests", "application/json", "{\"error\":\"cooldown\"}", 20);
			return;
		}
		while (bi < bl && (body[bi] == ' ' || body[bi] == '\r' || body[bi] == '\n' || body[bi] == '\t')) bi++;
		while (bi < bl && pi + 1 < sizeof(pin) && body[bi] != '\r' && body[bi] != '\n' && body[bi] != ' ')
			pin[pi++] = body[bi++];
		pin[pi] = '\0';
		if (ct_eq(pin, g_pin)) {
			g_auth_fails = 0;
			rand_hex(g_sid, 16);
			snprintf(xhdr, sizeof(xhdr), "Set-Cookie: e171_sid=%s; Path=/; HttpOnly; SameSite=Lax\r\n", g_sid);
			snprintf(resp, sizeof(resp), "{\"ok\":true,\"token\":\"%s\"}", g_sid);
			send_resp_hdr(cfd, "200 OK", "application/json", xhdr, resp, strlen(resp));
		} else {
			g_auth_fails++;
			if (g_auth_fails >= 5) { g_auth_lock_until = now + 15; g_auth_fails = 0; }
			usleep(500000);
			send_resp(cfd, "401 Unauthorized", "application/json", "{\"error\":\"bad_pin\"}", 19);
		}
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/logout")) {
		g_sid[0] = '\0';
		send_resp_hdr(cfd, "200 OK", "application/json",
			      "Set-Cookie: e171_sid=; Path=/; Max-Age=0\r\n", "{\"ok\":true}", 11);
	} else if (!is_authed(req) && !strncmp(path, "/api/", 5)) {
		send_resp(cfd, "401 Unauthorized", "application/json", "{\"error\":\"auth_required\"}", 25);
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/status")) {
		handle_status(cfd);
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/files")) {
		handle_files(cfd, query);
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/file")) {
		handle_file_get(cfd, query, NULL, "application/octet-stream");
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/upload")) {
		handle_upload(cfd, query, body, got - hdr_end);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/exec")) {
		req[got] = '\0';
		handle_exec(cfd, body);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/reboot")) {
		send_resp(cfd, "200 OK", "application/json", "{\"rebooting\":true}", 18);
		shutdown(cfd, SHUT_WR);
		usleep(80000);
		ctl_net("REBOOT\n");
	} else {
		send_resp(cfd, "404 Not Found", "application/json", "{\"error\":\"unknown_route\"}", 25);
	}
}

int main(void)
{
	int sfd, mfd, yes = 1;
	struct sockaddr_in a;
	struct pollfd pfds[2];

	signal(SIGPIPE, SIG_IGN);
	auth_init();
	sfd = socket(AF_INET, SOCK_STREAM, 0);
	if (sfd < 0) return 1;
	setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(80);
	a.sin_addr.s_addr = INADDR_ANY;
	if (bind(sfd, (struct sockaddr *)&a, sizeof(a)) < 0) return 2;
	if (listen(sfd, 8) < 0) return 3;
	mfd = mdns_open();
	for (;;) {
		int nfds = 1;
		pfds[0].fd = sfd; pfds[0].events = POLLIN; pfds[0].revents = 0;
		if (mfd >= 0) {
			pfds[1].fd = mfd; pfds[1].events = POLLIN; pfds[1].revents = 0;
			nfds = 2;
		}
		if (poll(pfds, (nfds_t)nfds, 1000) <= 0) continue;
		if (mfd >= 0 && (pfds[1].revents & POLLIN)) mdns_handle(mfd);
		if (pfds[0].revents & POLLIN) {
			int cfd = accept(sfd, NULL, NULL);
			if (cfd >= 0) {
				struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
				setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
				setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
				handle_conn(cfd);
				close(cfd);
			}
		}
	}
	return 0;
}
