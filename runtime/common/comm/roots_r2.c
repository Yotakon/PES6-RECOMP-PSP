/* Raíces 22, 25, 26, 27, 28, 30, 56, 58 y 60 del guion del PS2. Ver roots_r2.h y docs/raices/R2.md.
 *
 * Cada detector copia las condiciones de la función emisora del PS2 (SLES_543.62) con los campos equivalentes de la PSP.
 * El nombre FUN_xxxxxxxx que aparece en los comentarios es la función del PS2 que se reproduce. */
#include "roots_r2.h"

#include <math.h>
#include <string.h>

#include "log.h"
#include "pes6.h"

#define SEC 60u                       /* vblanks por segundo */

static struct {
    int init;
    uint32_t serial;                  /* último contador del anillo visto */
    unsigned cross_at[2];             /* vblank (+1) del último centro de cada equipo */
    /* 58: centro cortado */
    int xw_armed, xw_team;
    unsigned xw_since;
    uint8_t xw_flags;
    /* 27 y 28 */
    int st27, st28;
    /* 56 */
    int w_in;                         /* las condiciones del vigilante se cumplen */
    unsigned w_enter;                 /* vblank (+1) de la última entrada */
    float w_x, w_z;
    unsigned w_c2c, w_c34;
    /* 25 y 26 */
    int ti_said35, ti_active;
    /* 60 */
    int pen_done, pen_since;
    int prev_p1;
    /* quién marcó el último gol (rec+0x35 del marcador del PS2, FUN_00333CE0): raíz 60, bit 6 */
    int goals_ok, pg0, pg1, last_scorer;
    /* A2: tareas con retraso que lanzan los vigilantes del PS2 (raíz 29: 5 ticks, raíz 31: 4 ticks) */
    unsigned cross_last[2];            /* vblank + 1 del último centro de cada equipo (raíz 57, bit 1: otro centro en menos de 7 s) */
    int nq;
    struct r2task {
        int root;
        unsigned due;                 /* vblank en que el emisor mira el estado y juega la raíz */
        unsigned give_up;             /* sin uso desde la 0.30 (la tarea ya no espera a la voz) */
        struct r2touch { int type, player, state, flags, s8, sub, shot29, angle; float x, z; uint32_t d28; } k, t1, t2;
        int has1, has2;
        int group;                    /* S.serial + 1 del toque que la lanzó */
        int aux;                      /* raíz 57: 1 si el mismo equipo centró hace menos de 7 s */
    } q[8];
} S;

static int g_trace;                   /* A2: vuelca cada toque nuevo del anillo al log (diagnóstico) */
void r2_set_trace(int on) { g_trace = on; }
static inline uint32_t ent(int k) { return R2_RING + (uint32_t)k * R2_ENTRY_SIZE; }
static inline int ring_type(int k) { return (int)mem_r32(ent(k) + R2E_TYPE); }
static inline int ring_player(int k) { return mem_r8(ent(k) + R2E_PLAYER); }
static inline int ring_state(int k) { return mem_r8(ent(k) + R2E_STATE); }
static inline int ring_sub(int k) { return mem_r8(ent(k) + R2E_SUB); }

static int pidx(int p) { return p == 0xFF ? 1 : p % 0x17; }
static uint32_t pl(int p) { return A_PLAYERS + (uint32_t)pidx(p) * PLAYER_SIZE; }
static int pteam(int p) { return mem_r8(pl(p) + PLAYER_TEAM); }
static int pdir(int p) { return (int16_t)mem_r16(pl(p) + PLAYER_DIR); }
/* FUN_0030dcc0: posición (x, z) multiplicada por el sentido de ataque: el que ataca va siempre hacia +x. */
static void npos(int p, float *x, float *z) {
    const float d = (float)pdir(p);
    *x = mem_rf(pl(p) + PLAYER_POS) * d;
    *z = mem_rf(pl(p) + PLAYER_POS + 8u) * d;
}
/* FUN_0030d990 */
static int pcat(int p) {
    const int v = mem_r8(pl(p) + PLAYER_CAT);
    return v == 0 ? 0 : v < 10 ? 1 : v < 0x1D ? 2 : 3;
}
/* FUN_0030e750: portero rival (y primero de su equipo) de un registro */
static int opp_first(int p) { return (p & 0xFF) < 0xC ? 0xC : 1; }
static int own_first(int p) { return (p & 0xFF) < 0xC ? 1 : 0xC; }

/* ---- geometría (FUN_00340880, 00340bf0, 003405e0, 00340590, 00340d50, 00341c90) ---- */
int r2_geom_final_third(float x, float z) { return fabsf(x) <= 13657.0f && fabsf(z) <= 8921.0f && x > 7680.0f; }
int r2_geom_wide(float x, float z) { return fabsf(x) <= 13657.0f && fabsf(z) <= 8921.0f && fabsf(z) >= 5160.0f; }
int r2_geom_box(float x, float z) { return x > 9241.0f && fabsf(z) < 5160.0f; }
int r2_geom_own_box(float x, float z) { return x < -9241.0f && fabsf(z) < 5160.0f; }

/* Raíz 17 (evento 14, FUN_0032A050): las zonas en que el rival corta el pase, con la posición del que lo corta normalizada a su sentido de ataque
 * (FUN_0030DCC0). Bits: 0 voz, 1 área rival, 2 último tercio, 3 ni área propia ni más allá de x = 4608, 4 campo propio hondo (x < -4488,33 dentro del
 * campo), 5 área propia, 6 condición de la raíz. El PS2 amplía el bit 2 con "cerca de la línea de fondo del portero y el 0x95 del registro > 1" (sin leer
 * qué es); aquí es solo el último tercio. Escribe en bits[] los encendidos y devuelve cuántos. */
int r2_interception_bits(int player, int *bits, int max) {
    float x, z;
    npos(player, &x, &z);
    const int own = r2_geom_own_box(x, z);
    const int on_pitch = fabsf(x) <= 13657.0f && fabsf(z) <= 8921.0f;
    const int on[7] = { 1, r2_geom_box(x, z), r2_geom_final_third(x, z), !own && x < 4608.0f, on_pitch && x < -4488.3335f, own, 1 };
    int n = 0;
    for (int b = 0; b < 7 && n < max; b++) if (on[b]) bits[n++] = b;
    return n;
}
int r2_angle_ok(float x, float z) {
    unsigned a = 0;
    if (fabsf(z) >= 963.0f) {
        const float post = z > 0.0f ? 951.0f : -951.0f;
        const float y = z - post, xx = 13440.0f - x;                  /* FUN_009b34c0 -> FUN_001cd6b0(y, x) */
        a = (unsigned)((int)(atan2f(y, xx) * (65536.0f / 6.2831853f))) & 0xFFFFu;
    }
    return a < 0x2000u || a > 0xE000u;                                /* FUN_00341c90 */
}
int r2_rating(int raw) { return raw > 0x28 ? ((raw - 0x28) * 100) / (100 - 0x28) : 0; }   /* FUN_00288670 */

