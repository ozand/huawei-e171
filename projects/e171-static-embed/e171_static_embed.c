/*
 * e171_static_embed.c — Zero-float, zero-libm ARMv5TE static embedding engine.
 * Streams Model2Vec / Potion INT8 embeddings (EEMB v1) + sorted FNV-1a token
 * table (ESLT v1) via pread() (~4 KiB RAM for 16K..200K vocabs).
 */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EEMB_MAGIC 0x45454D42u
#define ESLT_MAGIC 0x45534C54u
#define MAX_DIM    256u
#define MAX_DOCS   128u

typedef struct {
    int eemb_fd, htbl_fd;
    uint32_t vocab, dim, stride, scale_q24, n_htbl;
    uint32_t *htbl_ram; /* NULL when using pread() fallback */
} SModel;

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static long read_mem_kb(const char *key) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char line[128]; size_t kl = strlen(key); long v = -1;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, kl) == 0) { v = strtol(line + kl, NULL, 10); break; }
    }
    fclose(f); return v;
}

static uint32_t fnv1a_32(const uint8_t *s, size_t len) {
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < len; i++) { h ^= s[i]; h *= 0x01000193u; }
    return h;
}

static uint32_t isqrt_u64(uint64_t x) {
    uint64_t bit = 1ULL << 62, res = 0;
    while (bit > x) bit >>= 2;
    while (bit != 0) {
        if (x >= res + bit) { x -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return (uint32_t)res;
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

static int load_smodel(const char *eemb_p, const char *htbl_p, int cache_htbl, SModel *m) {
    memset(m, 0, sizeof(*m));
    m->eemb_fd = open(eemb_p, O_RDONLY);
    m->htbl_fd = open(htbl_p, O_RDONLY);
    if (m->eemb_fd < 0 || m->htbl_fd < 0) return -1;
    uint32_t eh[4], hh[4];
    if (pread(m->eemb_fd, eh, 16, 0) != 16 || eh[0] != EEMB_MAGIC || eh[2] == 0 || eh[2] > MAX_DIM) return -2;
    if (pread(m->htbl_fd, hh, 16, 0) != 16 || hh[0] != ESLT_MAGIC || hh[1] == 0) return -3;
    m->vocab = eh[1]; m->dim = eh[2]; m->scale_q24 = eh[3]; m->stride = (m->dim + 3u) & ~3u;
    m->n_htbl = hh[1];
    if (cache_htbl && m->n_htbl <= 131072u) {
        size_t bytes = (size_t)m->n_htbl * 8u;
        uint32_t *buf = (uint32_t *)malloc(bytes);
        if (buf && pread(m->htbl_fd, buf, bytes, 16) == (ssize_t)bytes) m->htbl_ram = buf;
        else free(buf);
    }
    return 0;
}

static void close_smodel(SModel *m) {
    free(m->htbl_ram); m->htbl_ram = NULL;
    if (m->eemb_fd >= 0) close(m->eemb_fd);
    if (m->htbl_fd >= 0) close(m->htbl_fd);
}

static int lookup_hash(const SModel *m, uint32_t h, uint32_t *row_out) {
    uint32_t lo = 0, hi = m->n_htbl;
    if (m->htbl_ram) {
        while (lo < hi) {
            uint32_t mid = lo + ((hi - lo) >> 1);
            uint32_t mh = m->htbl_ram[(size_t)mid * 2u];
            if (mh == h) { *row_out = m->htbl_ram[(size_t)mid * 2u + 1u]; return 1; }
            if (mh < h) lo = mid + 1u; else hi = mid;
        }
        return 0;
    }
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        uint32_t pair[2];
        if (pread(m->htbl_fd, pair, 8, 16 + (off_t)mid * 8) != 8) return 0;
        if (pair[0] == h) { *row_out = pair[1]; return 1; }
        if (pair[0] < h) lo = mid + 1u; else hi = mid;
    }
    return 0;
}

static int add_row(const SModel *m, uint32_t row_id, int32_t acc[MAX_DIM]) {
    if (row_id >= m->vocab) return 0;
    int8_t buf[MAX_DIM];
    if (pread(m->eemb_fd, buf, m->stride, 16 + (off_t)row_id * (off_t)m->stride) != (ssize_t)m->stride) return 0;
    for (uint32_t j = 0; j < m->dim; j++) acc[j] += (int32_t)buf[j];
    return 1;
}

static int is_tok_byte(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c >= 0x80;
}

static size_t lower_utf8_chars(const uint8_t *s, size_t len, uint8_t *out, size_t cap, size_t off[64], size_t *nc_out) {
    size_t j = 0, nc = 0;
    for (size_t i = 0; i < len && j + 4 < cap && nc < 63; ) {
        off[nc++] = j;
        if (s[i] >= 'A' && s[i] <= 'Z') { out[j++] = (uint8_t)(s[i] + 32); i++; }
        else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] == 0x81) { out[j++] = 0xD0; out[j++] = 0xB5; i += 2; }
        else if (i + 1 < len && s[i] == 0xD1 && s[i + 1] == 0x91) { out[j++] = 0xD0; out[j++] = 0xB5; i += 2; }
        else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] >= 0x90 && s[i + 1] <= 0x9F) { out[j++] = 0xD0; out[j++] = (uint8_t)(s[i + 1] + 0x20u); i += 2; }
        else if (i + 1 < len && s[i] == 0xD0 && s[i + 1] >= 0xA0 && s[i + 1] <= 0xAF) { out[j++] = 0xD1; out[j++] = (uint8_t)(s[i + 1] - 0x20u); i += 2; }
        else if ((s[i] & 0x80u) == 0) { out[j++] = s[i++]; }
        else if ((s[i] & 0xE0u) == 0xC0u && i + 1 < len) { out[j++] = s[i++]; out[j++] = s[i++]; }
        else if ((s[i] & 0xF0u) == 0xE0u && i + 2 < len) { out[j++] = s[i++]; out[j++] = s[i++]; out[j++] = s[i++]; }
        else { out[j++] = s[i++]; }
    }
    off[nc] = j; out[j] = '\0'; *nc_out = nc;
    return j;
}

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

