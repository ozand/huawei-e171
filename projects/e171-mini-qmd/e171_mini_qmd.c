/*
 * e171_mini_qmd.c — Zero-float, zero-libm ARMv5TE mini-QMD hybrid search engine.
 * Combines BM25 (Q16.16 postings) + INT8 EdgeCoder vectors (SMLABB/SMLATT) + RRF(k=60)
 * + zero-RAM pread() #docid:offset:len slice retrieval (modeled on tobi/qmd v2.9.0).
 */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EQMD_MAGIC   0x45514D44u
#define EQMD_VERSION 1u
#define MAX_DOCS     256

typedef struct {
    uint32_t magic, version, n_docs, vec_dim;
    uint32_t n_terms, n_postings, post_off, vec_off;
} EqmdHeader;

typedef struct {
    char docid[12];
    char action[32];
    char domain_ctx[36];
    uint32_t body_off;
    uint32_t body_len;
} EqmdDoc;

typedef struct {
    uint32_t hash;
    uint32_t post_start;
    uint32_t post_cnt;
} EqmdTerm;

typedef struct {
    uint32_t doc_id;
    uint32_t bm25_q16;
} EqmdPost;

typedef struct {
    EqmdHeader hdr;
    int fd;
    EqmdDoc *docs;
    EqmdTerm *terms;
    EqmdPost *posts;
    int8_t *vecs;
    uint32_t vec_stride;
} EqmdIdx;

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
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

static uint32_t fnv1a_lower_bytes(const uint8_t *s, size_t len) {
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < len; ) {
        if (s[i] >= 'A' && s[i] <= 'Z') {
            h ^= (uint32_t)(s[i] + 32); h *= 0x01000193u; i++;
        } else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] == 0x81) {
            h ^= 0xD1u; h *= 0x01000193u; h ^= 0x91u; h *= 0x01000193u; i += 2;
        } else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] >= 0x90 && s[i + 1] <= 0x9F) {
            h ^= 0xD0u; h *= 0x01000193u; h ^= (uint32_t)(s[i + 1] + 0x20u); h *= 0x01000193u; i += 2;
        } else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] >= 0xA0 && s[i + 1] <= 0xAF) {
            h ^= 0xD1u; h *= 0x01000193u; h ^= (uint32_t)(s[i + 1] - 0x20u); h *= 0x01000193u; i += 2;
        } else {
            h ^= s[i]; h *= 0x01000193u; i++;
        }
    }
    return h;
}

static int is_tok_byte(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}

static int load_eqmd(const char *path, EqmdIdx *idx) {
    memset(idx, 0, sizeof(*idx));
    idx->fd = open(path, O_RDONLY);
    if (idx->fd < 0) return -1;
    if (pread(idx->fd, &idx->hdr, sizeof(EqmdHeader), 0) != (ssize_t)sizeof(EqmdHeader) ||
        idx->hdr.magic != EQMD_MAGIC || idx->hdr.version != EQMD_VERSION || idx->hdr.n_docs == 0 || idx->hdr.n_docs > MAX_DOCS) {
        close(idx->fd); return -2;
    }
    idx->vec_stride = (idx->hdr.vec_dim + 3u) & ~3u;
    size_t d_sz = (size_t)idx->hdr.n_docs * sizeof(EqmdDoc);
    size_t t_sz = (size_t)idx->hdr.n_terms * sizeof(EqmdTerm);
    size_t p_sz = (size_t)idx->hdr.n_postings * sizeof(EqmdPost);
    size_t v_sz = (size_t)idx->hdr.n_docs * idx->vec_stride;
    idx->docs = (EqmdDoc *)malloc(d_sz);
    idx->terms = t_sz ? (EqmdTerm *)malloc(t_sz) : NULL;
    idx->posts = p_sz ? (EqmdPost *)malloc(p_sz) : NULL;
    idx->vecs = v_sz ? (int8_t *)malloc(v_sz) : NULL;
    if (!idx->docs || (t_sz && !idx->terms) || (p_sz && !idx->posts) || (v_sz && !idx->vecs)) {
        free(idx->docs); free(idx->terms); free(idx->posts); free(idx->vecs); close(idx->fd); return -3;
    }
    if (pread(idx->fd, idx->docs, d_sz, sizeof(EqmdHeader)) != (ssize_t)d_sz ||
        (t_sz && pread(idx->fd, idx->terms, t_sz, sizeof(EqmdHeader) + d_sz) != (ssize_t)t_sz) ||
        (p_sz && pread(idx->fd, idx->posts, p_sz, idx->hdr.post_off) != (ssize_t)p_sz) ||
        (v_sz && pread(idx->fd, idx->vecs, v_sz, idx->hdr.vec_off) != (ssize_t)v_sz)) {
        free(idx->docs); free(idx->terms); free(idx->posts); free(idx->vecs); close(idx->fd); return -4;
    }
    return 0;
}

