// SPDX-License-Identifier: GPL-2.0-only
/* Unified E171 runtime PID 1 launcher (#21):
 * mounts /dev, /proc, /sys, /tmp (tmpfs) + optional /mnt (microSD ext3 ro,noload).
 * Serves INFO, LIST, PUT:/tmp/<p>\n<raw>, PUT64:/tmp/<p>\n<b64>,
 * RUN:<cmd>, and SH:<cmd> (chroot /mnt BusyBox) over /dev/e171cmd. */
#define SYS_EXIT	1
#define SYS_READ	3
#define SYS_WRITE	4
#define SYS_OPEN	5
#define SYS_CLOSE	6
#define SYS_EXECVE	11
#define SYS_CHDIR	12
#define SYS_MOUNT	21
#define SYS_MKDIR	39
#define SYS_PIPE	42
#define SYS_CHROOT	61
#define SYS_DUP2	63
#define SYS_WAIT4	114
#define SYS_CLONE	120
#define SYS_GETDENTS64	217
#define SYS_CLOCK_NANOSLEEP_TIME64 407

#define SIGCHLD		17
#define CLOCK_MONOTONIC	1
#define O_RDONLY	0
#define O_WRONLY	1
#define O_RDWR		2
#define O_CREAT		0x40
#define O_TRUNC		0x200
#define MS_RDONLY	1

struct ts64 { long long sec; long long nsec; };
struct dirent64 {
	unsigned long long d_ino;
	long long d_off;
	unsigned short d_reclen;
	unsigned char d_type;
	char d_name[];
};
static char g_cmd[66000], g_out[16384], g_b64[49152];

static long sc3(long nr, long a, long b, long c)
{
	register long r7 __asm__("r7") = nr;
	register long r0 __asm__("r0") = a;
	register long r1 __asm__("r1") = b;
	register long r2 __asm__("r2") = c;
	__asm__ volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
	return r0;
}

static long sc5(long nr, long a, long b, long c, long d, long e)
{
	register long r7 __asm__("r7") = nr;
	register long r0 __asm__("r0") = a;
	register long r1 __asm__("r1") = b;
	register long r2 __asm__("r2") = c;
	register long r3 __asm__("r3") = d;
	register long r4 __asm__("r4") = e;
	__asm__ volatile("svc 0" : "+r"(r0)
			 : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4) : "memory");
	return r0;
}

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static int starts_with(const char *s, const char *p)
{
	while (*p) { if (*s++ != *p++) return 0; }
	return 1;
}
static int has_dotdot(const char *s)
{
	while (s[0] && s[1]) {
		if (s[0] == '.' && s[1] == '.') return 1;
		s++;
	}
	return 0;
}
static void wr_s(int fd, const char *s) { if (fd >= 0) sc3(SYS_WRITE, fd, (long)s, slen(s)); }
static void wr_hex(int fd, unsigned long v)
{
	static const char hx[] = "0123456789abcdef";
	char b[12]; int i;
	b[0] = '0'; b[1] = 'x';
	for (i = 0; i < 8; i++) b[2 + i] = hx[(v >> ((7 - i) * 4)) & 0xf];
	sc3(SYS_WRITE, fd, (long)b, 10);
}
static long wr_all(int fd, const char *buf, long len)
{
	long off = 0;
	while (off < len) {
		long n = sc3(SYS_WRITE, fd, (long)(buf + off), len - off);
		if (n <= 0) return -1;
		off += n;
	}
	return off;
}

static int b64_val(unsigned char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+') return 62;
	if (c == '/') return 63;
	return -1;
}

static long b64_decode(const char *in, long in_len, char *out, long out_max)
{
	long i = 0, o = 0;
	int q[4], qn = 0, pad = 0;
	while (i < in_len) {
		unsigned char c = (unsigned char)in[i++];
		int v;
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
		if (c == '=') { q[qn++] = 0; pad++; }
		else {
			v = b64_val(c);
			if (v < 0) return -1;
			q[qn++] = v;
		}
		if (qn == 4) {
			if (o + 3 - pad > out_max) return -2;
			out[o++] = (char)((q[0] << 2) | (q[1] >> 4));
			if (pad < 2) out[o++] = (char)(((q[1] & 15) << 4) | (q[2] >> 2));
			if (pad < 1) out[o++] = (char)(((q[2] & 3) << 6) | q[3]);
			qn = 0; pad = 0;
		}
	}
	return qn ? -1 : o;
}