static void embed_text(const SModel *m, const char *text, int32_t q16_out[MAX_DIM], int8_t i8_out[MAX_DIM],
                       int *toks_out, int *hits_out) {
    int32_t acc[MAX_DIM]; memset(acc, 0, sizeof(acc));
    int toks = 0, hits = 0;
    const uint8_t *p = (const uint8_t *)text;
    uint8_t low[256], piece[260];
    while (*p) {
        while (*p && !is_tok_byte(*p)) p++;
        const uint8_t *s = p;
        while (*p && is_tok_byte(*p)) p++;
        size_t wlen = (size_t)(p - s);
        if (wlen == 0) break;
        if (wlen > 120) wlen = 120;
        size_t off[64], nc = 0;
        lower_utf8_chars(s, wlen, low, sizeof(low), off, &nc);
        size_t pos = 0; int pieces = 0;
        while (pos < nc && pieces < 8) {
            size_t best_end = pos; uint32_t best_row = 0; int found = 0;
            size_t max_end = (nc - pos > 24) ? pos + 24 : nc;
            for (size_t end = max_end; end > pos; end--) {
                size_t bl = off[end] - off[pos], plen = 0;
                if (pos == 0) { piece[0] = 0xE2; piece[1] = 0x96; piece[2] = 0x81; plen = 3; }
                memcpy(piece + plen, low + off[pos], bl); plen += bl;
                uint32_t rid = 0;
                if (lookup_hash(m, fnv1a_32(piece, plen), &rid)) { best_end = end; best_row = rid; found = 1; break; }
            }
            toks++; pieces++;
            if (found) { hits += add_row(m, best_row, acc); pos = best_end; }
            else { pos++; }
        }
    }
    uint64_t ss = 0;
    for (uint32_t j = 0; j < m->dim; j++) ss += (uint64_t)((int64_t)acc[j] * (int64_t)acc[j]);
    uint32_t nrm = isqrt_u64(ss); if (nrm < 1) nrm = 1;
    for (uint32_t j = 0; j < m->dim; j++) {
        if (q16_out) q16_out[j] = (int32_t)(((int64_t)acc[j] * 65536LL) / (int64_t)nrm);
        if (i8_out) {
            int32_t q = (int32_t)(((int64_t)acc[j] * 127LL) / (int64_t)nrm);
            i8_out[j] = (int8_t)(q > 127 ? 127 : (q < -127 ? -127 : q));
        }
    }
    if (toks_out) *toks_out = toks;
    if (hits_out) *hits_out = hits;
}

