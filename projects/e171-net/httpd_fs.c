// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "httpd_common.h"

static void stream_fd(int cfd, int fd)
{
	static char buf[16384];
	ssize_t n;
	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		ssize_t off = 0;
		while (off < n) {
			ssize_t w = write(cfd, buf + off, (size_t)(n - off));
			if (w <= 0) return;
			off += w;
		}
	}
}

void fs_serve_static(int cfd, const char *req, const char *disk_path)
{
	char gz_path[512], ae[128], inm[128], etag[64], extra[256];
	struct stat st;
	int use_gz = 0, fd;
	const char *ctype = mime_for(disk_path);

	if (hdr_val(req, "Accept-Encoding", ae, sizeof(ae)) && strcasestr(ae, "gzip")) {
		snprintf(gz_path, sizeof(gz_path), "%s.gz", disk_path);
		if (stat(gz_path, &st) == 0 && S_ISREG(st.st_mode)) use_gz = 1;
	}
	if (!use_gz && (stat(disk_path, &st) != 0 || !S_ISREG(st.st_mode))) {
		send_json(cfd, "404 Not Found", "{\"error\":\"not_found\"}");
		return;
	}
	snprintf(etag, sizeof(etag), "\"%llx-%llx%s\"",
		 (unsigned long long)st.st_size,
		 (unsigned long long)st.st_mtime, use_gz ? "-gz" : "");
	if (hdr_val(req, "If-None-Match", inm, sizeof(inm)) && strstr(inm, etag)) {
		snprintf(extra, sizeof(extra),
			 "HTTP/1.1 304 Not Modified\r\nETag: %s\r\nVary: Accept-Encoding\r\nConnection: close\r\n\r\n",
			 etag);
		{ ssize_t r = write(cfd, extra, strlen(extra)); (void)r; }
		return;
	}
	fd = open(use_gz ? gz_path : disk_path, O_RDONLY);
	if (fd < 0) { send_json(cfd, "404 Not Found", "{\"error\":\"not_found\"}"); return; }
	snprintf(extra, sizeof(extra),
		 "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\n"
		 "ETag: %s\r\nVary: Accept-Encoding\r\n%sConnection: close\r\n\r\n",
		 ctype, (long long)st.st_size, etag,
		 use_gz ? "Content-Encoding: gzip\r\n" : "");
	{ ssize_t r = write(cfd, extra, strlen(extra)); (void)r; }
	stream_fd(cfd, fd);
	close(fd);
}

void fs_handle_files(int cfd, const char *query)
{
	char path[256] = "/mnt", full[512], name_e[256], path_e[320];
	static char body[16384];
	DIR *d;
	struct dirent *de;
	struct stat st;
	int pos, first = 1;

	query_get(query, "path", path, sizeof(path));
	if (!path[0]) strcpy(path, "/mnt");
	if (!path_safe(path, 0)) { send_json(cfd, "403 Forbidden", "{\"error\":\"denied\"}"); return; }
	d = opendir(path);
	if (!d) { send_json(cfd, "404 Not Found", "{\"error\":\"not_found\"}"); return; }
	json_esc(path_e, sizeof(path_e), path, strlen(path));
	pos = snprintf(body, sizeof(body), "{\"path\":\"%s\",\"entries\":[", path_e);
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

void fs_handle_file_get(int cfd, const char *query)
{
	char path[256] = "", hdr[256];
	struct stat st;
	int fd;
	query_get(query, "path", path, sizeof(path));
	if (!path_safe(path, 0)) { send_json(cfd, "403 Forbidden", "{\"error\":\"denied\"}"); return; }
	fd = open(path, O_RDONLY);
	if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		if (fd >= 0) close(fd);
		send_json(cfd, "404 Not Found", "{\"error\":\"not_found\"}");
		return;
	}
	snprintf(hdr, sizeof(hdr),
		 "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\n"
		 "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
		 mime_for(path), (long long)st.st_size);
	{ ssize_t r = write(cfd, hdr, strlen(hdr)); (void)r; }
	stream_fd(cfd, fd);
	close(fd);
}

