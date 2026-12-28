/* PES6PORT — game_bridge_test: prueba del puente estado del partido -> motor propio.
 *
 * Simula en RAM PSP el estado minimo que lee render_bridge.c (vista/proyeccion del juego,
 * 22 charas con sus nodos y rigs vivos derivados de body0996.p6m), carga el estadio real de
 * <root>/assets y los cuerpos P6M de <root>/assets/bodies, y dibuja con render_bridge_frame.
 * No es un partido: la camara y los rigs los construye la prueba a partir de datos reales
 * (inv_bind del P6M y bounds del estadio) para validar el camino completo en CI.
 *
 *   game_bridge_test <root> <salida.ppm> [--width W] [--height H] [--frames N]
 *                    [--no-readback] [--no-stadium] [--no-players] [--body-tex] [--ball P6M]
 *                    [--face-id ID] [--morph] [--eye] [--light] [--inner] [--cloth] [--ball-orig] [--overlay]
 *                    [--shadow] [--night] [--mask-auto]
 *
 * --mask-auto arma en memoria de invitado un nodo de la lista de sprites 0x089ECFB0
 * (mascara 0x81) para probar la generacion autonoma del puente.
 *
 * --face-id captura la cabeza P6M de <root>/assets/heads/<ID>.p6m (o mods) para cada cuadro;
 * --morph activa los 15 gestos a 1; --eye mueve la matriz UV de ojos; --inner exige que se
 * dibuje el inner (la lista está en <root>/inner.txt, p. ej. "1").
 */
#include "render.h"
#include "render_bridge.h"
#include "assets.h"
#include "inner.h"
#include "mesh.h"
#include "p6mesh.h"
#include "p6m.h"
#include "pes6_game.h"

#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* psprecomp/src/mem.c (ruta checked) referencia estos dos simbolos. */
psp_cpu_state psp_cpu;
uint32_t psp_trace_last(void) { return 0; }

/* Stubs de los modulos que p6mesh.c usa y que esta prueba aislada no enlaza (clima, ganchos de
 * la EBOOT y registro en el GE). En la app real los aportan weather.c, rules.c y ge.c. */
static int g_test_night;
int pes6_weather_kind(void) { return 0; }
int pes6_weather_night(void) { return g_test_night; }
int pes6_weather_winter(void) { return 0; }
void (*psp_hook_stadium_slot_subvis)(void);
void (*psp_hook_stadium_slots_reset)(void);
void (*psp_hook_stadium_vis_restore)(void);
void (*psp_hook_stadium_screen_step)(void);
void psp_orig_stadium_slot_subvis(void) {}
void psp_orig_stadium_slots_reset(void) {}
void psp_orig_stadium_vis_restore(void) {}
void psp_orig_stadium_screen_step(void) {}
void pes6_ge_set_scene(pes6_ge_scene_fn fn) { (void)fn; }

static void mat4_id(float m[16]) {
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat4_mul(float o[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            o[c * 4 + r] = s;
        }
}

static int mat4_inv_affine(float o[16], const float m[16]) {
    const float a = m[0], b = m[4], c = m[8];
    const float d = m[1], e = m[5], f = m[9];
    const float g = m[2], h = m[6], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(fabsf(det) > 1e-12f)) return -1;
    const float id = 1.0f / det;
    const float r00 = (e * i - f * h) * id, r01 = (c * h - b * i) * id, r02 = (b * f - c * e) * id;
    const float r10 = (f * g - d * i) * id, r11 = (a * i - c * g) * id, r12 = (c * d - a * f) * id;
    const float r20 = (d * h - e * g) * id, r21 = (b * g - a * h) * id, r22 = (a * e - b * d) * id;
    const float tx = m[12], ty = m[13], tz = m[14];
    memset(o, 0, 64);
    o[0] = r00; o[1] = r10; o[2] = r20;
    o[4] = r01; o[5] = r11; o[6] = r21;
    o[8] = r02; o[9] = r12; o[10] = r22;
    o[12] = -(r00 * tx + r01 * ty + r02 * tz);
    o[13] = -(r10 * tx + r11 * ty + r12 * tz);
    o[14] = -(r20 * tx + r21 * ty + r22 * tz);
    o[15] = 1.0f;
    return 0;
}

