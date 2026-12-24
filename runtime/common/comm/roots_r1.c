/* Raíces del guion del PS2 que el agente R1 portó a la PSP. Ver roots_r1.h y docs/raices/R1.md (evidencia y confianza de cada condición).
 *
 * El PS2 decide estas líneas con "tareas" que miran su estado de juego y llaman al intérprete (FUN_00333440). Aquí se repite lo que
 * esas tareas miden con lo que la PSP deja en la RAM: posiciones de jugadores y balón, el último que tocó el balón, el código del
 * último golpe (balón +0x84), la fase del partido y la causa del silbato. */
#include "matchlog.h"
#include "roots_r1.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "pes6.h"
#include "roots_r2.h"
#include "roots_r4.h"
#include "roots_r5.h"

/* ---- geometría (en el marco del que ataca: x > 0 hacia la portería rival). Constantes de FUN_00340630 y vecinas, sacadas del PS2. ---- */
int r1_in_field(float x, float z) { return fabsf(x) <= 13657.0f && fabsf(z) <= 8921.0f; }
int r1_att_third(float x, float z) { return r1_in_field(x, z) && x > 7680.0f; }
int r1_in_box(float x, float z) { return x > 9241.0f && fabsf(z) < 5160.0f; }
int r1_wide(float x, float z) { return r1_in_field(x, z) && fabsf(z) >= 5160.0f; }
int r1_zone7(float z) {
    if (z < -5160.0f) return z < -8217.0f ? 1 : 2;
    if (z < -2344.0f) return 3;
    if (z < 2344.0f) return 4;
    if (z < 5160.0f) return 5;
    return z > 8217.0f ? 7 : 6;
}
int r1_role_class(int role) { return role == 0 ? 0 : role < 10 ? 1 : role < 0x1d ? 2 : 3; }

/* ---- estado de la PSP ---- */
static float pl_dir(int i) {
    const int d = (int16_t)mem_r16(g_chara(i) + R1_PLAYER_DIR);
    return d < 0 ? -1.0f : 1.0f;
}
static float pl_rx(int i) { return mem_rf(g_chara(i) + PLAYER_POS); }
static float pl_rz(int i) { return mem_rf(g_chara(i) + PLAYER_POS + 8u); }
static float pl_x(int i) { return pl_rx(i) * pl_dir(i); }          /* FUN_0030dc60 */
static float pl_z(int i) { return pl_rz(i) * pl_dir(i); }          /* FUN_0030dc00 */
static int pl_role(int i) { return mem_r8(g_chara(i) + R1_PLAYER_ROLE); }
static int same_team(int a, int b) { return a >= 1 && a <= 22 && b >= 1 && b <= 22 && g_chara_team(a) == g_chara_team(b); }  /* FUN_00341480 */

/* La línea de fuera de juego del rival de `p`, en el marco de `p` (FUN_0030EBB0(DAT_00591EE0[lado ^ 1], p, 1), FUN_00328E00). */
static float rival_line(int p) {
    const int side = mem_r8(g_chara(p) + R1_PLAYER_SIDE) & 1;
    return mem_rf(A_R1_OFFSIDE_LINE + 4u * (uint32_t)(side ^ 1)) * pl_dir(p);
}

/* ---- el anillo de toques (el mismo que lee roots_r2.c; FUN_0031B900 lo recorre y lanza una tarea por cada toque nuevo) ---- */
static uint32_t rent(int k) { return R2_RING + (uint32_t)k * R2_ENTRY_SIZE; }
static int ring_type(int k) { return (int)mem_r32(rent(k) + R2E_TYPE); }
static int ring_player(int k) { return mem_r8(rent(k) + R2E_PLAYER); }
static int ring_sub(int k) { return mem_r8(rent(k) + R2E_SUB); }                  /* el "tipo de golpe" (+0x95 del registro del PS2) */
static int ring_flags(int k) { return mem_r8(rent(k) + R2E_FLAGS); }
static int ring_angle(int k) { return mem_r16(rent(k) + 0x2Au); }                  /* ángulo del pase (+0x9A del registro), FUN_0032A340 */
static int ring_state(int k) { return mem_r8(rent(k) + R2E_STATE); }
static int ring_target(int k) { return mem_r8(rent(k) + R2E_SUB8); }              /* en un golpeo, el jugador al que va el pase (+0x94 del registro; medido, implementables.md) */
static uint32_t ring_dist2(int k) { return mem_r32(rent(k) + 0x2Cu); }             /* distancia² del golpeo (+0x9C del registro): < 0x2710000 = corto */
static int ring_quiet(int k) { return (mem_r8(rent(k) + 0x30u) & 0xF) == 3; }       /* +0xA0 & 0xF == 3: FUN_0032E2B0 no crea las raíces 7 ni 8 */
static int angle_sector(int a) {                                                   /* FUN_0032A340 */
    const unsigned u = (unsigned)a & 0xFFFFu;
    if (u < 0x1800 || u > 0xE800) return 0;
    return u < 0x3000 ? 1 : u < 0x6000 ? 2 : u < 0xA000 ? 3 : u < 0xD000 ? 4 : 5;
}
static int is_kick(int k, int sub) { return ring_type(k) == 1 && ring_sub(k) == sub; }   /* FUN_00341390 (sub 4), FUN_00341220 (sub 5) */

/* ---- el estado del módulo ---- */
#define SEC 60u
static struct {
    unsigned mask;
    int init;
    uint8_t holder;                       /* último que tocó el balón (A_LAST_TOUCH), para la raíz 12 */
    int ring_init;
    uint32_t serial;                      /* último contador del anillo */
    unsigned ring_at;                     /* vblank del último toque nuevo */
    int r12_armed; unsigned r12_t;        /* raíz 12: FUN_00343150 (desarmada) y FUN_003432f0 (armada) */
    int r21_on;                           /* raíz 21: la tarea 0x80000043 espera sin plazo a que el último que tocó el balón llegue al último tercio */
    int r15_on;                           /* raíz 15: un pase hacia delante armó FUN_00351C10; habla el siguiente toque si es una recepción */
    unsigned last_now;                    /* último vblank visto por r1_frame */
    int clock; unsigned r16_said, r16_due; /* raíz 16: estado +4 del vigilante (última vez que habló) y tarea 0x80000009 pendiente */
    int clr_on, clr_ring; unsigned clr_at;  /* raíz 14: hubo un despeje (clr_ring: lo vio el anillo, tipo 2) y se espera al siguiente toque */
    uint8_t p1;
    int i_on, i_p; unsigned i_at;         /* raíz 17: FUN_0032C330 espera */
    int w_on, w_wait, w_who, w_long; unsigned w_at; float w_x, w_z;   /* raíz 19: FUN_00329710 -> FUN_00329560 */
    int ev_icpt, ev_tackle, tk_class, tk_long;
    int ev_name, name_switch, ev_shot, ev_wood, after_shot;
    float wood_z;
    int rec_type, rec_player, rec_kind; float rec_x, rec_z; int rec_prev;   /* FUN_0031B900: copia del toque 0 (y el jugador del 1) */
    int t23_on, t23_tk, t23_prev, t23_stop; unsigned t23_t38; int t72_said; int t71_said, t71_stop; unsigned t71_n;                          /* raíz 23: FUN_00319BD0 vigilando la entrada */
    unsigned icpt_said, shot_said;        /* vblank + 1 de la última línea de la raíz 17 y de la 33 */
    int run, last_from;                   /* FUN_0032E2B0: pases seguidos (+0x38 del registro) y quién golpeó el último */
} S;

void r1_reset(void) {
    const unsigned m = S.init ? S.mask : R1_ROOT_ALL;
    memset(&S, 0, sizeof S);
    S.mask = m;
    S.init = 1;
}
void r1_set_mask(unsigned mask) { if (!S.init) r1_reset(); S.mask = mask; }

/* Las dos consultas de game.ovl de la raíz 23 son funciones del propio juego: se llaman, no se reescriben (game.c). */
static r1_tackle_ok_fn s_tackle_ok;
static r1_tackle_result_fn s_tackle_result;
void r1_set_tackle_queries(r1_tackle_ok_fn ok, r1_tackle_result_fn result) { s_tackle_ok = ok; s_tackle_result = result; }
void r1_note_interception_said(void) { if (!S.init) r1_reset(); S.icpt_said = S.last_now + 1u; }
void r1_note_shot_said(void) { if (!S.init) r1_reset(); S.shot_said = S.last_now + 1u; }

