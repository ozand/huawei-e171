// SPDX-License-Identifier: GPL-2.0-only
/* Issue #8: ARMv5TE DSP benchmark + safe userspace Jazelle DBX probe. */

static inline int32_t dsp_smlabb(int32_t a, int32_t b, int32_t acc)
{
	int32_t r;
	__asm__ volatile("smlabb %0, %1, %2, %3"
			 : "=r"(r) : "r"(a), "r"(b), "r"(acc));
	return r;
}

static inline int32_t dsp_smulbb(int32_t a, int32_t b)
{
	int32_t r;
	__asm__ volatile("smulbb %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
	return r;
}

static inline int32_t dsp_qadd(int32_t a, int32_t b)
{
	int32_t r;
	__asm__ volatile("qadd %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
	return r;
}

static inline int32_t dsp_qdadd(int32_t a, int32_t b)
{
	int32_t r;
	__asm__ volatile("qdadd %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
	return r;
}

static unsigned int clock_us(void)
{
	struct ts64 ts;
	long rc = sc3(403 /* SYS_clock_gettime64 */, CLOCK_MONOTONIC, (long)&ts, 0);
	if (rc < 0)
		return 0;
	return (unsigned int)ts.sec * 1000000U + ((unsigned int)ts.nsec) / 1000U;
}

static __attribute__((noinline, optimize("O2", "no-peephole")))
int32_t dot_plain_c(const int16_t *a, const int16_t *b, int n, int reps)
{
	int32_t acc = 0;
	for (int r = 0; r < reps; r++) {
		for (int i = 0; i < n; i++) {
			int32_t x = a[i];
			int32_t y = b[i];
			__asm__ volatile("" : "+r"(x), "+r"(y));
			acc += x * y;
		}
	}
	return acc;
}

static __attribute__((noinline))
int32_t dot_armv5te_dsp(const int16_t *a, const int16_t *b, int n, int reps)
{
	int32_t acc = 0;
	for (int r = 0; r < reps; r++) {
		for (int i = 0; i < n; i += 2) {
			uint32_t va = *(const uint32_t *)&a[i];
			uint32_t vb = *(const uint32_t *)&b[i];
			__asm__ volatile("smlabb %0, %1, %2, %0\n\t"
					 "smlatt %0, %1, %2, %0"
					 : "+r"(acc) : "r"(va), "r"(vb));
		}
	}
	return acc;
}

static int probe_jazelle_jidr(uint32_t *jidr_out)
{
	int pfd[2] = { -1, -1 };
	if (sc3(42 /* SYS_pipe */, (long)pfd, 0, 0) != 0)
		return -1;
	long pid = sc5(SYS_CLONE, SIGCHLD, 0, 0, 0, 0);
	if (pid < 0) {
		sc3(SYS_CLOSE, pfd[0], 0, 0);
		sc3(SYS_CLOSE, pfd[1], 0, 0);
		return (int)pid;
	}
	if (pid == 0) {
		unsigned int jidr = 0;
		sc3(SYS_CLOSE, pfd[0], 0, 0);
		__asm__ volatile("mrc p14, 7, %0, c0, c0, 0" : "=r"(jidr));
		sc3(SYS_WRITE, pfd[1], (long)&jidr, 4);
		sc3(SYS_CLOSE, pfd[1], 0, 0);
		sc3(SYS_EXIT, 0, 0, 0);
	}
	sc3(SYS_CLOSE, pfd[1], 0, 0);
	int st = 0;
	sc5(SYS_WAIT4, pid, (long)&st, 0, 0, 0);
	*jidr_out = 0;
	sc3(SYS_READ, pfd[0], (long)jidr_out, 4);
	sc3(SYS_CLOSE, pfd[0], 0, 0);
	return st;
}

static int run_child_insn_probe(int mode)
{
	long pid = sc5(SYS_CLONE, SIGCHLD, 0, 0, 0, 0);
	if (pid < 0)
		return (int)pid;
	if (pid == 0) {
		if (mode == 1) {
			/* BXJ jump to ARM fallback label (behaves as BX when JMCR.JE==0). */
			int ok = 0;
			__asm__ volatile(
				"adr r12, 1f\n\t"
				".word 0xe12fff2c\n\t" /* bxj r12 */
				"b 2f\n"
				"1: mov %0, #1\n"
				"2:\n"
				: "+r"(ok) : : "r12", "cc");
			sc3(SYS_EXIT, ok ? 0 : 99, 0, 0);
		}
		sc3(SYS_EXIT, 98, 0, 0);
	}
	int st = 0;
	sc5(SYS_WAIT4, pid, (long)&st, 0, 0, 0);
	return st;
}
