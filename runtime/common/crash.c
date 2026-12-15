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
