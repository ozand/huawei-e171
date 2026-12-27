// SPDX-License-Identifier: GPL-2.0-only
/* Stage 3/4 freestanding ARM EABI PID 1 + AF_UNIX health-check service. */
#include "e171-sha256.h"

#define SYS_EXIT	1
#define SYS_READ	3
#define SYS_WRITE	4
#define SYS_OPEN	5
#define SYS_CLOSE	6
#define SYS_MOUNT	21
#define SYS_MKDIR	39
#define SYS_UMOUNT2	52
#define SYS_IOCTL	54
#define SYS_WAIT4	114
#define SYS_CLONE	120
#define SYS_UNAME	122
#define SYS_GETDENTS64	217
#define SYS_SOCKET	281
#define SYS_BIND	282
#define SYS_CONNECT	283
#define SYS_LISTEN	284
#define SYS_ACCEPT	285
#define SYS_CLOCK_NANOSLEEP_TIME64 407

#define AF_UNIX		1
#define SOCK_STREAM	1
#define SIGCHLD		17
#define CLOCK_MONOTONIC	1
#define O_RDONLY	0
#define O_WRONLY	1
#define O_RDWR		2
#define O_CREAT		0100
#define O_DIRECTORY	0x4000
#define MS_RDONLY	1
#define E171_IOCTL_RET	0x45310001UL
#define SOCK_PATH	"/run/e171-health.sock"

struct uts { char s[65], n[65], r[65], v[65], m[65], d[65]; };
struct ts64 { long long sec; long long nsec; };
struct sockaddr_un { unsigned short sun_family; char sun_path[108]; };
struct dirent64 {
	unsigned long long d_ino;
	long long d_off;
	unsigned short d_reclen;
	unsigned char d_type;
	char d_name[];
};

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

static unsigned long slen(const char *s)
{
	unsigned long n = 0;
	while (s[n]) n++;
	return n;
}

static int sstarts(const char *s, const char *p)
{
	while (*p) { if (*s++ != *p++) return 0; }
	return 1;
}

static void scopy(char *d, const char *s, unsigned long max)
{
	unsigned long i = 0;
	while (i + 1 < max && s[i]) { d[i] = s[i]; i++; }
	d[i] = '\0';
}

static void wr_s(int fd, const char *s)
{
	if (fd >= 0) sc3(SYS_WRITE, fd, (long)s, slen(s));
}

static void wr_num(int fd, long v)
{
	char b[24]; int i = 0; unsigned long u;
	if (v < 0) { wr_s(fd, "-"); u = (unsigned long)(-v); }
	else u = (unsigned long)v;
	if (!u) { wr_s(fd, "0"); return; }
	while (u && i < 20) { b[i++] = '0' + (u % 10); u /= 10; }
	while (i--) sc3(SYS_WRITE, fd, (long)&b[i], 1);
}

static int sha256_file(const char *path, char hex[65], long *bytes_out)
{
	unsigned char buf[256];
	struct e171_sha256 ctx;
	int fd = (int)sc3(SYS_OPEN, (long)path, O_RDONLY, 0);
	long n, total = 0;
	if (fd < 0) return fd;
	sha256_init(&ctx);
	while ((n = sc3(SYS_READ, fd, (long)buf, sizeof(buf))) > 0) {
		sha256_update(&ctx, buf, (unsigned long)n);
		total += n;
	}
	sc3(SYS_CLOSE, fd, 0, 0);
	if (n < 0) return (int)n;
	sha256_final_hex(&ctx, hex);
	*bytes_out = total;
	return 0;
}

static char *fmt_s(char *d, const char *s) { while (*s) *d++ = *s++; *d = '\0'; return d; }

static char *fmt_num(char *d, long v)
{
	char b[24]; int i = 0; unsigned long u;
	if (v < 0) { *d++ = '-'; u = (unsigned long)(-v); }
	else u = (unsigned long)v;
	if (!u) { *d++ = '0'; *d = '\0'; return d; }
	while (u && i < 20) { b[i++] = '0' + (u % 10); u /= 10; }
	while (i--) *d++ = b[i];
	*d = '\0';
	return d;
}

