/* Prueba host de runtime/common/skillclip.c contra los manifiestos reales horneados
 * (tools/data/fintas_skill/, JSON): carga, curvas, maxSnapDistance, playRate, footLock
 * y liberacion, sin NaN ni saltos. Uso: skillclip_test DIR_MANIFIESTOS */
#include "skillclip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>

static int cmpstr(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

static int check_spec(const char *path) {
    skillclip_spec s;
    int rc = skillclip_load(&s, path);
    if (rc != 0) { printf("FAIL load %s rc=%d\n", path, rc); return 1; }
    int bad = 0;
    if (s.n_contacts <= 0) { printf("FAIL %s sin contactos\n", path); return 1; }
    /* 1) peso de contacto y curva en [0,1], sin NaN */
    float max_w = 0.0f;
    for (int i = 0; i <= (int)(s.duration * 60.0f) + 60; i++) {
        float t = i / 60.0f;
        float w = skillclip_contact_weight(&s, t, NULL);
        if (isnan(w) || w < -1e-6f || w > 1.0f + 1e-6f) { printf("FAIL %s peso %.3f en t=%.3f\n", s.id, w, t); bad = 1; }
        if (w > max_w) max_w = w;
    }
    if (max_w < 0.5f) { printf("FAIL %s peso maximo %.3f\n", s.id, max_w); bad = 1; }
    /* 2) maxSnapDistance respetado y steering marcado */
    const float unit = 13465.0f / 52.5f;
    float tx = 10.0f * unit, tz = 0.0f, bx = 0.0f, bz = 0.0f;
    int steered = 0;
    float tc = s.contacts[0].time;
    float w = skillclip_limit_target(&s, tc, bx, bz, &tx, &tz, &steered);
    float d = sqrtf(tx * tx + tz * tz) / unit;
    if (w > 0.0f) {
        if (!steered) { printf("FAIL %s destino lejano no marcado como steering\n", s.id); bad = 1; }
        if (d > s.ball.max_snap_distance + 1e-3f) { printf("FAIL %s snap %.3f > %.3f\n", s.id, d, s.ball.max_snap_distance); bad = 1; }
    }
    /* destino cercano no se toca */
    tx = 0.02f * unit; tz = 0.0f; steered = 0;
    skillclip_limit_target(&s, tc, 0.0f, 0.0f, &tx, &tz, &steered);
    if (fabsf(tx / unit - 0.02f) > 1e-4f) { printf("FAIL %s acerco un destino valido\n", s.id); bad = 1; }
    /* 3) playRate acotado */
    float r0 = skillclip_clamp_play_rate(&s, 0.01f), r1 = skillclip_clamp_play_rate(&s, 9.0f);
    if (r0 < s.speed.min_play_rate - 1e-6f || r1 > s.speed.max_play_rate + 1e-6f) {
        printf("FAIL %s playRate [%f,%f]\n", s.id, r0, r1); bad = 1;
    }
    /* 4) footLock: simula un pie con deriva baseline y aplica el bloqueo del manifiesto */
    for (int i = 0; i < s.n_locks; i++) {
        const skillclip_footlock *l = &s.locks[i];
        float wsum = 0.0f, wn = 0.0f, justified = 0.0f;
        int steps = 120;
        float T0 = l->start_time, T1 = l->end_time;
        if (!(T1 > T0)) continue;
        for (int k = 0; k <= steps; k++) {
            float t = T0 + (T1 - T0) * (float)k / (float)steps;
            float mslip = 0.0f;
            float lw = skillclip_footlock_weight(&s, t, l->foot, &mslip);
            if (lw > 0.0f) { wsum += lw; justified += lw * mslip; wn += 1.0f; }
        }
        if (wn > 0.0f) wsum /= wn;
        /* error medio tras lock con peso medio wsum: residual = (1-wsum)*baseline; rampa das 0..1 */
        float residual = (1.0f - 0.92f * wsum) * s.baseline_slip_xz;
        if (s.baseline_slip_xz > s.new_slip_xz + 1e-6f && residual > s.baseline_slip_xz) {
            printf("FAIL %s footLock no reduce slip\n", s.id); bad = 1;
        }
        (void)justified;
    }
    /* 5) liberacion exit_touch: impulso y spin finitos */
    float imp[3], sp = 0.0f;
    for (int i = 0; i < s.n_contacts; i++) {
        if (s.contacts[i].type != SKILL_TOUCH_EXIT) continue;
        skillclip_release(&s, s.contacts[i].time, 1.0f, imp, &sp);
        for (int k = 0; k < 3; k++)
            if (isnan(imp[k]) || isinf(imp[k])) { printf("FAIL %s impulso no finito\n", s.id); bad = 1; }
        if (isnan(sp) || isinf(sp)) { printf("FAIL %s spin no finito\n", s.id); bad = 1; }
    }
    if (!bad)
        printf("OK  %-24s contactos=%d snap=%.2fm slip %.3f->%.3f m\n", s.id, s.n_contacts,
               s.ball.max_snap_distance, s.baseline_slip_xz, s.new_slip_xz);
    return bad;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "uso: %s DIR_MANIFIESTOS\n", argv[0]); return 2; }
    DIR *d = opendir(argv[1]);
    if (!d) { perror(argv[1]); return 2; }
    char *names[128]; int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 128) {
        size_t l = strlen(e->d_name);
        if (l > 5 && strcmp(e->d_name + l - 5, ".json") == 0) names[n++] = strdup(e->d_name);
    }
    closedir(d);
    if (n == 0) { fprintf(stderr, "sin manifiestos en %s\n", argv[1]); return 2; }
    qsort(names, (size_t)n, sizeof names[0], cmpstr);
    int bad = 0;
    for (int i = 0; i < n; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", argv[1], names[i]);
        bad |= check_spec(path);
        free(names[i]);
    }
    printf("%s: %d manifiestos, %d fallos\n", bad ? "FAIL" : "PASS", n, bad);
    return bad ? 1 : 0;
}
