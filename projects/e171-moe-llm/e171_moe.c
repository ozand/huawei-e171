#define _POSIX_C_SOURCE 200809L
#include "e171_moe_format.h"
#include "e171_tok.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ---- Fixed-point primitives (zero float, zero libm) ---- */

static int8_t BITNET_LUT[256][4];
static int8_t BITNET5_LUT[256][5];

static void init_bitnet_lut(void) {
    static const int8_t map[4] = {0, 1, 0, -1};
    for (int b = 0; b < 256; b++) {
        BITNET_LUT[b][0] = map[(b >> 0) & 3];
        BITNET_LUT[b][1] = map[(b >> 2) & 3];
        BITNET_LUT[b][2] = map[(b >> 4) & 3];
        BITNET_LUT[b][3] = map[(b >> 6) & 3];
        if (b < 243) {
            int v = b;
            for (int k = 0; k < 5; k++) { BITNET5_LUT[b][k] = (int8_t)((v % 3) - 1); v /= 3; }
        } else {
            for (int k = 0; k < 5; k++) BITNET5_LUT[b][k] = 0;
        }
    }
}

static inline int32_t clamp_i32(int64_t v) {
    if (v > 2147483647LL) return 2147483647;
    if (v < -2147483647LL - 1LL) return -2147483647 - 1;
    return (int32_t)v;
}

static inline int32_t clamp_i8(int64_t v) {
    if (v > 127) return 127;
    if (v < -127) return -127;
    return (int32_t)v;
}

static uint64_t isqrt_u64(uint64_t n) {
    uint64_t res = 0;
    uint64_t bit = 1ULL << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

static inline int32_t smlabb_i32(int32_t acc, int32_t a, int32_t b) {
#if defined(__ARM_FEATURE_DSP)
    __asm__ ("smlabb %0, %1, %2, %3" : "=r"(acc) : "r"(a), "r"(b), "0"(acc));
    return acc;
#else
    return acc + (int32_t)(int16_t)a * (int32_t)(int16_t)b;
#endif
}

static inline int32_t smlabt_i32(int32_t acc, int32_t a, int32_t b) {
#if defined(__ARM_FEATURE_DSP)
    __asm__ ("smlabt %0, %1, %2, %3" : "=r"(acc) : "r"(a), "r"(b), "0"(acc));
    return acc;
#else
    return acc + (int32_t)(int16_t)a * (int32_t)(int16_t)(b >> 16);
#endif
}

/* Prepacked activation pairs (2 x int16_t per word) and scalar T-MAC LUT in D-cache */
#define TMAC_TILE_GROUPS 16u
#define MAX_PACKED_DIM   4096u
static int32_t X_PACKED[MAX_PACKED_DIM / 2] __attribute__((aligned(32)));
static int16_t TMAC_LUT[TMAC_TILE_GROUPS][256] __attribute__((aligned(32)));

static void pack_x_i16_pairs(const int8_t *xq, uint32_t in_dim, int32_t *xp) {
    uint32_t i = 0, j = 0;
    for (; i + 1 < in_dim; i += 2, j++) {
        xp[j] = (int32_t)((uint32_t)(uint16_t)(int16_t)xq[i] |
                          ((uint32_t)(uint16_t)(int16_t)xq[i + 1] << 16));
    }
}

static inline int32_t dot_i8_packed_x(const int8_t *wi, const int32_t *xp,
                                      const int8_t *xq, uint32_t in_dim) {
    int32_t acc = 0;
    uint32_t i = 0, j = 0;
    for (; i + 3 < in_dim; i += 4, j += 2) {
        int32_t w0 = wi[i], w1 = wi[i + 1], w2 = wi[i + 2], w3 = wi[i + 3];
        int32_t x01 = xp[j], x23 = xp[j + 1];
        acc = smlabb_i32(acc, w0, x01);
        acc = smlabt_i32(acc, w1, x01);
        acc = smlabb_i32(acc, w2, x23);
        acc = smlabt_i32(acc, w3, x23);
    }
    for (; i + 1 < in_dim; i += 2, j++) {
        int32_t w0 = wi[i], w1 = wi[i + 1];
        int32_t x01 = xp[j];
        acc = smlabb_i32(acc, w0, x01);
        acc = smlabt_i32(acc, w1, x01);
    }
    if (i < in_dim) acc += (int32_t)wi[i] * (int32_t)xq[i];
    return acc;
}

static void build_tmac_lut_4(int16_t *lut, int32_t x0, int32_t x1, int32_t x2, int32_t x3) {
    int32_t v0[4] = {0, x0, 0, -x0};
    int32_t v1[4] = {0, x1, 0, -x1};
    int32_t v2[4] = {0, x2, 0, -x2};
    int32_t v3[4] = {0, x3, 0, -x3};
    int idx = 0;
    for (int d = 0; d < 4; d++) {
        int32_t s3 = v3[d];
        for (int c = 0; c < 4; c++) {
            int32_t s23 = s3 + v2[c];
            for (int b = 0; b < 4; b++) {
                int32_t s123 = s23 + v1[b];
                lut[idx++] = (int16_t)(s123 + v0[0]);
                lut[idx++] = (int16_t)(s123 + v0[1]);
                lut[idx++] = (int16_t)(s123 + v0[2]);
                lut[idx++] = (int16_t)(s123 + v0[3]);
            }
        }
    }
}

/* Base-3: 5 trits/byte (3^5 = 243 <= 256), digit d = w + 1 -> {-x, 0, +x} */
static void build_tmac_lut_5(int16_t *lut, int32_t x0, int32_t x1, int32_t x2,
                             int32_t x3, int32_t x4) {
    int32_t v0[3] = {-x0, 0, x0};
    int32_t v1[3] = {-x1, 0, x1};
    int32_t v2[3] = {-x2, 0, x2};
    int32_t v3[3] = {-x3, 0, x3};
    int32_t v4[3] = {-x4, 0, x4};
    int idx = 0;
    for (int e = 0; e < 3; e++) {
        int32_t s4 = v4[e];
        for (int d = 0; d < 3; d++) {
            int32_t s34 = s4 + v3[d];
            for (int c = 0; c < 3; c++) {
                int32_t s234 = s34 + v2[c];
                for (int b = 0; b < 3; b++) {
                    int32_t s1234 = s234 + v1[b];
                    lut[idx++] = (int16_t)(s1234 + v0[0]);
                    lut[idx++] = (int16_t)(s1234 + v0[1]);
                    lut[idx++] = (int16_t)(s1234 + v0[2]);
                }
            }
        }
    }
    for (; idx < 256; idx++) lut[idx] = 0;
}

/* ---- Structures ---- */

typedef struct {
    int32_t scale_q16;
    const int8_t *w;
} NormW;

typedef struct {
    uint32_t in_dim;
    uint32_t out_dim;
    uint32_t mode;
    uint32_t stride_bytes;
    const int32_t *row_scale_q16;
    const uint8_t *data;
} LinearW;

typedef struct {
    LinearW w1, w2, w3;
} ExpertW;

typedef struct {
    NormW attn_norm, ffn_norm;
    LinearW wq, wk, wv, wo, router;
    ExpertW *experts;
} LayerW;

typedef struct {
    MoeHeader cfg;
    uint8_t *raw;
    int32_t emb_scale_q16;
    const int8_t *tok_emb;
    int emb_fd;
    uint32_t emb_row_stride;
    LinearW lm_head;
    LayerW *layers;
    NormW final_norm;
} MoeModel;

static int parse_norm(const uint8_t **cur, const uint8_t *end, uint32_t dim, NormW *n) {
    uint32_t pad = (dim + 3u) & ~3u;
    if ((size_t)(end - *cur) < 4u + pad) return -1;
    memcpy(&n->scale_q16, *cur, 4); *cur += 4;
    n->w = (const int8_t *)(*cur); *cur += pad;
    return 0;
}

static int parse_linear(const uint8_t **cur, const uint8_t *end, LinearW *l) {
    if ((size_t)(end - *cur) < 16u) return -1;
    memcpy(&l->in_dim, *cur, 4); *cur += 4;
    memcpy(&l->out_dim, *cur, 4); *cur += 4;
    memcpy(&l->mode, *cur, 4); *cur += 4;
    memcpy(&l->stride_bytes, *cur, 4); *cur += 4;
    size_t sb = (size_t)l->out_dim * 4u;
    size_t db = (size_t)l->out_dim * l->stride_bytes;
    if ((size_t)(end - *cur) < sb + db) return -1;
    l->row_scale_q16 = (const int32_t *)(*cur); *cur += sb;
    l->data = *cur; *cur += db;
    return 0;
}

static void free_model(MoeModel *m) {
    if (m->emb_fd >= 0) close(m->emb_fd);
    if (m->layers) {
        for (uint32_t i = 0; i < m->cfg.n_layers; i++) free(m->layers[i].experts);
        free(m->layers);
    }
    free(m->raw);
    memset(m, 0, sizeof(*m));
    m->emb_fd = -1;
}

static int load_emb_file(const char *path, MoeModel *m) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    uint32_t hdr[4];
    if (pread(fd, hdr, sizeof(hdr), 0) != (ssize_t)sizeof(hdr)) {
        close(fd); return -2;
    }
    if (hdr[0] != EEMB_MAGIC || hdr[1] != m->cfg.vocab_size || hdr[2] != m->cfg.dim) {
        close(fd); return -3;
    }
    m->emb_fd = fd;
    m->emb_scale_q16 = (int32_t)hdr[3];
    m->emb_row_stride = (m->cfg.dim + 3u) & ~3u;
    return 0;
}

