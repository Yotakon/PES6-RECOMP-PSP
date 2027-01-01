/* skillclip.c — carga de SkillClipSpec y controlador hibrido (ver skillclip.h).
 * Sin malloc salvo el buffer temporal de lectura del JSON; todo queda en estructuras fijas. */
#include "skillclip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#ifndef PES6_SKILL_NO_GE
#include "ge.h"
#endif

static const char *find_key(const char *b, const char *key) {
    char pat[96];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(b, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p != ':') return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

static int get_num(const char *b, const char *key, float *out) {
    const char *p = find_key(b, key);
    if (!p) return 0;
    char *end = NULL;
    double v = strtod(p, &end);
    if (end == p) return 0;
    *out = (float)v;
    return 1;
}

static int get_str(const char *b, const char *key, char *out, size_t n) {
    const char *p = find_key(b, key);
    if (!p || *p != '"') return 0;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < n) out[i++] = *p++;
    out[i] = 0;
    return 1;
}

/* Copia el bloque [inicio, fin) del array/objeto de `key` (balance de corchetes). */
static int block_of(const char *b, const char *key, const char **lo, const char **hi) {
    const char *p = find_key(b, key);
    if (!p) return 0;
    if (*p != '[' && *p != '{') return 0;
    char open = *p, close = open == '[' ? ']' : '}';
    int depth = 0;
    const char *q = p;
    for (; *q; q++) {
        if (*q == open) depth++;
        else if (*q == close) {
            depth--;
            if (depth == 0) { *lo = p; *hi = q + 1; return 1; }
        }
    }
    return 0;
}

static int parse_curve(const char *b, const char *key, skillclip_pt *pts, int max) {
    const char *lo, *hi;
    if (!block_of(b, key, &lo, &hi)) return 0;
    int n = 0;
    const char *p = lo;
    while (p < hi && n < max) {
        while (p < hi && *p != '[') p++;
        if (p >= hi) break;
        p++;
        char *end = NULL;
        float t = strtof(p, &end);
        if (end == p) { p++; continue; }
        p = end;
        while (p < hi && (*p == ',' || *p == ' ' || *p == '\n' || *p == '\t' || *p == '\r')) p++;
        float w = strtof(p, &end);
        if (end == p) { p++; continue; }
        p = end;
        pts[n].t = t; pts[n].w = w; n++;
        while (p < hi && *p != ']') p++;
        if (p < hi) p++;
    }
    return n;
}

static int starts_with(const char *p, const char *s) { return strncmp(p, s, strlen(s)) == 0; }

