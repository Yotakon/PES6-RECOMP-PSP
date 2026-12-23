/* Reloj del partido y raíces 78, 80 y bits de minuto de 67, 4, 6 y 34. Ver roots_r5.h y docs/raices/R5.md. */
#include <math.h>
#include <string.h>

#include "roots_r5.h"

/* ---------------------------------------------------------------- el reloj ---- */

/* FUN_08dbd198 (game.ovl PSP) = FUN_009a0270 (PS2). Los minutos en que acaba cada periodo: la tabla de 4 bytes de 0x09099018. */
static const uint8_t k_period_end[4] = { 45, 90, 105, 120 };

int r5_clock_read(r5_clock_t *c) {
    memset(c, 0, sizeof *c);
    c->added_min = -1;
    c->period = mem_r8(A_CLK_PERIOD);
    c->unit = mem_r8(A_CLOCK_UNIT);
    c->dur = mem_r8(A_CLK_DUR);
    c->start = mem_r32(A_CLK_START);
    c->remain = mem_r32(A_CLK_REMAIN);
    c->active = mem_r8(A_CLK_ACTIVE) != 0;
    c->period_over = mem_r8(A_CLK_OVER) != 0;
    c->running = c->remain != 0;
    c->added_set = mem_r8(A_CLK_ADDED_SET) != 0;
    if (c->added_set) {
        const uint32_t m = mem_r32(A_ADDED_MIN);
        c->added_min = m > 9 ? 9 : (int)m;
    }
    c->match_minutes = 5 * (c->dur + 1);
    /* Sin inicializar (o ticks absurdos): el juego pone start = unidad * (dur + 1) * 150 (o 50) al empezar cada periodo. */
    c->valid = c->unit > 0 && c->unit <= 120 && c->period <= 4 && c->start > 0 && c->start < 0x1000000u && c->dur < 16;
    if (!c->valid) return 0;
    if (!c->period_over && c->remain != 0) {
        if (c->remain > c->start) { c->valid = 0; return 0; }
        /* El juego calcula base + (escala * (inicio - restan)) / (reloj * 60) con escala = 18 / (dur + 1) (FUN_08dbd198). Eso es
         * base + (inicio - restan) / inicio * 45 (15 en la prórroga); se usa la razón porque no depende de la unidad del reloj, que
         * vale 30 en la PSP original y 60 con el parche de 60 FPS del EBOOT. */
        const uint32_t len = c->period < 2 ? 45u : 15u;
        const uint32_t add = (uint32_t)(((uint64_t)(c->start - c->remain) * len) / c->start);
        c->minute = (int)((mem_r8(A_CLK_BASEMIN) + add) & 0xFFu);
    } else if (c->period < 4) {
        c->minute = k_period_end[c->period];
    } else {
        c->minute = mem_r8(A_CLK_ET_OK) ? 120 : 90;
    }
    return 1;
}

int r5_minute(void) {
    r5_clock_t c;
    return r5_clock_read(&c) ? c.minute : -1;
}

/* ------------------------------------------------- raíces 78 (avisos) y 80 ---- */

void r5_bits_time_warning(p2_ctx *c, int period, int m, int g0, int g1) {
    /* FUN_003503f0: bits 1 a 4 y 6 a 9 = el minuto exacto (15, 28, 30, 40 de la 1ª parte y 60, 73, 75, 85 de la 2ª). */
    p2_ctx_set(c, 0, period == 0);
    p2_ctx_set(c, 1, m == 15);  p2_ctx_set(c, 2, m == 28);  p2_ctx_set(c, 3, m == 30);  p2_ctx_set(c, 4, m == 40);
    p2_ctx_set(c, 5, period == 1);
    p2_ctx_set(c, 6, m == 60);  p2_ctx_set(c, 7, m == 73);  p2_ctx_set(c, 8, m == 75);  p2_ctx_set(c, 9, m == 85);
    /* Marcador (62/65: 0-0 [probable]; 63/66: un gol de diferencia; 67: empate); 64 = competición sin eliminatoria especial. */
    const int d = g0 > g1 ? g0 - g1 : g1 - g0;
    p2_ctx_set(c, 62, g0 == 0 && g1 == 0); p2_ctx_set(c, 65, g0 == 0 && g1 == 0);
    p2_ctx_set(c, 63, d == 1);             p2_ctx_set(c, 66, d == 1);
    p2_ctx_set(c, 67, g0 == g1);
    p2_ctx_set(c, 64, 1);
}

void r5_bits_added_time(p2_ctx *c, int a) {
    /* FUN_003502b0 (evento 125): bit 0 = el idioma no es el de la lista {5} (el español); 1..4, 7, 8 = 0..5 minutos; 9 = más de 5. */
    p2_ctx_set(c, 0, 1);
    p2_ctx_set(c, 1, a == 0); p2_ctx_set(c, 2, a == 1); p2_ctx_set(c, 3, a == 2); p2_ctx_set(c, 4, a == 3);
    p2_ctx_set(c, 7, a == 4); p2_ctx_set(c, 8, a == 5); p2_ctx_set(c, 9, a > 5);
}

