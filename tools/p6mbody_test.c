/* Prueba host del adaptador de cuerpos P6M nativos (docs/81).
 *
 * Uso:
 *   p6mbody_test ARCHIVO.p6m
 *   p6mbody_test DIRECTORIO
 *   p6mbody_test --help
 *
 * Compilar (gc-sections elimina el modulo runtime que no usa la prueba host):
 *   cc -std=c11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
 *      -Iruntime/common -Ithird_party/psprecomp/include \
 *      -o tmp/p6mbody_test tools/p6mbody_test.c runtime/common/p6mbody.c \
 *      runtime/common/p6m.c runtime/common/ps2vis.c runtime/common/inner.c \
 *      runtime/common/p6mcloth.c -lm -lz
 *
 * Comprueba, sobre datos reales:
 *  - carga P6M nativo estricto (p6m_file_load) y SKEL con t1_00..t1_18;
 *  - construye el rig vivo sintetico de reposo a partir de invBind (W_rest =
 *    inv(invBind), M_vivo = c * W_rest * S_in^-1, c = 263/2048) y comprueba que
 *    pes6_p6mbody_mesh_rig() devuelve todos los vertices en c * posicion de reposo;
 *  - aplica una transformacion global rigida G al rig vivo y comprueba que todos
 *    los vertices pasan a c * G * reposo (incluye tabla 2 y lotes de <=8 huesos);
 *  - con el rig de 13 huesos del LOD lejano PSP (0..11 y 12 = t1_16) comprueba que
 *    el cuerpo entero (pies y brazos rigidizados a su ancestro) coincide con G;
 *  - si el cuerpo trae inner (nodo 0x65 cats 54/55), tras pes6_inner_prepare comprueba
 *    las piezas 54/55/56, el split de piel y que las mangas del nodo 0x68 (cats 3/31)
 *    siguen presentes e identicas.
 * Tolerancia: solo error de coma flotante; se imprime el error maximo medido.
 */
#include "p6mbody.h"
#include "p6m.h"
#include "inner.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* La prueba host no enlaza kits.c: el modelo del kit lo elige el runtime con esta consulta. */
int pes6_kits_bound_model(uint32_t texaddr) { (void)texaddr; return -1; }

static void mul4(float o[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            o[c * 4 + r] = s;
        }
}

static int inv4(float o[16], const float m[16]) {
    const float a = m[0], b = m[4], c = m[8];
    const float d = m[1], e = m[5], f = m[9];
    const float g = m[2], h = m[6], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (fabsf(det) < 1e-12f) return 0;
    const float id = 1.0f / det;
    float inv[9] = { (e*i - f*h)*id, (c*h - b*i)*id, (b*f - c*e)*id,
                     (f*g - d*i)*id, (a*i - c*g)*id, (c*d - a*f)*id,
                     (d*h - e*g)*id, (b*g - a*h)*id, (a*e - b*d)*id };
    memset(o, 0, 64);
    o[0] = inv[0]; o[1] = inv[3]; o[2] = inv[6];
    o[4] = inv[1]; o[5] = inv[4]; o[6] = inv[7];
    o[8] = inv[2]; o[9] = inv[5]; o[10] = inv[8];
    const float tx = m[12], ty = m[13], tz = m[14];
    o[12] = -(inv[0] * tx + inv[1] * ty + inv[2] * tz);
    o[13] = -(inv[3] * tx + inv[4] * ty + inv[5] * tz);
    o[14] = -(inv[6] * tx + inv[7] * ty + inv[8] * tz);
    o[15] = 1.0f;
    return 1;
}

static void transform_vert(const pes6_ge_mesh *m, const pes6_ge_batch *b, uint32_t idx, float out[3]) {
    const float *p = m->v + 8ULL * idx;
    const uint8_t *wp = m->wt + 8ULL * idx;
    float sx = 0, sy = 0, sz = 0;
    for (int j = 0; j < 8; j++) {
        const float w = (float)wp[j] / 128.0f;
        if (w == 0.0f) continue;
        const float *B = b->bone + j * 12;
        sx += w * (p[0] * B[0] + p[1] * B[3] + p[2] * B[6] + B[9]);
        sy += w * (p[0] * B[1] + p[1] * B[4] + p[2] * B[7] + B[10]);
        sz += w * (p[0] * B[2] + p[1] * B[5] + p[2] * B[8] + B[11]);
    }
    out[0] = sx; out[1] = sy; out[2] = sz;
}