int skillclip_load(skillclip_spec *out, const char *path) {
    if (!out || !path) return -1;
    memset(out, 0, sizeof *out);
    FILE *fp = fopen(path, "rb");
    if (!fp) return -2;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0 || sz > 4 * 1024 * 1024) { fclose(fp); return -3; }
    char *b = (char *)malloc((size_t)sz + 1);
    if (!b) { fclose(fp); return -4; }
    size_t rd = fread(b, 1, (size_t)sz, fp);
    fclose(fp);
    b[rd] = 0;

    if (!get_str(b, "id", out->id, sizeof out->id)) { free(b); return -5; }
    get_str(b, "clip", out->clip, sizeof out->clip);
    get_num(b, "duration", &out->duration);
    get_num(b, "fps", &out->fps);
    float mf = 15.0f;
    get_num(b, "motionFps", &mf);
    out->motion_fps = (int)(mf + 0.5f);
    char mode[32] = "clip_driven";
    get_str(b, "rootMotionMode", mode, sizeof mode);
    out->root_motion_mode = starts_with(mode, "baked") ? 0 : starts_with(mode, "code") ? 2 : 1;

    const char *lo, *hi;
    if (block_of(b, "contacts", &lo, &hi)) {
        const char *p = lo;
        while (p < hi && out->n_contacts < SKILL_MAX_CONTACTS) {
            const char *q = strstr(p, "\"time\"");
            if (!q || q >= hi) break;
            skillclip_contact c;
            memset(&c, 0, sizeof c);
            const char *e = q + 6;
            while (e < hi && *e != ',' && *e != '}' && *e != '\n') e++;
            char tmp[48];
            size_t len = (size_t)(e - (q + 6));
            if (len >= sizeof tmp) len = sizeof tmp - 1;
            memcpy(tmp, q + 6, len); tmp[len] = 0;
            c.time = strtof(tmp, NULL);
            /* campos del contacto en la ventana q..q+600 */
            size_t wlen = (size_t)(hi - q);
            if (wlen > 700) wlen = 700;
            char win[704];
            memcpy(win, q, wlen); win[wlen] = 0;
            char foot[8] = "R", type[16] = "feint_touch";
            get_str(win, "foot", foot, sizeof foot);
            get_str(win, "type", type, sizeof type);
            c.foot = (foot[0] == 'L') ? SKILL_FOOT_L : SKILL_FOOT_R;
            c.type = starts_with(type, "exit") ? SKILL_TOUCH_EXIT : starts_with(type, "approach") ? SKILL_TOUCH_APPROACH : SKILL_TOUCH_FEINT;
            get_num(win, "spin", &c.spin);
            get_num(win, "radiusOffset", &c.radius_offset);
            get_num(win, "footSpeed", &c.foot_speed);
            const char *ip = find_key(win, "impulse");
            if (ip && *ip == '[') {
                char *end = NULL;
                for (int k = 0; k < 3; k++) {
                    c.impulse[k] = strtof(ip, &end);
                    if (end == ip) break;
                    ip = end;
                    while (*ip == ',' || *ip == ' ') ip++;
                }
            }
            out->contacts[out->n_contacts++] = c;
            p = q + 6;
        }
    }

    const char *bc_lo, *bc_hi;
    if (block_of(b, "ballConstraint", &bc_lo, &bc_hi)) {
        char tmp[2048];
        size_t n = (size_t)(bc_hi - bc_lo);
        if (n >= sizeof tmp) n = sizeof tmp - 1;
        memcpy(tmp, bc_lo, n); tmp[n] = 0;
        get_num(tmp, "blendIn", &out->ball.blend_in);
        get_num(tmp, "blendOut", &out->ball.blend_out);
        get_num(tmp, "maxSnapDistance", &out->ball.max_snap_distance);
        out->ball.n_pos = parse_curve(tmp, "positionalWeightCurve", out->ball.pos_curve, SKILL_MAX_CURVE);
        out->ball.n_rot = parse_curve(tmp, "rotationalWeightCurve", out->ball.rot_curve, SKILL_MAX_CURVE);
        const char *ps = find_key(tmp, "preserveSpin");
        out->ball.preserve_spin = ps && starts_with(ps, "true");
    }

    if (block_of(b, "footLocks", &lo, &hi)) {
        const char *p = lo;
        while (p < hi && out->n_locks < SKILL_MAX_LOCKS) {
            const char *q = strstr(p, "\"foot\"");
            if (!q || q >= hi) break;
            size_t wlen = (size_t)(hi - q);
            if (wlen > 500) wlen = 500;
            char win[504];
            memcpy(win, q, wlen); win[wlen] = 0;
            skillclip_footlock l;
            memset(&l, 0, sizeof l);
            char foot[8] = "L";
            get_str(win, "foot", foot, sizeof foot);
            l.foot = (foot[0] == 'R') ? SKILL_FOOT_R : SKILL_FOOT_L;
            get_num(win, "startTime", &l.start_time);
            get_num(win, "endTime", &l.end_time);
            get_num(win, "maxAllowedSlip", &l.max_allowed_slip);
            const char *px = find_key(win, "lockXZ");
            l.lock_xz = px && starts_with(px, "true");
            const char *py = find_key(win, "lockY");
            l.lock_y = py && starts_with(py, "true");
            out->locks[out->n_locks++] = l;
            p = q + 6;
        }
    }

    if (block_of(b, "speedCompensation", &lo, &hi)) {
        char tmp[256];
        size_t n = (size_t)(hi - lo);
        if (n >= sizeof tmp) n = sizeof tmp - 1;
        memcpy(tmp, lo, n); tmp[n] = 0;
        get_num(tmp, "minPlayRate", &out->speed.min_play_rate);
        get_num(tmp, "maxPlayRate", &out->speed.max_play_rate);
        get_num(tmp, "blendTime", &out->speed.blend_time);
    }
    if (!(out->speed.min_play_rate > 0.0f) || !(out->speed.max_play_rate >= out->speed.min_play_rate)) {
        out->speed.min_play_rate = 0.85f; out->speed.max_play_rate = 1.15f; out->speed.blend_time = 0.08f;
    }
    if (!(out->ball.max_snap_distance > 0.0f)) out->ball.max_snap_distance = 0.25f;
    if (out->ball.n_pos < 2) {
        out->ball.pos_curve[0].t = 0.0f; out->ball.pos_curve[0].w = 0.0f;
        out->ball.pos_curve[1].t = 0.5f; out->ball.pos_curve[1].w = 1.0f;
        out->ball.pos_curve[2].t = 1.0f; out->ball.pos_curve[2].w = 0.0f;
        out->ball.n_pos = 3;
    }
    if (out->ball.n_rot < 2) {
        out->ball.rot_curve[0] = out->ball.pos_curve[0];
        out->ball.rot_curve[1] = out->ball.pos_curve[1];
        out->ball.rot_curve[2] = out->ball.pos_curve[2];
        out->ball.n_rot = out->ball.n_pos;
    }

    if (block_of(b, "metrics", &lo, &hi)) {
        char tmp[1024];
        size_t n = (size_t)(hi - lo);
        if (n >= sizeof tmp) n = sizeof tmp - 1;
        memcpy(tmp, lo, n); tmp[n] = 0;
        get_num(tmp, "contactGapM", &out->contact_gap_m);
        get_num(tmp, "baselineFootSlipXZ", &out->baseline_slip_xz);
        get_num(tmp, "baselineFootSlipY", &out->baseline_slip_y);
        get_num(tmp, "newFootSlipXZ", &out->new_slip_xz);
        get_num(tmp, "newFootSlipY", &out->new_slip_y);
        get_num(tmp, "ballSpeedJumpMps", &out->ball_speed_jump_mps);
        get_num(tmp, "exitVelocityError", &out->exit_velocity_error);
    }
    free(b);
    return out->n_contacts > 0 ? 0 : -6;
}

