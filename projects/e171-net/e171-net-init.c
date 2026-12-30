// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal freestanding PID 1 for zImage-net (CDC ECM usb0 + e171-httpd).
 * Mounts /dev, /proc, /sys, /tmp, optional /mnt (microSD ext3 ro,noload),
 * brings up lo (127.0.0.1) and usb0 (192.168.7.2/24) directly via ioctl,
 * and launches /bin/e171-httpd (restarting on unexpected exit).
 */
#define SYS_EXIT	1
#define SYS_READ	3
#define SYS_WRITE	4
#define SYS_OPEN	5
#define SYS_CLOSE	6
#define SYS_EXECVE	11
#define SYS_MOUNT	21
#define SYS_MKDIR	39
#define SYS_IOCTL	54
#define SYS_WAIT4	114
#define SYS_CLONE	120
#define SYS_SOCKET	281
#define SYS_CLOCK_NANOSLEEP_TIME64 407

#define SIGCHLD		17
#define CLOCK_MONOTONIC	1
#define O_RDONLY	0
#define O_WRONLY	1
#define O_RDWR		2
#define MS_RDONLY	1

#define AF_INET		2
#define SOCK_DGRAM	2
#define SIOCSIFFLAGS	0x8914
#define SIOCSIFADDR	0x8916
#define SIOCSIFNETMASK	0x891c
#define IFF_UP		0x1
#define IFF_RUNNING	0x40

struct ts64 { long long sec; long long nsec; };
struct saddr_in {
	unsigned short sin_family;
	unsigned short sin_port;
	unsigned int   sin_addr;
	unsigned char  sin_zero[8];
};
struct ifreq_min {
	char ifr_name[16];
	struct saddr_in ifr_addr;
	char pad[8];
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

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void wr_s(int fd, const char *s) { if (fd >= 0) sc3(SYS_WRITE, fd, (long)s, slen(s)); }
static void scpy(char *d, const char *s) { while ((*d++ = *s++)) ; }
static void zmem(void *p, unsigned long n)
{
	unsigned char *b = (unsigned char *)p;
	while (n--) *b++ = 0;
}

static int net_if_cfg(const char *name, unsigned int ip_be, unsigned int mask_be)
{
	int fd = (int)sc3(SYS_SOCKET, AF_INET, SOCK_DGRAM, 0);
	struct ifreq_min ifr;
	if (fd < 0) return -1;
	zmem(&ifr, sizeof(ifr));
	scpy(ifr.ifr_name, name);
	ifr.ifr_addr.sin_family = AF_INET;
	ifr.ifr_addr.sin_addr = ip_be;
	if (sc3(SYS_IOCTL, fd, SIOCSIFADDR, (long)&ifr) < 0) {
		sc3(SYS_CLOSE, fd, 0, 0);
		return -2;
	}
	zmem(&ifr, sizeof(ifr));
	scpy(ifr.ifr_name, name);
	ifr.ifr_addr.sin_family = AF_INET;
	ifr.ifr_addr.sin_addr = mask_be;
	sc3(SYS_IOCTL, fd, SIOCSIFNETMASK, (long)&ifr);
	zmem(&ifr, sizeof(ifr));
	scpy(ifr.ifr_name, name);
	*(unsigned short *)&ifr.ifr_addr = (IFF_UP | IFF_RUNNING);
	sc3(SYS_IOCTL, fd, SIOCSIFFLAGS, (long)&ifr);
	sc3(SYS_CLOSE, fd, 0, 0);
	return 0;
}

__attribute__((noreturn)) void _start(void)
{
	struct ts64 w100 = { 0, 100000000LL }, w500 = { 0, 500000000LL };
	int lfd = (int)sc3(SYS_OPEN, (long)"/dev/e171log", O_RDWR, 0);
	int afd, blk = -1, i, sd_ok = 0;
	char *argv[] = { "/bin/e171-httpd", 0 };
	char *envp[] = { "PATH=/bin:/sbin:/runtimes:/mnt/bin:/mnt/sbin", 0 };

	wr_s(lfd, "\n=== E171_NET_INIT_V1 ===\n");
	sc5(SYS_MOUNT, (long)"devtmpfs", (long)"/dev", (long)"devtmpfs", 0, 0);
	sc3(SYS_MKDIR, (long)"/proc", 0755, 0);
	sc3(SYS_MKDIR, (long)"/sys", 0755, 0);
	sc3(SYS_MKDIR, (long)"/tmp", 0777, 0);
	sc3(SYS_MKDIR, (long)"/mnt", 0755, 0);
	sc5(SYS_MOUNT, (long)"proc", (long)"/proc", (long)"proc", 0, 0);
	afd = (int)sc3(SYS_OPEN, (long)"/proc/cpu/alignment", O_WRONLY, 0);
	if (afd >= 0) { sc3(SYS_WRITE, afd, (long)"2\n", 2); sc3(SYS_CLOSE, afd, 0, 0); }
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
		wr_s(lfd, "e171-net: SD=1\n");
	} else {
		wr_s(lfd, "e171-net: SD=0\n");
	}

	/* 127.0.0.1 / 255.0.0.0 (network byte order on LE ARM) */
	net_if_cfg("lo", 0x0100007fU, 0x000000ffU);
	/* Wait for usb0 from e171-hsusb-ecm late_initcall, then assign 169.254.7.2/16
	 * (matches Fedora NetworkManager default link-local auto-config, zero sudo!) */
	for (i = 0; i < 60; i++) {
		if (net_if_cfg("usb0", 0x0207fea9U, 0x0000ffffU) == 0) {
			wr_s(lfd, "e171-net: usb0 169.254.7.2/16 UP\n");
			break;
		}
		sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w100, 0, 0);
	}
	(void)sd_ok;
	for (;;) {
		int wstat = 0;
		long pid = sc5(SYS_CLONE, SIGCHLD, 0, 0, 0, 0);
		if (pid == 0) {
			sc3(SYS_EXECVE, (long)argv[0], (long)argv, (long)envp);
			sc3(SYS_EXIT, 127, 0, 0);
		}
		if (pid > 0) sc5(SYS_WAIT4, pid, (long)&wstat, 0, 0, 0);
		wr_s(lfd, "e171-net: httpd exited, restarting\n");
		sc5(SYS_CLOCK_NANOSLEEP_TIME64, CLOCK_MONOTONIC, 0, (long)&w500, 0, 0);
	}
}
