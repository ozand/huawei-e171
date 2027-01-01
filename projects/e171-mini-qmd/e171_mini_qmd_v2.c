/*
 * e171_mini_qmd_v2.c — Zero-float ARMv5TE mini-QMD v2 (H2.1/H2.2/H2.3).
 * Adds RU/EN suffix stemmer, salted char 4-grams, static prefix synonyms
 * (mini_qmd_syn.h), BM25F-built index, and weighted RRF (--wb/--wv/--k)
 * accepting either INT8 (--vec) or Q16.16 (--vec-q16) EdgeCoder output.
 */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifndef QMD_NO_BUILTIN_SYN
#include "mini_qmd_syn.h"
#endif

#define MAX_EXT_SYN 256
typedef struct { char pref[48]; uint32_t canon_h; } ExtSyn;
static ExtSyn EXT_SYNS[MAX_EXT_SYN];
static size_t EXT_SYN_COUNT = 0;

#define EQMD_MAGIC   0x45514D44u
#define EQMD_VERSION 1u
#define MAX_DOCS     256

typedef struct { uint32_t magic, version, n_docs, vec_dim, n_terms, n_postings, post_off, vec_off; } EqmdHeader;
typedef struct { char docid[12]; char action[32]; char domain_ctx[36]; uint32_t body_off, body_len; } EqmdDoc;
typedef struct { uint32_t hash, post_start, post_cnt; } EqmdTerm;
typedef struct { uint32_t doc_id, bm25_q16; } EqmdPost;
typedef struct { EqmdHeader hdr; int fd; EqmdDoc *docs; EqmdTerm *terms; EqmdPost *posts; int8_t *vecs; uint32_t vec_stride; } EqmdIdx;

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static uint32_t fnv1a_raw(const uint8_t *s, size_t len) {
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < len; i++) { h ^= s[i]; h *= 0x01000193u; }
    return h;
}

/* Lowercase UTF-8 (ASCII + Cyrillic + ё->е) into out[] */
static size_t lower_utf8(const uint8_t *s, size_t len, uint8_t *out, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; i < len && j + 2 < cap; ) {
        if (s[i] >= 'A' && s[i] <= 'Z') { out[j++] = (uint8_t)(s[i] + 32); i++; }
        else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] == 0x81) { out[j++] = 0xD0; out[j++] = 0xB5; i += 2; }
        else if (i + 1 < len && s[i] == 0xD1 && s[i + 1] == 0x91) { out[j++] = 0xD0; out[j++] = 0xB5; i += 2; }
        else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] >= 0x90 && s[i + 1] <= 0x9F) { out[j++] = 0xD0; out[j++] = (uint8_t)(s[i + 1] + 0x20u); i += 2; }
        else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] >= 0xA0 && s[i + 1] <= 0xAF) { out[j++] = 0xD1; out[j++] = (uint8_t)(s[i + 1] - 0x20u); i += 2; }
        else { out[j++] = s[i++]; }
    }
    out[j] = '\0';
    return j;
}

static size_t utf8_chars(const uint8_t *s, size_t len) {
    size_t c = 0;
    for (size_t i = 0; i < len; i++) if ((s[i] & 0xC0u) != 0x80u) c++;
    return c;
}


static const char *RU_SFX[] = {
    "ами","ями","ого","ему","ыми","ими","ить","ать","ешь","ишь","тся",
    "ая","яя","ое","ее","ые","ие","ов","ев","ей","ам","ям","ах","ях",
    "ом","ем","ой","ы","и","а","я","у","ю","е","о", NULL
};
static const char *EN_SFX[] = { "ing", "ers", "ed", "es", "s", NULL };

static size_t stem_word(const uint8_t *w, size_t len, uint8_t *out) {
    memcpy(out, w, len + 1);
    int is_ru = 0;
    for (size_t i = 0; i < len; i++) if (w[i] >= 0x80) { is_ru = 1; break; }
    const char **tbl = is_ru ? RU_SFX : EN_SFX;
    size_t wchars = utf8_chars(w, len);
    for (int k = 0; tbl[k]; k++) {
        size_t sl = strlen(tbl[k]);
        if (len > sl && memcmp(w + len - sl, tbl[k], sl) == 0) {
            if (wchars - utf8_chars((const uint8_t *)tbl[k], sl) >= 3) {
                out[len - sl] = '\0';
                return len - sl;
            }
        }
    }
    return len;
}

static int is_tok_byte(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}

