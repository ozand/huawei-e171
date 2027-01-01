/*
 * e171_edgecoder.c — Zero-float, zero-libm ARMv5TE DeBERTa-v2 encoder engine.
 * Supports EENC v1 (INT8, INT4 nibble-packed, BitNet5 base-3 5 trits/byte)
 * and EEMB v1 microSD pread() factorized token embeddings.
 *
 * Build (ARMv5TE):
 *   arm-linux-gnueabi-gcc -O2 -Wall -Wextra -Werror \
 *     -march=armv5te -mtune=arm926ej-s -static e171_edgecoder.c -o e171-edgecoder
 */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EEMB_MAGIC   0x45454D42u
#define EENC_MAGIC   0x45454E43u
#define EENC_VERSION 1u
#define MODE_INT8      0u
#define MODE_INT4      1u
#define MODE_BITNET_T5 2u

typedef struct {
    uint32_t magic, version, mode, n_layers;
    uint32_t hidden_size, emb_dim, n_heads, inter_size;
    uint32_t pos_buckets, rel_rows, max_seq_len, flags;
} EencHeader;

typedef struct {
    uint32_t in_dim, out_dim, mode, stride_bytes;
    const int32_t *row_scale_q24;
    const uint8_t *data;
} ELinear;

typedef struct {
    ELinear q, k, v, o;
    const int32_t *bq, *bk, *bv, *bo;
    const int32_t *attn_ln_w, *attn_ln_b;
    ELinear up, dn;
    const int32_t *bup, *bdn;
    const int32_t *ffn_ln_w, *ffn_ln_b;
} ELayer;

typedef struct {
    EencHeader cfg;
    uint8_t *raw;
    int emb_fd;
    uint32_t emb_vocab, emb_dim, emb_stride;
    int32_t emb_scale_q24;
    ELinear embed_proj, rel_emb;
    const int32_t *emb_ln_w, *emb_ln_b;
    const int32_t *enc_ln_w, *enc_ln_b;
    ELayer *layers;
} EModel;

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}


static inline int32_t mul_q16(int32_t a, int32_t b) {
    return (int32_t)(((int64_t)a * (int64_t)b) >> 16);
}

static uint32_t isqrt_u64(uint64_t x) {
    if (x == 0) return 0;
    uint64_t r = 1ULL << 31;
    uint64_t bit = 1ULL << 62;
    uint64_t res = 0;
    while (bit > x) bit >>= 2;
    while (bit != 0) {
        if (x >= res + bit) { x -= res + bit; res = (res >> 1) + bit; }
        else { res >>= 1; }
        bit >>= 2;
    }
    (void)r;
    return (uint32_t)res;
}

static long read_mem_kb(const char *key) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char line[128];
    long val = -1;
    size_t kl = strlen(key);
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, kl) == 0) { val = strtol(line + kl, NULL, 10); break; }
    }
    fclose(f);
    return val;
}

/* Fixed-point exp(-x) for x >= 0 in Q16.16 using range reduction x = k*ln2 + r. */
static int32_t exp_neg_q16(int32_t x) {
    if (x <= 0) return 65536;
    if (x >= 11 * 65536) return 0;
    const int32_t LN2 = 45426; /* 0.693147 * 65536 */
    int32_t k = x / LN2;
    int32_t r = x - k * LN2;
    /* 4-term Taylor for exp(-r), r in [0, ln2) */
    int64_t y = 65536;
    y -= r;
    int64_t r2 = ((int64_t)r * r) >> 16;
    y += r2 / 2;
    int64_t r3 = (r2 * r) >> 16;
    y -= r3 / 6;
    int64_t r4 = (r3 * r) >> 16;
    y += r4 / 24;
    if (y < 0) y = 0;
    return (int32_t)(y >> k);
}

/* Fast fixed-point sigmoid(x) in Q16.16. */
static int32_t sigmoid_q16(int32_t x) {
    if (x >= 0) {
        int32_t e = exp_neg_q16(x);
        return (int32_t)(((int64_t)65536 << 16) / (65536 + e));
    }
    int32_t e = exp_neg_q16(-x);
    return (int32_t)(((int64_t)e << 16) / (65536 + e));
}

