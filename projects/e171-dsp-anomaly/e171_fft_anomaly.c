#define _POSIX_C_SOURCE 200809L
#include "kiss_fft.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NFFT         256
#define HALF_BINS    128
#define N_BANDS      8
#define EANM_MAGIC   0x45414E4Du
#define EANM_VERSION 1u
#define MAX_DIM      64u
#define MAX_CLS      16u

typedef struct {
    uint32_t magic, version, in_dim, hidden_dim, n_classes, max_lbl;
} AnomHdr;

typedef struct {
    AnomHdr cfg;
    char *labels;
    int16_t *w1, *w2;
    int32_t *b1, *b2;
    uint8_t *raw;
} AnomModel;

static inline int32_t smlabb_i32(int32_t acc, int32_t a, int32_t b) {
#if defined(__ARM_FEATURE_DSP)
    __asm__ ("smlabb %0, %1, %2, %3" : "=r"(acc) : "r"(a), "r"(b), "0"(acc));
    return acc;
#else
    return acc + (int32_t)(int16_t)a * (int32_t)(int16_t)b;
#endif
}

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L);
}

static uint32_t isqrt_u32(uint32_t n) {
    uint32_t res = 0, bit = 1u << 30;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (n >= res + bit) { n -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}

static int load_model(const char *path, AnomModel *m) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < (long)sizeof(AnomHdr)) { fclose(f); return -2; }
    uint8_t *buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return -3; }
    fclose(f);
    memcpy(&m->cfg, buf, sizeof(AnomHdr));
    if (m->cfg.magic != EANM_MAGIC || m->cfg.version != EANM_VERSION ||
        m->cfg.in_dim != 12u || m->cfg.hidden_dim > MAX_DIM || m->cfg.n_classes > MAX_CLS) {
        free(buf); return -4;
    }
    size_t off = sizeof(AnomHdr);
    m->raw = buf;
    m->labels = (char *)(buf + off); off += (size_t)m->cfg.n_classes * m->cfg.max_lbl;
    m->w1 = (int16_t *)(buf + off); off += (size_t)m->cfg.hidden_dim * 12u * 2u;
    m->b1 = (int32_t *)(buf + off); off += (size_t)m->cfg.hidden_dim * 4u;
    m->w2 = (int16_t *)(buf + off); off += (size_t)m->cfg.n_classes * m->cfg.hidden_dim * 2u;
    m->b2 = (int32_t *)(buf + off);
    return 0;
}

static void extract_fft_features(const kiss_fft_cpx *out, int16_t feat[12]) {
    uint32_t bands[N_BANDS];
    memset(bands, 0, sizeof(bands));
    uint32_t max_mag = 0, sum_mag = 0, active_bands = 0;
    for (int k = 1; k < HALF_BINS; k++) {
        int32_t re = out[k].r, im = out[k].i;
        uint32_t mag = isqrt_u32((uint32_t)(re * re + im * im));
        int b = (k * N_BANDS) / HALF_BINS;
        if (b >= N_BANDS) b = N_BANDS - 1;
        bands[b] += mag;
        sum_mag += mag;
        if (mag > max_mag) max_mag = mag;
    }
    uint32_t b_min = 0xFFFFFFFFu, b_max = 0;
    for (int b = 0; b < N_BANDS; b++) {
        uint32_t v = bands[b] >> 2;
        if (v > 9000u) v = 9000u;
        feat[b] = (int16_t)v;
        if (bands[b] < b_min) b_min = bands[b];
        if (bands[b] > b_max) b_max = bands[b];
        if (bands[b] > 1200u) active_bands++;
    }
    uint32_t energy = sum_mag >> 4;
    uint32_t peak = max_mag;
    uint32_t flat = (b_max > 0) ? ((b_min * 8000u) / b_max) : 0;
    int32_t crest = (sum_mag > 0) ? (int32_t)((max_mag * 2000u) / (sum_mag / HALF_BINS + 1u)) : 0;
    (void)active_bands;
    feat[8]  = (int16_t)(energy > 9000u ? 9000u : energy);
    feat[9]  = (int16_t)(peak > 9000u ? 9000u : peak);
    feat[10] = (int16_t)(flat > 9000u ? 9000u : flat);
    feat[11] = (int16_t)(crest > 9000 ? 9000 : crest);
}