static int load_model(const char *path, const char *emb_path, MoeModel *m) {
    memset(m, 0, sizeof(*m));
    m->emb_fd = -1;
    init_bitnet_lut();

    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -2; }
    long sz = ftell(f);
    if (sz < (long)sizeof(MoeHeader)) { fclose(f); return -3; }
    rewind(f);
    m->raw = (uint8_t *)malloc((size_t)sz);
    if (!m->raw) { fclose(f); return -4; }
    if (fread(m->raw, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f); free_model(m); return -5;
    }
    fclose(f);

    const uint8_t *cur = m->raw, *end = m->raw + (size_t)sz;
    memcpy(&m->cfg, cur, sizeof(MoeHeader));
    cur += sizeof(MoeHeader);
    if (m->cfg.magic != EMOE_MAGIC || m->cfg.version != EMOE_VERSION ||
        m->cfg.dim == 0 || m->cfg.n_layers == 0 || m->cfg.n_experts == 0 ||
        m->cfg.n_heads == 0 || m->cfg.n_kv_heads == 0 ||
        (m->cfg.n_heads % m->cfg.n_kv_heads) != 0 ||
        (m->cfg.dim % m->cfg.n_heads) != 0 || m->cfg.top_k != 1 ||
        m->cfg.loop_count == 0 || (m->cfg.ext_emb && m->cfg.tied_head)) {
        free_model(m); return -6;
    }
    if (m->cfg.ext_emb) {
        if (!emb_path || load_emb_file(emb_path, m) != 0) { free_model(m); return -7; }
    } else {
        m->emb_row_stride = (m->cfg.dim + 3u) & ~3u;
        size_t eb = (size_t)m->cfg.vocab_size * m->emb_row_stride;
        if ((size_t)(end - cur) < 4u + eb) { free_model(m); return -8; }
        memcpy(&m->emb_scale_q16, cur, 4); cur += 4;
        m->tok_emb = (const int8_t *)cur; cur += eb;
    }
    if (!m->cfg.tied_head) {
        if (parse_linear(&cur, end, &m->lm_head) != 0) { free_model(m); return -9; }
    }
    m->layers = (LayerW *)calloc(m->cfg.n_layers, sizeof(LayerW));
    if (!m->layers) { free_model(m); return -10; }
    for (uint32_t l = 0; l < m->cfg.n_layers; l++) {
        LayerW *lw = &m->layers[l];
        if (parse_norm(&cur, end, m->cfg.dim, &lw->attn_norm) != 0 ||
            parse_linear(&cur, end, &lw->wq) != 0 ||
            parse_linear(&cur, end, &lw->wk) != 0 ||
            parse_linear(&cur, end, &lw->wv) != 0 ||
            parse_linear(&cur, end, &lw->wo) != 0 ||
            parse_norm(&cur, end, m->cfg.dim, &lw->ffn_norm) != 0 ||
            parse_linear(&cur, end, &lw->router) != 0) {
            free_model(m); return -11;
        }
        lw->experts = (ExpertW *)calloc(m->cfg.n_experts, sizeof(ExpertW));
        if (!lw->experts) { free_model(m); return -12; }
        for (uint32_t e = 0; e < m->cfg.n_experts; e++) {
            if (parse_linear(&cur, end, &lw->experts[e].w1) != 0 ||
                parse_linear(&cur, end, &lw->experts[e].w2) != 0 ||
                parse_linear(&cur, end, &lw->experts[e].w3) != 0) {
                free_model(m); return -13;
            }
        }
    }
    if (parse_norm(&cur, end, m->cfg.dim, &m->final_norm) != 0) {
        free_model(m); return -14;
    }
    return 0;
}

static int load_emb_row(const MoeModel *m, uint32_t tok, int32_t *out_q16) {
    if (tok >= m->cfg.vocab_size) return -1;
    int8_t tmp_stack[512];
    int8_t *row = (m->emb_row_stride <= sizeof(tmp_stack))
                  ? tmp_stack : (int8_t *)malloc(m->emb_row_stride);
    if (!row) return -2;
    const int8_t *src = NULL;
    if (m->cfg.ext_emb) {
        off_t off = (off_t)16 + (off_t)tok * (off_t)m->emb_row_stride;
        if (pread(m->emb_fd, row, m->emb_row_stride, off) != (ssize_t)m->emb_row_stride) {
            if (row != tmp_stack) free(row);
            return -3;
        }
        src = row;
    } else {
        src = m->tok_emb + (size_t)tok * m->emb_row_stride;
    }
    for (uint32_t i = 0; i < m->cfg.dim; i++) {
        out_q16[i] = clamp_i32((int64_t)src[i] * (int64_t)m->emb_scale_q16);
    }
    if (row != tmp_stack) free(row);
    return 0;
}

