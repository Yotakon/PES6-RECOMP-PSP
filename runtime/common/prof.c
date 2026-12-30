/* Muestreo de CPU para diagnosticar en el equipo (temporal): cada 4 ms de CPU consumida se anota en que
 * instruccion estaba el hilo que la gastaba. Solo cuenta en partido; cada ~30 s de partido vuelca al
 * registro las direcciones y sus veces. tools/prof_report.py las traduce a funciones con el mapa de
 * simbolos de la release. PES6_PROF=0 lo apaga. */
#define _GNU_SOURCE
#include "prof.h"
#include <dlfcn.h>
#include <link.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#ifndef sigev_notify_thread_id
#define sigev_notify_thread_id _sigev_un._tid
#endif

#define PROF_MAX 32768
typedef struct { uintptr_t pc, lr; int tid; } sample;
static sample g_buf[2][PROF_MAX];
static atomic_uint g_n[2];
static atomic_int g_cur, g_active;
static int g_on;

static void on_prof(int sig, siginfo_t *si, void *ctx) {
    (void)sig; (void)si;
    if (!atomic_load_explicit(&g_active, memory_order_relaxed)) return;
    const ucontext_t *u = ctx;
    uintptr_t pc = 0, lr = 0;
#if defined(__aarch64__)
    pc = (uintptr_t)u->uc_mcontext.pc;
    lr = (uintptr_t)u->uc_mcontext.regs[30];     /* quien llamo, para memcpy y demas hojas */
#elif defined(__x86_64__)
    pc = (uintptr_t)u->uc_mcontext.gregs[REG_RIP];
#else
    (void)u;
#endif
    const int b = atomic_load_explicit(&g_cur, memory_order_relaxed);
    const unsigned i = atomic_fetch_add_explicit(&g_n[b], 1, memory_order_relaxed);
    if (i < PROF_MAX) g_buf[b][i] = (sample){ pc, lr, (int)syscall(SYS_gettid) };
}

/* Cada hilo tiene su temporizador sobre su propio reloj de CPU, y la señal le llega a él. Con uno solo
 * para el proceso (ITIMER_PROF) las muestras de un hilo que la bloquea caian en otro (v1.1.96). */
void pes6_prof_thread(void) {
    if (!g_on) return;
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGPROF);
    pthread_sigmask(SIG_UNBLOCK, &s, NULL);
    struct sigevent ev;
    memset(&ev, 0, sizeof ev);
    ev.sigev_notify = SIGEV_THREAD_ID;
    ev.sigev_signo = SIGPROF;
    ev.sigev_notify_thread_id = (int)syscall(SYS_gettid);
    timer_t t;
    const struct itimerspec it = { { 0, 4000000 }, { 0, 4000000 } };
    if (timer_create(CLOCK_THREAD_CPUTIME_ID, &ev, &t) || timer_settime(t, 0, &it, NULL))
        fprintf(stderr, "[prof] el hilo %d se queda sin muestrear\n", ev.sigev_notify_thread_id);
}

void pes6_prof_init(void) {
    const char *e = getenv("PES6_PROF");
    if (e && *e == '0') return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGPROF, &sa, NULL)) return;
    g_on = 1;
    fprintf(stderr, "[prof] on: una muestra cada 4 ms de CPU de cada hilo, en partido\n");
}

static int cmp(const void *a, const void *b) {
    const sample *x = a, *y = b;
    if (x->tid != y->tid) return x->tid < y->tid ? -1 : 1;
    if (x->pc != y->pc) return x->pc < y->pc ? -1 : 1;
    return x->lr < y->lr ? -1 : x->lr > y->lr;
}

static uintptr_t g_lo, g_hi, g_base;       /* la libreria del juego: sin dladdr, que es lento con tantos simbolos */

static int find_self(struct dl_phdr_info *info, size_t size, void *arg) {
    (void)size; (void)arg;
    const uintptr_t me = (uintptr_t)find_self;
    uintptr_t lo = UINTPTR_MAX, hi = 0;
    for (int i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_LOAD) {
            const uintptr_t a = info->dlpi_addr + info->dlpi_phdr[i].p_vaddr, b = a + info->dlpi_phdr[i].p_memsz;
            if (a < lo) lo = a;
            if (b > hi) hi = b;
        }
    if (me < lo || me >= hi) return 0;
    g_lo = lo; g_hi = hi; g_base = info->dlpi_addr;
    return 1;
}

/* "+off" dentro de la libreria del juego; "nombre:simbolo" fuera de ella */
static int where(char *out, size_t len, uintptr_t a) {
    Dl_info d;
    if (a >= g_lo && a < g_hi) return snprintf(out, len, "+%llx", (unsigned long long)(a - g_base));
    if (!a || !dladdr((void *)a, &d) || !d.dli_fbase) return snprintf(out, len, "?");
    const char *n = d.dli_fname ? strrchr(d.dli_fname, '/') : NULL;
    return snprintf(out, len, "%s:%.60s", n ? n + 1 : "?", d.dli_sname ? d.dli_sname : "?");
}

static void dump(sample *s, unsigned n) {
    if (!g_hi && !dl_iterate_phdr(find_self, NULL)) return;
    qsort(s, n, sizeof *s, cmp);
    char line[900];
    int len = 0, tid = 0;
    for (unsigned i = 0, j; i < n; i = j) {
        for (j = i + 1; j < n && !cmp(&s[i], &s[j]); j++) {}
        if (s[i].tid != tid || len > 700) {
            if (len) fprintf(stderr, "%s\n", line);
            if (s[i].tid != tid) {
                tid = s[i].tid;
                char path[64], name[32] = "?";
                snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
                FILE *f = fopen(path, "r");
                if (f) { if (fgets(name, sizeof name, f)) name[strcspn(name, "\n")] = 0; fclose(f); }
                fprintf(stderr, "[prof] hilo %d %s\n", tid, name);
            }
            len = snprintf(line, sizeof line, "[prof] m %d", tid);
        }
        char pc[100], lr[100] = "";
        where(pc, sizeof pc, s[i].pc);
        if (pc[0] != '+' && s[i].lr) { lr[0] = '<'; where(lr + 1, sizeof lr - 1, s[i].lr); }
        len += snprintf(line + len, sizeof line - (size_t)len, " %s%s*%u", pc, lr, j - i);
    }
    if (len) fprintf(stderr, "%s\n", line);
}

void pes6_prof_tick(int in_match) {
    if (!g_on) return;
    atomic_store(&g_active, in_match);
    static int ticks;
    const int b = atomic_load(&g_cur);
    unsigned n = atomic_load(&g_n[b]);
    if (!n || (in_match && ++ticks < 6)) return;      /* ~30 s; lo que quede sale al acabar el partido */
    ticks = 0;
    atomic_store(&g_n[!b], 0);
    atomic_store(&g_cur, !b);
    n = atomic_load(&g_n[b]);
    fprintf(stderr, "[prof] bloque de %u muestras\n", n < PROF_MAX ? n : PROF_MAX);
    dump(g_buf[b], n < PROF_MAX ? n : PROF_MAX);
}