/* Vista con +Z delante (la proyeccion de mat4_perspective del juego usa m[11]=+1). */
static void mat_view_game(float m[16], const float center[3], float yaw_deg, float pitch_deg, float dist) {
    const float yaw = yaw_deg * 3.14159265358979323846f / 180.0f;
    const float pitch = pitch_deg * 3.14159265358979323846f / 180.0f;
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    const float r0[3] = { cy, 0.0f, sy };
    const float r1[3] = { sp * sy, cp, -sp * cy };
    const float r2[3] = { cp * sy, -sp, -cp * cy };
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    for (int k = 0; k < 3; k++) {
        tx -= r0[k] * center[k];
        ty -= r1[k] * center[k];
        tz -= r2[k] * center[k];
    }
    memset(m, 0, 64);
    m[0] = r0[0]; m[1] = r1[0]; m[2] = -r2[0];
    m[4] = r0[1]; m[5] = r1[1]; m[6] = -r2[1];
    m[8] = r0[2]; m[9] = r1[2]; m[10] = -r2[2];
    m[12] = tx; m[13] = ty; m[14] = -(tz - dist); m[15] = 1.0f;
}

/* Proyeccion como mat4_perspective de la EBOOT (0x0880C274): m[0]=2f/ancho, m[5]=-2f/alto,
 * profundidad 0..1 y w=+z de vista. */
static void mat_proj_game(float m[16], float f, float width, float height, float near, float far) {
    memset(m, 0, 64);
    m[0] = 2.0f * f / width;
    m[5] = -2.0f * f / height;
    m[10] = far / (far - near);
    m[11] = 1.0f;
    m[14] = -far * near / (far - near);
}

static void mat_trs(float out[16], float tx, float ty, float tz, float yaw_deg, float s) {
    const float a = yaw_deg * 3.14159265358979323846f / 180.0f;
    const float c = cosf(a) * s, sn = sinf(a) * s;
    mat4_id(out);
    out[0] = c;  out[2] = -sn;
    out[8] = sn; out[10] = c;
    out[12] = tx; out[13] = ty; out[14] = tz;
}

static void wr_f32(uint32_t a, float v) {
    uint32_t w; memcpy(&w, &v, 4); psp_write32(a, w);
}

static void write_mat(uint32_t addr, const float m[16]) {
    for (int i = 0; i < 16; i++) wr_f32(addr + 4u * (uint32_t)i, m[i]);
}