/* ---- raíz 5 (FUN_0031E8A0, evento 173): charla antes del saque ---- */
void r1_prematch(const r1_host_t *h, int second_half) {
    if (!S.init) r1_reset();
    if (!(S.mask & R1_ROOT_5) || !h) return;
    p2_ctx c;
    h->begin(&c);
    /* 4 = primera parte (FUN_0030E830 == 0), 91 = segunda (== 1). El resto de bits de FUN_0031DB80 y FUN_0031D820 viene del registro de
     * la competición o de sistemas que cambian de un partido al siguiente; sin historial el guion cae en la frase general. */
    p2_ctx_set(&c, second_half ? 91 : 4, 1);
    h->say(5, &c, 5);
}

/* ---- raíz 14 (FUN_00351990, evento 38): "recogió el despeje" ---- */
void r1_clearance(void) {
    if (!S.init) r1_reset();
    S.clr_on = 1; S.clr_ring = 0;
    S.clr_at = S.last_now;
}
/* FUN_00351990 (la lanza FUN_0031A310 -> FUN_00351E00 con cada toque de tipo 2, el despeje) mira el primer toque nuevo y acaba (con o sin voz):
 * habla si ese toque es una recepción (tipos 4, 5 o 0xF) del jugador que lo coge, en el campo y más allá de 7961 en su propio marco (bit 0 del
 * español, FUN_00340630 y x > 7961). Se arma con el anillo (tipo 2) o, como antes, con el despeje que detecta el director (r1_clearance). */
static void root14(const r1_host_t *h, unsigned now, int who, int type) {
    if (!S.clr_on) return;
    S.clr_on = 0;
    if (!(S.mask & R1_ROOT_14) || (!S.clr_ring && now - S.clr_at > 6u * SEC)) return;   /* el plazo de 6 s solo vale para el despeje del director: el PS2 espera sin plazo */
    if (!(type == 4 || type == 5 || type == 0xF)) return;
    const float x = pl_x(who), z = pl_z(who);
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, r1_in_field(x, z) && x > 7961.0f);
    h->say(14, &c, 3);
}

/* ---- raíz 12 (FUN_003432F0 / FUN_00343150, evento 26): "Buen control del balón" ---- */
static void root12(const r1_host_t *h, unsigned now, int live) {
    if (!(S.mask & R1_ROOT_12)) return;
    if (!live) { return; }
    const int hd = S.holder;
    /* FUN_00341090 sobre el toque del anterior jugador distinto (FUN_0030FE30(1)): si fue un tiro, el que tiene el balón no cuenta como "dentro" */
    const int prev_shot = r2_prev_distinct_is_shot();
    const int hold_in = hd && !prev_shot && pl_x(hd) > 9241.0f && fabsf(pl_z(hd)) < 4648.0f;
    ball_t b;
    const int ball_in = g_ball(&b) && b.x > 9241.0f && fabsf(b.z) < 4648.0f;      /* ojo: sin normalizar, solo la portería de +x */
    if (!S.r12_armed) {
        if (!hold_in && !ball_in) { S.r12_armed = 1; S.r12_t = now; }
        return;
    }
    if (!hold_in) return;
    S.r12_armed = 0;
    if (now - S.r12_t < 5u * SEC) return;                                        /* FUN_00340c80(5.0): 5 s */
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, 1);
    h->say(12, &c, 2);
}

/* ---- raíz 11 (FUN_0032C1D0 -> FUN_0032A4A0, evento 5): golpe de tipo 3 de `p`, con el toque anterior de un compañero ---- */
static void root11(const r1_host_t *h, int p) {
    const float x = pl_x(p), z = pl_z(p);
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, r1_att_third(x, z));      /* FUN_00341910(1,5,10) vale 0 en español: queda FUN_00340880 */
    p2_ctx_set(&c, 2, x > 7449.0f);
    p2_ctx_set(&c, 3, x < 7449.0f);
    h->say(11, &c, 3);
}

/* ---- raíz 10 (FUN_00329710 -> FUN_00328E00, evento 9): golpe de tipo 4 de `p`, con el toque anterior de un compañero ---- */
static int root10(const r1_host_t *h, int p, int *beyond_out) {
    const float x = pl_x(p), z = pl_z(p);
    const int zone = r1_zone7(z);
    const int beyond = rival_line(p) < x + 512.0f;                               /* bit 6, FUN_00328E00: línea rival < x + 512 */
    const int wide = zone < 3 || zone > 5;
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, !(ring_type(0) == 1 && (ring_sub(0) == 7 || ring_sub(0) == 8)));   /* FUN_00340F30: no es un centro */
    p2_ctx_set(&c, 1, r1_role_class(pl_role(p)) == 1);
    p2_ctx_set(&c, 6, beyond);
    p2_ctx_set(&c, 7, zone == 4);
    p2_ctx_set(&c, 8, wide);
    p2_ctx_set(&c, 9, zone > 5);
    p2_ctx_set(&c, 10, zone == 7);
    p2_ctx_set(&c, 16, zone < 3);
    p2_ctx_set(&c, 17, zone == 1);
    p2_ctx_set(&c, 23, zone != 4);
    p2_ctx_set(&c, 25, !beyond);
    p2_ctx_set(&c, 26, zone == 4);
    p2_ctx_set(&c, 28, zone > 5);
    p2_ctx_set(&c, 29, zone < 3);
    p2_ctx_set(&c, 30, beyond && !r1_in_box(x, z));
    p2_ctx_set(&c, 31, ring_type(1) == 1 && ring_sub(1) == 4 && !(ring_flags(1) & 1));   /* FUN_003411D0 sobre el toque anterior */
    *beyond_out = beyond;
    return h->say(10, &c, 3);
}

/* ---- raíz 15 (FUN_00350DF0, evento 42): 3 ticks después de un pase hacia delante; habla si el toque nuevo es una recepción (tipo 4 o 5, de
 * cualquier equipo) ---- */
static void root15(const r1_host_t *h, int who) {
    const float x = pl_x(who), z = pl_z(who);
    const int q = mem_r8(A_R1_SECOND_CARRIER);
    const int opposite = q >= 1 && q <= 22 && pl_z(q) * z < 0.0f;               /* fStack_10 * fStack_8 < 0, con FUN_0030E540(1) */
    p2_ctx c;
    h->begin(&c);
    /* bit 0 (español): último tercio sin el área, más "a más de 1792 del balón" (FUN_00310BA0, no decodificable: se da por cierto) y la voz
     * casi libre (FUN_00333030(12000)) */
    p2_ctx_set(&c, 0, r1_att_third(x, z) && !r1_in_box(x, z) && h->voice_idle());
    p2_ctx_set(&c, 1, fabsf(z) < 2344.0f);
    p2_ctx_set(&c, 2, r1_wide(x, z) && opposite);
    p2_ctx_set(&c, 3, r1_wide(x, z) && z > 2344.0f);
    p2_ctx_set(&c, 4, r1_wide(x, z) && z < -2344.0f);
    h->say(15, &c, 3);
}

/* ---- raíz 8 (FUN_00329170, evento 8): el pase largo en profundidad (golpeo de subtipo 4). En español es la única que la lanza: FUN_0032B430 (evento 3)
 * solo la crea FUN_0032C5C0 en los demás idiomas. Ver docs/raices/implementables.md. ---- */
static void root8(const r1_host_t *h, int p) {
    const int sec = angle_sector(ring_angle(0)), lane = r1_zone7(pl_z(p));
    const float d = pl_dir(p);
    const float tx = (float)(int32_t)mem_r32(A_R1_BALL_TARGET) * d, tz = (float)(int32_t)mem_r32(A_R1_BALL_TARGET + 4u) * d;   /* FUN_0030EBB0(..., p, 1) */
    const float line = rival_line(p);
    /* bit 2: el balón cae más allá de la línea rival y esta pasa de 3840. Si cae en el último tercio, el PS2 decide con FUN_00310B60(receptor, 0, 0x1000, 0x310000)
     * (salta a game.ovl FUN_00952420, gemela PSP FUN_08D70DC8, sin portar): se da por apagado. */
    const int beyond = r1_att_third(tx, tz) ? 0 : line < tx && line > 3840.0f;
    const int fl = ring_flags(0);
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, !ring_quiet(0));
    p2_ctx_set(&c, 1, fl & 1);
    p2_ctx_set(&c, 2, beyond);
    p2_ctx_set(&c, 4, sec == 0);
    p2_ctx_set(&c, 5, sec == 5 && lane > 3);
    p2_ctx_set(&c, 6, sec == 1 && lane < 5);
    p2_ctx_set(&c, 9, (fl & 2) || (fl & 4));
    h->say(8, &c, 3);
}