static int predict(const AnomModel *m, const int16_t *x) {
    int16_t h[MAX_DIM];
    for (uint32_t i = 0; i < m->cfg.hidden_dim; i++) {
        int32_t acc = m->b1[i];
        const int16_t *w = m->w1 + (size_t)i * 12u;
        for (uint32_t j = 0; j < 12u; j++) acc = smlabb_i32(acc, w[j], x[j]);
        int32_t y = acc >> 12;
        if (y > 32767) y = 32767;
        h[i] = (int16_t)(y > 0 ? y : 0);
    }
    int best = 0;
    int32_t best_sc = -2147483647;
    for (uint32_t c = 0; c < m->cfg.n_classes; c++) {
        int32_t acc = m->b2[c];
        const int16_t *w = m->w2 + (size_t)c * m->cfg.hidden_dim;
        for (uint32_t i = 0; i < m->cfg.hidden_dim; i++) acc = smlabb_i32(acc, w[i], h[i]);
        if (acc > best_sc) { best_sc = acc; best = (int)c; }
    }
    return best;
}

/* Integer sine table (period 256, amp 127) for zero-float waveform generation */
static int16_t sin_q15(uint32_t phase_idx) {
    /* Bhaskara-free triangle-sine approximation? Better exact 16-pt LUT? Use simple linear-interp 64-pt quarter-wave */
    static const int16_t q[17] = {
        0, 1608, 3212, 4808, 6393, 7962, 9512, 11039, 12539,
        14010, 15446, 16846, 18204, 19519, 20787, 22005, 23170
    };
    uint32_t idx = phase_idx & 63u;
    if (idx <= 16u) return q[idx];
    if (idx <= 32u) return q[32u - idx];
    if (idx <= 48u) return (int16_t)-q[idx - 32u];
    return (int16_t)-q[64u - idx];
}

static void fill_wave(kiss_fft_cpx in[NFFT], int cls, uint32_t seed) {
    uint32_t rng = seed;
    for (int i = 0; i < NFFT; i++) {
        rng = rng * 1664525u + 1013904223u;
        int32_t noise = (int32_t)((rng >> 20) & 0xFFFu) - 2048;
        int32_t s = 0;
        if (cls == 0) { /* normal: quiet multi-band background */
            s = (noise >> 1) + (sin_q15((uint32_t)i * 2u) >> 4);
        } else if (cls == 1) { /* tone_spike: strong narrowband sine */
            s = (noise >> 2) + (sin_q15((uint32_t)i * 4u) >> 1);
        } else if (cls == 2) { /* wideband_noise: high broadband floor */
            s = noise * 3;
        } else { /* signal_drop: near-zero silence */
            s = noise >> 4;
        }
        in[i].r = (int16_t)s;
        in[i].i = 0;
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <anomaly_fft.bin> [dump]\n", argv[0]);
        return 2;
    }
    int dump = (argc >= 3 && strcmp(argv[2], "dump") == 0);
    kiss_fft_cfg cfg = kiss_fft_alloc(NFFT, 0, NULL, NULL);
    if (!cfg) return 1;
    kiss_fft_cpx in[NFFT], out[NFFT];
    int16_t feat[12];
    if (dump) {
        static const char *names[4] = {"normal", "tone_spike", "wideband_noise", "signal_drop"};
        for (int c = 0; c < 4; c++) {
            for (int k = 0; k < 20; k++) {
                fill_wave(in, c, (uint32_t)(1000 + c * 97 + k * 31));
                kiss_fft(cfg, in, out);
                extract_fft_features(out, feat);
                printf("%s|", names[c]);
                for (int j = 0; j < 12; j++) printf("%s%d", j ? "," : "", feat[j]);
                putchar('\n');
            }
        }
        free(cfg);
        return 0;
    }
    AnomModel m;
    if (load_model(argv[1], &m) != 0) { free(cfg); fprintf(stderr, "load failed\n"); return 1; }
    static const char *names[4] = {"normal", "tone_spike", "wideband_noise", "signal_drop"};
    int ok = 0;
    uint64_t t_fft = 0, t_mlp = 0;
    for (int c = 0; c < 4; c++) {
        for (int k = 0; k < 10; k++) {
            fill_wave(in, c, (uint32_t)(9000 + c * 53 + k * 17));
            uint64_t t0 = now_us();
            kiss_fft(cfg, in, out);
            extract_fft_features(out, feat);
            uint64_t t1 = now_us();
            int pred = predict(&m, feat);
            uint64_t t2 = now_us();
            t_fft += t1 - t0;
            t_mlp += t2 - t1;
            if (strcmp(m.labels + (size_t)pred * m.cfg.max_lbl, names[c]) == 0) ok++;
        }
    }
    printf("FFT_ANOM_OK acc=%d/40 fft_feat_us=%llu mlp_us=%llu total_us=%llu\n",
           ok, (unsigned long long)(t_fft / 40ULL), (unsigned long long)(t_mlp / 40ULL),
           (unsigned long long)((t_fft + t_mlp) / 40ULL));
    free(m.raw);
    free(cfg);
    return 0;
}
