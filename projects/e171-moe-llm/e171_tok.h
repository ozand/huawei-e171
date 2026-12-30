#ifndef E171_TOK_H
#define E171_TOK_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ETOK_MAGIC   0x45544F4Bu /* "ETOK" */
#define ETOK_VERSION 1u
#define ETOK_PAD     0u
#define ETOK_BOS     1u
#define ETOK_EOS     2u
#define ETOK_BASE    3u

typedef struct {
    uint32_t vocab_size;
    uint32_t n_merges;
    uint16_t *a;
    uint16_t *b;
} Etok;

static inline void etok_free(Etok *t) {
    free(t->a); free(t->b);
    t->a = NULL; t->b = NULL; t->vocab_size = 0; t->n_merges = 0;
}

static inline int etok_load(const char *path, Etok *t) {
    memset(t, 0, sizeof(*t));
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint32_t hdr[4];
    if (fread(hdr, 4, 4, f) != 4 || hdr[0] != ETOK_MAGIC || hdr[1] != ETOK_VERSION) {
        fclose(f); return -2;
    }
    t->vocab_size = hdr[2];
    t->n_merges = hdr[3];
    if (t->n_merges > 0) {
        t->a = (uint16_t *)malloc((size_t)t->n_merges * 2u);
        t->b = (uint16_t *)malloc((size_t)t->n_merges * 2u);
        if (!t->a || !t->b) { fclose(f); etok_free(t); return -3; }
        for (uint32_t i = 0; i < t->n_merges; i++) {
            uint16_t pair[2];
            if (fread(pair, 2, 2, f) != 2) { fclose(f); etok_free(t); return -4; }
            t->a[i] = pair[0];
            t->b[i] = pair[1];
        }
    }
    fclose(f);
    return 0;
}

static inline int etok_rank(const Etok *t, uint32_t x, uint32_t y) {
    for (uint32_t r = 0; r < t->n_merges; r++) {
        if (t->a[r] == x && t->b[r] == y) return (int)r;
    }
    return -1;
}

static inline int etok_encode(const Etok *t, const char *s, uint32_t *out, int max_out) {
    int n = 0;
    for (const uint8_t *p = (const uint8_t *)s; *p && n < max_out; p++) {
        out[n++] = (uint32_t)(*p) + ETOK_BASE;
    }
    while (n >= 2) {
        int best_r = -1;
        uint32_t ba = 0, bb = 0;
        for (int i = 0; i < n - 1; i++) {
            int r = etok_rank(t, out[i], out[i + 1]);
            if (r >= 0 && (best_r < 0 || r < best_r)) {
                best_r = r; ba = out[i]; bb = out[i + 1];
            }
        }
        if (best_r < 0) break;
        uint32_t nid = ETOK_BASE + 256u + (uint32_t)best_r;
        int w = 0;
        for (int i = 0; i < n; ) {
            if (i + 1 < n && out[i] == ba && out[i + 1] == bb) {
                out[w++] = nid; i += 2;
            } else {
                out[w++] = out[i++];
            }
        }
        n = w;
    }
    return n;
}

static inline int etok_decode_one(const Etok *t, uint32_t id, uint8_t *buf, int pos, int cap) {
    if (pos >= cap || id < ETOK_BASE || id >= t->vocab_size) return pos;
    if (id < ETOK_BASE + 256u) {
        buf[pos++] = (uint8_t)(id - ETOK_BASE);
        return pos;
    }
    uint32_t r = id - (ETOK_BASE + 256u);
    pos = etok_decode_one(t, t->a[r], buf, pos, cap);
    pos = etok_decode_one(t, t->b[r], buf, pos, cap);
    return pos;
}

#endif
