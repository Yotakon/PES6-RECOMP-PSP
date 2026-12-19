/* p6mesh_test.c -- prueba host determinista de runtime/common/p6mesh.c (docs/69).
 *
 * Uso:
 *   cc -std=c11 -O2 -Iruntime/common -Ithird_party/psprecomp/include \
 *      tools/p6mesh_test.c runtime/common/p6m.c runtime/common/assets.c \
 *      -lz -lm -o tmp/p6mesh_test
 *   tmp/p6mesh_test DIR_STADIUMS [N]    ejecuta las pruebas con los .p6m reales del directorio
 *   tmp/p6mesh_test STADIUMS.p6pak [N]  ... o con un contenedor P6PAK v1 (N = estadio PS2, 2 por defecto)
 *   tmp/p6mesh_test --help              muestra esta ayuda
 *
 * Con el Nou Camp (estadio 2, por defecto) comprueba ademas ranuras y subnodos concretos
 * (cielo 0, cesped 4, pantalla 12, vallas 21, carteles 7, publico 14..17, E000/E1A4 y un
 * estado de camara junto a banda). Con cualquier otro estadio comprueba la carga P6M/P6PAK
 * y que ocultar por ranura o por subnodo capturado de 0882E000 oculte exactamente esas mallas.
 * Usa un guest de 32 MB simulado y stubs minimos de assets/ge/weather. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>

#include "assets.h"
#include "ge.h"
#include "pes6_game.h"
#include "p6mesh.h"
#include "weather.h"

static uint8_t g_ram[PSP_RAM_SIZE];
psp_cpu_state psp_cpu;
void *psp_mem_ptr(uint32_t addr, uint32_t size) {
    addr &= PSP_ADDR_MASK;
    if (addr < PSP_RAM_BASE || addr + size > PSP_RAM_BASE + PSP_RAM_SIZE) return NULL;
    return g_ram + (addr - PSP_RAM_BASE);
}
uint32_t psp_read32(uint32_t a) { uint32_t v = 0; const uint8_t *p = psp_mem_ptr(a, 4); if (p) memcpy(&v, p, 4); return v; }
uint16_t psp_read16(uint32_t a) { uint16_t v = 0; const uint8_t *p = psp_mem_ptr(a, 2); if (p) memcpy(&v, p, 2); return v; }
uint8_t psp_read8(uint32_t a) { const uint8_t *p = psp_mem_ptr(a, 1); return p ? *p : 0; }
float psp_read_f32(uint32_t a) { float v = 0; const uint8_t *p = psp_mem_ptr(a, 4); if (p) memcpy(&v, p, 4); return v; }
void psp_write32(uint32_t a, uint32_t v) { uint8_t *p = psp_mem_ptr(a, 4); if (p) memcpy(p, &v, 4); }
void psp_write16(uint32_t a, uint16_t v) { uint8_t *p = psp_mem_ptr(a, 2); if (p) memcpy(p, &v, 2); }
void psp_write8(uint32_t a, uint8_t v) { uint8_t *p = psp_mem_ptr(a, 1); if (p) *p = v; }
void psp_write_f32(uint32_t a, float v) { uint8_t *p = psp_mem_ptr(a, 4); if (p) memcpy(p, &v, 4); }

/* Stubs de los hooks que rules.c define en el runtime real. */
void (*psp_hook_stadium_slot_subvis)(void);
void (*psp_hook_stadium_slots_reset)(void);
void psp_orig_stadium_slot_subvis(void) {}
void psp_orig_stadium_slots_reset(void) {}

static pes6_ge_scene_fn g_scene_fn;
void pes6_ge_set_scene(pes6_ge_scene_fn fn) { g_scene_fn = fn; }
int pes6_weather_kind(void) { return 0; }
int pes6_weather_winter(void) { return 0; }
int pes6_weather_night(void) { return psp_read8(0x089F5F76u) != 0; }

#include "../runtime/common/p6mesh.c"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