/* ---- anillo de toques ---- */
int r2_ring_serial(void) { return (int)mem_r32(ent(0) + R2E_SERIAL); }
/* FUN_0030fe30: índice del toque n-ésimo (0 = el último) cuyo jugador cambia respecto al anterior, o -1. */
static int ring_distinct(int n) {
    int cur = 0, found = 0, i = 0;
    int p = ring_player(0);
    for (;;) {
        if (cur != p) { if (found == n) return i; found++; cur = p; }
        i++;
        if (i > R2_RING_N - 1 || found == 0) break;
        p = ring_player(i);
    }
    return -1;
}
/* FUN_00341090 sobre FUN_0030FE30(1): el toque del anterior jugador distinto es un tiro (si no lo hay, FUN_0030FE30 devuelve el toque 0). Lo usa la raíz 12. */
int r2_prev_distinct_is_shot(void) {
    int k = ring_distinct(1);
    if (k < 0) k = 0;
    const int s = mem_r8(ent(k) + R2E_SUB);
    return ring_type(k) == 1 && (s == 6 || s == 0x10);
}
/* Los clasificadores del PS2 sobre un toque (FUN_00340f30, 00340f80, 00341090, 003412d0, 00341260, 003413d0, 00341810). */
static int is_cross_kick(int k) { const int s = ring_sub(k); return ring_type(k) == 1 && (s == 7 || s == 8); }
static int is_shot_kick(int k) { const int s = ring_sub(k); return ring_type(k) == 1 && (s == 6 || s == 0x10); }
static int is_keeper_action(int k) {
    const int t = ring_type(k), s = mem_r8(ent(k) + R2E_SUB8);
    return (t == 7 && (s == 3 || s == 2)) || (t == 9 && s == 2);
}
static int is_plain_kick(int k) { const int s = ring_sub(k); return ring_type(k) == 1 && !(s >= 6 && s <= 0xF); }
static int state_is_touch(int st) { return st == 5 || st == 4 || st == 3 || st == 2 || st == 0xD || st == 0xC; }

static void req_init(r2_req *q, int root, int prio) { memset(q, 0, sizeof *q); q->root = root; q->prio = prio; }
static void req_bit(r2_req *q, int bit, int on) { if (on && q->nbits < R2_MAX_BITS) q->bits[q->nbits++] = bit; }

/* FUN_0030dba0: devuelve la bandera "periodo en juego" (0x591F12, R5) y, si todo está a 0 (tiempo restante 0x591E0C,
 * tiempo añadido 0x591E10, 0x591F24 y la bandera), devuelve 1. Es verdadera con el reloj corriendo o con el reloj del todo parado. */
static int live_ok(void) {
    const int run = mem_r8(A_R2_ADV_FLAG);
    if (run) return 1;
    return mem_r32(A_R2_ADV_TIMER) == 0 && mem_r16(A_R2_ADV_TIMER2) == 0 && mem_r8(A_R2_RESTART_FL) == 0;
}

/* Marcador: código de situación del equipo t como en el PS2 (13 empate, <13 por detrás, >13 por delante). */
static int goal_diff(int team, int *g0, int *g1) {
    const int a = g_team_goals(0), b = g_team_goals(1);
    if (a < 0 || b < 0) return 0x7FFF;
    *g0 = a; *g1 = b;
    return team ? b - a : a - b;
}

/* ---- raíz 22 (evento 6, FUN_0031B5D0): un jugador controla el balón ---- */
static int root22(r2_req *q) {
    if (!(ring_type(0) == 5 || ring_type(0) == 4)) return 0;             /* FUN_0031B790 */
    const int p = ring_player(0);
    if (p == 0 || p == 0xFF || p == ring_player(1)) return 0;
    float x, z;
    npos(p, &x, &z);
    const int prev = ring_distinct(1);
    const int bvar8 = !r2_geom_final_third(x, z) && pcat(p) != 0;
    int bit0 = 0;
    if (prev >= 0) bit0 = bvar8 && !(mem_r8(ent(prev) + R2E_FLAGS) & 1) && is_plain_kick(prev);   /* español: no está en la lista {5} */
    const int st = ring_state(0);
    req_init(q, 22, 2);
    req_bit(q, 0, bit0);
    req_bit(q, 1, st == 8 || st == 7 || st == 10 || st == 9 || st == 6 || st == 0);
    req_bit(q, 2, state_is_touch(st));
    return 1;
}

/* ---- raíz 30 (evento 28, FUN_003499A0): el portero despeja o bloquea ---- */
/* El vigilante FUN_00349C70 mira el toque nuevo: el 0 es una acción del portero y el 1 un golpe de tipo 3, un centro o de tipo 6. */
static int root30_start(void) {
    if (!is_keeper_action(0)) return 0;                                   /* FUN_00349C70 */
    if (!(ring_type(1) == 3 || is_cross_kick(1) || ring_type(1) == 6)) return 0;
    if (is_keeper_action(1)) return 0;
    return 1;
}
/* Los bits que pone el emisor (FUN_003499A0), leídos del toque que lanzó la tarea. */
static void bits30(r2_req *q, const struct r2task *t, int idle) {
    const struct r2touch *k = &t->k;
    const int st = k->state;
    const int b7 = st == 0x11 || st == 0x12 || st == 0x0E || st == 0x0F;
    const int b8 = st == 6 || st == 0 || st == 1;
    const int angle = (k->type == 7 || k->type == 9) ? k->angle : 0;
    req_init(q, 30, 7);
    req_bit(q, 1, idle);
    req_bit(q, 5, k->type == 7 && k->s8 == 3);
    req_bit(q, 6, angle < 0x2000 || angle > 0xE000);
    req_bit(q, 7, b7); req_bit(q, 8, b8);
    req_bit(q, 12, b7 || b8); req_bit(q, 13, b7); req_bit(q, 14, b8);
}

