#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define EANM_MAGIC   0x45414E4Du /* "EANM" */
#define EANM_VERSION 1u
#define MAX_DIM      64u
#define MAX_CLS      16u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t in_dim;
    uint32_t hidden_dim;
    uint32_t n_classes;
    uint32_t max_lbl;
} AnomHdr;

typedef struct {
    AnomHdr cfg;
    char *labels;
    int16_t *w1;   /* [hidden_dim * in_dim] Q15 */
    int32_t *b1;   /* [hidden_dim] Q15 */
    int16_t *w2;   /* [n_classes * hidden_dim] Q15 */
    int32_t *b2;   /* [n_classes] Q15 */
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

static inline int32_t clamp_i16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return v;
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

static int load_model(const char *path, AnomModel *m) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -2; }
    long sz = ftell(f);
    if (sz < (long)sizeof(AnomHdr)) { fclose(f); return -3; }
    rewind(f);
    uint8_t *buf = malloc((size_t)sz);
    if (!buf) { fclose(f); return -4; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return -5; }
    fclose(f);
    memcpy(&m->cfg, buf, sizeof(AnomHdr));
    if (m->cfg.magic != EANM_MAGIC || m->cfg.version != EANM_VERSION ||
        m->cfg.in_dim == 0 || m->cfg.in_dim > MAX_DIM ||
        m->cfg.hidden_dim == 0 || m->cfg.hidden_dim > MAX_DIM ||
        m->cfg.n_classes == 0 || m->cfg.n_classes > MAX_CLS) {
        free(buf); return -6;
    }
    size_t off = sizeof(AnomHdr);
    size_t lb = (size_t)m->cfg.n_classes * m->cfg.max_lbl;
    size_t w1b = (size_t)m->cfg.hidden_dim * m->cfg.in_dim * 2u;
    size_t b1b = (size_t)m->cfg.hidden_dim * 4u;
    size_t w2b = (size_t)m->cfg.n_classes * m->cfg.hidden_dim * 2u;
    size_t b2b = (size_t)m->cfg.n_classes * 4u;
    if (off + lb + w1b + b1b + w2b + b2b != (size_t)sz) { free(buf); return -7; }
    m->raw = buf;
    m->labels = (char *)(buf + off); off += lb;
    m->w1 = (int16_t *)(buf + off); off += w1b;
    m->b1 = (int32_t *)(buf + off); off += b1b;
    m->w2 = (int16_t *)(buf + off); off += w2b;
    m->b2 = (int32_t *)(buf + off);
    return 0;
}

static int predict(const AnomModel *m, const int16_t *x, int32_t *scores) {
    int16_t h[MAX_DIM];
    for (uint32_t i = 0; i < m->cfg.hidden_dim; i++) {
        int32_t acc = m->b1[i];
        const int16_t *w = m->w1 + (size_t)i * m->cfg.in_dim;
        for (uint32_t j = 0; j < m->cfg.in_dim; j++) acc = smlabb_i32(acc, w[j], x[j]);
        int32_t y = acc >> 12; /* ReLU Q15->Q15 scale */
        h[i] = (int16_t)(y > 0 ? clamp_i16(y) : 0);
    }
    int best = 0;
    for (uint32_t c = 0; c < m->cfg.n_classes; c++) {
        int32_t acc = m->b2[c];
        const int16_t *w = m->w2 + (size_t)c * m->cfg.hidden_dim;
        for (uint32_t i = 0; i < m->cfg.hidden_dim; i++) acc = smlabb_i32(acc, w[i], h[i]);
        scores[c] = acc;
        if (acc > scores[best]) best = (int)c;
    }
    return best;
}

int main(int argc, char **argv) {
    if (argc >= 4 && strcmp(argv[1], "--bench") == 0) {
        AnomModel m;
        if (load_model(argv[2], &m) != 0) { fprintf(stderr, "load failed\n"); return 1; }
        int iters = atoi(argv[3]);
        if (iters < 1) iters = 1;
        int16_t x[MAX_DIM];
        memset(x, 0, sizeof(x));
        for (uint32_t i = 0; i < m.cfg.in_dim; i++) x[i] = (int16_t)(1200 + (int)i * 150);
        int32_t sc[MAX_CLS];
        volatile int sink = 0;
        uint64_t t0 = now_us();
        for (int i = 0; i < iters; i++) sink += predict(&m, x, sc);
        uint64_t dt = now_us() - t0;
        int best = predict(&m, x, sc);
        printf("ANOM_BENCH label=%s iters=%d total_us=%llu per_frame_us=%llu mem_free_kb=%ld sink=%d\n",
               m.labels + (size_t)best * m.cfg.max_lbl, iters,
               (unsigned long long)dt, (unsigned long long)(dt / (uint64_t)iters),
               read_mem_kb("MemFree:"), sink);
        free(m.raw);
        return 0;
    }
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <model.bin> <f0,f1,...>\n   or: %s --bench <model.bin> <iters>\n", argv[0], argv[0]);
        return 2;
    }
    AnomModel m;
    if (load_model(argv[1], &m) != 0) { fprintf(stderr, "load failed\n"); return 1; }
    int16_t x[MAX_DIM];
    memset(x, 0, sizeof(x));
    uint32_t n = 0;
    char *tok = strtok(argv[2], ",");
    while (tok && n < m.cfg.in_dim) { x[n++] = (int16_t)clamp_i16(atoi(tok)); tok = strtok(NULL, ","); }
    int32_t sc[MAX_CLS];
    int best = predict(&m, x, sc);
    printf("%s|", m.labels + (size_t)best * m.cfg.max_lbl);
    for (uint32_t c = 0; c < m.cfg.n_classes; c++) printf("%s%d", c ? "," : "", sc[c]);
    putchar('\n');
    free(m.raw);
    return 0;
}
