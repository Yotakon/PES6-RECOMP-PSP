/* shadows_test.c -- prueba host determinista de runtime/common/shadows.c (docs/78).
 *
 * Uso:
 *   cc -std=c11 -O2 -Iruntime/common -Ithird_party/psprecomp/include \
 *      tools/shadows_test.c -lm -o tmp/shadows_test
 *   tmp/shadows_test          ejecuta las pruebas
 *   tmp/shadows_test --help   muestra esta ayuda
 *
 * Comprueba seleccion de jugadores cercanos por nodo de render, captura del triangulo en mundo,
 * proyeccion PS2 en dia (1 direccion), noche (4/estrella) y punto (vertical), alfa por altura y
 * la sombra del balon. Usa un guest de 32 MB simulado y stubs minimos de ge/weather. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <psprecomp/mem.h>

#include "ge.h"
#include "pes6_game.h"
#include "weather.h"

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
float psp_read_f32(uint32_t a) {
    float v = 0;
    const uint8_t *p = psp_mem_ptr(a, 4);
    if (p) memcpy(&v, p, 4);
    return v;
}
void psp_write32(uint32_t a, uint32_t v) { uint8_t *p = psp_mem_ptr(a, 4); if (p) memcpy(p, &v, 4); }
void psp_write16(uint32_t a, uint16_t v) { uint8_t *p = psp_mem_ptr(a, 2); if (p) memcpy(p, &v, 2); }
void psp_write8(uint32_t a, uint8_t v) { uint8_t *p = psp_mem_ptr(a, 1); if (p) *p = v; }
void psp_write_f32(uint32_t a, float v) { uint8_t *p = psp_mem_ptr(a, 4); if (p) memcpy(p, &v, 4); }
static uint64_t g_vblank;
uint64_t psp_display_vblanks(void) { return g_vblank; }

static int g_weather;

static uint32_t g_node;
uint32_t pes6_ge_node(void) { return g_node; }

static void write32(uint32_t a, uint32_t v) { psp_write32(a, v); }
static void writef(uint32_t a, float v) { psp_write_f32(a, v); }

/* Stubs de la API del GE que consume shadows.c. */
static void (*g_shadow_fn)(const float view[12]);
static pes6_ge_caster g_caster;
static pes6_ge_pt g_emitted[4096];
static int g_nemit;
static int g_emit_calls;

void pes6_ge_set_caster(const pes6_ge_caster *c) {
    if (c) g_caster = *c;
    else memset(&g_caster, 0, sizeof g_caster);
}
void pes6_ge_set_shadow(void (*fn)(const float view[12])) { g_shadow_fn = fn; }
void pes6_ge_caster_stats(uint64_t out[3]) { out[0] = out[1] = out[2] = 0; }
int pes6_ge_emit_shadow(const pes6_ge_pt *pts, int count) {
    g_emit_calls++;
    for (int i = 0; i < count && g_nemit < (int)(sizeof g_emitted / sizeof g_emitted[0]); i++)
        g_emitted[g_nemit++] = pts[i];
    return count;
}
int pes6_weather_kind(void) { return g_weather; }

#include "../runtime/common/shadows.c"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static void set_chara(int i, uint32_t anim, uint32_t obj, uint32_t node, float x, float y, float z) {
    const uint32_t base = 0x08A2BDD0u + (uint32_t)i * 0x240u;
    write32(base + 4, anim);
    write32(anim, obj);
    write32(obj + 0x10, node);
    for (int k = 0; k < 16; k++) writef(node + 0x50u + 4u * (uint32_t)k, k % 5 == 0 ? 1.0f : 0.0f);
    writef(node + 0x50u + 0x30u, x);
    writef(node + 0x50u + 0x34u, y);
    writef(node + 0x50u + 0x38u, z);
}

static void reset_guest(void) {
    memset(g_ram, 0, sizeof g_ram);
    write32(0x089ECF88u, 8u);                     /* escena partido */
    write32(0x08D4E800u, 0x336F574Du);
    write32(0x08D4E804u, 0x11u);
    write32(0x089C43F4u, 0);                       /* sin balon */
    g_vblank = 0;
    g_nemit = g_emit_calls = 0;
    g_weather = 0;
    g_node = 0;
}

static float view_identity[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };

static void frame_shadow(void) {
    g_nemit = g_emit_calls = 0;
    g_shadow_fn(view_identity);
}