/* GELU approximation: x * sigmoid(1.702 * x) in Q16.16 (max err < 0.015, zero libm). */
static int32_t gelu_q16(int32_t x) {
    if (x <= -6 * 65536) return 0;
    if (x >= 6 * 65536) return x;
    int32_t t = mul_q16(x, 111542); /* 1.702 * 65536 */
    return mul_q16(x, sigmoid_q16(t));
}

static void layernorm_q16(int32_t *out, const int32_t *x, const int32_t *w, const int32_t *b, uint32_t n) {
    int64_t sum = 0;
    for (uint32_t i = 0; i < n; i++) sum += x[i];
    int32_t mean = (int32_t)(sum / (int64_t)n);
    uint64_t vsum = 0;
    for (uint32_t i = 0; i < n; i++) {
        int64_t d = (int64_t)x[i] - mean;
        vsum += (uint64_t)(d * d);
    }
    uint64_t var = vsum / n; /* Q32 */
    uint32_t std_q16 = isqrt_u64(var + 430ULL); /* eps ~ 1e-7 * 2^32 */
    if (std_q16 == 0) std_q16 = 1;
    int32_t inv_std_q16 = (int32_t)(((int64_t)65536 << 16) / (int64_t)std_q16);
    for (uint32_t i = 0; i < n; i++) {
        int32_t norm = mul_q16(x[i] - mean, inv_std_q16);
        out[i] = mul_q16(norm, w[i]) + b[i];
    }
}

static int32_t quant_act_i8(const int32_t *x, int8_t *xq, uint32_t n) {
    int32_t mx = 0;
    for (uint32_t i = 0; i < n; i++) {
        int32_t a = x[i] < 0 ? -x[i] : x[i];
        if (a > mx) mx = a;
    }
    if (mx < 1) { memset(xq, 0, n); return 1; }
    int32_t scale_q16 = (mx + 126) / 127;
    if (scale_q16 < 1) scale_q16 = 1;
    for (uint32_t i = 0; i < n; i++) {
        int32_t v = (int32_t)((x[i] + (x[i] >= 0 ? scale_q16 / 2 : -scale_q16 / 2)) / scale_q16);
        if (v > 127) v = 127;
        else if (v < -127) v = -127;
        xq[i] = (int8_t)v;
    }
    return scale_q16;
}


static int32_t INT4_PAIR_LUT[256];
static uint8_t BASE3_LUT[243][5];
static int g_luts_ready = 0;

static void init_luts(void) {
    if (g_luts_ready) return;
    for (int b = 0; b < 256; b++) {
        int32_t w0 = (int32_t)(int16_t)((b & 0x0F) - 8);
        int32_t w1 = (int32_t)(int16_t)(((b >> 4) & 0x0F) - 8);
        INT4_PAIR_LUT[b] = (w0 & 0xFFFF) | (w1 << 16);
    }
    for (int b = 0; b < 243; b++) {
        int v = b;
        for (int k = 0; k < 5; k++) { BASE3_LUT[b][k] = (uint8_t)(v % 3); v /= 3; }
    }
    g_luts_ready = 1;
}

static void build_tmac_lut_5(int32_t tbl[243], int32_t x0, int32_t x1, int32_t x2, int32_t x3, int32_t x4) {
    int32_t v0[3] = { -x0, 0, x0 };
    int32_t v1[3] = { -x1, 0, x1 };
    int32_t v2[3] = { -x2, 0, x2 };
    int32_t v3[3] = { -x3, 0, x3 };
    int32_t v4[3] = { -x4, 0, x4 };
    int idx = 0;
    for (int d4 = 0; d4 < 3; d4++) {
        int32_t s4 = v4[d4];
        for (int d3 = 0; d3 < 3; d3++) {
            int32_t s3 = s4 + v3[d3];
            for (int d2 = 0; d2 < 3; d2++) {
                int32_t s2 = s3 + v2[d2];
                for (int d1 = 0; d1 < 3; d1++) {
                    int32_t s1 = s2 + v1[d1];
                    tbl[idx++] = s1 + v0[0];
                    tbl[idx++] = s1 + v0[1];
                    tbl[idx++] = s1 + v0[2];
                }
            }
        }
    }
}

