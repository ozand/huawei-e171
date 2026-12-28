#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <ucontext.h>
#include "jvm/jvm.h"
#include "jvm/garbage.h"

static void put_s(const char *s) {
    size_t n = 0; while (s[n]) n++;
    (void)write(1, s, n);
}
static void put_hex(unsigned long v) {
    static const char hx[] = "0123456789abcdef";
    char b[11]; b[0] = '0'; b[1] = 'x';
    for (int i = 0; i < 8; i++) b[2 + i] = hx[(v >> ((7 - i) * 4)) & 0xf];
    b[10] = '\0'; put_s(b);
}
static void on_sig(int sig, siginfo_t *si, void *uctx) {
    ucontext_t *uc = (ucontext_t *)uctx;
    put_s("\n[CRASH sig="); put_hex((unsigned long)sig);
    put_s(" addr="); put_hex((unsigned long)si->si_addr);
#ifdef __arm__
    put_s(" pc="); put_hex((unsigned long)uc->uc_mcontext.arm_pc);
    put_s(" lr="); put_hex((unsigned long)uc->uc_mcontext.arm_lr);
    put_s(" sp="); put_hex((unsigned long)uc->uc_mcontext.arm_sp);
#else
    (void)uc;
#endif
    put_s("]\n");
    _exit(128 + sig);
}

int main(int argc, char **argv) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_sig;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    put_s("E171_JVM_ENTER\n");
    if (argc < 3) {
        put_s("usage: e171-jvm <classpath_dir/> <MainClass> [args...]\n");
        return 2;
    }
    java_debug = 0;
    MAX_HEAP_SIZE = 2 * 1024 * 1024;
    fprintf(stdout, "E171_JVM_START cp=%s cls=%s heap=%lld\n",
            argv[1], argv[2], (long long)MAX_HEAP_SIZE);
    s32 rc = execute(argv[1], argv[2], argc - 3, (c8 **)(argv + 3));
    fprintf(stdout, "E171_JVM_RET=%d\n", (int)rc);
    return (int)rc;
}
