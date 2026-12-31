// SPDX-License-Identifier: GPL-2.0-only
/*
 * e171-httpd v3: modular single-process HTTP/1.1 + mDNS + SSE + async exec
 * server for Huawei E171 (MSM6290, Linux 6.1.119-e171-net, RAM-only ADR-001).
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "httpd_common.h"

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
	a.sin_family = AF_INET; a.sin_port = htons(5353); a.sin_addr.s_addr = INADDR_ANY;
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
	static const uint8_t want[] = { 4,'e','1','7','1',5,'l','o','c','a','l',0 };
	size_t i; int pos = 12;
	if (n < 12 + (ssize_t)sizeof(want) + 4 || (rx[2] & 0x80)) return;
	if (((rx[4] << 8) | rx[5]) < 1) return;
	for (i = 0; i < sizeof(want); i++)
		if (tolower(rx[pos + i]) != want[i]) return;
	pos += (int)sizeof(want);
	uint16_t qt = (uint16_t)((rx[pos] << 8) | rx[pos + 1]);
	uint16_t qc = (uint16_t)((rx[pos + 2] << 8) | rx[pos + 3]);
	if (qt != 1 && qt != 255) return;
	memset(tx, 0, sizeof(tx));
	tx[2] = 0x84; tx[7] = 1;
	memcpy(tx + 12, want, sizeof(want));
	pos = 12 + (int)sizeof(want);
	tx[pos++] = 0; tx[pos++] = 1; tx[pos++] = 0x80; tx[pos++] = 1;
	tx[pos++] = 0; tx[pos++] = 0; tx[pos++] = 0; tx[pos++] = 120;
	tx[pos++] = 0; tx[pos++] = 4;
	uint32_t ip = E171_IP_BE; memcpy(tx + pos, &ip, 4); pos += 4;
	if (qc & 0x8000) sendto(mfd, tx, (size_t)pos, 0, (struct sockaddr *)&from, fl);
	memset(&mcast, 0, sizeof(mcast));
	mcast.sin_family = AF_INET; mcast.sin_port = htons(5353);
	mcast.sin_addr.s_addr = inet_addr("224.0.0.251");
	sendto(mfd, tx, (size_t)pos, 0, (struct sockaddr *)&mcast, sizeof(mcast));
}

static int handle_conn_hdr(int cfd, uint32_t peer_ip, char *req, size_t got, size_t hdr_end)
{
	size_t clen = 0;
	char method[16], target[512], path[256], query[256], *qmark, *cl, *body;

	if (sscanf(req, "%15s %511s", method, target) != 2) return 0;
	cl = strcasestr(req, "\r\nContent-Length:");
	if (cl) clen = strtoul(cl + 17, NULL, 10);
	qmark = strchr(target, '?');
	size_t plen = qmark ? (size_t)(qmark - target) : strlen(target);
	if (plen >= sizeof(path)) plen = sizeof(path) - 1;
	memcpy(path, target, plen); path[plen] = '\0';
	strncpy(query, qmark ? qmark + 1 : "", sizeof(query) - 1);
	query[sizeof(query) - 1] = '\0';
	body = req + hdr_end;

	if (!strcmp(method, "POST") && !strcmp(path, "/api/upload")) {
		if (!auth_check_req(req)) { send_json(cfd, "401 Unauthorized", "{\"error\":\"auth_required\"}"); return 0; }
		fs_handle_upload(cfd, query, body, got - hdr_end, clen);
		return 0;
	}
	if (hdr_end + clen > REQ_BODY_MAX) {
		send_json(cfd, "413 Payload Too Large", "{\"error\":\"body_too_large\"}");
		return 0;
	}
	while (got < hdr_end + clen) {
		ssize_t n = read(cfd, req + got, hdr_end + clen - got);
		if (n <= 0) break;
		got += (size_t)n;
	}
	req[got] = '\0';
	size_t blen = got > hdr_end ? got - hdr_end : 0;

	if (!strcmp(method, "GET") && (!strcmp(path, "/") || !strcmp(path, "/index.html"))) {
		if (!g_keep_sent) { ctl_net("KEEP\n"); g_keep_sent = 1; }
		fs_serve_static(cfd, req, "/www/index.html");
	} else if (!strcmp(method, "GET") && (!strcmp(path, "/style.css") || !strcmp(path, "/boot-fetch.js") ||
		   !strcmp(path, "/wm.js") || !strcmp(path, "/app.js"))) {
		char dp[272]; snprintf(dp, sizeof(dp), "/www%s", path);
		fs_serve_static(cfd, req, dp);
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/auth/state")) {
		send_json(cfd, "200 OK", auth_check_req(req) ? "{\"authed\":true}" : "{\"authed\":false}");
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/login")) {
		auth_handle_login(cfd, peer_ip, body, blen);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/logout")) {
		auth_handle_logout(cfd, req);
	} else if (!auth_check_req(req) && (!strncmp(path, "/api/", 5) || !strncmp(path, "/apps/", 6))) {
		send_json(cfd, "401 Unauthorized", "{\"error\":\"auth_required\"}");
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/status")) {
		diag_handle_status(cfd);
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/diag")) {
		diag_handle_diag(cfd);
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/events")) {
		sse_handle_connect(cfd); return 1;
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/apps")) {
		fs_handle_apps(cfd);
	} else if (!strcmp(method, "GET") && !strncmp(path, "/apps/", 6)) {
		fs_handle_app_file(cfd, req, path + 6);
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/files")) {
		fs_handle_files(cfd, query);
	} else if (!strcmp(method, "GET") && !strcmp(path, "/api/file")) {
		fs_handle_file_get(cfd, query);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/fs/mkdir")) {
		fs_handle_mkdir(cfd, body);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/fs/delete")) {
		fs_handle_delete(cfd, body);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/fs/rename")) {
		fs_handle_rename(cfd, body);
	} else if (!strcmp(method, "GET") && !strncmp(path, "/api/exec/", 10)) {
		exec_handle_job_get(cfd, path + 10);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/exec")) {
		char async[8];
		if (query_get(query, "async", async, sizeof(async)) && async[0] == '1')
			exec_handle_async(cfd, body);
		else
			exec_handle_sync(cfd, body);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/mcp")) {
		mcp_handle(cfd, body);
	} else if (!strcmp(method, "POST") && !strcmp(path, "/api/reboot")) {
		send_json(cfd, "200 OK", "{\"rebooting\":true}");
		shutdown(cfd, SHUT_WR); usleep(80000); ctl_net("REBOOT\n");
	} else {
		send_json(cfd, "404 Not Found", "{\"error\":\"unknown_route\"}");
	}
	return 0;
}

#define MAX_PEND 8
struct pend_ent { int fd; uint32_t ip; time_t ts; };
static struct pend_ent g_pend[MAX_PEND];

static void pend_add(int fd, uint32_t ip)
{
	int i, old = 0;
	time_t now = time(NULL);
	for (i = 0; i < MAX_PEND; i++) {
		if (g_pend[i].fd < 0) { old = i; break; }
		if (g_pend[i].ts < g_pend[old].ts) old = i;
	}
	if (g_pend[old].fd >= 0) close(g_pend[old].fd);
	g_pend[old].fd = fd; g_pend[old].ip = ip; g_pend[old].ts = now;
}

static void pend_serve(int i)
{
	static char req[REQ_BODY_MAX + 1];
	int cfd = g_pend[i].fd;
	uint32_t ip = g_pend[i].ip;
	size_t got = 0, hdr_end = 0;
	g_pend[i].fd = -1;
	struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
	setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	while (got < REQ_HDR_MAX) {
		ssize_t n = read(cfd, req + got, REQ_HDR_MAX - got);
		if (n <= 0) break;
		got += (size_t)n;
		req[got] = '\0';
		char *e = strstr(req, "\r\n\r\n");
		if (e) { hdr_end = (size_t)(e + 4 - req); break; }
	}
	if (!hdr_end || !handle_conn_hdr(cfd, ip, req, got, hdr_end)) close(cfd);
}

int main(void)
{
	int sfd, mfd, yes = 1, i;
	struct sockaddr_in a;
	struct pollfd pfds[2 + 4 + MAX_PEND];
	int job_idx[4], pend_idx[MAX_PEND];

	signal(SIGPIPE, SIG_IGN);
	for (i = 0; i < MAX_PEND; i++) g_pend[i].fd = -1;
	auth_init();
	exec_init();
	sfd = socket(AF_INET, SOCK_STREAM, 0);
	if (sfd < 0) return 1;
	setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET; a.sin_port = htons(80); a.sin_addr.s_addr = INADDR_ANY;
	if (bind(sfd, (struct sockaddr *)&a, sizeof(a)) < 0) return 2;
	if (listen(sfd, 16) < 0) return 3;
	mfd = mdns_open();

	for (;;) {
		int nfds = 0, jbase, jn, pbase, pn = 0, i_m = -1;
		time_t now = time(NULL);
		pfds[nfds].fd = sfd; pfds[nfds].events = POLLIN; pfds[nfds].revents = 0; nfds++;
		if (mfd >= 0) {
			i_m = nfds;
			pfds[nfds].fd = mfd; pfds[nfds].events = POLLIN; pfds[nfds].revents = 0; nfds++;
		}
		jbase = nfds;
		jn = exec_fill_pollfds(&pfds[jbase], 4, job_idx);
		nfds += jn;
		pbase = nfds;
		for (i = 0; i < MAX_PEND; i++) {
			if (g_pend[i].fd < 0) continue;
			if (now - g_pend[i].ts > 10) { close(g_pend[i].fd); g_pend[i].fd = -1; continue; }
			pfds[nfds].fd = g_pend[i].fd; pfds[nfds].events = POLLIN; pfds[nfds].revents = 0;
			pend_idx[pn++] = i; nfds++;
		}

		int pr = poll(pfds, (nfds_t)nfds, 1000);
		sse_tick();
		if (pr <= 0) continue;
		if (jn > 0) exec_on_poll(&pfds[jbase], jn, job_idx);
		if (i_m >= 0 && (pfds[i_m].revents & POLLIN)) mdns_handle(mfd);
		for (i = 0; i < pn; i++) {
			if (pfds[pbase + i].revents & (POLLIN | POLLHUP | POLLERR))
				pend_serve(pend_idx[i]);
		}
		if (pfds[0].revents & POLLIN) {
			struct sockaddr_in pa;
			socklen_t pl = sizeof(pa);
			int cfd = accept(sfd, (struct sockaddr *)&pa, &pl);
			if (cfd >= 0) pend_add(cfd, pa.sin_addr.s_addr);
		}
	}
	return 0;
}
