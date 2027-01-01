#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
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
static int load_tsv(const char *path, char lines[64][512], char *intent[64], char *cat[64], char *ids[64], char *text[64]) {
    FILE *f = fopen(path, "r"); if (!f) return 0;
    int k = 0;
    while (k < 64 && fgets(lines[k], 512, f)) {
        size_t l = strlen(lines[k]);
        while (l && (lines[k][l-1]=='\n' || lines[k][l-1]=='\r')) lines[k][--l]='\0';
        char *p1 = strchr(lines[k], '\t'); if (!p1) continue; *p1++ = '\0';
        char *p2 = strchr(p1, '\t'); if (!p2) continue; *p2++ = '\0';
        char *p3 = strchr(p2, '\t'); if (!p3) continue; *p3++ = '\0';
        intent[k] = lines[k]; cat[k] = p1; ids[k] = p2; text[k] = p3; k++;
    }
    fclose(f); return k;
}
static void parse_scores(const char *bar, int32_t scores[64], int *n_out, int32_t *mgn_out) {
    int32_t s1 = -2147483647, s2 = -2147483647; int k = 0; const char *p = bar;
    while (*p && k < 64) {
        char *ep = NULL; int32_t v = (int32_t)strtol(p, &ep, 10);
        if (ep == p) break;
        scores[k++] = v;
        if (v > s1) { s2 = s1; s1 = v; } else if (v > s2) s2 = v;
        p = (*ep == ',') ? ep + 1 : ep;
    }
    *n_out = k; *mgn_out = (k >= 2) ? (s1 - s2) : 0;
}
static void print_top5_csv(char *qout) {
    char *p = qout; int first = 1;
    while (*p) {
        char *nl = strchr(p, '\n'); if (nl) *nl = '\0';
        if (p[0] >= '1' && p[0] <= '5' && p[1] == '.') {
            char *sp = strchr(p + 3, ' ');
            if (sp) { char *sp2 = strchr(sp + 1, ' '); if (sp2) *sp2 = '\0'; printf("%s%s", first ? "" : ",", sp + 1); first = 0; }
        }
        if (!nl) break;
        p = nl + 1;
    }
}
static int router_top5_csv(const char *rt_path, const int32_t scores[64], int ns, char *csv, size_t cap) {
    FILE *f = fopen(rt_path, "rb"); if (!f) return -1;
    uint32_t hdr[6]; if (fread(hdr, 4, 6, f) != 6 || hdr[0] != 0x45525452u) { fclose(f); return -2; }
    uint32_t nc = hdr[3], mll = hdr[4]; if (nc > 64 || (int)nc > ns) nc = (uint32_t)ns;
    char *lbl = (char *)malloc((size_t)nc * mll); if (!lbl) { fclose(f); return -3; }
    if (fread(lbl, 1, (size_t)nc * mll, f) != (size_t)nc * mll) { free(lbl); fclose(f); return -4; }
    fclose(f);
    uint8_t used[64] = {0}; size_t pos = 0; csv[0] = '\0';
    for (int r = 0; r < 5 && r < (int)nc; r++) {
        int b = -1;
        for (uint32_t c = 0; c < nc; c++) if (!used[c] && (b < 0 || scores[c] > scores[b])) b = (int)c;
        if (b < 0) break;
        used[b] = 1;
        pos += (size_t)snprintf(csv + pos, cap - pos, "%s%.*s", r ? "," : "", (int)mll, lbl + (size_t)b * mll);
    }
    free(lbl); return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    static char lines[64][512], out[12288], qout[4096], vec_buf[4096];
    char *intent[64], *cat[64], *ids[64], *text[64];
    int n = load_tsv("/apps/h56.tsv", lines, intent, cat, ids, text);
    if (strcmp(argv[1], "rt") == 0 && argc >= 5) {
        const char *mp = argv[2]; int a = atoi(argv[3]), b = atoi(argv[4]); if (b > n) b = n;
        for (int i = a; i < b; i++) {
            unsigned long long dt = 0; char *av[] = {"/bin/rt3", (char *)mp, text[i], NULL};
            run_cap(av, out, sizeof(out), &dt);
            char *bar = strchr(out, '|'); int32_t sc[64], mgn = 0; int ns = 0;
            if (bar) { *bar = '\0'; parse_scores(bar + 1, sc, &ns, &mgn); }
            for (char *p = out; *p; p++) if (*p == '\n' || *p == '\r') *p = '\0';
            printf("RT %d %s %llu %d %s\n", i, intent[i], dt, mgn, out);
        }
        return 0;
    }
    if (strcmp(argv[1], "qm2") == 0 && argc >= 4) {
        int a = atoi(argv[2]), b = atoi(argv[3]); if (b > n) b = n;
        int nosyn = (argc >= 5 && strcmp(argv[4], "--nosyn") == 0);
        int no4g  = (argc >= 5 && strcmp(argv[4], "--no4g") == 0);
        for (int i = a; i < b; i++) {
            unsigned long long dt = 0;
            char *av[8]; int ai = 0;
            av[ai++] = "/bin/qm2"; av[ai++] = "--search"; av[ai++] = "/apps/a2.qmdx"; av[ai++] = text[i];
            if (nosyn) av[ai++] = "--nosyn";
            if (no4g) av[ai++] = "--no4g";
            av[ai] = NULL;
            run_cap(av, out, sizeof(out), &dt);
            printf("QM2 %d %s %llu ", i, intent[i], dt);
            char *u = strstr(out, "us="); char *nl = u ? strchr(u, '\n') : NULL;
            if (nl) *nl = '\0';
            printf("[%s] ", u ? u : "");
            print_top5_csv(nl ? nl + 1 : out);
            putchar('\n');
        }
        return 0;
    }
    if (strcmp(argv[1], "moe") == 0 && argc >= 5) {
        const char *mp = argv[2]; int trie = atoi(argv[3]), i = atoi(argv[4]); if (i < 0 || i >= n) return 3;
        unsigned long long dt = 0;
        if (trie) {
            char *av[] = {"/bin/moe6", "--trie-gen", (char *)mp, "-", "/apps/tok.bin", "/apps/act56.txt", text[i], "36", NULL};
            run_cap(av, out, sizeof(out), &dt);
        } else {
            char *av[] = {"/bin/moe6", "--gen", (char *)mp, "-", "/apps/tok.bin", text[i], "36", NULL};
            run_cap(av, out, sizeof(out), &dt);
        }
        for (char *p = out; *p; p++) if (*p=='\n'||*p=='\r') *p=' ';
        printf("MOE %d %s %llu %s\n", i, intent[i], dt, out);
        return 0;
    }
    if (strcmp(argv[1], "moe5") == 0 && argc >= 5) {
        const char *mp = argv[2], *rp = argv[3]; int i = atoi(argv[4]); if (i < 0 || i >= n) return 3;
        unsigned long long dt_r = 0, dt_m = 0; char csv[256]; int32_t sc[64], mgn = 0; int ns = 0;
        char *ar[] = {"/bin/rt3", (char *)rp, text[i], NULL};
        run_cap(ar, out, sizeof(out), &dt_r);
        char *bar = strchr(out, '|');
        if (!bar) { printf("MOE5_ERR %d\n", i); return 1; }
        parse_scores(bar + 1, sc, &ns, &mgn);
        if (router_top5_csv(rp, sc, ns, csv, sizeof(csv)) != 0) { printf("MOE5_LBL_ERR %d\n", i); return 1; }
        char *am[] = {"/bin/moe6", "--trie-gen", (char *)mp, "-", "/apps/tok.bin", csv, text[i], "36", NULL};
        run_cap(am, out, sizeof(out), &dt_m);
        for (char *p = out; *p; p++) if (*p=='\n'||*p=='\r') *p=' ';
        printf("MOE5 %d %s rt_us=%llu moe_us=%llu top5=%s %s\n", i, intent[i], dt_r, dt_m, csv, out);
        return 0;
    }
    if (strcmp(argv[1], "echyb") == 0 && argc >= 3) {
        int i = atoi(argv[2]); if (i < 0 || i >= n) return 3;
        unsigned long long dt_ec = 0, dt_v = 0, dt_h = 0;
        char *a_ec[] = {"/bin/ec2", "--embed", "/apps/m3.bin", "/apps/m3.emb", ids[i], NULL};
        run_cap(a_ec, out, sizeof(out), &dt_ec);
        char *vp = strstr(out, "|VEC=");
        if (!vp) { printf("EC_ERR %d\n", i); return 1; }
        strncpy(vec_buf, vp + 5, sizeof(vec_buf) - 1);
        for (char *p = vec_buf; *p; p++) if (*p=='\n'||*p=='\r') *p='\0';
        *vp = '\0';
        char *a_vec[] = {"/bin/qm2", "--search", "/apps/a2.qmdx", text[i], "--vec-q16", vec_buf, "--wb", "0", "--wv", "1", "--k", "30", NULL};
        run_cap(a_vec, qout, sizeof(qout), &dt_v);
        printf("ECVEC %d %s ec_us=%llu qm_us=%llu %s | ", i, intent[i], dt_ec, dt_v, out);
        print_top5_csv(qout); putchar('\n');
        char *a_hyb[] = {"/bin/qm2", "--search", "/apps/a2.qmdx", text[i], "--vec-q16", vec_buf, "--wb", "1", "--wv", "2", "--k", "30", NULL};
        run_cap(a_hyb, qout, sizeof(qout), &dt_h);
        printf("ECHYB %d %s ec_us=%llu qm_us=%llu %s | ", i, intent[i], dt_ec, dt_h, out);
        print_top5_csv(qout); putchar('\n');
        return 0;
    }
    if (strcmp(argv[1], "ecbench") == 0) {
        unsigned long long dt = 0;
        char *a8[] = {"/bin/ec2", "--bench", "/apps/m3.bin", "/apps/m3.emb", "8", "1", NULL};
        run_cap(a8, out, sizeof(out), &dt); printf("%s", out);
        char *a16[] = {"/bin/ec2", "--bench", "/apps/m3.bin", "/apps/m3.emb", "16", "1", NULL};
        run_cap(a16, out, sizeof(out), &dt); printf("%s", out);
        return 0;
    }
    if (strcmp(argv[1], "rtbench") == 0 && argc >= 3) {
        unsigned long long dt = 0;
        char *a[] = {"/bin/rt3", "--bench", argv[2], "pause task 42", "50", NULL};
        run_cap(a, out, sizeof(out), &dt); printf("%s", out);
        return 0;
    }
    return 2;
}