/* ---- A2: raíces 29 (el portero la recoge / para) y 31 (despeje) con el anillo de toques ---- */
/* Un toque del anillo copiado en el momento de lanzar la tarea (el PS2 busca el toque por su hora cuando el emisor corre). */
static void snap(int k, struct r2touch *t) {
    t->type = ring_type(k); t->player = ring_player(k); t->state = ring_state(k);
    t->flags = mem_r8(ent(k) + R2E_FLAGS); t->s8 = mem_r8(ent(k) + R2E_SUB8); t->sub = ring_sub(k);
    t->shot29 = mem_r8(ent(k) + R2E_SHOTFLAG);
    t->angle = (uint16_t)mem_r16(ent(k) + R2E_ANGLE);
    t->x = mem_rf(ent(k) + R2E_X); t->z = mem_rf(ent(k) + R2E_Z);
    t->d28 = mem_r32(ent(k) + R2E_D28);
}
/* FUN_00340E90 / FUN_0030FEB0: el n-ésimo toque (1, 2...) de un jugador distinto del anterior, a partir del toque k0; -1 si no hay. */
static int distinct_from(int k0, int n) {
    int cur = ring_player(k0), found = 0;
    for (int i = k0 + 1; i < R2_RING_N; i++) {
        const int p = ring_player(i);
        if (p != cur && p != 0xFF) { cur = p; if (++found == n) return i; }
    }
    return -1;
}
static int tc_keeper_action(const struct r2touch *t) { return (t->type == 7 && (t->s8 == 3 || t->s8 == 2)) || (t->type == 9 && t->s8 == 2); }
static int tc_cross(const struct r2touch *t) { return t->type == 1 && (t->sub == 7 || t->sub == 8); }
static int same_side(int a, int b) { return a != 0 && b != 0 && (a - 1) / 11 == (b - 1) / 11; }   /* FUN_00341480 */
static int side_flag(int p) { return mem_r8(A_R2_SIDEFLAG + (uint32_t)mem_r8(pl(p) + PLAYER_SIDE)); }  /* FUN_003108e0 */
/* Raíz 24 (saque de banda, FUN_003204B0): los bits 10 a 13 dicen cómo salió el balón, mirando los dos últimos toques de jugadores distintos
 * (FUN_0030FEB0 con 0 y 1; salta los registros 0xFF, que son el aviso de balón fuera). t0 y t1 son esos dos toques.
 *   10 = t0 es una acción de portero        11 = t0 es un despeje (tipo 2) y t1 una acción de portero
 *   12 = t0 despeje, t1 con el bit 0 de las marcas y golpeo tipo 1 subtipo 4 (un pase)
 *   13 = t0 despeje, t1 sin el bit 0 y golpeo tipo 1 subtipo 4
 * Las líneas: 10 y 11 el portero saca el balón fuera; 12 y 13 "el defensa lo despejó tras el pase". Escribe en bits[] los encendidos y devuelve cuántos. */
static int real_touch(int n) {
    int cur = -1, found = 0;
    for (int i = 0; i < R2_RING_N; i++) {
        const int p = ring_player(i);
        if (p == 0xFF) continue;
        if (p != cur) { if (found == n) return i; found++; cur = p; }
    }
    return -1;
}
/* El jugador del último toque del anillo (sin contar el aviso 0xFF); 0 si no hay. Para nombrar a quien tira cuando g_last_touch() vale 0. */
/* Raíz 35 (FUN_00337BE0): la clase del último golpe antes de que el balón saliera, que escribe `FUN_00337FF0` en el registro del tiro (+0x3a) y de la que salen
 * muchos bits de la raíz 35. El PS2 mira el toque 1 del evento (el 0 es el aviso de balón fuera, tipo 11); aquí, el 1 si el 0 es de tipo 11 y si no el 0.
 *   sin jugador (0xFF): 9 si el toque 0 es de subtipo-8 10, 8 si es 8, 10 si no;
 *   golpeo (tipo 1) con subtipo 0xB o 0xC: 9 (volea);  0x10 o 6: 6 si la z normalizada es > 0, 7 si no (tiro);  0xD o 4: 5 (pase raso);
 *   7 u 8 (centro): 4 si el balón no estaba en la banda (r2_geom_wide), si no 2 (z > 0) o 3;  cualquier otro golpeo y los demás tipos: 10.
 * La posición es la del balón en el toque, normalizada al sentido de ataque del jugador. */
int r2_shot_style(void) {
    const int k = ring_type(0) == 11 ? 1 : 0;
    if (ring_player(k) == 0xFF) {
        const int s8 = mem_r8(ent(0) + R2E_SUB8);
        return s8 == 10 ? 9 : s8 == 8 ? 8 : 10;
    }
    if (ring_type(k) != 1) return 10;
    const float d = (float)pdir(ring_player(k));
    const float x = mem_rf(ent(k) + R2E_X) * d, z = mem_rf(ent(k) + R2E_Z) * d;
    const int sub = ring_sub(k);
    if (sub == 0xC || sub == 0xB) return 9;
    if (sub == 0x10 || sub == 6) return z > 0.0f ? 6 : 7;
    if (sub == 0xD || sub == 4) return 5;
    if (sub == 7 || sub == 8) return !r2_geom_wide(x, z) ? 4 : z > 0.0f ? 2 : 3;
    return 10;
}
/* Raíz 33 (FUN_003376B0, evento 16, la línea del tiro): bits que salen del toque del tiro (el tipo 3 más reciente del anillo) y de dónde se chutó.
 *   15 = subtipo-8 (R2E_SUB8) 5 ("dispara por encima de la cabeza");  18 = 0xB, 0xC, 3 o 4 (cabezazo), 19 = 0xB o 0xC, 20 = 3;
 *   22 = estado del jugador != 0x10 y subtipo-8 no es 6 ni 0xD y el tiro sale desde más de 4480 de la línea de fondo (la zona de FUN_00336A80 es 2 o 3,
 *        x normalizada <= 8985): las 19 hojas "¡Bravo desde larga distancia!", "Es duro desde lejos", "Lo intenta desde lejos";
 *   23 = subtipo-8 6 o 0xD (la vaselina: "Intento una basalina").
 * x_norm es la x del balón al chutar vista desde el sentido de ataque del que tira. Devuelve cuántos bits escribe (el 1 incluido), o -1 si no hay toque de tiro en el anillo. Con shooter != 0 se busca el toque de ese jugador. */