/* ---- raíz 7 (FUN_0032BA00, evento 2): un pase corriente, al golpear. El receptor es el jugador al que va el pase (+0x94). ---- */
static void root7(const r1_host_t *h, int p, int run) {
    const int q = ring_target(0);
    const int qok = q >= 1 && q <= 22;
    const float x = pl_x(p), z = pl_z(p);
    const float qx = qok ? pl_x(q) : 0.0f, qz = qok ? pl_z(q) : 0.0f;    /* FUN_0030DCC0 del receptor (marco del receptor) */
    const int sec = angle_sector(ring_angle(0));
    const int keeper_q = q == 1 || q == 12;                              /* FUN_0030E690 */
    /* la puerta (uVar13): ni en el último tercio, ni en la zona honda propia salvo hacia el portero, ni en el área propia */
    const int deep = r1_in_field(x, z) && x < -7680.0f;                  /* FUN_003407B0 (sin el x > 7680 del portero rival, que casi siempre se cumple) */
    const int gate = !r1_att_third(x, z) && (!deep || keeper_q) && !(x < -9241.0f && fabsf(z) < 5160.0f);
    const int st = ring_state(0), sub = ring_sub(0), shortp = ring_dist2(0) < 0x2710000u;
    const int head = st == 0x10;
    int wide = 0;                                                        /* bits 5 y 11: de la banda a la contraria */
    if (qok && pl_z(q) >= 4364.5f) wide = (sec == 4 && z < -5848.43f) || (sec == 2 && z > 5848.43f);
    int sw = 0;                                                          /* bit 20: cambio de juego, de una banda a la otra */
    if (qok && z * qz < 0.0f) sw = (fabsf(z) <= 5160.0f || fabsf(qz) <= 5160.0f) ? fabsf(z - qz) > 9472.0f : 1;
    const int toward = qok && r1_wide(qx, qz);                           /* FUN_00340BF0 sobre el receptor */
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, !ring_quiet(0));
    p2_ctx_set(&c, 1, gate && keeper_q);
    p2_ctx_set(&c, 2, gate && run == 2);
    p2_ctx_set(&c, 3, gate && run == 1 && head);
    p2_ctx_set(&c, 4, gate && run == 1 && sec == 3);
    p2_ctx_set(&c, 5, gate && wide);
    p2_ctx_set(&c, 6, gate && !head && mem_r32(rent(0) + 0x20u) == 1 && (sub == 1 || sub == 2 || sub == 4 || sub == 5));
    p2_ctx_set(&c, 8, gate && sec == 3);
    /* bit 7 (atrás, por delante del último defensor y con FUN_00340680 casos 3 y 4, tabla 0x3E6050 sin leer): sin portar */
    p2_ctx_set(&c, 17, gate && shortp);
    p2_ctx_set(&c, 10, gate && shortp && head);
    p2_ctx_set(&c, 11, gate && shortp && wide);
    p2_ctx_set(&c, 13, gate && shortp && (sec == 4 || sec == 5));
    p2_ctx_set(&c, 12, gate && shortp && (sec == 4 || sec == 5) && z > 5160.0f);
    p2_ctx_set(&c, 15, gate && shortp && (sec == 1 || sec == 2));
    p2_ctx_set(&c, 14, gate && shortp && (sec == 1 || sec == 2) && z < -5160.0f);
    p2_ctx_set(&c, 16, gate && shortp && sec == 0);
    p2_ctx_set(&c, 18, gate && !shortp);
    p2_ctx_set(&c, 19, gate && sec == 0);
    p2_ctx_set(&c, 20, gate && sw);
    p2_ctx_set(&c, 21, gate && toward && (sec == 4 || sec == 5));
    p2_ctx_set(&c, 22, gate && toward && (sec == 1 || sec == 2));
    h->say(7, &c, 1);
}

/* ---- raíz 32 (FUN_00329B00 -> FUN_00329940, evento 7): un toque con el jugador en estado 0x10 (de cabeza) que no es un tiro (tipo 3) ---- */
static void root32(const r1_host_t *h, int p) {
    const float x = pl_x(p), z = pl_z(p);
    const int deep = r1_in_field(x, z) && x < -7680.0f;
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, !(x < -9241.0f && fabsf(z) < 5160.0f) && !r1_att_third(x, z) && !deep);   /* ni área propia, ni último tercio, ni zona honda */
    p2_ctx_set(&c, 1, ring_state(1) == 0x10);                            /* el toque anterior también de cabeza ("otro cabezazo") */
    /* bit 2 (FUN_0030E5C0 / FUN_0030E4E0: una clase 5, 9 o 10 sin identificar): apagado */
    h->say(32, &c, 3);
}

/* FUN_08DAE1B0 con su último argumento a 1: rivales cerca (+0x158) y dentro del ángulo. */
static int rivals_in_cone(int p, uint16_t angle, uint32_t half, uint32_t limit) {
    const uint32_t rec = g_chara(p);
    int q = mem_r8(rec) < 12 ? 12 : 1, n = 0;                                    /* FUN_08F15FB8 */
    for (int k = 0; k < 11; k++, q++) {
        const uint32_t o = g_chara(q);
        if (!mem_r8(mem_r32(o + 4u) + 0x2Cu) || q == p) continue;
        const uint32_t idx = mem_r8(o), d = mem_r32(rec + 0x158u + idx * 4u);
        const uint32_t extra = d < 0x100000u ? 0x500u : d < 0x400000u ? 0x300u : 0u;
        if (d >= limit) continue;
        uint16_t diff = (uint16_t)(mem_r16(rec + 0x128u + idx * 2u) - angle);    /* FUN_08DCF7C8 */
        if (diff > 0x8000u) diff = (uint16_t)-diff;
        if (diff < half + extra) n++;
    }
    return n;
}
/* ---- raíz 17 (FUN_0032C1D0 / FUN_0032C5C0 -> FUN_0032C330 -> FUN_0032A050): el toque siguiente a un pase es un corte (tipo 10) del rival ---- */
static void icpt_record(unsigned now, int t, int p) {
    if (ring_type(1) != 1 || p < 1 || p > 22) return;
    const int prev = ring_player(1), sub = ring_sub(1);
    if (t != 10 && prev >= 1 && prev <= 22 && !same_team(p, prev)) return;
    if (prev < 1 || prev > 22) return;
    if (same_team(p, prev)) {                                                   /* raíz 9 (FUN_0032C5C0, español: FUN_0032B0E0) */
        const int cur = ring_sub(0);
        if (sub != 3 && sub != 4 && sub != 7 && sub != 8 && cur != 0x0E && cur != 9 && cur != 0x0C) {
            const float a = pl_z(p), b = pl_z(prev);                             /* FUN_0032B0E0, bit 17: cambio de banda */
            S.ev_name = p;
            S.name_switch = a * b < 0.0f && ((fabsf(a) > 5160.0f && fabsf(b) > 5160.0f) || fabsf(a - b) > 9472.0f);
        }
        return;
    }
    if (sub == 4 || sub == 7 || sub == 8) return;                               /* esos golpeos no crean el vigilante */
    if (sub != 3 && ((sub >= 9 && sub <= 12) || sub == 14 || sub == 15)) return;
    S.i_on = 1; S.i_p = p; S.i_at = now;
}
/* Tiro (FUN_00337FF0 con FUN_00337DA0: toque nuevo de tipo 3; los casos 6 y 10 necesitan la trayectoria calculada y no se portan) y
 * madera (FUN_00337480: el toque siguiente al tiro es de tipo 0xB con +0x24 = 1 o 2). */
