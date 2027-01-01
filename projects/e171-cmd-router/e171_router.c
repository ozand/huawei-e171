#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ERTR_MAGIC   0x45525452u /* "ERTR" */
#define ERTR_VERSION 1u
#define MIN_N        3
#define MAX_N        5
#define MAX_CHARS    256
#define MAX_CLASSES  64

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t n_buckets;
    uint32_t n_classes;
    uint32_t max_label_len;
    uint32_t pad0;
} RouterHeader;

typedef struct {
    RouterHeader cfg;
    char *labels;       /* n_classes * max_label_len */
    int32_t *bias_q15;  /* [n_classes] */
    int16_t *w_q15;     /* [n_classes * n_buckets] */
    uint8_t *raw;
} RouterModel;

static uint32_t fnv1a_32(const uint8_t *data, size_t len) {
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint32_t)data[i];
        h *= 0x01000193u;
    }
    return h;
}

static inline int32_t smlabb_i32(int32_t acc, int16_t a, int16_t b) {
#if defined(__ARM_FEATURE_DSP)
    int32_t va = (int32_t)(uint16_t)a;
    int32_t vb = (int32_t)(uint16_t)b;
    __asm__ ("smlabb %0, %1, %2, %3" : "=r"(acc) : "r"(va), "r"(vb), "0"(acc));
    return acc;
#else
    return acc + (int32_t)a * (int32_t)b;
#endif
}

static int decode_utf8_norm(const char *s, uint32_t *cps, int max_cps) {
    int n = 0, prev_sp = 1;
    const uint8_t *p = (const uint8_t *)s;
    if (n < max_cps) cps[n++] = ' ';
    while (*p && n < max_cps - 1) {
        uint32_t cp = 0;
        if (*p < 0x80u) {
            cp = *p++;
        } else if ((*p & 0xE0u) == 0xC0u && (p[1] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu);
            p += 2;
        } else if ((*p & 0xF0u) == 0xE0u && p[1] && p[2]) {
            cp = ((uint32_t)(p[0] & 0x0Fu) << 12) |
                 ((uint32_t)(p[1] & 0x3Fu) << 6) | (uint32_t)(p[2] & 0x3Fu);
            p += 3;
        } else if ((*p & 0xF8u) == 0xF0u && p[1] && p[2] && p[3]) {
            cp = ((uint32_t)(p[0] & 0x07u) << 18) |
                 ((uint32_t)(p[1] & 0x3Fu) << 12) |
                 ((uint32_t)(p[2] & 0x3Fu) << 6) | (uint32_t)(p[3] & 0x3Fu);
            p += 4;
        } else {
            p++;
            continue;
        }
        if (cp >= 'A' && cp <= 'Z') cp += 32;
        else if (cp >= 0x0410u && cp <= 0x042Fu) cp += 0x20u;
        else if (cp == 0x0401u) cp = 0x0451u;
        int is_sp = (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r');
        if (is_sp) {
            if (!prev_sp) cps[n++] = ' ';
            prev_sp = 1;
        } else {
            cps[n++] = cp;
            prev_sp = 0;
        }
    }
    if (!prev_sp && n < max_cps) cps[n++] = ' ';
    return n;
}

static size_t encode_utf8(uint32_t cp, uint8_t *out) {
    if (cp < 0x80u) { out[0] = (uint8_t)cp; return 1; }
    if (cp < 0x800u) {
        out[0] = (uint8_t)(0xC0u | (cp >> 6));
        out[1] = (uint8_t)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        out[0] = (uint8_t)(0xE0u | (cp >> 12));
        out[1] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (uint8_t)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    out[0] = (uint8_t)(0xF0u | (cp >> 18));
    out[1] = (uint8_t)(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = (uint8_t)(0x80u | (cp & 0x3Fu));
    return 4;
}

static int load_router(const char *path, RouterModel *m) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -2; }
    long sz = ftell(f);
    if (sz < (long)sizeof(RouterHeader)) { fclose(f); return -3; }
    rewind(f);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return -4; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf); fclose(f); return -5;
    }
    fclose(f);
    memcpy(&m->cfg, buf, sizeof(RouterHeader));
    if (m->cfg.magic != ERTR_MAGIC || m->cfg.version != ERTR_VERSION ||
        m->cfg.n_classes == 0 || m->cfg.n_classes > MAX_CLASSES ||
        m->cfg.n_buckets == 0 || m->cfg.max_label_len == 0) {
        free(buf); return -6;
    }
    size_t off = sizeof(RouterHeader);
    size_t lbl_bytes = (size_t)m->cfg.n_classes * m->cfg.max_label_len;
    size_t bias_bytes = (size_t)m->cfg.n_classes * sizeof(int32_t);
    size_t w_bytes = (size_t)m->cfg.n_classes * m->cfg.n_buckets * sizeof(int16_t);
    if (off + lbl_bytes + bias_bytes + w_bytes != (size_t)sz) {
        free(buf); return -7;
    }
    m->raw = buf;
    m->labels = (char *)(buf + off); off += lbl_bytes;
    m->bias_q15 = (int32_t *)(buf + off); off += bias_bytes;
    m->w_q15 = (int16_t *)(buf + off);
    return 0;
}

