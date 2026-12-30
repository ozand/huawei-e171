// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <unistd.h>
#include "httpd_common.h"

static unsigned long long g_prev_tot = 0, g_prev_idle = 0;
static unsigned long g_prev_rx = 0, g_prev_tx = 0;
static struct timeval g_prev_tv = { 0, 0 };

int build_status_json(char *buf, size_t cap)
{
	struct utsname u;
	char up[64], load[64], mem[512], rxb[32], txb[32], rxp[32], txp[32];
	char alfull[256], up_e[64], load_e[64];
	int sd_ok = access("/mnt/bin/busybox", X_OK) == 0 || access("/mnt/bin/sh", X_OK) == 0;
	unsigned long mem_total = 0, mem_free = 0, mem_avail = 0;
	char *p, *uf;

	memset(&u, 0, sizeof(u));
	uname(&u);
	read_small("/proc/uptime", up, sizeof(up));
	read_small("/proc/loadavg", load, sizeof(load));
	read_small("/proc/meminfo", mem, sizeof(mem));
	read_small("/proc/cpu/alignment", alfull, sizeof(alfull));
	uf = strstr(alfull, "User faults:");
	read_small("/sys/class/net/usb0/statistics/rx_bytes", rxb, sizeof(rxb));
	read_small("/sys/class/net/usb0/statistics/tx_bytes", txb, sizeof(txb));
	read_small("/sys/class/net/usb0/statistics/rx_packets", rxp, sizeof(rxp));
	read_small("/sys/class/net/usb0/statistics/tx_packets", txp, sizeof(txp));
	if ((p = strstr(mem, "MemTotal:"))) mem_total = strtoul(p + 9, NULL, 10);
	if ((p = strstr(mem, "MemFree:"))) mem_free = strtoul(p + 8, NULL, 10);
	if ((p = strstr(mem, "MemAvailable:"))) mem_avail = strtoul(p + 13, NULL, 10);
	trim_at(up, 1); trim_at(load, 0);
	trim_at(rxb, 0); trim_at(txb, 0); trim_at(rxp, 0); trim_at(txp, 0);
	json_esc(up_e, sizeof(up_e), up, strlen(up));
	json_esc(load_e, sizeof(load_e), load, strlen(load));
	return snprintf(buf, cap,
		"{\"kernel\":\"%s\",\"arch\":\"%s\",\"uptime_s\":\"%s\",\"load\":\"%s\","
		"\"mem_total_kb\":%lu,\"mem_free_kb\":%lu,\"mem_avail_kb\":%lu,"
		"\"alignment\":%d,\"sd_ok\":%s,\"usb0\":{\"ip\":\"169.254.7.2\","
		"\"rx_bytes\":%lu,\"tx_bytes\":%lu,\"rx_pkts\":%lu,\"tx_pkts\":%lu}}",
		u.release, u.machine, up_e, load_e, mem_total, mem_free, mem_avail,
		uf ? atoi(uf + 12) : 0, sd_ok ? "true" : "false",
		strtoul(rxb, NULL, 10), strtoul(txb, NULL, 10),
		strtoul(rxp, NULL, 10), strtoul(txp, NULL, 10));
}

void diag_handle_status(int cfd)
{
	char body[1536];
	int n;
	if (!g_keep_sent) { ctl_net("KEEP\n"); g_keep_sent = 1; }
	n = build_status_json(body, sizeof(body));
	send_resp(cfd, "200 OK", "application/json", body, (size_t)n);
}

static double sample_cpu_pct(void)
{
	char line[256];
	unsigned long long u=0, n=0, s=0, idle=0, io=0, irq=0, si=0, st=0;
	if (read_small("/proc/stat", line, sizeof(line)) <= 0) return 0.0;
	if (sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
		   &u, &n, &s, &idle, &io, &irq, &si, &st) < 4) return 0.0;
	unsigned long long idl = idle + io;
	unsigned long long tot = u + n + s + idl + irq + si + st;
	double pct = 0.0;
	if (g_prev_tot > 0 && tot > g_prev_tot) {
		unsigned long long dt = tot - g_prev_tot;
		unsigned long long di = idl >= g_prev_idle ? idl - g_prev_idle : 0;
		pct = 100.0 * (double)(dt - (di > dt ? dt : di)) / (double)dt;
	}
	g_prev_tot = tot; g_prev_idle = idl;
	return pct;
}

static void collect_procs(char *out, size_t cap)
{
	DIR *d = opendir("/proc");
	struct dirent *de;
	size_t pos = 0;
	int first = 1, count = 0;
	pos += (size_t)snprintf(out, cap, "[");
	if (d) {
		while ((de = readdir(d)) && count < 12 && pos + 80 < cap) {
			if (!isdigit((unsigned char)de->d_name[0])) continue;
			char pcomm[280], pstatm[280], comm[32], ce[48];
			unsigned long rss_pg = 0, dummy = 0;
			snprintf(pcomm, sizeof(pcomm), "/proc/%s/comm", de->d_name);
			snprintf(pstatm, sizeof(pstatm), "/proc/%s/statm", de->d_name);
			if (read_small(pcomm, comm, sizeof(comm)) <= 0) continue;
			trim_at(comm, 0);
			if (read_small(pstatm, pcomm, sizeof(pcomm)) > 0)
				sscanf(pcomm, "%lu %lu", &dummy, &rss_pg);
			json_esc(ce, sizeof(ce), comm, strlen(comm));
			pos += (size_t)snprintf(out + pos, cap - pos,
				"%s{\"pid\":%s,\"comm\":\"%s\",\"rss_kb\":%lu}",
				first ? "" : ",", de->d_name, ce, rss_pg * 4UL);
			first = 0; count++;
		}
		closedir(d);
	}
	snprintf(out + pos, cap - pos, "]");
}