static void run_health_server(int logfd)
{
	struct sockaddr_un sa;
	int sfd, cfd, i;
	char req[160], hex[65], out[192], *p;

	sfd = (int)sc3(SYS_SOCKET, AF_UNIX, SOCK_STREAM, 0);
	if (sfd < 0) { wr_s(logfd, "SVC_SOCK_ERR "); wr_num(logfd, sfd); wr_s(logfd, "\n"); sc3(SYS_EXIT, 2, 0, 0); }
	for (i = 0; i < (int)sizeof(sa); i++) ((char *)&sa)[i] = 0;
	sa.sun_family = AF_UNIX;
	scopy(sa.sun_path, SOCK_PATH, sizeof(sa.sun_path));
	if (sc3(SYS_BIND, sfd, (long)&sa, (long)(2 + slen(SOCK_PATH) + 1)) < 0 ||
	    sc3(SYS_LISTEN, sfd, 4, 0) < 0) {
		wr_s(logfd, "SVC_BIND_ERR\n");
		sc3(SYS_CLOSE, sfd, 0, 0);
		sc3(SYS_EXIT, 3, 0, 0);
	}
	wr_s(logfd, "SVC_READY " SOCK_PATH "\n");
	for (;;) {
		long n, bytes = 0; int rc;
		cfd = (int)sc3(SYS_ACCEPT, sfd, 0, 0);
		if (cfd < 0) break;
		n = sc3(SYS_READ, cfd, (long)req, sizeof(req) - 1);
		if (n <= 0) { sc3(SYS_CLOSE, cfd, 0, 0); continue; }
		req[n] = '\0';
		while (n > 0 && (req[n-1] == '\n' || req[n-1] == '\r')) req[--n] = '\0';
		if (sstarts(req, "QUIT")) {
			wr_s(cfd, "OK bye\n");
			sc3(SYS_CLOSE, cfd, 0, 0);
			break;
		} else if (sstarts(req, "HEALTH ")) {
			const char *path = req + 7;
			rc = sha256_file(path, hex, &bytes);
			p = out;
			if (rc == 0) {
				p = fmt_s(p, "OK status=healthy bytes=");
				p = fmt_num(p, bytes);
				p = fmt_s(p, " sha256=");
				p = fmt_s(p, hex);
				fmt_s(p, "\n");
			} else {
				p = fmt_s(p, "ERR status=unhealthy err=");
				p = fmt_num(p, rc);
				fmt_s(p, "\n");
			}
			wr_s(cfd, out);
		} else {
			wr_s(cfd, "ERR bad_cmd\n");
		}
		sc3(SYS_CLOSE, cfd, 0, 0);
	}
	sc3(SYS_CLOSE, sfd, 0, 0);
	sc3(SYS_EXIT, 0, 0, 0);
}

static int health_query(int logfd, const char *cmd, const char *expect_pfx)
{
	struct sockaddr_un sa;
	struct ts64 wt = { 0, 50000000LL };
	char resp[256];
	int i, cfd = -1; long n;

	for (i = 0; i < (int)sizeof(sa); i++) ((char *)&sa)[i] = 0;
	sa.sun_family = AF_UNIX;
	scopy(sa.sun_path, SOCK_PATH, sizeof(sa.sun_path));
	for (i = 0; i < 40; i++) {
		cfd = (int)sc3(SYS_SOCKET, AF_UNIX, SOCK_STREAM, 0);
		if (cfd >= 0 && sc3(SYS_CONNECT, cfd, (long)&sa, (long)(2 + slen(SOCK_PATH) + 1)) == 0)
			break;
		if (cfd >= 0) sc3(SYS_CLOSE, cfd, 0, 0);
		cfd = -1;
		sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&wt, 0, 0);
	}
	if (cfd < 0) { wr_s(logfd, "HC_CONN_ERR\n"); return -1; }
	wr_s(cfd, cmd); wr_s(cfd, "\n");
	{
		long got = 0;
		while (got < (long)sizeof(resp) - 1) {
			n = sc3(SYS_READ, cfd, (long)(resp + got), sizeof(resp) - 1 - got);
			if (n <= 0) break;
			got += n;
			if (resp[got - 1] == '\n') break;
		}
		n = got;
	}
	sc3(SYS_CLOSE, cfd, 0, 0);
	if (n <= 0) { wr_s(logfd, "HC_READ_ERR\n"); return -1; }
	resp[n] = '\0';
	wr_s(logfd, "HC ["); wr_s(logfd, cmd); wr_s(logfd, "] -> "); wr_s(logfd, resp);
	return sstarts(resp, expect_pfx) ? 0 : -1;
}

static void dump_file(int out, const char *path, int max_bytes)
{
	char buf[128];
	int fd = (int)sc3(SYS_OPEN, (long)path, O_RDONLY, 0);
	long n;
	if (fd < 0) return;
	n = sc3(SYS_READ, fd, (long)buf, max_bytes < 128 ? max_bytes : 128);
	if (n > 0) sc3(SYS_WRITE, out, (long)buf, n);
	sc3(SYS_CLOSE, fd, 0, 0);
}

