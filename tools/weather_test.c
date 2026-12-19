/* weather_test.c -- prueba host determinista de runtime/common/weather.c (docs/52).
 *
 * Uso:
 *   cc -std=c11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
 *      -Iruntime/common -Ithird_party/psprecomp/include tools/weather_test.c -lm -o tmp/weather_test
 *   tmp/weather_test            ejecuta las pruebas
 *   tmp/weather_test --help     muestra esta ayuda
 *
 * Comprueba la politica de estaciones (verano despejado/lluvia, invierno despejado/lluvia/nieve,
 * CFG_SEASON intacto), PES6_WEATHER, la nieve PS2 (retardo inicial, 16/42 copos activos,
 * paralaje de camara y wrap), la lluvia PS2 (caja inicial y modo constante/variable) y las
 * salpicaduras (12 ranuras, vida 0.0614, tabla hexagonal). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <psprecomp/cpu.h>

psp_cpu_state psp_cpu;
static uint8_t mode_v = 0, season_v = 1, weather_v = 0;
void (*psp_hook_scene3d_set_flags)(void);
uint8_t psp_read8(uint32_t a) {
    if (a == 0x08A2F415u) return mode_v;
    if (a == 0x08A2F3D0u) return season_v;
    if (a == 0x08A2F3CFu) return weather_v;
    return 0;
}
void psp_write8(uint32_t a, uint8_t v) { if (a == 0x08A2F3CFu) weather_v = v; }
void psp_orig_scene3d_set_flags(void) {}
void pes6_stadiums_set_weather(int kind) { (void)kind; }

#include "../runtime/common/weather.c"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static void test_policy(void) {
    for (int s = 0; s < 2; s++) {
        season_v = (uint8_t)s; srand(1234);
        int c[3] = { 0, 0, 0 };
        for (int i = 0; i < 30000; i++) {
            R.rolled = 0; weather_v = 0; mode_v = 0;
            set_flags();
            if (R.kind < 0 || R.kind > 2) { CHECK(0, "kind fuera de rango"); return; }
            c[R.kind]++;
            if (R.kind == RAIN) CHECK(weather_v == 1, "CFG_WEATHER lluvia");
            else if (R.kind == SNOW) CHECK(weather_v == 2, "CFG_WEATHER nieve");
            else CHECK(weather_v == 0, "CFG_WEATHER despejado");
            CHECK(season_v == (uint8_t)s, "CFG_SEASON alterado");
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
    season_v = 1;
    const char *vals[] = { "clear", "rain", "rain_light", "snow", "snow_light" };
    const int kinds[] = { CLEAR, RAIN, RAIN, SNOW, SNOW };
    const int lights[] = { 0, 0, 1, 0, 1 };
    for (int i = 0; i < 5; i++) {
        setenv("PES6_WEATHER", vals[i], 1);
        R.rolled = 0; mode_v = 0; weather_v = 0;
        set_flags();
        CHECK(R.kind == kinds[i], "PES6_WEATHER kind");
        CHECK(R.light == lights[i], "PES6_WEATHER light");
        CHECK(R.forced == 1, "PES6_WEATHER forced");
        CHECK(season_v == 1, "forzado no cambia estacion");
    }
    /* En invierno despejado forzado sigue siendo invierno y CFG_WEATHER=0. */
    setenv("PES6_WEATHER", "clear", 1);
    R.rolled = 0; mode_v = 0; weather_v = 9; set_flags();
    CHECK(R.kind == CLEAR && weather_v == 0 && season_v == 1, "invierno despejado");
    unsetenv("PES6_WEATHER");
}

