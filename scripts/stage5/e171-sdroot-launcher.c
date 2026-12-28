// SPDX-License-Identifier: GPL-2.0-only
/* Minimal PID 1 launcher (no BusyBox inside initramfs!):
 * mounts e171-root (ext3 ro,noload) from /dev/mmcblk0, chroots into it,
 * and runs /bin/sh (BusyBox 1.36.1) directly from the microSD card. */
#define SYS_EXIT	1
#define SYS_WRITE	4
#define SYS_OPEN	5
#define SYS_CLOSE	6
#define SYS_EXECVE	11
#define SYS_CHDIR	12
#define SYS_MOUNT	21
#define SYS_MKDIR	39
#define SYS_UMOUNT2	52
#define SYS_IOCTL	54
#define SYS_CHROOT	61
#define SYS_DUP2	63
#define SYS_WAIT4	114
#define SYS_CLONE	120
#define SYS_CLOCK_NANOSLEEP_TIME64 407

#define SIGCHLD		17
#define CLOCK_MONOTONIC	1
#define O_RDONLY	0
#define O_RDWR		2
#define MS_RDONLY	1
#define E171_IOCTL_RET	0x45310001UL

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

static void wr_s(int fd, const char *s)
{
	unsigned long n = 0;
	while (s[n]) n++;
	if (fd >= 0) sc3(SYS_WRITE, fd, (long)s, n);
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

__attribute__((noreturn)) void _start(void)
{
	struct ts64 w100 = { 0, 100000000LL };
	int fd = (int)sc3(SYS_OPEN, (long)"/dev/e171log", O_RDWR, 0);
	int blk = -1, mret = -1, i, wstat = -1;
	long pid;

	wr_s(fd, "\n=== E171_SDROOT_BOOT_TEST ===\n");
	sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);
	sc3(SYS_MKDIR, (long)"/mnt", 0755, 0);

	for (i = 0; i < 50; i++) {
		blk = (int)sc3(SYS_OPEN, (long)"/dev/mmcblk0", O_RDONLY, 0);
		if (blk >= 0) { sc3(SYS_CLOSE, blk, 0, 0); break; }
		sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
	}
	wr_s(fd, "MMC_WAIT="); wr_num(fd, i); wr_s(fd, " blk="); wr_num(fd, blk >= 0); wr_s(fd, "\n");
	if (blk >= 0)
		mret = (int)sc5(SYS_MOUNT, (long)"/dev/mmcblk0", (long)"/mnt",
				(long)"ext3", MS_RDONLY, (long)"noload");
	wr_s(fd, "MOUNT_SDROOT_RO_NOLOAD ret="); wr_num(fd, mret); wr_s(fd, "\n");

	if (mret == 0) {
		sc5(SYS_MOUNT, (long)"proc", (long)"/mnt/proc", (long)"proc", 0, 0);
		sc5(SYS_MOUNT, (long)"sysfs", (long)"/mnt/sys", (long)"sysfs", 0, 0);
		sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/mnt/dev", (long)"devtmpfs", 0, 0);
		sc5(SYS_MOUNT, (long)"tmpfs", (long)"/mnt/run", (long)"tmpfs", 0, 0);
		sc5(SYS_MOUNT, (long)"tmpfs", (long)"/mnt/tmp", (long)"tmpfs", 0, 0);

		pid = sc5(SYS_CLONE, SIGCHLD, 0, 0, 0, 0);
		if (pid == 0) {
			char *argv[] = {
				"/bin/sh", "-c",
				"echo SDROOT_EXEC_OK; cat /etc/hostname; uname -a; free; uptime; ls -la /; ls -la /etc/init.d; sha256sum /bin/busybox; ps",
				0
			};
			char *envp[] = { "PATH=/bin:/sbin", 0 };
			sc3(SYS_DUP2, fd, 1, 0);
			sc3(SYS_DUP2, fd, 2, 0);
			if (sc3(SYS_CHROOT, (long)"/mnt", 0, 0) != 0)
				sc3(SYS_EXIT, 120, 0, 0);
			sc3(SYS_CHDIR, (long)"/", 0, 0);
			sc3(SYS_EXECVE, (long)"/bin/sh", (long)argv, (long)envp);
			sc3(SYS_EXIT, 127, 0, 0);
		}
		if (pid > 0) {
			sc5(SYS_WAIT4, pid, (long)&wstat, 0, 0, 0);
			wr_s(fd, "SDROOT_WAITSTAT="); wr_num(fd, wstat); wr_s(fd, "\n");
		}
		sc3(SYS_UMOUNT2, (long)"/mnt/tmp", 0, 0);
		sc3(SYS_UMOUNT2, (long)"/mnt/run", 0, 0);
		sc3(SYS_UMOUNT2, (long)"/mnt/dev", 0, 0);
		sc3(SYS_UMOUNT2, (long)"/mnt/sys", 0, 0);
		sc3(SYS_UMOUNT2, (long)"/mnt/proc", 0, 0);
		sc3(SYS_UMOUNT2, (long)"/mnt", 0, 0);
	}
	wr_s(fd, "=== E171_SDROOT_DONE ===\n");
	sc3(SYS_IOCTL, fd, (long)E171_IOCTL_RET, 0);
	for (;;) ;
}
