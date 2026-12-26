/* PES6PORT — render_test: primer hito del motor gráfico propio (docs/89-motor-3d.md).
 *
 * Carga un P6M o una entrada P6M de un P6PAK, lo encuadra automáticamente, lo dibuja con
 * el motor Vulkan propio (sin GE ni ventana) y escribe un PPM.
 *
 *   render_test <modelo.p6m|pack.p6pak> <salida.ppm> [--entry ID] [--width N] [--height N]
 *               [--yaw GRADOS] [--pitch GRADOS] [--fov GRADOS] [--dist FACTOR] [--light 0..1]
 *               [--morph INDICE:PESO ...] [--anim INDICE:TIEMPO] [--quad]
 *               [--frames N] [--no-readback]
 */
#include "render.h"

#include <math.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

static void mat4_mul(float out[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}

static void mat4_view(float m[16], const float center[3], float yaw_deg, float pitch_deg, float dist) {
    const float yaw = yaw_deg * 3.14159265358979323846f / 180.0f;
    const float pitch = pitch_deg * 3.14159265358979323846f / 180.0f;
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    /* Mismas convenciones que p6m_view: cámara mirando a -Z, Y arriba. */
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
    m[0] = r0[0]; m[1] = r1[0]; m[2] = r2[0]; m[3] = 0.0f;
    m[4] = r0[1]; m[5] = r1[1]; m[6] = r2[1]; m[7] = 0.0f;
    m[8] = r0[2]; m[9] = r1[2]; m[10] = r2[2]; m[11] = 0.0f;
    m[12] = tx; m[13] = ty; m[14] = tz - dist; m[15] = 1.0f;
}

static void mat4_proj_vk(float m[16], float fov_deg, float aspect, float near, float far) {
    const float f = 1.0f / tanf(fov_deg * 3.14159265358979323846f / 360.0f);
    memset(m, 0, 16 * sizeof(float));
    m[0] = f / aspect;
    m[5] = f;
    m[10] = far / (near - far);
    m[11] = -1.0f;
    m[14] = (far * near) / (near - far);
}

static void usage(FILE *f) {
    fprintf(f,
            "uso: render_test <modelo.p6m|pack.p6pak> <salida.ppm> [opciones]\n"
            "  --entry ID      id de entrada P6PAK (por defecto, la primera malla type=2)\n"
            "  --width N       ancho del target (640)\n"
            "  --height N      alto del target (480)\n"
            "  --yaw GRADOS    giro horizontal (35)\n"
            "  --pitch GRADOS  inclinacion (-20)\n"
            "  --fov GRADOS    campo de vision (55)\n"
            "  --dist FACTOR   distancia / tamano del modelo (2.4)\n"
            "  --light 0..1    fuerza de la luz direccional (0.25)\n"
            "  --morph I:P     fija el peso del morph I (repelible)\n"
            "  --anim I:T      evalua la animacion I en T segundos (una vez)\n"
            "  --quad          dibuja dos quads 2D encima (prueba de la capa 2D)\n"
            "  --frames N      repite el cuadro N veces y mide ms/cuadro (1)\n"
            "  --no-readback   no copia pixeles a CPU (prueba de rendimiento; no guarda PPM)\n"
            "  --help          esta ayuda\n");
}

int main(int argc, char **argv) {
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) { usage(stdout); return 0; }
    if (argc < 3) { usage(stderr); return 2; }
    const char *asset = argv[1], *out = argv[2];
    long entry = -1;
    int width = 640, height = 480, frames = 1;
    float yaw = 35.0f, pitch = -20.0f, fov = 55.0f, dist = 2.4f, light = 0.25f;
    struct { uint32_t idx; float weight; } morphs[32];
    int nmorphs = 0, add_quads = 0, no_readback = 0, anim_idx = -1;
    float anim_time = 0.0f;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--entry") && i + 1 < argc) entry = strtol(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) width = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) height = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--yaw") && i + 1 < argc) yaw = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--pitch") && i + 1 < argc) pitch = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--fov") && i + 1 < argc) fov = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--dist") && i + 1 < argc) dist = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--light") && i + 1 < argc) light = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--quad")) add_quads = 1;
        else if (!strcmp(argv[i], "--no-readback")) no_readback = 1;
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--anim") && i + 1 < argc) {
            int idx = 0; float tm = 0.0f;
            if (sscanf(argv[++i], "%d:%f", &idx, &tm) != 2) {
                fprintf(stderr, "render_test: --anim espera INDICE:TIEMPO\n"); return 2;
            }
            anim_idx = idx; anim_time = tm;
        }
        else if (!strcmp(argv[i], "--morph") && i + 1 < argc && nmorphs < 32) {
            unsigned idx = 0; float w = 0.0f;
            if (sscanf(argv[++i], "%u:%f", &idx, &w) != 2) {
                fprintf(stderr, "render_test: --morph espera INDICE:PESO\n"); return 2;
            }
            morphs[nmorphs].idx = idx; morphs[nmorphs].weight = w; nmorphs++;
        }
        else { fprintf(stderr, "render_test: opcion desconocida '%s'\n", argv[i]); usage(stderr); return 2; }
    }
    if (dist < 0.2f) dist = 0.2f;
    if (fov <= 1.0f || fov >= 170.0f) { fprintf(stderr, "render_test: fov invalido\n"); return 2; }
    if (frames < 1) frames = 1;

    char err[256] = "";
    render_engine *e = render_engine_create(width, height, err, sizeof err);
    if (!e) { fprintf(stderr, "render_test: %s\n", err); return 1; }
    if (no_readback) render_engine_set_readback(e, 0);
    render_mesh *m = render_mesh_load(e, asset, entry, err, sizeof err);
    if (!m) { fprintf(stderr, "render_test: %s\n", err); render_engine_destroy(e); return 1; }
    for (int i = 0; i < nmorphs; i++) {
        if (render_mesh_set_morph(m, morphs[i].idx, morphs[i].weight) != 0) {
            fprintf(stderr, "render_test: morph %u no existe\n", morphs[i].idx);
            render_mesh_destroy(e, m); render_engine_destroy(e); return 1;
        }
    }
    if (anim_idx >= 0 && render_mesh_set_animation(m, (uint32_t)anim_idx, anim_time) != 0) {
        fprintf(stderr, "render_test: animacion %d no existe\n", anim_idx);
        render_mesh_destroy(e, m); render_engine_destroy(e); return 1;
    }

    float lo[3], hi[3], center[3];
    render_mesh_bounds(m, lo, hi);
    float rad = 0.0f;
    for (int k = 0; k < 3; k++) {
        center[k] = 0.5f * (lo[k] + hi[k]);
        const float d = hi[k] - lo[k];
        if (d > rad) rad = d;
    }
    if (rad < 1e-5f) rad = 1.0f;
    const float eye_dist = dist * rad;
    const float near_z = eye_dist * 0.05f;
    const float far_z = eye_dist + rad * 10.0f;
    float view[16], proj[16], mvp[16];
    mat4_view(view, center, yaw, pitch, eye_dist);
    mat4_proj_vk(proj, fov, (float)width / (float)height, near_z, far_z);
    mat4_mul(mvp, proj, view);
    const float light_dir[3] = { 0.35f, 0.85f, 0.40f };
    render_instance inst;
    memset(&inst, 0, sizeof inst);
    inst.mesh = m;
    inst.model[0] = inst.model[5] = inst.model[10] = inst.model[15] = 1.0f;
    render_texture *tex2d = NULL;
    render_quad quads[2];
    uint32_t nquads = 0;
    if (add_quads) {
        static const uint8_t magenta[4 * 4] = {
            230, 40, 220, 255, 230, 40, 220, 255, 230, 40, 220, 255, 230, 40, 220, 255 };
        tex2d = render_texture_create(e, magenta, 2, 2, err, sizeof err);
        if (!tex2d) {
            fprintf(stderr, "render_test: %s\n", err);
            render_mesh_destroy(e, m); render_engine_destroy(e); return 1;
        }
        memset(quads, 0, sizeof quads);
        quads[0].tex = tex2d;
        quads[0].x = 0.0f; quads[0].y = 0.0f;
        quads[0].w = (float)width * 0.5f; quads[0].h = (float)height * 0.5f;
        quads[0].u1 = quads[0].v1 = 1.0f;
        quads[0].color[0] = quads[0].color[1] = quads[0].color[2] = quads[0].color[3] = 1.0f;
        quads[1].tex = NULL;
        quads[1].x = (float)width * 0.5f; quads[1].y = (float)height * 0.5f;
        quads[1].w = (float)width * 0.5f; quads[1].h = (float)height * 0.5f;
        quads[1].u1 = quads[1].v1 = 1.0f;
        quads[1].color[0] = 0.1f; quads[1].color[1] = 0.9f; quads[1].color[2] = 0.2f; quads[1].color[3] = 1.0f;
        nquads = 2;
    }
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int fi = 0; fi < frames; fi++)
        if (render_frame_scene_quads(e, &inst, 1, mvp, light_dir, light, quads, nquads, err, sizeof err) != 0) {
            fprintf(stderr, "render_test: %s\n", err);
            render_texture_destroy(e, tex2d);
            render_mesh_destroy(e, m);
            render_engine_destroy(e);
            return 1;
        }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double total_ms = ((double)(t1.tv_sec - t0.tv_sec) * 1000.0 +
                             (double)(t1.tv_nsec - t0.tv_nsec) / 1e6);
    if (!no_readback && render_engine_save_ppm(e, out, err, sizeof err) != 0) {
        fprintf(stderr, "render_test: %s\n", err);
        render_texture_destroy(e, tex2d);
        render_mesh_destroy(e, m);
        render_engine_destroy(e);
        return 1;
    }
    fprintf(stderr, "render_test: %dx%d, %d frames, %.3f ms/frame, %llu draw calls -> %s\n",
            width, height, frames, total_ms / (double)frames,
            (unsigned long long)render_engine_draw_calls(e), out);
    render_texture_destroy(e, tex2d);
    render_mesh_destroy(e, m);
    render_engine_destroy(e);
    return 0;
}