#if defined(__ARM_FEATURE_DSP)
static inline int32_t smlabb(int32_t acc, int32_t a, int32_t b) {
    __asm__("smlabb %0, %1, %2, %3" : "=r"(acc) : "r"(a), "r"(b), "0"(acc));
    return acc;
}
static inline int32_t smlatt(int32_t acc, int32_t a, int32_t b) {
    __asm__("smlatt %0, %1, %2, %3" : "=r"(acc) : "r"(a), "r"(b), "0"(acc));
    return acc;
}
#endif

static inline int32_t descale_q24_q16(int32_t acc, int32_t w_scale_q24, int32_t x_scale_q16) {
    int32_t pair_q24 = (int32_t)(((int64_t)w_scale_q24 * (int64_t)x_scale_q16) >> 16);
    return (int32_t)(((int64_t)acc * (int64_t)pair_q24) >> 8);
}

#define TMAC_TILE 16
static int32_t TMAC_LUT[TMAC_TILE][243];

static void matmul_linear_q16(int32_t *out, const int8_t *xq, int32_t xs_q16,
                              const int32_t *bias, const ELinear *l) {
    const uint32_t in_d = l->in_dim, out_d = l->out_dim;
    if (l->mode == MODE_BITNET_T5) {
        uint32_t n_grp = (in_d + 4u) / 5u;
        for (uint32_t g0 = 0; g0 < n_grp; g0 += TMAC_TILE) {
            uint32_t ng = n_grp - g0; if (ng > TMAC_TILE) ng = TMAC_TILE;
            for (uint32_t k = 0; k < ng; k++) {
                uint32_t base = (g0 + k) * 5u;
                build_tmac_lut_5(TMAC_LUT[k],
                    (base + 0 < in_d) ? xq[base + 0] : 0,
                    (base + 1 < in_d) ? xq[base + 1] : 0,
                    (base + 2 < in_d) ? xq[base + 2] : 0,
                    (base + 3 < in_d) ? xq[base + 3] : 0,
                    (base + 4 < in_d) ? xq[base + 4] : 0);
            }
            for (uint32_t r = 0; r < out_d; r++) {
                const uint8_t *wr = l->data + (size_t)r * l->stride_bytes + g0;
                int32_t acc = (g0 == 0) ? 0 : out[r];
                uint32_t k = 0;
                for (; k + 3u < ng; k += 4u) {
                    acc += TMAC_LUT[k + 0][wr[k + 0]] + TMAC_LUT[k + 1][wr[k + 1]]
                         + TMAC_LUT[k + 2][wr[k + 2]] + TMAC_LUT[k + 3][wr[k + 3]];
                }
                for (; k < ng; k++) acc += TMAC_LUT[k][wr[k]];
                out[r] = acc;
            }
        }
        for (uint32_t r = 0; r < out_d; r++) {
            out[r] = descale_q24_q16(out[r], l->row_scale_q24[r], xs_q16) + (bias ? bias[r] : 0);
        }
        return;
    }
    if (l->mode == MODE_INT4) {
        uint32_t np = in_d >> 1;
#if defined(__ARM_FEATURE_DSP)
        int32_t xp[1024]; /* max inter_size=1536 -> 768 pairs */
        for (uint32_t j = 0; j < np; j++) {
            xp[j] = ((int32_t)(int16_t)xq[j * 2u] & 0xFFFF) | ((int32_t)(int16_t)xq[j * 2u + 1u] << 16);
        }
#endif
        for (uint32_t r = 0; r < out_d; r++) {
            const uint8_t *wr = l->data + (size_t)r * l->stride_bytes;
            int32_t acc = 0;
            uint32_t j = 0;
#if defined(__ARM_FEATURE_DSP)
            const uint32_t *wr32 = (const uint32_t *)wr;
            for (; j + 3u < np; j += 4u) {
                uint32_t w4 = wr32[j >> 2];
                int32_t w0 = INT4_PAIR_LUT[w4 & 0xFFu];
                int32_t w1 = INT4_PAIR_LUT[(w4 >> 8) & 0xFFu];
                int32_t w2 = INT4_PAIR_LUT[(w4 >> 16) & 0xFFu];
                int32_t w3 = INT4_PAIR_LUT[w4 >> 24];
                int32_t x0 = xp[j + 0], x1 = xp[j + 1], x2 = xp[j + 2], x3 = xp[j + 3];
                acc = smlabb(acc, w0, x0); acc = smlatt(acc, w0, x0);
                acc = smlabb(acc, w1, x1); acc = smlatt(acc, w1, x1);
                acc = smlabb(acc, w2, x2); acc = smlatt(acc, w2, x2);
                acc = smlabb(acc, w3, x3); acc = smlatt(acc, w3, x3);
            }
            for (; j < np; j++) {
                int32_t w0 = INT4_PAIR_LUT[wr[j]];
                acc = smlabb(acc, w0, xp[j]); acc = smlatt(acc, w0, xp[j]);
            }
#else
            for (; j < np; j++) {
                int32_t w0 = INT4_PAIR_LUT[wr[j]];
                acc += (int32_t)(int16_t)(w0 & 0xFFFF) * xq[j * 2u]
                     + (int32_t)(int16_t)(w0 >> 16) * xq[j * 2u + 1u];
            }
#endif
            if (in_d & 1u) acc += (int32_t)(int16_t)(INT4_PAIR_LUT[wr[np]] & 0xFFFF) * xq[in_d - 1u];
            out[r] = descale_q24_q16(acc, l->row_scale_q24[r], xs_q16) + (bias ? bias[r] : 0);
        }
        return;
    }
    for (uint32_t r = 0; r < out_d; r++) {
        const int8_t *wr = (const int8_t *)(l->data + (size_t)r * l->stride_bytes);
        int32_t acc = 0;
        uint32_t j = 0;
#if defined(__ARM_FEATURE_DSP)
        for (; j + 1u < in_d; j += 2u) {
            int32_t wp = ((int32_t)(int16_t)wr[j] & 0xFFFF) | ((int32_t)(int16_t)wr[j + 1u] << 16);
            int32_t xp = ((int32_t)(int16_t)xq[j] & 0xFFFF) | ((int32_t)(int16_t)xq[j + 1u] << 16);
            acc = smlabb(acc, wp, xp);
            acc = smlatt(acc, wp, xp);
        }
#endif
        for (; j < in_d; j++) acc += (int32_t)wr[j] * (int32_t)xq[j];
        out[r] = descale_q24_q16(acc, l->row_scale_q24[r], xs_q16) + (bias ? bias[r] : 0);
    }
}