static void rmsnorm_q16(int32_t *out, const int32_t *x, const NormW *n, uint32_t dim) {
    uint64_t sum_sq = 0;
    for (uint32_t i = 0; i < dim; i++) {
        int64_t v = (int64_t)(x[i] >> 8);
        sum_sq += (uint64_t)(v * v);
    }
    uint64_t mean_sq = sum_sq / (uint64_t)dim + 1ULL;
    int64_t rms_q8 = (int64_t)isqrt_u64(mean_sq);
    if (rms_q8 < 1) rms_q8 = 1;
    for (uint32_t i = 0; i < dim; i++) {
        int64_t norm_q16 = ((int64_t)x[i] << 8) / rms_q8;
        int64_t s = (norm_q16 * (int64_t)n->w[i] * (int64_t)n->scale_q16) >> 16;
        out[i] = clamp_i32(s);
    }
}

static void quantize_act_int8(const int32_t *x, uint32_t dim, int8_t *xq, int32_t *scale_q16) {
    int64_t max_abs = 0;
    for (uint32_t i = 0; i < dim; i++) {
        int64_t a = x[i] < 0 ? -(int64_t)x[i] : (int64_t)x[i];
        if (a > max_abs) max_abs = a;
    }
    if (max_abs == 0) {
        memset(xq, 0, dim);
        *scale_q16 = 0;
        return;
    }
    int64_t sc = (max_abs + 126) / 127;
    if (sc < 1) sc = 1;
    for (uint32_t i = 0; i < dim; i++) xq[i] = (int8_t)clamp_i8((int64_t)x[i] / sc);
    *scale_q16 = clamp_i32(sc);
}

/* Exact overflow-free Q16.16 product: (acc * row_scale_q16 * x_scale_q16) >> 16 */
static inline int32_t mul_q16_pair(int32_t acc, int32_t row_scale_q16, int32_t x_scale_q16) {
    int64_t t = (int64_t)acc * (int64_t)x_scale_q16;
    int64_t hi = t >> 16;
    int64_t lo = t & 0xFFFFLL;
    return clamp_i32(hi * (int64_t)row_scale_q16 + ((lo * (int64_t)row_scale_q16) >> 16));
}

static void matmul_bitnet_tmac(int32_t *out, const int8_t *xq, int32_t xs, const LinearW *l) {
    uint32_t n_groups = (l->in_dim + 3u) >> 2;
    uint32_t aligned = (((uintptr_t)l->data & 3u) == 0u) && ((l->stride_bytes & 3u) == 0u);
    for (uint32_t g0 = 0; g0 < n_groups; g0 += TMAC_TILE_GROUPS) {
        uint32_t ng = n_groups - g0;
        if (ng > TMAC_TILE_GROUPS) ng = TMAC_TILE_GROUPS;
        for (uint32_t k = 0; k < ng; k++) {
            uint32_t base = (g0 + k) << 2;
            int32_t x0 = (base + 0 < l->in_dim) ? xq[base + 0] : 0;
            int32_t x1 = (base + 1 < l->in_dim) ? xq[base + 1] : 0;
            int32_t x2 = (base + 2 < l->in_dim) ? xq[base + 2] : 0;
            int32_t x3 = (base + 3 < l->in_dim) ? xq[base + 3] : 0;
            build_tmac_lut_4(TMAC_LUT[k], x0, x1, x2, x3);
        }
        int first_tile = (g0 == 0);
        for (uint32_t r = 0; r < l->out_dim; r++) {
            const uint8_t *wrow = l->data + (size_t)r * l->stride_bytes + g0;
            int32_t acc = first_tile ? 0 : out[r];
            uint32_t k = 0;
            if (aligned) {
                const uint32_t *w32 = (const uint32_t *)wrow;
                for (; k + 3u < ng; k += 4u) {
                    uint32_t w4 = w32[k >> 2];
                    acc += TMAC_LUT[k + 0][w4 & 0xFFu]
                         + TMAC_LUT[k + 1][(w4 >> 8) & 0xFFu]
                         + TMAC_LUT[k + 2][(w4 >> 16) & 0xFFu]
                         + TMAC_LUT[k + 3][w4 >> 24];
                }
            }
            for (; k < ng; k++) acc += TMAC_LUT[k][wrow[k]];
            out[r] = acc;
        }
    }
    for (uint32_t r = 0; r < l->out_dim; r++) {
        out[r] = mul_q16_pair(out[r], l->row_scale_q16[r], xs);
    }
}

static void matmul_bitnet_t5_tmac(int32_t *out, const int8_t *xq, int32_t xs, const LinearW *l) {
    uint32_t n_groups = (l->in_dim + 4u) / 5u;
    uint32_t aligned = (((uintptr_t)l->data & 3u) == 0u) && ((l->stride_bytes & 3u) == 0u);
    for (uint32_t g0 = 0; g0 < n_groups; g0 += TMAC_TILE_GROUPS) {
        uint32_t ng = n_groups - g0;
        if (ng > TMAC_TILE_GROUPS) ng = TMAC_TILE_GROUPS;
        for (uint32_t k = 0; k < ng; k++) {
            uint32_t base = (g0 + k) * 5u;
            int32_t x0 = (base + 0 < l->in_dim) ? xq[base + 0] : 0;
            int32_t x1 = (base + 1 < l->in_dim) ? xq[base + 1] : 0;
            int32_t x2 = (base + 2 < l->in_dim) ? xq[base + 2] : 0;
            int32_t x3 = (base + 3 < l->in_dim) ? xq[base + 3] : 0;
            int32_t x4 = (base + 4 < l->in_dim) ? xq[base + 4] : 0;
            build_tmac_lut_5(TMAC_LUT[k], x0, x1, x2, x3, x4);
        }
        int first_tile = (g0 == 0);
        for (uint32_t r = 0; r < l->out_dim; r++) {
            const uint8_t *wrow = l->data + (size_t)r * l->stride_bytes + g0;
            int32_t acc = first_tile ? 0 : out[r];
            uint32_t k = 0;
            if (aligned) {
                const uint32_t *w32 = (const uint32_t *)wrow;
                for (; k + 3u < ng; k += 4u) {
                    uint32_t w4 = w32[k >> 2];
                    acc += TMAC_LUT[k + 0][w4 & 0xFFu]
                         + TMAC_LUT[k + 1][(w4 >> 8) & 0xFFu]
                         + TMAC_LUT[k + 2][(w4 >> 16) & 0xFFu]
                         + TMAC_LUT[k + 3][w4 >> 24];
                }
            }
            for (; k < ng; k++) acc += TMAC_LUT[k][wrow[k]];
            out[r] = acc;
        }
    }
    for (uint32_t r = 0; r < l->out_dim; r++) {
        out[r] = mul_q16_pair(out[r], l->row_scale_q16[r], xs);
    }
}