int r2_shot33_bits(int shooter, float x_norm, int *bits, int max) {
    int k = -1;
    for (int i = 0; i < 5 && k < 0; i++)
        if (ring_type(i) == 3 && ring_player(i) != 0xFF && (!shooter || ring_player(i) == shooter)) k = i;
    if (k < 0) return -1;                                          /* no hay toque de tiro: quien llama decide el bit 1 */
    const int s8 = mem_r8(ent(k) + R2E_SUB8), state = ring_state(k);
    const int chip = s8 == 6 || s8 == 0xD;
    /* El bit 1 de la raíz 33 es "no fue un remate de cabeza en palomita o en horizontal" (subtipo-8 distinto de 8 y de 10): sin él la raíz entera calla. */
    const int on[7] = { s8 != 8 && s8 != 10, s8 == 5, s8 == 0xC || s8 == 0xB || s8 == 3 || s8 == 4, s8 == 0xC || s8 == 0xB, s8 == 3,
                        state != 0x10 && !chip && x_norm <= 8985.0f, chip };
    static const int id[7] = { 1, 15, 18, 19, 20, 22, 23 };
    int n = 0;
    for (int b = 0; b < 7 && n < max; b++) if (on[b]) bits[n++] = id[b];
    return n;
}
/* Raíz 35 (FUN_003357A0, bits 147 a 159): el golpeo anterior a la salida del balón, tal como lo ve el PS2:
 *   u4 = golpeo (tipo 1) de subtipo 6 o 0x10 (FUN_00341090: saque de esquina o balón largo a banderín);
 *   u3 = golpeo de subtipo 0xB, 0xC o 0xD, o un toque de tipo 3 con el subtipo-8 10 (FUN_00341620: el tiro libre directo y sus variantes);
 *   147 y 153 = u3 o u4;  152 y 154 = u4;  155 = u3;  150 = el balón estaba a más de 6681 del centro (en el campo, FUN_00340CD0, sin mirar el sentido) y 151 = no;
 *   156 = 150 (con FUN_00325FC0 = 0, que no se ha localizado: se supone);  158 y 159 = 151.
 * Las hojas: 152 "Todos sabemos lo difícil que es marcar desde el banderín", 153 > 155 > 156/158/159 "¿Sabes lo que yo creo? Que pensó que tenía muchas posibilidades y que merecía la pena probar
 * desde ahí" (Iñaki tras un tiro libre o un golpeo largo). Devuelve cuántos bits escribe. */
int r2_shot35_bits(int *bits, int max) {
    const int k = ring_type(0) == 11 ? 1 : 0;
    const int type = ring_type(k), sub = ring_sub(k), s8 = mem_r8(ent(k) + R2E_SUB8);
    const float x = mem_rf(ent(k) + R2E_X), z = mem_rf(ent(k) + R2E_Z);
    const int u4 = type == 1 && (sub == 6 || sub == 0x10);
    const int u3 = (type == 1 && (sub == 0xB || sub == 0xC || sub == 0xD)) || (type == 3 && s8 == 10);
    const int pos = fabsf(x) <= 13657.0f && fabsf(z) <= 8921.0f && fabsf(x) > 6681.0f;
    const int on[11] = { u3 || u4, u3 || u4, u4, u4, u3, pos, !pos, pos, !pos, !pos, 0 };
    static const int id[11] = { 147, 153, 152, 154, 155, 150, 151, 156, 158, 159, 0 };
    int n = 0;
    for (int b = 0; b < 10 && n < max; b++) if (on[b]) bits[n++] = id[b];
    return n;
}
/* El estado del jugador que dio ese golpeo (+9 del toque): 0x10 apaga el bit 188 de la raíz 35 (FUN_00336490, 0xBC). */
int r2_shot_state(void) { return ring_state(ring_type(0) == 11 ? 1 : 0); }

int r2_last_player(void) {
    const int k = real_touch(0);
    if (k < 0) return 0;
    const int p = ring_player(k);
    return p >= 1 && p <= 22 ? p : 0;
}
int r2_throwin_bits(int *bits, int max) {
    const int k0 = real_touch(0), k1 = real_touch(1);
    if (k0 < 0) return 0;
    struct r2touch t0, t1;
    snap(k0, &t0);
    const int has1 = k1 >= 0;
    if (has1) snap(k1, &t1);
    const int clear0 = t0.type == 2;
    const int pass1 = has1 && t1.type == 1 && t1.sub == 4;
    const int on[4] = { tc_keeper_action(&t0), clear0 && has1 && tc_keeper_action(&t1),
                        clear0 && pass1 && (t1.flags & 1), clear0 && pass1 && !(t1.flags & 1) };
    int n = 0;
    /* Bit 9 (hoja c9: "La buena presión defensiva dio como resultado este saque", "Buen corte del defensa que despejó concediendo saque"): ningún emisor del PS2
     * lo enciende en `FUN_003204B0`. HIPÓTESIS (0.17): el último toque es el corte de un defensor (tipo 10, el mismo que busca la raíz 17 para "cortó el pase").
     * Motivo: en el log de la 0.15, 4 de los 5 saques de banda salieron tras un toque de tipo 10 y ninguno tras portero ni despeje, y el usuario oye en el PS2 el
     * comentario "más seguido aunque no siempre". */
    /* 0.24: solo si el que cortó defiende en su propia área (o pegado a ella): el usuario oyó "buena defensa ahí, que rompió el ataque del contrario" cuando el rival, atacando, sacó el balón
     * por la banda lejos de su área. El PS2 diría eso del equipo que defiende, que es quien corta en su área. */
    if (t0.type == 10 && n < max) {
        float px, pz;
        npos(t0.player, &px, &pz);
        if (r2_geom_own_box(px, pz) || (px < -8500.0f && fabsf(pz) < 6500.0f)) bits[n++] = 9;
    }
    for (int b = 0; b < 4 && n < max; b++) if (on[b]) bits[n++] = 10 + b;
    return n;
}
static float d2(const struct r2touch *a, const struct r2touch *b) {
    const float dx = a->x - b->x, dz = a->z - b->z;
    return dx * dx + dz * dz;
}

static void queue_task(int root, unsigned due) {
    if (S.nq >= 8) memmove(&S.q[0], &S.q[1], sizeof S.q[0] * 7), S.nq = 7;
    struct r2task *t = &S.q[S.nq++];
    memset(t, 0, sizeof *t);
    t->root = root; t->due = due; t->give_up = due;
    t->group = (int)S.serial + 1;
    snap(0, &t->k);
    int i = distinct_from(0, 1);
    if (i >= 0) { snap(i, &t->t1); t->has1 = 1; i = distinct_from(i, 1); if (i >= 0) { snap(i, &t->t2); t->has2 = 1; } }
    /* En el PS2 cada tarea corre a su hora: la 30 un tick después del toque y la 29 cinco. Aquí esperan a que se libere la voz y salen juntas, así que
     * se ordenan por hora (la 30 antes que la 29) para que hable primero la que habría hablado primero. */
    for (int k = S.nq - 1; k > 0 && S.q[k - 1].due > S.q[k].due; k--) {
        struct r2task tmp = S.q[k - 1]; S.q[k - 1] = S.q[k]; S.q[k] = tmp;
    }
}

/* Raíz 29 (evento 27, FUN_00349D90): bits que lee el árbol del español. Quedan sin medir: 15 (el portero sale: FUN_00310990, función de
 * game.ovl sin emparejar), 38 a 42 (pie del que tira y atributo del portero) y 53 (tiros recibidos, tabla del marcador). */