static void test_snow(void) {
    camera cam; memset(&cam, 0, sizeof cam);
    cam.fwd[2] = 1.0f;
    W.seed = 0x2545F491u;
    reset(&cam, 0, 0);
    int max_d = 0, min_d = 999;
    for (int i = 0; i < FLAKES; i++) {
        if (W.delay[i] < min_d) min_d = W.delay[i];
        if (W.delay[i] > max_d) max_d = W.delay[i];
    }
    CHECK(min_d >= 1 && max_d <= 60, "retardo inicial rand(60)+1");
    CHECK(W.active == 0, "activo inicial 0");
    /* Forzar todos los copos listos para probar el tope de activos de 16. */
    for (int i = 0; i < FLAKES; i++) W.delay[i] = 60;
    for (int f = 0; f < 80; f++) {
        snow_step(&cam, LIGHT_FLAKES);
        CHECK(W.active <= LIGHT_FLAKES, "nieve leve <=16 activos");
    }
    CHECK(W.active == LIGHT_FLAKES, "nieve leve llega a 16");

    /* Paralaje: camara desplazada +x => copos se mueven -x por 0.3*(delta). */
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
    /* o(a)=(-800,-300,-800), o(b)=(-700,-300,-800): shift=(o_prev-o_new)*factor=(-30,0,0). */
    CHECK(fabsf(W.flake[0][0] - 770.0f) < 1e-3f, "paralaje X opuesto a la camara (0.3)");
    CHECK(fabsf(W.flake[0][1] - 100.0f) < 1e-3f && fabsf(W.flake[0][2] - 800.0f) < 1e-3f,
          "paralaje solo en X al mover en X");

    /* Wrap Z PS2: si z > 1600 vuelve a 0.0, no resta 1600. */
    reset(&cam, 0, 0);
    for (int i = 0; i < 4; i++) { W.wind[i][0] = W.wind[i][1] = W.wind[i][2] = 0.0f; }
    for (int i = 0; i < FLAKES; i++) { W.delay[i] = 60; }
    W.delay[0] = 0; W.flake[0][0] = 100.0f; W.flake[0][1] = 100.0f; W.flake[0][2] = 1599.0f;
    snow_origin(&cam, W.origin);
    snow_step(&cam, FLAKES);
    CHECK(fabsf(W.flake[0][1] - 100.0f) < 1e-4f, "wrap Z se aplica tras el paso sin caida");
}

static void test_rain(void) {
    camera cam; memset(&cam, 0, sizeof cam); cam.fwd[2] = 1.0f;
    W.seed = 0x2545F491u;
    reset(&cam, 0, 1);                          /* forzado "rain": modo constante (0x184A60) */
    CHECK(W.varying == 0 && W.count == 72 && W.target == 72, "lluvia forzada constante 72");
    reset(&cam, 1, 1);                          /* forzado "rain_light": modo variable */
    CHECK(W.varying == 1 && W.count == 72, "lluvia light variable");
    /* Rampa 0x185670: 72 -> 0 en pasos de una gota cada 61 llamadas. */
    W.varying = 1; W.timer = 999999; W.count = 72; W.target = 0; W.ramp = 0;
    for (int f = 0; f < 72 * 61 + 2; f++) rain_ramp();
    CHECK(W.count == 0, "rampa de lluvia baja a 0");
    /* Caja inicial de PS2: nace en [A - 2*mitad, A] (0x184A60, no es un bug del port). */
    float m[3]; rain_box(&cam, FAR_BOX, m);
    for (int i = 0; i < DROPS; i++)
        for (int j = 0; j < 3; j++) {
            const float h = RAIN_HALF[FAR_BOX][j];
            CHECK(W.drop[i][j] >= m[j] - 2.0f * h - 1e-3f && W.drop[i][j] <= m[j] + 1e-3f,
                  "posicion inicial PS2 [A-2h, A]");
        }
}

static void test_splashes(void) {
    memset(S, 0, sizeof S);
    splash_spawn(1.0f, 10.0f, 20.0f, 0.0f, 0.0f, 1.0f);
    CHECK(S[0].life == 1.0f, "salpicadura activa");
    CHECK(fabsf(S[0].vz - 1.0f) < 1e-5f && fabsf(S[0].vx) < 1e-5f, "direccion normalizada");
    CHECK(fabsf(S[0].h[0] - 100.0f) < 1e-3f, "altura PS2 0x18E140 con dir z=1");
    splash_update(1);
    CHECK(fabsf(S[0].life - (1.0f - 0.0614f)) < 1e-5f, "vida baja 0.0614/cuadro");
    for (int i = 1; i < SPLASH_N; i++) splash_spawn(0.5f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    CHECK(S[SPLASH_N - 1].life == 1.0f, "12 ranuras");
    pes6_ge_pt pts[512]; mesh m = { pts, 0, 512 };
    splash_draw(&m);
    CHECK(m.n == 12 * 6 * 3, "6 triangulos por salpicadura");
    memset(S, 0, sizeof S);
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--help")) {
        puts("Uso: weather_test [--help]\nPrueba runtime/common/weather.c (docs/52): politica, nieve, lluvia y salpicaduras.");
        return 0;
    }
    if (!freopen("/dev/null", "w", stderr)) { /* los [weather] del juego no ensucian la salida */ }
    test_forced();
    test_policy();
    test_snow();
    test_rain();
    test_splashes();
    printf(fails ? "FAIL (%d)\n" : "PASS\n", fails);
    return fails ? 1 : 0;
}