static void matmul_per_row(int32_t *out, const int8_t *xq, int32_t xs, const LinearW *l) {
    if (l->mode == EMOE_MODE_BITNET_T5) {
        if (l->out_dim >= 16u && l->in_dim >= 10u) {
            matmul_bitnet_t5_tmac(out, xq, xs, l);
            return;
        }
        for (uint32_t r = 0; r < l->out_dim; r++) {
            int32_t acc = 0;
            const uint8_t *wrow = l->data + (size_t)r * l->stride_bytes;
            uint32_t n_groups = (l->in_dim + 4u) / 5u;
            uint32_t idx = 0;
            for (uint32_t g = 0; g < n_groups; g++, idx += 5u) {
                const int8_t *w = BITNET5_LUT[wrow[g]];
                for (uint32_t k = 0; k < 5u && idx + k < l->in_dim; k++)
                    acc += w[k] * xq[idx + k];
            }
            out[r] = mul_q16_pair(acc, l->row_scale_q16[r], xs);
        }
        return;
    }
    if (l->mode == EMOE_MODE_BITNET) {
        if (l->out_dim >= 16u && l->in_dim >= 8u) {
            matmul_bitnet_tmac(out, xq, xs, l);
            return;
        }
        for (uint32_t r = 0; r < l->out_dim; r++) {
            int32_t acc = 0;
            const uint8_t *wrow = l->data + (size_t)r * l->stride_bytes;
            uint32_t full = l->in_dim >> 2;
            uint32_t idx = 0;
            for (uint32_t b = 0; b < full; b++, idx += 4) {
                const int8_t *w = BITNET_LUT[wrow[b]];
                acc += w[0] * xq[idx] + w[1] * xq[idx + 1] +
                       w[2] * xq[idx + 2] + w[3] * xq[idx + 3];
            }
            if (idx < l->in_dim) {
                const int8_t *w = BITNET_LUT[wrow[full]];
                for (uint32_t k = 0; idx + k < l->in_dim; k++) acc += w[k] * xq[idx + k];
            }
            out[r] = mul_q16_pair(acc, l->row_scale_q16[r], xs);
        }
        return;
    }
    if (l->in_dim <= MAX_PACKED_DIM) {
        pack_x_i16_pairs(xq, l->in_dim, X_PACKED);
        for (uint32_t r = 0; r < l->out_dim; r++) {
            const int8_t *wi = (const int8_t *)(l->data + (size_t)r * l->stride_bytes);
            int32_t acc = dot_i8_packed_x(wi, X_PACKED, xq, l->in_dim);
            out[r] = mul_q16_pair(acc, l->row_scale_q16[r], xs);
        }
    } else {
        for (uint32_t r = 0; r < l->out_dim; r++) {
            const int8_t *wi = (const int8_t *)(l->data + (size_t)r * l->stride_bytes);
            int32_t acc = 0;
            for (uint32_t i = 0; i < l->in_dim; i++) acc += (int32_t)wi[i] * (int32_t)xq[i];
            out[r] = mul_q16_pair(acc, l->row_scale_q16[r], xs);
        }
    }
}

/* Fast integer exp2-based Q16 exp approximation for softmax (domain x <= 0) */
static int32_t exp_neg_q16(int32_t x_q16) {
    if (x_q16 >= 0) return 65536;
    if (x_q16 <= -10 * 65536) return 0;
    /* x * log2(e) in Q16: log2(e) * 65536 = 94548 */
    int64_t y = ((int64_t)x_q16 * 94548LL) >> 16; /* <= 0 */
    int32_t k = (int32_t)((-y) >> 16);
    int32_t f = (int32_t)((-y) & 0xFFFFLL); /* [0..65535], want 2^(-f) */
    if (k >= 16) return 0;
    /* Linear-quadratic approx: 2^(-f) ~= 1 - f*(ln2 - f*(ln2^2/2)) */
    int64_t term = 45426LL - (((int64_t)f * 15743LL) >> 16);
    int32_t frac = 65536 - (int32_t)(((int64_t)f * term) >> 16);
    if (frac < 0) frac = 0;
    return frac >> k;
}

/* Integer SiLU(x) ~= x * sigmoid(x) using exp_neg_q16 */
static int32_t silu_q16(int32_t x) {
    if (x <= -8 * 65536) return 0;
    if (x >= 8 * 65536) return x;
    int32_t sig;
    if (x >= 0) {
        int32_t e = exp_neg_q16(-x);
        sig = (int32_t)((65536LL * 65536LL) / (65536LL + e));
    } else {
        int32_t e = exp_neg_q16(x);
        sig = (int32_t)(((int64_t)e * 65536LL) / (65536LL + e));
    }
    return clamp_i32(((int64_t)x * (int64_t)sig) >> 16);
}

static void softmax_q16(int32_t *x, uint32_t n) {
    int32_t mx = x[0];
    for (uint32_t i = 1; i < n; i++) if (x[i] > mx) mx = x[i];
    int64_t sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        int64_t diff = (int64_t)x[i] - (int64_t)mx;
        x[i] = (diff <= -10LL * 65536LL) ? 0 : exp_neg_q16((int32_t)diff);
        sum += x[i];
    }
    if (sum <= 0) {
        int32_t u = (int32_t)(65536u / n);
        for (uint32_t i = 0; i < n; i++) x[i] = u;
        return;
    }
    for (uint32_t i = 0; i < n; i++) x[i] = (int32_t)(((int64_t)x[i] * 65536LL) / sum);
}

static void matmul_tied_head(const MoeModel *m, const int8_t *xq, int32_t xs, int32_t *logits) {
    if (m->cfg.dim <= MAX_PACKED_DIM) {
        pack_x_i16_pairs(xq, m->cfg.dim, X_PACKED);
        for (uint32_t v = 0; v < m->cfg.vocab_size; v++) {
            const int8_t *row = m->tok_emb + (size_t)v * m->emb_row_stride;
            int32_t acc = dot_i8_packed_x(row, X_PACKED, xq, m->cfg.dim);
            logits[v] = mul_q16_pair(acc, m->emb_scale_q16, xs);
        }
    } else {
        for (uint32_t v = 0; v < m->cfg.vocab_size; v++) {
            const int8_t *row = m->tok_emb + (size_t)v * m->emb_row_stride;
            int32_t acc = 0;
            for (uint32_t i = 0; i < m->cfg.dim; i++) acc += (int32_t)row[i] * (int32_t)xq[i];
            logits[v] = mul_q16_pair(acc, m->emb_scale_q16, xs);
        }
    }
}

typedef struct {
    int32_t *x, *xb, *xb2, *hb, *hb2, *q, *k, *v, *att, *logits;
    int8_t *xq, *hq;
    int32_t *router_logits;
    int32_t *k_cache, *v_cache;
} RunState;