static void shot_record(int t, int p) {
    if (S.after_shot && t == 0x0B && (ring_target(0) == 1 || ring_target(0) == 2)) { S.ev_wood = 1; const uint32_t u = mem_r32(rent(0) + 0x18u); memcpy(&S.wood_z, &u, 4); }   /* FUN_00336E10: +0x88 del registro */
    S.after_shot = t == 3;
    S.ev_shot = t == 3 && p >= 1 && p <= 22 ? p : -1;
}
int r1_take_shot(void) { const int p = S.ev_shot; S.ev_shot = 0; return p; }
int r1_take_wood(float *z) { const int w = S.ev_wood; S.ev_wood = 0; if (w) *z = S.wood_z; return w; }
int r1_reception_switch(void) { return S.name_switch; }
int r1_take_reception(void) { const int p = S.ev_name; S.ev_name = 0; return p; }
/* FUN_00AA3540 = FUN_08EBDD40 (PSP): distancia² al rival marcado como más cercano (0x08A2F64F, o el segundo si aquel está en estado 0x10). */
static float nearest_rival_d2(int p) {
    const uint32_t rec = g_chara(p);
    const unsigned side = mem_r8(rec + R1_PLAYER_SIDE) ^ 1u, k = side * 2u;
    const unsigned first = mem_r8(A_R1_NEAREST + k);
    if (mem_r8(A_R1_MODE) == 5 && (first == 0 || first >= 0x17)) return (float)0x57E40000;
    unsigned q = first == 0xFF ? 1 : first % 0x17;
    if (mem_r8(g_chara((int)q) + 0x16u) == 0x10) { const unsigned b = mem_r8(A_R1_NEAREST + k + 1u); q = b == 0xFF ? 1 : b % 0x17; }
    return (float)(int32_t)mem_r32(rec + 0x158u + (uint32_t)mem_r8(g_chara((int)q)) * 4u);
}
static void icpt_tick(unsigned now) {
    if (!S.i_on) return;
    const uint32_t rec = g_chara(S.i_p);
    if (nearest_rival_d2(S.i_p) > 1.6384e6f) {
        const uint16_t angle = (uint16_t)(mem_r16(rec + 0x28u) + mem_r16(rec + 0x2Au));      /* FUN_0030FAC0(p, 1) */
        if (rivals_in_cone(S.i_p, angle, 0x2000, 0x190000) == 0) { S.i_on = 0; S.ev_icpt = S.i_p; return; }
    }
    if (now - S.i_at > 90u) S.i_on = 0;                                          /* FUN_00340C80(1.5) */
}

/* ---- raíz 19 (FUN_00329710 -> FUN_00329560 -> FUN_00329420): tras un pase largo (subtipo 4) el balón lo toca el rival ---- */
static void tackle_record(unsigned now, int t, int p) {
    if (S.w_wait) {                                                              /* primer toque tras el golpeo */
        S.w_wait = 0;
        const int prev = ring_player(1);
        if (p >= 1 && p <= 22 && prev >= 1 && prev <= 22 && !same_team(p, prev)) {
            S.w_on = 1; S.w_who = prev; S.w_at = now; S.w_x = pl_x(prev); S.w_z = pl_z(prev);
            S.w_long = !(ring_flags(1) & 1) && ring_type(1) == 1 && ring_sub(1) == 4;    /* FUN_003411D0 */
        }
    } else if (S.w_on == 1) S.w_on = 2;                                          /* FUN_00329560: hubo otro toque */
    if (t == 1 && ring_sub(0) == 4 && p >= 1 && p <= 22) S.w_wait = 1;
}
static void tackle_tick(unsigned now, int live) {
    if (!live) { S.w_wait = S.w_on = 0; return; }                                /* banderas 4, 5 y 6: saque */
    if (!S.w_on || mem_r8(A_R1_591F14)) { if (S.w_on) S.w_on = 0; return; }
    const float dx = S.w_x - pl_x(S.w_who), dz = S.w_z - pl_z(S.w_who);
    if (dx * dx + dz * dz >= 2359296.0f) { S.w_on = 0; return; }
    const unsigned el = now - S.w_at;
    const int touched = S.w_on == 2;
    if (!touched && el <= 2u * SEC) return;
    const int sub = ring_sub(0);
    int cls = 0;
    if (touched && ring_type(0) == 1 && !(sub >= 6 && sub <= 15) && el < SEC / 2) cls = 2;     /* FUN_003413D0 en menos de 0,5 s */
    if (el > 2u * SEC) cls = 1;
    S.w_on = 0; S.ev_tackle = 1; S.tk_class = cls; S.tk_long = S.w_long;
}
int r1_take_interception(void) { const int p = S.ev_icpt; S.ev_icpt = 0; return p; }
int r1_take_tackle(int *bits, int max) {                                         /* FUN_00329420 */
    if (!S.ev_tackle) return -1;
    S.ev_tackle = 0;
    const int c = S.tk_class, two = c == 2, one = c == 1;
    const int on[7] = { 0, two || one, two, one, S.tk_long && (two || one), two, one };
    int n = 0;
    for (int i = 1; i < 7 && n < max; i++) if (on[i]) bits[n++] = i;
    return n;
}

/* ---- raíz 23, la entrada (FUN_00319D50 -> FUN_00319BD0 -> FUN_003198C0, evento 12) ----
 * 319D50: el toque nuevo es una entrada (tipo 10, +0x24 entre 1 y 3) y FUN_00992220 (PSP 0x08DAFC60) la acepta. 319BD0: cada tick pregunta a
 * FUN_00991F40 (PSP 0x08DAF978) cómo acabó; con 1, 2 o 0xFF acaba, y habla 3198C0 salvo que viva la tarea de la raíz 19, que la 17 haya
 * hablado hace menos de 30 ticks (rec+0x14) o un tiro comentado la tenga bloqueada (FUN_00338640(0x80000004, 4)). */
#define A23_SIDE_X   0x08A2F680u      /* float[2], PS2 DAT_00591E80 (FUN_0030F720) */
#define A23_HOLD_FL  0x08A2F64Cu      /* u8, PS2 DAT_00591E4C (FUN_0030F240) */
#define A23_TPS      0x08A2F3F0u      /* u8 ticks por segundo, PS2 DAT_00591BE4 */
static int r23_index(int p) { return p == 0xFF ? 1 : p % 23; }
static void root23_record(int p) {                                               /* FUN_00319D50 */
    if (S.t23_on || !s_tackle_ok || !s_tackle_result) return;
    if (!S.rec_player || S.rec_type != 10 || S.rec_kind < 1 || S.rec_kind > 3) return;
    if (!s_tackle_ok(g_chara(r23_index(p)))) return;
    S.t23_on = 1; S.t23_stop = 0; S.t23_tk = p; S.t23_prev = S.rec_prev; S.t23_t38 = 0;
}
static void root23_say(const r1_host_t *h, unsigned now) {                       /* FUN_003198C0 */
    const int prev = r23_index(S.t23_prev), tk = r23_index(S.t23_tk), e0 = r23_index(S.rec_player);
    const float dir = (float)(int16_t)mem_r16(g_chara(prev) + R1_PLAYER_DIR);
    const float x = S.rec_x, z = S.rec_z * dir;
    const int ahead = dir < 1.0f ? x < -4488.3335f : x > 4488.3335f;
    const int behind = dir < 1.0f ? x > 4488.3335f : x < -4488.3335f;
    const int tps = mem_r8(A23_TPS);
    const int recent = S.t23_t38 && now - (S.t23_t38 - 1u) < (unsigned)(tps * 2);
    int own_deep = 0;                                                            /* FUN_003407B0 */
    if (fabsf(x) <= 13657.0f && fabsf(z) <= 8921.0f && x < -7680.0f) {
        const int rep = S.t23_prev == 0xFF ? 1 : S.t23_prev < 12 ? 12 : 1;       /* FUN_0030E750 */
        const uint32_t r = g_chara(rep);
        const float v = mem_rf(A23_SIDE_X + 4u * (mem_r8(r + R1_PLAYER_SIDE) & 1u)) * (float)(int16_t)mem_r16(r + R1_PLAYER_DIR);
        own_deep = v > 7680.0f;
    }
    const int poss = mem_r8(A23_HOLD_FL) != 0 || S.rec_type == 1;
    const int team_e0 = g_chara_team(e0), same = team_e0 == g_chara_team(tk);
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, poss && team_e0 == g_chara_team(prev));
    p2_ctx_set(&c, 1, !same);
    p2_ctx_set(&c, 2, ahead);
    p2_ctx_set(&c, 4, poss && same);
    p2_ctx_set(&c, 5, recent);
    p2_ctx_set(&c, 6, own_deep);
    p2_ctx_set(&c, 8, same);
    p2_ctx_set(&c, 9, behind);
    p2_ctx_set(&c, 10, ahead);
    h->say(23, &c, 3);
}
static int clock_ok(void);
static void root23_tick(const r1_host_t *h, unsigned now) {                      /* FUN_00319BD0 */
    if (g_phase(0) != 4) { S.t23_on = 0; return; }
    if (!S.t23_on) return;
    /* Con el reloj parado (FUN_0030DBA0 == 0) el gestor crea FUN_0031BB70 con retraso de 3 pasadas (FUN_00338720(.., 2)), que borra las tareas de
     * prioridad >= 4 (FUN_003387E0). La vigilancia aún corre en la pasada que la borra: 3 ticks con el reloj parado, contando el primero. */
    if (!g_goal_flag() && clock_ok()) S.t23_stop = 0;
    else if (++S.t23_stop > 3) { S.t23_on = 0; return; }
    if (mem_r8(g_chara(r23_index(S.t23_prev)) + PLAYER_STATE) == 0x14) S.t23_t38 = now + 1u;
    const int r = s_tackle_result(g_chara(r23_index(S.t23_tk)));
    if (r != 0xFF && r != 1 && r != 2) return;
    S.t23_on = 0;
    if (S.w_on) return;                                                          /* FUN_003384E0(0xC, FUN_00329560) */
    if (S.icpt_said && now - (S.icpt_said - 1u) < 30u) return;
    if (S.shot_said && now - (S.shot_said - 1u) <= 4u) return;
    root23_say(h, now);
}