static int parse_linear(const uint8_t **cur, const uint8_t *end, ELinear *l) {
    if ((size_t)(end - *cur) < 16u) return -1;
    memcpy(&l->in_dim, *cur, 4); *cur += 4;
    memcpy(&l->out_dim, *cur, 4); *cur += 4;
    memcpy(&l->mode, *cur, 4); *cur += 4;
    memcpy(&l->stride_bytes, *cur, 4); *cur += 4;
    size_t sb = (size_t)l->out_dim * 4u;
    size_t db = (size_t)l->out_dim * l->stride_bytes;
    if ((size_t)(end - *cur) < sb + db) return -1;
    l->row_scale_q24 = (const int32_t *)(*cur); *cur += sb;
    l->data = *cur; *cur += db;
    return 0;
}

static int parse_vec(const uint8_t **cur, const uint8_t *end, uint32_t n, const int32_t **out) {
    size_t b = (size_t)n * 4u;
    if ((size_t)(end - *cur) < b) return -1;
    *out = (const int32_t *)(*cur); *cur += b;
    return 0;
}

static void free_model(EModel *m) {
    if (m->emb_fd >= 0) close(m->emb_fd);
    free(m->layers);
    free(m->raw);
    memset(m, 0, sizeof(*m));
    m->emb_fd = -1;
}

