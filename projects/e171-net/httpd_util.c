// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "httpd_common.h"

int g_keep_sent = 0;

void ctl_net(const char *msg)
{
	int fd = open("/dev/e171net", O_WRONLY);
	if (fd >= 0) {
		ssize_t r = write(fd, msg, strlen(msg));
		(void)r;
		close(fd);
	}
}

void send_resp_hdr(int cfd, const char *status, const char *ctype,
		   const char *extra_hdr, const void *body, size_t blen)
{
	char hdr[640];
	int hn = snprintf(hdr, sizeof(hdr),
		"HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
		"%sConnection: close\r\n\r\n",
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

void send_resp(int cfd, const char *status, const char *ctype,
	       const void *body, size_t blen)
{
	send_resp_hdr(cfd, status, ctype, "Cache-Control: no-store\r\n", body, blen);
}

void send_json(int cfd, const char *status, const char *json)
{
	send_resp(cfd, status, "application/json", json, strlen(json));
}

int ct_eq(const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b), i;
	unsigned char diff = (unsigned char)(la != lb);
	size_t n = la < lb ? la : lb;
	for (i = 0; i < n; i++) diff |= (unsigned char)(a[i] ^ b[i]);
	return diff == 0 && la > 0;
}

void rand_hex(char *out, size_t bytes)
{
	static const char hx[] = "0123456789abcdef";
	unsigned char raw[24];
	size_t i;
	int fd = open("/dev/urandom", O_RDONLY);
	memset(raw, 0, sizeof(raw));
	if (bytes > sizeof(raw)) bytes = sizeof(raw);
	if (fd >= 0) { ssize_t r = read(fd, raw, bytes); (void)r; close(fd); }
	else {
		unsigned int s = (unsigned int)time(NULL) ^ (unsigned int)getpid();
		for (i = 0; i < bytes; i++)
			raw[i] = (unsigned char)((s = s * 1103515245U + 12345U) >> 16);
	}
	for (i = 0; i < bytes; i++) {
		out[i * 2] = hx[raw[i] >> 4];
		out[i * 2 + 1] = hx[raw[i] & 0xf];
	}
	out[bytes * 2] = '\0';
}

int hdr_val(const char *req, const char *name, char *out, size_t cap)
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
	memcpy(out, p, n);
	out[n] = '\0';
	return 1;
}

size_t json_esc(char *dst, size_t cap, const char *src, size_t n)
{
	size_t o = 0, i;
	for (i = 0; i < n && o + 7 < cap; i++) {
		unsigned char c = (unsigned char)src[i];
		if (c == '"' || c == '\\') { dst[o++] = '\\'; dst[o++] = (char)c; }
		else if (c == '\n') { dst[o++] = '\\'; dst[o++] = 'n'; }
		else if (c == '\r') { dst[o++] = '\\'; dst[o++] = 'r'; }
		else if (c == '\t') { dst[o++] = '\\'; dst[o++] = 't'; }
		else if (c < 32) o += (size_t)snprintf(dst + o, cap - o, "\\u%04x", c);
		else dst[o++] = (char)c;
	}
	dst[o] = '\0';
	return o;
}

int url_decode(char *dst, size_t cap, const char *src)
{
	size_t o = 0;
	while (*src && *src != '&' && o + 1 < cap) {
		if (*src == '%' && isxdigit((unsigned char)src[1]) && isxdigit((unsigned char)src[2])) {
			char hx[3] = { src[1], src[2], 0 };
			dst[o++] = (char)strtol(hx, NULL, 16);
			src += 3;
		} else if (*src == '+') {
			dst[o++] = ' ';
			src++;
		} else {
			dst[o++] = *src++;
		}
	}
	dst[o] = '\0';
	return (int)o;
}

int query_get(const char *query, const char *key, char *out, size_t cap)
{
	size_t kl = strlen(key);
	const char *p = query;
	while (p && *p) {
		if (!strncmp(p, key, kl) && p[kl] == '=') {
			url_decode(out, cap, p + kl + 1);
			return 1;
		}
		p = strchr(p, '&');
		if (p) p++;
	}
	out[0] = '\0';
	return 0;
}

int path_safe(const char *p, int write_mode)
{
	if (!p || p[0] != '/' || strstr(p, "..")) return 0;
	if (write_mode) return strncmp(p, "/tmp/", 5) == 0 && p[5] != '\0';
	return !strcmp(p, "/") || !strncmp(p, "/mnt", 4) || !strncmp(p, "/tmp", 4) ||
	       !strncmp(p, "/runtimes", 9) || !strncmp(p, "/www", 4);
}

long read_small(const char *path, char *buf, size_t cap)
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

void trim_at(char *s, int stop_space)
{
	while (*s && *s != '\n' && (!stop_space || *s != ' ')) s++;
	*s = '\0';
}

const char *mime_for(const char *path)
{
	const char *e = strrchr(path, '.');
	if (!e) return "application/octet-stream";
	if (!strcasecmp(e, ".html") || !strcasecmp(e, ".htm")) return "text/html; charset=utf-8";
	if (!strcasecmp(e, ".js") || !strcasecmp(e, ".mjs")) return "application/javascript; charset=utf-8";
	if (!strcasecmp(e, ".css")) return "text/css; charset=utf-8";
	if (!strcasecmp(e, ".json")) return "application/json";
	if (!strcasecmp(e, ".txt") || !strcasecmp(e, ".log") || !strcasecmp(e, ".md")) return "text/plain; charset=utf-8";
	if (!strcasecmp(e, ".svg")) return "image/svg+xml";
	if (!strcasecmp(e, ".png")) return "image/png";
	if (!strcasecmp(e, ".jpg") || !strcasecmp(e, ".jpeg")) return "image/jpeg";
	return "application/octet-stream";
}

int json_get_str(const char *json, const char *key, char *out, size_t cap)
{
	char pat[64];
	const char *p;
	size_t o = 0;
	snprintf(pat, sizeof(pat), "\"%s\"", key);
	p = strstr(json, pat);
	if (!p) { out[0] = '\0'; return 0; }
	p += strlen(pat);
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
	if (*p != ':') { out[0] = '\0'; return 0; }
	p++;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
	if (*p != '"') { out[0] = '\0'; return 0; }
	p++;
	while (*p && *p != '"' && o + 1 < cap) {
		if (*p == '\\' && p[1]) {
			p++;
			if (*p == 'n') out[o++] = '\n';
			else if (*p == 'r') out[o++] = '\r';
			else if (*p == 't') out[o++] = '\t';
			else out[o++] = *p;
			p++;
		} else {
			out[o++] = *p++;
		}
	}
	out[o] = '\0';
	return 1;
}