static uint64_t sleeve_hash(const p6m_model *m) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if (sec->node != 0x68 || (sec->cat != 3 && sec->cat != 31)) continue;
        h ^= ((uint64_t)sec->cat << 32) ^ sec->index_count; h *= 1099511628211ull;
        for (uint32_t i = 0; i < sec->index_count; i++) {
            const uint32_t v = m->idx[sec->first_index + i];
            const float *p = m->pos + 3ull * v;
            for (int k = 0; k < 3; k++) { uint32_t u; memcpy(&u, &p[k], 4); h ^= u; h *= 1099511628211ull; }
            h ^= v; h *= 1099511628211ull;
        }
    }
    return h;
}

static int has_sec(const p6m_model *m, uint32_t node, uint32_t cat) {
    for (uint32_t s = 0; s < m->nsec; s++)
        if (m->sec[s].node == node && m->sec[s].cat == cat) return 1;
    return 0;
}

static unsigned sleeve_tris(const p6m_model *m) {
    unsigned n = 0;
    for (uint32_t s = 0; s < m->nsec; s++)
        if (m->sec[s].node == 0x68 && (m->sec[s].cat == 3 || m->sec[s].cat == 31))
            n += m->sec[s].index_count;
    return n;
}

/* Integridad de manga con inner (docs/87): las piezas 54/55 se anaden al nodo 0x65, la
 * division de piel (pes6_inner_split) quita 3/31/34/35 y anade 54/55/56 solo en 0x65, y las
 * mangas de la camiseta (nodo 0x68, cats 3/31) siguen presentes e identicas tras inner_prepare. */
static int inner_sleeve_check(const char *path, pes6_p6mbody *b, p6m_model *M, const float *live,
                              int *had_inner) {
    if (!has_sec(M, 0x65, 54) && !has_sec(M, 0x65, 55)) { *had_inner = 0; return 1; }
    *had_inner = 1;
    const unsigned st0 = sleeve_tris(M);
    const uint64_t sh0 = sleeve_hash(M);
    if (!st0) { fprintf(stderr, "FAIL %s: con inner pero sin mangas en nodo 0x68 cats 3/31\n", path); return 0; }
    if (pes6_inner_prepare(M) != 1) { fprintf(stderr, "FAIL %s: pes6_inner_prepare\n", path); return 0; }
    if (!(has_sec(M, 0x65, 54) || has_sec(M, 0x65, 55)) || !has_sec(M, 0x65, 56)) {
        fprintf(stderr, "FAIL %s: faltan piezas inner 54/55 y 56\n", path); return 0;
    }
    uint64_t bits = ~0ull;
    const uint64_t want = pes6_inner_split(&bits);
    const uint64_t need = (1ull << 54) | (1ull << 55);
    const uint64_t skin_cats = (1ull << 3) | (1ull << 31) | (1ull << 34) | (1ull << 35);
    if (want != need || (bits & skin_cats) || !(bits & (1ull << 56))) {
        fprintf(stderr, "FAIL %s: pes6_inner_split want=%llx bits=%llx\n", path,
                (unsigned long long)want, (unsigned long long)bits); return 0;
    }
    const uint64_t skin = bits;
    const pes6_ge_mesh *mi = pes6_p6mbody_mesh_rig(b, 0x65, need, NULL, live, 0x51510001u);
    const pes6_ge_mesh *ms = pes6_p6mbody_mesh_rig(b, 0x65, skin, NULL, live, 0x51510002u);
    const pes6_ge_mesh *mv = pes6_p6mbody_mesh_rig(b, 0x68, bits, NULL, live, 0x51510003u);
    if (!mi || !mi->nt) { fprintf(stderr, "FAIL %s: malla inner 54/55/56 vacia\n", path); return 0; }
    if (!ms || !ms->nt) { fprintf(stderr, "FAIL %s: piel restante del nodo 0x65 vacia\n", path); return 0; }
    if (!mv || !mv->nt) { fprintf(stderr, "FAIL %s: malla nodo 0x68 (mangas) vacia con inner\n", path); return 0; }
    if (sleeve_tris(M) != st0 || sleeve_hash(M) != sh0) {
        fprintf(stderr, "FAIL %s: las mangas 0x68 cambiaron tras inner_prepare\n", path); return 0;
    }
    return 1;
}