static int board_visible(void) {
    if (!mem_r32(A_BOARD_PTR)) return 0;
    const uint32_t handle = mem_r32(A_BOARD_HANDLE);
    if (!handle) return 0;
    const uint32_t obj = mem_r32(handle);
    return obj && mem_r8(obj + BOARD_VISIBLE) == 1;
}

#define POLL_TICKS 5u             /* el PS2 sondea cada 5 ticks de juego (FUN_00351ba0: FUN_00338750(tarea, 5)); un tick son 2 vblanks a 30 Hz y 1 a 60 Hz */
static unsigned poll_vblanks(void) { const float v = 2.0f * (float)POLL_TICKS * g_step_30(); return v < 1.0f ? 1u : (unsigned)(v + 0.5f); }
static struct {
    unsigned last_poll;
    int in_wait;                  /* el sondeo está en la fase de espera de FUN_00350180 */
    int spoke;                    /* DAT_003e9f80: el último aviso sonó */
    int added_done;               /* DAT_003e9f7c: ya había tiempo añadido en el último aviso */
    int board_said;               /* DAT_003e9f84: el aviso del tiempo añadido ya salió */
    int last_period;
} S;

void r5_reset(void) { memset(&S, 0, sizeof S); S.last_period = -1; }

static int in_set(int m, const int *s, int n) { for (int i = 0; i < n; i++) if (s[i] == m) return 1; return 0; }

void r5_frame(unsigned vblank, int level, int busy, r5_fire_fn fire, void *user) {
    if (S.last_poll && vblank - S.last_poll < poll_vblanks()) return;
    S.last_poll = vblank ? vblank : 1;
    r5_clock_t c;
    if (!r5_clock_read(&c)) return;
    if (c.period != S.last_period) {           /* cada periodo reinicia la clase de tareas del PS2 (FUN_0033FBD0 llama a FUN_00350080 en el descanso) */
        S.last_period = c.period;
        S.in_wait = S.spoke = S.added_done = S.board_said = 0;
    }
    const int visible = board_visible();
    if (S.board_said && !visible) S.board_said = 0;          /* FUN_00350250 espera a que el panel se apague */
    const int m45 = c.minute % 45;
    static const int k_warn[4] = { 15, 28, 30, 40 }, k_reset[4] = { 43, 34, 32, 19 };
    if (S.in_wait) {                                          /* FUN_00350180 */
        if (!in_set(m45, k_reset, 4) && c.running) return;
        S.in_wait = 0; S.spoke = 0;
        return;
    }
    /* FUN_00350a70: el partido en juego, no en periodo terminado, primera o segunda parte, y el balón en la zona central. */
    ball_t b;
    const int extra = (int16_t)mem_r16(A_CLK_EXTRA);
    /* FUN_0030DBA0: la bandera de periodo en juego o, con todo a 0 (ticks que quedan, tiempo añadido y 0x591F24), 1 */
    const int alive = c.active || (!c.running && extra == 0 && mem_r8(A_CLK_FL24) == 0);
    /* FUN_00332fa0() == 0: el motor de voz del PS2 no está ocupado (mismas llamadas que FUN_00333030). Si lo está, el sondeo no hace nada y repite
     * 5 ticks después: ni el aviso de tiempo añadido (raíz 80) ni el de minutos (78) se dan por dichos. */
    if (!alive || mem_r8(A_PERIOD_ENDED) || c.period >= 2 || !mem_r8(A_PLAY_STARTED) || g_paused() || busy) return;
    if (!g_ball(&b) || fabsf(b.x) > 3840.0f) return;
    const int warn = in_set(m45, k_warn, 4);
    if (!warn && c.running) {
        /* minuto sin aviso y el reloj en marcha: solo el anuncio del tiempo añadido, cuando el panel se muestra (FUN_003502b0) */
        if (!visible || S.board_said) return;
        S.board_said = 1;
        p2_ctx x;
        p2_ctx_clear(&x, level, busy);
        r5_bits_added_time(&x, c.added_min < 0 ? 0 : c.added_min);
        fire(80, &x, user);
        /* El PS2 sigue hacia la tarea de la raíz 78 (FUN_00350A70). En un minuto sin aviso el guion de la 78 no tiene ningún bit de minuto y calla,
         * así que no se juega, pero FUN_003503F0 deja DAT_003e9f7c = 1 si el tiempo añadido ya está fijado, y con `spoke` pasa a la espera. */
        if (S.spoke) { S.in_wait = 1; return; }
        if (!S.added_done && c.added_set) S.added_done = 1;
        return;
    }
    if (S.spoke) { S.in_wait = 1; return; }
    if (S.added_done) return;
    p2_ctx x;
    p2_ctx_clear(&x, level, busy);
    const int g0 = g_team_goals(0), g1 = g_team_goals(1);
    r5_bits_time_warning(&x, c.period, c.minute, g0 < 0 ? 0 : g0, g1 < 0 ? 0 : g1);
    S.spoke = fire(78, &x, user) != 0;
    if (c.added_set) S.added_done = 1;
}