static int alloc_state(const MoeModel *m, RunState *s) {
    uint32_t d = m->cfg.dim, hd = m->cfg.hidden_dim, vs = m->cfg.vocab_size;
    uint32_t h = m->cfg.n_heads, kvh = m->cfg.n_kv_heads;
    uint32_t kv_dim = (d / h) * kvh;
    uint32_t total_steps = m->cfg.n_layers * m->cfg.loop_count;
    size_t kv_sz = (size_t)total_steps * m->cfg.max_seq_len * kv_dim;
    memset(s, 0, sizeof(*s));
    s->x = calloc(d, 4); s->xb = calloc(d, 4); s->xb2 = calloc(d, 4);
    s->hb = calloc(hd, 4); s->hb2 = calloc(hd, 4);
    s->q = calloc(d, 4); s->k = calloc(kv_dim, 4); s->v = calloc(kv_dim, 4);
    s->att = calloc(m->cfg.max_seq_len, 4); s->logits = calloc(vs, 4);
    s->xq = calloc(d, 1); s->hq = calloc(hd, 1);
    s->router_logits = calloc(m->cfg.n_experts, 4);
    s->k_cache = calloc(kv_sz, 4); s->v_cache = calloc(kv_sz, 4);
    if (!s->x || !s->xb || !s->xb2 || !s->hb || !s->hb2 || !s->q || !s->k ||
        !s->v || !s->att || !s->logits || !s->xq || !s->hq || !s->router_logits ||
        !s->k_cache || !s->v_cache) return -1;
    return 0;
}

static void free_state(RunState *s) {
    free(s->x); free(s->xb); free(s->xb2); free(s->hb); free(s->hb2);
    free(s->q); free(s->k); free(s->v); free(s->att); free(s->logits);
    free(s->xq); free(s->hq); free(s->router_logits);
    free(s->k_cache); free(s->v_cache);
}

static int forward_token(const MoeModel *m, RunState *s, uint32_t tok, uint32_t pos, uint32_t *out_exp) {
    if (pos >= m->cfg.max_seq_len) return -1;
    if (load_emb_row(m, tok, s->x) != 0) return -2;
    uint32_t d = m->cfg.dim, hd = m->cfg.hidden_dim, n_h = m->cfg.n_heads;
    uint32_t n_kvh = m->cfg.n_kv_heads, hdim = d / n_h, kv_dim = hdim * n_kvh;
    uint32_t kv_mul = n_h / n_kvh;
    int64_t inv_sqrt_hd_q16 = 65536LL / (int64_t)isqrt_u64((uint64_t)hdim);
    uint32_t step = 0;

    for (uint32_t l = 0; l < m->cfg.n_layers; l++) {
        const LayerW *lw = &m->layers[l];
        for (uint32_t lp = 0; lp < m->cfg.loop_count; lp++, step++) {
            int32_t xs = 0;
            rmsnorm_q16(s->xb, s->x, &lw->attn_norm, d);
            quantize_act_int8(s->xb, d, s->xq, &xs);
            matmul_per_row(s->q, s->xq, xs, &lw->wq);
            matmul_per_row(s->k, s->xq, xs, &lw->wk);
            matmul_per_row(s->v, s->xq, xs, &lw->wv);

            size_t base = ((size_t)step * m->cfg.max_seq_len + pos) * kv_dim;
            memcpy(s->k_cache + base, s->k, kv_dim * 4);
            memcpy(s->v_cache + base, s->v, kv_dim * 4);

            for (uint32_t h = 0; h < n_h; h++) {
                const int32_t *qh = s->q + h * hdim;
                uint32_t kvh = h / kv_mul;
                for (uint32_t t = 0; t <= pos; t++) {
                    size_t kb = ((size_t)step * m->cfg.max_seq_len + t) * kv_dim + kvh * hdim;
                    int64_t dot = 0;
                    for (uint32_t i = 0; i < hdim; i++)
                        dot += ((int64_t)qh[i] * (int64_t)s->k_cache[kb + i]) >> 16;
                    s->att[t] = clamp_i32((dot * inv_sqrt_hd_q16) >> 16);
                }
                softmax_q16(s->att, pos + 1);
                int32_t *oh = s->xb + h * hdim;
                memset(oh, 0, hdim * 4);
                for (uint32_t t = 0; t <= pos; t++) {
                    size_t vb = ((size_t)step * m->cfg.max_seq_len + t) * kv_dim + kvh * hdim;
                    int32_t a = s->att[t];
                    for (uint32_t i = 0; i < hdim; i++)
                        oh[i] = clamp_i32(oh[i] + (((int64_t)a * (int64_t)s->v_cache[vb + i]) >> 16));
                }
            }
            quantize_act_int8(s->xb, d, s->xq, &xs);
            matmul_per_row(s->xb2, s->xq, xs, &lw->wo);
            for (uint32_t i = 0; i < d; i++) s->x[i] = clamp_i32((int64_t)s->x[i] + s->xb2[i]);

            rmsnorm_q16(s->xb, s->x, &lw->ffn_norm, d);
            quantize_act_int8(s->xb, d, s->xq, &xs);
            matmul_per_row(s->router_logits, s->xq, xs, &lw->router);
            uint32_t best_e = 0;
            for (uint32_t e = 1; e < m->cfg.n_experts; e++)
                if (s->router_logits[e] > s->router_logits[best_e]) best_e = e;
            if (out_exp && lp == 0) out_exp[l] = best_e;

            const ExpertW *ex = &lw->experts[best_e];
            matmul_per_row(s->hb, s->xq, xs, &ex->w1);
            matmul_per_row(s->hb2, s->xq, xs, &ex->w3);
            for (uint32_t i = 0; i < hd; i++)
                s->hb[i] = clamp_i32(((int64_t)silu_q16(s->hb[i]) * (int64_t)s->hb2[i]) >> 16);
            quantize_act_int8(s->hb, hd, s->hq, &xs);
            matmul_per_row(s->xb2, s->hq, xs, &ex->w2);
            for (uint32_t i = 0; i < d; i++) s->x[i] = clamp_i32((int64_t)s->x[i] + s->xb2[i]);
        }
    }
    int32_t xs = 0;
    rmsnorm_q16(s->xb, s->x, &m->final_norm, d);
    quantize_act_int8(s->xb, d, s->xq, &xs);
    if (m->cfg.tied_head) matmul_tied_head(m, s->xq, xs, s->logits);
    else matmul_per_row(s->logits, s->xq, xs, &m->lm_head);
    return 0;
}

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L);
}

static long read_mem_kb(const char *key) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char line[128];
    size_t klen = strlen(key);
    long val = -1;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, klen) == 0) { val = strtol(line + klen, NULL, 10); break; }
    }
    fclose(f);
    return val;
}

static uint32_t linear_stride_bytes(uint32_t in_d, uint32_t mode) {
    if (mode == EMOE_MODE_BITNET_T5) return (((in_d + 4u) / 5u) + 3u) & ~3u;
    if (mode == EMOE_MODE_BITNET)    return ((in_d + 15u) & ~15u) >> 2;
    return (in_d + 3u) & ~3u;
}

static size_t synth_linear_bytes(uint32_t in_d, uint32_t out_d, uint32_t mode) {
    uint32_t st = linear_stride_bytes(in_d, mode);
    return (size_t)out_d * 4u + (size_t)out_d * st;
}

