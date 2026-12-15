/* Si el juego se cierra por una señal (SIGSEGV, SIGABRT...), escribe en pes6.log (stderr) qué señal fue,
 * la dirección que falló y la pila de llamadas, para no depender de adb logcat. */
#define _GNU_SOURCE
#include "crash.h"
#include <dlfcn.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <unwind.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>

struct bt { int n; };

static _Unwind_Reason_Code step(struct _Unwind_Context *c, void *arg) {
    struct bt *b = arg;
    const uintptr_t pc = _Unwind_GetIP(c);
    if (!pc) return _URC_END_OF_STACK;
    Dl_info di;
    char line[300];
    if (dladdr((void *)pc, &di) && di.dli_fname) {
        const char *f = strrchr(di.dli_fname, '/');
        f = f ? f + 1 : di.dli_fname;
        const long off = (long)(pc - (uintptr_t)di.dli_fbase);
        if (di.dli_sname)
            snprintf(line, sizeof line, "  #%02d %s %s+%ld (offset 0x%lx)\n", b->n, f, di.dli_sname, (long)(pc - (uintptr_t)di.dli_saddr), off);
        else
            snprintf(line, sizeof line, "  #%02d %s offset 0x%lx\n", b->n, f, off);
    } else {
        snprintf(line, sizeof line, "  #%02d pc 0x%lx\n", b->n, (long)pc);
    }
    if (write(2, line, strlen(line)) < 0) return _URC_END_OF_STACK;
    return ++b->n >= 40 ? _URC_END_OF_STACK : _URC_NO_REASON;
}

static void handler(int sig, siginfo_t *si, void *ctx) {
    (void)ctx;
    char head[200];
    snprintf(head, sizeof head, "\n[crash] senal %d (%s), direccion %p, hilo %ld\n", sig, strsignal(sig), si ? si->si_addr : NULL, (long)gettid());
    if (write(2, head, strlen(head)) < 0) {}
    struct bt b = { 0 };
    _Unwind_Backtrace(step, &b);
    signal(sig, SIG_DFL);                      /* y que Android haga lo suyo (tombstone) */
    raise(sig);
}

void pes6_crash_init(void) {
    static char stack[64 * 1024];              /* pila propia: un desbordamiento de pila tambien se registra */
    stack_t ss = { .ss_sp = stack, .ss_size = sizeof stack };
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    const int sigs[] = { SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE };
    for (unsigned i = 0; i < sizeof sigs / sizeof *sigs; i++) sigaction(sigs[i], &sa, NULL);
}

/* Vigilante: si el juego deja de dibujar cuadros durante 3 s (un bloqueo, que no genera ninguna señal),
 * pide a cada hilo su pila y la escribe en pes6.log. */
static const volatile uint64_t *g_progress;

static void dump_handler(int sig) {
    (void)sig;
    char name[32] = "?";
    char path[64];
    snprintf(path, sizeof path, "/proc/self/task/%ld/comm", (long)gettid());
    const int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        const ssize_t k = read(fd, name, sizeof name - 1);
        name[k > 0 ? k : 0] = 0;
        name[strcspn(name, "\n")] = 0;
        close(fd);
    }
    char head[120];
    snprintf(head, sizeof head, "[vigilante] hilo %ld (%s)\n", (long)gettid(), name);
    if (write(2, head, strlen(head)) < 0) {}
    struct bt b = { 0 };
    _Unwind_Backtrace(step, &b);
}

/* Solo los hilos del juego: los de Android (ART, binder, JIT...) no deben recibir la señal. */
static int ours(long tid) {
    char path[64], name[32] = { 0 };
    snprintf(path, sizeof path, "/proc/self/task/%ld/comm", tid);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (fgets(name, sizeof name, f)) name[strcspn(name, "\n")] = 0;
    fclose(f);
    static const char *skip[] = { "Signal Catcher", "perfetto", "ADB", "Jit", "HeapTask", "Reference", "Finalizer",
        "Binder", "RenderThread", "hwui", "Profile Saver", "queued-work", "Runtime", "FinalizerDaemon", "pool-",
        "mali", "Vulkan", "Choreographer", "OkHttp", "androidx", NULL };
    for (int i = 0; skip[i]; i++)
        if (!strncmp(name, skip[i], strlen(skip[i]))) return 0;
    return 1;
}

static void *watchdog(void *arg) {
    (void)arg;
    uint64_t last = *g_progress;
    int still = 0, dumps = 0;
    for (;;) {
        struct timespec ts = { 1, 0 };
        nanosleep(&ts, NULL);
        const uint64_t now = *g_progress;
        if (now != last || now == 0) { last = now; still = 0; continue; }      /* sin armar hasta el primer cuadro: la carga puede tardar */
        if (++still < 3 || dumps >= 3) continue;
        dumps++;
        still = 0;
        const char msg[] = "\n[vigilante] sin cuadros desde hace 3 s: pila de cada hilo\n";
        if (write(2, msg, sizeof msg - 1) < 0) {}
        DIR *d = opendir("/proc/self/task");
        if (!d) continue;
        struct dirent *e;
        const long me = (long)gettid();
        while ((e = readdir(d))) {
            const long tid = atol(e->d_name);
            if (tid <= 0 || tid == me) continue;
            if (!ours(tid)) continue;
            syscall(SYS_tgkill, getpid(), (pid_t)tid, SIGUSR2);
            struct timespec w = { 0, 150 * 1000 * 1000 };
            nanosleep(&w, NULL);                      /* que un hilo termine de escribir antes del siguiente */
        }
        closedir(d);
    }
    return NULL;
}

void pes6_watchdog_init(const volatile uint64_t *progress) {
    if (!getenv("PES6_VIGILANTE")) return;      /* solo para diagnosticar: apagado por defecto */
    g_progress = progress;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = dump_handler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGUSR2, &sa, NULL);
    pthread_t t;
    if (pthread_create(&t, NULL, watchdog, NULL) == 0) pthread_detach(t);
}