static int run_sim(const SModel *m, const char *corp_p, const char *qry_p) {
    static char dids[MAX_DOCS][64];
    static int8_t dvecs[MAX_DOCS][MAX_DIM];
    FILE *cf = fopen(corp_p, "r"); if (!cf) return 1;
    char line[1024]; uint32_t nd = 0; int32_t q16[MAX_DIM];
    uint64_t t0 = now_us();
    while (nd < MAX_DOCS && fgets(line, sizeof(line), cf)) {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        char *tab = strchr(line, '\t'); if (!tab) continue; *tab++ = '\0';
        snprintf(dids[nd], 64, "%s", line);
        embed_text(m, tab, q16, dvecs[nd], NULL, NULL); nd++;
    }
    fclose(cf);
    uint64_t idx_us = now_us() - t0;

    FILE *qf = fopen(qry_p, "r"); if (!qf) return 1;
    uint32_t nq = 0, r1 = 0, r5 = 0; uint64_t qt_tot = 0; int th = 0, tt = 0;
    while (fgets(line, sizeof(line), qf)) {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        char *tab = strchr(line, '\t'); if (!tab) continue; *tab++ = '\0';
        int8_t qv[MAX_DIM]; int tk = 0, hk = 0;
        uint64_t q0 = now_us();
        embed_text(m, tab, NULL, qv, &tk, &hk);
        int32_t sc[MAX_DOCS];
        for (uint32_t d = 0; d < nd; d++) sc[d] = dot_i8(qv, dvecs[d], m->dim);
        uint64_t dt = now_us() - q0;
        qt_tot += dt; tt += tk; th += hk; nq++;
        int used[MAX_DOCS] = {0}, found_rank = 0;
        for (int r = 1; r <= 5 && r <= (int)nd; r++) {
            int b = -1;
            for (uint32_t d = 0; d < nd; d++) if (!used[d] && (b < 0 || sc[d] > sc[b])) b = (int)d;
            if (b < 0) break;
            used[b] = 1;
            if (strcmp(dids[b], line) == 0) { found_rank = r; break; }
        }
        if (found_rank == 1) r1++;
        if (found_rank >= 1 && found_rank <= 5) r5++;
    }
    fclose(qf);
    printf("SEMB_SIM htbl=%s docs=%u queries=%u dim=%u vocab=%u idx_us=%llu q_avg_us=%llu r1=%u/%u r5=%u/%u hit=%d/%d mf_kb=%ld\n",
           m->htbl_ram ? "ram" : "pread", nd, nq, m->dim, m->vocab, (unsigned long long)idx_us,
           (unsigned long long)(nq ? qt_tot / nq : 0), r1, nq, r5, nq, th, tt, read_mem_kb("MemFree:"));
    return 0;
}

int main(int argc, char **argv) {
    int cache_htbl = 1, argi = 1;
    if (argc >= 2 && strcmp(argv[1], "--no-htbl-cache") == 0) { cache_htbl = 0; argi = 2; }
    if (argc - argi < 4) {
        fprintf(stderr, "Usage:\n  %s [--no-htbl-cache] --embed <m.eemb> <m.htbl> <text...>\n  %s [--no-htbl-cache] --bench <m.eemb> <m.htbl> <iters> <text...>\n  %s [--no-htbl-cache] --sim <m.eemb> <m.htbl> <corpus.tsv> <queries.tsv>\n", argv[0], argv[0], argv[0]);
        return 2;
    }
    const char *mode = argv[argi];
    SModel m;
    if (load_smodel(argv[argi + 1], argv[argi + 2], cache_htbl, &m) != 0) { fprintf(stderr, "load failed\n"); return 1; }
    int rc = 0;
    if (strcmp(mode, "--sim") == 0 && argc - argi >= 5) {
        rc = run_sim(&m, argv[argi + 3], argv[argi + 4]);
    } else if (strcmp(mode, "--bench") == 0 && argc - argi >= 5) {
        int iters = atoi(argv[argi + 3]); if (iters < 1) iters = 1;
        int32_t q16[MAX_DIM]; int tk = 0, hk = 0;
        uint64_t t0 = now_us();
        for (int i = 0; i < iters; i++) embed_text(&m, argv[argi + 4], q16, NULL, &tk, &hk);
        uint64_t dt = now_us() - t0;
        printf("SEMB_BENCH htbl=%s dim=%u vocab=%u iters=%d total_us=%llu per_req_us=%llu toks=%d hits=%d mf_kb=%ld sink=%d\n",
               m.htbl_ram ? "ram" : "pread", m.dim, m.vocab, iters, (unsigned long long)dt,
               (unsigned long long)(dt / (uint64_t)iters), tk, hk, read_mem_kb("MemFree:"), q16[0]);
    } else if (strcmp(mode, "--embed") == 0) {
        int32_t q16[MAX_DIM]; int tk = 0, hk = 0;
        uint64_t t0 = now_us();
        embed_text(&m, argv[argi + 3], q16, NULL, &tk, &hk);
        uint64_t dt = now_us() - t0;
        printf("SEMB_OK htbl=%s dim=%u toks=%d hits=%d us=%llu mf_kb=%ld|VEC=",
               m.htbl_ram ? "ram" : "pread", m.dim, tk, hk, (unsigned long long)dt, read_mem_kb("MemFree:"));
        for (uint32_t j = 0; j < m.dim; j++) printf("%s%d", j ? "," : "", q16[j]);
        putchar('\n');
    } else { rc = 2; }
    close_smodel(&m); return rc;
}