/* ------------------------------------------------------------ raíz 67 ---- */

static struct { int ok, minute, period, added; } G;

void r5_note_goal(void) {
    r5_clock_t c;
    memset(&G, 0, sizeof G);
    if (!r5_clock_read(&c)) return;
    G.ok = 1; G.minute = c.minute; G.period = c.period; G.added = !c.running;
}

void r5_goal_bits_at(p2_ctx *c, int team, int total, int equalizer, int reduce1, int m, int p, int added) {
    /* FUN_00318AD0 (bits 0 a 39) y FUN_00318380 (45 y 51) */
    p2_ctx_set(c, 0, 1);
    p2_ctx_set(c, 1, p == 0);
    p2_ctx_set(c, 2, m < 10);  p2_ctx_set(c, 3, m == 10); p2_ctx_set(c, 4, m == 15); p2_ctx_set(c, 5, m == 20);
    p2_ctx_set(c, 6, m == 25); p2_ctx_set(c, 7, m == 30); p2_ctx_set(c, 8, m == 35); p2_ctx_set(c, 9, m == 40);
    p2_ctx_set(c, 10, m > 40 && m < 45);
    p2_ctx_set(c, 11, added);
    p2_ctx_set(c, 12, p == 1);
    p2_ctx_set(c, 13, m < 55); p2_ctx_set(c, 14, m == 55); p2_ctx_set(c, 15, m == 60); p2_ctx_set(c, 16, m == 65);
    p2_ctx_set(c, 17, m == 70); p2_ctx_set(c, 18, m == 75); p2_ctx_set(c, 19, m == 80); p2_ctx_set(c, 20, m == 85);
    p2_ctx_set(c, 21, m > 85 && m < 90);
    p2_ctx_set(c, 22, added);
    p2_ctx_set(c, 23, p == 2);
    p2_ctx_set(c, 24, m < 96); p2_ctx_set(c, 25, m < 100); p2_ctx_set(c, 26, m < 106);
    p2_ctx_set(c, 27, p == 3);
    p2_ctx_set(c, 28, m < 111); p2_ctx_set(c, 29, m < 115); p2_ctx_set(c, 30, m < 120);
    p2_ctx_set(c, 31, added);
    p2_ctx_set(c, 33, m > 85 && equalizer);
    p2_ctx_set(c, 37, team == 0);
    p2_ctx_set(c, 38, team == 1);
    p2_ctx_set(c, 39, added && p == 1 && reduce1);
    p2_ctx_set(c, 45, total == 1 && m < 4);
    p2_ctx_set(c, 51, total == 1 && m > 69);
}

void r5_goal_bits(p2_ctx *c, int team, int total, int equalizer, int reduce1) {
    if (!G.ok) return;
    r5_goal_bits_at(c, team, total, equalizer, reduce1, G.minute, G.period, G.added);
}

/* ------------------------------------------------------------ raíz 34 ---- */

int r5_miss_side(float x, float z, float height) {
    /* FUN_00336B80 (el idioma español): |z| < 963 -> 1; si no, con el balón a menos de 648 de altura, 4 si z * sentido < 0 y 3 si no. */
    const float az = fabsf(z);
    if (az < 963.0f) return 1;
    if (height >= 648.0f) return 0;
    const float dir = x > 0.0f ? 1.0f : -1.0f;       /* sentido de ataque: hacia la portería a la que va el balón */
    return z * dir < 0.0f ? 4 : 3;
}

void r5_miss_bits(p2_ctx *c, int cls, int side) {
    /* clase 2 (cerca): 17 derecha, 18 izquierda, 19 por encima; 3 (sin precisión): 26, 27, 28; 4 (muy desviado): 31, 32, 33 */
    const int base = cls == 2 ? 17 : cls == 3 ? 26 : cls == 4 ? 31 : -1;
    if (base < 0) return;
    p2_ctx_set(c, base, side == 3);
    p2_ctx_set(c, base + 1, side == 4);
    p2_ctx_set(c, base + 2, side == 1);
}

/* ------------------------------------------------------- raíces 4 y 6 ---- */

void r5_kickoff_bits(p2_ctx *c, int second_half) {
    (void)second_half;
    r5_clock_t k;
    if (!r5_clock_read(&k) || (k.period != 2 && k.period != 3)) return;     /* prórroga: 22 y 25 (FUN_0031E4E0) */
    p2_ctx_set(c, 0, 0);
    p2_ctx_set(c, 20, 0);
    p2_ctx_set(c, k.period == 2 ? 22 : 25, 1);
}

void r5_score_line_bits(p2_ctx *c, int total) {
    /* FUN_0031C380: 173 y 174 = minuto de 45 a 80 (0x2c < m < 0x51); 175 = un solo gol en el partido */
    const int m = r5_minute();
    if (m < 0) return;
    p2_ctx_set(c, 173, m > 44 && m < 81);
    p2_ctx_set(c, 174, m > 44 && m < 81);
    p2_ctx_set(c, 175, total == 1);
}
