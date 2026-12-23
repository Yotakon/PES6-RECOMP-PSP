/* rec_test <entrada.bin> <salida.ppm>: ge_replay con mods de mentira (cambio de textura, malla con
 * atlas y "pelo") para probar que una captura (ge_rec.c) los conserva sin que el reproductor los tenga.
 * PES6_REC=<carpeta> graba. PES6_SIN_MODS=1: la escena sola, para ver que los mods si cambian algo. */
#define main replay_main
#include "ge_replay.c"
#undef main

static uint32_t g_red[64 * 64], g_green[16];
static const uint32_t *fake_swap(uint64_t name, int w, int h, uint32_t addr, const uint32_t *(*base)(void)) {
    (void)name; (void)addr; (void)base;
    return w == 64 && h == 64 ? g_red : NULL;
}
static const float V1[3 * 8] = { -0.8f, 0.8f, 0, 0, 0, 0, 0, 1,  -0.1f, 0.8f, 0, 1, 0, 0, 0, 1,  -0.8f, 0.1f, 0, 0, 1, 0, 0, 1 };
static const float V2[3 * 8] = { 0.8f, -0.8f, 0, 1, 1, 0, 0, 1,  0.1f, -0.8f, 0, 0, 1, 0, 0, 1,  0.8f, -0.1f, 0, 1, 0, 0, 0, 1 };
static const uint32_t IDX[3] = { 0, 1, 2 };
static const pes6_ge_mesh *fake_mesh(uint32_t a, int w, int h) {
    static pes6_ge_mesh m, hair;
    (void)a; (void)w; (void)h;
    hair.v = V2; hair.nv = 3; hair.idx = IDX; hair.nt = 1; hair.scale = 1.0f;
    m.v = V1; m.nv = 3; m.idx = IDX; m.nt = 1; m.scale = 1.0f; m.px = g_green; m.tw = m.th = 4; m.hair = &hair;
    return &m;
}
int main(int argc, char **argv) {
    for (int i = 0; i < 64 * 64; i++) g_red[i] = 0xFF2020E0u;
    for (int i = 0; i < 16; i++) g_green[i] = 0xFF20E020u;
    char magic[2] = { 0 };
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (f) { if (fread(magic, 1, 2, f) != 2) magic[0] = 0; fclose(f); }
    if ((uint8_t)magic[0] != 0x1F && !getenv("PES6_SIN_MODS")) {
        pes6_ge_add_tex_swap(fake_swap);
        pes6_ge_set_mesh(fake_mesh);
    }
    return replay_main(argc, argv);
}
