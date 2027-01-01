/* PES6PORT — visor 3D software (z-buffer, texturas, wireframe, normales, esqueleto). */
#include "p6m_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PV_MAXV 2000000u
typedef struct { float x, y, z, w; float u, v; float nx, ny, nz; float l; uint32_t col; } vtx;

void p6m_view_default(p6m_view *v) {
    memset(v, 0, sizeof *v);
    v->yaw = 35.0f; v->pitch = -20.0f; v->dist = 2.8f;
    v->mode = P6M_VIEW_TEXTURE;
    v->anim = -1; v->fps = 30.0f;
}
void p6m_view_reset(p6m_view *v) { float m = v->mode; int a = v->anim; p6m_view_default(v); v->mode = m; v->anim = a; }
void p6m_view_preset(p6m_view *v, int p) {
    v->panx = v->pany = 0;
    if (p == 0) { v->yaw = 0; v->pitch = 0; }
    else if (p == 1) { v->yaw = 90; v->pitch = 0; }
    else if (p == 2) { v->yaw = 0; v->pitch = -89; }
    else { v->yaw = 180; v->pitch = 0; }
}
static int make_pose(const p6m_model *m, const p6m_view *v, float **out_pos, float **out_nrm, float **out_skin);
float p6m_view_fit(const p6m_model *m, const p6m_view *v, int w, int h) {
    float *pos = NULL, *nrm = NULL, *skin = NULL;
    if (!m || !m->nv || w <= 0 || h <= 0 || !make_pose(m, v, &pos, &nrm, &skin)) return v->dist;   /* as drawn */
    float c[3] = { 0, 0, 0 }, mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
    for (uint32_t i = 0; i < m->nv; i++)
        for (int k = 0; k < 3; k++) {
            const float p = pos[3 * i + k];
            c[k] += p; mn[k] = fminf(mn[k], p); mx[k] = fmaxf(mx[k], p);
        }
    float rad = 0;
    for (int k = 0; k < 3; k++) { c[k] /= m->nv; rad = fmaxf(rad, mx[k] - mn[k]); }
    const float fl = 1.0f / tanf(55.0f * 3.14159265f / 360.0f), fill = 0.80f;
    const float yaw = v->yaw * 3.14159265f / 180.0f, pitch = v->pitch * 3.14159265f / 180.0f;
    float d = 0;
    for (uint32_t i = 0; i < m->nv; i++) {                 /* as p6m_view_render rotates and projects */
        const float x = pos[3 * i] - c[0], y = pos[3 * i + 1] - c[1], z = pos[3 * i + 2] - c[2];
        const float x1 = x * cosf(yaw) + z * sinf(yaw), z1 = -x * sinf(yaw) + z * cosf(yaw);
        const float y1 = y * cosf(pitch) - z1 * sinf(pitch), z2 = y * sinf(pitch) + z1 * cosf(pitch);
        d = fmaxf(d, fmaxf(fabsf(y1), fabsf(x1) * h / w) * fl / fill - z2);
    }
    free(pos); free(nrm); free(skin);
    return rad < 1e-5f ? v->dist : d / (rad * 1.6f);
}

void p6m_view_advance(p6m_view *v, const p6m_model *m, float dt) {
    if (!v->playing || !m || v->anim < 0 || (uint32_t)v->anim >= m->nanims) return;
    float dur = m->anims[v->anim].duration;
    if (dur <= 0) dur = 1.0f;
    v->time += dt;
    if (v->time > dur) v->time = fmodf(v->time, dur);
}