static int load_eemb(const char *path, EModel *m) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    uint32_t hdr[4];
    if (pread(fd, hdr, sizeof(hdr), 0) != (ssize_t)sizeof(hdr) || hdr[0] != EEMB_MAGIC) {
        close(fd); return -2;
    }
    m->emb_fd = fd;
    m->emb_vocab = hdr[1];
    m->emb_dim = hdr[2];
    m->emb_scale_q24 = (int32_t)hdr[3];
    m->emb_stride = (m->emb_dim + 3u) & ~3u;
    return 0;
}

static int load_eenc(const char *path, const char *emb_path, EModel *m) {
    memset(m, 0, sizeof(*m));
    m->emb_fd = -1;
    init_luts();
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < (long)sizeof(EencHeader)) { fclose(f); return -2; }
    m->raw = (uint8_t *)malloc((size_t)sz);
    if (!m->raw) { fclose(f); return -3; }
    if (fread(m->raw, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free_model(m); return -4; }
    fclose(f);
    const uint8_t *cur = m->raw, *end = m->raw + (size_t)sz;
    memcpy(&m->cfg, cur, sizeof(EencHeader)); cur += sizeof(EencHeader);
    if (m->cfg.magic != EENC_MAGIC || m->cfg.version != EENC_VERSION ||
        m->cfg.n_layers == 0 || m->cfg.n_heads == 0 ||
        (m->cfg.hidden_size % m->cfg.n_heads) != 0) {
        free_model(m); return -5;
    }
    uint32_t h = m->cfg.hidden_size, inter = m->cfg.inter_size;
    if (parse_linear(&cur, end, &m->embed_proj) != 0 ||
        parse_vec(&cur, end, h, &m->emb_ln_w) != 0 ||
        parse_vec(&cur, end, h, &m->emb_ln_b) != 0 ||
        parse_linear(&cur, end, &m->rel_emb) != 0 ||
        parse_vec(&cur, end, h, &m->enc_ln_w) != 0 ||
        parse_vec(&cur, end, h, &m->enc_ln_b) != 0) {
        free_model(m); return -6;
    }
    m->layers = (ELayer *)calloc(m->cfg.n_layers, sizeof(ELayer));
    if (!m->layers) { free_model(m); return -7; }
    for (uint32_t l = 0; l < m->cfg.n_layers; l++) {
        ELayer *ly = &m->layers[l];
        if (parse_linear(&cur, end, &ly->q) != 0 || parse_vec(&cur, end, h, &ly->bq) != 0 ||
            parse_linear(&cur, end, &ly->k) != 0 || parse_vec(&cur, end, h, &ly->bk) != 0 ||
            parse_linear(&cur, end, &ly->v) != 0 || parse_vec(&cur, end, h, &ly->bv) != 0 ||
            parse_linear(&cur, end, &ly->o) != 0 || parse_vec(&cur, end, h, &ly->bo) != 0 ||
            parse_vec(&cur, end, h, &ly->attn_ln_w) != 0 || parse_vec(&cur, end, h, &ly->attn_ln_b) != 0 ||
            parse_linear(&cur, end, &ly->up) != 0 || parse_vec(&cur, end, inter, &ly->bup) != 0 ||
            parse_linear(&cur, end, &ly->dn) != 0 || parse_vec(&cur, end, h, &ly->bdn) != 0 ||
            parse_vec(&cur, end, h, &ly->ffn_ln_w) != 0 || parse_vec(&cur, end, h, &ly->ffn_ln_b) != 0) {
            free_model(m); return -8;
        }
    }
    if (emb_path && strcmp(emb_path, "-") != 0) {
        if (load_eemb(emb_path, m) != 0) { free_model(m); return -9; }
    }
    return 0;
}


static int32_t scale_att_q16(uint32_t hd) {
    /* 1 / sqrt(3 * hd) in Q16.16 via integer sqrt */
    uint32_t d = isqrt_u64((uint64_t)(3u * hd) * 65536ULL * 65536ULL);
    if (d == 0) return 65536;
    return (int32_t)(((int64_t)65536 << 16) / (int64_t)d);
}

