// SPDX-License-Identifier: GPL-2.0-only
/* Stage 3/4 freestanding ARM EABI PID 1 for Huawei E171 (MSM6290). */
#define SYS_READ	3
#define SYS_WRITE	4
#define SYS_OPEN	5
#define SYS_CLOSE	6
#define SYS_MOUNT	21
#define SYS_UMOUNT2	52
#define SYS_MKDIR	39
#define SYS_IOCTL	54
#define SYS_UNAME	122
#define SYS_GETDENTS64	217
#define SYS_CLOCK_NANOSLEEP_TIME64 407
#define CLOCK_MONOTONIC	1
#define O_RDONLY	0
#define O_RDWR		2
#define O_DIRECTORY	0x4000
#define MS_RDONLY	1
#define E171_IOCTL_RET	0x45310001UL

struct uts { char s[65], n[65], r[65], v[65], m[65], d[65]; };
struct ts64 { long long sec; long long nsec; };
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

static void log_s(int fd, const char *s)
{
	if (fd >= 0) sc3(SYS_WRITE, fd, (long)s, slen(s));
}

static void log_num(int fd, long v)
{
	char b[24];
	int i = 0;
	unsigned long u;
	if (v < 0) { log_s(fd, "-"); u = (unsigned long)(-v); }
	else u = (unsigned long)v;
	if (!u) { log_s(fd, "0"); return; }
	while (u && i < 20) { b[i++] = '0' + (u % 10); u /= 10; }
	while (i--) sc3(SYS_WRITE, fd, (long)&b[i], 1);
}

static void log_hex(int fd, unsigned int v)
{
	static const char hx[] = "0123456789abcdef";
	char b[8];
	int i;
	for (i = 7; i >= 0; i--) { b[i] = hx[v & 0xf]; v >>= 4; }
	sc3(SYS_WRITE, fd, (long)b, 8);
}

static void dump_file(int out, const char *path, int max_bytes)
{
	char buf[256];
	int fd = (int)sc3(SYS_OPEN, (long)path, O_RDONLY, 0);
	int left = max_bytes;
	if (fd < 0) { log_s(out, "(open err "); log_num(out, fd); log_s(out, ")\n"); return; }
	while (left > 0) {
		long n = sc3(SYS_READ, fd, (long)buf, left < 256 ? left : 256);
		if (n <= 0) break;
		sc3(SYS_WRITE, out, (long)buf, n);
		left -= (int)n;
	}
	sc3(SYS_CLOSE, fd, 0, 0);
}

static void list_dir(int out, const char *path)
{
	char buf[1024];
	int fd = (int)sc3(SYS_OPEN, (long)path, O_RDONLY | O_DIRECTORY, 0);
	if (fd < 0) { log_s(out, "DIR_OPEN_ERR "); log_num(out, fd); log_s(out, "\n"); return; }
	for (;;) {
		long n = sc3(SYS_GETDENTS64, fd, (long)buf, sizeof(buf));
		long pos = 0;
		if (n <= 0) break;
		while (pos < n) {
			struct dirent64 *d = (struct dirent64 *)(buf + pos);
			log_s(out, "  ENTRY t="); log_num(out, d->d_type);
			log_s(out, " ino="); log_num(out, (long)d->d_ino);
			log_s(out, " name="); log_s(out, d->d_name); log_s(out, "\n");
			pos += d->d_reclen;
		}
	}
	sc3(SYS_CLOSE, fd, 0, 0);
}

static int test_read_hash(int out, const char *path)
{
	unsigned char buf[256];
	unsigned int h = 2166136261U;
	int fd = (int)sc3(SYS_OPEN, (long)path, O_RDONLY, 0);
	long total = 0, n, i;
	if (fd < 0) {
		log_s(out, "READ_FAIL "); log_s(out, path);
		log_s(out, " err="); log_num(out, fd); log_s(out, "\n");
		return fd;
	}
	while ((n = sc3(SYS_READ, fd, (long)buf, sizeof(buf))) > 0) {
		for (i = 0; i < n; i++) { h ^= buf[i]; h *= 16777619U; }
		total += n;
	}
	sc3(SYS_CLOSE, fd, 0, 0);
	log_s(out, "READ_OK "); log_s(out, path);
	log_s(out, " bytes="); log_num(out, total);
	log_s(out, " fnv1a=0x"); log_hex(out, h); log_s(out, "\n");
	return 0;
}

__attribute__((noreturn)) void _start(void)
{
	struct uts u;
	struct ts64 wait100 = { 0, 100000000LL };
	int fd = (int)sc3(SYS_OPEN, (long)"/dev/e171log", O_RDWR, 0);
	int i, mret = -1, blk = -1;

	if (fd < 0) fd = (int)sc3(SYS_OPEN, (long)"/dev/console", O_RDWR, 0);
	log_s(fd, "\n=== E171_STAGE3_INIT_OK ===\n");
	if (sc3(SYS_UNAME, (long)&u, 0, 0) == 0) {
		log_s(fd, "UNAME: "); log_s(fd, u.s); log_s(fd, " ");
		log_s(fd, u.r); log_s(fd, " "); log_s(fd, u.m); log_s(fd, "\n");
	}
	sc5(SYS_MOUNT, (long)"proc", (long)"/proc", (long)"proc", 0, 0);
	sc5(SYS_MOUNT, (long)"sysfs", (long)"/sys", (long)"sysfs", 0, 0);
	sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);
	sc3(SYS_MKDIR, (long)"/mnt", 0755, 0);

	for (i = 0; i < 50; i++) {
		blk = (int)sc3(SYS_OPEN, (long)"/dev/mmcblk0", O_RDONLY, 0);
		if (blk >= 0) { sc3(SYS_CLOSE, blk, 0, 0); break; }
		sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&wait100, 0, 0);
	}
	log_s(fd, "MMC_WAIT_ITERS="); log_num(fd, i);
	log_s(fd, " blk_ok="); log_num(fd, blk >= 0 ? 1 : 0); log_s(fd, "\n");
	if (blk < 0) { log_s(fd, "--- /dev ---\n"); list_dir(fd, "/dev"); }

	if (blk >= 0) {
		static const char *const fstypes[] = { "ext3", "ext4", "ext2" };
		for (i = 0; i < 3; i++) {
			mret = (int)sc5(SYS_MOUNT, (long)"/dev/mmcblk0",
					(long)"/mnt", (long)fstypes[i], MS_RDONLY,
					(long)"noload");
			log_s(fd, "MOUNT_RO "); log_s(fd, fstypes[i]);
			log_s(fd, " ret="); log_num(fd, mret); log_s(fd, "\n");
			if (mret == 0) break;
		}
		if (mret == 0) {
			log_s(fd, "--- /mnt ---\n");
			list_dir(fd, "/mnt");
			test_read_hash(fd, "/mnt/E171_CTRL.TXT");
			test_read_hash(fd, "/mnt/E171_MISSING_CONTROL.TXT");
			sc3(SYS_UMOUNT2, (long)"/mnt", 0, 0);
		}
	}
	log_s(fd, "--- UPTIME ---\n"); dump_file(fd, "/proc/uptime", 64);
	log_s(fd, "--- MEMINFO ---\n"); dump_file(fd, "/proc/meminfo", 96);
	log_s(fd, "=== E171_STAGE3_DONE ===\n");
	sc3(SYS_IOCTL, fd, (long)E171_IOCTL_RET, 0);
	for (;;) ;
}
