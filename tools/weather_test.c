/* weather_test.c -- prueba host determinista de runtime/common/weather.c (docs/52).
 *
 * Uso:
 *   cc -std=c11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
 *      -Iruntime/common -Ithird_party/psprecomp/include tools/weather_test.c -lm -o tmp/weather_test
 *   tmp/weather_test            ejecuta las pruebas
 *   tmp/weather_test --help     muestra esta ayuda
 *
 * Comprueba la politica de estaciones (verano despejado/lluvia, invierno despejado/lluvia/nieve,
 * CFG_SEASON intacto), PES6_WEATHER, la nieve PS2 (42/16 copos activos desde el primer cuadro,
 * paralaje de camara y wrap), la lluvia PS2 (caja inicial y modo constante/variable), las
 * salpicaduras PS2 (12 ranuras, vida 0.062, tira de 14 vertices/12 triangulos, UV y colores de
 * 0x2B01, disparadores 0x99F490/0x99FAF0/0x99FC30) y el vaho PS2 (pose de huesos 12/13/16,
 * 0x2B86F0/0x2B8430/0x2B7F40, alfas de 5 puffs y textura 0x26F2). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>

#include "ge.h"
#include "pes6_addrs.h"

psp_cpu_state psp_cpu;

/* Guest RAM simulated: 32 MB at 0x08000000, as psprecomp. */
static uint8_t g_ram[PSP_RAM_SIZE];
void *psp_mem_ptr(uint32_t addr, uint32_t size) {
    addr &= PSP_ADDR_MASK;
    if (addr < PSP_RAM_BASE || addr + size > PSP_RAM_BASE + PSP_RAM_SIZE) return NULL;
    return g_ram + (addr - PSP_RAM_BASE);
}
uint32_t psp_read32(uint32_t a) {
    uint32_t v = 0;
    const uint8_t *p = psp_mem_ptr(a, 4);
    if (p) memcpy(&v, p, 4);
    return v;
}
uint16_t psp_read16(uint32_t a) {
    uint16_t v = 0;
    const uint8_t *p = psp_mem_ptr(a, 2);
    if (p) memcpy(&v, p, 2);
    return v;
}
uint8_t psp_read8(uint32_t a) {
    const uint8_t *p = psp_mem_ptr(a, 1);
    return p ? *p : 0;
}
void psp_write8(uint32_t a, uint8_t v) {
    uint8_t *p = psp_mem_ptr(a, 1);
    if (p) *p = v;
}
static void wr32(uint32_t a, uint32_t v) {
    uint8_t *p = psp_mem_ptr(a, 4);
    if (p) memcpy(p, &v, 4);
}
static void wr8(uint32_t a, uint8_t v) {
    uint8_t *p = psp_mem_ptr(a, 1);
    if (p) *p = v;
}
static void wr16(uint32_t a, uint16_t v) {
    uint8_t *p = psp_mem_ptr(a, 2);
    if (p) memcpy(p, &v, 2);
}
static void wrf(uint32_t a, float v) {
    uint8_t *p = psp_mem_ptr(a, 4);
    if (p) memcpy(p, &v, 4);
}
static float rdf(uint32_t a) { float v = 0; const void *p = psp_mem_ptr(a, 4); if (p) memcpy(&v, p, 4); return v; }

static uint64_t g_vblank;
uint64_t psp_display_vblanks(void) { return g_vblank; }

void (*psp_hook_scene3d_set_flags)(void);
void psp_orig_scene3d_set_flags(void) {}
void pes6_stadiums_set_weather(int kind) { (void)kind; }
void pes6_ge_set_overlay(pes6_ge_overlay_fn fn) { (void)fn; }

/* Captura de los lotes texturados que weather.c manda al overlay de la GE. */
static int g_tex_fn, g_tex_n, g_tex_w, g_tex_h;
static const uint32_t *g_tex_px;
static pes6_ge_tpt g_cap[2048];
void pes6_ge_overlay_tex(const uint32_t *px, int w, int h, const pes6_ge_tpt *pts, int count) {
    g_tex_fn++;
    g_tex_px = px; g_tex_w = w; g_tex_h = h;
    for (int i = 0; i < count && g_tex_n < (int)(sizeof g_cap / sizeof g_cap[0]); i++)
        g_cap[g_tex_n++] = pts[i];
}
static void cap_reset(void) {
    g_tex_fn = g_tex_n = 0; g_tex_px = NULL; g_tex_w = g_tex_h = 0;
}