static int forward_encoder(const EModel *m, const uint32_t *ids, uint32_t n,
                           int32_t *pooled_out, uint64_t *emb_us_out) {
    const uint32_t h = m->cfg.hidden_size, ed = m->cfg.emb_dim;
    const uint32_t nh = m->cfg.n_heads, hd = h / nh, inter = m->cfg.inter_size;
    const uint32_t pb = m->cfg.pos_buckets;
    const uint32_t span = (n > 0) ? (2u * n - 1u) : 1u; /* rel_pos in [-(n-1)..+(n-1)] */
    const uint32_t rbase = (pb >= n - 1u) ? (pb - (n - 1u)) : 0u;
    if (n == 0 || n > m->cfg.max_seq_len || span > m->cfg.rel_rows) return -1;

    int32_t *x   = (int32_t *)malloc((size_t)n * h * 4u);
    int32_t *tmp = (int32_t *)malloc((size_t)n * h * 4u);
    int32_t *q   = (int32_t *)malloc((size_t)n * h * 4u);
    int32_t *k   = (int32_t *)malloc((size_t)n * h * 4u);
    int32_t *v   = (int32_t *)malloc((size_t)n * h * 4u);
    int32_t *rel = (int32_t *)malloc((size_t)span * h * 4u);
    int32_t *rk  = (int32_t *)malloc((size_t)span * h * 4u);
    int32_t *rq  = (int32_t *)malloc((size_t)span * h * 4u);
    int32_t *ffn = (int32_t *)malloc((size_t)inter * 4u);
    int32_t *sc  = (int32_t *)malloc((size_t)n * 4u);
    int8_t  *xq  = (int8_t *)malloc((size_t)(inter > h ? inter : h));
    if (!x || !tmp || !q || !k || !v || !rel || !rk || !rq || !ffn || !sc || !xq) {
        free(x); free(tmp); free(q); free(k); free(v); free(rel); free(rk); free(rq); free(ffn); free(sc); free(xq);
        return -2;
    }

    uint64_t t0 = now_us();
    int8_t *erow = (int8_t *)malloc(m->emb_fd >= 0 ? m->emb_stride : ed);
    for (uint32_t i = 0; i < n; i++) {
        if (m->emb_fd >= 0 && ids[i] < m->emb_vocab) {
            off_t off = 16 + (off_t)ids[i] * (off_t)m->emb_stride;
            if (pread(m->emb_fd, erow, m->emb_stride, off) != (ssize_t)m->emb_stride) memset(erow, 0, ed);
            int32_t e_q16 = m->emb_scale_q24 >> 8; /* Q24 -> Q16 */
            if (e_q16 < 1) e_q16 = 1;
            matmul_linear_q16(tmp + (size_t)i * h, erow, e_q16, NULL, &m->embed_proj);
        } else {
            for (uint32_t j = 0; j < ed; j++) erow[j] = (int8_t)((int32_t)((ids[i] * 31u + j * 17u) % 63u) - 31);
            matmul_linear_q16(tmp + (size_t)i * h, erow, 1024, NULL, &m->embed_proj);
        }
        layernorm_q16(x + (size_t)i * h, tmp + (size_t)i * h, m->emb_ln_w, m->emb_ln_b, h);
    }
    free(erow);
    if (emb_us_out) *emb_us_out = now_us() - t0;

    /* Extract and LayerNorm ONLY the active [rbase .. rbase + span - 1] relative rows */
    for (uint32_t s = 0; s < span; s++) {
        uint32_t row = rbase + s;
        if (row >= m->rel_emb.out_dim) row = m->rel_emb.out_dim - 1u;
        const int8_t *wr = (const int8_t *)(m->rel_emb.data + (size_t)row * m->rel_emb.stride_bytes);
        int32_t rs_q24 = m->rel_emb.row_scale_q24[row];
        for (uint32_t j = 0; j < h; j++) sc[0] = 0, tmp[j] = (int32_t)(((int64_t)wr[j] * rs_q24) >> 8);
        layernorm_q16(rel + (size_t)s * h, tmp, m->enc_ln_w, m->enc_ln_b, h);
    }

    const int32_t att_scale = scale_att_q16(hd);
    const uint32_t loop_count = (m->cfg.flags & 0xFFu) ? (m->cfg.flags & 0xFFu) : 1u;
    const uint32_t loop_style = (m->cfg.flags >> 8) & 1u; /* 0=block, 1=stack */
    const uint32_t total_steps = m->cfg.n_layers * loop_count;
    for (uint32_t step = 0; step < total_steps; step++) {
        uint32_t l = loop_style ? (step % m->cfg.n_layers) : (step / loop_count);
        const ELayer *ly = &m->layers[l];
        for (uint32_t i = 0; i < n; i++) {
            int32_t xs = quant_act_i8(x + (size_t)i * h, xq, h);
            matmul_linear_q16(q + (size_t)i * h, xq, xs, ly->bq, &ly->q);
            matmul_linear_q16(k + (size_t)i * h, xq, xs, ly->bk, &ly->k);
            matmul_linear_q16(v + (size_t)i * h, xq, xs, ly->bv, &ly->v);
        }
        for (uint32_t s = 0; s < span; s++) {
            int32_t rs = quant_act_i8(rel + (size_t)s * h, xq, h);
            matmul_linear_q16(rk + (size_t)s * h, xq, rs, ly->bk, &ly->k);
            matmul_linear_q16(rq + (size_t)s * h, xq, rs, ly->bq, &ly->q);
        }
        for (uint32_t i = 0; i < n; i++) {
            int32_t *ctx_i = tmp + (size_t)i * h;
            for (uint32_t hd_i = 0; hd_i < nh; hd_i++) {
                const int32_t *qi = q + (size_t)i * h + hd_i * hd;
                int32_t mx = -2147483647;
                for (uint32_t j = 0; j < n; j++) {
                    const int32_t *kj = k + (size_t)j * h + hd_i * hd;
                    int32_t c2p_s = (int32_t)(n - 1u) + ((int32_t)i - (int32_t)j);
                    int32_t p2c_s = (int32_t)(n - 1u) - ((int32_t)i - (int32_t)j);
                    const int32_t *rkj = rk + (size_t)c2p_s * h + hd_i * hd;
                    const int32_t *rqj = rq + (size_t)p2c_s * h + hd_i * hd;
                    int64_t a0 = 0, a1 = 0, a2 = 0;
                    for (uint32_t d = 0; d < hd; d++) {
                        a0 += (int64_t)qi[d] * kj[d];
                        a1 += (int64_t)qi[d] * rkj[d];
                        a2 += (int64_t)kj[d] * rqj[d];
                    }
                    sc[j] = mul_q16((int32_t)((a0 + a1 + a2) >> 16), att_scale);
                    if (sc[j] > mx) mx = sc[j];
                }
                int64_t esum = 0;
                for (uint32_t j = 0; j < n; j++) { sc[j] = exp_neg_q16(mx - sc[j]); esum += sc[j]; }
                if (esum < 1) esum = 1;
                for (uint32_t j = 0; j < n; j++) sc[j] = (int32_t)(((int64_t)sc[j] << 16) / esum);
                for (uint32_t d = 0; d < hd; d++) {
                    int64_t acc = 0;
                    for (uint32_t j = 0; j < n; j++) acc += (int64_t)sc[j] * v[(size_t)j * h + hd_i * hd + d];
                    ctx_i[hd_i * hd + d] = (int32_t)(acc >> 16);
                }
            }
        }
        for (uint32_t i = 0; i < n; i++) {
            int32_t xs = quant_act_i8(tmp + (size_t)i * h, xq, h);
            matmul_linear_q16(ffn, xq, xs, ly->bo, &ly->o);
            for (uint32_t j = 0; j < h; j++) ffn[j] += x[(size_t)i * h + j];
            layernorm_q16(x + (size_t)i * h, ffn, ly->attn_ln_w, ly->attn_ln_b, h);

            int32_t fs = quant_act_i8(x + (size_t)i * h, xq, h);
            matmul_linear_q16(ffn, xq, fs, ly->bup, &ly->up);
            for (uint32_t j = 0; j < inter; j++) ffn[j] = gelu_q16(ffn[j]);
            int32_t gs = quant_act_i8(ffn, xq, inter);
            matmul_linear_q16(tmp + (size_t)i * h, xq, gs, ly->bdn, &ly->dn);
            for (uint32_t j = 0; j < h; j++) tmp[(size_t)i * h + j] += x[(size_t)i * h + j];
            layernorm_q16(x + (size_t)i * h, tmp + (size_t)i * h, ly->ffn_ln_w, ly->ffn_ln_b, h);
        }
    }
    for (uint32_t j = 0; j < h; j++) {
        int64_t sum = 0;
        for (uint32_t i = 0; i < n; i++) sum += x[(size_t)i * h + j];
        pooled_out[j] = (int32_t)(sum / (int64_t)n);
    }
    free(x); free(tmp); free(q); free(k); free(v); free(rel); free(rk); free(rq); free(ffn); free(sc); free(xq);
    return 0;
}