/* ---- raíz 72: cambio de jugadores ----
 * FUN_00354820 espera la escena del cambio (fase 1 = 12 y subestado 15) con su indicador, FUN_00353BD0 habla una vez y FUN_00352430 espera a que la escena
 * acabe. Portados cantidad, lesión, tarjetas, retiro, fichaje nuevo, cansancio (bit 0x68), rendimiento del que sale (bit 0x70) y marcador.
 * Sin portar: los toques (bit 0x77, umbral DAT_00591BD0 sin resolver) y el resultado global de una eliminatoria a doble partido empatada. */
static int guest_ptr(uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }
/* FUN_00292ED0: 0 portero, 1 defensa, 2 medio, 3 delantero. */
static int r72_line(int pos) { return pos == 0 ? 0 : pos < 5 ? 1 : pos < 10 ? 2 : 3; }
/* Bits 0x68 a 0x6C (FUN_00353090): quien cambia es el contrario del lado de FUN_003414D0(2) (lo fijan los mandos; si no, al azar) y el motivo de
 * la tanda (FUN_00C17D30) es 1 a 3. La tabla PS2 0x3B7AA0 convierte los motivos 1, 2 y 3 en 0x6C, 0x6A y 0x6B; 0x69 no sale nunca. */
static void r72_tired_bits(p2_ctx *c, int t) {
    const int b = r4_pick_side(2, rand);                              /* mandos 2: 1; 1: 0; si no, al azar */
    const int other = b ^ 1;
    const unsigned n = mem_r16(A_R72_CHANGE_N + (uint32_t)other * 2u);
    const int why = n < 16u ? mem_r8(A_R72_RECORDS + n * 8u + (uint32_t)other * 0x8Bu + 4u) : 0;
    p2_ctx_set(c, 0x68, b == (t ^ 1));
    p2_ctx_set(c, 0x6A, why == 2);
    p2_ctx_set(c, 0x6B, why == 3);
    p2_ctx_set(c, 0x6C, why == 1);
}
/* Rendimiento del que sale (FUN_003534A0) y sus bits 0x70 a 0x95 (FUN_003524C0). El de "toques" (0x77) no se porta: en portero y defensas su
 * umbral es 0; en medios y delanteros es DAT_00591BD0, sin resolver. */