#include "../runtime/common/weather.c"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)
#define NEAR(a, b, e) (fabsf((float)(a) - (float)(b)) <= (e))

static void ram_zero(void) {
    memset(g_ram, 0, sizeof g_ram);
    g_vblank = 100;
}

static void test_policy(void) {
    for (int s = 0; s < 2; s++) {
        wr8(CFG_SEASON, (uint8_t)s);
        srand(1234);
        int c[3] = { 0, 0, 0 };
        for (int i = 0; i < 30000; i++) {
            R.rolled = 0; wr8(CFG_WEATHER, 0); wr8(CFG_MODE, 0);
            set_flags();
            if (R.kind < 0 || R.kind > 2) { CHECK(0, "kind fuera de rango"); return; }
            c[R.kind]++;
            if (R.kind == RAIN) CHECK(psp_read8(CFG_WEATHER) == 1, "CFG_WEATHER lluvia");
            else if (R.kind == SNOW) CHECK(psp_read8(CFG_WEATHER) == 2, "CFG_WEATHER nieve");
            else CHECK(psp_read8(CFG_WEATHER) == 0, "CFG_WEATHER despejado");
            CHECK(psp_read8(CFG_SEASON) == (uint8_t)s, "CFG_SEASON alterado");
        }
        if (!s) {
            CHECK(c[0] > 14000 && c[1] > 14000, "verano ~50/50 despejado/lluvia");
            CHECK(c[2] == 0, "verano sin nieve");
        } else {
            CHECK(c[0] > 9000 && c[1] > 9000 && c[2] > 9000, "invierno ~1/3 despejado/lluvia/nieve");
        }
        printf("politica %s: clear=%d rain=%d snow=%d\n", s ? "invierno" : "verano", c[0], c[1], c[2]);
    }
}

static void test_forced(void) {
    wr8(CFG_SEASON, 1);
    const char *vals[] = { "clear", "rain", "rain_light", "snow", "snow_light" };
    const int kinds[] = { CLEAR, RAIN, RAIN, SNOW, SNOW };
    const int lights[] = { 0, 0, 1, 0, 1 };
    for (int i = 0; i < 5; i++) {
        setenv("PES6_WEATHER", vals[i], 1);
        R.rolled = 0; wr8(CFG_MODE, 0); wr8(CFG_WEATHER, 0);
        set_flags();
        CHECK(R.kind == kinds[i], "PES6_WEATHER kind");
        CHECK(R.light == lights[i], "PES6_WEATHER light");
        CHECK(R.forced == 1, "PES6_WEATHER forced");
        CHECK(psp_read8(CFG_SEASON) == 1, "forzado no cambia estacion");
    }
    setenv("PES6_WEATHER", "clear", 1);
    R.rolled = 0; wr8(CFG_MODE, 0); wr8(CFG_WEATHER, 9); set_flags();
    CHECK(R.kind == CLEAR && psp_read8(CFG_WEATHER) == 0 && psp_read8(CFG_SEASON) == 1, "invierno despejado");
    unsetenv("PES6_WEATHER");
}