float skillclip_curve(const skillclip_pt *pts, int n, float u) {
    if (!pts || n <= 0) return 0.0f;
    if (u <= pts[0].t) return pts[0].w;
    if (u >= pts[n - 1].t) return pts[n - 1].w;
    for (int i = 1; i < n; i++) {
        if (u <= pts[i].t) {
            float d = pts[i].t - pts[i - 1].t;
            float k = d > 1e-6f ? (u - pts[i - 1].t) / d : 0.0f;
            k = k * k * (3.0f - 2.0f * k);        /* suavizado C1 determinista */
            return pts[i - 1].w + (pts[i].w - pts[i - 1].w) * k;
        }
    }
    return pts[n - 1].w;
}

float skillclip_contact_weight(const skillclip_spec *s, float time, int *contact_idx) {
    if (contact_idx) *contact_idx = -1;
    if (!s || s->n_contacts <= 0) return 0.0f;
    float best = 0.0f;
    int bi = -1;
    /* ventana de cada contacto: blendIn antes, blendOut despues; curva senoidal 0->1->0 */
    for (int i = 0; i < s->n_contacts; i++) {
        float t0 = s->contacts[i].time - s->ball.blend_in;
        float t1 = s->contacts[i].time + s->ball.blend_out;
        if (time < t0 || time > t1) continue;
        float u = (t1 > t0) ? (time - t0) / (t1 - t0) : 0.5f;
        float w = skillclip_curve(s->ball.pos_curve, s->ball.n_pos, u);
        if (w > best) { best = w; bi = i; }
    }
    if (contact_idx) *contact_idx = bi;
    return best < 0.0f ? 0.0f : best > 1.0f ? 1.0f : best;
}