static long out_append(long pos, const char *s, long n)
{
	long avail = (long)sizeof(g_out) - 1 - pos;
	if (n > avail) n = avail;
	for (long i = 0; i < n; i++) g_out[pos + i] = s[i];
	return pos + n;
}
static long out_str(long pos, const char *s) { return out_append(pos, s, (long)slen(s)); }
static long out_file(long pos, const char *path)
{
	int fd = (int)sc3(SYS_OPEN, (long)path, O_RDONLY, 0);
	long n;
	if (fd < 0) return pos;
	while (pos < (long)sizeof(g_out) - 1) {
		n = sc3(SYS_READ, fd, (long)(g_out + pos), sizeof(g_out) - 1 - pos);
		if (n <= 0) break;
		pos += n;
	}
	sc3(SYS_CLOSE, fd, 0, 0);
	return pos;
}
static long out_dir(long pos, const char *label, const char *dir)
{
	char dbuf[1024];
	int fd = (int)sc3(SYS_OPEN, (long)dir, O_RDONLY, 0);
	long n, off;
	pos = out_str(pos, label); pos = out_str(pos, ":\n");
	if (fd < 0) return out_str(pos, "  (absent)\n");
	while ((n = sc3(SYS_GETDENTS64, fd, (long)dbuf, sizeof(dbuf))) > 0) {
		for (off = 0; off < n; ) {
			struct dirent64 *d = (struct dirent64 *)(dbuf + off);
			if (d->d_name[0] != '.') {
				pos = out_str(pos, "  "); pos = out_str(pos, d->d_name); pos = out_str(pos, "\n");
			}
			off += d->d_reclen;
		}
	}
	sc3(SYS_CLOSE, fd, 0, 0);
	return pos;
}

static void run_child(int cfd, char *const argv[], char *const envp[],
		      int do_chroot, const char *in_data, long in_len)
{
	int pf[2], pin[2] = { -1, -1 }, wstat = 0;
	long pid, n, total = 0;
	if (sc3(SYS_PIPE, (long)pf, 0, 0) != 0) { wr_s(cfd, "ERR_PIPE\r\n"); return; }
	if (in_data && sc3(SYS_PIPE, (long)pin, 0, 0) != 0) {
		sc3(SYS_CLOSE, pf[0], 0, 0); sc3(SYS_CLOSE, pf[1], 0, 0);
		wr_s(cfd, "ERR_PIPE\r\n"); return;
	}
	pid = sc5(SYS_CLONE, SIGCHLD, 0, 0, 0, 0);
	if (pid == 0) {
		if (in_data) {
			sc3(SYS_CLOSE, pin[1], 0, 0);
			sc3(SYS_DUP2, pin[0], 0, 0);
			sc3(SYS_CLOSE, pin[0], 0, 0);
		}
		sc3(SYS_CLOSE, pf[0], 0, 0);
		sc3(SYS_DUP2, pf[1], 1, 0);
		sc3(SYS_DUP2, pf[1], 2, 0);
		sc3(SYS_CLOSE, pf[1], 0, 0);
		if (do_chroot) {
			if (sc3(SYS_CHROOT, (long)"/mnt", 0, 0) != 0) sc3(SYS_EXIT, 120, 0, 0);
			sc3(SYS_CHDIR, (long)"/", 0, 0);
		}
		sc3(SYS_EXECVE, (long)argv[0], (long)argv, (long)envp);
		sc3(SYS_EXIT, 127, 0, 0);
	}
	if (in_data) {
		sc3(SYS_CLOSE, pin[0], 0, 0);
		wr_all(pin[1], in_data, in_len);
		sc3(SYS_CLOSE, pin[1], 0, 0);
	}
	sc3(SYS_CLOSE, pf[1], 0, 0);
	while (total < (long)sizeof(g_out) - 1) {
		n = sc3(SYS_READ, pf[0], (long)(g_out + total), sizeof(g_out) - 1 - total);
		if (n <= 0) break;
		total += n;
	}
	sc3(SYS_CLOSE, pf[0], 0, 0);
	if (pid > 0) sc5(SYS_WAIT4, pid, (long)&wstat, 0, 0, 0);
	if (total == 0) {
		wr_s(cfd, "OK_EMPTY wstat=");
		wr_hex(cfd, (unsigned long)wstat);
		wr_s(cfd, "\r\n");
	} else {
		wr_all(cfd, g_out, total);
		if (wstat != 0) {
			wr_s(cfd, "\n[EXIT wstat=");
			wr_hex(cfd, (unsigned long)wstat);
			wr_s(cfd, "]\n");
		}
	}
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
	argv[argc] = 0;
	return argc;
}

