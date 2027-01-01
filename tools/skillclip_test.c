/* Prueba host de runtime/common/skillclip.c contra los manifiestos reales horneados
 * (tools/data/fintas_skill/, JSON): carga, curvas, maxSnapDistance, playRate, footLock,
 * liberacion, cota de salto del balon (dp/dv por tick) y ausencia de NaN/Inf.
 * Uso: skillclip_test DIR_MANIFIESTOS */
#include "skillclip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>

static int cmpstr(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
static int finite3(const float v[3]) { return isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]); }

static int check_spec(const char *path) {
    skillclip_spec s;
    int rc = skillclip_load(&s, path);
    if (rc != 0) { printf("FAIL load %s rc=%d\n", path, rc); return 1; }
    int bad = 0;
    if (s.n_contacts <= 0) { printf("FAIL %s sin contactos\n", path); return 1; }
    if (!isfinite(s.duration) || !isfinite(s.ball.max_snap_distance) ||
        !isfinite(s.ball.blend_in) || !isfinite(s.ball.blend_out) ||
        !isfinite(s.speed.min_play_rate) || !isfinite(s.speed.max_play_rate)) {
        printf("FAIL %s campos no finitos\n", s.id); bad = 1;
    }
    for (int i = 0; i < s.n_contacts; i++) {
        const skillclip_contact *c = &s.contacts[i];
        if (!finite3(c->impulse) || !isfinite(c->spin) || !isfinite(c->time) ||
            !isfinite(c->radius_offset) || !isfinite(c->foot_speed)) {
            printf("FAIL %s contacto %d no finito\n", s.id, i); bad = 1;
        }
    }
    /* 1) peso de contacto y curva en [0,1], sin NaN */
    float max_w = 0.0f;
    for (int i = 0; i <= (int)(s.duration * 60.0f) + 60; i++) {
        float t = i / 60.0f;
        float w = skillclip_contact_weight(&s, t, NULL);
        if (!isfinite(w) || w < -1e-6f || w > 1.0f + 1e-6f) { printf("FAIL %s peso %.3f en t=%.3f\n", s.id, w, t); bad = 1; }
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
    /* destino cercano no se toca en el pico (peso 1) */
    tx = 0.02f * unit; tz = 0.0f; steered = 0;
    skillclip_limit_target(&s, tc, 0.0f, 0.0f, &tx, &tz, &steered);
    if (fabsf(tx / unit - 0.02f) > 1e-4f) { printf("FAIL %s acerco un destino valido\n", s.id); bad = 1; }
    /* en el borde de la ventana el acoplamiento se escala por el peso 0..1 */
    if (s.ball.blend_in > 0.0f) {
        tx = 10.0f * unit; tz = 0.0f; steered = 0;
        float te = tc - s.ball.blend_in + 0.01f;
        float we = skillclip_limit_target(&s, te, 0.0f, 0.0f, &tx, &tz, &steered);
        float de = hypotf(tx, tz) / unit;
        if (!(we > 0.0f) || de > s.ball.max_snap_distance * we + 1e-3f) {
            printf("FAIL %s peso de borde %.3f no escala el destino (%.3f m)\n", s.id, we, de); bad = 1;
        }
    }
    /* 2b) sin residual de snap fuera de la ultima ventana: peso 0, destino intacto */
    float last_end = 0.0f;
    for (int i = 0; i < s.n_contacts; i++) {
        float e = s.contacts[i].time + s.ball.blend_out;
        if (e > last_end) last_end = e;
    }
    float sx = 12.0f * unit, sz = 7.0f * unit, ox = sx, oz = sz;
    steered = -1;
    w = skillclip_limit_target(&s, last_end + 0.1001f, 0.0f, 0.0f, &sx, &sz, &steered);
    if (w != 0.0f || steered != 0 || sx != ox || sz != oz) {
        printf("FAIL %s residual tras la ventana (w=%.3f steered=%d)\n", s.id, w, steered); bad = 1;
    }
    /* 3) playRate acotado */
    float r0 = skillclip_clamp_play_rate(&s, 0.01f), r1 = skillclip_clamp_play_rate(&s, 9.0f);
    if (r0 < s.speed.min_play_rate - 1e-6f || r1 > s.speed.max_play_rate + 1e-6f) {
        printf("FAIL %s playRate [%f,%f]\n", s.id, r0, r1); bad = 1;
    }
    /* 4) footLock: simula un pie con deriva baseline repartida en la ventana del lock y mide el residual XZ */
    float sim_slip = 0.0f;
    for (int i = 0; i < s.n_locks; i++) {
        const skillclip_footlock *l = &s.locks[i];
        float T0 = l->start_time, T1 = l->end_time;
        if (!(T1 > T0)) continue;
        int steps = (int)((T1 - T0) * 60.0f + 0.5f);
        if (steps < 2) steps = 2;
        float drift = s.baseline_slip_xz;
        float v = drift / (T1 - T0);
        float foot = 0.0f, anchor = 0.0f, maxd = 0.0f;
        for (int k = 0; k <= steps; k++) {
            float t = T0 + (T1 - T0) * (float)k / (float)steps;
            if (k > 0) foot += v * (T1 - T0) / (float)steps;
            float mslip = 0.0f;
            float lw = skillclip_footlock_weight(&s, t, l->foot, &mslip);
            if (lw > 0.0f) foot += (anchor - foot) * lw;
            if (!isfinite(foot)) { printf("FAIL %s footLock no finito\n", s.id); bad = 1; break; }
            if (fabsf(foot) > maxd) maxd = fabsf(foot);
        }
        if (maxd > sim_slip) sim_slip = maxd;
        if (drift > 1e-6f && maxd >= drift) {
            printf("FAIL %s footLock no reduce slip (%.4f >= %.4f)\n", s.id, maxd, drift); bad = 1;
        }
    }
    /* 5) liberacion exit_touch: impulso y spin finitos y acotados en todo el clip y con cualquier playRate */
    float max_imp = 0.0f, max_spin = 0.0f;
    for (int i = 0; i < s.n_contacts; i++) {
        if (s.contacts[i].type != SKILL_TOUCH_EXIT) continue;
        float m = sqrtf(s.contacts[i].impulse[0] * s.contacts[i].impulse[0] +
                        s.contacts[i].impulse[1] * s.contacts[i].impulse[1] +
                        s.contacts[i].impulse[2] * s.contacts[i].impulse[2]);
        if (m > max_imp) max_imp = m;
        if (fabsf(s.contacts[i].spin) > max_spin) max_spin = fabsf(s.contacts[i].spin);
    }
    float rates[3] = { s.speed.min_play_rate, 1.0f, s.speed.max_play_rate };
    for (int ri = 0; ri < 3; ri++) {
        float dt = (1.0f / 60.0f) * rates[ri];
        int ticks = (int)((s.duration + s.ball.blend_out + 0.15f) / dt) + 2;
        for (int i = 0; i <= ticks; i++) {
            float t = i * dt;
            float ww = skillclip_contact_weight(&s, t, NULL);
            float imp[3], sp = 0.0f;
            if (!isfinite(ww)) { printf("FAIL %s peso no finito\n", s.id); bad = 1; break; }
            skillclip_release(&s, t, ww, imp, &sp);
            if (!finite3(imp) || !isfinite(sp)) { printf("FAIL %s liberacion no finita\n", s.id); bad = 1; break; }
            float m = sqrtf(imp[0] * imp[0] + imp[1] * imp[1] + imp[2] * imp[2]);
            if (m > max_imp * 1.001f + 1e-4f) { printf("FAIL %s impulso %.3f > %.3f\n", s.id, m, max_imp); bad = 1; }
            if (fabsf(sp) > max_spin + 1e-4f) { printf("FAIL %s spin %.3f > %.3f\n", s.id, fabsf(sp), max_spin); bad = 1; }
        }
    }
    /* 5b) release solo al cruzar exit_touch: en el toque = impulso/spin del manifiesto; lejos = 0 */
    for (int i = 0; i < s.n_contacts; i++) {
        if (s.contacts[i].type != SKILL_TOUCH_EXIT) continue;
        const skillclip_contact *c = &s.contacts[i];
        float imp[3], sp = 0.0f;
        skillclip_release(&s, c->time, 1.0f, imp, &sp);
        for (int k = 0; k < 3; k++) {
            if (fabsf(imp[k] - c->impulse[k]) > 1e-3f) {
                printf("FAIL %s release en exit_touch difiere del manifiesto\n", s.id); bad = 1;
            }
        }
        if (fabsf(sp - c->spin) > 1e-3f) { printf("FAIL %s spin en exit_touch difiere\n", s.id); bad = 1; }
        skillclip_release(&s, c->time + s.ball.blend_out + 0.05f, 1.0f, imp, &sp);
        if (imp[0] != 0.0f || imp[1] != 0.0f || imp[2] != 0.0f || sp != 0.0f) {
            printf("FAIL %s release fuera de la ventana de exit_touch\n", s.id); bad = 1;
        }
    }
    /* 6) simulacion del acoplamiento hibrido por tick (3 playRate): sin NaN/Inf, cota de dp y dv,
     * degradacion a steering si el destino supera maxSnapDistance. */
    for (int ri = 0; ri < 3; ri++) {
        float dt = (1.0f / 60.0f) * rates[ri];
        int ticks = (int)((s.duration + s.ball.blend_out + 0.15f) / dt) + 2;
        float px = 0.0f, pz = 0.0f, vx = 0.0f, vz = 0.0f;
        for (int i = 0; i <= ticks; i++) {
            float t = i * dt;
            float lx = px + 10.0f * unit, lz = pz + 3.0f * unit;
            float wantx = lx, wantz = lz;
            int st = 0;
            float ww = skillclip_limit_target(&s, t, px, pz, &lx, &lz, &st);
            if (!isfinite(ww) || !isfinite(lx) || !isfinite(lz)) {
                printf("FAIL %s limit_target no finito\n", s.id); bad = 1; break;
            }
            float nx = px, nz = pz;
            if (ww > 0.0f) {
                float dl = hypotf(lx - px, lz - pz) / unit;
                if (dl > s.ball.max_snap_distance + 1e-3f) {
                    printf("FAIL %s destino limitado %.3f > snap %.3f\n", s.id, dl, s.ball.max_snap_distance); bad = 1;
                }
                if (!st) { printf("FAIL %s destino lejano sin steering\n", s.id); bad = 1; }
                nx = px + (lx - px) * ww * 0.2f;
                nz = pz + (lz - pz) * ww * 0.2f;
            } else if (st || lx != wantx || lz != wantz) {
                printf("FAIL %s toco destino fuera de ventana\n", s.id); bad = 1;
            }
            float dp = hypotf(nx - px, nz - pz) / unit;
            if (!isfinite(dp) || dp > s.ball.max_snap_distance * 0.2f + 1e-4f) {
                printf("FAIL %s dp/tick %.3f excesivo\n", s.id, dp); bad = 1;
            }
            float nvx = (nx - px) / unit / dt, nvz = (nz - pz) / unit / dt;
            float dv = hypotf(nvx - vx, nvz - vz);
            if (!isfinite(nvx) || !isfinite(nvz) || !isfinite(dv) || dv > 25.0f) {
                printf("FAIL %s dv/tick %.2f m/s excesivo o no finito\n", s.id, dv); bad = 1;
            }
            px = nx; pz = nz; vx = nvx; vz = nvz;
        }
    }
    if (!bad)
        printf("OK  %-24s contactos=%d snap=%.2fm slip %.3f->%.3f m (sim %.3f)\n", s.id, s.n_contacts,
               s.ball.max_snap_distance, s.baseline_slip_xz, s.new_slip_xz, sim_slip);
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
