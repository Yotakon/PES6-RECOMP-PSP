/* PES6PORT — scene_test: escena mínima del partido con el motor propio (sin GE).
 *
 * Carga un estadio P6PAK y un cuerpo P6M, coloca N instancias del cuerpo sobre el campo y
 * renderiza todo con render_frame_scene. Sirve para probar multi-instancia, skinning y
 * medir draw calls/ms por cuadro en lavapipe o en el Adreno 650.
 *
 *   scene_test <estadio.p6pak> <id-entrada> <cuerpo.p6m> <salida.ppm>
 *              [--bodies N] [--width W] [--height H] [--frames F] [--no-readback]
 */
#include "render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void mat_identity(float m[16]) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat_mul(float out[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}

static void mat_view(float m[16], const float center[3], float yaw_deg, float pitch_deg, float dist) {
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
    memset(m, 0, 16 * sizeof(float));
    m[0] = r0[0]; m[1] = r1[0]; m[2] = r2[0];
    m[4] = r0[1]; m[5] = r1[1]; m[6] = r2[1];
    m[8] = r0[2]; m[9] = r1[2]; m[10] = r2[2];
    m[12] = tx; m[13] = ty; m[14] = tz - dist; m[15] = 1.0f;
}

static void mat_proj(float m[16], float fov_deg, float aspect, float near, float far) {
    const float f = 1.0f / tanf(fov_deg * 3.14159265358979323846f / 360.0f);
    memset(m, 0, 16 * sizeof(float));
    m[0] = f / aspect;
    m[5] = f;
    m[10] = far / (near - far);
    m[11] = -1.0f;
    m[14] = (far * near) / (near - far);
}

static void mat_trs(float out[16], float tx, float ty, float tz, float yaw_deg, float s) {
    const float a = yaw_deg * 3.14159265358979323846f / 180.0f;
    const float c = cosf(a) * s, sn = sinf(a) * s;
    mat_identity(out);
    out[0] = c;  out[2] = -sn;
    out[8] = sn; out[10] = c;
    out[12] = tx; out[13] = ty; out[14] = tz;
}