int main(int argc, char **argv) {
    if (argc >= 5 && strcmp(argv[1], "--embed") == 0) {
        EModel m;
        if (load_eenc(argv[2], argv[3], &m) != 0) { fprintf(stderr, "load failed\n"); return 1; }
        uint32_t ids[64];
        uint32_t n = 0;
        char *p = strtok(argv[4], ",");
        while (p && n < 64) { ids[n++] = (uint32_t)strtoul(p, NULL, 10); p = strtok(NULL, ","); }
        int32_t *out = (int32_t *)malloc((size_t)m.cfg.hidden_size * 4u);
        uint64_t emb_us = 0, t0 = now_us();
        int rc = forward_encoder(&m, ids, n, out, &emb_us);
        uint64_t dt = now_us() - t0;
        if (rc != 0) { fprintf(stderr, "fwd failed rc=%d\n", rc); free(out); free_model(&m); return 1; }
        printf("EMB_OK n=%u h=%u total_us=%llu emb_us=%llu mem_free_kb=%ld|VEC=",
               n, m.cfg.hidden_size, (unsigned long long)dt, (unsigned long long)emb_us, read_mem_kb("MemFree:"));
        for (uint32_t j = 0; j < m.cfg.hidden_size; j++) printf("%s%d", j ? "," : "", out[j]);
        putchar('\n');
        free(out); free_model(&m);
        return 0;
    }
    if (argc == 6 && strcmp(argv[1], "--bench") == 0) {
        long mf0 = read_mem_kb("MemFree:");
        EModel m;
        if (load_eenc(argv[2], argv[3], &m) != 0) { fprintf(stderr, "load failed\n"); return 1; }
        long mf1 = read_mem_kb("MemFree:");
        uint32_t n = (uint32_t)atoi(argv[4]);
        int iters = atoi(argv[5]);
        if (n == 0 || n > 64) n = 16;
        uint32_t ids[64];
        for (uint32_t i = 0; i < n; i++) ids[i] = (i == 0) ? 1u : (i + 1u == n ? 2u : 100u + i * 37u);
        int32_t *out = (int32_t *)malloc((size_t)m.cfg.hidden_size * 4u);
        uint64_t emb_tot = 0, t0 = now_us();
        for (int it = 0; it < iters; it++) {
            uint64_t eu = 0;
            if (forward_encoder(&m, ids, n, out, &eu) != 0) { free(out); free_model(&m); return 1; }
            emb_tot += eu;
        }
        uint64_t dt = now_us() - t0;
        printf("ENC_BENCH mode=%u layers=%u n=%u iters=%d total_us=%llu per_req_us=%llu emb_us=%llu mf0_kb=%ld mf1_kb=%ld sink=%d\n",
               m.cfg.mode, m.cfg.n_layers, n, iters,
               (unsigned long long)dt, (unsigned long long)(dt / (uint64_t)iters),
               (unsigned long long)(emb_tot / (uint64_t)iters), mf0, mf1, out[0]);
        free(out); free_model(&m);
        return 0;
    }
    fprintf(stderr, "Usage:\n  %s --embed <model.bin> <emb.bin|-> <id0,id1,...>\n  %s --bench <model.bin> <emb.bin|-> <n_toks> <iters>\n", argv[0], argv[0]);
    return 2;
}