static void bits29(r2_req *q, const struct r2task *t, int idle) {
    const struct r2touch *k = &t->k, *t1 = &t->t1;
    const int t3 = t->has1 && t1->type == 3;
    const int flagb = t->has1 && t1->type == 9 && pcat(t1->player) == 1 && same_side(t1->player, k->player);
    const int a = flagb || side_flag(k->player) != 0;
    const int kick_mate = t->has1 && t1->type == 1 && same_side(k->player, t1->player);
    const int common = t->has2 && !kick_mate && t->has1 && t1->type != 10 && t1->type != 2;
    const int t1keeper = t->has1 && tc_keeper_action(t1);
    const int near = t1keeper && d2(t1, k) < 65536.0f;
    req_init(q, 29, 7);
    req_bit(q, 0, idle);
    req_bit(q, 22, k->sub == 2 && t3 && (t1->shot29 & 1));
    req_bit(q, 35, t3 && (t1->flags & 1) && state_is_touch(t1->state));
    req_bit(q, 48, a && common);
    req_bit(q, 51, t->has1 && tc_cross(t1));
    req_bit(q, 52, t->has1 && t1->type == 1 && (t1->sub == 6 || t1->sub == 0x10));
    /* Bit 53 (0x35, hojas de las parejas "El portero ha tenido hoy bastante trabajo" de Rivero e Iñaki): FUN_00349D90 lo calcula con los tiros de cada equipo
     * (FUN_003101E0 = +0xE del bloque de estadísticas, comprobado en PPSSPP) y el ajuste DAT_00591BD0:
     * (ajuste < tiros del equipo[k ^ 1]) && toque 1 de tipo 3 && los goles de k ^ 1 == 0 && 2 < tiros del equipo[k], con k = el equipo del portero y la tabla
     * [0] = tiros del equipo del portero y [1] = los del rival, tal como la deja el PS2 en la pila (arr[k] y arr[k ^ 1] indexan por número de equipo). */
    {
        const int kt = pteam(k->player) & 1;
        const uint32_t st = mem_r32(A_TEAM_STATS_PTR);
        if (st && t3) {
            const int own = (int16_t)mem_r16(st + (uint32_t)kt * TEAM_STATS_SIZE + 0xEu);
            const int rival = (int16_t)mem_r16(st + (uint32_t)(kt ^ 1) * TEAM_STATS_SIZE + 0xEu);
            const int arr[2] = { own, rival };
            const int goals_rival = (int16_t)mem_r16(st + (uint32_t)(kt ^ 1) * TEAM_STATS_SIZE + 8u);
            req_bit(q, 53, (int)mem_r8(A_R2_MATCHSET) < arr[kt ^ 1] && goals_rival == 0 && 2 < arr[kt]);
        }
    }
    /* Bits 38 a 42 (0x26 a 0x2A, la pareja "¡Espléndida parada del portero!" y "Su disparo con el pie derecho/izquierdo fue bueno pero no lo suficiente"):
     * según el usuario, que juega en PS2, la frase depende de la pierna con la que pateó el jugador: derecha = el estado del jugador en el golpeo es 0xD (41), izquierda = 0xC (42).
     * 39 y 40 = 41 o 42; 38 = además un tiro (toque 1 de tipo 3). Desde la 0.22 no se miran ni el pie bueno de la ficha ni el nivel (la 0.20 y la 0.21 los exigían, con lo que la
     * frase no sonaba nunca: la decompilación los lee de un jugador que no se ha identificado con seguridad). La rama es del 30 % (p30 del nodo c38). */
    {
        const int b41 = t->has1 && t1->state == 0xD, b42 = t->has1 && t1->state == 0xC;
        req_bit(q, 41, b41); req_bit(q, 42, b42);
        req_bit(q, 39, b41 || b42); req_bit(q, 40, b41 || b42);
        req_bit(q, 38, t3 && (b41 || b42));
    }
    req_bit(q, 55, near);
    req_bit(q, 56, t1keeper && !near);
    req_bit(q, 61, (t3 || a) && common);
}

/* Raíz 31 (evento 22, FUN_00319E80): un despeje (toque de tipo 2). Bit 0: el PS2 pide además `lVar18 || ángulo del jugador`; el ángulo
 * (FUN_0030E7C0) no está medido y aquí solo cuenta la voz libre. Sin medir: 2, 5, 17, 19, 20, 29, 35. */
static void bits31(r2_req *q, const struct r2task *t, int idle) {
    const struct r2touch *k = &t->k, *t1 = &t->t1;
    float x, z;
    npos(k->player, &x, &z);
    const int own = r2_geom_own_box(x, z);
    const int l18 = t->has1 && (float)k->d28 < 1.6384e6f;          /* FUN_00319E80: hay toque previo y rec+0x24 < 1280^2 */
    const int cross = t->has1 && tc_cross(t1);
    const int head = k->state == 0x10;
    const int b25 = t->has1 && t1->type == 1 && !(t1->flags & 1) && t1->sub == 4;     /* FUN_003411D0 */
    const int b36 = t->has1 && !b25 && t1->type == 1 && t1->sub == 4;                  /* FUN_00341390 */
    req_init(q, 31, 3);
    req_bit(q, 0, idle);
    req_bit(q, 1, own); req_bit(q, 15, !own);
    req_bit(q, 3, l18); req_bit(q, 25, l18); req_bit(q, 31, l18); req_bit(q, 27, !l18);
    req_bit(q, 24, head);
    req_bit(q, 7, cross); req_bit(q, 6, cross && head); req_bit(q, 4, cross && head && side_flag(k->player) != 0);
    req_bit(q, 10, t->has1 && t1->type == 1 && t1->sub == 8);
    req_bit(q, 34, t->has1 && tc_keeper_action(t1) && !(t->has2 && t->t2.type == 3 && t->t2.s8 == 8));
    req_bit(q, 37, b25); req_bit(q, 36, b36);
}

/* ¿Este toque nuevo del portero es una atrapada o una parada que abre una posesión suya? Solo cuentan los toques de tipo 7 y 9 (las acciones del
 * portero); su saque (tipo 1 con subtipos 9, 10 y 15 en los partidos vistos) o un toque de tipo 13 no son una atrapada, y decir "la recoge" tras
 * sacar era el fallo de la 0.13 (visto en un log: `[r2] tipo 1 jugador 1 ...` seguido de `raíz 29 (bits 0,48,61)`). Dos acciones seguidas del mismo
 * portero (la agarra y la vuelve a tocar) son una sola posesión: solo habla la primera. */