int main(int argc, char **argv) {
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        fprintf(stdout,
                "uso: scene_test <estadio.p6pak> <id-entrada> <cuerpo.p6m> <salida.ppm>\n"
                "                 [--bodies N] [--width W] [--height H] [--frames F] [--no-readback]\n");
        return 0;
    }
    if (argc < 5) {
        fprintf(stderr, "uso: scene_test <estadio.p6pak> <id-entrada> <cuerpo.p6m> <salida.ppm> "
                        "[--bodies N] [--width W] [--height H] [--frames F]\n");
        return 2;
    }
    const char *stadium_path = argv[1], *body_path = argv[3], *out = argv[4];
    const long entry = strtol(argv[2], NULL, 0);
    int width = 640, height = 480, nbodies = 22, frames = 1, no_readback = 0;
    for (int i = 5; i < argc; i++) {
        if (!strcmp(argv[i], "--bodies") && i + 1 < argc) nbodies = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) width = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) height = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-readback")) no_readback = 1;
        else { fprintf(stderr, "scene_test: opcion desconocida %s\n", argv[i]); return 2; }
    }
    if (nbodies < 0) nbodies = 0;
    if (nbodies > 256) nbodies = 256;
    if (frames < 1) frames = 1;

    char err[256] = "";
    render_engine *e = render_engine_create(width, height, &err[0], sizeof err);
    if (!e) { fprintf(stderr, "scene_test: %s\n", err); return 1; }
    if (no_readback) render_engine_set_readback(e, 0);
    render_mesh *stadium = render_mesh_load(e, stadium_path, entry, err, sizeof err);
    if (!stadium) { fprintf(stderr, "scene_test: %s\n", err); render_engine_destroy(e); return 1; }
    render_mesh *body = render_mesh_load(e, body_path, -1, err, sizeof err);
    if (!body) {
        fprintf(stderr, "scene_test: %s\n", err);
        render_mesh_destroy(e, stadium); render_engine_destroy(e); return 1;
    }

    float slo[3], shi[3], blo[3], bhi[3];
    render_mesh_bounds(stadium, slo, shi);
    render_mesh_bounds(body, blo, bhi);
    float scenter[3], bcenter[3];
    float rad = 0.0f;
    for (int k = 0; k < 3; k++) {
        scenter[k] = 0.5f * (slo[k] + shi[k]);
        bcenter[k] = 0.5f * (blo[k] + bhi[k]);
        const float d = shi[k] - slo[k];
        if (d > rad) rad = d;
    }
    if (rad < 1e-5f) rad = 1.0f;
    /* Igual que la ruta P6M del GE: el estadio PS2 va girado 180 grados sobre Y. */
    float model_stadium[16];
    mat_identity(model_stadium);
    model_stadium[0] = -1.0f; model_stadium[10] = -1.0f;
    float center_world[3] = { -scenter[0], scenter[1], -scenter[2] };
    float body_mat[256][16];
    render_instance inst[257];
    memset(inst, 0, sizeof inst);
    inst[0].mesh = stadium;
    memcpy(inst[0].model, model_stadium, sizeof model_stadium);
    for (int i = 0; i < nbodies; i++) {
        const float a = 2.0f * 3.14159265358979323846f * (float)i / (float)(nbodies ? nbodies : 1);
        const float px = cosf(a) * rad * 0.17f, pz = sinf(a) * rad * 0.17f;
        const float body_scale = rad / 1800.0f;
        mat_trs(body_mat[i], px, 0.0f, pz, (float)i * 17.0f, body_scale);
        /* centra el cuerpo en su origen local */
        float tc[16];
        mat_identity(tc);
        tc[12] = -bcenter[0]; tc[13] = -bcenter[1]; tc[14] = -bcenter[2];
        float tmp[16];
        mat_mul(tmp, body_mat[i], tc);
        memcpy(body_mat[i], tmp, sizeof tmp);
        inst[1 + i].mesh = body;
        memcpy(inst[1 + i].model, body_mat[i], sizeof body_mat[i]);
    }

    float view[16], proj[16], vp[16];
    mat_view(view, center_world, 35.0f, -20.0f, rad * 1.55f);
    mat_proj(proj, 55.0f, (float)width / (float)height, rad * 0.05f, rad * 12.0f);
    mat_mul(vp, proj, view);
    const float light_dir[3] = { 0.35f, 0.85f, 0.40f };

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int f = 0; f < frames; f++) {
        if (render_frame_scene(e, inst, (uint32_t)(1 + nbodies), vp, light_dir, 0.25f, err, sizeof err) != 0) {
            fprintf(stderr, "scene_test: %s\n", err);
            render_mesh_destroy(e, body); render_mesh_destroy(e, stadium); render_engine_destroy(e);
            return 1;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double total_ms = ((double)(t1.tv_sec - t0.tv_sec) * 1000.0 +
                             (double)(t1.tv_nsec - t0.tv_nsec) / 1e6);
    if (!no_readback && render_engine_save_ppm(e, out, err, sizeof err) != 0) {
        fprintf(stderr, "scene_test: %s\n", err);
        render_mesh_destroy(e, body); render_mesh_destroy(e, stadium); render_engine_destroy(e);
        return 1;
    }
    fprintf(stderr, "scene_test: %dx%d, %d cuerpos, %d cuadros, %.3f ms/cuadro, %llu draw calls -> %s\n",
            width, height, nbodies, frames, total_ms / (double)frames,
            (unsigned long long)render_engine_draw_calls(e), out);
    render_mesh_destroy(e, body);
    render_mesh_destroy(e, stadium);
    render_engine_destroy(e);
    return 0;
}