static void emit_player_tri(int pid, uint32_t node) {
    reset_guest();
    set_chara(pid, 0x08B10000u + (uint32_t)pid * 0x100u, 0x08B20000u + (uint32_t)pid * 0x100u,
              node, 0.0f, 0.0f, 100.0f + 200.0f * (float)(pid - 1));
    g_node = node;
    /* primer cuadro: elige los jugadores cercanos; segundo: captura y dibuja */
    if (g_caster.reset) g_caster.reset(g_caster.ctx);
    frame_shadow();
    if (g_caster.reset) g_caster.reset(g_caster.ctx);
    CHECK(g_caster.want && g_caster.want(g_caster.ctx), "want captura al jugador elegido");
    const float p[9] = { -10, 0, 100, 10, 0, 100, 0, -86, 100 };
    g_caster.tri(p, g_caster.ctx);
    frame_shadow();
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--help")) {
        puts("Uso: shadows_test [--help]\nPrueba runtime/common/shadows.c (docs/78): seleccion, captura y proyeccion de sombras reales.");
        return 0;
    }
    if (!freopen("/dev/null", "w", stderr)) { /* los [shadows] no ensucian la salida */ }

    /* Dia: una sola proyeccion; la malla real se proyecta con la direccion configurada. */
    reset_guest();
    setenv("PES6_SHADOWS_STYLE", "day", 1);
    setenv("PES6_SHADOWS_LIGHTS", "0.5,-0.25", 1);
    setenv("PES6_SHADOWS_PLAYERS", "1", 1);
    pes6_shadows_init();
    CHECK(g_caster.want && g_caster.tri && g_caster.reset, "captura registrada");
    CHECK(g_shadow_fn != NULL, "draw registrado");
    emit_player_tri(1, 0x08C00000u);
    CHECK(g_nemit == 3 && g_emit_calls == 1, "dia: un triangulo (3 vertices)");
    if (g_nemit == 3) {
        CHECK(fabsf(g_emitted[0].x + 10.0f) < 1e-4f && fabsf(g_emitted[0].z - 100.0f) < 1e-4f,
              "dia: pie A proyectado sin desplazamiento");
        CHECK(fabsf(g_emitted[2].x - 43.0f) < 1e-4f && fabsf(g_emitted[2].z - 78.5f) < 1e-4f,
              "dia: cabeza proyectada por la direccion (0.5,-0.25)*86");
        CHECK(fabsf(g_emitted[0].y + 1.5f) < 1e-4f && fabsf(g_emitted[2].y + 1.5f) < 1e-4f,
              "dia: todos los vertices en y=-1.5");
        CHECK((g_emitted[0].rgba >> 24) == 46u && (g_emitted[2].rgba >> 24) == 0u,
              "dia: alfa 10 en pies con factor 2.3 -> 46, 0 en cabeza");
    }

    /* La geometria capturada esta en espacio de vista (huesos con camara): se invierte la vista. */
    reset_guest();
    setenv("PES6_SHADOWS_STYLE", "day", 1);
    setenv("PES6_SHADOWS_LIGHTS", "0,0", 1);
    setenv("PES6_SHADOWS_PLAYERS", "1", 1);
    pes6_shadows_init();
    static float view_z[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, -500 };
    set_chara(1, 0x08B10100u, 0x08B20100u, 0x08C10000u, 0.0f, 0.0f, 600.0f);
    g_node = 0x08C10000u;
    if (g_caster.reset) g_caster.reset(g_caster.ctx);
    frame_shadow();                                 /* vista z: mundo z=600 -> vista z=100 */
    if (g_caster.reset) g_caster.reset(g_caster.ctx);
    CHECK(g_caster.want(g_caster.ctx), "vista: captura el jugador");
    const float pv[9] = { -10, 0, 100, 10, 0, 100, 0, -86, 100 }; /* coordenadas de vista */
    g_caster.tri(pv, g_caster.ctx);
    g_nemit = g_emit_calls = 0;
    g_shadow_fn(view_z);
    CHECK(g_nemit == 3, "vista: triangulo emitido");
    if (g_nemit == 3)
        CHECK(fabsf(g_emitted[0].z - 600.0f) < 1e-3f, "vista: z vuelve a mundo (600)");

    /* Noche: dos direcciones opuestas (estrella); el triangulo se emite en cada una. */
    reset_guest();
    setenv("PES6_SHADOWS_STYLE", "night", 1);
    setenv("PES6_SHADOWS_LIGHTS", "1,0;-1,0", 1);
    setenv("PES6_SHADOWS_PLAYERS", "1", 1);
    pes6_shadows_init();
    emit_player_tri(1, 0x08C00000u);
    CHECK(g_nemit == 6, "noche: dos proyecciones (6 vertices)");
    if (g_nemit == 6) {
        CHECK(fabsf(g_emitted[5 - 3].x - 86.0f) < 1e-3f, "noche: brazo +x a 86 u");
        CHECK(fabsf(g_emitted[5].x + 86.0f) < 1e-3f, "noche: brazo -x a 86 u");
    }

    /* Lluvia/punto: proyeccion vertical, sin desplazamiento horizontal. */
    reset_guest();
    setenv("PES6_SHADOWS_STYLE", "point", 1);
    setenv("PES6_SHADOWS_LIGHTS", "1,0", 1);
    setenv("PES6_SHADOWS_PLAYERS", "1", 1);
    pes6_shadows_init();
    emit_player_tri(1, 0x08C00000u);
    CHECK(g_nemit == 3, "punto: un triangulo");
    if (g_nemit == 3)
        CHECK(fabsf(g_emitted[2].x) < 1e-4f && fabsf(g_emitted[2].z - 100.0f) < 1e-4f,
              "punto: proyeccion vertical");

    /* Seleccion: con 1 jugador solo se captura el mas cercano a camara. */
    reset_guest();
    setenv("PES6_SHADOWS_STYLE", "day", 1);
    setenv("PES6_SHADOWS_LIGHTS", "0,0", 1);
    setenv("PES6_SHADOWS_PLAYERS", "1", 1);
    pes6_shadows_init();
    set_chara(1, 0x08B10100u, 0x08B20100u, 0x08C10000u, 0.0f, 0.0f, 100.0f);
    set_chara(2, 0x08B10200u, 0x08B20200u, 0x08C20000u, 0.0f, 0.0f, 300.0f);
    if (g_caster.reset) g_caster.reset(g_caster.ctx);
    frame_shadow();
    g_node = 0x08C20000u;                          /* el lejano no fue elegido */
    if (g_caster.reset) g_caster.reset(g_caster.ctx);
    CHECK(!g_caster.want(g_caster.ctx), "seleccion: el jugador lejano no se captura");
    g_node = 0x08C10000u;
    CHECK(g_caster.want(g_caster.ctx), "seleccion: el cercano si se captura");
    g_node = 0x08C99990u;                          /* nodo que no es de ningun jugador */
    CHECK(!g_caster.want(g_caster.ctx), "seleccion: nodo ajeno no se captura");

    /* Balon: un disco de 10 triangulos; centro en (-0.2*x, 0.2*z) de la posicion logica. */
    reset_guest();
    setenv("PES6_SHADOWS_STYLE", "day", 1);
    setenv("PES6_SHADOWS_LIGHTS", "0,0", 1);
    setenv("PES6_SHADOWS_PLAYERS", "1", 1);
    pes6_shadows_init();
    write32(0x089C43F4u, 0x08D70000u);
    writef(0x08D70000u + 0x10u, -2000.0f);        /* ball->pos.x */
    writef(0x08D70000u + 0x14u, -32.0f);          /* ball->pos.y (apoyado) */
    writef(0x08D70000u + 0x18u, 1000.0f);         /* ball->pos.z */
    frame_shadow();
    CHECK(g_nemit == 30 && g_emit_calls == 1, "balon: 10 triangulos, 3 vertices cada uno");
    if (g_nemit == 30) {
        CHECK(fabsf(g_emitted[0].x - 400.0f) < 1e-3f && fabsf(g_emitted[0].z - 200.0f) < 1e-3f,
              "balon: centro en mundo (400,200)");
        CHECK(fabsf(g_emitted[0].y + 1.5f) < 1e-3f, "balon: y=-1.5");
    }

    /* Auto: clima nieve usa punto; despejado usa dia. */
    reset_guest();
    setenv("PES6_SHADOWS_STYLE", "auto", 1);
    setenv("PES6_SHADOWS_LIGHTS", "1,0", 1);
    setenv("PES6_SHADOWS_PLAYERS", "1", 1);
    pes6_shadows_init();
    g_weather = 2;
    write32(0x089C43F4u, 0x08D70000u);
    writef(0x08D70000u + 0x10u, -2000.0f);
    writef(0x08D70000u + 0x14u, -32.0f);
    writef(0x08D70000u + 0x18u, 1000.0f);
    frame_shadow();
    CHECK(g_nemit == 30, "auto nieve: balon una proyeccion (punto)");

    printf(fails ? "FAIL (%d)\n" : "PASS\n", fails);
    return fails ? 1 : 0;
}
