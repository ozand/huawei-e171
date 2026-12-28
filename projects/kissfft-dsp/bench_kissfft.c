// SPDX-License-Identifier: MIT
/* Fixed-point Q15 (int16_t) vs soft-float FFT benchmark using kissfft on ARMv5TE. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifdef USE_Q15
#define kiss_fft_scalar int16_t
#define FIXED_POINT 16
#else
#define kiss_fft_scalar float
#endif
#include "kiss_fft.h"

#define NFFT 256
#define TARGET_BIN 17
#define ITERS 200

static uint64_t now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000ULL);
}

int main(void)
{
	kiss_fft_cfg cfg = kiss_fft_alloc(NFFT, 0, NULL, NULL);
	kiss_fft_cpx in[NFFT], out[NFFT];
	int i, it, peak_bin = 0;
	int64_t peak_mag = -1;
	uint64_t t0, t1;

	if (!cfg) {
		fprintf(stderr, "kiss_fft_alloc failed\n");
		return 1;
	}
	for (i = 0; i < NFFT; i++) {
		double s = sin(2.0 * 3.14159265358979323846 * TARGET_BIN * i / NFFT);
#ifdef USE_Q15
		in[i].r = (int16_t)(s * 16000.0);
		in[i].i = 0;
#else
		in[i].r = (float)s;
		in[i].i = 0.0f;
#endif
	}
	/* Warmup + correctness check */
	kiss_fft(cfg, in, out);
	for (i = 0; i < NFFT / 2; i++) {
		int64_t re = (int64_t)out[i].r;
		int64_t im = (int64_t)out[i].i;
#ifndef USE_Q15
		int64_t mag = (int64_t)((double)out[i].r * out[i].r + (double)out[i].i * out[i].i);
#else
		int64_t mag = re * re + im * im;
#endif
		if (mag > peak_mag) {
			peak_mag = mag;
			peak_bin = i;
		}
	}
	t0 = now_us();
	for (it = 0; it < ITERS; it++)
		kiss_fft(cfg, in, out);
	t1 = now_us();
	printf("MODE=%s NFFT=%d ITERS=%d PEAK_BIN=%d EXPECT=%d MATCH=%d TOTAL_US=%llu PER_FFT_US=%llu\n",
#ifdef USE_Q15
	       "Q15",
#else
	       "FLOAT",
#endif
	       NFFT, ITERS, peak_bin, TARGET_BIN, peak_bin == TARGET_BIN,
	       (unsigned long long)(t1 - t0),
	       (unsigned long long)((t1 - t0) / ITERS));
	free(cfg);
	return peak_bin == TARGET_BIN ? 0 : 2;
}