void diag_handle_diag(int cfd)
{
	char rxb[32], txb[32], mtu[16], lograw[4096], loge[6144], procs[1024];
	static char body[8192];
	unsigned long rx, tx, rx_bps = 0, tx_bps = 0;
	struct timeval tv;
	double cpu = sample_cpu_pct();

	gettimeofday(&tv, NULL);
	read_small("/sys/class/net/usb0/statistics/rx_bytes", rxb, sizeof(rxb));
	read_small("/sys/class/net/usb0/statistics/tx_bytes", txb, sizeof(txb));
	read_small("/sys/class/net/usb0/mtu", mtu, sizeof(mtu));
	rx = strtoul(rxb, NULL, 10); tx = strtoul(txb, NULL, 10);
	trim_at(mtu, 0);
	if (g_prev_tv.tv_sec > 0) {
		double dt = (double)(tv.tv_sec - g_prev_tv.tv_sec) +
			    (double)(tv.tv_usec - g_prev_tv.tv_usec) / 1e6;
		if (dt >= 0.05) {
			rx_bps = rx >= g_prev_rx ? (unsigned long)((double)(rx - g_prev_rx) / dt) : 0;
			tx_bps = tx >= g_prev_tx ? (unsigned long)((double)(tx - g_prev_tx) / dt) : 0;
		}
	}
	g_prev_rx = rx; g_prev_tx = tx; g_prev_tv = tv;

	collect_procs(procs, sizeof(procs));
	{
		int fd = open("/dev/e171log", O_RDONLY | O_NONBLOCK);
		ssize_t n = 0;
		lograw[0] = '\0';
		if (fd >= 0) {
			n = read(fd, lograw, sizeof(lograw) - 1);
			if (n < 0) n = 0;
			close(fd);
		}
		lograw[n] = '\0';
		json_esc(loge, sizeof(loge), lograw, (size_t)n);
	}
	int n = snprintf(body, sizeof(body),
		"{\"cpu_pct\":%.1f,\"usb_speed\":\"12/480 Mbit/s (CDC NCM)\",\"usb_driver\":\"cdc_ncm\","
		"\"mtu\":%d,\"usb0\":{\"ip\":\"169.254.7.2\",\"rx_bytes\":%lu,\"tx_bytes\":%lu,"
		"\"rx_bps\":%lu,\"tx_bps\":%lu},\"procs\":%s,\"log_tail\":\"%s\"}",
		cpu, atoi(mtu) > 0 ? atoi(mtu) : 1500, rx, tx, rx_bps, tx_bps, procs, loge);
	send_resp(cfd, "200 OK", "application/json", body, (size_t)n);
}

void mcp_handle(int cfd, const char *body)
{
	char meth[64], name[64];
	static char out[16384], esc[12288], raw[8192];
	if (!json_get_str(body, "method", meth, sizeof(meth))) {
		send_json(cfd, "200 OK", "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"parse error\"}}");
		return;
	}
	if (!strcmp(meth, "tools/list")) {
		send_json(cfd, "200 OK",
			"{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"tools\":["
			"{\"name\":\"status\"},{\"name\":\"diag\"},"
			"{\"name\":\"kissfft_q15\"},{\"name\":\"rust_probe_info\"}]}}");
		return;
	}
	if (!strcmp(meth, "tools/call")) {
		int rc = 0, n;
		json_get_str(body, "name", name, sizeof(name));
		if (!strcmp(name, "status") || !strcmp(name, "diag")) {
			n = build_status_json(raw, sizeof(raw));
			snprintf(out, sizeof(out), "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":%.*s}", n, raw);
			send_json(cfd, "200 OK", out);
			return;
		}
		if (!strcmp(name, "kissfft_q15") || !strcmp(name, "rust_probe_info")) {
			char cmd[64];
			strcpy(cmd, !strcmp(name, "kissfft_q15") ? "/runtimes/kissfft-q15" : "/runtimes/e171-rust-probe info");
			exec_run_capture(cmd, raw, sizeof(raw), &rc);
			json_esc(esc, sizeof(esc), raw, strlen(raw));
			snprintf(out, sizeof(out), "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"rc\":%d,\"out\":\"%s\"}}", rc, esc);
			send_json(cfd, "200 OK", out);
			return;
		}
		send_json(cfd, "200 OK", "{\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{\"code\":-32601,\"message\":\"unknown tool\"}}");
		return;
	}
	send_json(cfd, "200 OK", "{\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{\"code\":-32601,\"message\":\"method not found\"}}");
}