void fs_handle_upload(int cfd, const char *query, const char *pre,
		      size_t pre_len, size_t clen)
{
	char path[256] = "", part[272], buf[8192], resp[96], evt[320], pe[256];
	int fd;
	size_t rem = clen, written = 0;

	if (clen > UPLOAD_MAX) {
		send_json(cfd, "413 Payload Too Large", "{\"error\":\"too_large\"}");
		return;
	}
	query_get(query, "path", path, sizeof(path));
	if (!path_safe(path, 1) || strlen(path) > 240) {
		send_json(cfd, "403 Forbidden", "{\"error\":\"only_/tmp_allowed\"}");
		return;
	}
	snprintf(part, sizeof(part), "%s.part", path);
	fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		const char *st = (errno == ENOSPC || errno == ENOMEM) ? "503 Service Unavailable" : "500 Error";
		send_resp_hdr(cfd, st, "application/json",
			      "Cache-Control: no-store\r\nRetry-After: 1\r\n", "{\"error\":\"open_failed\"}", 23);
		return;
	}
	if (pre_len > 0) {
		size_t take = pre_len < rem ? pre_len : rem;
		size_t off = 0;
		while (off < take) {
			ssize_t w = write(fd, pre + off, take - off);
			if (w <= 0) { close(fd); unlink(part); goto fail_io; }
			off += (size_t)w;
		}
		written += take; rem -= take;
	}
	while (rem > 0) {
		size_t ask = rem < sizeof(buf) ? rem : sizeof(buf);
		ssize_t n = read(cfd, buf, ask);
		size_t off = 0;
		if (n <= 0) { close(fd); unlink(part); goto fail_io; }
		while (off < (size_t)n) {
			ssize_t w = write(fd, buf + off, (size_t)n - off);
			if (w <= 0) { close(fd); unlink(part); goto fail_io; }
			off += (size_t)w;
		}
		written += (size_t)n; rem -= (size_t)n;
	}
	close(fd);
	if (rename(part, path) != 0) { unlink(part); goto fail_io; }
	json_esc(pe, sizeof(pe), path, strlen(path));
	snprintf(evt, sizeof(evt), "{\"op\":\"upload\",\"path\":\"%s\"}", pe);
	sse_emit("fs.changed", evt);
	snprintf(resp, sizeof(resp), "{\"ok\":true,\"bytes\":%zu}", written);
	send_json(cfd, "200 OK", resp);
	return;
fail_io:
	send_resp_hdr(cfd, "503 Service Unavailable", "application/json",
		      "Cache-Control: no-store\r\nRetry-After: 1\r\n", "{\"error\":\"io_failed\"}", 21);
}

static int rm_tree(const char *p)
{
	struct stat st;
	if (lstat(p, &st) != 0) return -1;
	if (!S_ISDIR(st.st_mode)) return unlink(p);
	DIR *d = opendir(p);
	if (d) {
		struct dirent *de;
		char sub[512];
		while ((de = readdir(d))) {
			if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
			snprintf(sub, sizeof(sub), "%s/%s", p, de->d_name);
			rm_tree(sub);
		}
		closedir(d);
	}
	return rmdir(p);
}

void fs_handle_mkdir(int cfd, const char *body)
{
	char path[256], evt[320], pe[256];
	json_get_str(body, "path", path, sizeof(path));
	if (!path_safe(path, 1)) { send_json(cfd, "403 Forbidden", "{\"error\":\"only_/tmp_allowed\"}"); return; }
	if (mkdir(path, 0755) != 0 && errno != EEXIST) { send_json(cfd, "500 Error", "{\"error\":\"mkdir_failed\"}"); return; }
	json_esc(pe, sizeof(pe), path, strlen(path));
	snprintf(evt, sizeof(evt), "{\"op\":\"mkdir\",\"path\":\"%s\"}", pe);
	sse_emit("fs.changed", evt);
	send_json(cfd, "200 OK", "{\"ok\":true}");
}

void fs_handle_delete(int cfd, const char *body)
{
	char path[256], evt[320], pe[256];
	json_get_str(body, "path", path, sizeof(path));
	if (!path_safe(path, 1)) { send_json(cfd, "403 Forbidden", "{\"error\":\"only_/tmp_allowed\"}"); return; }
	if (rm_tree(path) != 0) { send_json(cfd, "404 Not Found", "{\"error\":\"not_found\"}"); return; }
	json_esc(pe, sizeof(pe), path, strlen(path));
	snprintf(evt, sizeof(evt), "{\"op\":\"delete\",\"path\":\"%s\"}", pe);
	sse_emit("fs.changed", evt);
	send_json(cfd, "200 OK", "{\"ok\":true}");
}