static void r72_perf_bits(p2_ctx *c, int t, int out, int yellow, int role) {
    const unsigned slot = mem_r8(ML_LINEUP + (uint32_t)t * 0x20u + (uint32_t)out);           /* FUN_00C17E10 */
    const uint32_t stats = mem_r32(A_TEAM_STATS_PTR);
    if (slot == 0xFFu || !guest_ptr(stats)) return;
    const uint32_t mine = stats + (uint32_t)t * 0x2F4u + slot * 0x28u;
    const unsigned p = (unsigned)t << 5 | (unsigned)out;
    const int f1 = ml_has_type4(p);
    int any = f1;
    p2_ctx_set(c, 0x72, yellow == 1);
    p2_ctx_set(c, 0x73, yellow == 0);
    p2_ctx_set(c, 0x76, f1);
    p2_ctx_set(c, 0x81, yellow == 1);
    p2_ctx_set(c, 0x82, yellow == 0);
    if (role == 1) {                                                                          /* portero, máscara 0x3F */
        const int f4 = ml_gk_long_shot(p), f8 = ml_gk_action_shot(p), f10 = ml_gk_shot_lost(p), f20 = ml_gk_bad_kick(p);
        any |= f4 | f8 | f10 | f20;
        p2_ctx_set(c, 0x79, 1);
        p2_ctx_set(c, 0x7A, f4);
        p2_ctx_set(c, 0x7B, f8);
        p2_ctx_set(c, 0x7C, f10);
        p2_ctx_set(c, 0x7D, f20);
    } else if (role == 2) {                                                                   /* defensa, máscara 0x41C3 */
        const int f40 = ml_midfield_won(p), f100 = ml_deep_pass(p);
        const int f80 = (int16_t)mem_r16(mine + R72_S_FOULS) > 5;
        any |= f40 | f80 | f100;
        p2_ctx_set(c, 0x7E, 1);
        p2_ctx_set(c, 0x7F, f40);
        p2_ctx_set(c, 0x80, f80);
        p2_ctx_set(c, 0x84, f100);
        p2_ctx_set(c, 0x86, f40);
        p2_ctx_set(c, 0x88, f100);
    } else if (role == 3) {                                                                   /* medio, máscara 0xF43: 0x10 no cuenta */
        const int f10 = ml_midfield_won(p), f100 = ml_deep_pass(p);
        any |= f100;
        p2_ctx_set(c, 0x7C, f10);
        p2_ctx_set(c, 0x84, f100);
        p2_ctx_set(c, 0x85, 1);
        p2_ctx_set(c, 0x88, f100);
    } else if (role == 4) {                                                                   /* puesto 9, máscara 0x83203 */
        const int f1000 = !ml_fw_linked(p), f2000 = !ml_fw_assisted_last(p), f80000 = mem_r16(mine + R72_S_32) == 0;
        any |= f1000 | f2000 | f80000;
        p2_ctx_set(c, 0x8C, 1);
        p2_ctx_set(c, 0x8D, f1000);
        p2_ctx_set(c, 0x8E, f2000);
        p2_ctx_set(c, 0x90, f80000);
    } else {                                                                                  /* puestos 10 a 12, máscara 0x78003 */
        const int deep = ml_fw_assisted_deep(p), f20000 = deep && mem_r16(mine + R72_S_2C) == 0;
        const int f10000 = ml_fw_missed(p), f8000 = mem_r16(mine + R72_S_32) == 0;
        any |= f20000 | f10000 | f8000 | deep;
        p2_ctx_set(c, 0x91, 1);
        p2_ctx_set(c, 0x92, f20000);
        p2_ctx_set(c, 0x93, f10000);
        p2_ctx_set(c, 0x94, f8000);
        p2_ctx_set(c, 0x95, deep);
    }
    p2_ctx_set(c, 0x70, any);                                                                 /* FUN_003527C0 */
}
/* Bits del jugador que sale y del que entra (FUN_00353090, FUN_00352870, FUN_00352A10, FUN_003524C0). */
static void r72_player_bits(p2_ctx *c, unsigned f, uint32_t info, int t) {
    int out = (int8_t)mem_r8(info + 2), in = (int8_t)mem_r8(info + 3);
    if (out < 0) out = -out;
    if (in < 0) in = -in;
    if (out >= 32 || in >= 32) return;
    const uint32_t team = A_R72_PLAYERS + (uint32_t)t * 0x6900u;
    const uint32_t po = team + (uint32_t)out * 0x348u, pi = team + (uint32_t)in * 0x348u;
    const int pos_in = mem_r8(info + 5), line = r72_line(pos_in);
    const int yellow = mem_r8(po + R72_P_YELLOW), red = mem_r8(po + R72_P_RED);
    p2_ctx_set(c, 0x49, yellow == 1 || red);                /* se va con tarjeta */
    p2_ctx_set(c, 0x4A, red != 0);
    p2_ctx_set(c, 0x4B, line == 0);
    p2_ctx_set(c, 0x4C, line == 1);
    p2_ctx_set(c, 0x4D, line == 3);
    p2_ctx_set(c, 0x4E, yellow == 1);
    const int winning = g_team_goals(t) > g_team_goals(t ^ 1);     /* código del marcador mayor que 13 */
    const int new_in = mem_r8(pi + R72_P_NEW) & 1u, new_out = mem_r8(po + R72_P_NEW) & 1u;
    const int b10 = (f >> 6 & 1u) && (f >> 8 & 1u) && !(f >> 3 & 1u) && !(f >> 4 & 1u) && !(f >> 5 & 1u);   /* FUN_00C225F0 */
    const int b33 = mem_r8(A_R1_MODE) == 4 && new_in && ((mem_r8(po + R72_P_NATION) & 7) >= 4 || b10);
    p2_ctx_set(c, 0x64, (f >> 3 & 1u) && !(f >> 5 & 1u));   /* FUN_00C227A0 */
    p2_ctx_set(c, 0x1B, new_in && !(b33 && winning));
    p2_ctx_set(c, 0x1E, (mem_r8(pi + R72_P_NATION) & 7) >= 4);
    r72_tired_bits(c, t);
    p2_ctx_set(c, 0x20, winning);
    p2_ctx_set(c, 0x21, !b10);
    p2_ctx_set(c, 0x22, new_out);
    p2_ctx_set(c, 0x40, mem_r8(A_R72_PERIOD) == 1);
    p2_ctx_set(c, 0x5A, line == 3);
    p2_ctx_set(c, 0x5B, line == 2);
    p2_ctx_set(c, 0x5C, pos_in == 9);
    p2_ctx_set(c, 0x5E, line == 1);
    /* Empate y derrota (FUN_00352D20). Banderas del PS2: 1 empate, 2 derrota, 4 lesión, 8 sin goles (FUN_00333E50). */
    const int draw = g_team_goals(t) == g_team_goals(t ^ 1), losing = g_team_goals(t) < g_team_goals(t ^ 1);
    const int hurt = ((f >> 4 & 1u) && !(f >> 5 & 1u) && !(f >> 3 & 1u) && !(f >> 9 & 1u)) || (f >> 5 & 1u);
    p2_ctx_set(c, 0x0A, (draw || losing) && !hurt);
    p2_ctx_set(c, 0x0B, draw);
    p2_ctx_set(c, 0x0C, mem_r8(A_R72_DONE + (uint32_t)t) && !mem_r8(A_R72_DONE + (uint32_t)(t ^ 1)) && mem_r8(A_R72_PERIOD) == 1);
    p2_ctx_set(c, 0x0D, g_team_goals(0) == 0 && g_team_goals(1) == 0);
    p2_ctx_set(c, 0x0F, line == 2 || line == 3);
    p2_ctx_set(c, 0x10, losing);
    p2_ctx_set(c, 0x19, r5_minute() > 0x4F);
    if (winning) return;                                             /* FUN_003524C0 solo sin ir ganando */
    const int pos_out = mem_r8(info + 4);                            /* FUN_003534A0: papel según el puesto del que sale */
    const int role = pos_out == 0 ? 1 : pos_out < 5 ? 2 : pos_out < 9 ? 3 : pos_out == 9 ? 4 : pos_out <= 12 ? 5 : 0;
    if (role) r72_perf_bits(c, t, out, yellow, role);
}
static void root72_tick(const r1_host_t *h) {
    if (g_phase(0) != 4 || g_phase(1) != 12 || mem_r8(A_R72_SUBSTATE) != 15) { S.t72_said = 0; return; }
    if (S.t72_said) return;
    const uint32_t shown = mem_r32(A_R72_SHOWN), info = mem_r32(A_R72_INFO);
    if (!guest_ptr(shown) || !guest_ptr(info) || !(mem_r8(shown) & 2u)) return;
    S.t72_said = 1;
    const unsigned f = mem_r16(info);
    const int s0 = f >> 1 & 1u, s1 = f >> 2 & 1u;           /* FUN_00C228F0: ese equipo cambia */
    const int t = f >> 7 & 1u;                              /* FUN_00C22890: el equipo del cambio */
    const int now = (int8_t)mem_r8(info + 6 + (uint32_t)t), total = mem_r8(A_R72_DONE + (uint32_t)t);
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 1, 1);
    p2_ctx_set(&c, 9, 1);                                   /* en español, FUN_00353090 lo pone con cualquier cambio hecho */
    /* Lesión: FUN_00C226F0 (PSP FUN_090296F8) y FUN_00C226C0 (PSP FUN_090296D0). Es el primer hijo del nodo del bit 9. */
    const int hurt_a = (f >> 4 & 1u) && !(f >> 5 & 1u) && !(f >> 3 & 1u) && !(f >> 9 & 1u), hurt_b = f >> 5 & 1u;
    p2_ctx_set(&c, 0x43, hurt_a || hurt_b);
    p2_ctx_set(&c, 0x44, hurt_a);
    p2_ctx_set(&c, 0x45, hurt_b);
    p2_ctx_set(&c, 2, s0 && s1);
    /* 0x97 es "los dos cuentan más de 1" sobre los mismos 0/1 de FUN_00C228F0: en el PS2 nunca se cumple. */
    p2_ctx_set(&c, 0x98, s0 && s1);
    p2_ctx_set(&c, 0x99, total == mem_r8(A_R72_MAX));
    p2_ctx_set(&c, 0x9A, now > 2);
    p2_ctx_set(&c, 0x9B, now == 2);
    p2_ctx_set(&c, 0x9C, now == 1 && total == 2);
    p2_ctx_set(&c, 0x9D, now == 1 && total == 1);
    r72_player_bits(&c, f, info, t);
    h->say(72, &c, 6);
}

/* ---- raíz 71: "algunos jugadores están calentando" ----
 * FUN_00354C00 (una de las 5 tareas que rota FUN_00356890) mira cada 5 pasadas si algún equipo tiene un cambio pedido. Con el balón lejos de las áreas
 * y la voz libre lanza, una sola vez por tramo de juego, FUN_00354940 (raíz 71, 20 %) o el evento 139 (80 %, sin raíz en español: calla). La tarea se borra
 * con el reloj parado (FUN_0031BB70) y FUN_00342250 la vuelve a crear. En la competición 0x0E con el equipo 0x35 el PS2 mira además el banquillo: sin portar. */
static int r71_change_ready(int team) {                                          /* FUN_00C32210: solo lectura */
    const uint32_t s = A_R71_TEAM + 0xF0u * (uint32_t)team;
    if (mem_r8(A_R71_MODE) == 5 || !(mem_r8(s + 1) & 7u)) return 0;
    const unsigned t = mem_r8(s) & 1u, queued = mem_r8(A_R71_QUEUE + t), n = mem_r8(s + 0x16);
    if (!mem_r32(s + 0xC)) return !(n == 0 && queued);
    if (!queued && n) return 0;
    const unsigned first = mem_r8(A_R72_DONE + t);
    for (unsigned i = 0; i < n && i < 7u; i++) {                                 /* cada cambio del menú está en la cola */
        unsigned k = first;
        for (; k < first + queued && k < 16u; k++) {
            const uint32_t e = A_R71_SUBS + 0x8Bu * t + 8u * k;
            if (mem_r8(s + 0x21 + i) == mem_r8(e + 0x53) && mem_r8(s + 0x1A + i) == mem_r8(e + 0x52)) break;
        }
        if (k >= first + queued || k >= 16u) return 0;
    }
    return 1;
}
static int r71_team_warming(int team) {                                          /* FUN_00310680 */
    if (!mem_r8(A_R71_QUEUE + (uint32_t)team)) return 0;
    const int c = r71_change_ready(team);
    switch (mem_r8(A_PAD_MODE)) {
    case 0: return c;
    case 1: return team ? c : !c;
    case 2: return team ? !c : c;
    case 3: return 1;
    default: return 0;
    }
}
static void root71_tick(const r1_host_t *h) {
    if (g_phase(0) != 4) { S.t71_said = 0; return; }
    if (clock_ok()) S.t71_stop = 0;
    else { if (++S.t71_stop > 3) S.t71_said = 0; return; }
    if (S.t71_said || ++S.t71_n % 5u) return;
    if (!r71_team_warming(0) && !r71_team_warming(1)) return;
    ball_t b;
    if (!g_ball(&b)) return;
    const uint32_t ball = mem_r32(A_BALL_PTR);
    const float x = mem_rf(ball + 0x10u), z = mem_rf(ball + 0x18u);
    if (!(fabsf(x) < 7961.0f) || !(fabsf(z) <= 8921.0f)) return;
    const int32_t gx = (int32_t)mem_r32(A_R71_X_GATE);
    if (gx != 32767 && fabsf((float)gx) > 7961.0f) return;
    if (!h->voice_idle()) return;
    r5_clock_t k;                                                                /* FUN_003549C0: antes del minuto 85 y con tiempo por jugar */
    if (!r5_clock_read(&k) || k.minute >= 85 || !mem_r32(A_R2_ADV_TIMER)) return;
    S.t71_said = 1;
    if (rand() % 100 < 80) return;                                               /* FUN_0032E8D0(80): evento 139 */
    p2_ctx c;
    h->begin(&c);
    h->say(71, &c, 6);
}