int main(int argc, char **argv) {
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        fprintf(stdout, "uso: game_bridge_test <root> <salida.ppm> [--width W] [--height H] [--frames N]\n"
                        "                       [--no-readback] [--no-stadium] [--no-players] [--body-tex] [--ball P6M]\n"
                        "                       [--face-id ID] [--morph] [--eye] [--inner] [--mask-auto]\n");
        return 0;
    }
    if (argc < 3) {
        fprintf(stderr, "uso: game_bridge_test <root> <salida.ppm> [--width W] [--height H] [--frames N]\n");
        return 2;
    }
    const char *root = argv[1], *out = argv[2];
    int width = 640, height = 480, frames = 1, no_readback = 0, no_stadium = 0, no_players = 0, body_tex = 0;
    int face_id = -1, morph = 0, eye = 0, want_light = 0, want_inner = 0, want_cloth = 0, ball_orig = 0, want_overlay = 0;
    int want_shadow = 0, want_mask_auto = 0;
    const char *ball_path = NULL;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--width") && i + 1 < argc) width = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) height = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-readback")) no_readback = 1;
        else if (!strcmp(argv[i], "--no-stadium")) no_stadium = 1;
        else if (!strcmp(argv[i], "--no-players")) no_players = 1;
        else if (!strcmp(argv[i], "--body-tex")) body_tex = 1;
        else if (!strcmp(argv[i], "--ball") && i + 1 < argc) ball_path = argv[++i];
        else if (!strcmp(argv[i], "--face-id") && i + 1 < argc) face_id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--morph")) morph = 1;
        else if (!strcmp(argv[i], "--eye")) eye = 1;
        else if (!strcmp(argv[i], "--light")) want_light = 1;
        else if (!strcmp(argv[i], "--inner")) want_inner = 1;
        else if (!strcmp(argv[i], "--cloth")) want_cloth = 1;
        else if (!strcmp(argv[i], "--ball-orig")) ball_orig = 1;
        else if (!strcmp(argv[i], "--overlay")) want_overlay = 1;
        else if (!strcmp(argv[i], "--shadow")) want_shadow = 1;
        else if (!strcmp(argv[i], "--night")) g_test_night = 1;
        else if (!strcmp(argv[i], "--mask-auto")) want_mask_auto = 1;
        else { fprintf(stderr, "game_bridge_test: opcion desconocida %s\n", argv[i]); return 2; }
    }
    if (width < 64 || height < 64 || frames < 1) { fprintf(stderr, "game_bridge_test: parametros invalidos\n"); return 2; }
    if (psp_mem_init() != 0) { fprintf(stderr, "game_bridge_test: psp_mem_init fallo\n"); return 1; }
    psp_write32(PES6_SCENE_STACK, PES6_SCENE_MATCH);
    char err[512] = "";
    char body_path[1400];
    snprintf(body_path, sizeof body_path, "%s/assets/bodies/body0996.p6m", root);
    p6m_model M;
    if (p6m_file_load(body_path, &M, err, sizeof err) != 0) {
        fprintf(stderr, "game_bridge_test: %s\n", err); psp_mem_free(); return 1;
    }
    float t1_rest[19 * 16];
    int seen = 0;
    const float c = 263.0f / 2048.0f;
    for (uint32_t i = 0; i < M.nbones; i++) {
        int idx = -1;
        if (sscanf(M.bones[i].name, "t1_%d", &idx) != 1 || idx < 0 || idx >= 19) continue;
        float *L = &t1_rest[16 * idx];
        if (mat4_inv_affine(L, M.bones[i].inv_bind) != 0) {
            fprintf(stderr, "game_bridge_test: inv_bind no inversible\n"); p6m_model_free(&M); psp_mem_free(); return 1;
        }
        for (int col = 0; col < 3; col++)
            for (int row = 0; row < 4; row++) L[col * 4 + row] = c * L[col * 4 + row] * 2048.0f;
        for (int row = 0; row < 3; row++) L[12 + row] *= c;
        L[15] = 1.0f;
        seen |= 1 << idx;
    }
    p6m_model_free(&M);
    if (seen != 0x7FFFF) {
        fprintf(stderr, "game_bridge_test: body sin t1_00..t1_18 (0x%05X)\n", seen); psp_mem_free(); return 1;
    }

    render_engine *e = render_engine_create(width, height, err, sizeof err);
    if (!e) { fprintf(stderr, "game_bridge_test: %s\n", err); psp_mem_free(); return 1; }
    if (no_readback) render_engine_set_readback(e, 0);
    pes6_p6mesh_init();
    pes6_mesh_scan_native(root);
    pes6_inner_init(root);
    pes6_render_bridge *b = pes6_render_bridge_create(e, root, err, sizeof err);
    if (!b) { fprintf(stderr, "game_bridge_test: %s\n", err); render_engine_destroy(e); psp_mem_free(); return 1; }
    if (pes6_render_bridge_set_stadium(b, no_stadium ? -1 : 2, 0) != 0) {
        fprintf(stderr, "game_bridge_test: estadio invalido\n"); goto fail;
    }
    if (ball_path) pes6_render_bridge_set_ball_p6m(b, ball_path);

    /* Bounds del estadio real (ranura 8 de la variante 0) para encuadrar la prueba. */
    float rad = 7000.0f, scenter[3] = { 0, 0, 0 };
    {
        const pes6_p6m_asset *a = pes6_assets_find_variant(2, 0, 8);
        render_mesh *sm = a ? render_mesh_load(e, a->path, 0x02000208, err, sizeof err) : NULL;
        if (sm) {
            float lo[3], hi[3];
            render_mesh_bounds(sm, lo, hi);
            rad = 0.0f;
            for (int k = 0; k < 3; k++) {
                scenter[k] = 0.5f * (lo[k] + hi[k]);
                if (hi[k] - lo[k] > rad) rad = hi[k] - lo[k];
            }
            if (rad < 1e-5f) rad = 1.0f;
            render_mesh_destroy(e, sm);
        }
    }
    float center_world[3] = { -scenter[0], scenter[1], -scenter[2] };
    float view[16], proj[16];
    mat_view_game(view, center_world, 35.0f, -20.0f, rad * 1.55f);
    mat_proj_game(proj, 0.62f * (float)height, (float)width, (float)height, 10.0f, rad * 12.0f);
    write_mat(PES6_CAMERA_VIEW, view);
    write_mat(PES6_CAMERA_PROJ, proj);
    wr_f32(0x089D6590u, 0.62f * (float)height);   /* focal de la camara (0x089D6590) */
    pes6_render_bridge_capture_view(b, view);

    /* Modo de prueba de texturas de cuerpo: captura sintetica por nodo (el GE lo hace en partido). */
    if (body_tex) {
        psp_write16(PES6_SHEETS + 0x46u, 1);            /* db_id de la ficha */
        static const int nodes[] = { 0x68, 0x65, 0x71, 0x70, 0x6A, 0x79, 0x7B, 0x7C, 0x6E, 0x41A };
        static const uint32_t cols[] = { 0xFF3030D0u, 0xFF90B0E0u, 0xFF2050D0u, 0xFFF0F0F0u,
                                         0xFF101010u, 0xFF204020u, 0xFFFFFFFFu, 0xFF808080u, 0xFF404040u,
                                         0xFF00C0FFu };
        for (unsigned k = 0; k < sizeof nodes / sizeof nodes[0]; k++) {
            uint32_t px[4] = { cols[k], cols[k], cols[k], cols[k] };
            pes6_render_bridge_capture_body(1, nodes[k], 0x7000u + k, px, 2, 2,
                                            8.0f, 8.0f, -8.0f, -8.0f, 0, 0, 0, 0, 1, 1, 0, 0, NULL);
        }
    }

    /* 22 charas con nodo, objeto de aspecto y rig vivo derivado del P6M real. */
    for (int i = 1; i < PES6_CHARAS && !no_players; i++) {
        const uint32_t ca = PES6_PLAYERS + (uint32_t)i * PES6_PLAYER_SIZE;
        const uint32_t aa = 0x08A2B250u + (uint32_t)i * 0x80u;
        const uint32_t oa = 0x08B00000u + (uint32_t)i * 0x400u;
        const uint32_t na = 0x08C00000u + (uint32_t)i * 0x100u;
        const uint32_t xa = 0x08D00000u + (uint32_t)i * 0x20u;
        psp_write32(ca + 0x04u, aa);
        psp_write32(aa + 0x00u, oa);
        psp_write32(oa + 0x10u, na);
        psp_write32(oa + 0x14u, xa);
        (void)0;
        float G[16], tc[16], Gc[16], pre[16], t1v[19 * 16];
        const float a = 2.0f * 3.14159265358979323846f * (float)(i - 1) / 22.0f;
        const float px = center_world[0] + cosf(a) * rad * 0.12f;
        const float pz = center_world[2] + sinf(a) * rad * 0.12f;
        const float scale = (rad / 1800.0f) / c;
        mat_trs(G, px, center_world[1], pz, (float)i * 17.0f, scale);
        mat4_id(tc);
        tc[12] = -c * 0.0f; /* el P6M de cuerpo ya esta en su origen de reposo */
        mat4_mul(Gc, G, tc);
        mat4_mul(pre, view, Gc);
        for (int k = 0; k < 19; k++) mat4_mul(&t1v[16 * k], pre, &t1_rest[16 * k]);
        wr_f32(ca + 0xE0u, -5.0f * px);            /* logica x = mundo / -0.2 */
        wr_f32(ca + 0xE4u, 0.0f);
        wr_f32(ca + 0xE8u, 5.0f * pz);             /* logica z = mundo / +0.2 */
        for (int k = 0; k < 16; k++) wr_f32(na + 0x50u + 4u * (uint32_t)k, pre[k]);
        psp_write8(oa + 0x1BAu, (i & 1) ? 1u : 2u); /* LOD PSP: 1 cercano (bloque 0), 2 lejano */
        pes6_render_bridge_capture_model(b, na, t1v);
    }

    float ball_model[16];
    mat4_id(ball_model);
    ball_model[0] = ball_model[5] = ball_model[10] = rad * 0.08f;
    ball_model[12] = center_world[0]; ball_model[13] = center_world[1]; ball_model[14] = center_world[2];
    float face_world[12], face_morph[15] = {0}, face_eye[4] = {1.0f, 1.0f, 0.0f, 0.0f};
    float face_ref[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (face_id > 0) {
        float fm[16];
        const float fs = rad * 8.0f;
        const float fa = 25.0f * 3.14159265358979323846f / 180.0f;
        const float fc = cosf(fa) * fs, fs_ = sinf(fa) * fs;
        mat4_id(fm);
        fm[0] = fc; fm[2] = -fs_; fm[5] = fs; fm[8] = fs_; fm[10] = fc;
        fm[12] = center_world[0]; fm[13] = center_world[1] + rad * 0.04f; fm[14] = center_world[2];
        for (int c = 0; c < 3; c++)
            for (int r = 0; r < 3; r++) face_world[c * 3 + r] = fm[c * 4 + r];
        face_world[9] = fm[12]; face_world[10] = fm[13]; face_world[11] = fm[14];
        if (morph) for (int i = 0; i < 15; i++) face_morph[i] = 1.0f;
        if (eye) { face_eye[0] = 0.2f; face_eye[1] = 0.2f; face_eye[2] = 0.4f; face_eye[3] = 0.4f; }
    }
    render_lighting rl;
    memset(&rl, 0, sizeof rl);
    if (want_light) {
        rl.enabled = 1; rl.lit = 1; rl.nlights = 2; rl.nsign = 1.0f;
        rl.ambient_g[0] = rl.ambient_g[1] = rl.ambient_g[2] = 0.25f;
        rl.mat_amb[0] = rl.mat_amb[1] = rl.mat_amb[2] = 0.4f;
        rl.mat_dif[0] = rl.mat_dif[1] = rl.mat_dif[2] = 0.8f;
        rl.mat_alpha = 1.0f;
        rl.light[0].pos[0] = 0.3f; rl.light[0].pos[1] = -0.8f; rl.light[0].pos[2] = 0.4f;
        rl.light[0].amb[0] = rl.light[0].amb[1] = rl.light[0].amb[2] = 0.1f;
        rl.light[0].dif[0] = rl.light[0].dif[1] = rl.light[0].dif[2] = 0.9f;
        rl.light[1].pos[0] = center_world[0] + rad * 0.3f;
        rl.light[1].pos[1] = center_world[1] - rad * 0.5f;
        rl.light[1].pos[2] = center_world[2] + rad * 0.3f;
        rl.light[1].att[0] = 1.0f; rl.light[1].point = 1;
        rl.light[1].dif[0] = rl.light[1].dif[1] = rl.light[1].dif[2] = 0.5f;
        rl.fog = 1; rl.fog_color[0] = 0.1f; rl.fog_color[1] = 0.2f; rl.fog_color[2] = 0.3f;
        rl.fog_end = 0.0f; rl.fog_scale = 0.5f / rad;
    }
    static uint32_t btex[8 * 8];
    static const float bpos[8 * 3] = { -1.2f, -1.2f, -1.2f, 1.2f, -1.2f, -1.2f, 1.2f, 1.2f, -1.2f, -1.2f, 1.2f, -1.2f,
                                        -1.2f, -1.2f, 1.2f, 1.2f, -1.2f, 1.2f, 1.2f, 1.2f, 1.2f, -1.2f, 1.2f, 1.2f };
    static const float bnrm[8 * 3] = { -1, -1, -1, 1, -1, -1, 1, 1, -1, -1, 1, -1,
                                        -1, -1, 1, 1, -1, 1, 1, 1, 1, -1, 1, 1 };
    static const float buv[8 * 2] = { 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0 };
    static const uint32_t btri[12 * 3] = { 0,1,2, 0,2,3, 4,6,5, 4,7,6, 0,4,5, 0,5,1, 1,5,6, 1,6,2, 2,6,7, 2,7,3, 3,7,4, 3,4,0 };
    static const uint32_t bcol[8] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                      0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu };
    if (ball_orig || want_overlay) {
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++)
            btex[y * 8 + x] = ((x ^ y) & 1) ? 0xFF3030D0u : 0xFFF0F0F0u;
    }
    pes6_ge_tpt ovt[3];
    pes6_ge_pt ovp[3];
    if (want_overlay) {
        float inv[16];
        if (mat4_inv_affine(inv, view) != 0) { fprintf(stderr, "game_bridge_test: vista no inversible\n"); goto fail; }
        const float cx = inv[12], cy = inv[13], cz = inv[14];
        float dx = center_world[0] - cx, dy = center_world[1] - cy, dz = center_world[2] - cz;
        const float dl = sqrtf(dx * dx + dy * dy + dz * dz);
        dx /= dl; dy /= dl; dz /= dl;
        const float tx = cx + dx * rad * 0.8f, ty = cy + dy * rad * 0.8f, tz = cz + dz * rad * 0.8f;
        const float rx[3] = { inv[0], inv[1], inv[2] }, ux[3] = { inv[4], inv[5], inv[6] };
        const float sz = rad * 0.12f;
        const float px[3] = { tx - rx[0] * sz - ux[0] * sz, ty - rx[1] * sz - ux[1] * sz, tz - rx[2] * sz - ux[2] * sz };
        const float qx[3] = { tx + rx[0] * sz - ux[0] * sz, ty + rx[1] * sz - ux[1] * sz, tz + rx[2] * sz - ux[2] * sz };
        const float sx[3] = { tx + ux[0] * sz, ty + ux[1] * sz, tz + ux[2] * sz };
        const float v[3][3] = { { px[0], px[1], px[2] }, { qx[0], qx[1], qx[2] }, { sx[0], sx[1], sx[2] } };
        const float uv[3][2] = { { 0, 1 }, { 1, 1 }, { 0, 0 } };
        for (int i = 0; i < 3; i++) {
            ovt[i] = (pes6_ge_tpt){ v[i][0], v[i][1], v[i][2], uv[i][0], uv[i][1], 0xFFFFFFFFu };
            ovp[i] = (pes6_ge_pt){ v[i][0], v[i][1], v[i][2], 0xFFFF4040u };
        }
    }
    if (want_mask_auto) {
        /* Fixture de la lista de sprites 0x089ECFB0 (render_pass_world, docs/92). */
        const uint32_t node = 0x09D00000u, desc = 0x09D01000u, mesh = 0x09D01100u, vb = 0x09D01200u;
        psp_write16(0x089ED010u, 0x0081u);
        psp_write32(0x089ECFB0u, node);
        wr_f32(0x089B0524u, 2.0f);
        psp_write8(node, 1);
        psp_write32(node + 0x34u, desc);
        psp_write32(node + 0x2Cu, 0);
        wr_f32(node + 0x80u, center_world[0]);
        wr_f32(node + 0x84u, center_world[1]);
        wr_f32(node + 0x88u, center_world[2]);
        wr_f32(node + 0x114u, 0.5f);
        wr_f32(node + 0x118u, 0.3f);
        psp_write32(node + 0x130u, 0);
        psp_write32(desc + 0x0Cu, mesh);
        wr_f32(desc + 0x10u, rad * 0.06f);
        psp_write32(mesh + 4u, 0x00FFFFFFu);
        psp_write32(mesh + 8u, vb);
        static const float muv[4][2] = { { 0.5f, 0.0f }, { 1.0f, 0.0f }, { 0.5f, 0.5f }, { 1.0f, 0.5f } };
        for (int i = 0; i < 4; i++) {
            const uint32_t vi = vb + 24u * (uint32_t)i;
            wr_f32(vi + 4u, center_world[1]);
            wr_f32(vi + 16u, muv[i][0]);
            wr_f32(vi + 20u, muv[i][1]);
        }
    }
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int f = 0; f < frames; f++) {
        if (ball_path) pes6_render_bridge_capture_ball(b, ball_model, NULL);
        if (ball_orig)
            pes6_render_bridge_capture_ball_prim(bpos, bnrm, buv, bcol, 8, btri, 12, ball_model,
                                                 btex, 8, 8, 0xB001u, 0, 0, 0, 0, 1, 0x80, 1, 1, NULL);
        if (want_overlay) {
            pes6_render_bridge_capture_overlay_tex(btex, 8, 8, ovt, 3);
            pes6_render_bridge_capture_overlay_pts(ovp, 3);
        }
        if (face_id > 0)
            pes6_render_bridge_capture_face(b, face_id, face_world, face_morph, face_eye, face_ref,
                                            want_light ? &rl : NULL);
        if (pes6_render_bridge_frame(b, err, sizeof err) != 0) {
            fprintf(stderr, "game_bridge_test: %s\n", err); goto fail;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double ms = ((double)(t1.tv_sec - t0.tv_sec) * 1000.0 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6) / (double)frames;
    if (!no_readback && render_engine_save_ppm(e, out, err, sizeof err) != 0) {
        fprintf(stderr, "game_bridge_test: %s\n", err); goto fail;
    }
    pes6_render_bridge_stats st;
    pes6_render_bridge_stats_get(b, &st);
    fprintf(stderr, "game_bridge_test: %dx%d, %d cuadros, %.3f ms/cuadro, estadio %d (%d mallas), "
                    "jugadores %d, cuerpos %d, caras %d, inner %d, tela %d, overlays %d, "
                    "sombras %d (%d vertices), draws %llu -> %s\n",
            width, height, frames, ms, st.stadium, st.stadium_meshes, st.players, st.bodies,
            st.faces, st.inner, st.cloth, st.overlays, st.shadows, st.shadow_vertices,
            (unsigned long long)st.draws, out);
    if ((!no_stadium && st.stadium_meshes < 1) || (!no_players && (st.players < 1 || st.bodies < 1)) ||
        ((ball_path || ball_orig) && !st.ball) || (face_id > 0 && st.faces < 1) ||
        (want_inner && st.inner < 1) || (want_cloth && st.cloth < 1) ||
        (want_overlay && st.overlays < 1) ||
        (want_shadow && (st.shadows < 1 || st.shadow_vertices < 3))) {
        fprintf(stderr, "game_bridge_test: escena incompleta\n"); goto fail;
    }
    pes6_render_bridge_destroy(b);
    render_engine_destroy(e);
    psp_mem_free();
    return 0;
fail:
    pes6_render_bridge_destroy(b);
    render_engine_destroy(e);
    psp_mem_free();
    return 1;
}