void fs_handle_rename(int cfd, const char *body)
{
	char from[256], to[256], evt[384], fe[160], te[160];
	json_get_str(body, "from", from, sizeof(from));
	json_get_str(body, "to", to, sizeof(to));
	if (!path_safe(from, 1) || !path_safe(to, 1)) {
		send_json(cfd, "403 Forbidden", "{\"error\":\"only_/tmp_allowed\"}"); return;
	}
	if (rename(from, to) != 0) { send_json(cfd, "404 Not Found", "{\"error\":\"rename_failed\"}"); return; }
	json_esc(fe, sizeof(fe), from, strlen(from));
	json_esc(te, sizeof(te), to, strlen(to));
	snprintf(evt, sizeof(evt), "{\"op\":\"rename\",\"from\":\"%s\",\"to\":\"%s\"}", fe, te);
	sse_emit("fs.changed", evt);
	send_json(cfd, "200 OK", "{\"ok\":true}");
}

static int scan_apps_dir(const char *root, char *body, int cap, int pos, int *first, char seen[][64], int *nseen)
{
	DIR *d = opendir(root);
	struct dirent *de;
	char mf[512], jbuf[1024], id[64], entry[128];
	if (!d) return pos;
	while ((de = readdir(d)) && pos < cap - 1100) {
		int i, dup = 0;
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") || strstr(de->d_name, "..")) continue;
		snprintf(mf, sizeof(mf), "%s/%s/manifest.json", root, de->d_name);
		if (read_small(mf, jbuf, sizeof(jbuf)) <= 0) continue;
		if (!json_get_str(jbuf, "id", id, sizeof(id)) || !id[0]) continue;
		if (!json_get_str(jbuf, "entry", entry, sizeof(entry)) || !entry[0]) continue;
		if (strstr(id, "..") || strstr(entry, "..") || strchr(id, '/')) continue;
		for (i = 0; i < *nseen; i++) if (!strcmp(seen[i], id)) { dup = 1; break; }
		if (dup) continue;
		if (*nseen < 24) { strncpy(seen[*nseen], id, 63); seen[*nseen][63] = '\0'; (*nseen)++; }
		pos += snprintf(body + pos, (size_t)(cap - pos), "%s%s", *first ? "" : ",", jbuf);
		*first = 0;
	}
	closedir(d);
	return pos;
}

void fs_handle_apps(int cfd)
{
	static char body[16384];
	char seen[24][64];
	int pos, first = 1, nseen = 0;
	pos = snprintf(body, sizeof(body), "{\"apps\":[");
	pos = scan_apps_dir("/mnt/apps", body, (int)sizeof(body), pos, &first, seen, &nseen);
	pos = scan_apps_dir("/www/apps", body, (int)sizeof(body), pos, &first, seen, &nseen);
	pos += snprintf(body + pos, (size_t)((int)sizeof(body) - pos), "]}");
	send_resp(cfd, "200 OK", "application/json", body, (size_t)pos);
}

static int try_app_root(const char *root, const char *rel, char *rfull, size_t rcap)
{
	char cand[PATH_MAX], rbase[PATH_MAX];
	if (!realpath(root, rbase)) return 0;
	snprintf(cand, sizeof(cand), "%s/%s", root, rel);
	if (!realpath(cand, rfull)) return 0;
	size_t bl = strlen(rbase);
	if (strncmp(rfull, rbase, bl) != 0 || rfull[bl] != '/') return -1;
	(void)rcap;
	return 1;
}

void fs_handle_app_file(int cfd, const char *req, const char *rel)
{
	char rfull[PATH_MAX];
	int r;
	if (!rel || !rel[0] || rel[0] == '/' || strstr(rel, "..")) {
		send_json(cfd, "403 Forbidden", "{\"error\":\"denied\"}"); return;
	}
	r = try_app_root("/mnt/apps", rel, rfull, sizeof(rfull));
	if (r == -1) { send_json(cfd, "403 Forbidden", "{\"error\":\"denied\"}"); return; }
	if (r == 1) { fs_serve_static(cfd, req, rfull); return; }
	r = try_app_root("/www/apps", rel, rfull, sizeof(rfull));
	if (r == -1) { send_json(cfd, "403 Forbidden", "{\"error\":\"denied\"}"); return; }
	if (r == 1) { fs_serve_static(cfd, req, rfull); return; }
	send_json(cfd, "404 Not Found", "{\"error\":\"not_found\"}");
}