/* ---- un toque nuevo en el anillo: FUN_0031B900 -> FUN_0032E2B0 reparte según el tipo de golpe del toque (+0x95 del registro = subtipo +0x25) ---- */
static void on_record(const r1_host_t *h, unsigned now) {
    const int t = ring_type(0), p = ring_player(0);
    shot_record(t, p);
    icpt_record(now, t, p);
    tackle_record(now, t, p);
    if (S.r15_on) {                                                              /* FUN_00350DF0: el toque que llega tras el pase */
        S.r15_on = 0;
        if ((S.mask & R1_ROOT_15) && (t == 4 || t == 5) && p >= 1 && p <= 22) root15(h, p);
    }
    if (p >= 1 && p <= 22) root14(h, now, p, t);
    if (t == 2) { S.clr_on = 1; S.clr_ring = 1; S.clr_at = now; }              /* FUN_0031A310: un despeje arma la espera de la 14 */
    if ((S.mask & R1_ROOT_32) && t != 3 && p >= 1 && p <= 22 && ring_state(0) == 0x10) root32(h, p);
    if (t != 1 || p < 1 || p > 22) return;
    /* FUN_0032E2B0: +0x38 cuenta pases seguidos (el receptor previsto de este golpeo es el que pasó la vez anterior) */
    S.run = ring_target(0) == S.last_from ? S.run + 1 : 0;
    S.last_from = p;
    const int sub = ring_sub(0);
    if (sub == 7 || sub == 8) return;                                            /* un centro: FUN_0032E2B0 no lanza nada */
    const int mate = same_team(p, ring_player(1));                               /* (+0x78 - 1) / 11 == (+0xB8 - 1) / 11 */
    if (sub == 3) {
        if ((S.mask & R1_ROOT_11) && mate) root11(h, p);
    } else if (sub == 4) {
        if ((S.mask & R1_ROOT_8) && !ring_quiet(0)) root8(h, p);
        if (mate && (S.mask & (R1_ROOT_10 | R1_ROOT_21))) {
            int beyond = 0, n = 0;
            if (S.mask & R1_ROOT_10) n = root10(h, p, &beyond);
            else beyond = rival_line(p) < pl_x(p) + 512.0f;
            /* FUN_00328E00: si el guion callo, no hay línea rival (bit 25) y el que golpea no está en el último tercio, FUN_00338AD0(0x80000043,
             * FUN_00328CA0) espera al siguiente. Es una tarea única: no se arma otra si ya espera. */
            if (n == 0 && (S.mask & R1_ROOT_21) && !beyond && !r1_att_third(pl_x(p), pl_z(p))) S.r21_on = 1;
        }
    } else if (!(sub == 9 || sub == 10 || sub == 11 || sub == 12 || sub == 14 || sub == 15)) {
        if ((S.mask & R1_ROOT_7) && !ring_quiet(0)) root7(h, p, S.run);      /* como el PS2, también el saque de esquina (subtipo 6): su puerta lo deja casi mudo */
        const int ang = ring_angle(0);
        if ((ang < 0x4000 || ang > 0xC000) && pl_x(p) > 0.0f) S.r15_on = 1;      /* FUN_00351C10 */
    }
}

/* ---- el silbato tras un pase raso que sale (FUN_00329D70 -> FUN_00329BA0, evento 15, raíz 18) ---- */
static void on_stop(const r1_host_t *h, unsigned now) {
    if (!(S.mask & R1_ROOT_18)) return;
    const uint8_t cause = g_stop_cause(), r = g_restart_type();
    if (cause != 3 || (r != 1 && r != 2)) return;                                /* saque de puerta (bandera 6) o de banda (bandera 4); el córner no cuenta */
    /* FUN_00329D70 mira el toque 0 cuando ya hay bandera: debe ser un golpe de tipo 5 (FUN_00341220, bit 2), no un despeje (tipo 2) y sin golpes de
     * tipo 4 en los dos últimos toques (FUN_00341390); el vigilante vive 3 s (FUN_00340C80(3.0)) desde el golpe. */
    if (!is_kick(0, 5) || is_kick(1, 4) || ring_type(0) == 2 || now - S.ring_at > 3u * SEC) return;
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 2, 1);                                                        /* el golpe anterior era un pase raso */
    p2_ctx_set(&c, 3, r == 2);                                                   /* bandera 6: salió por la línea de meta */
    p2_ctx_set(&c, 4, r == 1);                                                   /* bandera 4: salió por la banda */
    h->say(18, &c, 3);
}

/* ---- raíz 21 (FUN_00328CA0, evento 126): el último que tocó el balón llega al último tercio ---- */
static void root21(const r1_host_t *h) {
    if (!S.r21_on) return;
    const int hd = g_last_touch();
    if (!hd || hd > 22) { S.r21_on = 0; return; }                               /* FUN_0030F240 falla: la tarea acaba */
    const float x = pl_x(hd), z = pl_z(hd);
    if (!r1_att_third(x, z)) return;                                            /* devuelve 0 y la tarea vuelve en el siguiente tick, sin plazo */
    S.r21_on = 0;
    p2_ctx c;
    h->begin(&c);
    p2_ctx_set(&c, 0, r1_wide(x, z));
    p2_ctx_set(&c, 1, z > 5160.0f);
    p2_ctx_set(&c, 2, z < -5160.0f);
    p2_ctx_set(&c, 3, fabsf(z) < 5160.0f);
    h->say(21, &c, 3);
}

/* ---- raíz 16, contraataque (vigilante FUN_0031A840, evento 13 FUN_0031A7A0) ----
 * El predicado es FUN_00993A80 de game.ovl (PS2), portado de su gemela PSP FUN_08DB0D08 con sus ayudantes. */
#define A16_CARRIER       0x08A2F619u   /* FUN_0030E540(0) */
#define A16_ATTACKING     0x08A2F667u   /* u8[2] por equipo */
#define A16_LINE          0x08A2F690u   /* float[2] por lado */
#define A16_EXECUTOR      0x08A2F64Du   /* u8 quien saca */
#define A16_PT_X          0x08A2F658u   /* float punto de reanudación */
#define A16_PT_Z          0x08A2F660u
#define A16_TARGET2       0x08A2F738u   /* s32; 0x7FFF = usar la predicción del balón */
#define A16_PRED_IDX      0x08A2FEE6u   /* u8 */
#define A16_KEEPERS       0x090B344Cu   /* u8[2 * 11], el primero de cada bloque */
#define A16_FLAG_3127     0x090B3127u
#define A16_EVERY_SAID    300u          /* 300 ticks del PS2 = 300 vblanks a 60 */
#define A16_EMIT_DELAY    1u            /* la tarea del evento corre en el tick siguiente */

