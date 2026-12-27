// SPDX-License-Identifier: GPL-2.0-only
/* Minimal freestanding ARM EABI PID 1 for Huawei E171 Stage 2 proof. */
#define SYS_READ	3
#define SYS_WRITE	4
#define SYS_OPEN	5
#define SYS_CLOSE	6
#define SYS_MOUNT	21
#define SYS_IOCTL	54
#define SYS_UNAME	122
#define SYS_CLOCK_NANOSLEEP_TIME64 407
#define CLOCK_MONOTONIC	1
#define O_RDWR		2
#define O_RDONLY	0
#define E171_IOCTL_RET	0x45310001UL

struct uts { char s[65], n[65], r[65], v[65], m[65], d[65]; };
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

static void log_s(int fd, const char *s)
{
	if (fd >= 0) sc3(SYS_WRITE, fd, (long)s, slen(s));
}

static void dump_file(int out, const char *path, int max_bytes)
{
	char buf[256];
	int fd = (int)sc3(SYS_OPEN, (long)path, O_RDONLY, 0);
	int left = max_bytes;
	if (fd < 0) return;
	while (left > 0) {
		long n = sc3(SYS_READ, fd, (long)buf, left < 256 ? left : 256);
		if (n <= 0) break;
		sc3(SYS_WRITE, out, (long)buf, n);
		left -= (int)n;
	}
	sc3(SYS_CLOSE, fd, 0, 0);
}

__attribute__((noreturn)) void _start(void)
{
	struct uts u;
	struct ts64 delay = { 0, 500000000LL };
	int fd = (int)sc3(SYS_OPEN, (long)"/dev/e171log", O_RDWR, 0);
	if (fd < 0)
		fd = (int)sc3(SYS_OPEN, (long)"/dev/console", O_RDWR, 0);

	log_s(fd, "\n=== E171_STAGE2_INIT_OK ===\n");
	if (sc3(SYS_UNAME, (long)&u, 0, 0) == 0) {
		log_s(fd, "UNAME: "); log_s(fd, u.s); log_s(fd, " ");
		log_s(fd, u.r); log_s(fd, " "); log_s(fd, u.m); log_s(fd, "\n");
	}
	sc5(SYS_MOUNT, (long)"proc", (long)"/proc", (long)"proc", 0, 0);
	sc5(SYS_MOUNT, (long)"sysfs", (long)"/sys", (long)"sysfs", 0, 0);
	log_s(fd, "--- MEMINFO ---\n");
	dump_file(fd, "/proc/meminfo", 192);
	log_s(fd, "--- UPTIME_T0 ---\n");
	dump_file(fd, "/proc/uptime", 64);
	log_s(fd, "--- IRQ_T0 ---\n");
	dump_file(fd, "/proc/interrupts", 256);
	sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&delay, 0, 0);
	log_s(fd, "--- UPTIME_T1 ---\n");
	dump_file(fd, "/proc/uptime", 64);
	log_s(fd, "--- IRQ_T1 ---\n");
	dump_file(fd, "/proc/interrupts", 256);
	log_s(fd, "=== E171_STAGE2_DONE ===\n");

	/* Return cleanly to OEMSBL trampoline if running inside Stage 2 stub. */
	sc3(SYS_IOCTL, fd, (long)E171_IOCTL_RET, 0);
	for (;;)
		;
}