static int predict_router(const RouterModel *m, const char *text, int32_t *scores) {
    uint32_t cps[MAX_CHARS];
    uint8_t gram[MAX_N * 4];
    int n_cps = decode_utf8_norm(text, cps, MAX_CHARS);
    uint32_t buckets[MAX_CHARS * (MAX_N - MIN_N + 1) + 128];
    int nb = 0;

    for (int n = MIN_N; n <= MAX_N; n++) {
        for (int i = 0; i <= n_cps - n; i++) {
            size_t len = 0;
            for (int k = 0; k < n; k++) len += encode_utf8(cps[i + k], gram + len);
            buckets[nb++] = fnv1a_32(gram, len) % m->cfg.n_buckets;
        }
    }
    /* H1.2: when flags (pad0) bit 0 is set, add salted word unigrams + bigrams (x2 weight) */
    if (m->cfg.pad0 & 1u) {
        uint8_t wbuf[128], prev[128], pair[260];
        size_t plen = 0;
        int i = 0;
        while (i < n_cps && nb + 4 < (int)(sizeof(buckets) / sizeof(buckets[0]))) {
            while (i < n_cps && cps[i] == ' ') i++;
            size_t wl = 0;
            while (i < n_cps && cps[i] != ' ' && wl + 4 < sizeof(wbuf)) {
                wl += encode_utf8(cps[i++], wbuf + wl);
            }
            if (wl > 0) {
                uint32_t hw = (fnv1a_32(wbuf, wl) ^ 0x57310001u) % m->cfg.n_buckets;
                buckets[nb++] = hw; buckets[nb++] = hw;
                if (plen > 0 && plen + 1 + wl < sizeof(pair)) {
                    memcpy(pair, prev, plen); pair[plen] = ' '; memcpy(pair + plen + 1, wbuf, wl);
                    uint32_t hb = (fnv1a_32(pair, plen + 1 + wl) ^ 0x57320002u) % m->cfg.n_buckets;
                    buckets[nb++] = hb; buckets[nb++] = hb;
                }
                memcpy(prev, wbuf, wl); plen = wl;
            }
        }
    }
    int32_t cnt = (nb > 0) ? nb : 1;
    int best = 0;
    for (uint32_t c = 0; c < m->cfg.n_classes; c++) {
        int32_t acc = m->bias_q15[c] * cnt;
        const int16_t *w_row = m->w_q15 + (size_t)c * m->cfg.n_buckets;
        for (int i = 0; i < nb; i++) acc = smlabb_i32(acc, w_row[buckets[i]], 1);
        scores[c] = acc;
        if (acc > scores[best]) best = (int)c;
    }
    return best;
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

int main(int argc, char **argv) {
    if (argc == 5 && strcmp(argv[1], "--bench") == 0) {
        RouterModel m;
        if (load_router(argv[2], &m) != 0) {
            fprintf(stderr, "Failed to load %s\n", argv[2]);
            return 1;
        }
        int iters = atoi(argv[3]);
        if (iters < 1) iters = 1;
        int32_t scores[MAX_CLASSES];
        volatile int sink = 0;
        uint64_t t0 = now_us();
        for (int i = 0; i < iters; i++) sink += predict_router(&m, argv[4], scores);
        uint64_t dt = now_us() - t0;
        int best = predict_router(&m, argv[4], scores);
        printf("ROUTER_BENCH label=%s iters=%d total_us=%llu per_req_us=%llu mem_free_kb=%ld sink=%d\n",
               m.labels + (size_t)best * m.cfg.max_label_len, iters,
               (unsigned long long)dt, (unsigned long long)(dt / (uint64_t)iters),
               read_mem_kb("MemFree:"), sink);
        free(m.raw);
        return 0;
    }
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <router.bin> <text...>\n", argv[0]);
        return 2;
    }
    char joined[512];
    size_t jpos = 0;
    for (int i = 2; i < argc && jpos + 1 < sizeof(joined); i++) {
        if (i > 2 && jpos + 1 < sizeof(joined)) joined[jpos++] = ' ';
        for (const char *p = argv[i]; *p && jpos + 1 < sizeof(joined); p++) joined[jpos++] = *p;
    }
    joined[jpos] = '\0';
    RouterModel m;
    if (load_router(argv[1], &m) != 0) {
        fprintf(stderr, "Failed to load %s\n", argv[1]);
        return 1;
    }
    int32_t scores[MAX_CLASSES];
    int best = predict_router(&m, joined, scores);
    printf("%s|", m.labels + (size_t)best * m.cfg.max_label_len);
    for (uint32_t c = 0; c < m.cfg.n_classes; c++) {
        printf("%s%d", c ? "," : "", scores[c]);
    }
    putchar('\n');
    free(m.raw);
    return 0;
}