static int test_file(const char *path, float *max_err_out) {
    pes6_p6mbody *b = NULL;
    char err[256] = {0};
    if (pes6_p6mbody_load(path, &b, err, sizeof err) != 0) {
        fprintf(stderr, "FAIL %s: carga: %s\n", path, err);
        return 0;
    }
    const int nb = pes6_p6mbody_bones(b);
    if (nb < 19) { fprintf(stderr, "FAIL %s: %d huesos\n", path, nb); pes6_p6mbody_free(b); return 0; }
    float live[19 * 16];
    const float c = 263.0f / 2048.0f;       /* escala de mundo del juego (docs/48) */
    for (int k = 0; k < 19; k++) {
        const char *nm = pes6_p6mbody_bone_name(b, k);
        if (!nm || strncmp(nm, "t1_", 3) || atoi(nm + 3) != k) {
            fprintf(stderr, "FAIL %s: hueso %d no es t1_%02d (%s)\n", path, k, k, nm ? nm : "?");
            pes6_p6mbody_free(b); return 0;
        }
    }
    /* Cargar el P6M con la API canonica para leer invBind y construir el rig de prueba. */
    p6m_model M;
    if (p6m_file_load(path, &M, err, sizeof err) != 0) {
        fprintf(stderr, "FAIL %s: p6m_file_load: %s\n", path, err);
        pes6_p6mbody_free(b); return 0;
    }
    int ok = 1;
    unsigned t1seen = 0;
    for (uint32_t i = 0; i < M.nbones; i++) {
        int idx = -1;
        if (sscanf(M.bones[i].name, "t1_%d", &idx) == 1 && idx >= 0 && idx < 19) {
            if (!inv4(live + 16 * idx, M.bones[i].inv_bind)) { ok = 0; break; }
            /* M_vivo = c * W_rest * S_in^-1: columnas lineales x2048, traslacion x c */
            float *L = live + 16 * idx;
            for (int col = 0; col < 3; col++)
                for (int row = 0; row < 4; row++)
                    L[col * 4 + row] = c * L[col * 4 + row] * 2048.0f;
            for (int row = 0; row < 3; row++) L[12 + row] *= c;
            L[15] = 1.0f;
            t1seen |= 1u << idx;
        }
    }
    if (!ok || t1seen != 0x7FFFFu) {
        fprintf(stderr, "FAIL %s: SKEL t1 incompleto (%05X)\n", path, t1seen);
        p6m_model_free(&M); pes6_p6mbody_free(b); return 0;
    }
    const uint64_t all = ~0ull;
    const pes6_ge_mesh *mesh = pes6_p6mbody_mesh_rig(b, -1, all, NULL, live, 0x12345678u);
    if (!mesh || !mesh->nv || !mesh->nt || !mesh->nbatch) {
        fprintf(stderr, "FAIL %s: mesh_rig rest NULL\n", path);
        p6m_model_free(&M); pes6_p6mbody_free(b); return 0;
    }
    float maxe = 0.0f;
    for (uint32_t t = 0; t < mesh->nbatch; t++) {
        const pes6_ge_batch *bt = &mesh->batch[t];
        for (uint32_t k = bt->first; k < bt->first + bt->count; k++) {
            for (int c3 = 0; c3 < 3; c3++) {
                const uint32_t vi = mesh->idx[3ULL * k + (uint32_t)c3];
                float got[3], exp[3];
                transform_vert(mesh, bt, vi, got);
                const float *p = mesh->v + 8ULL * vi;
                exp[0] = c * p[0]; exp[1] = c * p[1]; exp[2] = c * p[2];
                for (int a = 0; a < 3; a++) {
                    const float e = fabsf(got[a] - exp[a]);
                    if (e > maxe) maxe = e;
                }
            }
        }
    }
    if (maxe > 0.05f) { fprintf(stderr, "FAIL %s: reposo err max %.6f\n", path, maxe); ok = 0; }
    float maxg = 0.0f;
    if (ok) {
        /* G global rigida: giro 37 grados en Y + traslacion (12,-7,23), column-major */
        const float a = 37.0f * 3.14159265358979323846f / 180.0f;
        const float G[16] = { cosf(a), 0, -sinf(a), 0,
                              0, 1, 0, 0,
                              sinf(a), 0, cosf(a), 0,
                              12.0f, -7.0f, 23.0f, 1.0f };
        float posed[19 * 16];
        for (int k = 0; k < 19; k++) mul4(posed + 16 * k, G, live + 16 * k);
        const pes6_ge_mesh *m2 = pes6_p6mbody_mesh_rig(b, -1, all, NULL, posed, 0x87654321u);
        if (!m2) { fprintf(stderr, "FAIL %s: mesh_rig pose NULL\n", path); ok = 0; }
        else {
            for (uint32_t t = 0; t < m2->nbatch && ok; t++) {
                const pes6_ge_batch *bt = &m2->batch[t];
                for (uint32_t k = bt->first; k < bt->first + bt->count; k++) {
                    for (int c3 = 0; c3 < 3; c3++) {
                        const uint32_t vi = m2->idx[3ULL * k + (uint32_t)c3];
                        float got[3], exp[3];
                        transform_vert(m2, bt, vi, got);
                        const float *p = m2->v + 8ULL * vi;
                        const float x = c * p[0], y = c * p[1], z = c * p[2];
                        exp[0] = x * G[0] + y * G[4] + z * G[8] + G[12];
                        exp[1] = x * G[1] + y * G[5] + z * G[9] + G[13];
                        exp[2] = x * G[2] + y * G[6] + z * G[10] + G[14];
                        for (int d = 0; d < 3; d++) {
                            const float e = fabsf(got[d] - exp[d]);
                            if (e > maxg) {
                                maxg = e;
                                if (getenv("P6MBODY_TEST_DEBUG"))
                                    fprintf(stderr, "DBG vi=%u got=(%.3f %.3f %.3f) exp=(%.3f %.3f %.3f)\n",
                                            vi, got[0], got[1], got[2], exp[0], exp[1], exp[2]);
                            }
                        }
                    }
                }
            }
        }
        if (maxg > 0.05f) { fprintf(stderr, "FAIL %s: pose err max %.6f\n", path, maxg); ok = 0; }
    }
    /* LOD lejano de 13 huesos (docs/92): 0..11 y cabeza en la ranura 12 (= t1_16). Los
     * huesos ausentes siguen rigidos a su ancestro presente; en reposo y con una transformacion
     * global G el cuerpo completo debe quedar igual que con los 19 huesos. */
    float maxl = 0.0f;
    if (ok) {
        float live13[19 * 16] = {0};
        memcpy(live13, live, 12 * 16 * sizeof(float));
        memcpy(live13 + 12 * 16, live + 16 * 16, 16 * sizeof(float));
        const float a = 37.0f * 3.14159265358979323846f / 180.0f;
        const float G[16] = { cosf(a), 0, -sinf(a), 0,
                              0, 1, 0, 0,
                              sinf(a), 0, cosf(a), 0,
                              12.0f, -7.0f, 23.0f, 1.0f };
        for (int k = 0; k < 13; k++) {
            float tmp[16];
            mul4(tmp, G, live13 + 16 * k);
            memcpy(live13 + 16 * k, tmp, sizeof tmp);
        }
        const pes6_ge_mesh *ml = pes6_p6mbody_mesh_rig_lod(b, -1, all, NULL, live13, 0x55556666u, 1);
        if (!ml) { fprintf(stderr, "FAIL %s: mesh_rig_lod 13 NULL\n", path); ok = 0; }
        else {
            for (uint32_t t = 0; t < ml->nbatch && ok; t++) {
                const pes6_ge_batch *bt = &ml->batch[t];
                for (uint32_t k = bt->first; k < bt->first + bt->count; k++) {
                    for (int c3 = 0; c3 < 3; c3++) {
                        const uint32_t vi = ml->idx[3ULL * k + (uint32_t)c3];
                        float got[3], exp[3];
                        transform_vert(ml, bt, vi, got);
                        const float *p = ml->v + 8ULL * vi;
                        const float x = c * p[0], y = c * p[1], z = c * p[2];
                        exp[0] = x * G[0] + y * G[4] + z * G[8] + G[12];
                        exp[1] = x * G[1] + y * G[5] + z * G[9] + G[13];
                        exp[2] = x * G[2] + y * G[6] + z * G[10] + G[14];
                        for (int d = 0; d < 3; d++) {
                            const float e = fabsf(got[d] - exp[d]);
                            if (e > maxl) maxl = e;
                        }
                    }
                }
            }
        }
        if (maxl > 0.05f) { fprintf(stderr, "FAIL %s: LOD 13 err max %.6f\n", path, maxl); ok = 0; }
    }
    /* Forzar mas de 4 variantes (realloc de b->vars) y reutilizar la malla completa:
     * mesh.batch apunta a gb[] dentro de cada body_var y no debe quedar colgando. */
    if (ok) {
        uint64_t cats = 0;
        int made = 0;
        for (uint32_t s = 0; s < M.nsec && made < 8; s++) {
            const uint64_t cat = M.sec[s].cat;
            if (cat >= 64 || ((cats >> cat) & 1ull)) continue;
            cats |= 1ull << cat;
            if (pes6_p6mbody_mesh_rig(b, -1, 1ull << cat, NULL, live, 0x11110000u + (uint32_t)made))
                made++;
        }
        for (uint32_t s = 0; s < M.nsec && made < 16; s++) {
            const uint64_t node = M.sec[s].node;
            if (node > 0xFFFFu) continue;
            if (pes6_p6mbody_mesh_rig(b, (int)node, all, NULL, live, 0x22220000u + (uint32_t)made))
                made++;
        }
        const pes6_ge_mesh *again = pes6_p6mbody_mesh_rig(b, -1, all, NULL, live, 0x33334444u);
        if (!again || !again->batch || !again->nbatch || !again->batch[0].count) {
            fprintf(stderr, "FAIL %s: malla completa tras realloc de variantes\n", path);
            ok = 0;
        } else {
            const pes6_ge_batch *bt = &again->batch[0];
            const uint32_t vi = again->idx[0];
            float got[3], exp[3];
            transform_vert(again, bt, vi, got);
            const float *p = again->v + 8ULL * vi;
            exp[0] = c * p[0]; exp[1] = c * p[1]; exp[2] = c * p[2];
            const float e = fmaxf(fabsf(got[0] - exp[0]), fmaxf(fabsf(got[1] - exp[1]), fabsf(got[2] - exp[2])));
            if (e > 0.05f) {
                fprintf(stderr, "FAIL %s: batch tras realloc err %.6f\n", path, e);
                ok = 0;
            }
            int had_inner = 0;
            if (ok && !inner_sleeve_check(path, b, &M, live, &had_inner)) ok = 0;
            if (ok)
                printf("PASS %s: %d bones, %u v, %u tri, %u lotes, reposo %.6f, pose %.6f, lod13 %.6f%s\n",
                       path, nb, again->nv, again->nt, again->nbatch, maxe, maxg, maxl,
                       had_inner ? ", inner+mangas OK" : "");
        }
    }
    if (max_err_out) { if (maxe > *max_err_out) *max_err_out = maxe; if (maxg > *max_err_out) *max_err_out = maxg; if (maxl > *max_err_out) *max_err_out = maxl; }
    p6m_model_free(&M);
    pes6_p6mbody_free(b);
    return ok;
}