static void test_snow(void) {
    camera cam; memset(&cam, 0, sizeof cam);
    cam.fwd[2] = 1.0f;
    W.seed = 0x2545F491u;
    W.prng = 0x2545F491u;
    reset(&cam, 0, 0);
    for (int i = 0; i < FLAKES; i++) CHECK(W.delay[i] == 0, "copo activo desde el primer cuadro");
    CHECK(W.active == FLAKES, "42 activos al entrar");
    for (int i = 0; i < FLAKES; i++) {
        CHECK(W.flake[i][0] >= 0.0f && W.flake[i][0] < 1600.0f &&
              W.flake[i][1] >= 0.0f && W.flake[i][1] < 900.0f &&
              W.flake[i][2] >= 0.0f && W.flake[i][2] < 1600.0f, "copos en caja logica 1600x900");
    }
    cap_reset();
    const float sview[12] = { 1,0,0, 0,1,0, 0,0,1, 0,0,0 };
    snow_draw(sview);
    CHECK(g_tex_w == 128 && g_tex_h == 8, "textura de nieve 0x2B01 tira superior 128x8");
    CHECK(g_tex_px && g_wx_tex_top[0] == WX_TEX_2B01_PAL[WX_TEX_2B01_TOP8_IDX[0] & 15], "texels superiores 0x2B01");
    CHECK(g_tex_n == FLAKES * 6, "42 copos = 42 quads texturados");
    CHECK(NEAR(g_cap[0].u, 0.9375f, 1e-5) && NEAR(g_cap[0].v, 0.0f, 1e-5) &&
          NEAR(g_cap[1].u, 1.0f, 1e-5) && NEAR(g_cap[2].v, 1.0f, 1e-5),
          "UV 0x397110 de nieve (0.9375..1, 0..0.0625)");
    CHECK(g_cap[0].rgba == 0xC8C8C8C8u, "color de nieve 200 -> GS 100 -> 0xC8");
    snow_step(&cam, FLAKES);
    CHECK(W.active == FLAKES, "42 activos tras un paso");
    reset(&cam, 1, 0);
    int d0 = 0;
    for (int i = 0; i < FLAKES; i++) if (W.delay[i] == 0) d0++;
    CHECK(d0 == LIGHT_FLAKES, "nieve leve arranca con 16 activos");
    for (int f = 0; f < 10; f++) {
        snow_step(&cam, LIGHT_FLAKES);
        CHECK(W.active <= LIGHT_FLAKES, "nieve leve <=16 activos");
    }
    camera a, b; memset(&a, 0, sizeof a); a.fwd[2] = 1.0f;
    b = a; b.pos[0] = 100.0f;
    reset(&a, 0, 0);
    for (int i = 0; i < 4; i++) W.wind[i][0] = W.wind[i][1] = W.wind[i][2] = 0.0f;
    for (int i = 0; i < FLAKES; i++) {
        W.delay[i] = (i == 0) ? 0 : 60;
        W.flake[i][0] = 800.0f; W.flake[i][1] = 100.0f; W.flake[i][2] = 800.0f;
    }
    snow_origin(&a, W.origin);
    snow_step(&b, FLAKES);
    CHECK(fabsf(W.flake[0][0] - 950.0f) < 1e-3f, "paralaje X opuesto a la camara (0.3, x espejado)");
    CHECK(fabsf(W.flake[0][1] - 100.0f) < 1e-3f && fabsf(W.flake[0][2] - 800.0f) < 1e-3f,
          "paralaje solo en X al mover en X");
    reset(&cam, 0, 0);
    for (int i = 0; i < 4; i++) W.wind[i][0] = W.wind[i][1] = W.wind[i][2] = 0.0f;
    for (int i = 0; i < FLAKES; i++) W.delay[i] = 60;
    W.delay[0] = 0; W.flake[0][0] = 100.0f; W.flake[0][1] = 100.0f; W.flake[0][2] = 1599.0f;
    snow_origin(&cam, W.origin);
    snow_step(&cam, FLAKES);
    CHECK(fabsf(W.flake[0][1] - 100.0f) < 1e-4f, "wrap Z se aplica tras el paso sin caida");
}

static void test_rain(void) {
    camera cam; memset(&cam, 0, sizeof cam); cam.fwd[2] = 1.0f;
    W.seed = 0x2545F491u;
    reset(&cam, 0, 1);
    CHECK(W.varying == 0 && W.count == 72 && W.target == 72, "lluvia forzada constante 72");
    reset(&cam, 1, 1);
    CHECK(W.varying == 1 && W.count == 72, "lluvia light variable");
    W.varying = 1; W.timer = 999999; W.count = 72; W.target = 0; W.ramp = 0;
    for (int f = 0; f < 72 * 61 + 2; f++) rain_ramp();
    CHECK(W.count == 0, "rampa de lluvia baja a 0");
    float m[3]; rain_box(&cam, FAR_BOX, m);
    for (int i = 0; i < DROPS; i++)
        for (int j = 0; j < 3; j++) {
            const float h = RAIN_HALF[FAR_BOX][j];
            CHECK(W.drop[i][j] >= m[j] - 2.0f * h - 1e-3f && W.drop[i][j] <= m[j] + 1e-3f,
                  "posicion inicial PS2 [A-2h, A]");
        }
}