static void handle_put(int cfd, char *cmd, long clen, int is64)
{
	char *path = cmd + (is64 ? 6 : 4);
	char *nl = path, *body;
	long blen, wlen;
	int fd;
	while ((nl - cmd) < clen && *nl != '\n') nl++;
	if ((nl - cmd) >= clen) { wr_s(cfd, "ERR_PUT_FMT\r\n"); return; }
	*nl = '\0'; body = nl + 1; blen = clen - (body - cmd);
	if ((!starts_with(path, "/tmp/") && !starts_with(path, "/runtimes/jvm-lib/")) ||
	    has_dotdot(path) || !path[5]) {
		wr_s(cfd, "ERR_PUT_PATH\r\n"); return;
	}
	if (is64) {
		blen = b64_decode(body, blen, g_b64, (long)sizeof(g_b64));
		if (blen < 0) { wr_s(cfd, "ERR_B64\r\n"); return; }
		body = g_b64;
	}
	fd = (int)sc3(SYS_OPEN, (long)path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
	if (fd < 0) { wr_s(cfd, "ERR_OPEN\r\n"); return; }
	wlen = wr_all(fd, body, blen);
	sc3(SYS_CLOSE, fd, 0, 0);
	if (wlen < 0) wr_s(cfd, "ERR_WRITE\r\n");
	else wr_s(cfd, "PUT_OK\r\n");
}

static void handle_cmd(int cfd, char *cmd, long clen, int sd_ok)
{
	char *envp[] = { "PATH=/bin:/sbin:/runtimes:/mnt/bin:/mnt/sbin", 0 };
	if (starts_with(cmd, "PUT64:")) { handle_put(cfd, cmd, clen, 1); return; }
	if (starts_with(cmd, "PUT:")) { handle_put(cfd, cmd, clen, 0); return; }
	if (starts_with(cmd, "INFO") && (cmd[4] == '\0' || cmd[4] == '\n')) {
		long p = 0;
		p = out_str(p, sd_ok ? "SD=1\n" : "SD=0\n");
		p = out_str(p, "--- uptime ---\n"); p = out_file(p, "/proc/uptime");
		p = out_str(p, "--- meminfo ---\n");
		{
			long mp = out_file(p, "/proc/meminfo");
			p = (mp - p > 180) ? p + 180 : mp;
		}
		p = out_dir(p, "/runtimes", "/runtimes");
		p = out_dir(p, "/apps", "/apps");
		p = out_dir(p, "/tmp", "/tmp");
		wr_all(cfd, g_out, p);
		return;
	}
	if (starts_with(cmd, "LIST") && (cmd[4] == '\0' || cmd[4] == '\n')) {
		long p = 0;
		p = out_dir(p, "/runtimes", "/runtimes");
		p = out_dir(p, "/apps", "/apps");
		p = out_dir(p, "/tmp", "/tmp");
		if (sd_ok) {
			p = out_dir(p, "/mnt/runtimes", "/mnt/runtimes");
			p = out_dir(p, "/mnt/apps", "/mnt/apps");
		}
		wr_all(cfd, g_out, p);
		return;
	}
	if (starts_with(cmd, "RUN:")) {
		char *argv[16];
		if (split_argv(cmd + 4, argv, 16) <= 0) { wr_s(cfd, "ERR_EMPTY\r\n"); return; }
		run_child(cfd, argv, envp, 0, 0, 0);
		return;
	}
	if (starts_with(cmd, "MCPC:")) {
		long blen = b64_decode(cmd + 5, clen - 5, g_b64, (long)sizeof(g_b64));
		char *argv[] = { "/runtimes/e171-mcp", "--mode", "cobs", 0 };
		if (blen < 0) { wr_s(cfd, "ERR_B64\r\n"); return; }
		run_child(cfd, argv, envp, 0, g_b64, blen);
		return;
	}
	if (starts_with(cmd, "MCP:")) {
		char *argv[] = { "/runtimes/e171-mcp", 0 };
		run_child(cfd, argv, envp, 0, cmd + 4, clen - 4);
		return;
	}
	if (starts_with(cmd, "BOT:")) {
		char *argv[] = { "/bin/micropython", "/tinybot.py", 0 };
		run_child(cfd, argv, envp, 0, cmd + 4, clen - 4);
		return;
	}
	if (!sd_ok) { wr_s(cfd, "ERR_NO_SDROOT\r\n"); return; }
	{
		char *argv[] = { "/bin/sh", "-c", cmd, 0 };
		run_child(cfd, argv, envp, 1, 0, 0);
	}
}

__attribute__((noreturn)) void _start(void)
{
	struct ts64 w100 = { 0, 100000000LL };
	int lfd = (int)sc3(SYS_OPEN, (long)"/dev/e171log", O_RDWR, 0);
	int cfd = -1, blk = -1, sd_ok = 0, i;

	wr_s(lfd, "\n=== E171_RUNTIME_INIT_V1 ===\n");
	sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);
	sc3(SYS_MKDIR, (long)"/proc", 0755, 0);
	sc3(SYS_MKDIR, (long)"/sys", 0755, 0);
	sc3(SYS_MKDIR, (long)"/tmp", 0777, 0);
	sc3(SYS_MKDIR, (long)"/mnt", 0755, 0);
	sc5(SYS_MOUNT, (long)"proc", (long)"/proc", (long)"proc", 0, 0);
	{
		int afd = (int)sc3(SYS_OPEN, (long)"/proc/cpu/alignment", O_WRONLY, 0);
		if (afd >= 0) { sc3(SYS_WRITE, afd, (long)"2\n", 2); sc3(SYS_CLOSE, afd, 0, 0); }
	}
	sc5(SYS_MOUNT, (long)"sysfs", (long)"/sys", (long)"sysfs", 0, 0);
	sc5(SYS_MOUNT, (long)"tmpfs", (long)"/tmp", (long)"tmpfs", 0, 0);
	for (i = 0; i < 30; i++) {
		blk = (int)sc3(SYS_OPEN, (long)"/dev/mmcblk0", O_RDONLY, 0);
		if (blk >= 0) { sc3(SYS_CLOSE, blk, 0, 0); break; }
		sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
	}
	if (blk >= 0 && sc5(SYS_MOUNT, (long)"/dev/mmcblk0", (long)"/mnt",
			    (long)"ext3", MS_RDONLY, (long)"noload") == 0) {
		sd_ok = 1;
		sc5(SYS_MOUNT, (long)"proc", (long)"/mnt/proc", (long)"proc", 0, 0);
		sc5(SYS_MOUNT, (long)"sysfs", (long)"/mnt/sys", (long)"sysfs", 0, 0);
		sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/mnt/dev", (long)"devtmpfs", 0, 0);
		sc5(SYS_MOUNT, (long)"tmpfs", (long)"/mnt/run", (long)"tmpfs", 0, 0);
		sc5(SYS_MOUNT, (long)"tmpfs", (long)"/mnt/tmp", (long)"tmpfs", 0, 0);
	}
	for (i = 0; i < 50 && cfd < 0; i++) {
		cfd = (int)sc3(SYS_OPEN, (long)"/dev/e171cmd", O_RDWR, 0);
		if (cfd < 0) sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
	}
	if (cfd >= 0) wr_s(cfd, sd_ok ? "SD=1" : "SD=0");
	for (;;) {
		long n;
		if (cfd < 0) { sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0); continue; }
		n = sc3(SYS_READ, cfd, (long)g_cmd, sizeof(g_cmd) - 1);
		if (n > 0) { g_cmd[n] = '\0'; handle_cmd(cfd, g_cmd, n, sd_ok); }
	}
}