static int ends(const char *s) {
    size_t n = strlen(s);
    return n > 4 && !strcmp(s + n - 4, ".p6m");
}

int main(int argc, char **argv) {
    if (argc == 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        printf("Uso: %s ARCHIVO.p6m | DIRECTORIO.p6m\nComprueba P6M PS2/PC, rig/SKEL y, si trae inner 54/55, que la manga (nodo 0x68 cats 3/31) siga intacta.\n", argv[0]);
        return 0;
    }
    if (argc != 2) { fprintf(stderr, "Uso: %s ARCHIVO.p6m | DIRECTORIO\n", argv[0]); return 2; }
    struct stat st;
    if (stat(argv[1], &st) != 0) { perror(argv[1]); return 2; }
    int ok = 1, n = 0;
    float maxe = 0.0f;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(argv[1]);
        if (!d) { perror(argv[1]); return 2; }
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.' || !ends(e->d_name)) continue;
            char path[1600];
            snprintf(path, sizeof path, "%s/%s", argv[1], e->d_name);
            n++;
            if (!test_file(path, &maxe)) ok = 0;
        }
        closedir(d);
        if (!n) { fprintf(stderr, "sin .p6m en %s\n", argv[1]); return 1; }
    } else {
        n = 1;
        ok = test_file(argv[1], &maxe);
    }
    printf("resultado: %s (%d archivo(s), error max %.6f)\n", ok ? "PASS" : "FAIL", n, maxe);
    return ok ? 0 : 1;
}