static uint32_t rgba(int r, int g, int b, int a) {
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    if (a < 0) a = 0; else if (a > 255) a = 255;
    return (uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16 | (uint32_t)a << 24;
}
static void mul(float o[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) {
        float s = 0; for (int k = 0; k < 4; k++) s += a[k*4+r] * b[c*4+k];
        o[c*4+r] = s;
    }
}
static void trs(const float t[3], const float q[4], const float s[3], float m[16]) {
    float x=q[0],y=q[1],z=q[2],w=q[3]; float l=sqrtf(x*x+y*y+z*z+w*w); if(l<1e-12f){x=y=z=0;w=1;l=1;} x/=l;y/=l;z/=l;w/=l;
    m[0]=(1-2*y*y-2*z*z)*s[0]; m[1]=(2*x*y+2*z*w)*s[0]; m[2]=(2*x*z-2*y*w)*s[0]; m[3]=0;
    m[4]=(2*x*y-2*z*w)*s[1]; m[5]=(1-2*x*x-2*z*z)*s[1]; m[6]=(2*y*z+2*x*w)*s[1]; m[7]=0;
    m[8]=(2*x*z+2*y*w)*s[2]; m[9]=(2*y*z-2*x*w)*s[2]; m[10]=(1-2*x*x-2*y*y)*s[2]; m[11]=0;
    m[12]=t[0]; m[13]=t[1]; m[14]=t[2]; m[15]=1;
}
static void xform(const float m[16], float x, float y, float z, float *ox, float *oy, float *oz) {
    *ox = m[0]*x + m[4]*y + m[8]*z + m[12];
    *oy = m[1]*x + m[5]*y + m[9]*z + m[13];
    *oz = m[2]*x + m[6]*y + m[10]*z + m[14];
}
static void xform_dir(const float m[16], float x, float y, float z, float *ox, float *oy, float *oz) {
    *ox = m[0]*x + m[4]*y + m[8]*z;
    *oy = m[1]*x + m[5]*y + m[9]*z;
    *oz = m[2]*x + m[6]*y + m[10]*z;
}
static void sample_chan(const p6m_chan *c, float t, float out[4]) {
    if (!c || !c->nkeys) return;
    if (t <= c->times[0]) { memcpy(out, c->vals, 16); return; }
    if (t >= c->times[c->nkeys - 1]) { memcpy(out, c->vals + 4 * (c->nkeys - 1), 16); return; }
    uint32_t hi = 1;
    while (hi < c->nkeys && c->times[hi] < t) hi++;
    uint32_t lo = hi - 1;
    float dt = c->times[hi] - c->times[lo];
    float a = dt > 1e-9f ? (t - c->times[lo]) / dt : 0;
    for (int k = 0; k < 4; k++) out[k] = c->vals[4*lo+k] * (1 - a) + c->vals[4*hi+k] * a;
    if (c->path == 1) { /* normalizar cuaternion */
        float l = sqrtf(out[0]*out[0]+out[1]*out[1]+out[2]*out[2]+out[3]*out[3]);
        if (l > 1e-12f) for (int k = 0; k < 4; k++) out[k] /= l;
    }
}

/* Las cabezas PES 6 (assets/heads, cara/pelo/...) se guardan en el espacio de cara
 * (x adelante, y abajo, z lateral); el visor dibuja con +Y arriba y la camara en +Z.
 * Se pasan a ese espacio con (x,y,z) -> (-z,-y,-x) para verlas de pie y de frente. */
static int model_is_head(const p6m_model *m) {
    static const char *const names[] = { "cara", "pelo", "boca", "ojos", "eyeline", "pestanas", "head", "hair" };
    for (uint32_t i = 0; i < m->nmats; i++)
        for (size_t k = 0; k < sizeof names / sizeof names[0]; k++)
            if (!strcasecmp(m->mats[i].name, names[k])) return 1;
    for (uint32_t i = 0; i < m->nsec; i++)
        if (m->sec[i].node >= 0x9000u && m->sec[i].node <= 0x900Fu) return 1;
    return 0;
}

/* P6M con MOR2.part[3] (caras PES 6 PC): ojos, parpados y boca usan en el juego las texturas
 * del juego, pero el visor solo tiene el atlas de la foto. Se proyecta cada vertice de esas
 * piezas sobre la piel de la cabeza y se toma su UV: asi muestran ojos/boca pintados en la foto
 * en vez de quedar sin ojos. No usa flags ni texturas externas. */
static int uv_pieza_sobre_cabeza(const p6m_model *m, uint32_t a, uint32_t b,
                                 float *uv2, uint8_t *marca) {
    for (uint32_t t = a; t < b; t++) {
        for (int k = 0; k < 3; k++) {
            const uint32_t vi = m->idx[3 * t + k];
            if (vi >= m->nv || marca[vi]) continue;
            const float *v = m->pos + 3 * vi;
            float best = 1e30f, bu = uv2[2 * vi], bv = uv2[2 * vi + 1];
            for (uint32_t h = 0; h < a; h++) {
                const uint32_t ia = m->idx[3 * h], ib = m->idx[3 * h + 1], ic = m->idx[3 * h + 2];
                if (ia >= m->nv || ib >= m->nv || ic >= m->nv) continue;
                const float *A = m->pos + 3 * ia, *B = m->pos + 3 * ib, *C = m->pos + 3 * ic;
                const float ab[3] = { B[0]-A[0], B[1]-A[1], B[2]-A[2] };
                const float ac[3] = { C[0]-A[0], C[1]-A[1], C[2]-A[2] };
                const float ap[3] = { v[0]-A[0], v[1]-A[1], v[2]-A[2] };
                const float d1 = ab[0]*ap[0]+ab[1]*ap[1]+ab[2]*ap[2];
                const float d2 = ac[0]*ap[0]+ac[1]*ap[1]+ac[2]*ap[2];
                const float dot = ab[0]*ac[0]+ab[1]*ac[1]+ab[2]*ac[2];
                const float bb = ab[0]*ab[0]+ab[1]*ab[1]+ab[2]*ab[2];
                const float cc = ac[0]*ac[0]+ac[1]*ac[1]+ac[2]*ac[2];
                float den = bb*cc - dot*dot;
                if (den < 1e-9f) den = 1e-9f;
                float s = (cc*d1 - dot*d2) / den, t = (bb*d2 - dot*d1) / den;
                if (s < 0) s = 0; else if (s > 1) s = 1;
                if (t < 0) t = 0; else if (t > 1) t = 1;
                if (s + t > 1) { const float over = s + t - 1; s -= over * 0.5f; t -= over * 0.5f; }
                const float px = A[0] + ab[0]*s + ac[0]*t;
                const float py = A[1] + ab[1]*s + ac[1]*t;
                const float pz = A[2] + ab[2]*s + ac[2]*t;
                const float dx = px-v[0], dy = py-v[1], dz = pz-v[2];
                const float dd = dx*dx + dy*dy + dz*dz;
                if (dd < best) {
                    best = dd;
                    const float w0 = 1.0f - s - t;
                    bu = w0 * m->uv[2 * ia]     + s * m->uv[2 * ib]     + t * m->uv[2 * ic];
                    bv = w0 * m->uv[2 * ia + 1] + s * m->uv[2 * ib + 1] + t * m->uv[2 * ic + 1];
                }
            }
            uv2[2 * vi] = bu; uv2[2 * vi + 1] = bv;
            marca[vi] = 1;
        }
    }
    return 1;
}

static float *uv_cabeza_piezas(const p6m_model *m) {
    const uint32_t parts = m->part[0] + m->part[1] + m->part[2];
    if (!m->uv || !m->idx || !parts || parts > m->nt) return NULL;
    const p6m_section *fs = NULL;
    for (uint32_t i = 0; i < m->nsec; i++)
        if (m->sec[i].first_index == 0 && m->sec[i].index_count >= parts * 3) { fs = &m->sec[i]; break; }
    if (!fs) return NULL;
    const uint32_t face_nt = fs->index_count / 3;
    if (parts > face_nt) return NULL;
    const uint32_t piezas = face_nt - parts, total = piezas + parts;
    float *uv2 = malloc((size_t)m->nv * 2 * sizeof(float));
    uint8_t *marca = calloc(m->nv, 1);
    if (!uv2 || !marca) { free(uv2); free(marca); return NULL; }
    memcpy(uv2, m->uv, (size_t)m->nv * 2 * sizeof(float));
    for (uint32_t t = 0; t < piezas; t++)
        for (int k = 0; k < 3; k++) {
            const uint32_t vi = m->idx[3 * t + k];
            if (vi < m->nv) marca[vi] = 1;
        }
    uint32_t a = piezas;
    for (int p = 0; p < 3; p++) {
        const uint32_t b = a + m->part[p];
        if (b <= total) uv_pieza_sobre_cabeza(m, a, b, uv2, marca);
        a = b;
    }
    free(marca);
    return uv2;
}

/* Aplica animacion/reposo y devuelve posiciones/normales transformadas para el modelo. */
static int make_pose(const p6m_model *m, const p6m_view *v, float **out_pos, float **out_nrm, float **out_skin) {
    const uint32_t nv = m->nv;
    float *pos = malloc((size_t)nv * 3 * sizeof(float));
    float *nrm = malloc((size_t)nv * 3 * sizeof(float));
    float *skin = NULL;
    if (!pos || !nrm) { free(pos); free(nrm); return 0; }
    int use_skin = m->nbones > 0 && m->joints && m->weights;
    if (use_skin) {
        skin = malloc((size_t)m->nbones * 16 * sizeof(float));
        if (!skin) { free(pos); free(nrm); return 0; }
        float *loc = malloc((size_t)m->nbones * 16 * sizeof(float));
        float *glob = malloc((size_t)m->nbones * 16 * sizeof(float));
        if (!loc || !glob) { free(loc); free(glob); free(pos); free(nrm); free(skin); return 0; }
        for (uint32_t i = 0; i < m->nbones; i++) {
            float t[3], q[4], s[3];
            memcpy(t, m->bones[i].t, 12); memcpy(q, m->bones[i].r, 16); memcpy(s, m->bones[i].s, 12);
            if (v->anim >= 0 && (uint32_t)v->anim < m->nanims) {
                const p6m_anim *a = &m->anims[v->anim];
                for (uint32_t c = 0; c < a->nch; c++) {
                    const p6m_chan *ch = &a->ch[c];
                    if (ch->bone != i) continue;
                    float o[4]; sample_chan(ch, v->time, o);
                    if (ch->path == 0) { t[0] = o[0]; t[1] = o[1]; t[2] = o[2]; }
                    else if (ch->path == 1) { q[0] = o[0]; q[1] = o[1]; q[2] = o[2]; q[3] = o[3]; }
                    else if (ch->path == 2) { s[0] = o[0]; s[1] = o[1]; s[2] = o[2]; }
                }
            }
            trs(t, q, s, loc + 16 * i);
        }
        for (uint32_t i = 0; i < m->nbones; i++) {
            if (m->bones[i].parent == 0xFFFFFFFFu || m->bones[i].parent >= m->nbones) memcpy(glob + 16*i, loc + 16*i, 64);
            else mul(glob + 16*i, glob + 16*m->bones[i].parent, loc + 16*i);
        }
        for (uint32_t i = 0; i < m->nbones; i++) mul(skin + 16*i, glob + 16*i, m->bones[i].inv_bind);
        free(loc); free(glob);
    }
    for (uint32_t i = 0; i < nv; i++) {
        float x = m->pos[3*i], y = m->pos[3*i+1], z = m->pos[3*i+2];
        float nx = m->nrm[3*i], ny = m->nrm[3*i+1], nz = m->nrm[3*i+2];
        if (use_skin) {
            float sx=0, sy=0, sz=0, snx=0, sny=0, snz=0, sw=0;
            const uint8_t *js = m->joints + 4ull*i, *ws = m->weights + 4ull*i;
            for (int k = 0; k < 4; k++) {
                uint32_t b = js[k]; float w = ws[k] / 128.0f;
                if (b >= m->nbones || w <= 0) continue;
                float ox, oy, oz, onx, ony, onz;
                xform(skin + 16*b, x, y, z, &ox, &oy, &oz);
                xform_dir(skin + 16*b, nx, ny, nz, &onx, &ony, &onz);
                sx += ox*w; sy += oy*w; sz += oz*w; snx += onx*w; sny += ony*w; snz += onz*w; sw += w;
            }
            if (sw > 1e-6f) { x = sx/sw; y = sy/sw; z = sz/sw; nx = snx/sw; ny = sny/sw; nz = snz/sw; }
        }
        pos[3*i] = x; pos[3*i+1] = y; pos[3*i+2] = z;
        nrm[3*i] = nx; nrm[3*i+1] = ny; nrm[3*i+2] = nz;
    }
    if (model_is_head(m)) {
        for (uint32_t i = 0; i < nv; i++) {
            const float x = pos[3*i], y = pos[3*i+1], z = pos[3*i+2];
            pos[3*i] = -z; pos[3*i+1] = -y; pos[3*i+2] = -x;
            const float nx = nrm[3*i], ny = nrm[3*i+1], nz = nrm[3*i+2];
            nrm[3*i] = -nz; nrm[3*i+1] = -ny; nrm[3*i+2] = -nx;
        }
    }
    *out_pos = pos; *out_nrm = nrm; if (out_skin) *out_skin = skin; else free(skin);
    return 1;
}

static void line_px(uint32_t *px, int w, int h, const float *zb, float x0, float y0, float z0,
                    float x1, float y1, float z1, uint32_t col) {
    int steps = (int)fmaxf(fabsf(x1 - x0), fabsf(y1 - y0));
    if (steps < 1) steps = 1;
    if (steps > 4000) steps = 4000;
    for (int i = 0; i <= steps; i++) {
        float t = (float)i / steps;
        float x = x0 + (x1 - x0)*t, y = y0 + (y1 - y0)*t, z = z0 + (z1 - z0)*t;
        int ix = (int)(x + 0.5f), iy = (int)(y + 0.5f);
        if (ix < 0 || iy < 0 || ix >= w || iy >= h) continue;
        size_t o = (size_t)iy * w + ix;
        if (z > zb[o] + 0.002f) continue;
        px[o] = col;
    }
}

/* Bilineal con repeticion, como la textura del atlas en el GE. El RGB se pondera por alfa:
 * los texeles transparentes de la paleta PS2 traen RGB blanco y si no se evita el halo claro en
 * los bordes del pelo. */
static uint32_t texel(const p6m_model *m, int ti, float u, float v, uint32_t vcol) {
    if (ti >= 0 && ti < (int)m->ntex) {
        const p6m_tex *t = &m->tex[ti];
        const float fx = u * t->w - 0.5f, fy = v * t->h - 0.5f;
        const int ix = (int)floorf(fx), iy = (int)floorf(fy);
        const float ax = fx - ix, ay = fy - iy;
        const float wx[4] = { (1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay };
        static const int ox[4] = { 0, 1, 0, 1 }, oy[4] = { 0, 0, 1, 1 };
        float sr = 0, sg = 0, sb = 0, sa = 0;
        for (int k = 0; k < 4; k++) {
            int x = (ix + ox[k]) % t->w; if (x < 0) x += t->w;
            int y = (iy + oy[k]) % t->h; if (y < 0) y += t->h;
            const uint8_t *q = t->data + ((size_t)y * t->w + x) * 4;
            const float w = wx[k] * (q[3] / 255.0f);
            sr += q[0] * w; sg += q[1] * w; sb += q[2] * w; sa += w;
        }
        if (sa > 1e-6f) return rgba((int)((sr / sa) * ((vcol & 255) / 255.0f) + 0.5f),
                                    (int)((sg / sa) * (((vcol >> 8) & 255) / 255.0f) + 0.5f),
                                    (int)((sb / sa) * (((vcol >> 16) & 255) / 255.0f) + 0.5f),
                                    (int)(sa * 255.0f + 0.5f));
        return rgba(0, 0, 0, 0);
    }
    return vcol;
}

void p6m_view_render(const p6m_model *m, const p6m_view *view, uint32_t *px, int w, int h) {
    if (!px || w <= 0 || h <= 0) return;
    for (int i = 0; i < w * h; i++) {
        int y = i / w;
        int k = 34 + (y * 26) / (h ? h : 1);
        px[i] = rgba(k, k + 3, k + 7, 255);
    }
    if (!m || !m->nv) return;
    float *ppos = NULL, *pnrm = NULL, *skin = NULL;
    if (!make_pose(m, view, &ppos, &pnrm, &skin)) return;
    float cx=0, cy=0, cz=0, mn[3]={1e30f,1e30f,1e30f}, mx[3]={-1e30f,-1e30f,-1e30f};
    for (uint32_t i = 0; i < m->nv; i++) {
        for (int k = 0; k < 3; k++) {
            float v = ppos[3*i+k];
            if (k == 0) cx += v; else if (k == 1) cy += v; else cz += v;
            if (v < mn[k]) mn[k] = v; if (v > mx[k]) mx[k] = v;
        }
    }
    cx /= m->nv; cy /= m->nv; cz /= m->nv;
    float rad = 0;
    for (int k = 0; k < 3; k++) rad = fmaxf(rad, mx[k] - mn[k]);
    if (rad < 1e-5f) rad = 1.0f;
    float yaw = view->yaw * 3.14159265f / 180.0f, pitch = view->pitch * 3.14159265f / 180.0f;
    float cyaw = cosf(yaw), syaw = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    float dist = fmaxf(view->dist, 0.2f) * rad * 1.6f;
    float fov = 55.0f * 3.14159265f / 180.0f, fl = 1.0f / tanf(fov * 0.5f);
    float *zb = malloc((size_t)w * h * sizeof(float));
    if (!zb) { free(ppos); free(pnrm); free(skin); return; }
    for (int i = 0; i < w * h; i++) zb[i] = 1e30f;
    /* transformar a espacio vista: rotar alrededor del centro */
    vtx *vv = calloc(m->nv, sizeof *vv);
    if (!vv) { free(zb); free(ppos); free(pnrm); free(skin); return; }
    float panx = view->panx * rad, pany = view->pany * rad;
    float *uv_piezas = uv_cabeza_piezas(m);
    for (uint32_t i = 0; i < m->nv; i++) {
        float x = ppos[3*i] - cx, y = ppos[3*i+1] - cy, z = ppos[3*i+2] - cz;
        float x1 = x * cyaw + z * syaw, z1 = -x * syaw + z * cyaw;
        float y1 = y * cp - z1 * sp, z2 = y * sp + z1 * cp;
        /* camara en -Z mirando a +Z (el frente del modelo es z<0); derecha = -x */
        float vx = -x1 - panx * 1.0f, vy = y1 - pany, vz = -(z2 + dist);
        float nx = pnrm[3*i], ny = pnrm[3*i+1], nz = pnrm[3*i+2];
        float nx1 = -(nx * cyaw + nz * syaw), nz1 = -nx * syaw + nz * cyaw;
        float ny1 = ny * cp - nz1 * sp, nz2 = ny * sp + nz1 * cp;
        vv[i].x = vx; vv[i].y = vy; vv[i].z = vz; vv[i].w = 1;
        const float nlen = sqrtf(nx1*nx1 + ny1*ny1 + nz2*nz2);
        if (nlen > 1e-9f) { nx1 /= nlen; ny1 /= nlen; nz2 /= nlen; }
        vv[i].nx = nx1; vv[i].ny = ny1; vv[i].nz = nz2;
        vv[i].l = 0.45f + 0.55f * fmaxf(0.0f, nx1 * -0.35f + ny1 * 0.55f + nz2 * -0.75f);
        const float *uv = uv_piezas && uv_piezas[2*i] >= 0.0f ? uv_piezas + 2*i : (m->uv ? m->uv + 2*i : NULL);
        vv[i].u = uv ? uv[0] : 0; vv[i].v = uv ? uv[1] : 0;
        vv[i].col = m->rgba ? rgba(m->rgba[4*i], m->rgba[4*i+1], m->rgba[4*i+2], m->rgba[4*i+3]) : 0xFFFFFFFFu;
    }
    /* proyeccion a pantalla */
    for (uint32_t i = 0; i < m->nv; i++) {
        float d = -vv[i].z;
        if (d < 1e-4f) d = 1e-4f;
        float ndc_x = (vv[i].x * fl * (h / (float)w)) / d;
        float ndc_y = (vv[i].y * fl) / d;
        vv[i].x = (ndc_x * 0.5f + 0.5f) * w;
        vv[i].y = (0.5f - ndc_y * 0.5f) * h;
        vv[i].z = d;
    }
    int textured = (view->mode & P6M_VIEW_TEXTURE) != 0;
    int uvdbg = (view->mode & P6M_VIEW_UV) != 0;
    int wire = (view->mode & P6M_VIEW_WIRE) != 0;
    /* rasterizar triangulos */
    for (uint32_t si = 0; si < m->nsec; si++) {
        const p6m_section *s = &m->sec[si];
        const p6m_mat *mat = s->mat < m->nmats ? &m->mats[s->mat] : NULL;
        int ti = mat ? mat->tex : -1;
        uint32_t start = s->first_index / 3, end = (s->first_index + s->index_count) / 3;
        if (end > m->nt) end = m->nt;
        /* Pelo PES 6 PC (P6M_MATF_HAIR_P6M1): dos pasadas como el juego (ge.c): 0xE0 solido
         * con Z y 0x04 mezclado sin Z. Con una sola pasada y atest 128 se cortan los mechones
         * semitransparentes y el pelo queda con huecos. */
        const int p6m1 = mat && (mat->flags & P6M_MATF_HAIR_P6M1);
        const int npass = p6m1 ? 2 : 1;
        for (int pass = 0; pass < npass; pass++) {
        for (uint32_t t = start; t < end; t++) {
            uint32_t ia = m->idx[3*t], ib = m->idx[3*t+1], ic = m->idx[3*t+2];
            if (ia >= m->nv || ib >= m->nv || ic >= m->nv) continue;
            vtx a = vv[ia], b = vv[ib], c = vv[ic];
            if (!wire) {
                float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
                if (fabsf(area) < 1e-5f) continue;
                int minx = (int)fmaxf(0, floorf(fminf(a.x, fminf(b.x, c.x))));
                int maxx = (int)fminf(w - 1, ceilf(fmaxf(a.x, fmaxf(b.x, c.x))));
                int miny = (int)fmaxf(0, floorf(fminf(a.y, fminf(b.y, c.y))));
                int maxy = (int)fminf(h - 1, ceilf(fmaxf(a.y, fmaxf(b.y, c.y))));
                if (minx > maxx || miny > maxy) continue;
                if (area < 0) { vtx q = b; b = c; c = q; area = -area; }
                float inv = 1.0f / area;
                for (int y = miny; y <= maxy; y++) for (int x = minx; x <= maxx; x++) {
                    float px_ = x + 0.5f, py_ = y + 0.5f;
                    float w0 = ((b.x - px_) * (c.y - py_) - (b.y - py_) * (c.x - px_));
                    float w1 = ((c.x - px_) * (a.y - py_) - (c.y - py_) * (a.x - px_));
                    float w2 = area - w0 - w1;
                    /* usar formula barycentrica estandar */
                    w0 = ((b.x - a.x) * (py_ - a.y) - (b.y - a.y) * (px_ - a.x)) / -area;
                    (void)w1; (void)w2;
                    /* calcular con edge functions correctamente */
                    float e0 = (b.x - a.x) * (py_ - a.y) - (b.y - a.y) * (px_ - a.x);
                    float e1 = (c.x - b.x) * (py_ - b.y) - (c.y - b.y) * (px_ - b.x);
                    float e2 = (a.x - c.x) * (py_ - c.y) - (a.y - c.y) * (px_ - c.x);
                    if ((e0 < 0 && e0 > -1e-4f) || (e1 < 0 && e1 > -1e-4f) || (e2 < 0 && e2 > -1e-4f)) continue;
                    if (e0 < 0 || e1 < 0 || e2 < 0) continue;
                    float l0 = e1 * inv, l1 = e2 * inv, l2 = e0 * inv;
                    /* depth: menor d (distancia) es mas cerca */
                    float d = 1.0f / fmaxf(1e-5f, l0 / a.z + l1 / b.z + l2 / c.z);
                    size_t o = (size_t)y * w + x;
                    /* La pasada mezclada del pelo PES 6 PC lleva un sesgo de profundidad del 3 %:
                     * los mechones de la linea del pelo quedan ~1-2 unidades dentro de la piel y
                     * sin el sesgo la piel los tapa (huecos en la frente). El resto sigue con Z:
                     * la cara rellena de detras se descarta por los tres lados. */
                    if (d >= zb[o] && !(p6m1 && pass == 1 && d <= zb[o] * 1.03f)) continue;
                    if (uvdbg) {
                        zb[o] = d;
                        float u = (l0 * a.u / a.z + l1 * b.u / b.z + l2 * c.u / c.z) / (l0 / a.z + l1 / b.z + l2 / c.z);
                        float vv_ = (l0 * a.v / a.z + l1 * b.v / b.z + l2 * c.v / c.z) / (l0 / a.z + l1 / b.z + l2 / c.z);
                        int cu = (int)floorf(u * 16), cv = (int)floorf(vv_ * 16);
                        px[o] = rgba((cu & 1) ? 240 : 40, (cv & 1) ? 240 : 40, 180, 255);
                    } else {
                        /* Gouraud: luz interpolada de las normales por vertice (antes era plana por
                         * triangulo y en caras de ~240 vertices se veian los facetados). */
                        float l = l0 * a.l + l1 * b.l + l2 * c.l;
                        if (l < 0.0f) l = 0.0f; else if (l > 1.0f) l = 1.0f;
                        if (textured && mat && mat->tex >= 0) {
                            float u = (l0 * a.u / a.z + l1 * b.u / b.z + l2 * c.u / c.z) / (l0 / a.z + l1 / b.z + l2 / c.z);
                            float vv_ = (l0 * a.v / a.z + l1 * b.v / b.z + l2 * c.v / c.z) / (l0 / a.z + l1 / b.z + l2 / c.z);
                            uint32_t tc = texel(m, ti, u, vv_, 0xFFFFFFFFu);
                            int ta = (int)((tc >> 24) & 255);
                            /* alpha test del material (GE: 0 nunca,1 siempre,2 ==,3 !=,4 <,5 <=,6 >,7 >=)
                             * se comprueba ANTES de escribir zb: un texel transparente no tapa lo de atras */
                            int cut = 0;
                            const int m_atest = p6m1 ? 1 : (mat ? mat->atest : 0);
                            const int m_func = p6m1 ? 7 : (mat ? mat->atest_func : 0);
                            const int m_ref = p6m1 ? (pass ? 0x04 : 0xE0) : (mat ? mat->atest_ref : 0);
                            const int m_mask = p6m1 ? 0xFF : (mat ? (mat->atest_mask ? mat->atest_mask : 255) : 255);
                            const int m_blend = p6m1 ? pass : (mat ? mat->blend : 0);
                            if (m_atest) {
                                int mm = m_mask;
                                int aa = ta & mm, rr = m_ref & mm;
                                switch (m_func) {
                                    case 0: cut = 1; break;
                                    case 1: cut = 0; break;
                                    case 2: cut = aa != rr; break;
                                    case 3: cut = aa == rr; break;
                                    case 4: cut = aa >= rr; break;
                                    case 5: cut = aa > rr; break;
                                    case 6: cut = aa <= rr; break;
                                    case 7: cut = aa < rr; break;
                                    default: cut = aa < rr; break;
                                }
                            } else if (ta <= 8) cut = 1;
                            if (cut) continue;
                            int r = (int)((tc & 255) * l), g = (int)(((tc >> 8) & 255) * l), bcol = (int)(((tc >> 16) & 255) * l);
                            if (m_blend && ta < 255) {   /* material con mezcla: alfa sobre el fondo, sin escribir zb */
                                uint32_t dst = px[o];
                                r = (r * ta + (int)(dst & 255) * (255 - ta)) / 255;
                                g = (g * ta + (int)((dst >> 8) & 255) * (255 - ta)) / 255;
                                bcol = (bcol * ta + (int)((dst >> 16) & 255) * (255 - ta)) / 255;
                                px[o] = rgba(r, g, bcol, 255);
                            } else {
                                if (!(p6m1 && pass))
                                    zb[o] = d;
                                px[o] = rgba(r, g, bcol, 255);
                            }
                        } else {
                            zb[o] = d;
                            float br = mat ? mat->base_color[0] : 1.0f, bg = mat ? mat->base_color[1] : 1.0f;
                            float bb = mat ? mat->base_color[2] : 1.0f;
                            px[o] = rgba((int)(160 * l * br), (int)(180 * l * bg), (int)(200 * l * bb), 255);
                        }
                    }
                }
            }
            if (wire) {
                uint32_t wc = rgba(230, 230, 80, 255);
                line_px(px, w, h, zb, a.x, a.y, a.z, b.x, b.y, b.z, wc);
                line_px(px, w, h, zb, b.x, b.y, b.z, c.x, c.y, c.z, wc);
                line_px(px, w, h, zb, c.x, c.y, c.z, a.x, a.y, a.z, wc);
            }
        }
        }
    }
    if (view->mode & P6M_VIEW_NORMALS) {
        uint32_t col = rgba(90, 230, 255, 255);
        for (uint32_t i = 0; i < m->nv && i < 4000; i++) {
            float nlen = rad * 0.08f + 0.001f;
            float x1 = vv[i].x + vv[i].nx * nlen * 40.0f;
            float y1 = vv[i].y - vv[i].ny * nlen * 40.0f;
            line_px(px, w, h, zb, vv[i].x, vv[i].y, vv[i].z, x1, y1, vv[i].z, col);
        }
    }
    if (view->mode & P6M_VIEW_SKELETON) {
        if (skin && m->nbones) {
            /* recalcular posiciones de huesos en view/proyeccion */
            float *glob = malloc((size_t)m->nbones * 16 * sizeof(float));
            if (glob) {
                /* recomponer locales igual que make_pose para anim */
                float *loc = malloc((size_t)m->nbones * 16 * sizeof(float));
                if (loc) {
                    for (uint32_t i = 0; i < m->nbones; i++) {
                        float t[3], q[4], s[3]; memcpy(t, m->bones[i].t, 12); memcpy(q, m->bones[i].r, 16); memcpy(s, m->bones[i].s, 12);
                        if (view->anim >= 0 && (uint32_t)view->anim < m->nanims) {
                            const p6m_anim *an = &m->anims[view->anim];
                            for (uint32_t c = 0; c < an->nch; c++) {
                                const p6m_chan *ch = &an->ch[c]; if (ch->bone != i) continue;
                                float o[4]; sample_chan(ch, view->time, o);
                                if (ch->path == 0) { t[0]=o[0]; t[1]=o[1]; t[2]=o[2]; }
                                else if (ch->path == 1) { q[0]=o[0]; q[1]=o[1]; q[2]=o[2]; q[3]=o[3]; }
                                else if (ch->path == 2) { s[0]=o[0]; s[1]=o[1]; s[2]=o[2]; }
                            }
                        }
                        trs(t, q, s, loc + 16*i);
                    }
                    for (uint32_t i = 0; i < m->nbones; i++) {
                        if (m->bones[i].parent == 0xFFFFFFFFu || m->bones[i].parent >= m->nbones) memcpy(glob + 16*i, loc + 16*i, 64);
                        else mul(glob + 16*i, glob + 16*m->bones[i].parent, loc + 16*i);
                    }
                    for (uint32_t i = 0; i < m->nbones; i++) if (m->bones[i].parent < m->nbones) {
                        float ax, ay, az, bx, by, bz;
                        xform(glob + 16*i, 0,0,0, &ax,&ay,&az);
                        xform(glob + 16*m->bones[i].parent, 0,0,0, &bx,&by,&bz);
                        float wx = ax - cx, wy = ay - cy, wz = az - cz;
                        float x1 = wx * cyaw + wz * syaw, z1 = -wx * syaw + wz * cyaw;
                        float y1 = wy * cp - z1 * sp, z2 = wy * sp + z1 * cp;
                        float vax = -x1, vay = y1, vaz = -(z2 + dist);
                        float ux = bx - cx, uy = by - cy, uz = bz - cz;
                        float x2 = ux * cyaw + uz * syaw, z2_ = -ux * syaw + uz * cyaw;
                        float y2 = uy * cp - z2_ * sp, z3 = uy * sp + z2_ * cp;
                        float vbx = -x2, vby = y2, vbz = -(z3 + dist);
                        if (vaz < -1e-3f && vbz < -1e-3f) {
                            float d1 = -vaz, d2 = -vbz;
                            line_px(px, w, h, zb, ((vax*fl*(h/(float)w))/d1*0.5f+0.5f)*w, (0.5f-(vay*fl)/d1*0.5f)*h, d1,
                                    ((vbx*fl*(h/(float)w))/d2*0.5f+0.5f)*w, (0.5f-(vby*fl)/d2*0.5f)*h, d2, rgba(80,240,120,255));
                        }
                    }
                    free(loc);
                }
                free(glob);
            }
        }
    }
    free(uv_piezas); free(vv); free(zb); free(ppos); free(pnrm); free(skin);
}