float skillclip_limit_target(const skillclip_spec *s, float time, float bx, float bz,
                             float *tx, float *tz, int *steered) {
    if (steered) *steered = 0;
    if (!s) return 0.0f;
    int ci = -1;
    float w = skillclip_contact_weight(s, time, &ci);
    if (w <= 0.0f || !tx || !tz) return 0.0f;
    /* maxSnapDistance esta en metros; el runtime trabaja en unidades de campo */
    const float unit = 13465.0f / 52.5f;
    float dx = *tx - bx, dz = *tz - bz;
    float d = sqrtf(dx * dx + dz * dz);
    float lim = s->ball.max_snap_distance * unit;
    if (d > lim && d > 1e-6f) {
        /* no se teletransporta: el destino se acerca al balon como steering correctivo */
        float k = lim / d;
        *tx = bx + dx * k;
        *tz = bz + dz * k;
        if (steered) *steered = 1;
    }
    return w;
}

float skillclip_clamp_play_rate(const skillclip_spec *s, float desired) {
    if (!s) return desired;
    float lo = s->speed.min_play_rate, hi = s->speed.max_play_rate;
    if (lo <= 0.0f || hi < lo) return desired;
    if (desired < lo) return lo;
    if (desired > hi) return hi;
    return desired;
}

float skillclip_footlock_weight(const skillclip_spec *s, float time, int foot, float *max_slip) {
    if (max_slip) *max_slip = 0.0f;
    if (!s) return 0.0f;
    float w = 0.0f;
    for (int i = 0; i < s->n_locks; i++) {
        const skillclip_footlock *l = &s->locks[i];
        if (l->foot != foot) continue;
        if (time < l->start_time || time > l->end_time) continue;
        if (max_slip) *max_slip = l->max_allowed_slip;
        /* rampa de 0.05 s en los bordes para no romper la entrada/salida */
        const float ramp = 0.05f;
        float a = (time - l->start_time) / ramp;
        float b = (l->end_time - time) / ramp;
        if (a > 1.0f) a = 1.0f;
        if (b > 1.0f) b = 1.0f;
        if (a < 0.0f) a = 0.0f;
        if (b < 0.0f) b = 0.0f;
        float q = fminf(a, b);
        if (q > w) w = q;
    }
    return w;
}

void skillclip_release(const skillclip_spec *s, float time, float weight, float impulse_out[3], float *spin_out) {
    if (impulse_out) { impulse_out[0] = impulse_out[1] = impulse_out[2] = 0.0f; }
    if (spin_out) *spin_out = 0.0f;
    if (!s) return;
    int best = -1;
    float bd = 1e9f;
    for (int i = 0; i < s->n_contacts; i++) {
        const skillclip_contact *c = &s->contacts[i];
        if (c->type != SKILL_TOUCH_EXIT) continue;
        float d = fabsf(c->time - time);
        if (d < bd) { bd = d; best = i; }
    }
    if (best < 0) return;
    const skillclip_contact *c = &s->contacts[best];
    if (weight < 0.0f) weight = 0.0f;
    if (weight > 1.0f) weight = 1.0f;
    if (impulse_out) for (int k = 0; k < 3; k++) impulse_out[k] = c->impulse[k] * weight;
    if (spin_out) *spin_out = c->spin * weight;
}