/* FUN_08FE43D8 y FUN_08FE45A0 (PS2 00BD9C30 y 00BD9DF0): falta o fuera de juego con la escena del saque montada. Son las banderas 0xB y 10. */
static int stop_foul_or_offside(void) {
    const uint8_t r = g_restart_type(), cause = g_stop_cause();
    if (g_phase(0) != 4 || g_restart_ready() != 1) return 0;
    return (r == 4 && cause == 5) || ((r == 4 || r == 5) && cause == 4);
}
static int clock_ok(void) {                                                      /* FUN_0030DBA0 */
    if (mem_r8(A_R2_ADV_FLAG)) return 1;
    return mem_r32(A_R2_ADV_TIMER) == 0 && mem_r16(A_R2_ADV_TIMER2) == 0 && mem_r8(A_R2_RESTART_FL) == 0;
}
static int restart_live(void) {                                                  /* FUN_08F91668 */
    const uint8_t t = mem_r8(A_R2_RESTART_FL);
    return t == 1 || t == 2 || t == 3 || t == 6;
}
static float restart_x(int who) {                                                /* FUN_08F91B98 (solo la x) y FUN_08F91E00 */
    const float px = mem_rf(A16_PT_X), pz = mem_rf(A16_PT_Z);
    const float sx = px < 0.0f ? -1.0f : 1.0f, sz = pz < 0.0f ? -1.0f : 1.0f;
    switch (mem_r8(A_R2_RESTART_FL)) {
    case 1: return px;
    case 2: return fabsf((float)(int)px) > 13337.0f ? sx * 13337.0f : px;
    case 3: {
        const uint32_t rec = g_chara(who);
        const int foot = mem_r8(A_SHEETS + 0x68u + mem_r8(rec + PLAYER_TEAM) * SHEET_TEAM_SIZE + mem_r8(rec + PLAYER_SLOT) * SHEET_SIZE) & 1;
        float x = sx * 13433.0f;
        if (mem_r8(rec + R1_PLAYER_SIDE) == 0) { if (foot ? sz < 0.0f : sz > 0.0f) x -= 96.0f; }
        else if (foot ? sz > 0.0f : sz < 0.0f) x += 96.0f;
        return x;
    }
    case 6: return sx * 12057.0f + sx * 160.0f;
    default: return 0.0f;
    }
}
/* FUN_08DAC7F0: la x del punto al que va el balón. */
static float ball_dest_x(int p, uint32_t ball) {
    const uint32_t rec = g_chara(p);
    if (restart_live()) { const int w = mem_r8(A16_EXECUTOR); return restart_x(w == 0xFF ? 1 : w % 23); }
    if ((int16_t)mem_r16(ball + BALL_TOUCH) == 1) {
        float x = (float)(int32_t)mem_r32(A_R1_BALL_TARGET);
        if (mem_r8(A16_ATTACKING + mem_r8(rec + PLAYER_TEAM)) == 1) x -= (float)(int16_t)mem_r16(rec + R1_PLAYER_DIR) * 1536.0f;
        return x;
    }
    const int32_t t = (int32_t)mem_r32(A16_TARGET2);
    if (t == 0x7FFF) return mem_rf(ball + 0x47Cu + mem_r8(A16_PRED_IDX) * 4u);
    return (float)t;
}
int r1_counter_attack(int side) {                                                /* FUN_08DB0D08 */
    const uint32_t ball = mem_r32(A_BALL_PTR);
    if (!ball) return 0;
    const int first = ((side ^ 1) * 11) % 23 + 1;                                /* primer jugador del otro equipo */
    const uint32_t rec = g_chara(first);
    if (!mem_r8(A16_ATTACKING + mem_r8(rec + PLAYER_TEAM))) return 0;
    const int sd = mem_r8(rec + R1_PLAYER_SIDE);
    const float bx = mem_rf(ball + BALL_POS), bz = mem_rf(ball + BALL_POS + 8u);
    const float dest = ball_dest_x(first, ball);
    const float ref = restart_live() ? restart_x(mem_r8(A16_EXECUTOR) == 0xFF ? 1 : mem_r8(A16_EXECUTOR) % 23) : bx;
    const float mid = (dest + ref) / 2.0f;
    if (!(sd == 0 ? mid < 0.0f : sd == 1 && mid > 0.0f)) return 0;               /* FUN_08DAD490 */
    if (sd == 0 ? dest < -6016.0f : sd == 1 && dest > 6016.0f) return 0;         /* FUN_08DAD370 */
    if (fabsf(bz) > 5160.0f) return 0;
    const int hd = g_last_touch();
    if (!hd) return 0;
    const float dir = (float)(int16_t)mem_r16(rec + R1_PLAYER_DIR);
    if (mem_rf(A16_LINE + (uint32_t)sd * 4u) * dir < -6732.5f) return 0;
    int behind = 0;
    for (int k = 0; k < 11; k++) {
        const uint32_t o = g_chara(first + k);
        if (!mem_r8(mem_r32(o + 4u) + 0x2Cu)) continue;
        const float ox = mem_rf(o + PLAYER_POS), oz = mem_rf(o + PLAYER_POS + 8u);
        if (bx * dir <= ox * dir + 256.0f || fabsf(oz - bz) >= 5120.0f) { if (ox * dir < -6732.5f) behind++; }
        else behind++;
    }
    if (behind >= 3) return 0;
    const int c = hd == 0xFF ? 1 : hd % 23;
    const uint32_t crec = g_chara(c);
    int kp = mem_r8(A16_KEEPERS + (uint32_t)(mem_r8(crec + R1_PLAYER_SIDE) ^ 1) * 11u);
    kp = kp == 0xFF ? 1 : kp % 23;
    int free_run = 0;
    if (mem_r32(g_chara(kp) + 0x110u) >= mem_r32(crec + 0x110u) + 0x10000u) {
        const uint32_t m = crec + (uint32_t)(mem_r8(crec + R1_PLAYER_SIDE) ^ 1) * 11u;   /* FUN_08DAE5C8 */
        const uint32_t a = mem_r32(crec + 0x158u + mem_r8(m + 0x1B4u) * 4u);
        const uint32_t b = mem_r32(crec + 0x158u + mem_r8(m + 0x1B5u) * 4u);
        if (!((a <= b ? a : b) < 0x100000u))
            free_run = !rivals_in_cone(c, mem_r16(crec + 0x26u), 0x3000u, 0x240000u);
    }
    return free_run || mem_r8(A16_FLAG_3127) != 0;
}
static void root16(const r1_host_t *h, unsigned now) {
    if (!(S.mask & R1_ROOT_16)) return;
    if (S.r16_due && now >= S.r16_due) {                                         /* FUN_0031A7A0: árbol sin condiciones, contexto vacío */
        S.r16_due = 0;
        p2_ctx c;
        h->begin(&c);
        if (h->say(16, &c, 3)) S.r16_said = now;
    }
    const int hd = mem_r8(A16_CARRIER);                                          /* FUN_0031A840, cada tick */
    if (hd == 0 || hd > 22 || S.r16_due) return;
    if (!clock_ok() || stop_foul_or_offside() || mem_r8(A_SCENE_LOCK)) return;
    if (!r1_counter_attack(mem_r8(g_chara(hd) + R1_PLAYER_SIDE))) return;
    if (now - S.r16_said > A16_EVERY_SAID) S.r16_due = now + A16_EMIT_DELAY;
}

void r1_frame(const r1_host_t *h, unsigned now) {
    if (!S.init) r1_reset();
    if (!h) return;
    if (!S.clock) { S.clock = 1; S.r16_said = now; }
    S.last_now = now;
    const uint8_t p0 = g_phase(0), p1 = g_phase(1);
    const int live = p0 == 4 && p1 == 1;
    const uint8_t hd = g_last_touch();

    const uint32_t serial = mem_r32(rent(0) + R2E_SERIAL);
    int newrec = 0;
    if (!S.ring_init) { S.ring_init = 1; S.serial = serial; }                    /* lo que ya hay en el anillo no cuenta */
    else if (serial != S.serial) {
        S.serial = serial;
        const int t = ring_type(0);
        if (t != 0 && t != 0x10 && !(t == ring_type(1) && t == 4)) newrec = 1;   /* FUN_0031B900 */
        S.ring_at = now;
    }
    if (p0 == 4 && p1 == 10 && S.p1 != 10 && !g_goal_flag()) on_stop(h, now);
    if (newrec && live) {
        S.rec_type = ring_type(0); S.rec_player = ring_player(0); S.rec_kind = ring_flags(0); S.rec_prev = ring_player(1);
        S.rec_x = mem_rf(rent(0) + 0x10u); S.rec_z = mem_rf(rent(0) + 0x18u);
        on_record(h, now);
    }
    if (hd && hd < 23) S.holder = hd; else if (!hd) S.holder = 0;
    if (live) icpt_tick(now); else S.i_on = 0;
    tackle_tick(now, live);
    root72_tick(h);
    root71_tick(h);
    root23_tick(h, now);
    if (newrec && live) root23_record(S.rec_player);
    root12(h, now, live);
    root16(h, now);
    if (p0 == 4) root21(h);
    S.p1 = p1;
}