static void init_synth_linear(uint8_t **p, uint32_t in_d, uint32_t out_d, uint32_t mode, LinearW *l) {
    uint32_t st = linear_stride_bytes(in_d, mode);
    l->in_dim = in_d; l->out_dim = out_d; l->mode = mode; l->stride_bytes = st;
    int32_t *sc = (int32_t *)(*p); *p += (size_t)out_d * 4u;
    uint8_t *db = *p; *p += (size_t)out_d * st;
    for (uint32_t r = 0; r < out_d; r++) sc[r] = 1024 + (int32_t)(r & 255u);
    /* Non-zero deterministic pattern forces physical page commit */
    for (size_t i = 0; i < (size_t)out_d * st; i++) {
        if (mode == EMOE_MODE_BITNET_T5) db[i] = (uint8_t)(i % 243u);
        else if (mode == EMOE_MODE_BITNET) db[i] = 0x51u;
        else db[i] = (uint8_t)((i * 37u + 13u) & 0x7Fu);
    }
    l->row_scale_q16 = sc;
    l->data = db;
}

static int run_sd_bench(const char *path, uint32_t row_bytes, int iters) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) { printf("SD_BENCH_ERR open\n"); return 1; }
    off_t fsz = lseek(fd, 0, SEEK_END);
    if (fsz < (off_t)row_bytes * 2) { close(fd); printf("SD_BENCH_ERR size\n"); return 1; }
    uint8_t *buf = malloc(row_bytes);
    if (!buf) { close(fd); return 1; }
    uint32_t rng = 0x12345678u;
    uint32_t n_slots = (uint32_t)(fsz / (off_t)row_bytes);
    volatile uint32_t sink = 0;
    uint64_t t0 = now_us();
    for (int i = 0; i < iters; i++) {
        rng = rng * 1664525u + 1013904223u;
        off_t off = (off_t)(rng % n_slots) * (off_t)row_bytes;
        if (pread(fd, buf, row_bytes, off) != (ssize_t)row_bytes) break;
        sink += buf[0];
    }
    uint64_t dt = now_us() - t0;
    printf("SD_BENCH file=%s row_b=%u iters=%d total_us=%llu per_row_us=%llu sink=%u\n",
           path, row_bytes, iters, (unsigned long long)dt,
           (unsigned long long)(dt / (uint64_t)iters), (unsigned)sink);
    free(buf); close(fd);
    return 0;
}

static int run_bench(const char *mode_s, const char *preset, int iters) {
    uint32_t mode = EMOE_MODE_INT8;
    if (strcmp(mode_s, "bitnet5") == 0) mode = EMOE_MODE_BITNET_T5;
    else if (strcmp(mode_s, "bitnet") == 0) mode = EMOE_MODE_BITNET;
    uint32_t d = 192, hd = 192, nl = 4, nh = 6, nkvh = 2, ne = 4, vs = 2048;
    if (strcmp(preset, "6m") == 0) { d = 256; hd = 384; nl = 4; nh = 8; nkvh = 2; ne = 4; vs = 4096; }
    else if (strcmp(preset, "15m") == 0) { d = 256; hd = 512; nl = 6; nh = 8; nkvh = 2; ne = 6; vs = 4096; }
    uint32_t kv_dim = (d / nh) * nkvh;
    size_t norm_b = 4u + ((d + 3u) & ~3u);
    size_t emb_b = (size_t)vs * ((d + 3u) & ~3u);
    size_t layer_b = norm_b * 2 + synth_linear_bytes(d, d, mode) * 2 +
                     synth_linear_bytes(d, kv_dim, mode) * 2 + synth_linear_bytes(d, ne, EMOE_MODE_INT8) +
                     (size_t)ne * (synth_linear_bytes(d, hd, mode) * 2 + synth_linear_bytes(hd, d, mode));
    size_t total_b = emb_b + nl * layer_b + norm_b;
    long mf_before = read_mem_kb("MemFree:");
    if (mf_before > 0 && (total_b / 1024u + 1536u) > (size_t)mf_before) {
        printf("MOE_BENCH SKIP_LOW_RAM mode=%s preset=%s need_kb=%zu mem_free_kb=%ld\n",
               mode_s, preset, total_b / 1024u, mf_before);
        return 0;
    }
    uint8_t *buf = (uint8_t *)malloc(total_b);
    if (!buf) {
        printf("MOE_BENCH OOM mode=%s preset=%s need_kb=%zu mem_free_kb=%ld\n",
               mode_s, preset, total_b / 1024u, mf_before);
        return 0;
    }
    init_bitnet_lut();
    MoeModel m; memset(&m, 0, sizeof(m)); m.emb_fd = -1; m.raw = buf;
    m.cfg.weight_mode = mode; m.cfg.dim = d; m.cfg.hidden_dim = hd; m.cfg.n_layers = nl;
    m.cfg.loop_count = 1; m.cfg.n_heads = nh; m.cfg.n_kv_heads = nkvh; m.cfg.n_experts = ne;
    m.cfg.top_k = 1; m.cfg.vocab_size = vs; m.cfg.max_seq_len = 128; m.cfg.tied_head = 1;
    m.emb_scale_q16 = 512; m.emb_row_stride = (d + 3u) & ~3u;
    uint8_t *p = buf;
    m.tok_emb = (const int8_t *)p;
    for (size_t i = 0; i < emb_b; i++) p[i] = (uint8_t)((i * 19u + 7u) & 0x3Fu);
    p += emb_b;
    m.layers = (LayerW *)calloc(nl, sizeof(LayerW));
    for (uint32_t l = 0; l < nl; l++) {
        LayerW *lw = &m.layers[l];
        int32_t *ns = (int32_t *)p; *ns = 65536; p += 4;
        for (uint32_t i = 0; i < d; i++) p[i] = 1;
        lw->attn_norm.scale_q16 = 65536; lw->attn_norm.w = (const int8_t *)p; p += (d + 3u) & ~3u;
        init_synth_linear(&p, d, d, mode, &lw->wq); init_synth_linear(&p, d, kv_dim, mode, &lw->wk);
        init_synth_linear(&p, d, kv_dim, mode, &lw->wv); init_synth_linear(&p, d, d, mode, &lw->wo);
        ns = (int32_t *)p; *ns = 65536; p += 4;
        for (uint32_t i = 0; i < d; i++) p[i] = 1;
        lw->ffn_norm.scale_q16 = 65536; lw->ffn_norm.w = (const int8_t *)p; p += (d + 3u) & ~3u;
        init_synth_linear(&p, d, ne, EMOE_MODE_INT8, &lw->router);
        lw->experts = (ExpertW *)calloc(ne, sizeof(ExpertW));
        for (uint32_t e = 0; e < ne; e++) {
            init_synth_linear(&p, d, hd, mode, &lw->experts[e].w1);
            init_synth_linear(&p, hd, d, mode, &lw->experts[e].w2);
            init_synth_linear(&p, d, hd, mode, &lw->experts[e].w3);
        }
    }
    int32_t *fns = (int32_t *)p; *fns = 65536; p += 4;
    for (uint32_t i = 0; i < d; i++) p[i] = 1;
    m.final_norm.scale_q16 = 65536; m.final_norm.w = (const int8_t *)p;
    RunState s;
    if (alloc_state(&m, &s) != 0) {
        printf("MOE_BENCH OOM_STATE mode=%s preset=%s mem_kb=%zu\n", mode_s, preset, total_b / 1024u);
        free_model(&m); return 0;
    }
    long mf_after = read_mem_kb("MemFree:");
    uint64_t t0 = now_us();
    for (int i = 0; i < iters; i++) forward_token(&m, &s, (uint32_t)(i % vs), (uint32_t)(i & 31), NULL);
    uint64_t dt = now_us() - t0;
    printf("MOE_BENCH mode=%s preset=%s weights_kb=%zu mf_before_kb=%ld mf_after_kb=%ld iters=%d total_us=%llu per_tok_us=%llu sink=%d\n",
           mode_s, preset, total_b / 1024u, mf_before, mf_after, iters,
           (unsigned long long)dt, (unsigned long long)(dt / (uint64_t)iters), s.logits[0]);
    free_state(&s); free_model(&m);
    return 0;
}