static void test_splashes(void) {
    ram_zero();
    memset(S, 0, sizeof S);
    memset(&P, 0, sizeof P);
    {
        const float ctr[3] = { 10, 0, 20 }, dir[3] = { 0, 0, 1 };
        splash_spawn(1.0f, ctr, dir);
        CHECK(S[0].life == 1.0f, "salpicadura activa");
        CHECK(NEAR(S[0].dx, 0, 1e-6) && NEAR(S[0].dz, 1, 1e-6), "direccion guardada");
        CHECK(NEAR(S[0].h[0], 100.0f, 1e-3) && NEAR(S[0].h[2], 25.0f, 1e-3), "alturas 0x18E140");
        splash_update(1);
        CHECK(NEAR(S[0].life, 1.0f - 0.062f, 1e-6), "vida baja 0.062/cuadro");
    }
    /* 12 ranuras y tira de 14 vertices -> 12 triangulos por ranura. */
    memset(S, 0, sizeof S);
    for (int i = 0; i < SPLASH_N; i++) {
        const float ctr[3] = { (float)i, 0, 0 }, dir[3] = { 0, 0, 1 };
        splash_spawn(0.5f, ctr, dir);
    }
    {
        const float ctr[3] = { 99, 0, 99 }, dir[3] = { 1, 0, 0 };
        splash_spawn(0.5f, ctr, dir);              /* 13a: no recicla ranuras vivas */
        CHECK(S[0].x == 0.0f && S[SPLASH_N - 1].x == (float)(SPLASH_N - 1), "12 ranuras sin reciclar");
    }
    cap_reset();
    splash_draw();
    CHECK(g_tex_w == 64 && g_tex_h == 32, "textura 0x2B01 64x32 embebida");
    CHECK(g_tex_n == SPLASH_N * 36, "12 triangulos por salpicadura (tira de 14)");
    CHECK(g_tex_px && g_wx_tex2b[0] == WX_TEX_2B01_PAL[WX_TEX_2B01_IDX[0] & 15], "texels 0x2B01 decodificados");
    /* primera salpicadura, life=1, dir=(0,0,1), scale=.5 -> h=50/25/... */
    {
        memset(S, 0, sizeof S);
        const float ctr[3] = { 10, 0, 20 }, dir[3] = { 0, 0, 1 };
        splash_spawn(1.0f, ctr, dir);
        cap_reset();
        splash_draw();
        CHECK(g_tex_n == 36, "una salpicadura: 36 vertices");
        CHECK(NEAR(g_cap[0].x, -2.0f, 1e-3) && NEAR(g_cap[0].y, -20.0f, 1e-3) &&
              NEAR(g_cap[0].z, 31.2f, 1e-3), "vertice exterior 0 a mundo PSP");
        CHECK(NEAR(g_cap[0].u, 0, 1e-6) && NEAR(g_cap[0].v, 0, 1e-6) &&
              NEAR(g_cap[1].u, 0, 1e-6) && NEAR(g_cap[1].v, 1, 1e-6) &&
              NEAR(g_cap[2].u, 1, 1e-6) && NEAR(g_cap[2].v, 0, 1e-6), "UV estaticos de la tira");
        CHECK(g_cap[0].rgba == 0xE6F0F0F0u, "color GS 0x78 y alfa 230 normalizados");
    }
    /* Balon 0x99FC30: escala exacta, curva y direccion normalizada. */
    memset(S, 0, sizeof S);
    {
        const float prev[3] = { 0, 0, 0 }, cur[3] = { 100, 2, 0 };
        splash_ball(prev, cur);
        CHECK(S[0].life == 1.0f && NEAR(S[0].x, 100, 1e-3) && NEAR(S[0].z, 130.0f - 130.0f, 1e-3),
              "balon crea salpicadura en (x,0,z)");
        const float exp = (1.8f * 90.0f) / 100.0f - (12.0f - 4.0f) / 15.0f;
        CHECK(NEAR(S[0].h[0], (1.0f + 4.0f / sqrtf(10016.0f)) * exp * 50.0f, 0.1f),
              "altura del balon con escala/curva PS2");
        CHECK(S[0].dx > 0.99f && fabsf(S[0].dz) < 1e-6f, "direccion del balon normalizada");
    }
    memset(S, 0, sizeof S);
    {
        const float prev[3] = { 0, 0, 0 }, cur[3] = { 0, -29, 50 };
        splash_ball(prev, cur);
        CHECK(S[0].life == 0.0f, "balon por debajo de y=-28 no salpica");
    }
    /* Disparador de pies 0x99F490: chara 1, ciclo valido, RNG<66, offset de facing. */
    ram_zero();
    memset(S, 0, sizeof S);
    memset(&P, 0, sizeof P);
    wr8(CFG_SEASON, 1);
    wr32(PES6_SCENE_STACK, PES6_SCENE_MATCH);
    wr32(PES6_OVL_GAME_AT, PES6_MWO3_MAGIC);
    wr32(PES6_OVL_GAME_AT + 4, PES6_OVL_GAME_ID);
    const uint32_t cb = PES6_PLAYERS + 1u * PES6_PLAYER_SIZE;
    const uint32_t anim = 0x09000000u, obj = 0x09000100u, pb = 0x09000200u, node = 0x09000300u;
    wr32(cb + 4, anim);
    wr32(anim, obj); wr32(anim + 4, pb);
    wr8(anim + 0x2c, 1); wr8(anim + 0x2d, 0);
    wrf(anim + 0x28, 1.0f); wrf(anim + 0x38, 0.0f); wr16(anim + 0x30, 692);
    wr8(obj + 1, 2); wr8(obj + 3, 0); wr32(obj + 0x10, node);
    wr32(node + 0x18, 0x09000c00u); wr32(0x09000c08u, 0);
    wr8(pb, 1);
    wr16(cb + 0x26, 0); wr16(cb + 0x28, 0);    /* facing = heading = 0 */
    wrf(cb + 0xE0, 0.0f); wrf(cb + 0xE4, 0.0f); wrf(cb + 0xE8, 0.0f);
    W.prng = 1;
    splash_triggers(1);                         /* primer cuadro: guarda prev */
    wrf(cb + 0xE0, 30.0f); wrf(cb + 0xE8, 10.0f);
    splash_triggers(1);                         /* segundo: chara 1 (paridad 1) */
    CHECK(S[0].life == 1.0f, "pies crean salpicadura");
    CHECK(NEAR(S[0].x, -2.0f, 1e-3) && NEAR(S[0].z, 10.0f, 1e-3), "pies: centro con offset de facing");
    CHECK(NEAR(S[0].dx, -30.0f / sqrtf(1000.0f), 1e-3) &&
          NEAR(S[0].dz, -10.0f / sqrtf(1000.0f), 1e-3), "pies: direccion prev-cur normalizada");
    CHECK(NEAR(S[0].h[0], (1.0f + S[0].dz) * (31.0f / 22.0f) * 50.0f, 0.1f),
          "pies: escala floor(sqrt(1000))/22");
    memset(S, 0, sizeof S);
}