__attribute__((noreturn)) void _start(void)
{
	struct uts u;
	struct ts64 w100 = { 0, 100000000LL };
	struct e171_sha256 tv;
	char hex[65];
	int fd, i, mret = -1, blk = -1, ro_err, s3_ok = 0, s4_ok = 0, wstat = 0;
	long pid, bytes = 0;
	static const char *const files[] = {
		"/mnt/.__folder_list.txt", "/mnt/.___var.txt", "/mnt/.__admin_var.txt"
	};

	fd = (int)sc3(SYS_OPEN, (long)"/dev/e171log", O_RDWR, 0);
	if (fd < 0) fd = (int)sc3(SYS_OPEN, (long)"/dev/console", O_RDWR, 0);
	wr_s(fd, "\n=== E171_STAGE4_INIT_OK ===\n");
	if (sc3(SYS_UNAME, (long)&u, 0, 0) == 0) {
		wr_s(fd, "UNAME: "); wr_s(fd, u.s); wr_s(fd, " ");
		wr_s(fd, u.r); wr_s(fd, " "); wr_s(fd, u.m); wr_s(fd, "\n");
	}
	sha256_init(&tv);
	sha256_update(&tv, (const unsigned char *)"abc", 3);
	sha256_final_hex(&tv, hex);
	wr_s(fd, "SHA256_ABC: "); wr_s(fd, hex); wr_s(fd, "\n");

	sc5(SYS_MOUNT, (long)"proc", (long)"/proc", (long)"proc", 0, 0);
	sc5(SYS_MOUNT, (long)"sysfs", (long)"/sys", (long)"sysfs", 0, 0);
	sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);
	sc3(SYS_MKDIR, (long)"/run", 0755, 0);
	sc5(SYS_MOUNT, (long)"tmpfs", (long)"/run", (long)"tmpfs", 0, 0);
	sc3(SYS_MKDIR, (long)"/mnt", 0755, 0);

	for (i = 0; i < 50; i++) {
		blk = (int)sc3(SYS_OPEN, (long)"/dev/mmcblk0", O_RDONLY, 0);
		if (blk >= 0) { sc3(SYS_CLOSE, blk, 0, 0); break; }
		sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
	}
	wr_s(fd, "MMC_WAIT="); wr_num(fd, i); wr_s(fd, " blk="); wr_num(fd, blk >= 0); wr_s(fd, "\n");
	if (blk >= 0) {
		mret = (int)sc5(SYS_MOUNT, (long)"/dev/mmcblk0", (long)"/mnt",
				(long)"ext3", MS_RDONLY, (long)"noload");
		wr_s(fd, "MOUNT_EXT3_RO_NOLOAD ret="); wr_num(fd, mret); wr_s(fd, "\n");
	}
	if (mret == 0) {
		ro_err = (int)sc3(SYS_OPEN, (long)"/mnt/E171_RO_TEST", O_CREAT | O_WRONLY, 0644);
		wr_s(fd, "RO_WRITE_CHECK err="); wr_num(fd, ro_err); wr_s(fd, "\n");
		for (i = 0; i < 3; i++) {
			if (sha256_file(files[i], hex, &bytes) == 0) {
				wr_s(fd, "FILE_OK "); wr_s(fd, files[i]);
				wr_s(fd, " bytes="); wr_num(fd, bytes);
				wr_s(fd, " sha256="); wr_s(fd, hex); wr_s(fd, "\n");
				if (i == 0 && bytes > 0) s3_ok = 1;
			}
		}
		pid = sc5(SYS_CLONE, SIGCHLD, 0, 0, 0, 0);
		if (pid == 0) run_health_server(fd);
		if (pid > 0) {
			int p_ok = health_query(fd, "HEALTH /mnt/.__folder_list.txt", "OK status=healthy");
			int n_ok = health_query(fd, "HEALTH /mnt/E171_MISSING_CONTROL.TXT", "ERR status=unhealthy");
			int q_ok = health_query(fd, "QUIT", "OK bye");
			sc5(SYS_WAIT4, pid, (long)&wstat, 0, 0, 0);
			wr_s(fd, "SVC_WAIT status="); wr_num(fd, wstat); wr_s(fd, "\n");
			s4_ok = (p_ok == 0 && n_ok == 0 && q_ok == 0 && wstat == 0);
		}
		sc3(SYS_UMOUNT2, (long)"/mnt", 0, 0);
	}
	wr_s(fd, "UPTIME: "); dump_file(fd, "/proc/uptime", 48);
	wr_s(fd, "MEMINFO: "); dump_file(fd, "/proc/meminfo", 80);
	wr_s(fd, "STAGE3_OK="); wr_num(fd, s3_ok);
	wr_s(fd, " STAGE4_OK="); wr_num(fd, s4_ok); wr_s(fd, "\n");
	wr_s(fd, "=== E171_STAGE4_DONE ===\n");
	sc3(SYS_IOCTL, fd, (long)E171_IOCTL_RET, 0);
	for (;;) ;
}