#define TBASE 0x08900000u
static void table_reset(void) {
    memset(psp_mem_ptr(TBASE, 27u * 96u), 0, 27u * 96u);
    for (int s = 0; s < 27; s++) psp_write8(TBASE + (uint32_t)s * 96u + 81u, 1);
    psp_write32(0x089F5F6Cu, TBASE);
}

static void call_subvis(uint32_t slot, uint32_t sub, uint32_t val) {
    psp_cpu.r[4] = slot; psp_cpu.r[5] = sub; psp_cpu.r[6] = val;
    if (psp_hook_stadium_slot_subvis) psp_hook_stadium_slot_subvis();
}
static void call_reset(void) {
    if (psp_hook_stadium_slots_reset) psp_hook_stadium_slots_reset();
}

static int count_slot(const pes6_ge_mesh *m, int n, int slot, int cat, int *hidden_out) {
    int found = 0, hidden = 0;
    for (int i = 0; i < n; i++)
        if (m[i].vis_slot == slot && (cat < 0 || m[i].vis_cat == cat)) {
            found++;
            if (m[i].hidden) hidden++;
        }
    if (hidden_out) *hidden_out = hidden;
    return found;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--help")) {
        puts("Uso: p6mesh_test DIR_STADIUMS|STADIUMS.p6pak [ESTADIO] [--help]\nPrueba p6mesh.c (docs/69): carga P6M/P6PAK y visibilidad de ranuras/subnodos del estadio (2=Nou Camp).\nPES6_TEST_NIGHT=1 activa el byte de noche 0x089F5F76 para probar la variante 3..5.");
        return 0;
    }
    if (argc < 2) { fprintf(stderr, "falta DIR_STADIUMS o STADIUMS.p6pak (usa --help)\n"); return 2; }
    const int stadium = argc > 2 ? (int)strtol(argv[2], NULL, 0) : 2;
    setenv("PES6_ASSETS", argv[1], 1);
    memset(g_ram, 0, sizeof g_ram);
    if (getenv("PES6_TEST_NIGHT") && *getenv("PES6_TEST_NIGHT")) psp_write8(0x089F5F76u, 1);
    psp_write32(PES6_SCENE_STACK, PES6_SCENE_MATCH);
    table_reset();
    pes6_assets_init("");
    pes6_p6mesh_init();
    CHECK(g_scene_fn != NULL, "scene callback registrado");
    CHECK(psp_hook_stadium_slot_subvis != NULL && psp_hook_stadium_slots_reset != NULL, "hooks de visibilidad instalados");
    pes6_p6mesh_select(stadium);

    const float cam[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
    int n = 0;
    const pes6_ge_mesh *m = g_scene_fn(cam, &n);
    CHECK(m && n > 0, "escena P6M con mallas");
    if (!m || n <= 0) return 1;
    int nh = 0;
    for (int i = 0; i < n; i++) if (m[i].hidden) nh++;
    CHECK(nh == 0, "todo visible con la tabla inicial");
    if (stadium != 2) {
        /* Estadio cualquiera: probar la primera ranura/subnodo presente de forma generica. */
        int si = -1, cs = -1, cc = -1;
        for (int i = 0; i < n; i++)
            if (m[i].vis_slot >= 0 && m[i].vis_slot < STAD_SLOTS && m[i].vis_cat >= 0 && m[i].vis_cat < STAD_SUBS) {
                si = m[i].vis_slot; cs = m[i].vis_slot; cc = m[i].vis_cat; break;
            }
        CHECK(si >= 0, "hay mallas con ranura/subnodo PSP validos");
        if (si >= 0) {
            int fs = count_slot(m, n, cs, -1, NULL);
            psp_write8(TBASE + (uint32_t)cs * 96u + 81u, 0);
            m = g_scene_fn(cam, &n);
            int hs = 0; int fs2 = count_slot(m, n, cs, -1, &hs);
            CHECK(fs > 0 && fs2 == fs && hs == fs, "tabla viva oculta toda la ranura");
            psp_write8(TBASE + (uint32_t)cs * 96u + 81u, 1);
            call_reset();
            call_subvis((uint32_t)cs, (uint32_t)cc, 0);
            m = g_scene_fn(cam, &n);
            int hc = 0; int fc = count_slot(m, n, cs, cc, &hc);
            CHECK(fc > 0 && hc == fc, "E000 oculta el subnodo/categoria");
        }
        pes6_p6mesh_free(&g_set);
        pes6_assets_shutdown();
        if (fails) { printf("RESULTADO: FAIL (%d)\n", fails); return 1; }
        puts("RESULTADO: PASS");
        return 0;
    }
    CHECK(count_slot(m, n, 0, 0, NULL) > 0, "slot 0 (cielo) presente");
    CHECK(count_slot(m, n, 4, 0, NULL) > 0, "slot 4 (cesped) presente");
    CHECK(count_slot(m, n, 12, -1, NULL) > 0, "slot 12 (pantalla) presente");
    CHECK(count_slot(m, n, 21, -1, NULL) > 0, "slot 21 (vallas) presente");
    CHECK(count_slot(m, n, 7, -1, NULL) > 0, "slot 7 (carteles) presente");
    CHECK(count_slot(m, n, 14, -1, NULL) > 0 && count_slot(m, n, 15, -1, NULL) > 0 &&
          count_slot(m, n, 16, -1, NULL) > 0 && count_slot(m, n, 17, -1, NULL) > 0,
          "publico en ranuras 14..17");
    CHECK(count_slot(m, n, 1, 4, NULL) > 0 && count_slot(m, n, 6, 1, NULL) > 0,
          "subnodos de estructura/lineas presentes");

    /* Ocultar una ranura entera: solo sus mallas pasan a hidden. */
    psp_write8(TBASE + 13u * 96u + 81u, 0);
    m = g_scene_fn(cam, &n);
    int h13 = 0, f13 = count_slot(m, n, 13, -1, &h13);
    CHECK(f13 > 0 && h13 == f13, "ranura 13 oculta todas sus mallas");
    int others_hidden = 0;
    for (int i = 0; i < n; i++) if (m[i].hidden && m[i].vis_slot != 13) others_hidden++;
    CHECK(others_hidden == 0, "ocultar ranura 13 no afecta a otras");
    psp_write8(TBASE + 13u * 96u + 81u, 1);

    /* Subnodo por 0882E000: ocultar estructura del lado 4 y comprobar el resto. */
    call_subvis(1, 4, 0);
    call_subvis(6, 1, 0);
    m = g_scene_fn(cam, &n);
    int hst = 0, fst = count_slot(m, n, 1, 4, &hst);
    int hl = 0, fl = count_slot(m, n, 6, 1, &hl);
    CHECK(fst > 0 && hst == fst, "E000 oculta slot 1 subnodo 4");
    CHECK(fl > 0 && hl == fl, "E000 oculta slot 6 subnodo 1");
    int hst0 = 0, fst0 = count_slot(m, n, 1, 0, &hst0);
    CHECK(fst0 > 0 && hst0 == 0, "slot 1 subnodo 0 sigue visible");
    /* E1A4 reinicia los flags de subnodo a visibles (como al recargar el estadio). */
    call_reset();
    call_subvis(1, 4, 0);
    m = g_scene_fn(cam, &n);
    hst = 0; fst = count_slot(m, n, 1, 4, &hst);
    CHECK(fst > 0 && hst == fst, "escritura posterior al reset oculta slot 1 subnodo 4");
    call_reset();
    m = g_scene_fn(cam, &n);
    hst = 0; fst = count_slot(m, n, 1, 4, &hst);
    CHECK(fst > 0 && hst == 0, "E1A4 reinicia slot 1 subnodo 4 a visible");

    /* Tabla viva inicializada a 1: el cielo y la pantalla se ocultan como en el juego. */
    table_reset();
    psp_write8(TBASE + 0u * 96u + 81u, 0);
    psp_write8(TBASE + 12u * 96u + 81u, 0);
    m = g_scene_fn(cam, &n);
    int hs0 = 0, fs0 = count_slot(m, n, 0, 0, &hs0);
    int hs12 = 0, fs12 = count_slot(m, n, 12, -1, &hs12);
    CHECK(fs0 > 0 && hs0 == fs0, "slot 0 (cielo) oculta siguiendo la tabla");
    CHECK(fs12 > 0 && hs12 == fs12, "slot 12 (pantalla) oculta siguiendo la tabla");

    /* Simulacion de un estado de camara junto a la banda: las gradas cercanas y su
     * estructura/detalles ocultos por la logica PSP (bits de 0888d034). */
    table_reset();
    const int hide_slots[] = { 8, 9, 10, 11, 23, 24, 25, 26 };
    for (size_t i = 0; i < sizeof hide_slots / sizeof hide_slots[0]; i++)
        psp_write8(TBASE + (uint32_t)hide_slots[i] * 96u + 81u, 0);
    call_subvis(1, 1, 0); call_subvis(1, 2, 0); call_subvis(1, 3, 0); call_subvis(1, 4, 0);
    call_subvis(7, 0, 0); call_subvis(7, 1, 0); call_subvis(7, 2, 0); call_subvis(7, 3, 0);
    call_subvis(21, 0, 0); call_subvis(21, 1, 0); call_subvis(21, 2, 0); call_subvis(21, 3, 0);
    m = g_scene_fn(cam, &n);
    int hidden = 0, wrong_side = 0, wrong_cat = 0;
    for (int i = 0; i < n; i++) {
        if (m[i].hidden) hidden++;
        if (m[i].vis_slot == 8 || m[i].vis_slot == 9 || m[i].vis_slot == 10 ||
            m[i].vis_slot == 11 || m[i].vis_slot == 23 || m[i].vis_slot == 24 ||
            m[i].vis_slot == 25 || m[i].vis_slot == 26) {
            if (!m[i].hidden) wrong_side++;
        }
        if ((m[i].vis_slot == 1 && m[i].vis_cat >= 1 && m[i].vis_cat <= 4) ||
            (m[i].vis_slot == 7 && m[i].vis_cat <= 3) ||
            (m[i].vis_slot == 21 && m[i].vis_cat <= 3)) {
            if (!m[i].hidden) wrong_cat++;
        }
    }
    CHECK(hidden > 0, "estado junto a banda oculta mallas");
    CHECK(wrong_side == 0, "gradas cercanas y estructura/detalles ocultos");
    CHECK(wrong_cat == 0, "subnodos de estructura/carteles/vallas ocultos");
    int hcat0 = 0, fcat0 = count_slot(m, n, 1, 0, &hcat0);
    CHECK(fcat0 > 0 && hcat0 == 0, "slot 1 subnodo 0 (base) sigue visible");
    CHECK(count_slot(m, n, 4, 0, NULL) > 0, "cesped sigue visible");

    /* Precarga en segundo plano al elegir estadio en el menu: las 3 variantes quedan listas
     * y scene_cb toma la pedida sin cargar en el primer cuadro del partido. */
    pes6_p6mesh_free(&g_set);
    atomic_store(&g_pending, -1);
    atomic_store(&g_current, -2);
    psp_write32(PES6_SCENE_STACK, PES6_SCENE_MENU);
    pes6_p6mesh_select(stadium);
    int npre = 0;
    for (int k = 0; k < 600; k++) {
        npre = 0;
        pthread_mutex_lock(&g_pre_mu);
        for (int v = 0; v < 3; v++) if (g_pre_valid[v]) npre++;
        pthread_mutex_unlock(&g_pre_mu);
        if (npre == 3) break;
        struct timespec ts = { 0, 5000000 };
        nanosleep(&ts, NULL);
    }
    CHECK(npre == 3, "precarga en menu las 3 variantes de clima");
    psp_write32(PES6_SCENE_STACK, PES6_SCENE_MATCH);
    table_reset();
    m = g_scene_fn(cam, &n);
    CHECK(m && n > 0, "entra al partido con el estadio precargado");
    pes6_p6mesh_free(&g_set);
    pes6_assets_shutdown();
    if (fails) { printf("RESULTADO: FAIL (%d)\n", fails); return 1; }
    puts("RESULTADO: PASS");
    return 0;
}