/* Lowercase ASCII + UTF-8 Cyrillic words (skipping tokens containing "::" like SE::Google). */
static void lowercase_utf8_prompt(char *dst, const char *src, size_t cap) {
    size_t j = 0;
    const unsigned char *p = (const unsigned char *)src;
    while (*p && j + 1 < cap) {
        if (*p == ' ' || *p == '\t') {
            dst[j++] = (char)*p++;
            continue;
        }
        const unsigned char *tok_start = p;
        int has_ns = 0;
        while (*p && *p != ' ' && *p != '\t') {
            if (p[0] == ':' && p[1] == ':') has_ns = 1;
            p++;
        }
        for (const unsigned char *q = tok_start; q < p && j + 1 < cap; ) {
            if (!has_ns && q[0] >= 'A' && q[0] <= 'Z') {
                dst[j++] = (char)(q[0] + 32);
                q++;
            } else if (!has_ns && q + 1 < p && q[0] == 0xD0 && q[1] == 0x81 && j + 2 < cap) {
                dst[j++] = (char)0xD1; dst[j++] = (char)0x91; /* Ё -> ё */
                q += 2;
            } else if (!has_ns && q + 1 < p && q[0] == 0xD0 && q[1] >= 0x90 && q[1] <= 0x9F && j + 2 < cap) {
                dst[j++] = (char)0xD0; dst[j++] = (char)(q[1] + 0x20); /* А..П -> а..п */
                q += 2;
            } else if (!has_ns && q + 1 < p && q[0] == 0xD0 && q[1] >= 0xA0 && q[1] <= 0xAF && j + 2 < cap) {
                dst[j++] = (char)0xD1; dst[j++] = (char)(q[1] - 0x20); /* Р..Я -> р..я */
                q += 2;
            } else {
                dst[j++] = (char)*q++;
            }
        }
    }
    dst[j] = '\0';
}

static int run_gen(const char *model_path, const char *emb_s, const char *tok_path,
                   const char *prompt, int max_new) {
    const char *emb_path = strcmp(emb_s, "-") == 0 ? NULL : emb_s;
    MoeModel m;
    if (load_model(model_path, emb_path, &m) != 0) {
        fprintf(stderr, "Failed to load model %s\n", model_path); return 1;
    }
    Etok tok;
    if (etok_load(tok_path, &tok) != 0) {
        free_model(&m); fprintf(stderr, "Failed to load tok %s\n", tok_path); return 1;
    }
    RunState s;
    if (alloc_state(&m, &s) != 0) {
        etok_free(&tok); free_model(&m); fprintf(stderr, "OOM\n"); return 1;
    }
    char lowered[256];
    lowercase_utf8_prompt(lowered, prompt, sizeof(lowered));
    char wrapped[272];
    snprintf(wrapped, sizeof(wrapped), "U: %s\nA: ", lowered);
    uint32_t ids[256];
    ids[0] = ETOK_BOS;
    int n_prompt = 1 + etok_encode(&tok, wrapped, ids + 1, 250);
    if (n_prompt >= (int)m.cfg.max_seq_len) n_prompt = (int)m.cfg.max_seq_len - 1;

    uint64_t t0 = now_us();
    for (int i = 0; i < n_prompt; i++) {
        forward_token(&m, &s, ids[i], (uint32_t)i, NULL);
    }
    uint64_t prefill_us = now_us() - t0;

    uint8_t out_bytes[512];
    int out_pos = 0, gen_toks = 0;
    uint32_t pos = (uint32_t)n_prompt;
    uint64_t t1 = now_us();
    for (int step = 0; step < max_new && pos < m.cfg.max_seq_len; step++) {
        uint32_t best = 0;
        for (uint32_t v = 1; v < m.cfg.vocab_size; v++)
            if (s.logits[v] > s.logits[best]) best = v;
        if (best == ETOK_EOS || best == ETOK_PAD) break;
        out_pos = etok_decode_one(&tok, best, out_bytes, out_pos, (int)sizeof(out_bytes) - 1);
        gen_toks++;
        if (step + 1 < max_new && pos + 1 < m.cfg.max_seq_len) {
            forward_token(&m, &s, best, pos++, NULL);
        }
    }
    uint64_t decode_us = now_us() - t1;
    out_bytes[out_pos] = 0;
    uint64_t per_tok = gen_toks > 0 ? (decode_us / (uint64_t)gen_toks) : 0;
    printf("GEN=%s|PROMPT_TOKS=%d|TOKS=%d|PREFILL_US=%llu|DECODE_US=%llu|PER_TOK_US=%llu|MEM_FREE_KB=%ld\n",
           (const char *)out_bytes, n_prompt, gen_toks,
           (unsigned long long)prefill_us, (unsigned long long)decode_us,
           (unsigned long long)per_tok, read_mem_kb("MemFree:"));
    free_state(&s); etok_free(&tok); free_model(&m);
    return 0;
}

/* H3.1 / H3.2: byte-prefix Trie constraint over allowed {"action":"<name>" strings */
static int trie_allows(const char *const *pats, int npats, const uint8_t *buf, int len) {
    for (int i = 0; i < npats; i++) {
        size_t pl = strlen(pats[i]);
        if ((size_t)len <= pl && memcmp(pats[i], buf, (size_t)len) == 0) return 1;
    }
    return 0;
}

static int trie_done(const char *const *pats, int npats, const uint8_t *buf, int len) {
    for (int i = 0; i < npats; i++) {
        if ((size_t)len == strlen(pats[i]) && memcmp(pats[i], buf, (size_t)len) == 0) return 1;
    }
    return 0;
}

