/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef E171_HTTPD_COMMON_H
#define E171_HTTPD_COMMON_H
#define _GNU_SOURCE
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define REQ_HDR_MAX   8192
#define REQ_BODY_MAX  65536
#define UPLOAD_MAX    (4U * 1024U * 1024U)
#define E171_IP_BE    0x0207fea9U /* 169.254.7.2 */

extern int g_keep_sent;

/* httpd_util.c */
void ctl_net(const char *msg);
void send_resp_hdr(int cfd, const char *status, const char *ctype,
		   const char *extra_hdr, const void *body, size_t blen);
void send_resp(int cfd, const char *status, const char *ctype,
	       const void *body, size_t blen);
void send_json(int cfd, const char *status, const char *json);
int ct_eq(const char *a, const char *b);
void rand_hex(char *out, size_t bytes);
int hdr_val(const char *req, const char *name, char *out, size_t cap);
size_t json_esc(char *dst, size_t cap, const char *src, size_t n);
int url_decode(char *dst, size_t cap, const char *src);
int path_safe(const char *p, int write_mode);
long read_small(const char *path, char *buf, size_t cap);
void trim_at(char *s, int stop_space);
const char *mime_for(const char *path);
int json_get_str(const char *json, const char *key, char *out, size_t cap);
int query_get(const char *query, const char *key, char *out, size_t cap);

/* httpd_auth.c (#39) */
void auth_init(void);
int auth_check_req(const char *req);
void auth_handle_login(int cfd, uint32_t peer_ip, const char *body, size_t blen);
void auth_handle_logout(int cfd, const char *req);

/* httpd_fs.c (#36, #37, #45) */
void fs_serve_static(int cfd, const char *req, const char *disk_path);
void fs_handle_files(int cfd, const char *query);
void fs_handle_file_get(int cfd, const char *query);
void fs_handle_upload(int cfd, const char *query, const char *pre,
		      size_t pre_len, size_t clen);
void fs_handle_mkdir(int cfd, const char *body);
void fs_handle_delete(int cfd, const char *body);
void fs_handle_rename(int cfd, const char *body);
void fs_handle_apps(int cfd);
void fs_handle_app_file(int cfd, const char *req, const char *rel);

/* httpd_diag.c (#38, #44) */
int build_status_json(char *buf, size_t cap);
void diag_handle_status(int cfd);
void diag_handle_diag(int cfd);
void mcp_handle(int cfd, const char *body);

/* httpd_exec.c (#40) */
void exec_init(void);
void exec_handle_sync(int cfd, char *cmd);
int exec_run_capture(char *cmd, char *raw, size_t cap, int *rc_out);
void exec_handle_async(int cfd, char *cmd);
void exec_handle_job_get(int cfd, const char *jid);
int exec_fill_pollfds(struct pollfd *pfds, int max_n, int *job_idx);
void exec_on_poll(const struct pollfd *pfds, int n, const int *job_idx);
void sse_handle_connect(int cfd);
void sse_emit(const char *topic, const char *json_data);
void sse_tick(void);

#endif
