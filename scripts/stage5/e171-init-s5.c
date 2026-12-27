// SPDX-License-Identifier: GPL-2.0-only
/* Stage 5 freestanding ARM EABI PID 1:
 *  - Issue #8: ARMv5TE DSP benchmark (SMLABB/SMLATT/SMULBB/QADD/QDADD) vs plain C
 *              + safe userspace Jazelle DBX probe (fork + SIGILL isolation)
 *  - Clean return to OEMSBL via E171_IOCTL_RET.
 */
typedef unsigned char uint8_t;
typedef signed short int16_t;
typedef unsigned int uint32_t;
typedef signed int int32_t;

#define SYS_EXIT	1
#define SYS_READ	3
#define SYS_WRITE	4
#define SYS_OPEN	5
#define SYS_CLOSE	6
#define SYS_MOUNT	21
#define SYS_IOCTL	54
#define SYS_WAIT4	114
#define SYS_CLONE	120
#define SYS_UNAME	122
#define SYS_CLOCK_NANOSLEEP_TIME64 407

#define SIGCHLD		17
#define CLOCK_MONOTONIC	1
#define O_RDONLY	0
#define O_RDWR		2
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

static void wr_hex(int fd, uint32_t v)
{
	static const char h[] = "0123456789abcdef";
	char b[11];
	b[0] = '0'; b[1] = 'x';
	for (int i = 0; i < 8; i++)
		b[2 + i] = h[(v >> (28 - i * 4)) & 0xf];
	b[10] = '\0';
	wr_s(fd, b);
}

#include "e171-dsp-test.c"

static int16_t buf_a[2048];
static int16_t buf_b[2048];

__attribute__((noreturn)) void _start(void)
{
	struct uts u;
	int fd = (int)sc3(SYS_OPEN, (long)"/dev/e171log", O_RDWR, 0);
	if (fd < 0) fd = (int)sc3(SYS_OPEN, (long)"/dev/console", O_RDWR, 0);
	wr_s(fd, "\n=== E171_STAGE5_DSP_JAZELLE ===\n");
	if (sc3(SYS_UNAME, (long)&u, 0, 0) == 0) {
		wr_s(fd, "UNAME: "); wr_s(fd, u.s); wr_s(fd, " ");
		wr_s(fd, u.r); wr_s(fd, " "); wr_s(fd, u.m); wr_s(fd, "\n");
	}
	sc5(SYS_MOUNT, (long)"proc", (long)"/proc", (long)"proc", 0, 0);

	/* Deterministic Q15 test vectors (small enough to avoid 32-bit wrap over 1024 reps). */
	for (int i = 0; i < 2048; i++) {
		buf_a[i] = (int16_t)(((i * 37) & 0x3ff) - 512);
		buf_b[i] = (int16_t)(((i * 53) & 0x3ff) - 512);
	}

	/* Saturation & SMULBB correctness checks */
	int32_t smul_ok = (dsp_smulbb(0x12340003, -7) == -21);
	int32_t qadd_p = dsp_qadd(0x70000000, 0x20000000);
	int32_t qadd_n = dsp_qadd(-0x70000000, -0x20000000);
	int32_t qdadd_p = dsp_qdadd(0x10000000, 0x40000000);
	wr_s(fd, "SMULBB_OK="); wr_num(fd, smul_ok);
	wr_s(fd, " QADD_POS="); wr_hex(fd, (uint32_t)qadd_p);
	wr_s(fd, " QADD_NEG="); wr_hex(fd, (uint32_t)qadd_n);
	wr_s(fd, " QDADD_SAT="); wr_hex(fd, (uint32_t)qdadd_p);
	wr_s(fd, "\n");

	/* Benchmark: 2048 * 1024 = 2,097,152 MACs */
	const int reps = 1024;
	unsigned int t0 = clock_us();
	int32_t sum_c = dot_plain_c(buf_a, buf_b, 2048, reps);
	unsigned int t1 = clock_us();
	int32_t sum_dsp = dot_armv5te_dsp(buf_a, buf_b, 2048, reps);
	unsigned int t2 = clock_us();

	long c_us = (long)(t1 - t0);
	long dsp_us = (long)(t2 - t1);
	wr_s(fd, "DOT_MATCH="); wr_num(fd, sum_c == sum_dsp);
	wr_s(fd, " SUM_C="); wr_num(fd, sum_c);
	wr_s(fd, " SUM_DSP="); wr_num(fd, sum_dsp);
	wr_s(fd, "\n");
	wr_s(fd, "PLAIN_C_US="); wr_num(fd, c_us);
	wr_s(fd, " ARMV5TE_DSP_US="); wr_num(fd, dsp_us);
	wr_s(fd, " REPS="); wr_num(fd, reps);
	wr_s(fd, "\n");

	/* Safe Jazelle DBX probes in forked children (zero kernel hang risk). */
	uint32_t jidr_val = 0;
	int st_jidr = probe_jazelle_jidr(&jidr_val);
	int st_bxj = run_child_insn_probe(1);
	wr_s(fd, "JAZELLE_JIDR_WAITSTAT="); wr_hex(fd, (uint32_t)st_jidr);
	wr_s(fd, " JAZELLE_JIDR="); wr_hex(fd, jidr_val);
	wr_s(fd, " JAZELLE_BXJ_WAITSTAT="); wr_hex(fd, (uint32_t)st_bxj);
	wr_s(fd, "\n");

	wr_s(fd, "=== E171_STAGE5_DONE ===\n");
	sc3(SYS_IOCTL, fd, (long)E171_IOCTL_RET, 0);
	for (;;) ;
}
