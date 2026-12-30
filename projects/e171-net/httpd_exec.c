// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "httpd_common.h"

#define MAX_JOBS 4
#define JOB_BUF  8192
#define JOB_TO_S 15

struct job_ent {
	int used, done, rc, pfd;
	pid_t pid;
	char id[16];
	time_t start;
	size_t len;
	char out[JOB_BUF];
};

static struct job_ent g_jobs[MAX_JOBS];
static unsigned int g_job_seq = 0;
static int g_sse_fd = -1;
static unsigned int g_sse_seq = 0;
static time_t g_sse_last = 0;

void exec_init(void)
{
	int i;
	for (i = 0; i < MAX_JOBS; i++) g_jobs[i].pfd = -1;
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

static int spawn_cmd(char *cmd, pid_t *pid_out, int *pfd_out)
{
	int pf[2], use_direct = 0;
	pid_t pid;
	while (*cmd == ' ' || *cmd == '\t' || *cmd == '\r' || *cmd == '\n') cmd++;
	if (!*cmd) return -1;
	if (!strncmp(cmd, "/runtimes/", 10) || !strncmp(cmd, "/bin/", 5) || !strncmp(cmd, "/tmp/", 5))
		use_direct = 1;
	if (!use_direct && access("/mnt/bin/sh", X_OK) != 0) return -2;
	if (pipe(pf) != 0) return -3;
	pid = fork();
	if (pid == 0) {
		char *envp[] = { "PATH=/bin:/sbin:/runtimes:/mnt/bin:/mnt/sbin", NULL };
		close(pf[0]); dup2(pf[1], 1); dup2(pf[1], 2); close(pf[1]);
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
	if (pid < 0) { close(pf[0]); return -3; }
	*pid_out = pid; *pfd_out = pf[0];
	return 0;
}

int exec_run_capture(char *cmd, char *raw, size_t cap, int *rc_out)
{
	pid_t pid = -1;
	int pfd = -1, wstat = 0, s = spawn_cmd(cmd, &pid, &pfd);
	size_t total = 0;
	if (s != 0) { raw[0] = '\0'; *rc_out = -1; return s; }
	while (total < cap - 1) {
		ssize_t n = read(pfd, raw + total, cap - 1 - total);
		if (n <= 0) break;
		total += (size_t)n;
	}
	close(pfd);
	waitpid(pid, &wstat, 0);
	raw[total] = '\0';
	*rc_out = WIFEXITED(wstat) ? WEXITSTATUS(wstat) : -wstat;
	return 0;
}

void exec_handle_sync(int cfd, char *cmd)
{
	static char raw[16384], esc[24576], json[25600];
	int rc = 0, s = exec_run_capture(cmd, raw, sizeof(raw), &rc);
	if (s == -1) { send_json(cfd, "400 Bad Request", "{\"error\":\"empty\"}"); return; }
	if (s == -2) { send_json(cfd, "400 Bad Request", "{\"error\":\"no_sd_sh\"}"); return; }
	if (s != 0) { send_json(cfd, "500 Error", "{\"error\":\"spawn\"}"); return; }
	json_esc(esc, sizeof(esc), raw, strlen(raw));
	snprintf(json, sizeof(json), "{\"rc\":%d,\"out\":\"%s\"}", rc, esc);
	send_json(cfd, "200 OK", json);
}

void exec_handle_async(int cfd, char *cmd)
{
	int i, slot = -1, s;
	pid_t pid = -1;
	int pfd = -1;
	char resp[64];
	for (i = 0; i < MAX_JOBS; i++) {
		if (!g_jobs[i].used || g_jobs[i].done) { slot = i; break; }
	}
	if (slot < 0) {
		send_resp_hdr(cfd, "503 Service Unavailable", "application/json",
			      "Cache-Control: no-store\r\nRetry-After: 1\r\n", "{\"error\":\"busy\"}", 16);
		return;
	}
	s = spawn_cmd(cmd, &pid, &pfd);
	if (s == -1) { send_json(cfd, "400 Bad Request", "{\"error\":\"empty\"}"); return; }
	if (s == -2) { send_json(cfd, "400 Bad Request", "{\"error\":\"no_sd_sh\"}"); return; }
	if (s != 0) { send_json(cfd, "500 Error", "{\"error\":\"spawn\"}"); return; }
	fcntl(pfd, F_SETFL, fcntl(pfd, F_GETFL, 0) | O_NONBLOCK);
	memset(&g_jobs[slot], 0, sizeof(g_jobs[slot]));
	g_jobs[slot].used = 1; g_jobs[slot].pfd = pfd; g_jobs[slot].pid = pid;
	g_jobs[slot].start = time(NULL);
	snprintf(g_jobs[slot].id, sizeof(g_jobs[slot].id), "j%u", ++g_job_seq);
	snprintf(resp, sizeof(resp), "{\"job_id\":\"%s\"}", g_jobs[slot].id);
	send_json(cfd, "202 Accepted", resp);
}

void exec_handle_job_get(int cfd, const char *jid)
{
	static char esc[12288], json[13000];
	int i;
	for (i = 0; i < MAX_JOBS; i++) {
		if (g_jobs[i].used && !strcmp(g_jobs[i].id, jid)) {
			json_esc(esc, sizeof(esc), g_jobs[i].out, g_jobs[i].len);
			snprintf(json, sizeof(json),
				 "{\"id\":\"%s\",\"done\":%s,\"rc\":%d,\"out\":\"%s\"}",
				 g_jobs[i].id, g_jobs[i].done ? "true" : "false", g_jobs[i].rc, esc);
			send_json(cfd, "200 OK", json);
			return;
		}
	}
	send_json(cfd, "404 Not Found", "{\"error\":\"not_found\"}");
}

static void finish_job(struct job_ent *j, int timed_out)
{
	int wstat = 0;
	if (j->pfd >= 0) { close(j->pfd); j->pfd = -1; }
	if (timed_out && j->pid > 0) kill(j->pid, SIGKILL);
	if (j->pid > 0) waitpid(j->pid, &wstat, 0);
	j->pid = -1;
	j->done = 1;
	j->rc = timed_out ? -9 : (WIFEXITED(wstat) ? WEXITSTATUS(wstat) : -wstat);
	char evt[64];
	snprintf(evt, sizeof(evt), "{\"id\":\"%s\",\"rc\":%d}", j->id, j->rc);
	sse_emit("exec.done", evt);
}

int exec_fill_pollfds(struct pollfd *pfds, int max_n, int *job_idx)
{
	int i, n = 0;
	time_t now = time(NULL);
	for (i = 0; i < MAX_JOBS && n < max_n; i++) {
		if (!g_jobs[i].used || g_jobs[i].done) continue;
		if (now - g_jobs[i].start > JOB_TO_S) { finish_job(&g_jobs[i], 1); continue; }
		if (g_jobs[i].pfd >= 0) {
			pfds[n].fd = g_jobs[i].pfd; pfds[n].events = POLLIN | POLLHUP; pfds[n].revents = 0;
			job_idx[n++] = i;
		}
	}
	return n;
}

void exec_on_poll(const struct pollfd *pfds, int n, const int *job_idx)
{
	int k;
	for (k = 0; k < n; k++) {
		if (!(pfds[k].revents & (POLLIN | POLLHUP | POLLERR))) continue;
		struct job_ent *j = &g_jobs[job_idx[k]];
		if (j->pfd < 0) continue;
		char tmp[1024];
		ssize_t r = read(j->pfd, tmp, sizeof(tmp));
		if (r > 0) {
			size_t cp = (size_t)r;
			if (j->len + cp >= JOB_BUF) cp = JOB_BUF - 1 - j->len;
			if (cp > 0) { memcpy(j->out + j->len, tmp, cp); j->len += cp; j->out[j->len] = '\0'; }
		} else if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
			finish_job(j, 0);
		}
	}
}

void sse_handle_connect(int cfd)
{
	const char *hdr = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
			  "Cache-Control: no-store\r\nConnection: keep-alive\r\n\r\n";
	if (g_sse_fd >= 0) { close(g_sse_fd); g_sse_fd = -1; } /* last-wins single client */
	if (write(cfd, hdr, strlen(hdr)) <= 0) { close(cfd); return; }
	g_sse_fd = cfd;
	g_sse_last = 0;
	sse_tick();
}

void sse_emit(const char *topic, const char *json_data)
{
	static char frame[2048];
	int n;
	if (g_sse_fd < 0) return;
	n = snprintf(frame, sizeof(frame), "id: %u\nevent: %s\ndata: %s\n\n",
		     ++g_sse_seq, topic, json_data);
	if (n <= 0 || write(g_sse_fd, frame, (size_t)n) <= 0) {
		close(g_sse_fd); g_sse_fd = -1;
	}
}

void sse_tick(void)
{
	time_t now = time(NULL);
	if (g_sse_fd < 0 || now - g_sse_last < 3) return;
	g_sse_last = now;
	char st[1536];
	build_status_json(st, sizeof(st));
	sse_emit("system.status", st);
}