/* ------------------------- debug visual (world overlay) ------------------------- */
static struct {
    int on, state;
    float bx, bz, ex, ez, ix, iz, fx, fz;
} g_dbg;

int pes6_skill_debug_active(void) { return g_dbg.on; }
void skillclip_debug_clear(void) { memset(&g_dbg, 0, sizeof g_dbg); }
void skillclip_debug_set(float ball_x, float ball_z, float exp_x, float exp_z,
                         float imp_x, float imp_z, float foot_x, float foot_z, int foot_state) {
    g_dbg.on = 1;
    g_dbg.bx = ball_x; g_dbg.bz = ball_z;
    g_dbg.ex = exp_x; g_dbg.ez = exp_z;
    g_dbg.ix = imp_x; g_dbg.iz = imp_z;
    g_dbg.fx = foot_x; g_dbg.fz = foot_z;
    g_dbg.state = foot_state;
}

#ifndef PES6_SKILL_NO_GE
/* Quad horizontal pequeno (2 triangulos) en (x,z) a la altura y. */
static int quad(pes6_ge_pt *o, int n, int max, float x, float z, float r, uint32_t rgba) {
    if (n + 6 > max) return n;
    pes6_ge_pt a = { x - r, 3.0f, z - r, rgba }, b = { x + r, 3.0f, z - r, rgba };
    pes6_ge_pt c = { x + r, 3.0f, z + r, rgba }, d = { x - r, 3.0f, z + r, rgba };
    o[n++] = a; o[n++] = b; o[n++] = c;
    o[n++] = a; o[n++] = c; o[n++] = d;
    return n;
}
static int line_thick(pes6_ge_pt *o, int n, int max, float x0, float z0, float x1, float z1,
                      float r, uint32_t rgba) {
    float dx = x1 - x0, dz = z1 - z0, len = sqrtf(dx * dx + dz * dz);
    if (len < 1e-4f) return n;
    float nx = -dz / len * r, nz = dx / len * r;
    if (n + 6 > max) return n;
    pes6_ge_pt a = { x0 - nx, 3.0f, z0 - nz, rgba }, b = { x0 + nx, 3.0f, z0 + nz, rgba };
    pes6_ge_pt c = { x1 + nx, 3.0f, z1 + nz, rgba }, d = { x1 - nx, 3.0f, z1 - nz, rgba };
    o[n++] = a; o[n++] = b; o[n++] = c;
    o[n++] = a; o[n++] = c; o[n++] = d;
    return n;
}
int pes6_skill_debug_overlay(void *out, int max) {
    if (!g_dbg.on || !out || max < 6) return 0;
    pes6_ge_pt *o = (pes6_ge_pt *)out;
    int n = 0;
    /* trayectoria esperada (amarillo) balon actual (verde) a destino; impulso (cian) */
    n = line_thick(o, n, max, g_dbg.bx, g_dbg.bz, g_dbg.ex, g_dbg.ez, 2.0f, 0xFFFFFF00u);
    n = quad(o, n, max, g_dbg.bx, g_dbg.bz, 7.0f, 0xFF00FF00u);
    n = quad(o, n, max, g_dbg.ex, g_dbg.ez, 5.0f, 0xFFFFFF00u);
    n = line_thick(o, n, max, g_dbg.bx, g_dbg.bz, g_dbg.bx + g_dbg.ix * 25.0f, g_dbg.bz + g_dbg.iz * 25.0f,
                   2.5f, 0xFF00FFFFu);
    /* marca footLock: verde = locked, rojo = slip */
    uint32_t fc = (g_dbg.state < 0) ? 0xFFFF0000u : 0xFF00FF00u;
    n = quad(o, n, max, g_dbg.fx, g_dbg.fz, 6.0f, fc);
    return n;
}
#else
int pes6_skill_debug_overlay(void *out, int max) { (void)out; (void)max; return 0; }
#endif