static int keeper_catch_starts(void) {
    const int p = ring_player(0), t = ring_type(0);
    if (p != 1 && p != 12) return 0;
    if (t != 7 && t != 9) return 0;
    if (ring_player(1) == p && (ring_type(1) == 7 || ring_type(1) == 9)) return 0;
    return 1;
}

/* El despeje (raíz 31) se juega 4 ticks después del golpeo. Si en ese tiempo un jugador del otro equipo ya ha tocado el balón (el despeje fue interceptado en el acto), la frase
 * "buen despeje", "se alejó el peligro" sonaría al tocar el rival (queja del usuario, 0.27): se descarta. */
static int rival_touched_since(const struct r2task *t) {
    const uint32_t want = (uint32_t)(t->group - 1);
    for (int i = 0; i < R2_RING_N; i++) {
        if (mem_r32(ent(i) + R2E_SERIAL) == want) return 0;
        const int p = ring_player(i);
        if (p != 0xFF && p >= 1 && p <= 22 && pteam(p) != pteam(t->k.player)) return 1;
    }
    return 0;
}

/* Raíz 57 (FUN_00343470, evento 19): un centro, detectado en el registro de toques (golpeo tipo 1 de subtipo 7 u 8). Bits que se calculan: 1 = otro centro del mismo equipo en menos de 7 s,
 * 3 = marca 1 del toque, 5 = subtipo 8, 7 = ni la marca ni a más de 2344 del eje, 14 y 15 = el pie (estado 0xD o 0xC), 17 = el balón a más de 5672 del eje (muy abierto).
 * Sin medir: 4, 8, 10 y 11 (ángulo del golpeo y lado). La posición es la del balón cuando corre el emisor. */
static void bits57(r2_req *q, const struct r2task *t) {
    float bz = 0.0f;
    ball_t b;
    if (g_ball(&b)) bz = b.z;
    const int f1 = t->k.flags & 1;
    req_init(q, 57, 3);
    req_bit(q, 1, !f1 && t->aux);
    req_bit(q, 3, f1);
    req_bit(q, 5, t->k.sub == 8);
    req_bit(q, 7, !f1 && fabsf(bz) < 2344.0f);
    req_bit(q, 14, t->k.state == 0xD);
    req_bit(q, 15, t->k.state == 0xC);
    req_bit(q, 17, fabsf(bz) > 5672.0f);
}

static int run_tasks(const r2_env *e, r2_req *out, int max) {
    int n = 0, w = 0;
    for (int i = 0; i < S.nq; i++) {
        struct r2task *t = &S.q[i];
        if (e->vblank < t->due) { S.q[w++] = *t; continue; }
        if (e->p1 != 1) continue;                                       /* el emisor no habla con el juego parado (FUN_0030F380) */
        /* Como en el PS2 (0.30): la tarea corre una vez a su hora (FUN_00349D90, 003499A0, 00319E80 y 00343470 acaban siempre con FUN_00338930). Si la voz no está
         * casi libre (FUN_00333030(24000), el bit 0 o 1 de su primer nodo), el árbol calla. Ya no se espera hasta R2_VOICE_GRACE. */
        if (n < max) {
            r2_req *q = &out[n++];
            if (t->root == 31 && rival_touched_since(t)) { n--; continue; }      /* el rival tocó el balón antes de que el emisor corriera: no se dice "buen despeje" */
            if (t->root == 29) bits29(q, t, e->voice_idle);
            else if (t->root == 30) bits30(q, t, e->voice_idle);
            else if (t->root == 57) bits57(q, t);
            else bits31(q, t, e->voice_idle);
            q->group = t->group;
        }
    }
    S.nq = w;
    return n;
}

/* Raíz 9 (FUN_0032B0E0): el bit 0 del guion español es "ni en el último tercio, ni en el área propia, ni en la zona honda de la propia mitad"
 * (FUN_00340880, FUN_00340590, FUN_003407B0). Esta última pide además que FUN_0030F720(portero rival) > 7680, que casi siempre se cumple; se aplica solo x < -7680. */
int r2_name_zone_ok(int player) {
    float x, z;
    npos(player, &x, &z);
    if (fabsf(x) > 13657.0f || fabsf(z) > 8921.0f) return 1;      /* fuera del campo: ninguna de las tres zonas */
    return !(x > 7680.0f) && !(x < -7680.0f) && !r2_geom_own_box(x, z);
}

/* ---- raíz 58 (evento 30): un centro que corta el defensa ---- */
static int root58_record(r2_req *q) {
    if (S.xw_armed) {                                                    /* FUN_00343AD0, con un toque nuevo */
        const int p = ring_player(0);
        const int bvar2 = pteam(p) != S.xw_team && pcat(p) == 1 && ring_type(0) == 5;
        S.xw_armed = 0;
        if (bvar2) {
            req_init(q, 58, 4);
            req_bit(q, 1, 1); req_bit(q, 7, 1);
            return 1;
        }
    }
    if (is_cross_kick(0)) {                                              /* FUN_00343C90: un centro arma el vigilante */
        S.xw_armed = 1;
        S.xw_team = pteam(ring_player(0));
        S.xw_flags = mem_r8(ent(0) + R2E_FLAGS);
    }
    return 0;
}
static int ball_pred(void) {                                             /* FUN_003112E0 */
    const uint32_t b = mem_r32(A_BALL_PTR);
    if (!b) return 0;
    return (int32_t)mem_r32(b + BALL_PRED_T0) > 0 && (int32_t)mem_r32(b + BALL_PRED_T1) < 0;
}

/* ---- raíces 27 y 28 (eventos 24 y 23, FUN_00343F30) ---- */
static int watch_27_28(r2_req *q) {
    const int h = mem_r8(A_LAST_TOUCH);
    if (!h || !live_ok()) { S.st27 = S.st28 = 0; return 0; }              /* FUN_00344250: se reinicia */
    const int k = opp_first(h);
    float hx, hz, kx, kz;
    npos(h, &hx, &hz);
    npos(k, &kx, &kz);
    kx = -kx; kz = -kz;
    const int ang = r2_angle_ok(hx, hz);
    /* FUN_0030F590 + FUN_0030EBB0: x del jugador que controla el lado del portero rival, en el sentido del que ataca */
    int hp = mem_r8(A_R2_HUMAN + (uint32_t)(mem_r8(pl(k) + PLAYER_SIDE)));
    hp = hp == 0xFF ? 1 : hp % 0x17;
    const float last = mem_rf(A_PLAYERS + (uint32_t)hp * PLAYER_SIZE + PLAYER_POS) * (float)pdir(h);
    if (!S.st27 && fabsf(hz - kz) < 1024.0f && ang && kx + 384.0f < hx && last < hx) {
        S.st27 = 1;
        req_init(q, 27, 7);
        return 1;
    }
    if (!S.st28 && hx < kx && hx > last + 512.0f && hx > 6681.0f && ang) {
        S.st28 = 1;
        req_init(q, 28, 7);
        return 1;
    }
    return 0;
}