static void free_eqmd(EqmdIdx *idx) {
    free(idx->docs); free(idx->terms); free(idx->posts); free(idx->vecs);
    if (idx->fd >= 0) close(idx->fd);
    idx->fd = -1;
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


#if defined(__ARM_FEATURE_DSP)
static inline int32_t smlabb(int32_t acc, int32_t a, int32_t b) {
    __asm__ volatile("smlabb %0, %1, %2, %3" : "=r"(acc) : "r"(a), "r"(b), "0"(acc));
    return acc;
}
static inline int32_t smlatt(int32_t acc, int32_t a, int32_t b) {
    __asm__ volatile("smlatt %0, %1, %2, %3" : "=r"(acc) : "r"(a), "r"(b), "0"(acc));
    return acc;
}
#endif

static int32_t dot_i8(const int8_t *a, const int8_t *b, uint32_t dim) {
    int32_t acc = 0;
    uint32_t i = 0;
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

static void score_query(const EqmdIdx *idx, const char *q, const int8_t *qvec,
                        uint32_t lex[MAX_DOCS], int32_t vec[MAX_DOCS], uint32_t rrf[MAX_DOCS]) {
    uint32_t n = idx->hdr.n_docs;
    memset(lex, 0, n * 4u);
    memset(vec, 0, n * 4u);
    memset(rrf, 0, n * 4u);

    const uint8_t *p = (const uint8_t *)q;
    while (*p) {
        while (*p && !is_tok_byte(*p)) p++;
        const uint8_t *s = p;
        while (*p && is_tok_byte(*p)) p++;
        if ((size_t)(p - s) >= 2u) {
            const EqmdTerm *t = find_term(idx, fnv1a_lower_bytes(s, (size_t)(p - s)));
            if (t) {
                for (uint32_t k = 0; k < t->post_cnt; k++) {
                    const EqmdPost *ps = &idx->posts[t->post_start + k];
                    if (ps->doc_id < n) lex[ps->doc_id] += ps->bm25_q16;
                }
            }
        }
    }
    if (qvec && idx->vecs && idx->hdr.vec_dim > 0) {
        for (uint32_t d = 0; d < n; d++) {
            vec[d] = dot_i8(qvec, idx->vecs + (size_t)d * idx->vec_stride, idx->hdr.vec_dim);
        }
    }
    /* Reciprocal Rank Fusion: RRF(k=60) in Q16.16 (65536 / (60 + rank)) */
    uint8_t used[MAX_DOCS];
    memset(used, 0, n);
    for (uint32_t r = 1; r <= n; r++) {
        int best = -1;
        for (uint32_t d = 0; d < n; d++) {
            if (!used[d] && lex[d] > 0 && (best < 0 || lex[d] > lex[best])) best = (int)d;
        }
        if (best < 0) break;
        used[best] = 1;
        rrf[best] += 65536u / (60u + r);
    }
    if (qvec && idx->vecs && idx->hdr.vec_dim > 0) {
        memset(used, 0, n);
        for (uint32_t r = 1; r <= n; r++) {
            int best = -1;
            for (uint32_t d = 0; d < n; d++) {
                if (!used[d] && (best < 0 || vec[d] > vec[best])) best = (int)d;
            }
            if (best < 0) break;
            used[best] = 1;
            rrf[best] += 65536u / (60u + r);
        }
    }
}

static int parse_vec_csv(const char *csv, int8_t *out, uint32_t dim) {
    uint32_t i = 0;
    const char *p = csv;
    while (*p && i < dim) {
        char *endp = NULL;
        long v = strtol(p, &endp, 10);
        if (endp == p) break;
        if (v > 127) v = 127; else if (v < -127) v = -127;
        out[i++] = (int8_t)v;
        p = (*endp == ',') ? endp + 1 : endp;
    }
    return (i == dim) ? 0 : -1;
}

static int run_get(const EqmdIdx *idx, const char *key, const char *slice) {
    uint64_t t0 = now_us();
    if (key[0] == '#') key++;
    int hit = -1;
    for (uint32_t d = 0; d < idx->hdr.n_docs; d++) {
        if (strcmp(idx->docs[d].docid, key) == 0 || strcmp(idx->docs[d].action, key) == 0) { hit = (int)d; break; }
    }
    if (hit < 0) { printf("GET_MISS key=%s\n", key); return 1; }
    const EqmdDoc *doc = &idx->docs[hit];
    uint32_t off = 0, len = doc->body_len;
    if (slice) {
        const char *col = strchr(slice, ':');
        off = (uint32_t)strtoul(slice, NULL, 10);
        if (col) len = (uint32_t)strtoul(col + 1, NULL, 10);
        if (off >= doc->body_len) { off = doc->body_len; len = 0; }
        else if (off + len > doc->body_len) len = doc->body_len - off;
    }
    char *buf = (char *)malloc(len + 1u);
    if (!buf) return 1;
    if (len && pread(idx->fd, buf, len, (off_t)(doc->body_off + off)) != (ssize_t)len) { free(buf); return 1; }
    buf[len] = '\0';
    printf("QMD_GET #%s %s off=%u len=%u us=%llu | %s\n%s",
           doc->docid, doc->action, off, len, (unsigned long long)(now_us() - t0), doc->domain_ctx, buf);
    if (len == 0 || buf[len - 1] != '\n') putchar('\n');
    free(buf);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage:\n  %s --search <idx.qmdx> <query> [--vec csv] [-k N]\n  %s --get <idx.qmdx> <docid|action> [off:len]\n  %s --bench <idx.qmdx> <iters>\n", argv[0], argv[0], argv[0]);
        return 2;
    }
    EqmdIdx idx;
    if (load_eqmd(argv[2], &idx) != 0) { fprintf(stderr, "load failed %s\n", argv[2]); return 1; }
    if (strcmp(argv[1], "--get") == 0 && argc >= 4) {
        int rc = run_get(&idx, argv[3], argc >= 5 ? argv[4] : NULL);
        free_eqmd(&idx); return rc;
    }
    if (strcmp(argv[1], "--bench") == 0 && argc >= 4) {
        int iters = atoi(argv[3]); if (iters <= 0) iters = 1000;
        uint32_t lex[MAX_DOCS], rrf[MAX_DOCS]; int32_t vec[MAX_DOCS];
        int8_t *qv = idx.hdr.vec_dim ? (int8_t *)calloc(idx.vec_stride, 1) : NULL;
        if (qv && idx.vecs) memcpy(qv, idx.vecs, idx.hdr.vec_dim);
        uint64_t t0 = now_us(); uint32_t sink = 0;
        for (int it = 0; it < iters; it++) {
            score_query(&idx, "покажи список задач", qv, lex, vec, rrf);
            sink += rrf[0];
        }
        uint64_t dt = now_us() - t0;
        printf("QMD_BENCH docs=%u terms=%u vec_dim=%u iters=%d total_us=%llu per_search_us=%llu mem_free_kb=%ld sink=%u\n",
               idx.hdr.n_docs, idx.hdr.n_terms, idx.hdr.vec_dim, iters,
               (unsigned long long)dt, (unsigned long long)(dt / (uint64_t)iters), read_mem_kb("MemFree:"), sink);
        free(qv); free_eqmd(&idx); return 0;
    }
    if (strcmp(argv[1], "--search") == 0 && argc >= 4) {
        int topk = 5; const char *vec_csv = NULL; char qbuf[256]; size_t qp = 0; qbuf[0] = '\0';
        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "--vec") == 0 && i + 1 < argc) { vec_csv = argv[++i]; }
            else if (strcmp(argv[i], "-k") == 0 && i + 1 < argc) { topk = atoi(argv[++i]); }
            else {
                if (qp && qp + 1 < sizeof(qbuf)) qbuf[qp++] = ' ';
                for (const char *s = argv[i]; *s && qp + 1 < sizeof(qbuf); s++) qbuf[qp++] = *s;
                qbuf[qp] = '\0';
            }
        }
        int8_t *qv = NULL;
        if (vec_csv && idx.hdr.vec_dim > 0) {
            qv = (int8_t *)calloc(idx.vec_stride, 1);
            if (parse_vec_csv(vec_csv, qv, idx.hdr.vec_dim) != 0) { free(qv); qv = NULL; }
        }
        uint32_t lex[MAX_DOCS], rrf[MAX_DOCS]; int32_t vec[MAX_DOCS];
        uint64_t t0 = now_us();
        score_query(&idx, qbuf, qv, lex, vec, rrf);
        uint64_t dt = now_us() - t0;
        uint8_t used[MAX_DOCS]; memset(used, 0, idx.hdr.n_docs);
        printf("QMD_OK mode=%s us=%llu\n", qv ? "hybrid_rrf" : "bm25", (unsigned long long)dt);
        for (int r = 0; r < topk && r < (int)idx.hdr.n_docs; r++) {
            int best = -1;
            for (uint32_t d = 0; d < idx.hdr.n_docs; d++) {
                if (!used[d] && (best < 0 || rrf[d] > rrf[best])) best = (int)d;
            }
            if (best < 0 || rrf[best] == 0) break;
            used[best] = 1;
            printf("%d. #%s %s rrf=%u lex=%u vec=%d | %s\n", r + 1, idx.docs[best].docid,
                   idx.docs[best].action, rrf[best], lex[best], vec[best], idx.docs[best].domain_ctx);
        }
        free(qv); free_eqmd(&idx); return 0;
    }
    free_eqmd(&idx);
    return 2;
}