static const EqmdTerm *find_term(const EqmdIdx *idx, uint32_t h) {
    int lo = 0, hi = (int)idx->hdr.n_terms - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (idx->terms[mid].hash == h) return &idx->terms[mid];
        if (idx->terms[mid].hash < h) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

static void add_term_score(const EqmdIdx *idx, uint32_t h, uint32_t wt_q8, uint32_t lex[MAX_DOCS]) {
    const EqmdTerm *t = find_term(idx, h);
    if (!t) return;
    for (uint32_t k = 0; k < t->post_cnt; k++) {
        const EqmdPost *ps = &idx->posts[t->post_start + k];
        if (ps->doc_id < idx->hdr.n_docs) lex[ps->doc_id] += (ps->bm25_q16 >> 8) * wt_q8;
    }
}

static int load_syn_file(const char *path) {
    FILE *f = fopen(path, "r"); if (!f) return -1;
    char line[128]; EXT_SYN_COUNT = 0;
    while (EXT_SYN_COUNT < MAX_EXT_SYN && fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        char *tab = strchr(line, '\t'); if (!tab || tab == line) continue;
        *tab++ = '\0'; if (!*tab) continue;
        uint8_t lp[48], lc[48];
        size_t pl = lower_utf8((const uint8_t *)line, strlen(line), lp, sizeof(lp));
        if (pl == 0) continue;
        memcpy(EXT_SYNS[EXT_SYN_COUNT].pref, lp, pl + 1);
        if (tab[0] == '0' && (tab[1] == 'x' || tab[1] == 'X')) {
            EXT_SYNS[EXT_SYN_COUNT].canon_h = (uint32_t)strtoul(tab, NULL, 16);
        } else {
            size_t cl = lower_utf8((const uint8_t *)tab, strlen(tab), lc, sizeof(lc));
            EXT_SYNS[EXT_SYN_COUNT].canon_h = fnv1a_raw(lc, cl) ^ 0x33330001u;
        }
        EXT_SYN_COUNT++;
    }
    fclose(f); return 0;
}

static void expand_word(const EqmdIdx *idx, const uint8_t *w, size_t len, uint32_t lex[MAX_DOCS], int use_syn, int use_4g) {
    uint8_t st[128];
    size_t sl = stem_word(w, len, st);
    add_term_score(idx, fnv1a_raw(w, len), 256u, lex);
    add_term_score(idx, fnv1a_raw(st, sl) ^ 0x55550001u, 218u, lex);
    if (use_syn) {
        if (EXT_SYN_COUNT > 0) {
            for (size_t i = 0; i < EXT_SYN_COUNT; i++) {
                size_t pl = strlen(EXT_SYNS[i].pref);
                if ((len >= pl && memcmp(w, EXT_SYNS[i].pref, pl) == 0) ||
                    (sl >= pl && memcmp(st, EXT_SYNS[i].pref, pl) == 0)) {
                    add_term_score(idx, EXT_SYNS[i].canon_h, 179u, lex);
                }
            }
        }
#ifndef QMD_NO_BUILTIN_SYN
        else {
            for (size_t i = 0; i < QMD_SYN_COUNT; i++) {
                size_t pl = strlen(QMD_SYNS[i].pref);
                if ((len >= pl && memcmp(w, QMD_SYNS[i].pref, pl) == 0) ||
                    (sl >= pl && memcmp(st, QMD_SYNS[i].pref, pl) == 0)) {
                    add_term_score(idx, QMD_SYNS[i].canon_h, 179u, lex);
                }
            }
        }
#endif
    }
    if (use_4g) {
        size_t off[64], nc = 0;
        for (size_t i = 0; i < len && nc < 63; ) {
            off[nc++] = i;
            if ((w[i] & 0x80u) == 0) i += 1;
            else if ((w[i] & 0xE0u) == 0xC0u) i += 2;
            else if ((w[i] & 0xF0u) == 0xE0u) i += 3;
            else i += 4;
        }
        off[nc] = len;
        if (nc >= 4) {
            for (size_t i = 0; i + 4 <= nc; i++) {
                add_term_score(idx, fnv1a_raw(w + off[i], off[i + 4] - off[i]) ^ 0xA5A50001u, 64u, lex);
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

static int32_t dot_i8(const int8_t *a, const int8_t *b, uint32_t dim) {
    int32_t acc = 0; uint32_t i = 0;
#if defined(__ARM_FEATURE_DSP)
    for (; i + 1u < dim; i += 2u) {
        int32_t pa = ((int32_t)(int16_t)a[i] & 0xFFFF) | ((int32_t)(int16_t)a[i + 1u] << 16);
        int32_t pb = ((int32_t)(int16_t)b[i] & 0xFFFF) | ((int32_t)(int16_t)b[i + 1u] << 16);
        acc = smlabb(acc, pa, pb); acc = smlatt(acc, pa, pb);
    }
#endif
    for (; i < dim; i++) acc += (int32_t)a[i] * (int32_t)b[i];
    return acc;
}

static uint32_t isqrt_u64(uint64_t x) {
    uint64_t bit = 1ULL << 62, res = 0;
    while (bit > x) bit >>= 2;
    while (bit != 0) { if (x >= res + bit) { x -= res + bit; res = (res >> 1) + bit; } else res >>= 1; bit >>= 2; }
    return (uint32_t)res;
}

static int parse_q16_to_i8(const char *csv, int8_t *out, uint32_t dim) {
    int32_t tmp[512]; uint32_t i = 0; const char *p = csv; uint64_t ss = 0;
    if (dim > 512) return -1;
    while (*p && i < dim) {
        char *ep = NULL; long v = strtol(p, &ep, 10);
        if (ep == p) break;
        tmp[i++] = (int32_t)v; ss += (uint64_t)((int64_t)v * (int64_t)v);
        p = (*ep == ',') ? ep + 1 : ep;
    }
    if (i != dim) return -1;
    uint32_t nrm = isqrt_u64(ss); if (nrm < 1) nrm = 1;
    for (uint32_t k = 0; k < dim; k++) {
        int32_t q = (int32_t)(((int64_t)tmp[k] * 127LL) / (int64_t)nrm);
        out[k] = (int8_t)(q > 127 ? 127 : (q < -127 ? -127 : q));
    }
    return 0;
}

static int load_eqmd(const char *path, EqmdIdx *idx) {
    memset(idx, 0, sizeof(*idx));
    idx->fd = open(path, O_RDONLY); if (idx->fd < 0) return -1;
    if (pread(idx->fd, &idx->hdr, sizeof(EqmdHeader), 0) != (ssize_t)sizeof(EqmdHeader) ||
        idx->hdr.magic != EQMD_MAGIC || idx->hdr.version != EQMD_VERSION || idx->hdr.n_docs == 0 || idx->hdr.n_docs > MAX_DOCS) {
        close(idx->fd); return -2;
    }
    idx->vec_stride = (idx->hdr.vec_dim + 3u) & ~3u;
    size_t d_sz = (size_t)idx->hdr.n_docs * sizeof(EqmdDoc), t_sz = (size_t)idx->hdr.n_terms * sizeof(EqmdTerm);
    size_t p_sz = (size_t)idx->hdr.n_postings * sizeof(EqmdPost), v_sz = (size_t)idx->hdr.n_docs * idx->vec_stride;
    idx->docs = malloc(d_sz); idx->terms = t_sz ? malloc(t_sz) : NULL; idx->posts = p_sz ? malloc(p_sz) : NULL; idx->vecs = v_sz ? malloc(v_sz) : NULL;
    if (!idx->docs || (t_sz && !idx->terms) || (p_sz && !idx->posts) || (v_sz && !idx->vecs)) return -3;
    if (pread(idx->fd, idx->docs, d_sz, sizeof(EqmdHeader)) != (ssize_t)d_sz ||
        (t_sz && pread(idx->fd, idx->terms, t_sz, sizeof(EqmdHeader) + d_sz) != (ssize_t)t_sz) ||
        (p_sz && pread(idx->fd, idx->posts, p_sz, idx->hdr.post_off) != (ssize_t)p_sz) ||
        (v_sz && pread(idx->fd, idx->vecs, v_sz, idx->hdr.vec_off) != (ssize_t)v_sz)) return -4;
    return 0;
}

static void score_v2(const EqmdIdx *idx, const char *q, const int8_t *qv, uint32_t k_rrf, uint32_t wb, uint32_t wv, int use_syn, int use_4g,
                     uint32_t lex[MAX_DOCS], int32_t vec[MAX_DOCS], uint32_t rrf[MAX_DOCS]) {
    uint32_t n = idx->hdr.n_docs;
    memset(lex, 0, n * 4u); memset(vec, 0, n * 4u); memset(rrf, 0, n * 4u);
    const uint8_t *p = (const uint8_t *)q;
    while (*p) {
        while (*p && !is_tok_byte(*p)) p++;
        const uint8_t *s = p;
        while (*p && is_tok_byte(*p)) p++;
        if ((size_t)(p - s) >= 2u) {
            uint8_t low[128]; size_t ll = lower_utf8(s, (size_t)(p - s), low, sizeof(low));
            expand_word(idx, low, ll, lex, use_syn, use_4g);
        }
    }
    uint8_t used[MAX_DOCS]; memset(used, 0, n);
    for (uint32_t r = 1; r <= n; r++) {
        int best = -1;
        for (uint32_t d = 0; d < n; d++) if (!used[d] && lex[d] > 0 && (best < 0 || lex[d] > lex[best])) best = (int)d;
        if (best < 0) break;
        used[best] = 1; rrf[best] += (65536u * wb) / (k_rrf + r);
    }
    if (qv && idx->vecs && idx->hdr.vec_dim > 0) {
        for (uint32_t d = 0; d < n; d++) vec[d] = dot_i8(qv, idx->vecs + (size_t)d * idx->vec_stride, idx->hdr.vec_dim);
        memset(used, 0, n);
        for (uint32_t r = 1; r <= n; r++) {
            int best = -1;
            for (uint32_t d = 0; d < n; d++) if (!used[d] && (best < 0 || vec[d] > vec[best])) best = (int)d;
            if (best < 0) break;
            used[best] = 1; rrf[best] += (65536u * wv) / (k_rrf + r);
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 4 || strcmp(argv[1], "--search") != 0) {
        fprintf(stderr, "Usage: %s --search <idx.qmdx> <query> [--syn-file f.syn] [--vec-q16 csv] [--wb N] [--wv N] [--k N] [--nosyn] [--no4g] [-n TOPK]\n", argv[0]);
        return 2;
    }
    EqmdIdx idx; if (load_eqmd(argv[2], &idx) != 0) { fprintf(stderr, "load failed\n"); return 1; }
    int topk = 5, use_syn = 1, use_4g = 1; uint32_t k_rrf = 30, wb = 1, wv = 2;
    const char *vq16 = NULL; char qbuf[256]; size_t qp = 0; qbuf[0] = '\0';
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--vec-q16") == 0 && i + 1 < argc) vq16 = argv[++i];
        else if (strcmp(argv[i], "--wb") == 0 && i + 1 < argc) wb = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--wv") == 0 && i + 1 < argc) wv = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--k") == 0 && i + 1 < argc) k_rrf = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--syn-file") == 0 && i + 1 < argc) { if (load_syn_file(argv[++i]) != 0) { fprintf(stderr, "syn-file failed\n"); return 1; } }
        else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc) topk = atoi(argv[++i]);
        else if (strcmp(argv[i], "--nosyn") == 0) use_syn = 0;
        else if (strcmp(argv[i], "--no4g") == 0) use_4g = 0;
        else { if (qp && qp + 1 < sizeof(qbuf)) qbuf[qp++] = ' '; for (const char *s = argv[i]; *s && qp + 1 < sizeof(qbuf); s++) qbuf[qp++] = *s; qbuf[qp] = '\0'; }
    }
    int8_t *qv = NULL;
    if (vq16 && idx.hdr.vec_dim > 0) { qv = calloc(idx.vec_stride, 1); if (parse_q16_to_i8(vq16, qv, idx.hdr.vec_dim) != 0) { free(qv); qv = NULL; } }
    uint32_t lex[MAX_DOCS], rrf[MAX_DOCS]; int32_t vec[MAX_DOCS];
    uint64_t t0 = now_us();
    score_v2(&idx, qbuf, qv, k_rrf, wb, wv, use_syn, use_4g, lex, vec, rrf);
    uint64_t dt = now_us() - t0;
    uint8_t used[MAX_DOCS]; memset(used, 0, idx.hdr.n_docs);
    printf("QMD2_OK mode=%s us=%llu\n", qv ? "hybrid_rrf" : "bm25f_v2", (unsigned long long)dt);
    for (int r = 0; r < topk && r < (int)idx.hdr.n_docs; r++) {
        int best = -1;
        for (uint32_t d = 0; d < idx.hdr.n_docs; d++) if (!used[d] && (best < 0 || rrf[d] > rrf[best])) best = (int)d;
        if (best < 0 || rrf[best] == 0) break;
        used[best] = 1;
        printf("%d. #%s %s rrf=%u lex=%u vec=%d\n", r + 1, idx.docs[best].docid, idx.docs[best].action, rrf[best], lex[best], vec[best]);
    }
    free(qv); free(idx.docs); free(idx.terms); free(idx.posts); free(idx.vecs); close(idx.fd);
    return 0;
}
