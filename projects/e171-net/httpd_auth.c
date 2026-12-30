// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "httpd_common.h"

#define MAX_SESSIONS   8
#define MAX_FAIL_IPS   8
#define IDLE_TTL_SEC   (24 * 3600)
#define MAX_FAILS      5
#define COOLDOWN_BASE  15

struct sess_ent {
	char tok[33];
	time_t last_seen;
};

struct fail_ent {
	uint32_t ip;
	int fails;
	int level;
	time_t lock_until;
	time_t last_seen;
};

static char g_pin[32];
static struct sess_ent g_sess[MAX_SESSIONS];
static struct fail_ent g_fail[MAX_FAIL_IPS];

void auth_init(void)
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
	const char *ep = getenv("E171_PIN");
	if (ep && ep[0]) { strncpy(g_pin, ep, sizeof(g_pin) - 1); return; }
	unsigned char r[4] = { 0, 0, 0, 0 };
	unsigned int v;
	int fd = open("/dev/urandom", O_RDONLY);
	if (fd >= 0) { ssize_t n = read(fd, r, 4); (void)n; close(fd); }
	memcpy(&v, r, 4);
	snprintf(g_pin, sizeof(g_pin), "%06u", v % 1000000U);
	fd = open("/tmp/e171.pin", O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd >= 0) { ssize_t n = write(fd, g_pin, strlen(g_pin)); (void)n; close(fd); }
}

static int extract_tok(const char *req, char *out, size_t cap)
{
	char val[256], *sc;
	if (hdr_val(req, "Authorization", val, sizeof(val)) && !strncasecmp(val, "Bearer ", 7)) {
		strncpy(out, val + 7, cap - 1);
		out[cap - 1] = '\0';
		return 1;
	}
	if (hdr_val(req, "Cookie", val, sizeof(val))) {
		sc = strstr(val, "e171_sid=");
		if (sc) {
			size_t i = 0;
			sc += 9;
			while (sc[i] && sc[i] != ';' && sc[i] != ' ' && i + 1 < cap) {
				out[i] = sc[i];
				i++;
			}
			out[i] = '\0';
			return i > 0;
		}
	}
	out[0] = '\0';
	return 0;
}

int auth_check_req(const char *req)
{
	char val[256], tok[64];
	time_t now = time(NULL);
	int i;
	if (!g_pin[0]) return 0;
	if (hdr_val(req, "X-E171-Pin", val, sizeof(val)) && ct_eq(val, g_pin))
		return 1;
	if (!extract_tok(req, tok, sizeof(tok))) return 0;
	for (i = 0; i < MAX_SESSIONS; i++) {
		if (!g_sess[i].tok[0]) continue;
		if (now - g_sess[i].last_seen > IDLE_TTL_SEC) {
			g_sess[i].tok[0] = '\0';
			continue;
		}
		if (ct_eq(tok, g_sess[i].tok)) {
			g_sess[i].last_seen = now;
			return 1;
		}
	}
	return 0;
}

static struct fail_ent *fail_slot(uint32_t ip, time_t now)
{
	int i, lru = 0;
	for (i = 0; i < MAX_FAIL_IPS; i++) {
		if (g_fail[i].ip == ip && g_fail[i].last_seen) return &g_fail[i];
		if (g_fail[i].last_seen < g_fail[lru].last_seen) lru = i;
	}
	memset(&g_fail[lru], 0, sizeof(g_fail[lru]));
	g_fail[lru].ip = ip;
	g_fail[lru].last_seen = now;
	return &g_fail[lru];
}

void auth_handle_login(int cfd, uint32_t peer_ip, const char *body, size_t blen)
{
	char pin[32], xhdr[128], resp[96];
	size_t pi = 0, bi = 0;
	time_t now = time(NULL);
	struct fail_ent *fe = fail_slot(peer_ip, now);

	fe->last_seen = now;
	if (now < fe->lock_until) {
		long ra = (long)(fe->lock_until - now);
		snprintf(xhdr, sizeof(xhdr), "Cache-Control: no-store\r\nRetry-After: %ld\r\n", ra > 0 ? ra : 1);
		send_resp_hdr(cfd, "429 Too Many Requests", "application/json", xhdr,
			      "{\"error\":\"cooldown\"}", 20);
		return;
	}
	while (bi < blen && (body[bi] == ' ' || body[bi] == '\r' || body[bi] == '\n' || body[bi] == '\t')) bi++;
	while (bi < blen && pi + 1 < sizeof(pin) && body[bi] != '\r' && body[bi] != '\n' && body[bi] != ' ')
		pin[pi++] = body[bi++];
	pin[pi] = '\0';

	if (ct_eq(pin, g_pin)) {
		int i, slot = 0;
		fe->fails = 0;
		fe->level = 0;
		fe->lock_until = 0;
		for (i = 0; i < MAX_SESSIONS; i++) {
			if (!g_sess[i].tok[0]) { slot = i; break; }
			if (g_sess[i].last_seen < g_sess[slot].last_seen) slot = i;
		}
		rand_hex(g_sess[slot].tok, 16);
		g_sess[slot].last_seen = now;
		snprintf(xhdr, sizeof(xhdr),
			 "Cache-Control: no-store\r\nSet-Cookie: e171_sid=%s; Path=/; HttpOnly; SameSite=Lax\r\n",
			 g_sess[slot].tok);
		snprintf(resp, sizeof(resp), "{\"ok\":true,\"token\":\"%s\"}", g_sess[slot].tok);
		send_resp_hdr(cfd, "200 OK", "application/json", xhdr, resp, strlen(resp));
		return;
	}
	fe->fails++;
	if (fe->fails >= MAX_FAILS) {
		int shift = fe->level < 5 ? fe->level : 5;
		fe->lock_until = now + (COOLDOWN_BASE << shift);
		fe->level++;
		fe->fails = 0;
	}
	usleep(500000);
	send_json(cfd, "401 Unauthorized", "{\"error\":\"bad_pin\"}");
}

void auth_handle_logout(int cfd, const char *req)
{
	char tok[64];
	int i;
	if (extract_tok(req, tok, sizeof(tok))) {
		for (i = 0; i < MAX_SESSIONS; i++) {
			if (g_sess[i].tok[0] && ct_eq(tok, g_sess[i].tok))
				g_sess[i].tok[0] = '\0';
		}
	}
	send_resp_hdr(cfd, "200 OK", "application/json",
		      "Cache-Control: no-store\r\nSet-Cookie: e171_sid=; Path=/; Max-Age=0\r\n",
		      "{\"ok\":true}", 11);
}
