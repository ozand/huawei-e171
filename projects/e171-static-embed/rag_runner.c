/* rag_runner.c — live CD1E153M evaluator for universal BM25F + StaticEmbed RRF RAG. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static unsigned long long now_us(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ULL + (unsigned long long)ts.tv_nsec / 1000ULL;
}
static int run_cap(char *const argv[], char *buf, size_t cap, unsigned long long *us_out) {
    int pfd[2]; if (pipe(pfd) != 0) return -1;
    unsigned long long t0 = now_us();
    pid_t pid = fork();
    if (pid == 0) { close(pfd[0]); dup2(pfd[1], 1); close(pfd[1]); execv(argv[0], argv); _exit(127); }
    close(pfd[1]); size_t n = 0;
    while (n + 1 < cap) { ssize_t r = read(pfd[0], buf + n, cap - 1 - n); if (r <= 0) break; n += (size_t)r; }
    buf[n] = '\0'; close(pfd[0]); int st = 0; waitpid(pid, &st, 0); *us_out = now_us() - t0; return st;
}
static int parse_rank(const char *qout, const char *gold) {
    const char *p = qout;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= 4 && p[0] >= '1' && p[0] <= '5' && p[1] == '.') {
            int r = p[0] - '0';
            const char *sp = memchr(p + 3, ' ', len - 3);
            if (sp) {
                const char *s1 = sp + 1, *sp2 = memchr(s1, ' ', (size_t)((p + len) - s1));
                size_t gl = strlen(gold), al = sp2 ? (size_t)(sp2 - s1) : (size_t)((p + len) - s1);
                if (gl == al && memcmp(s1, gold, gl) == 0) return r;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}
int main(int argc, char **argv) {
    if (argc < 4) return 2;
    const char *wb = argv[1], *wv = argv[2], *kk = argv[3];
    static char out[8192], qout[4096], vbuf[4096];
    FILE *f = fopen("/apps/docs_q.tsv", "r"); if (!f) return 1;
    char line[512]; int n = 0, r1 = 0, r5 = 0; unsigned long long tu_s = 0, tu_q = 0;
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        char *tab = strchr(line, '\t'); if (!tab) continue; *tab++ = '\0';
        unsigned long long ds = 0, dq = 0;
        if (strcmp(wv, "0") == 0) {
            char *aq[] = {"/bin/qm", "--search", "/apps/docs.qmdx", tab, "--nosyn", NULL};
            run_cap(aq, qout, sizeof(qout), &dq);
        } else {
            char *as[] = {"/bin/semb", "--embed", "/apps/d128.eemb", "/apps/d128.htbl", tab, NULL};
            run_cap(as, out, sizeof(out), &ds);
            char *vp = strstr(out, "|VEC="); if (!vp) continue;
            snprintf(vbuf, sizeof(vbuf), "%s", vp + 5);
            for (char *c = vbuf; *c; c++) if (*c == '\n' || *c == '\r') *c = '\0';
            char *aq[] = {"/bin/qm", "--search", "/apps/docs.qmdx", tab, "--nosyn", "--vec-q16", vbuf, "--wb", (char *)wb, "--wv", (char *)wv, "--k", (char *)kk, NULL};
            run_cap(aq, qout, sizeof(qout), &dq);
        }
        int rk = parse_rank(qout, line);
        if (rk == 1) r1++;
        if (rk >= 1 && rk <= 5) r5++;
        tu_s += ds; tu_q += dq; n++;
    }
    fclose(f);
    printf("RAG wb=%s wv=%s k=%s n=%d R1=%d/%d R5=%d/%d semb_avg_us=%llu qm_avg_us=%llu\n",
           wb, wv, kk, n, r1, n, r5, n, (unsigned long long)(n ? tu_s / (unsigned)n : 0),
           (unsigned long long)(n ? tu_q / (unsigned)n : 0));
    return 0;
}