/* ---- raíz 56 (evento 25, FUN_00344410): otra ocasión de centrar ---- */
static int count_box(int p, int *outnumber) {                            /* FUN_003442C0 */
    int own = 0, opp = 0;
    int a = own_first(p), b = opp_first(p);
    for (int i = 0; i < 11; i++, a++, b++) {
        float x, z;
        npos(a, &x, &z);
        if (r2_geom_box(x, z) && (p & 0xFF) != a) own++;
        npos(b, &x, &z);
        if (r2_geom_own_box(x, z)) opp++;
    }
    if (opp) opp--;
    *outnumber = opp < own;
    return own;
}
static void bits56(r2_req *q, const r2_env *e, int holder) {
    const int p = mem_r8(A_R2_CARRIER) ? mem_r8(A_R2_CARRIER) : holder;
    const int t = pteam(p);
    float x, z;
    npos(p, &x, &z);
    int g0 = 0, g1 = 0;
    const int d = goal_diff(t, &g0, &g1);
    const int scoreless = d != 0x7FFF && g0 == 0 && g1 == 0;
    const int inbox = r2_geom_box(x, z), wide = r2_geom_wide(x, z);
    int out = 0;
    const int n = count_box(p, &out);
    const uint32_t sheet = A_SHEETS + (uint32_t)pteam(p) * SHEET_TEAM_SIZE + (uint32_t)mem_r8(pl(p) + PLAYER_SLOT) * SHEET_SIZE;
    const int cross_recent = S.cross_at[t & 1] && e->vblank + 1 - S.cross_at[t & 1] < 7u * SEC;
    req_init(q, 56, 3);
    req_bit(q, 6, cross_recent);
    req_bit(q, 8, !inbox && r2_rating(mem_r8(sheet + SHEET_RATING) & 0x7F) > 0x5A);
    req_bit(q, 13, scoreless);
    req_bit(q, 15, d == -1 && !scoreless);
    req_bit(q, 16, d != 0x7FFF && d > 0 && !scoreless);
    /* bit 17 (0x11): tiempo restante 0 (FUN_0030E780), segunda parte (FUN_0030E830 == 1) y va perdiendo (estado < 13) */
    req_bit(q, 17, d != 0x7FFF && d < 0 && mem_r32(A_R2_ADV_TIMER) == 0 && mem_r8(A_R2_PERIOD) == 1);
    req_bit(q, 18, wide);
    req_bit(q, 19, z > 0.0f); req_bit(q, 20, z < 0.0f);
    req_bit(q, 27, n == 0);
    req_bit(q, 21, n == 1); req_bit(q, 22, n == 2); req_bit(q, 23, n == 3); req_bit(q, 24, n == 4); req_bit(q, 25, n == 5);
    req_bit(q, 26, n != 0 && out);
    req_bit(q, 28, !inbox && wide);
}
static int watch56(r2_req *q, const r2_env *e) {                         /* FUN_003448F0 / FUN_00344BA0 */
    const int h = mem_r8(A_LAST_TOUCH);
    float x = 0, z = 0;
    int cond = 0;
    if (h && e->p1 == 1 && ring_player(0) && !is_shot_kick(0)) {
        npos(h, &x, &z);
        cond = r2_geom_final_third(x, z) && r2_geom_wide(x, z);
    }
    if (!cond) { S.w_in = 0; return 0; }
    if (!S.w_in) {                                                       /* entra en la zona: reinicia los contadores */
        S.w_in = 1;
        S.w_c2c = S.w_c34 = 0;
        const int spawn = !S.w_enter || e->vblank + 1 - S.w_enter >= 5u * SEC;
        S.w_enter = e->vblank + 1;
        S.w_x = x; S.w_z = z;
        if (spawn) { bits56(q, e, h); return 1; }
        return 0;
    }
    int still = 0;
    if (fabsf(S.w_x - x) < 2048.0f && fabsf(S.w_z - z) < 2048.0f) { S.w_c2c++; still = 1; }
    else { S.w_c2c = 0; S.w_x = x; S.w_z = z; }
    unsigned period;
    int moving = mem_r32(pl(h) + PLAYER_CURV) != 0;
    if (!moving) { S.w_c34 = 0; period = 5u * SEC; }
    else { S.w_c34++; period = r2_geom_box(x, z) ? 2u * SEC : 4u * SEC; }
    if (S.w_c34 && ((still && S.w_c2c % (6u * SEC) == 0) || (moving && S.w_c34 % period == 0)) && live_ok()) {
        bits56(q, e, h);
        return 1;
    }
    return 0;
}

/* ---- raíces 25 y 26 (eventos 35 y 36, FUN_003201D0): saque de banda ---- */
static int anim_throw(int p) {                                           /* FUN_00310C80 */
    const uint32_t ptr = mem_r32(pl(p) + PLAYER_ANIMPTR);
    if (!ptr) return 0;
    const int a = (int16_t)mem_r16(ptr + 0x30u);
    return a == 0x5D0 || a == 0x5D1;
}
static int watch_throw(r2_req *q, const r2_env *e, int ended) {
    const int taker = mem_r8(A_R2_TAKER);
    if (!taker) return 0;
    const int is_throw = mem_r8(A_RESTART_TYPE) == 1;
    if (!ended) {
        if (!is_throw || e->p1 != 14) { return 0; }
        S.ti_active = 1;
        if (!S.ti_said35 && anim_throw(taker)) {
            S.ti_said35 = 1;
            req_init(q, 25, 3);
            const uint32_t sheet = A_SHEETS + (uint32_t)pteam(taker) * SHEET_TEAM_SIZE + (uint32_t)mem_r8(pl(taker) + PLAYER_SLOT) * SHEET_SIZE;
            /* FUN_003109c0 (bit 7 de la ficha +0xB4) y x del saque * sentido de ataque > 6732,5 */
            req_bit(q, 2, (mem_r8(sheet + SHEET_B4) & 0x80) && 6732.5f < mem_rf(A_R2_SPOT_X) * (float)pdir(taker));
            return 1;
        }
        return 0;
    }
    /* el balón vuelve a estar en juego: el saque se ha hecho */
    if (!(S.ti_active && is_throw)) return 0;
    S.ti_active = 0;
    const int ticks = mem_r8(A_R2_TICKS);
    float z = mem_rf(A_R2_SPOT_Z) * (float)pdir(taker);
    req_init(q, 26, 3);
    req_bit(q, 1, (int32_t)mem_r32(A_R2_RESTART_CTR) < ticks);
    req_bit(q, 2, mem_r8(pl(taker) + PLAYER_KICKTYPE) == 2);
    req_bit(q, 4, z > 0.0f); req_bit(q, 5, z < 0.0f);
    return 1;
}