static int run_trie_gen(const char *model_path, const char *emb_s, const char *tok_path,
                        const char *allow_spec, const char *prompt, int max_new) {
    static char pat_store[64][64];
    const char *pats[64];
    int npats = 0;
    FILE *af = fopen(allow_spec, "r");
    if (af) {
        char line[64];
        while (npats < 64 && fgets(line, sizeof(line), af)) {
            size_t l = strlen(line);
            while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
            if (l > 0) { snprintf(pat_store[npats], 64, "{\"action\":\"%s\"", line); pats[npats] = pat_store[npats]; npats++; }
        }
        fclose(af);
    } else {
        const char *p = allow_spec;
        while (*p && npats < 64) {
            const char *c = strchr(p, ',');
            size_t l = c ? (size_t)(c - p) : strlen(p);
            if (l > 0 && l < 48) {
                char nm[48]; memcpy(nm, p, l); nm[l] = '\0';
                snprintf(pat_store[npats], 64, "{\"action\":\"%s\"", nm);
                pats[npats] = pat_store[npats]; npats++;
            }
            if (!c) break;
            p = c + 1;
        }
    }
    if (npats == 0) return run_gen(model_path, emb_s, tok_path, prompt, max_new);
    const char *emb_path = strcmp(emb_s, "-") == 0 ? NULL : emb_s;
    MoeModel m; if (load_model(model_path, emb_path, &m) != 0) return 1;
    Etok tok; if (etok_load(tok_path, &tok) != 0) { free_model(&m); return 1; }
    RunState s; if (alloc_state(&m, &s) != 0) { etok_free(&tok); free_model(&m); return 1; }
    char lowered[256], wrapped[272];
    lowercase_utf8_prompt(lowered, prompt, sizeof(lowered));
    snprintf(wrapped, sizeof(wrapped), "U: %s\nA: ", lowered);
    uint32_t ids[256]; ids[0] = ETOK_BOS;
    int n_prompt = 1 + etok_encode(&tok, wrapped, ids + 1, 250);
    if (n_prompt >= (int)m.cfg.max_seq_len) n_prompt = (int)m.cfg.max_seq_len - 1;
    uint64_t t0 = now_us();
    for (int i = 0; i < n_prompt; i++) forward_token(&m, &s, ids[i], (uint32_t)i, NULL);
    uint64_t prefill_us = now_us() - t0;
    uint8_t out_bytes[512], tmp[512]; int out_pos = 0, gen_toks = 0, action_locked = 0;
    uint32_t pos = (uint32_t)n_prompt;
    uint64_t t1 = now_us();
    for (int step = 0; step < max_new && pos < m.cfg.max_seq_len; step++) {
        uint32_t best = 0; int found = 0;
        for (uint32_t v = 0; v < m.cfg.vocab_size; v++) {
            if (!action_locked) {
                if (v == ETOK_EOS || v == ETOK_PAD || v == ETOK_BOS) continue;
                memcpy(tmp, out_bytes, (size_t)out_pos);
                int npos = etok_decode_one(&tok, v, tmp, out_pos, (int)sizeof(tmp) - 1);
                if (npos == out_pos || !trie_allows(pats, npats, tmp, npos)) continue;
            }
            if (!found || s.logits[v] > s.logits[best]) { best = v; found = 1; }
        }
        if (!found || best == ETOK_EOS || best == ETOK_PAD) break;
        out_pos = etok_decode_one(&tok, best, out_bytes, out_pos, (int)sizeof(out_bytes) - 1);
        if (!action_locked && trie_done(pats, npats, out_bytes, out_pos)) action_locked = 1;
        gen_toks++;
        if (step + 1 < max_new && pos + 1 < m.cfg.max_seq_len) forward_token(&m, &s, best, pos++, NULL);
    }
    uint64_t decode_us = now_us() - t1;
    out_bytes[out_pos] = 0;
    printf("GEN=%s|PROMPT_TOKS=%d|TOKS=%d|PREFILL_US=%llu|DECODE_US=%llu|PER_TOK_US=%llu|MEM_FREE_KB=%ld\n",
           (const char *)out_bytes, n_prompt, gen_toks, (unsigned long long)prefill_us,
           (unsigned long long)decode_us, (unsigned long long)(gen_toks ? decode_us / (uint64_t)gen_toks : 0), read_mem_kb("MemFree:"));
    free_state(&s); etok_free(&tok); free_model(&m);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 8 && strcmp(argv[1], "--trie-gen") == 0) {
        char joined[256]; size_t jpos = 0;
        for (int i = 6; i < argc - 1 && jpos + 1 < sizeof(joined); i++) {
            if (i > 6 && jpos + 1 < sizeof(joined)) joined[jpos++] = ' ';
            for (const char *p = argv[i]; *p && jpos + 1 < sizeof(joined); p++) joined[jpos++] = *p;
        }
        joined[jpos] = '\0';
        return run_trie_gen(argv[2], argv[3], argv[4], argv[5], joined, atoi(argv[argc - 1]));
    }
    if (argc >= 7 && strcmp(argv[1], "--gen") == 0) {
        char joined[256];
        size_t jpos = 0;
        for (int i = 5; i < argc - 1 && jpos + 1 < sizeof(joined); i++) {
            if (i > 5 && jpos + 1 < sizeof(joined)) joined[jpos++] = ' ';
            for (const char *p = argv[i]; *p && jpos + 1 < sizeof(joined); p++) joined[jpos++] = *p;
        }
        joined[jpos] = '\0';
        return run_gen(argv[2], argv[3], argv[4], joined, atoi(argv[argc - 1]));
    }
    if (argc == 5 && strcmp(argv[1], "--bench") == 0) {
        return run_bench(argv[2], argv[3], atoi(argv[4]));
    }
    if (argc == 5 && strcmp(argv[1], "--sd-bench") == 0) {
        return run_sd_bench(argv[2], (uint32_t)strtoul(argv[3], NULL, 10), atoi(argv[4]));
    }
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <model.bin> <emb.bin|-> <tok0,tok1,...>\n", argv[0]);
        return 2;
    }
    const char *emb_path = strcmp(argv[2], "-") == 0 ? NULL : argv[2];
    MoeModel m;
    if (load_model(argv[1], emb_path, &m) != 0) {
        fprintf(stderr, "Failed to load model\n"); return 1;
    }
    RunState s;
    if (alloc_state(&m, &s) != 0) {
        free_model(&m); fprintf(stderr, "OOM\n"); return 1;
    }
    uint32_t pos = 0;
    char *tok_s = strtok(argv[3], ",");
    while (tok_s && pos < m.cfg.max_seq_len) {
        uint32_t tok = (uint32_t)strtoul(tok_s, NULL, 10);
        if (forward_token(&m, &s, tok, pos, NULL) != 0) {
            fprintf(stderr, "forward failed at pos=%u\n", pos);
            free_state(&s); free_model(&m); return 1;
        }
        pos++;
        tok_s = strtok(NULL, ",");
    }
    uint32_t best = 0;
    for (uint32_t v = 1; v < m.cfg.vocab_size; v++)
        if (s.logits[v] > s.logits[best]) best = v;
    printf("NEXT=%u|LOGITS=", best);
    for (uint32_t v = 0; v < m.cfg.vocab_size; v++)
        printf("%s%d", v ? "," : "", s.logits[v]);
    putchar('\n');
    free_state(&s);
    free_model(&m);
    return 0;
}
