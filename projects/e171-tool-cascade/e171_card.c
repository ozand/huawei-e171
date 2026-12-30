#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ECDX_MAGIC   0x45434458u /* "ECDX" */
#define ECDX_VERSION 1u
#define KEY_LEN      32u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t n_cards;
} EcdxHeader;

typedef struct {
    char key[KEY_LEN];
    uint32_t offset;
    uint32_t length;
} EcdxEntry;

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L);
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <cards.bin> <action>\n", argv[0]);
        return 2;
    }
    uint64_t t0 = now_us();
    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) { fprintf(stderr, "ERR open %s\n", argv[1]); return 1; }

    EcdxHeader hdr;
    if (pread(fd, &hdr, sizeof(hdr), 0) != (ssize_t)sizeof(hdr) ||
        hdr.magic != ECDX_MAGIC || hdr.version != ECDX_VERSION || hdr.n_cards > 1024u) {
        close(fd); fprintf(stderr, "ERR bad header\n"); return 1;
    }

    int lo = 0, hi = (int)hdr.n_cards - 1;
    EcdxEntry ent;
    int found = 0;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        off_t off = (off_t)sizeof(hdr) + (off_t)mid * (off_t)sizeof(EcdxEntry);
        if (pread(fd, &ent, sizeof(ent), off) != (ssize_t)sizeof(ent)) break;
        ent.key[KEY_LEN - 1] = '\0';
        int cmp = strcmp(argv[2], ent.key);
        if (cmp == 0) { found = 1; break; }
        if (cmp < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    if (!found) {
        close(fd);
        printf("CARD_MISS action=%s\n", argv[2]);
        return 1;
    }
    if (ent.length > 4095u) ent.length = 4095u;
    char buf[4096];
    ssize_t n = pread(fd, buf, ent.length, (off_t)ent.offset);
    close(fd);
    if (n < 0) { fprintf(stderr, "ERR pread\n"); return 1; }
    buf[n] = '\0';
    uint64_t dt = now_us() - t0;
    printf("CARD_OK action=%s bytes=%zd us=%llu\n%s\n",
           argv[2], n, (unsigned long long)dt, buf);
    return 0;
}