static void test_vaho(void) {
    ram_zero();
    wr8(CFG_SEASON, 1);
    wr32(PES6_SCENE_STACK, PES6_SCENE_MATCH);
    const uint32_t cb = PES6_PLAYERS + 1u * PES6_PLAYER_SIZE;
    const uint32_t anim = 0x09000000u, obj = 0x09000100u, pb = 0x09000200u, node = 0x09000300u;
    const uint32_t inst = 0x09000500u, mats = 0x09000600u;
    wr32(cb + 4, anim);
    wr32(anim, obj); wr32(anim + 4, pb);
    wr8(anim + 0x2c, 1); wr8(anim + 0x2d, 0);
    wrf(anim + 0x28, 1.0f); wrf(anim + 0x38, 0.0f); wr16(anim + 0x30, 692);
    wr8(obj + 1, 2); wr8(obj + 3, 0); wr32(obj + 0x10, node);
    wr8(obj + 0x1ba, 1);                       /* LOD cercano en PSP */
    wr32(node + 0x18, 0x09000c00u); wr32(0x09000c08u, 0);
    wr32(0x089AFF10u, mats);                   /* RIG_STRUCT -> 19 matrices 4x4 */
    wr32(inst + 0x1c, 17);                     /* numero de huesos (no puntero) */
    /* node * bone16 identidad: boca = (50,-10,0,1); pies en el origen. */
    const float ident[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    for (int k = 0; k < 16; k++) {
        wrf(node + 0x50 + 4u * (uint32_t)k, ident[k]);
        wrf(mats + 12u * 64u + 4u * (uint32_t)k, ident[k]);
        wrf(mats + 13u * 64u + 4u * (uint32_t)k, ident[k]);
        wrf(mats + 16u * 64u + 4u * (uint32_t)k, ident[k]);
    }
    pes6_weather_model_render(node, inst, node + 0x50);
    CHECK((VC[1].mask & 7u) == 7u, "captura de huesos 12/13/16");
    CHECK(NEAR(VC[1].mouth[0], 50, 1e-4) && NEAR(VC[1].mouth[1], -10, 1e-4) &&
          NEAR(VC[1].mouth[3], 1, 1e-4), "boca = node*bone16*(50,-10,0,1)");
    CHECK(NEAR(VC[1].foot[0][0], 0, 1e-4) && NEAR(VC[1].foot[1][2], 0, 1e-4), "posicion de pies capturada");

    memset(V, 0, sizeof V);
    W.clock = 0.0f; W.prng = 1;
    wx_vaho_update(0.0f);
    CHECK(V[1].active && V[1].start == 0.0f && V[1].tcap == 100.0f, "0x2b86f0 crea estado");
    CHECK(NEAR(V[1].cur[0], 50, 1e-3) && NEAR(V[1].cur[1], -10, 1e-3), "posicion inicial de boca");
    CHECK(NEAR(V[1].vel[0][0], 5.0f, 0.1f) && V[1].vel[0][0] >= 5.0f &&
          NEAR(V[1].vel[4][0], 1.0f, 0.1f) && V[1].vel[4][0] >= 1.0f, "velocidades (5-i)/5 + uniforme");
    CHECK(V[1].ang[0] >= 0.0f && V[1].ang[0] < 6.2831855f, "angulo uniforme [0,2pi)");
    wx_vaho_update(10.0f);
    CHECK(NEAR(V[1].cur[0], 51.0f, 1e-3) && NEAR(V[1].last[0], 50.0f, 1e-3),
          "edad<20: boca + 0.1*edad, last sin deriva");
    wx_vaho_update(21.0f);
    CHECK(NEAR(V[1].tcap, 21.0f, 1e-4) && NEAR(V[1].cur[0], 52.1f, 1e-3),
          "edad>=20: captura tcap y suma 0.1*edad");
    W.clock = 21.0f;
    cap_reset();
    const float view[12] = { 1,0,0, 0,1,0, 0,0,1, 0,0,0 };
    vaho_draw(view);
    CHECK(g_tex_w == 32 && g_tex_h == 32, "textura 0x26F2 32x32");
    CHECK(g_tex_px && g_wx_tex26[0] == WX_TEX_26F2_PAL[WX_TEX_26F2_IDX[0] & 15], "texels 0x26F2 decodificados");
    CHECK(g_tex_n == 5 * 6, "5 quads de vaho = 30 vertices");
    CHECK(g_cap[0].rgba == 0x26FFFFFFu && g_cap[6].rgba == 0x20FFFFFFu &&
          g_cap[12].rgba == 0x16FFFFFFu && g_cap[18].rgba == 0x0CFFFFFFu &&
          g_cap[24].rgba == 0x02FFFFFFu, "alfas de los 5 puffs (edad 21: 19/16/11/6/1 GS)");
    CHECK(NEAR(g_cap[0].u, 0, 1e-6) && NEAR(g_cap[1].u, 1, 1e-6) &&
          NEAR(g_cap[2].v, 1, 1e-6), "UV 0..1 del quad de vaho");
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--help")) {
        puts("Uso: weather_test [--help]\nPrueba runtime/common/weather.c (docs/52): politica, nieve, lluvia, salpicaduras y vaho.");
        return 0;
    }
    if (!freopen("/dev/null", "w", stderr)) { /* los [weather] del juego no ensucian la salida */ }
    test_forced();
    test_policy();
    test_snow();
    test_rain();
    test_splashes();
    test_vaho();
    printf(fails ? "FAIL (%d)\n" : "PASS\n", fails);
    return fails ? 1 : 0;
}
