// SPDX-License-Identifier: GPL-2.0-only
/* Minimal Stage-7 PID 1: mounts devtmpfs + optional /mnt (microSD ext3 ro,noload),
 * serves SH <cmd> (chroot /mnt BusyBox) and MPY:<code> (/bin/micropython -c)
 * arriving from /dev/e171cmd (CDC ACM console). */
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
#define SYS_EXIT	1
#define SYS_CLOCK_NANOSLEEP_TIME64 407

#define SIGCHLD		17
#define CLOCK_MONOTONIC	1
#define O_RDONLY	0
#define O_RDWR		2
#define MS_RDONLY	1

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

static void wr_s(int fd, const char *s)
{
	if (fd >= 0) sc3(SYS_WRITE, fd, (long)s, slen(s));
}

static void run_child(int cfd, char *const argv[], char *const envp[], int do_chroot)
{
	int pf[2], wstat = 0;
	long pid, n, total = 0;
	char buf[1400];

	if (sc3(SYS_PIPE, (long)pf, 0, 0) != 0) {
		wr_s(cfd, "ERR_PIPE\r\n");
		return;
	}
	pid = sc5(SYS_CLONE, SIGCHLD, 0, 0, 0, 0);
	if (pid == 0) {
		sc3(SYS_CLOSE, pf[0], 0, 0);
		sc3(SYS_DUP2, pf[1], 1, 0);
		sc3(SYS_DUP2, pf[1], 2, 0);
		sc3(SYS_CLOSE, pf[1], 0, 0);
		if (do_chroot) {
			if (sc3(SYS_CHROOT, (long)"/mnt", 0, 0) != 0)
				sc3(SYS_EXIT, 120, 0, 0);
			sc3(SYS_CHDIR, (long)"/", 0, 0);
		}
		sc3(SYS_EXECVE, (long)argv[0], (long)argv, (long)envp);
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
	if (total == 0) wr_s(cfd, "OK_EMPTY\r\n");
	else sc3(SYS_WRITE, cfd, (long)buf, total);
}

static void handle_cmd(int cfd, char *cmd, int sd_ok)
{
	char *envp[] = { "PATH=/bin:/sbin", 0 };
	if (cmd[0] == 'M' && cmd[1] == 'P' && cmd[2] == 'Y' && cmd[3] == ':') {
		char *argv[] = { "/bin/micropython", "-c", cmd + 4, 0 };
		run_child(cfd, argv, envp, 0);
		return;
	}
	if (cmd[0] == 'M' && cmd[1] == 'P' && cmd[2] == 'Y' && cmd[3] == 'T' &&
	    cmd[4] == 'E' && cmd[5] == 'S' && cmd[6] == 'T' && cmd[7] == '\0') {
		char *argv[] = {
			"/bin/micropython", "-c",
			"import sys, os\n"
			"print('MPY_VER', sys.version, sys.platform)\n"
			"print('MPY_IMPL', sys.implementation)\n"
			"a, b = 0, 1\n"
			"for _ in range(30): a, b = b, a + b\n"
			"print('FIB30', a)\n"
			"print('SUMSQ', sum(i*i for i in range(1000)))\n"
			"d = {k: k*k for k in range(8)}\n"
			"print('DICT', d[7])\n"
			"try:\n"
			" print('SD', os.listdir('/mnt'))\n"
			"except Exception as e:\n"
			" print('SD_ERR', e)\n"
			"print('MPY_SELFTEST_OK')\n",
			0
		};
		run_child(cfd, argv, envp, 0);
		return;
	}
	if (!sd_ok) { wr_s(cfd, "ERR_NO_SDROOT\r\n"); return; }
	{
		char *argv[] = { "/bin/sh", "-c", cmd, 0 };
		run_child(cfd, argv, envp, 1);
	}
}

__attribute__((noreturn)) void _start(void)
{
	struct ts64 w100 = { 0, 100000000LL };
	int lfd = (int)sc3(SYS_OPEN, (long)"/dev/e171log", O_RDWR, 0);
	int cfd = -1, blk = -1, sd_ok = 0, i;
	char cmd[128];

	wr_s(lfd, "\n=== E171_STAGE7_MPY_INIT ===\n");
	sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);
	sc3(SYS_MKDIR, (long)"/mnt", 0755, 0);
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
		if (cfd < 0)
			sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
	}
	if (cfd >= 0) wr_s(cfd, sd_ok ? "SD=1" : "SD=0");
	for (;;) {
		long n;
		if (cfd < 0) {
			sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
			continue;
		}
		n = sc3(SYS_READ, cfd, (long)cmd, sizeof(cmd) - 1);
		if (n > 0) { cmd[n] = '\0'; handle_cmd(cfd, cmd, sd_ok); }
	}
}