/* ---- raíz 60 (evento 62, FUN_00345670): antes de un penalti ---- */
static int watch60(r2_req *q, const r2_env *e) {
    if (!(e->p1 == 14 && mem_r8(A_RESTART_TYPE) == 5)) { S.pen_done = 0; return 0; }
    if (S.prev_p1 != 14) S.pen_since = (int)e->vblank;
    if (S.pen_done || e->vblank - (unsigned)S.pen_since < 150u) return 0;
    const int taker = mem_r8(A_R2_TAKER);
    if (!taker) return 0;
    S.pen_done = 1;
    int g0 = 0, g1 = 0;
    const int d = goal_diff(pteam(taker), &g0, &g1);
    if (d == 0x7FFF) return 0;
    req_init(q, 60, 4);
    req_bit(q, 1, d == -1);
    /* bit 6: marcar la pondría por delante (código tras marcar >= 14: va empatado o ganando) y rec+0x35 == su equipo; FUN_00333CE0 pone rec+0x35 al
     * que marca cuando el gol deja el marcador empatado, así que es "empatado y el último gol lo marcó el equipo del que lanza" */
    req_bit(q, 6, d == 0 && !(g0 == 0 && g1 == 0) && S.last_scorer == pteam(taker));
    req_bit(q, 11, g0 == 0 && g1 == 0);
    req_bit(q, 16, d >= 1);
    return 1;
}

/* ---- ciclo ---- */
void r2_reset(void) { memset(&S, 0, sizeof S); S.last_scorer = -1; }
/* El guion habló. El PS2 no reinicia los vigilantes de las raíces 27, 28 y 56 por eso: FUN_00338940 y FUN_00338640 solo cierran o bloquean
 * (2 a 4 ticks) las tareas únicas 0x80000002, 0xB, 0xC, 0x10, 0x11, 0x12, 0x16, 0x1E y 0x62, ninguna de las cuales es un vigilante de R2. */
void r2_spoke(int root) { (void)root; }

static void track_scorer(void) {
    const int a = g_team_goals(0), b = g_team_goals(1);
    if (a < 0 || b < 0) return;
    if (S.goals_ok) {
        if (a > S.pg0) S.last_scorer = 0;
        else if (b > S.pg1) S.last_scorer = 1;
    }
    S.pg0 = a; S.pg1 = b; S.goals_ok = 1;
}

int r2_frame(const r2_env *e, r2_req *out, int max) {
    int n = 0;
    track_scorer();
    if (e->p0 != 4) return 0;
    const int prev_p1 = S.prev_p1;
    const uint32_t serial = (uint32_t)r2_ring_serial();
    if (!S.init) {                                  /* primer vblank del partido: lo que ya hay en el anillo no cuenta */
        S.init = 1;
        S.serial = serial;
        S.prev_p1 = e->p1;
        return 0;
    }
#define TRY(call) do { r2_req q_; if (n < max && (call)) out[n++] = q_; } while (0)
    /* toque nuevo en el anillo (FUN_0031B900) */
    int newrec = 0;
    if (serial != S.serial) {
        S.serial = serial;
        const int t = ring_type(0);
        if (g_trace)
            plog("[r2] v%u toque nuevo: tipo %d jugador %d estado %d marcas %02x s8 %d sub %d áng %u p1 %d | previo: tipo %d jugador %d s8 %d sub %d",
                 e->vblank, t, ring_player(0), ring_state(0), mem_r8(ent(0) + R2E_FLAGS), mem_r8(ent(0) + R2E_SUB8), ring_sub(0),
                 (unsigned)(uint16_t)mem_r16(ent(0) + R2E_ANGLE), e->p1, ring_type(1), ring_player(1), mem_r8(ent(1) + R2E_SUB8), ring_sub(1));
        const int dup = t == ring_type(1) && t == 4;
        if (t != 0 && t != 0x10 && !dup && e->p1 == 1) {
            newrec = 1;
            if (is_cross_kick(0)) S.cross_at[pteam(ring_player(0)) & 1] = e->vblank + 1;
            const int was_armed = S.xw_armed;
            if (is_cross_kick(0) && e->vblank > 0) {                          /* FUN_00343C90: un golpeo de tipo 1 y subtipo 7 u 8 lanza la raíz 57 5 ticks después */
                const int tm = pteam(ring_player(0)) & 1;
                const int again = S.cross_last[tm] && e->vblank + 1u - S.cross_last[tm] < 7u * 60u;
                S.cross_last[tm] = e->vblank + 1u;
                queue_task(57, e->vblank + 5u);
                S.q[S.nq - 1].aux = again;
            }
            if (ring_type(0) == 2) queue_task(31, e->vblank + 4u);               /* FUN_0031A310: un despeje; el emisor corre 4 ticks después */
            if (keeper_catch_starts()) queue_task(29, e->vblank + 5u);          /* FUN_0034A710: 5 ticks después de que el portero toque el balón */
            TRY(root58_record(&q_));
            if (!was_armed && S.xw_armed) S.xw_since = e->vblank;
            TRY(root22(&q_));
            if (root30_start()) queue_task(30, e->vblank + 1u);                  /* FUN_00349C70 crea la tarea FUN_003499A0; corre un tick (1 vblank a 60) después */
        }
    }
    if (e->p1 == 1) {
        /* FUN_00343AD0 sin toque nuevo: el centro llevaba "sin destinatario" y el balón sigue en el aire */
        if (!newrec && S.xw_armed && e->vblank > S.xw_since && (S.xw_flags & 4) && ball_pred() && n < max) {
            r2_req q_;
            req_init(&q_, 58, 4); req_bit(&q_, 8, 1);
            out[n++] = q_;
            S.xw_armed = 0;
        }
        TRY(watch_27_28(&q_));
        TRY(watch56(&q_, e));
    } else {
        S.w_in = 0; S.st27 = S.st28 = 0;
    }
    if (e->p1 == 14 && prev_p1 != 14) S.ti_said35 = 0;
    TRY(watch_throw(&q_, e, 0));
    if (e->p1 == 1 && prev_p1 == 14) TRY(watch_throw(&q_, e, 1));
    else if (e->p1 != 14 && e->p1 != 1) S.ti_active = 0;
    TRY(watch60(&q_, e));
#undef TRY
    n += run_tasks(e, out + n, max - n);
    S.prev_p1 = e->p1;
    return n;
}
