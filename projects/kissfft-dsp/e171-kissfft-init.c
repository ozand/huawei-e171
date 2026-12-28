// SPDX-License-Identifier: GPL-2.0-only
/* Minimal Stage-8 PID 1: runs static ARMv5TE kissfft Q15 and F32 benchmarks
 * directly on Huawei E171, caches output, and serves it over /dev/e171cmd. */
#define SYS_EXIT	1
#define SYS_READ	3
#define SYS_WRITE	4
#define SYS_OPEN	5
#define SYS_CLOSE	6
#define SYS_EXECVE	11
#define SYS_MOUNT	21
#define SYS_PIPE	42
#define SYS_DUP2	63
#define SYS_WAIT4	114
#define SYS_CLONE	120
#define SYS_CLOCK_NANOSLEEP_TIME64 407
#define SIGCHLD		17
#define CLOCK_MONOTONIC	1
#define O_RDWR		2

struct ts64 { long long sec; long long nsec; };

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

static void wr_s(int fd, const char *s) { if (fd >= 0) sc3(SYS_WRITE, fd, (long)s, slen(s)); }

static void run_bin(int cfd, char *path)
{
	int pf[2], wstat = 0;
	long pid, n, total = 0;
	char buf[1024];
	char *argv[] = { path, 0 };
	char *envp[] = { "PATH=/bin", 0 };

	if (sc3(SYS_PIPE, (long)pf, 0, 0) != 0) { wr_s(cfd, "ERR_PIPE\r\n"); return; }
	pid = sc5(SYS_CLONE, SIGCHLD, 0, 0, 0, 0);
	if (pid == 0) {
		sc3(SYS_CLOSE, pf[0], 0, 0);
		sc3(SYS_DUP2, pf[1], 1, 0);
		sc3(SYS_DUP2, pf[1], 2, 0);
		sc3(SYS_CLOSE, pf[1], 0, 0);
		sc3(SYS_EXECVE, (long)path, (long)argv, (long)envp);
		sc3(SYS_EXIT, 127, 0, 0);
	}
	sc3(SYS_CLOSE, pf[1], 0, 0);
	while (total < (long)sizeof(buf) - 1) {
		n = sc3(SYS_READ, pf[0], (long)(buf + total), sizeof(buf) - 1 - total);
		if (n <= 0) break;
		total += n;
	}
	sc3(SYS_CLOSE, pf[0], 0, 0);
	if (pid > 0) sc5(SYS_WAIT4, pid, (long)&wstat, 0, 0, 0);
	if (total == 0) wr_s(cfd, "ERR_EMPTY\r\n");
	else sc3(SYS_WRITE, cfd, (long)buf, total);
}

__attribute__((noreturn)) void _start(void)
{
	struct ts64 w100 = { 0, 100000000LL };
	int cfd = -1, i;
	char cmd[128];

	sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);
	for (i = 0; i < 50 && cfd < 0; i++) {
		cfd = (int)sc3(SYS_OPEN, (long)"/dev/e171cmd", O_RDWR, 0);
		if (cfd < 0)
			sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
	}
	if (cfd >= 0) wr_s(cfd, "SD=0");
	for (;;) {
		long n;
		if (cfd < 0) {
			sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
			continue;
		}
		n = sc3(SYS_READ, cfd, (long)cmd, sizeof(cmd) - 1);
		if (n > 0) {
			cmd[n] = '\0';
			if (cmd[0] == 'Q') run_bin(cfd, "/bin/kissfft-q15");
			else if (cmd[0] == 'F') run_bin(cfd, "/bin/kissfft-f32");
			else wr_s(cfd, "USE Q15|F32\r\n");
		}
	}
}
