/* El director de comentarios: lee el partido en la memoria del juego, decide qué raíz del guion del PS2 se juega
 y la pasa a la voz, que descodifica en flujo (voice.h). Ver README.md. */
#include "director.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "pes6.h"
#include "ps2tree.h"
#include "roots_r1.h"
#include "roots_r2.h"          /* R2: raíces 22, 25 a 28, 30, 56, 58 y 60 */
#include "roots_r3.h"
#include "roots_r4.h"
#include "roots_r5.h"
#include "voice.h"
#include "smallio.h"

/* ---- los eventos ----
 * Cada cosa que el plugin detecta en el partido es un evento; cada evento juega una raíz del guion del PS2 (commentary.ps2). No hay más
 * fuente de frases: el guion decide el clip, la espera, la probabilidad y si calla (0.32: se quitó el catálogo plano commentary.txt). */
enum { EV_KICKOFF, EV_GOAL, EV_OWN_GOAL, EV_SHOT, EV_SHOT_MISS, EV_WOODWORK, EV_TACKLE, EV_DRIBBLE, EV_FOUL,
       EV_OFFSIDE, EV_THROW_IN, EV_CORNER, EV_HALF_TIME, EV_FULL_TIME, EV_SECOND_HALF, EV_GOAL_KICK, EV_SHOT_NEAR,
       EV_SHOT_CHANCE, EV_SHOT_WILD, EV_INTERCEPTION, EV_FREEKICK_WAIT, EV_CORNER_WAIT, EV_CORNER_KICK, EV_CORNER_SHORT, EV_SAVE_CORNER, EV_COUNT };
static const char *const k_event[EV_COUNT] = {
    "kickoff", "goal", "own_goal", "shot", "shot_miss", "woodwork", "tackle", "dribble",
    "foul", "offside", "throw_in", "corner", "half_time", "full_time", "second_half", "goal_kick",
    "shot_near", "shot_chance", "shot_wild", "interception", "freekick_wait", "corner_wait", "corner_kick", "corner_short",
    "save_corner" };
/* La raíz del guion de cada evento. */
static const int k_root[EV_COUNT] = {
    4, 66, 70, 33, 34, 34, 19, 20, 40, 36,
    24, 53, 73, 75, 4, 52, 34, 34, 34, 17,
    49, 54, 55, 55, 53 };
_Static_assert(sizeof k_root / sizeof k_root[0] == EV_COUNT, "k_root debe tener una raíz por evento");
/* Prioridad de la línea en la voz (solo informativa: la voz no corta una línea por otra; ver voz-ps2.md). */
static const int k_prio[EV_COUNT] = {
    5, 9, 9, 6, 7, 7, 3, 2, 5, 5,
    3, 4, 8, 8, 5, 3, 7, 7, 7, 3,
    2, 2, 4, 3, 6 };
_Static_assert(sizeof k_prio / sizeof k_prio[0] == EV_COUNT, "k_prio debe tener una prioridad por evento");
static int g_level = 3;
static int g_script;                   /* el guion está cargado */
static int has_root(int e) { return g_script && p2_has_root(k_root[e]); }

/* La situación del marcador tras un gol (raíz 67, goal_aftermath). */
enum { SIT_NONE = -1, SIT_FIRST, SIT_EQUALIZER, SIT_LEAD_TIE, SIT_COMEBACK, SIT_EXTEND, SIT_REDUCE1, SIT_REDUCE2, SIT_REDUCE3, SIT_REDUCE4 };
static const char *const k_sit[] = { "primer gol", "empate", "por delante", "remontada", "amplía", "acorta a 1", "acorta a 2", "acorta a 3", "acorta a 4 o más" };

static const bank_t *g_bank;

/* ---- estado del director ---- */
static int g_log;
static int g_enabled = 1;
static unsigned g_vblank;
static int g_voice_paused_now;        /* la voz está en pausa con el juego */
static int g_drop;                    /* el partido está en pausa o terminó: no se pide nada nuevo */
static unsigned g_said, g_events;

static unsigned g_event_at[EV_COUNT];    /* vblank en que habló cada evento por última vez */

/* generador propio (splitmix64) */
static uint64_t g_rng = 0x9E3779B97F4A7C15ull;
static int crand(void) {
    uint64_t z = (g_rng += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return (int)((z ^ (z >> 31)) >> 33);
}

/* Opciones (config.txt): con qué frecuencia se dice el nombre de quien recibe el balón (0..100; la raíz 9 decide además la forma) y cuánto se
 * espera, en milisegundos, tras cargar el partido para decir la presentación. */
static int g_name_play = 100;
static unsigned g_intro_delay = 120;
void director_set_options(int name_play, int intro_delay_ms) {
    g_name_play = name_play < 0 ? 0 : name_play > 100 ? 100 : name_play;
    g_intro_delay = (unsigned)(intro_delay_ms < 0 ? 0 : intro_delay_ms) * 60u / 1000u;
}

static int queue_clip(int clip, int prio) {
    if (!voice_active()) return 0;               /* sin salida de audio: solo se registran los eventos */
    if (g_drop) return 0;
    if (voice_speaking()) return 0;              /* nunca se corta una línea que está sonando */
    if (!voice_can_accept()) return 0;
    if (clip < 0 || !voice_play(g_bank, (uint32_t)clip, prio)) return 0;
    g_said++;
    if (g_log) plog("[voz] v%u clip %d prio %d", g_vblank, clip, prio);       /* tools/ps2re/audio/log_speakers.py cuenta quién habla con esto */
    return 1;
}

/* Líneas dichas una tras otra (un equipo, luego "contra" el otro) cuando la voz calla. */
#define MAX_SEQ 10
static struct { int clip, prio; unsigned delay, due; } g_seq[MAX_SEQ];   /* delay: vblanks de espera antes de decirlo */
static int g_nseq;
static void seq_add_d(int clip, int prio, unsigned delay_ms) {
    if (g_nseq < MAX_SEQ) {
        g_seq[g_nseq].clip = clip; g_seq[g_nseq].prio = prio;
        g_seq[g_nseq].delay = delay_ms * 60u / 1000u; g_seq[g_nseq].due = 0;
        g_nseq++;
    }
}
static void seq_pump(void) {
    if (!g_nseq || voice_speaking() || !voice_can_accept()) return;
    if (g_seq[0].delay) {                       /* la espera cuenta desde que la voz calla */
        if (!g_seq[0].due) g_seq[0].due = g_vblank + g_seq[0].delay;
        if (g_vblank < g_seq[0].due) return;
    }
    queue_clip(g_seq[0].clip, g_seq[0].prio);
    memmove(&g_seq[0], &g_seq[1], sizeof g_seq[0] * (size_t)--g_nseq);
}

/* R5: lo que el PS2 pasa por las raíces 78 (avisos de tiempo) y 80 (tiempo añadido), con el reloj de la PSP (roots_r5.c) */
static int r5_fire(int root, const p2_ctx *c, void *user) {
    (void)user;
    p2_line out[6];
    const int n = p2_play(root, c, out, 6);
    if (g_log) plog("[comm] v%u raíz %d (reloj %d') -> %d líneas", g_vblank, root, r5_minute(), n);
    if (n <= 0) return 0;
    g_events++;
    for (int i = 0; i < n; i++) seq_add_d(out[i].clip, 6, out[i].delay_ms);
    seq_pump();
    return 1;
}

/* La voz como la ve el PS2 (0.29, docs/voz-ps2.md). El canal 0 del PS2 tiene dos tomas y una cola; FUN_0026E1A0(0, 9) cuenta lo que suena más lo que
 * espera y FUN_0026E1A0(0, 6) dice si hay algo. Aquí lo que suena es el clip de voice_psp.c y lo que espera, g_seq.
 * FUN_00333030(n): "la voz está casi libre": a lo sumo un clip entre lo que suena y lo que espera, ninguno en su espera previa y al que suena le quedan
 * menos de n muestras a 24 kHz (24000 = 1 s). Una línea en g_seq sin sonar aún es la que el PS2 tiene en la espera previa o a punto de empezar entera:
 * no está libre. Es el bit 0 (o el 1) de las raíces cuyas hojas hablan encima (bit 9 del nodo), que se ponen en cola detrás. */
static int voice_free(int n) {
    if (g_nseq > 0) return 0;
    if (!voice_speaking()) return 1;
    return voice_left_24k() < n;
}
/* FUN_00333190(n): "queda voz por decir" (el contrario, con las mismas condiciones). Decide si el gol, el descanso, el final o el tiro fallado cortan lo que suena. */
static int voice_left(int n) { return !voice_free(n); }
/* La raíz 29, 30, 31, 35, 36, 55... piden FUN_00333030(24000) en su bit 0. */
static int voice_idle(void) { return voice_free(24000); }
static int g_r2_group_said;                 /* toque del anillo cuya raíz (29, 30 o 31) ya habló; ver el bucle de r2_frame */
static void ctx_bits(int e, p2_ctx *c);
static int attack_dir(int t);
static int g_name_player;
static int g_ti_force;                           /* este saque de banda se comenta seguro (se tiró el THROW_IN_PCT)  */
/* Cada saque de banda se comenta en el 60 % de los casos como mínimo (orden del usuario, 0.28): con p30 y la doble tirada del PS2 la hoja general solo hablaba el 9 %. Las ramas con
 * condición (otro saque en 8 s, zona peligrosa, portero, despeje) hablan siempre que se cumplen, con sus porcentajes del PS2. */
#define THROW_IN_PCT 60
static int g_icpt_player = 1;               /* el que cortó el último pase (raíz 17) */

/* ---- raíces del agente R1 (src/roots_r1.c): el módulo mide, el director solo presta la voz ---- */
static void r1h_begin(p2_ctx *c) { p2_ctx_clear(c, g_level, voice_speaking() != 0 || g_nseq > 0); }
static int r1h_say(int root, const p2_ctx *c, int prio) {
    if (!g_script || !p2_has_root(root) || !voice_active()) return 0;
    p2_line out[6];
    const int n = p2_play(root, c, out, 6);
    if (g_log) {
        char bs[120] = "";
        for (int b = 0; b < 64 && strlen(bs) < sizeof bs - 6; b++) if (c->bits[b / 32] >> (b % 32) & 1u) snprintf(bs + strlen(bs), sizeof bs - strlen(bs), "%s%d", bs[0] ? "," : "", b);
        plog("[comm] v%u raíz %d (bits %s) -> %d líneas del guion%s", g_vblank, root, bs, n, c->busy ? " (habla otro)" : "");
    }
    if (n <= 0) return 0;
    g_events++;
    for (int i = 0; i < n; i++) seq_add_d(out[i].clip, prio, out[i].delay_ms);
    seq_pump();
    return n;
}
static int r1h_idle(void) { return voice_free(12000); }   /* raíz 15 (FUN_00350DF0): FUN_00333030(12000) */
static const r1_host_t g_r1host = { r1h_begin, r1h_say, r1h_idle };


static int ps2_cut_voice(int root, int arg);
static int g_event_lines;                    /* líneas que puso en cola el último event() (0 = calló) */
static int event_tree(int e) {
    /* Sin límites propios: lo que decide la frecuencia es el guion (probabilidades, niveles, nodos que no hablan si ya habla alguien). */
    p2_ctx c;
    p2_line out[6];
    p2_ctx_clear(&c, g_level, voice_speaking() != 0 || g_nseq > 0);
    ctx_bits(e, &c);
    /* Cortes de voz que el emisor del PS2 manda antes de jugar su raíz (evento 1, el corte suave), con el contexto ya calculado: el árbol aún ve la voz
     * como estaba (el corte solo se ejecuta cuando la cola pasa al canal), así que solo hablan las hojas que hablan encima, y lo hacen detrás del corte.
     *   raíz 34 (FUN_00336E10, tiro que no entró): si queda 1 s o más de voz y no hay tanda de penaltis (bandera 0xD, FUN_003582A0);
     *   raíz 40 (FUN_00348010, falta): si la falta es en el área (el bit 1, FUN_003405E0) y queda 1 s o más de voz. */
    if (k_root[e] == 34 && !mem_r8(A_SO_FLAG)) ps2_cut_voice(1, voice_left(24000));
    if (k_root[e] == 40 && (c.bits[0] >> 1 & 1u)) ps2_cut_voice(1, voice_left(24000));
    const int n = p2_play(k_root[e], &c, out, 6);
    if (g_log) {
        char bs[120] = "";
        for (int b = 0; b < 200 && strlen(bs) < sizeof bs - 6; b++) if (c.bits[b / 32] >> (b % 32) & 1u) snprintf(bs + strlen(bs), sizeof bs - strlen(bs), "%s%d", bs[0] ? "," : "", b);
        plog("[comm] v%u %s (bits %s) -> %d líneas del guion%s", g_vblank, k_event[e], bs, n, c.busy ? " (habla otro)" : "");
    }
    if (n <= 0) return 1;                           /* el guion decidió callar (probabilidad, nivel, condición) */
    g_event_lines = n;
    g_events++;
    for (int i = 0; i < n; i++) seq_add_d(out[i].clip, k_prio[e], out[i].delay_ms);      /* detrás de lo que ya hay en cola */
    g_event_at[e] = g_vblank;
    r2_spoke(k_root[e]);                            /* R2: lo que dice el guion reinicia los vigilantes de roots_r2.c */
    seq_pump();
    return 1;
}

/* Raíz 35 (FUN_00336490, evento 48): el comentario de Iñaki tras un tiro que no entró o una parada (la repetición). El PS2 la crea junto a la 34
 * (FUN_00337480, tarea a 3 ticks) y habla cuando la voz queda libre: de sus 206 clips, 169 son de Iñaki (docs/raices/R4.md §2.10).
 * Bits que se calculan desde la 0.18 (`r35_bits`):
 *   0 voz libre; 168 la hoja general;
 *   1  = primera parte (FUN_0030E830 es el periodo, R5: la R4 lo llamaba "quién controla" por error);
 *   184 = el partido lleva menos de 60 s (FUN_003395B0 < FUN_00340C80(60.0), HIPÓTESIS sobre qué reloj es), con 2 = segundo tiro del equipo y 12 = tercero
 *     (FUN_00310340 lee el +0xE del bloque de estadísticas del equipo, que es el contador de tiros: comprobado en PPSSPP);
 *   15 = primer tiro del partido pasado el minuto 23 y (clase & lado de FUN_00336B80) != 0;
 *   31 y 34 = el que tira va perdiendo por uno ("una magnífica oportunidad para empatar"; HIPÓTESIS: el PS2 compara una clase 0xD de una tabla sin identificar);
 *   76, 77, 80, 110, 118, 143 y 188 = la clase del golpeo (FUN_00337BE0, `r2_shot_style`; comprobado en la decompilación): centro por la derecha o la izquierda o raso, tiro, pase raso, volea;
 *   49 = análisis genérico del tiro (14 hojas), solo cuando la clase es 10 (un tiro de tipo 3 o sin clase). HIPÓTESIS: el PS2 lo enciende con el tipo de golpe y un estado que no se ha localizado;
 *   186 = parada del portero (HIPÓTESIS por el texto de la rama).
 * Sin hacer: el penalti, y de las hojas de centro, volea y tiro los bits que miran el registro del último tiro del PS2 (83, 87, 92, 95, 126, 129, 187...).
 * Nota: en el árbol la rama c18 (segunda parte) cuelga de c1 (primera parte), así que el PS2 no la dice nunca.
 * Cuándo (0.30, como el PS2; docs/voz-ps2.md §6): FUN_00337480 crea la tarea solo si el balón salió a córner o a saque de puerta (banderas 5 y 6, que
 * FUN_003208E0 enciende al montarse la escena) y la deja correr 4 ticks después. FUN_00336490 espera (sin límite) a que la tarea de la raíz 34 haya
 * corrido y a que la voz esté callada del todo (FUN_00332FA0), salvo que DAT_00591F14 (PSP 0x08A2F714) valga 1. Su bit 0 pide además el juego parado
 * en el saque (bandera 3): cuando se reanuda, calla. Sin probabilidad propia ni mínimo entre dos. */
#define R35_DELAY  8u                         /* FUN_00338720(t, 3): 4 ticks */
#define R34_DELAY 52u                         /* FUN_00338720(t, 0x19): la raíz 34 tras un córner o saque de puerta, 26 ticks */
#define A_PS2_591F14 0x08A2F714u              /* DAT_00591F14 del PS2 (globals_map_p2, comprobado, 41 votos): con 1, la 35 no espera a la voz */
static unsigned g_r35_due;
static int g_r35_save;                       /* 1 = tras una parada (bit 186, la rama del portero), 0 = tras un tiro que no entró */
static int g_r35_bits[32], g_r35_nbits;

/* R2: juega una petición de roots_r2.c con el nivel y la voz de siempre. */
static int r2_say(const r2_req *q) {
    if (!g_script || !g_script || !p2_has_root(q->root) || !voice_active()) return 0;
    p2_ctx c;
    p2_line out[6];
    p2_ctx_clear(&c, g_level, voice_speaking() != 0 || g_nseq > 0);
    for (int i = 0; i < q->nbits; i++) p2_ctx_set(&c, q->bits[i], 1);
    const int n = p2_play(q->root, &c, out, 6);
    if (g_log) {
        char bits[96] = "";
        for (int i = 0; i < q->nbits && strlen(bits) < sizeof bits - 5; i++) snprintf(bits + strlen(bits), sizeof bits - strlen(bits), "%s%d", i ? "," : "", q->bits[i]);
        plog("[comm] v%u raíz %d (bits %s) -> %d líneas del guion%s", g_vblank, q->root, bits, n, c.busy ? " (habla otro)" : "");
    }
    if (n <= 0) return 0;
    g_events++;
    for (int i = 0; i < n; i++) seq_add_d(out[i].clip, q->prio, out[i].delay_ms);
    r2_spoke(q->root);
    seq_pump();
    return n;
}
/* Raíces de faltas y tiros libres (roots_r3.c): el módulo da la raíz y sus bits; aquí se juega con el nivel y la voz de siempre. */
static int r3_say(int root, const int *bits, int nbits) {
    if (!g_script || !g_script || !p2_has_root(root) || !voice_active()) return 0;
    p2_ctx c;
    p2_line out[6];
    p2_ctx_clear(&c, g_level, voice_speaking() != 0 || g_nseq > 0);
    for (int i = 0; i < nbits; i++) p2_ctx_set(&c, bits[i], 1);
    const int n = p2_play(root, &c, out, 6);
    if (g_log) plog("[comm] v%u raíz %d -> %d líneas del guion%s", g_vblank, root, n, c.busy ? " (habla otro)" : "");
    if (n <= 0) return 0;
    g_events++;
    int said = 0;
    for (int i = 0; i < n; i++) {
        /* Raíz 47, bit 20 (entrada por detrás): tras \"fue una entrada muy fea por detrás...\" el guion añade, con el 20 %, la respuesta de Iñaki \"Sí, aquí todavía está
         * en el suelo / Realmente lo derribaron\" (4903 a 4906). Con una falta menor y sin lesión es incorrecta (queja del usuario, que juega en PS2): solo si la víctima está lesionada. */
        if (root == 47 && out[i].clip >= 4903 && out[i].clip <= 4906 && !r3_victim_hurt()) {
            if (g_log) plog("[comm] v%u raíz 47: respuesta \"todavía está en el suelo\" omitida (la víctima no está lesionada)", g_vblank);
            continue;
        }
        seq_add_d(out[i].clip, k_prio[EV_FOUL], out[i].delay_ms);
        said++;
    }
    seq_pump();
    return said;
}
static int r3_voice_idle(void) { return voice_idle(); }
static void r3_log(const char *fmt, ...) {
    if (!g_log) return;
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    plog("%s", buf);
}

/* Los eventos 0 y 1 del PS2 (FUN_00333320 y FUN_003332d0, ids especiales 0x02000000 y 0x03000000) no dicen nada: mandan cortar la voz (clases 0xD y 0xE
 * de la cola de sonido, FUN_00252EF0 y FUN_00252C20). Los lanzan el gol, el descanso y el final cuando queda voz por decir (FUN_00333190), para
 * que el grito o el pitido no esperen a que acabe la línea de antes. El bit 0 de su guion es ese "queda voz". */
/* `arg` es el argumento de FUN_00333320 / FUN_003332d0 (el bit 0 de su guion): cada emisor del PS2 lo calcula a su manera (ver event() y event_tree()). */
static int ps2_cut_voice(int root, int arg) {
    if (!g_script || !p2_has_root(root) || !voice_active()) return 0;
    p2_ctx c;
    p2_line out[2];
    p2_ctx_clear(&c, g_level, 0);
    p2_ctx_set(&c, 0, arg && (voice_speaking() != 0 || g_nseq > 0));
    const int n = p2_play(root, &c, out, 2);
    int cut = 0, hard = 0;
    for (int i = 0; i < n; i++) {
        if (out[i].clip == P2_CUT_HARD) cut = hard = 1;
        if (out[i].clip == P2_CUT_SOFT) cut = 1;
    }
    if (cut) {
        if (g_log) plog("[comm] v%u raíz %d: cortar la voz y vaciar la cola (%d pendientes)", g_vblank, root, g_nseq);
        g_nseq = 0;
        if (hard) voice_fade();             /* la orden 0xE (FUN_00252C20) deja acabar la frase que suena */
    }
    return cut;
}

static void event(int e) {
    g_event_lines = 0;
    /* El gol (FUN_00319540) corta si queda 1 s o más de voz; el descanso y el final (FUN_0033F850, FUN_0033E1C0), si quedan 2 s o más. Si lo que suena está
     * acabando, el PS2 lo deja terminar y el grito o el pitido van detrás. (El gol mira además una bandera, cGpffffab9c, sin identificar: se toma apagada.) */
    if (e == EV_GOAL || e == EV_OWN_GOAL) ps2_cut_voice(0, voice_left(24000));
    if (e == EV_HALF_TIME || e == EV_FULL_TIME) ps2_cut_voice(0, voice_left(48000));
    if (!has_root(e)) { if (g_log) plog("[comm] v%u %s (sin raíz en el guion)", g_vblank, k_event[e]); return; }
    if (!voice_active()) { g_events++; if (g_log) plog("[comm] v%u %s (sin audio)", g_vblank, k_event[e]); return; }   /* sin salida de audio: solo se cuentan */
    /* Saque de banda (0.30, como el PS2): FUN_00320B60 crea la tarea FUN_003204B0 sin espera en cuanto la escena del saque está montada y la tarea
     * corre una sola vez. Si suena otra línea, las hojas de la raíz 24 (no hablan encima) callan. */
    if (e == EV_THROW_IN) { g_ti_force = (int)(crand() % 100u) < THROW_IN_PCT; p2_force_prob(g_ti_force); }
    event_tree(e);
    if (e == EV_THROW_IN) p2_force_prob(0);
}


static int g_intro_live;              /* la presentación del guion está en marcha: el saque inicial la corta si aún suena */
static int g_score_pending;           /* entró un gol: decir el marcador cuando se reanude el juego */

/* ---- el partido ---- */
static struct {
    int in_match;
    uint8_t phase0, phase1, goal_flag;
    int16_t touch;
    uint8_t keeper_state[2], dribbler_state;
    unsigned live_since;              /* vblank en que el balón entró en juego */
    unsigned restart_since;           /* vblank en que empezó la preparación del saque (fase 14) */
    unsigned goal_at;                 /* vblank del último gol, 0 = ninguno pendiente */
    int setpiece_said, intro_said;
    unsigned start_v;                 /* vblank en que se detectó el partido */
    uint8_t scorer, last_toucher;
    int scorer_team;                  /* equipo del último gol, -1 ninguno */
    int kickoffs;                     /* saques de centro que no siguen a un gol */
    int after_goal;
    int dead;                         /* el árbitro paró el juego: un balón en la red no es gol */
    int faded;
    int last_shot, wild_shot;
    float shot_x, shot_z;
    unsigned kick_at;                 /* vblank de un golpeo fuerte pendiente de juzgar */
    uint8_t kick_player;              /* quien lo dio (el último toque en ese momento) */
    unsigned shot_at;                 /* vblank del último tiro; un portero que lo toca enseguida lo paró */
    unsigned save_at;
    uint8_t shooter;
    int16_t kick_touch;
    int kick_team;
    int period_ends;
    unsigned period_end_at;
    unsigned wood_at;                 /* el último toque en el palo: un gol justo después entra de rebote en la madera */
    unsigned score_due;               /* el marcador del gol se dice cuando se reanuda el juego, tras el silbato */
    float shot_dist;                  /* distancia a la línea de gol del último disparo */
    int goal_opp;                     /* goles del rival tras el último gol (y goal_n, los del que marcó) */
    float wood_z;                     /* el balón en el momento de dar en la madera (lateral) */
    int wood_repeat;                  /* dio en la madera otra vez hace poco */
    unsigned wood_last;
    int miss_over;                    /* el tiro que no entró pasó por encima */
    int miss_cls;                     /* clase del tiro fallado (2 cerca, 3 sin precisión, 4 muy desviado) */
    int miss_side;                    /* R5: lado del tiro fallado (1 por encima, 3 derecha, 4 izquierda, 0 ninguno; r5_miss_side) */
    int corners_t[2];                 /* córners de cada equipo (el que saca), para "el primer córner" */
    unsigned corner_last[2];          /* vblank + 1 del último córner de cada equipo (0 = ninguno) */
    int corner_again;                 /* el córner que se comenta es el segundo del mismo equipo en menos de 30 s */
    unsigned throw_last[2];           /* ídem para los saques de banda */
    int fouls_by[2], foul_n;          /* faltas de cada equipo y las del que comete la última (raíz 40, bits 38 y 40) */
    int throw_again, throw_deep;      /* otro saque de banda en menos de 8 s / saque en el campo contrario */
    /* el comentario del saque de banda, de puerta o el córner espera a que la escena del saque esté montada (defer_restart) */
    int restart_pending, restart_ev, restart_miss_ev, restart_type;
    unsigned restart_at;
    unsigned shot_hold;               /* vblank en que se dice la línea de un tiro a puerta, o 0: espera a ver si acaba en gol */
    int shot_hold_player, shot_hold_repeat, shot_hold_head;
    unsigned shot_last_v;             /* vblank + 1 del último tiro y su equipo (para "y otra vez", bit 2 de la raíz 33) */
    int shot_last_team, shot_repeat;
    int corner_team;                  /* el que saca el último córner, o -1 */
    int gx_header, gx_wood, gx_rebound, gx_long;   /* cómo fue el último gol (para la línea que lo comenta) */
    unsigned pass_at;
    int pass_team;
    unsigned corner_at;
    int cv_valid, cv_curved, cv_high, cv_center, cv_short;     /* lo medido del saque de esquina: curva, altura, centro (ver corner_measure) */
    /* marcador y goleadores */
    int snap[2], snap_ok;             /* goles de cada lado en el último vblank sin gol */
    int pre[2], pre_valid;            /* el marcador justo antes de que subiera el último gol */
    int expected_total;               /* goles del partido tras el último gol clasificado */
    unsigned pre_at;
    int was_behind[2];                /* el lado fue por detrás en algún momento */
    int ctx_ev;                       /* evento de la situación tras el último gol, -1 ninguno */
    int ctx_said;
    int scorer_n;
    int scorer_own;                  /* el último gol fue en propia puerta: no se nombra al goleador */                   
    int goal_n;                       /* goles del equipo que marcó, con el último */
    uint8_t goals_by[2][32];          /* por (equipo, ficha) */
    int corners;                      /* córners del partido */
    int16_t hit;                      /* el último código de toque con el balón en juego */
    unsigned hit_at;
} W;

static void r35_bits(int save, int cls, int side) {
    g_r35_nbits = 0;
    int team = W.shooter && W.shooter < 23 ? g_chara_team(W.shooter) : W.kick_team;
    if (team < 0 || team > 1) team = 0;
#define R35B(b) do { if (g_r35_nbits < 32) g_r35_bits[g_r35_nbits++] = (b); } while (0)
    r5_clock_t k;
    const int ok = r5_clock_read(&k);
    const int own = g_team_shots(team), oth = g_team_shots(team ^ 1);
    const int first_min = ok && k.start >= k.remain && (k.start - k.remain) < 60u * (unsigned)k.unit;
    if (ok && k.period == 0) R35B(1);
    if (first_min) { R35B(184); if (own == 2) R35B(2); if (own == 3) R35B(12); }
    if (!save && (cls & side) != 0 && ok && k.minute > 23 && own >= 0 && oth >= 0 && own + oth == 1) R35B(15);
    const int g_own = g_team_goals(team), g_oth = g_team_goals(team ^ 1);
    if (g_own >= 0 && g_oth >= 0 && g_own - g_oth == -1) { R35B(31); R35B(34); }
    /* La clase del golpeo (r2_shot_style, FUN_00337BE0) abre las ramas por tipo de jugada; sin clase concreta (10) queda el análisis genérico (49). */
    const int style = save ? 10 : r2_shot_style();
    if (style >= 2 && style <= 4) { R35B(76); R35B(118); if (style == 2) R35B(77); if (style == 3) R35B(80); }
    if (style == 6 || style == 7) { R35B(110); R35B(118); if (r2_shot_state() != 0x10) R35B(188); }
    if (style == 9) R35B(118);
    if (style == 5) R35B(143);
    if (!save && style == 10) R35B(49);
    if (!save) {                                             /* 147 a 159: tiro libre o golpeo largo (r2_shot35_bits) */
        int b2[12];
        const int n2 = r2_shot35_bits(b2, 12);
        for (int i = 0; i < n2; i++) R35B(b2[i]);
    }
    R35B(168);
    if (save) R35B(186);
#undef R35B
}
static unsigned g_miss_due;                  /* la raíz 34 espera R34_DELAY tras montarse la escena de córner o saque de puerta (0 = nada pendiente) */
static int g_miss_ev, g_miss_then;
static int g_r35_corner;                     /* la parada acabó en córner: valen las frases que lo nombran */
static void r35_after_miss(int save, int corner) {
    if (!g_script || !g_script || !p2_has_root(35) || !voice_active()) return;
    if (g_r35_due) return;
    g_r35_due = g_vblank + R35_DELAY;
    g_r35_save = save; g_r35_corner = corner;
    r35_bits(save, W.miss_cls, W.miss_side);                 /* el estado de la jugada, ahora: el marcador y los tiros pueden cambiar mientras espera la voz */
}

/* Condiciones (bits del contexto del evento) que sabemos medir; ver docs/ps2-comentarios.md. Lo demás, apagado. */
/* El bit de cada marcador (local, visitante) al descanso: la tabla de 0x3E5F30 del ejecutable (de 0-0 a 10-10). */
static const uint16_t k_score_bit[11][11] = {
    { 308, 310, 313, 318, 325, 334, 345, 358, 373, 390, 409 },
    { 309, 311, 315, 320, 327, 336, 347, 360, 375, 392, 411 },
    { 312, 314, 316, 322, 329, 338, 349, 362, 377, 394, 413 },
    { 317, 319, 321, 323, 331, 340, 351, 364, 379, 396, 415 },
    { 324, 326, 328, 330, 332, 342, 353, 366, 381, 398, 417 },
    { 333, 335, 337, 339, 341, 343, 355, 368, 383, 400, 419 },
    { 344, 346, 348, 350, 352, 354, 356, 370, 385, 402, 421 },
    { 357, 359, 361, 363, 365, 367, 369, 371, 387, 404, 423 },
    { 372, 374, 376, 378, 380, 382, 384, 386, 388, 406, 425 },
    { 389, 391, 393, 395, 397, 399, 401, 403, 405, 407, 427 },
    { 408, 410, 412, 414, 416, 418, 420, 422, 424, 426, 428 },
};

static void ctx_bits(int e, p2_ctx *c) {
    switch (e) {
    case EV_KICKOFF:                                /* raíz 4: bit 0 = primera parte (los demás son competiciones y finales) */
        p2_ctx_set(c, 0, 1);
        r5_kickoff_bits(c, 0);                      /* prórroga: 22 y 25 */
        break;
    case EV_SECOND_HALF:                            /* raíz 4: bit 20 = segunda parte */
        p2_ctx_set(c, 20, 1);
        r5_kickoff_bits(c, 1);
        break;
    case EV_SAVE_CORNER:                            /* raíz 53, bit 29: córner tras parada ("save_corner") */
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 29, 1); p2_ctx_set(c, 5, W.corner_again);
        break;
    case EV_CORNER:                                 /* raíz 53, bit 5: "tienen la ocasión de sacar otro córner" (30 s) */
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 5, W.corner_again);
        break;
    case EV_THROW_IN:                               /* raíz 24: bit 1 = otro saque de banda en 8 s, bit 2 = en el campo contrario */
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 1, W.throw_again); p2_ctx_set(c, 2, W.throw_deep);
        {   /* bits 9 a 13: cómo salió el balón (corte de un defensor en su área, acción de portero o despeje) */
            int bits[6];
            const int nb = r2_throwin_bits(bits, 6);
            for (int i = 0; i < nb; i++) p2_ctx_set(c, bits[i], 1);
        }
        break;
    case EV_CORNER_WAIT:                            /* raíz 54: bit 1 = es el primer córner del equipo que saca (10 % de las veces habla) */
        p2_ctx_set(c, 0, 1);
        p2_ctx_set(c, 1, W.corner_team >= 0 && W.corners_t[W.corner_team] == 1);
        break;
    case EV_FULL_TIME:                              /* raíz 75: bit 0 = el partido no es de tipo 0x12 (FUN_0033D2F0); la tanda la lleva roots_r4.c (bit 10) */
        p2_ctx_set(c, 0, 1);
        break;
    case EV_HALF_TIME: {                            /* raíz 73 (FUN_0033F850): el bit 2 es el pitido del descanso; 307 y el de la tabla, el marcador */
        p2_ctx_set(c, 0, 1);
        p2_ctx_set(c, 2, 1);
        const int g0 = g_team_goals(0), g1 = g_team_goals(1);
        if (g0 >= 0 && g1 >= 0 && g0 < 11 && g1 < 11) { p2_ctx_set(c, 307, 1); p2_ctx_set(c, k_score_bit[g0][g1], 1); }
        break;
    }
    /* Los guiones de estos eventos piden bits de situación que el PS2 saca de su estado de juego. Aquí se encienden solo los que
     * dicen la jugada de forma genérica, mirando lo que dice cada línea (docs/ps2-audio.md). Con lo demás apagado el PS2 calla
     * muchas veces, y el plugin también (un pase hacia delante, por ejemplo, no se comenta). */
    case EV_INTERCEPTION:                           /* raíz 17: el bit 6 es la condición de la raíz; 3 y 4 "lo cortó", "cortó el pase" */
        {   /* FUN_0032A050: la zona del que corta (antes se encendían el 3 y el 4 siempre, y la hoja 4 tapaba a la 3, donde está Iñaki: "Horroroso ese pase") */
            int bits[8];
            const int nb = r2_interception_bits(g_icpt_player, bits, 8);
            for (int i = 0; i < nb; i++) p2_ctx_set(c, bits[i], 1);
        }
        break;
    case EV_TACKLE:                                 /* raíz 19: bit 1 "buen corte" con el 2 o el 3 */
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 1, 1); p2_ctx_set(c, 2 + (int)(crand() & 1), 1);
        break;
    case EV_DRIBBLE:                                /* raíz 20: bits 21 "sigue avanzando" y 22 "¿encontrará a alguien solo?" */
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 21, 1); p2_ctx_set(c, 22, 1);
        break;
    case EV_FOUL: {                                 /* raíz 40 (FUN_00348010): zona peligrosa (39), área (1), faltas del equipo (38 o 40)...; sin jugadores, solo el 38 */
        int bits[12];
        const int nb = r3_foul40_bits(W.foul_n, bits, 12);
        if (nb < 0) { p2_ctx_set(c, 0, 1); p2_ctx_set(c, 38, 1); }
        for (int i = 0; i < nb; i++) p2_ctx_set(c, bits[i], 1);
        break;
    }
    /* raíz 34 (FUN_00336E10): un tiro que no entró. Clase 2 = "cerca" (bits 17 a 20), 3 = "sin precisión" (26 a 29), 4 = "muy desviado"
     * (31 a 34); dentro de cada una, el último bit es la línea genérica y el tercero la de "por encima". Madera: 4, 8 y 6 (poste) o 7 (larguero).
     * 12 = por el lateral de la red. De izquierda o derecha (17, 18, 26, 27, 31, 32) no se mide.
     * Bit 1, en las cuatro clases: la voz está casi libre (FUN_00333030(24000)); lo pide la rama c1 (desviado, madera), que no habla encima. */
    case EV_SHOT_CHANCE:
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 12, 1);
        break;
    case EV_SHOT_NEAR:
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 1, voice_free(24000));
        p2_ctx_set(c, 13, 1); p2_ctx_set(c, 20, 1); p2_ctx_set(c, 19, W.miss_over);
        r5_miss_bits(c, 2, W.miss_side);
        break;
    case EV_SHOT_MISS:
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 1, voice_free(24000));
        p2_ctx_set(c, 13, 1); p2_ctx_set(c, 29, 1); p2_ctx_set(c, 28, W.miss_over);
        r5_miss_bits(c, 3, W.miss_side);
        break;
    case EV_SHOT_WILD:
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 1, voice_free(24000));
        p2_ctx_set(c, 13, 1); p2_ctx_set(c, 34, 1); p2_ctx_set(c, 33, W.miss_over);
        r5_miss_bits(c, 4, W.miss_side);
        break;
    case EV_WOODWORK:
        p2_ctx_set(c, 0, 1); p2_ctx_set(c, 1, voice_free(24000));
        p2_ctx_set(c, 4, 1); p2_ctx_set(c, 8, 1);
        p2_ctx_set(c, fabsf(W.wood_z) >= 889.0f ? 6 : 7, 1);   /* poste (fuera de 889) o larguero (dentro) */
        p2_ctx_set(c, 5, W.wood_repeat);
        break;
    case EV_GOAL:                                   /* FUN_00314f30, evento 78 */
        p2_ctx_set(c, 8, 1);                        /* gol de juego (no en propia ni penal) */
        p2_ctx_set(c, 45, W.goal_n > 1); p2_ctx_set(c, 46, W.goal_n == 2); p2_ctx_set(c, 47, W.goal_n == 3);
        p2_ctx_set(c, 48, W.goal_n == 4); p2_ctx_set(c, 49, W.goal_n == 5);
        p2_ctx_set(c, 11, W.hit == 8 && g_vblank - W.hit_at < 180);   /* de cabeza */
        break;
    case EV_SHOT:                                   /* FUN_003376b0, evento 16: el bit 1 es "no fue de cabeza"; el 2, un tiro del mismo equipo hace menos de 5 s */
        p2_ctx_set(c, 0, voice_free(12000));       /* FUN_003376B0: bit 0 = FUN_00333030(12000) */
        p2_ctx_set(c, 2, W.shot_repeat);
        {   /* FUN_003376B0: desde lejos, vaselina, por encima, cabezazo (los leen del toque del tiro; ver r2_shot33_bits) */
            int bits[12], head = W.shot_hold_head;
            const int nb = r2_shot33_bits(g_name_player > 0 && g_name_player < 23 ? g_name_player : 0, W.shot_x * (float)attack_dir(W.kick_team), bits, 12);
            if (nb < 0) p2_ctx_set(c, 1, !W.shot_hold_head);        /* sin toque de tiro en el anillo: el bit 1 por el código del balón */
            for (int i = 0; i < nb; i++) { p2_ctx_set(c, bits[i], 1); if (bits[i] == 18) head = 1; }
            if (head) { p2_ctx_set(c, 1, 1); p2_ctx_set(c, 18, 1); }   /* la rama de cabezazo (c18); un remate de cabeza en palomita no apaga la raíz */
            /* El grito del nombre es solo para el golpeo con el pie: un remate de cabeza (también en palomita u horizontal) no lleva nombre (usuario, PS2). Sin jugador, la hoja del nombre calla
             * y el guion sigue con las frases de cabezazo ("Saltó más que todos para llegar a ese balón"). */
            if (head) g_name_player = -1;
        }
        break;
    case EV_GOAL_KICK:                              /* FUN_00320030, evento 33 */
        p2_ctx_set(c, 0, 1);
        break;
    case EV_FREEKICK_WAIT: {                        /* raíz 49 (FUN_00345A00): el bit 0 es "el balón está a más de 6732 del que lo saca, hacia la portería rival" */
        int bits[16];
        const int nb = r3_fk_wait_bits(bits, 16);
        for (int i = 0; i < nb; i++) p2_ctx_set(c, bits[i], 1);
        break;
    }
    case EV_CORNER_KICK: case EV_CORNER_SHORT:      /* raíz 55 (FUN_0031F480): 0 voz libre, 3 padre de las hojas de balón con efecto, alto o bajo */
        p2_ctx_set(c, 0, voice_idle());
        p2_ctx_set(c, 9, W.cv_short);                  /* c9: "Saca en corto" */
        if (W.cv_valid && !W.cv_short) {
            p2_ctx_set(c, 3, 1);
            p2_ctx_set(c, 4, W.cv_curved);             /* c4: "la cuelga con efecto" (medido por la curva del balón) */
            p2_ctx_set(c, 5, !W.cv_curved);
            p2_ctx_set(c, 6, !W.cv_curved && W.cv_high);   /* c6: "balón perfecto para cabecear / la lanzó alta" */
            p2_ctx_set(c, 7, !W.cv_curved && !W.cv_high);  /* c7: "la lanza baja" */
            p2_ctx_set(c, 11, W.cv_center);            /* c11: "¡lo lanzas al centro!" */
        }
        break;
    case EV_OFFSIDE:                                /* raíz 36: el bit 0 es la voz libre (FUN_00333030) */
        p2_ctx_set(c, 0, voice_idle());
        break;
    default:                                        /* condición de raíz "normal": casi todas las raíces la piden */
        p2_ctx_set(c, 0, 1);
        break;
    }
}


#define THROW_DEEP_X   7193.0f           /* FUN_003204B0: el saque de banda más allá de 7193 del centro, hacia la portería rival */
#define GOAL_LINE_X   13465.0f
#define GOAL_POST_Z     939.0f
#define GOAL_BAR_Y      625.0f
#define SHOT_RANGE_X   6000.0f
#define SHOT_WIDE_Z    2600.0f
static int kick_is_shot(const ball_t *b) {
    const float x = b->x, z = b->z, vx = b->x - b->px, vz = b->z - b->pz;
    if (fabsf(x) < SHOT_RANGE_X || fabsf(vx) < 20.0f * g_step_30() || (x > 0) != (vx > 0)) return 0;
    const float steps = (GOAL_LINE_X - fabsf(x)) / fabsf(vx);
    return steps < 0.0f || fabsf(z + vz * steps) < SHOT_WIDE_Z;
}
static int kick_is_wild(const ball_t *b) {
    const float vx = b->x - b->px;
    return fabsf(b->x) >= SHOT_RANGE_X && (b->x > 0) == (vx > 0) && fabsf(vx) >= 20.0f * g_step_30();
}

/* Clase del tiro que no entró (FUN_00336B80 con la tabla de FUN_00338360 para el español: floats 0x450C3000, 0x44886000, 0x44F10000 y 0x44420000).
 * Con el balón ya fuera, por la línea de fondo: |z| > 2243 o altura > 1928 = clase 4 (muy desviado); |z| > 1091 o altura > 776 = clase 3 (sin precisión);
 * el resto, clase 2 (cerca). Primero se mira el lado y luego la altura. Son las distancias al centro de la portería (no a los palos). */
#define MISS_Z_FAR   2243.0f
#define MISS_Z_MID   1091.0f
#define MISS_H_FAR   1928.0f
#define MISS_H_MID    776.0f
static int miss_class(float az, float height) {
    if (az > MISS_Z_FAR) return 4;
    if (az > MISS_Z_MID) return 3;
    if (height > MISS_H_FAR) return 4;
    if (height > MISS_H_MID) return 3;
    return 2;
}
static int miss_event(const ball_t *b) {
    const float az = fabsf(b->z), height = -b->y;
    W.miss_over = az < 963.0f;
    W.miss_side = r5_miss_side(b->x, b->z, height);
    const int cls = miss_class(az, height);
    W.miss_cls = cls;
    const int e = cls == 4 ? EV_SHOT_WILD : cls == 3 ? EV_SHOT_MISS : EV_SHOT_NEAR;
    return e;
}

/* +1 si el equipo t ataca hacia +x: su portero está en el otro extremo. Los porteros son los
 * registros 1 y 12, pero a qué equipo pertenece cada uno cambia en el descanso. */
static int attack_dir(int t) {
    const int k = g_chara_team(1) == t ? 1 : 12;
    return g_chara_x(k) < 0.0f ? 1 : -1;
}
static int kicker_team(int holder, int last_toucher) {
    const int k = holder && holder < 23 ? holder : last_toucher;
    return k && k < 23 ? g_chara_team(k) : 0;
}

static unsigned g_last_line;
static unsigned g_last_name;
static unsigned g_name_at[23];
#define NAME_GAP (60u * 3)         /* antirrebote entre dos nombres del mismo jugador; el PS2 no tiene espera propia */
#define NAME_GLOBAL_GAP 30u

/* Los ids especiales de las hojas del guion: 0x01000000 + forma es el nombre del jugador del evento (0 solo, 5 "y ...", 6 "ahí ...",
 * 7 a gritos); el jugador lo fija quien lanza el evento.
 *
 * El guion del PS2 reparte la raíz 9 entre tres hojas casi iguales (nombre solo al 100 %, "y ..." y "ahí ..." al 60 %), pero en el PS2 real casi
 * siempre se oye el nombre solo; "ahí está X" sale de vez en cuando y "y X" solo detrás de otro nombre ("Y Essien", "y Lampard", "ahí está
 * Essien y Makelele"; observación del usuario con la 0.15, que decía "ahí está" en 11 de 58 nombres y "y" suelto en 17). El guion no dice por qué
 * (las hojas no traen condición), así que el anfitrión lo decide: HIPÓTESIS de frecuencias.
 *   - "y X": solo si hace menos de NAME_AND_WINDOW sonó otro nombre, y con el NAME_AND_PCT % de las veces que lo elige el guion.
 *   - "ahí está X": el NAME_THERE_PCT % de las veces que lo elige el guion y nunca dos seguidas.
 * Una hoja que no suena deja que el guion pruebe con otra (modo 5 de la rama), y el nombre solo siempre suena. */
#define NAME_AND_WINDOW (60u * 6)
#define NAME_AND_PCT    70
#define NAME_THERE_PCT  20
static int g_name_player = -1;
static int g_last_form = -1;                /* forma del último nombre dicho (0, 5, 6 o 7) */
static int special_clip(uint32_t id) {
    if ((id >> 24) != 1) return -1;
    const uint32_t form = id & 0xFFu;
    const int f = form == 5 ? 0 : form == 6 ? 1 : form == 7 ? 2 : -1;     /* p2_name_form: 0 "y", 1 "ahí está", 2 a gritos */
    int c = g_callname(g_name_player);
    if (c < 0) { if (g_log) plog("[comm] v%u nombre (forma %u) sin callname para el jugador %d", g_vblank, (unsigned)form, g_name_player); return -1; }
    if (form == 5 && (!g_last_name || g_vblank - g_last_name >= NAME_AND_WINDOW || (int)(crand() % 100u) >= NAME_AND_PCT)) return -1;
    if (form == 6 && (g_last_form == 6 || (int)(crand() % 100u) >= NAME_THERE_PCT)) return -1;
    if (f >= 0) {
        /* Las formas "y X", "ahí está X" y a gritos solo existen para 391 nombres (la tabla del PS2 que trae el guion, 0_text.afs). A un jugador sin ella NO se le dice
         * el nombre normal en su lugar (0.21, orden del usuario): la hoja calla y el guion prueba la siguiente (en el tiro, las de "desde lejos", "vaselina"...). */
        const int v = c < 65535 ? p2_name_form(c, f) : -1;
        if (v < 0) {
            if (g_log) plog("[comm] v%u nombre (forma %u): el callname %d no tiene esa variante, no se dice", g_vblank, (unsigned)form, c);
            return -1;
        }
        c = v;
    }
    if ((uint32_t)c >= g_bank->count || bank_size(g_bank, (uint32_t)c) < 200) {
        if (g_log) plog("[comm] v%u nombre (forma %u): clip %d vacío", g_vblank, (unsigned)form, c);
        return -1;
    }
    g_last_form = (int)form;
    return c;
}

/* Los huecos de un descriptor del guion (FUN_00330ab0): la clase 2 es el nombre de un jugador (FUN_0032fbd0). Con kind 1 y which 1 es la forma
 * sola del que lleva el balón: los clips 7350-7363, 7951-7956 y 7992-7994 del español ("... ha marcado un gol en este partido", "... parece
 * cansado") empiezan por ese nombre. Con side 3 un nombre genérico no suena (el clip va sin sujeto, como en el PS2). */
static int slot_clip(int cls, int side, int kind, int which) {
    if (cls != 2 || kind != 1 || which != 1) return -1;          /* los otros huecos (clasificación de la liga, rachas) no se miden en la PSP */
    const int c = g_callname(g_name_player);
    if (c < 0 || c >= 65535 || (uint32_t)c >= g_bank->count || bank_size(g_bank, (uint32_t)c) < 200) return -1;
    (void)side;
    return c;
}

/* El jugador que coge el balón (raíz 9, FUN_0032AF40): el guion elige la forma del nombre; solo se enciende el bit 0. */
/* ¿Se llama a este jugador por su nombre? FUN_0032C5C0 lanza la raíz 9 solo con un pase a un compañero (los dos del mismo equipo). La zona
 * (ni último tercio, ni zona honda, ni área propia) la decide el bit 0 de la raíz, que pone ps2_name_event con r2_name_zone_ok (FUN_0032B0E0). */
static int name_reception_ok(int holder) {
    const int lt = W.last_toucher;
    if (!lt || lt >= 23 || holder == lt) return 0;
    const int t = g_chara_team(holder);
    return t <= 1 && g_chara_team(lt) == t;
}

static int ps2_name_event(int player) {
    g_name_player = player;
    p2_ctx c;
    p2_line out[3];
    p2_ctx_clear(&c, g_level, voice_speaking() != 0);
    p2_ctx_set(&c, 0, r2_name_zone_ok(player));         /* A2: FUN_0032B0E0 pone el bit 0 solo fuera del último tercio, de la zona honda y del área propia */
    {   /* bits 6 a 11 (FUN_0032B0E0): los goles del jugador en el partido; "ha marcado un gol...", "hat-trick..." (20 % de las veces) */
        const int tm = g_chara_team(player), sl = g_chara_slot(player);
        const int n = tm < 2 && sl < 32 ? W.goals_by[tm][sl] : 0;
        p2_ctx_set(&c, 6, n != 0); p2_ctx_set(&c, 7, n == 1); p2_ctx_set(&c, 8, n == 2);
        p2_ctx_set(&c, 9, n == 3); p2_ctx_set(&c, 10, n == 4); p2_ctx_set(&c, 11, n > 4);
    }
    const int n = p2_play(9, &c, out, 3);
    if (n <= 0) return 0;
    for (int i = 0; i < n; i++) seq_add_d(out[i].clip, 2, out[i].delay_ms);
    seq_pump();
    g_last_name = g_name_at[player] = g_vblank;
    if (g_log) plog("[comm] v%u nombre del jugador %d (raíz 9) -> %d líneas", g_vblank, player, n);
    return n;
}

static int ps2_score_line(void);
static int ps2_goal_on(void);
static void say_goal_score(void) {
    if (ps2_goal_on() && p2_has_root(6)) ps2_score_line();       /* el PS2: la raíz 6, solo hasta cinco goles */
}

/* Sigue el marcador cada vblank: guarda el último valor sin gol y, cuando sube, el de justo antes. Así la
 * situación de un gol se conoce aunque el juego cuente el gol un poco antes o un poco después de su bandera. */
static void track_score(void) {
    const int g0 = g_team_goals(0), g1 = g_team_goals(1);
    if (g0 < 0 || g1 < 0) return;
    /* el marcador sube antes de la bandera de gol: se guarda el de antes. Si sube después, es el gol que ya
     * se clasificó y llega tarde: no cuenta como el siguiente. */
    if (W.snap_ok && g0 + g1 > W.snap[0] + W.snap[1] && g0 + g1 > W.expected_total) {
        W.pre[0] = W.snap[0]; W.pre[1] = W.snap[1];
        W.pre_valid = 1; W.pre_at = g_vblank;
    }
    W.snap[0] = g0; W.snap[1] = g1; W.snap_ok = 1;
    if (g0 < g1) W.was_behind[0] = 1;
    if (g1 < g0) W.was_behind[1] = 1;
}

/* La situación del marcador tras un gol del equipo t (los bits de situación de la raíz 67). */
static void classify_goal(int t, int own) {
    W.ctx_ev = SIT_NONE;
    int b[2];
    if (W.pre_valid && g_vblank - W.pre_at < 600) { b[0] = W.pre[0]; b[1] = W.pre[1]; }
    else if (W.snap_ok) { b[0] = W.snap[0]; b[1] = W.snap[1]; }
    else return;
    W.pre_valid = 0;
    W.expected_total = b[0] + b[1] + 1;
    if (own || t < 0 || t > 1) return;
    const int bs = b[t], bo = b[1 - t], as = bs + 1;
    W.goal_n = as;
    W.goal_opp = bo;
    if (bs + bo == 0) W.ctx_ev = SIT_FIRST;
    else if (as == bo) W.ctx_ev = SIT_EQUALIZER;
    else if (bs == bo) W.ctx_ev = W.was_behind[t] ? SIT_COMEBACK : SIT_LEAD_TIE;
    else if (bs > bo) W.ctx_ev = SIT_EXTEND;
    else { const int d = bo - as; W.ctx_ev = d >= 4 ? SIT_REDUCE4 : SIT_REDUCE1 + d - 1; }
}

/* La presentación del guion (raíz 2: Rivero y luego Iñaki), una sola vez por partido. El PS2 no dice los equipos. */
static void say_intro(void) {
    W.intro_said = 1;
    p2_line ln[4];
    int n = 0;
    if (g_script && p2_has_root(2)) {               /* guion 2 del PS2: la bienvenida de Rivero y la respuesta de Iñaki */
        p2_ctx c;
        p2_ctx_clear(&c, g_level, 0);
        p2_ctx_set(&c, 0, 1);
        const int night = (int)(crand() & 1);
        p2_ctx_set(&c, 11 + night, 1);               /* 11 = tarde, 12 = noche */
        r4_set_night(night);                         /* la despedida del final (raíz 77) usa la misma hora */
        n = p2_play(2, &c, ln, 4);
    }
    if (n >= 1) {
        g_events++;
        g_nseq = 0;
        seq_add_d(ln[0].clip, 5, ln[0].delay_ms);              /* el PS2 no dice los equipos en la presentación (usuario, 0.31) */
        for (int i = 1; i < n; i++) seq_add_d(ln[i].clip, 5, ln[i].delay_ms);
        seq_pump();
        g_intro_live = 1;
        r1_prematch(&g_r1host, 0);                  /* raíz 5: la charla de antes del saque, tras la presentación */
        if (g_log) plog("[comm] v%u presentación del guion del PS2 (%d líneas)", g_vblank, n);
        return;
    }
}

/* Tras el gol, el PS2 juega la raíz 67 entera (FUN_00319010): la situación del marcador, el minuto, cómo fue el gol y los goles del jugador,
 * una línea tras otra. Los bits de situación salen del marcador (las hojas lo confirman: 56 el primer gol,
 * 58 el empate, 67 y 69 ponerse por delante, 75 y 83 a 86 ampliar, 77 a 82 acortar). No se mide el minuto (bits 0 a 39 y 45, 46, 51, 54). */
static int ps2_goal_on(void) { return g_script && p2_has_root(67); }

static int goal_aftermath(void) {
    p2_ctx c;
    p2_line out[8];
    p2_ctx_clear(&c, g_level, voice_speaking() != 0 || g_nseq > 0);
    if (W.scorer_team == 0 || W.scorer_team == 1) p2_ctx_team(&c, W.scorer_team, g_human_mode());   /* FUN_00319010: el equipo que marcó y el del humano */
    p2_ctx_set(&c, 40, 1);                                         /* gol normal (no en propia ni penalti) */
    const int d = W.goal_n - W.goal_opp;                           /* diferencia tras el gol, del que marcó */
    switch (W.ctx_ev) {
    case SIT_FIRST: p2_ctx_set(&c, 56, 1); break;
    case SIT_EQUALIZER: p2_ctx_set(&c, 58, 1); break;
    case SIT_COMEBACK: p2_ctx_set(&c, 67, 1); break;
    case SIT_LEAD_TIE: p2_ctx_set(&c, 69, 1); break;
    case SIT_EXTEND:
        if (d >= 3) p2_ctx_set(&c, 75, 1);
        /* FUN_00318380: 83 = código de situación > 0x10 (ventaja de 2 o más), 84 a 86 = exactamente 2, 3 y 4 goles (0x11, 0x12, 0x13); con 5 o más no hay ninguno de los tres */
        p2_ctx_set(&c, 83, 1);
        p2_ctx_set(&c, d == 4 ? 86 : d == 3 ? 85 : d == 2 ? 84 : -1, 1);
        break;
    case SIT_REDUCE1: case SIT_REDUCE2: case SIT_REDUCE3: case SIT_REDUCE4:
        p2_ctx_set(&c, 77, 1);
        p2_ctx_set(&c, W.ctx_ev == SIT_REDUCE1 ? 78 : W.ctx_ev == SIT_REDUCE2 ? 80 : W.ctx_ev == SIT_REDUCE3 ? 81 : 82, 1);
        break;
    default: break;
    }
    r5_goal_bits(&c, W.scorer_team, W.goal_n + W.goal_opp, W.ctx_ev == SIT_EQUALIZER, W.ctx_ev == SIT_REDUCE1);   /* R5: el minuto */
    p2_ctx_set(&c, 89, 1);                                         /* la rama de cómo fue el gol */
    if (W.scorer_n == 3) { p2_ctx_set(&c, 91, 1); p2_ctx_set(&c, 94, 1); }                 /* triplete */
    if (W.scorer_n >= 2) p2_ctx_set(&c, 108, 1);                                           /* "marcó de nuevo" */
    p2_ctx_set(&c, 109, W.scorer_n == 2); p2_ctx_set(&c, 110, W.scorer_n == 4); p2_ctx_set(&c, 111, W.scorer_n == 5);
    if (W.gx_rebound) p2_ctx_set(&c, 98, 1);                                               /* de rechace */
    if (W.gx_wood) p2_ctx_set(&c, 99, 1);                                                  /* tras dar en la madera */
    if (W.gx_long) p2_ctx_set(&c, 104, 1);                                                 /* desde lejos */
    if (W.gx_header) p2_ctx_set(&c, 121, 1);                                               /* de cabeza */
    const int n = p2_play(67, &c, out, 8);
    if (g_log) plog("[comm] v%u tras el gol (situación %s, goles %d-%d, cabeza %d, madera %d, rechace %d, lejos %d) -> %d líneas", g_vblank,
                    W.ctx_ev >= 0 ? k_sit[W.ctx_ev] : "-", W.goal_n, W.goal_opp, W.gx_header, W.gx_wood, W.gx_rebound, W.gx_long, n);
    if (n <= 0) return 0;
    g_events++;
    g_nseq = 0;
    for (int i = 0; i < n; i++) seq_add_d(out[i].clip, 6, out[i].delay_ms);
    seq_pump();
    return n;
}

/* El bit del marcador (a >= b) en la raíz 6 (FUN_0031D6D0): el de la fila es el padre; el de "va ganando" es el padre + 1 y el de "va perdiendo",
 * el padre + 2 (en los empates solo hay el padre). Sale de las hojas de marcador del guion. Más de cinco goles no hay. */
static const uint16_t k_line_bit[6][6] = {
    {   0,   0,   0,   0,   0,   0 },
    { 284, 299,   0,   0,   0,   0 },
    { 287, 300, 312,   0,   0,   0 },
    { 290, 303, 313, 322,   0,   0 },
    { 293, 306, 316, 323, 329,   0 },
    { 296, 309, 319, 326, 330, 333 },
};

static int ps2_score_line(void) {
    const int g0 = g_team_goals(0), g1 = g_team_goals(1);
    if (g0 < 0 || g1 < 0) return 0;
    const int a = g0 > g1 ? g0 : g1, b = g0 > g1 ? g1 : g0;
    if (a > 5 || !k_line_bit[a][b]) return 0;
    p2_ctx c;
    p2_line out[4];
    p2_ctx_clear(&c, g_level, voice_speaking() != 0);
    p2_ctx_set(&c, 0, 1);
    const int parent = k_line_bit[a][b];
    p2_ctx_set(&c, parent, 1);
    if (a != b) {
        const int scorer_leads = W.scorer_team < 0 || (W.scorer_team == 0) == (g0 > g1);
        p2_ctx_set(&c, parent + (scorer_leads ? 1 : 2), 1);
    }
    r5_score_line_bits(&c, g0 + g1);                               /* R5: bits de minuto (173, 174) y un solo gol (175) */
    const int n = p2_play(6, &c, out, 4);
    if (g_log) plog("[comm] v%u marcador %d-%d (raíz 6) -> %d líneas", g_vblank, g0, g1, n);
    if (n <= 0) return 0;
    g_events++;
    for (int i = 0; i < n; i++) seq_add_d(out[i].clip, 6, out[i].delay_ms);
    seq_pump();
    return n;
}

/* Las raíces de roots_r4.c (tanda de penaltis, final, comentario tras el gol) hablan por este anfitrión. */
static int r4_rnd(void) { return crand(); }
static void r4_say(const p2_line *ln, int n, int prio) {
    for (int i = 0; i < n; i++) seq_add_d(ln[i].clip, prio, ln[i].delay_ms);
    g_events++;
    seq_pump();
}
static r4_host_t r4_host(void) {
    r4_host_t h = { g_level, g_vblank, voice_speaking() != 0 || g_nseq > 0, r4_rnd, r4_say, W.was_behind };
    return h;
}

/* El PS2 no comenta el saque de banda, el de puerta ni el córner al silbato sino cuando la escena del saque está montada: el emisor
 * (FUN_003204B0, FUN_00320030, FUN_0031FC30) lo lanza el vigilante de FUN_00320B60 / FUN_003208E0 en cuanto FUN_00BD9D90, 00BD9E70 o 00BDA430 dan cierto,
 * es decir, fase 4, el byte 0x5926FD (PSP 0x08A2FEFD) a 1 y el tipo de saque 1, 2 o 3. En un partido eso pasa unos 2 s después del silbato (al
 * entrar la fase 14). Comentarlo al silbato lo adelantaba (queja del usuario). Si el byte no llega a ponerse, se comenta al entrar en la fase 14 o,
 * como último recurso, a los 6 s, para no perder el comentario. */
#define RESTART_FALLBACK (60u * 6u)
static void defer_restart(int ev, int type, int miss_ev) {
    W.restart_pending = 1; W.restart_ev = ev; W.restart_type = type; W.restart_miss_ev = miss_ev; W.restart_at = g_vblank;
}
/* Saque de esquina: se mira la trayectoria del balón durante el primer segundo para la raíz 55 (FUN_0031F480). El PS2 decide "la cuelga con efecto" (bit 4), "alta" (6) y "baja" (7)
 * con datos del mando y del golpeo que la PSP no deja leer; el usuario propuso medir la curva del balón: el ángulo que gira su velocidad horizontal entre el principio y el final del
 * vuelo. HIPÓTESIS (umbrales sin afinar): efecto si gira más de CV_CURVE_DEG grados, alta si sube más de CV_HIGH, centro si acaba a menos de 2344 del eje. */
#define CV_N 48
#define CV_EVAL 40u
#define CV_CURVE_DEG 12.0f
#define CV_HIGH 450.0f
static float g_cv_x[CV_N], g_cv_z[CV_N], g_cv_apex;
static void corner_sample(unsigned dt, const ball_t *b) {
    if (dt == 0) g_cv_apex = 0.0f;
    g_cv_x[dt] = b->x; g_cv_z[dt] = b->z;
    if (-b->y > g_cv_apex) g_cv_apex = -b->y;
}
static void corner_measure(void) {
    W.cv_valid = W.cv_curved = W.cv_high = W.cv_center = 0;
    const float unit = g_step_30();
    int i0 = -1;
    for (int i = 1; i < CV_N - 36 && i0 < 0; i++) {
        const float dx = g_cv_x[i] - g_cv_x[i - 1], dz = g_cv_z[i] - g_cv_z[i - 1];
        if (dx * dx + dz * dz > (40.0f * unit) * (40.0f * unit)) i0 = i;
    }
    if (i0 < 0) return;
    const float ax = g_cv_x[i0 + 6] - g_cv_x[i0 + 2], az = g_cv_z[i0 + 6] - g_cv_z[i0 + 2];
    const int e = (int)CV_EVAL;
    const float bx = g_cv_x[e] - g_cv_x[e - 8], bz = g_cv_z[e] - g_cv_z[e - 8];
    const float na = sqrtf(ax * ax + az * az), nb = sqrtf(bx * bx + bz * bz);
    if (na < 1.0f || nb < 1.0f) return;
    float cs = (ax * bx + az * bz) / (na * nb);
    if (cs > 1.0f) cs = 1.0f; else if (cs < -1.0f) cs = -1.0f;
    const float deg = acosf(cs) * 57.29578f;
    W.cv_valid = 1;
    W.cv_curved = deg > CV_CURVE_DEG;
    W.cv_high = g_cv_apex > CV_HIGH;
    W.cv_center = fabsf(g_cv_z[e]) < 2344.0f;
    if (g_log) plog("[comm] v%u córner: gira %.1f grados, altura máxima %.0f, z final %.0f -> %s%s%s", g_vblank, deg, g_cv_apex, g_cv_z[e],
                    W.cv_curved ? "con efecto" : "sin efecto", W.cv_high ? ", alta" : ", baja", W.cv_center ? ", al centro" : "");
}

static void restart_tick(int p1) {
    if (g_miss_due && g_vblank >= g_miss_due) {
        g_miss_due = 0;
        if (p1 != 1) { event(g_miss_ev); if (!g_event_lines && g_miss_then >= 0) event(g_miss_then); }   /* la tarea calla si el saque ya se sacó */
    }
    if (!W.restart_pending) return;
    const int ready = g_restart_ready() == 1 && g_restart_type() == (uint8_t)W.restart_type && mem_r8(A_SCENE_LOCK) == 0;
    const int why = ready ? 1 : p1 == 14 ? 2 : g_vblank - W.restart_at > RESTART_FALLBACK ? 3 : 0;
    if (!why) return;
    W.restart_pending = 0;
    if (g_log) plog("[comm] v%u saque listo (%s; byte 0x08A2FEFD=%u fase %d tipo %u), %u vblanks tras el silbato -> %s", g_vblank,
                    why == 1 ? "escena montada" : why == 2 ? "entra la fase 14" : "tiempo máximo", (unsigned)g_restart_ready(), p1,
                    (unsigned)g_restart_type(), g_vblank - W.restart_at, k_event[W.restart_ev]);
    if (W.restart_miss_ev < 0) event(W.restart_ev);
    else {
        /* Un tiro que sale por la línea de fondo o a córner es UNA jugada: o suena la línea del saque ("el balón salió y es saque de puerta") o la del
         * tiro que no entró (raíz 34), no las dos seguidas (queja del usuario con la 0.15: "salió el balón" y otro comentario sobre lo mismo). Se
         * sortea cuál va primero; si calla, se prueba la otra. */
        /* En el PS2 la línea del saque (52, 53) sale al montarse la escena y la del tiro (34) 26 ticks después (FUN_00337480): ese orden y esa espera. */
        const int first_miss = crand() & 1;
        const int m = W.restart_miss_ev;
        if (!first_miss) {
            event(W.restart_ev);
            if (!g_event_lines) { g_miss_due = g_vblank + R34_DELAY; g_miss_ev = m; g_miss_then = -1; }
        } else { g_miss_due = g_vblank + R34_DELAY; g_miss_ev = m; g_miss_then = W.restart_ev; }
        /* raíz 35: Iñaki comenta la jugada tras la repetición, hable la línea del saque de puerta o la del tiro (el PS2 las crea juntas con la 34; 0.24, antes solo seguía a la del tiro) */
        if (m == EV_SHOT_NEAR || m == EV_SHOT_MISS || m == EV_SHOT_WILD) r35_after_miss(0, 0);
    }
    /* El portero rechazó el balón y acabó en córner: Iñaki puede decir "Buen despeje que se va a córner" o "Han concedido córner" (solo entonces; ver r35_tick). */
    if (W.restart_ev == EV_SAVE_CORNER) { if (g_r35_due) g_r35_corner = 1; else r35_after_miss(1, 1); }
}

#define SHOT_HOLD 2u                   /* la raíz 33 corre un tick (2 vblanks) después de juzgar el tiro: FUN_00337FF0 crea FUN_003376B0 sin espera (0.30; antes 6) */
static void fire_shot(void) {
    W.shot_hold = 0;
    W.shot_repeat = W.shot_hold_repeat;
    g_name_player = W.shot_hold_player;
    event(EV_SHOT);
}

static void r35_tick(int p0, int p1) {
    if (!g_r35_due) return;
    if (p0 != 4 || g_score_pending || W.goal_at) { g_r35_due = 0; return; }
    if (g_vblank < g_r35_due || g_paused()) return;
    if (g_miss_due) return;                                                        /* FUN_003384E0: la tarea de la raíz 34 aún no ha corrido */
    if (!mem_r8(A_PS2_591F14) && (voice_speaking() || g_nseq)) return;              /* FUN_00332FA0: la voz habla o tiene cola: otro tick */
    g_r35_due = 0;
    if (p1 == 1 && !mem_r8(A_PS2_591F14)) {                                         /* bit 0: el juego ya se reanudó (bandera 3 apagada): calla */
        if (g_log) plog("[comm] v%u raíz 35: el juego se reanudó antes de que callara la voz", g_vblank);
        return;
    }
    p2_ctx c;
    p2_line out[6];
    p2_ctx_clear(&c, g_level, 0);
    p2_ctx_set(&c, 0, 1);
    for (int i = 0; i < g_r35_nbits; i++) p2_ctx_set(&c, g_r35_bits[i], 1);
    /* En la rama del portero (bit 186) las frases "Buen despeje que se va a córner" (4074 y 3445) y "Han concedido córner" (4078 y 3449) solo valen si el balón salió a córner tras
     * la parada; en cualquier otra parada se elige otra de las 7 hojas (el usuario: esa frase es solo para cuando el portero la rechaza y la saca a córner). */
    int n, tries = 0, bad;
    do {
        n = p2_play(35, &c, out, 6);
        bad = 0;
        for (int i = 0; i < n && g_r35_save && !g_r35_corner; i++)
            if (out[i].clip == 4074 || out[i].clip == 3445 || out[i].clip == 4078 || out[i].clip == 3449) bad = 1;
    } while (bad && ++tries < 8);
    if (bad) n = 0;
    if (g_log) {
        char b[160] = "";
        for (int i = 0; i < g_r35_nbits; i++) snprintf(b + strlen(b), sizeof b - strlen(b), "%s%d", i ? "," : "", g_r35_bits[i]);
        plog("[comm] v%u raíz 35 (Iñaki tras %s; bits %s) -> %d líneas del guion", g_vblank, g_r35_save ? "la parada" : "el tiro", b, n);
    }
    if (n <= 0) return;
    g_events++;
    for (int i = 0; i < n; i++) seq_add_d(out[i].clip, k_prio[EV_SHOT_MISS], out[i].delay_ms);
    seq_pump();
}

void director_set_enabled(int on) { g_enabled = on; }
static unsigned g_edges;               /* botones que acaban de pulsarse (lo pone main.c con el mando) */
void director_set_buttons(unsigned edges) { g_edges = edges; }
#define BTN_START  0x0008u
#define BTN_CIRCLE 0x2000u
#define BTN_CROSS  0x4000u
unsigned director_events(void) { return g_events; }
unsigned director_lines_said(void) { return g_said; }

void director_frame(void) {
    if (!g_bank || !g_enabled) { g_vblank++; return; }
    const int running = g_match_running();
    /* START en la repetición de un gol la salta: lo que suena se corta (el juego sigue con el saque). La fase 12 también
     * ocurre en el descanso y el final; ahí la línea del periodo se deja acabar. */
    if (running && (g_edges & BTN_START) && W.in_match && W.goal_at && W.phase1 == 12 && g_phase(1) == 12 && !g_paused() && (voice_speaking() || g_nseq)) {
        g_nseq = 0;
        voice_fade();
        if (g_log) plog("[comm] v%u se salta la repetición: se corta la voz", g_vblank);
    }
    /* Saltar la presentación del partido (START, cruz o círculo en esa escena): la voz se corta y no se repite. */
    if (running && (g_edges & (BTN_START | BTN_CROSS | BTN_CIRCLE)) && W.in_match && g_phase(0) < 4 && !g_paused()) {
        if (voice_speaking() || g_nseq) {
            g_nseq = 0;
            voice_fade();
            if (g_log) plog("[comm] v%u se salta la presentación: se corta la voz", g_vblank);
        }
        W.intro_said = 1;
    }
    g_edges = 0;
    /* Pausa del juego: la voz se detiene donde iba y sigue al reanudar. Fin del partido: se apaga con un fundido. */
    if (!running || g_paused()) {
        const int ending = W.period_end_at && g_vblank - W.period_end_at < 60u * 15;
        if (ending && g_nseq) {                           /* el marcador del descanso se dice con la pantalla de pausa */
            const int d = g_drop;
            g_drop = 0;
            seq_pump();
            g_drop = d;
        }
        if (running && !ending) {
            if (W.in_match && !g_voice_paused_now) {
                voice_pause(1);
                g_voice_paused_now = 1;
                if (g_log) plog("[comm] v%u pausa del juego: la voz espera", g_vblank);
            }
        } else if (W.in_match && !g_drop) {
            /* la línea del descanso o del final llega ~3,5 s después del silbato: se deja acabar */
            if (!ending) { g_nseq = 0; voice_fade(); }
            if (g_log) plog("[comm] v%u %s: silencio%s", g_vblank, running ? "pausa" : "fin del partido",
                            ending ? " (la línea del periodo sigue)" : "");
        }
        if (!running && g_voice_paused_now) { voice_pause(0); g_voice_paused_now = 0; }
        g_drop = 1;
        if (!running) W.in_match = 0;
        return;
    }
    if (g_voice_paused_now) {
        voice_pause(0);
        g_voice_paused_now = 0;
        if (g_log) plog("[comm] v%u el juego sigue: la voz sigue", g_vblank);
    }
    g_drop = 0;
    g_vblank++;
    const uint8_t p0 = g_phase(0), p1 = g_phase(1);
    ball_t ballv;
    const ball_t *ball = g_ball(&ballv) ? &ballv : NULL;
    const int16_t touch = ball ? ball->touch : 0;
    const uint8_t goal = g_goal_flag();
    uint8_t ks[2];
    for (int t = 0; t < 2; t++) ks[t] = (uint8_t)g_chara_state(t ? 12 : 1);
    const uint8_t holder = g_last_touch();
    const uint8_t hstate = holder && holder < 23 ? (uint8_t)g_chara_state(holder) : 0;
    if (!W.in_match) {
        memset(&W, 0, sizeof W);
        W.in_match = 1;
        p2_reset();                                    /* el PS2 recarga el overlay en cada partido: las hojas "una vez" (modos 8 y 9) vuelven a hablar */
        r1_reset();
        r5_reset();
        W.corner_team = -1;
        r2_reset();                                    /* R2 */
        g_r2_group_said = 0;
        g_r35_due = 0; g_miss_due = 0; g_intro_live = 0;
        g_last_name = 0; g_last_form = -1; memset(g_name_at, 0, sizeof g_name_at);
        r3_reset();
        g_score_pending = 0;
        W.start_v = g_vblank;
        W.phase0 = p0; W.phase1 = p1; W.touch = touch; W.goal_flag = goal;
        W.keeper_state[0] = ks[0]; W.keeper_state[1] = ks[1];
        g_nseq = 0;
        r4_reset();
        if (g_log) plog("[comm] v%u partido detectado (escena %u, equipos %u y %u; ajuste 0x08A2F3E8 = %u, duración %u)", g_vblank, g_scene(), g_match_team(0), g_match_team(1), (unsigned)mem_r8(A_R2_MATCHSET), (unsigned)mem_r8(A_CLK_DUR));
        return;
    }
    seq_pump();
    { const r4_host_t h4 = r4_host(); r4_frame(&h4); }
    if (voice_speaking()) g_last_line = g_vblank;
    /* la presentación (Rivero e Iñaki) se dice durante la escena de presentación, antes del saque */
    if (!W.intro_said && p0 < 4 && g_vblank - W.start_v >= g_intro_delay) say_intro();
    if (p0 == 4) {
        track_score();
        /* goles: el grito, una línea después, y el marcador cuando se reanuda el juego */
        if (goal && !W.goal_flag && W.dead && g_log)
            plog("[comm] v%u balón en la red tras el silbato: no es gol", g_vblank);
        /* en la tanda (fase 1 = 5) el balón en la red también enciende la bandera de gol, pero el PS2 no dice el grito: lo cuentan las raíces 64 y 65 */
        /* en la tanda (fase 1 = 5) el balón en la red también enciende la bandera de gol, pero el PS2 no dice el grito: lo cuentan las raíces 64 y 65 */
        if (goal && !W.goal_flag && !W.dead && p1 != PHASE1_SHOOTOUT) {
            W.after_goal = 1; W.faded = 0;
            r5_note_goal();                               /* R5: minuto y periodo del gol (raíz 67) */
            W.scorer = g_last_touch() ? g_last_touch() : W.last_toucher;
            W.scorer_team = g_goal_team() < 2 ? g_goal_team() : -1;
            const int own = g_own_goal();
            W.scorer_own = own != 0;
            classify_goal(W.scorer_team, own);
            /* goles de este jugador en el partido (por equipo y ficha, que no cambian en el descanso) */
            W.scorer_n = 0;
            if (!own && W.scorer && W.scorer < 23) {
                const int tm = g_chara_team(W.scorer), sl = g_chara_slot(W.scorer);
                if (tm < 2 && sl < 32 && W.goals_by[tm][sl] < 255) W.scorer_n = ++W.goals_by[tm][sl];
            }
            const int shout = own ? EV_OWN_GOAL : EV_GOAL;          /* el guion elige la variante del grito */
            if (g_log) plog("[comm] v%u gol del equipo %d (jugador %d, n.º %d): grito %s, situación %s", g_vblank,
                            W.scorer_team, W.scorer, W.scorer_n, k_event[shout], W.ctx_ev >= 0 ? k_sit[W.ctx_ev] : "-");
            W.gx_header = !own && W.hit == 8 && g_vblank - W.hit_at < 180;
            W.gx_wood = !own && W.wood_at && g_vblank - W.wood_at < 240;
            W.gx_rebound = !own && W.save_at != 0;                        /* un portero tocó el balón justo antes */
            W.gx_long = !own && W.shot_at && g_vblank - W.shot_at < 300 && W.shot_dist > 5000.0f;
            event(shout);
            W.goal_at = g_vblank; W.ctx_said = 0; g_score_pending = 1;
        }
        /* el PS2 no nombra al goleador (el evento 0 solo trae el id 0x02000000, que no es un nombre) */
        if (W.goal_at && ps2_goal_on() && !W.ctx_said && p1 == 12 && !voice_speaking() && g_vblank - W.goal_at > 30) {
            if (W.ctx_ev >= 0) {                            /* la raíz 67 entera: situación, cómo fue el gol y los goles del jugador */
                goal_aftermath();
                const r4_host_t h4 = r4_host();             /* y, en la repetición, el comentario de Iñaki (raíz 68) */
                r4_goal_comment(&h4, W.scorer_team, W.goal_n, W.goal_opp);
            }
            W.ctx_said = 1;
        }
        /* el marcador se dice después del silbato que reanuda el juego (no durante la celebración ni la repetición) */
        if (g_score_pending && p1 == 1 && W.phase1 == 14 && W.goal_at && g_vblank - W.goal_at < 60u * 90) W.score_due = g_vblank + 24;
        if (W.score_due && g_vblank >= W.score_due) {
            if (!voice_speaking()) { say_goal_score(); g_score_pending = 0; W.goal_at = 0; W.score_due = 0; }
            else if (g_vblank - W.score_due > 60u * 8) { g_score_pending = 0; W.goal_at = 0; W.score_due = 0; }
        }
        if (g_score_pending && W.goal_at && g_vblank - W.goal_at >= 60u * 90) { g_score_pending = 0; W.goal_at = 0; }
        /* saques */
        if (p1 == 14 && W.phase1 != 14) { W.restart_since = g_vblank; W.setpiece_said = 0; }
        if (p1 == 14 && !W.intro_said && g_restart_type() == 0 && g_vblank - W.restart_since > 30)
            say_intro();                                 /* si el plugin no vio la escena de presentación */
        if (p1 == 14 && !W.setpiece_said && g_vblank - W.restart_since > 150) {
            const uint8_t r = g_restart_type();
            if (r == 3) event(EV_CORNER_WAIT);                                   /* raíz 54 */
            else if (r > 3 && g_stop_cause() == 4 && ball) event(EV_FREEKICK_WAIT);  /* raíz 49: decide su bit 0 (x > 6732 del que saca) */
            W.setpiece_said = 1;
        }
        if (p1 == 1 && W.phase1 == 14) {
            if (g_restart_type() == 0 && !W.after_goal) {
                W.kickoffs++;
                const int e = W.kickoffs == 1 ? EV_KICKOFF : EV_SECOND_HALF;
                if (W.kickoffs == 2 && g_script) r1_prematch(&g_r1host, 1);
                /* FUN_0031EAC0 corre una vez en el tick siguiente, sin esperar a que se vacíe la cola (0.30) */
                if (W.kickoffs == 1 && g_intro_live) {
                    /* La escena de entrada de la PSP es más corta que la del PS2: si la presentación (raíz 2 y la charla de la 5) aún suena al sacar, se corta para
                     * que la línea del saque no quede detrás (orden del usuario, 0.31). */
                    if (voice_speaking() || g_nseq) {
                        if (g_log) plog("[comm] v%u saque inicial: se corta la presentación (%d pendientes)", g_vblank, g_nseq);
                        g_nseq = 0;
                        voice_fade();
                    }
                    g_intro_live = 0;
                }
                if (W.kickoffs <= 2) event(e);
            }
            if (g_restart_type() == 3) W.corner_at = g_vblank;
            W.after_goal = 0; W.dead = 0;
            W.live_since = g_vblank;
            W.period_end_at = 0;
            W.pass_at = 0;
        }
        if (W.corner_at && ball && g_vblank - W.corner_at < CV_N) corner_sample(g_vblank - W.corner_at, ball);
        if (W.corner_at && g_vblank - W.corner_at == CV_EVAL) {
            const int air = ball && (-ball->y > 60.0f || ball->py - ball->y > 2.0f * g_step_30() || g_cv_apex > 60.0f);
            corner_measure();
            W.cv_short = !air;
            event(air ? EV_CORNER_KICK : EV_CORNER_SHORT);
        }
        if (W.corner_at && g_vblank - W.corner_at > 60) W.corner_at = 0;
        if (p1 == 1 && W.phase1 != 1) W.dead = 0;
        /* el silbato */
        if (p1 == 10 && W.phase1 != 10 && !goal) {
            const uint8_t cause = g_stop_cause(), r = g_restart_type();
            /* Un tiro que no entró (raíz 34, FUN_00336E10): su bit 13 es "el juego está en córner o saque de puerta" (banderas 5 y 6 de
             * FUN_00333600, que ponen FUN_003207C0/FUN_003208E0), así que solo se comenta si el balón salió por la línea de fondo. El PS2
             * lanza primero el córner (raíz 53) o el saque de puerta (raíz 52) y el tiro fallado 25 ticks después (FUN_00338720(tarea, 0x19)
             * en FUN_00337480): aquí el tiro fallado va detrás en la cola. */
            int deferred = 0;
            W.restart_pending = 0;                                                   /* un silbato nuevo sustituye al saque que esperaba */
            const int missed = cause == 3 && (r == 2 || r == 3) && (W.last_shot || W.wild_shot) && !W.save_at && ball;
            if (cause == 1) {
                W.period_ends++;
                W.period_end_at = g_vblank;
                if (W.period_ends == 1) event(EV_HALF_TIME);
                else if (W.period_ends != 3) { event(EV_FULL_TIME); r4_full_time(); }
            } else if (cause == 4) {
                const int cu = mem_r8(R3_A_FOUL_CULPRIT);
                const int ct = cu >= 1 && cu <= 22 ? g_chara_team(cu) : -1;
                W.foul_n = ct >= 0 && ct < 2 ? ++W.fouls_by[ct] : 0;
                event(EV_FOUL);
            }
            else if (cause == 5) event(EV_OFFSIDE);
            else if (cause == 3 && r == 1) {
                const int lt = W.last_toucher && W.last_toucher < 23 ? g_chara_team(W.last_toucher) : -1;
                const int tt = lt >= 0 && lt < 2 ? lt ^ 1 : -1;                  /* saca el equipo contrario al que tocó el balón */
                /* FUN_003204B0: bit 1 = otro saque de banda del mismo equipo hace menos de 8 s (FUN_00339440 tipo 5); bit 2 = el saque
                 * está en el campo contrario, a más de 7193 del centro (FUN_0030EBB0 en el marco del que tocó el balón: x < -7193). */
                W.throw_again = tt >= 0 && W.throw_last[tt] && g_vblank - (W.throw_last[tt] - 1u) < 60u * 8u;
                W.throw_deep = tt >= 0 && ball && ball->x * (float)attack_dir(tt) > THROW_DEEP_X;
                if (tt >= 0) W.throw_last[tt] = g_vblank + 1u;
                defer_restart(EV_THROW_IN, 1, -1);
                deferred = 1;
            }
            else if (cause == 3 && r == 2) { defer_restart(EV_GOAL_KICK, 2, missed ? miss_event(ball) : -1); deferred = 1; }
            else if (cause == 3 && r == 3) {
                const int keeper = W.last_toucher == 1 || W.last_toucher == 12;
                W.corners++;
                const int lt = W.last_toucher && W.last_toucher < 23 ? g_chara_team(W.last_toucher) : -1;
                W.corner_team = lt >= 0 && lt < 2 ? lt ^ 1 : -1;                /* saca el equipo contrario al que tocó el balón */
                if (W.corner_team >= 0) W.corners_t[W.corner_team]++;
                /* FUN_0031FC30, bit 5: otro córner del mismo equipo hace menos de 30 s (FUN_00339440 tipo 6 contra 0x41F00000) */
                const int ct = W.corner_team;
                W.corner_again = ct >= 0 && W.corner_last[ct] && g_vblank - (W.corner_last[ct] - 1u) < 60u * 30u;
                if (ct >= 0) W.corner_last[ct] = g_vblank + 1u;
                defer_restart(keeper ? EV_SAVE_CORNER : EV_CORNER, 3, missed ? miss_event(ball) : -1);
                deferred = 1;
                if (keeper) W.save_at = W.shot_at = 0;
            }
            if (missed && !deferred) event(miss_event(ball));
            if (g_log) plog("[comm] v%u f%u silbato causa %u saque %u", g_vblank, g_scene_frame(), cause, r);
            if (g_r35_due) { g_r35_due = 0; if (g_log) plog("[comm] v%u raíz 35 pendiente descartada: hay otro silbato", g_vblank); }   /* el comentario de Iñaki es de la jugada anterior: no durante la falta o el saque siguientes */
            W.last_shot = W.wild_shot = 0;
            if (cause != 0 && cause != 2) W.dead = 1;
        }
        restart_tick(p1);
        /* La línea de un tiro a puerta (raíz 33, con el nombre del que tira) espera un segundo: si entra gol no se dice, porque el PS2 no
         * nombra al jugador cuando marca; si lo para el portero o sale, se dice con ese retraso. */
        if (W.shot_hold) {
            if (goal || p1 != 1 || W.dead) W.shot_hold = 0;
            else if (g_vblank >= W.shot_hold) fire_shot();
        }
        /* toques con el balón en juego */
        if (W.kick_at && g_vblank - W.kick_at >= 6 && ball) {
            const int hard = W.kick_touch == 4 || W.kick_touch == 8;
            const int attacking = hard && ball->x * (float)attack_dir(W.kick_team) > 0.0f;
            W.last_shot = attacking && kick_is_shot(ball);
            W.wild_shot = attacking && !W.last_shot && W.kick_touch == 4 && kick_is_wild(ball);
            if (W.last_shot || W.wild_shot) { W.shot_x = ball->x; W.shot_z = ball->z; W.shot_dist = GOAL_LINE_X - fabsf(ball->x); }
            if (W.last_shot) {
                /* FUN_00337FF0: la hora del tiro de cada equipo; el bit 2 de la raíz 33 es un tiro del mismo equipo hace menos de 5 s */
                const int team = W.kick_team;
                W.shot_hold_repeat = W.shot_last_v && W.shot_last_team == team && g_vblank - (W.shot_last_v - 1u) < 60u * 5u;
                W.shot_last_v = g_vblank + 1u; W.shot_last_team = team;
                /* Un remate de cabeza a puerta es de la raíz 33 (su rama c18: "Es un cabezazo", "Saltó más que todos para llegar a ese balón"...), no de la 32 ("otro cabezazo"), que
                 * lo dice cualquier cabezazo. Con el guion del PS2 cargado se usa la 33 (0.22; antes la 32 tapaba esas 15 frases). */
                W.shot_hold_head = W.kick_touch == 8;
                W.shot_hold_player = W.kick_player ? W.kick_player : r2_last_player();   /* en la PSP g_last_touch() a veces es 0 al juzgar el tiro (log de la 0.16): sin él no sonaba el nombre a gritos */
                W.shot_hold = g_vblank + SHOT_HOLD;   /* un tick después, como FUN_00337FF0 (ver fire_shot) */
                W.shot_at = g_vblank; W.save_at = 0; W.shooter = holder;
            }
            W.kick_at = 0;
        } else if (W.kick_at && g_vblank - W.kick_at >= 6) {
            W.kick_at = 0;
        }
        if (p1 == 1 && touch != W.touch && touch) {
            /* diagnóstico (log): el código del último toque del balón (+0x84) con quien lo tiene, para compararlo con el anillo de toques ([r2] toque nuevo) */
            if (g_log) plog("[balón] v%u código %d jugador %u x %.0f z %.0f", g_vblank, (int)touch, (unsigned)holder, ball ? ball->x : 0.0f, ball ? ball->z : 0.0f);
            W.hit = touch; W.hit_at = g_vblank;
            W.last_shot = W.wild_shot = 0;
            W.kick_at = 0;
            const float bx = ball ? fabsf(ball->x) : 0.0f;
            if (touch == 1 || touch == 3 || touch == 5) {
                W.pass_at = g_vblank;
                W.pass_team = kicker_team(holder, W.last_toucher);
            }
            switch (touch) {
            case 4:   W.kick_at = g_vblank; W.kick_touch = 4; W.kick_team = kicker_team(holder, W.last_toucher); W.kick_player = holder && holder < 23 ? holder : W.last_toucher; break;
            case 8:   /* un cabezazo solo se comenta si va a puerta; un pase de cabeza no */
                      if (bx > 9000.0f) { W.kick_at = g_vblank; W.kick_touch = 8; W.kick_team = kicker_team(holder, W.last_toucher); W.kick_player = holder && holder < 23 ? holder : W.last_toucher; }
                      break;
            case 0xD: W.wood_repeat = W.wood_last && g_vblank - W.wood_last < 60u * 8u;   /* FUN_00336E10, bit 5: 8 s (0x41000000) */ W.wood_last = g_vblank; W.wood_at = g_vblank;
                      W.wood_z = ball ? ball->z : 0.0f;
                      if (fabsf(W.wood_z) < 1500.0f) event(EV_WOODWORK);
                      break;
            case 10:  W.pass_at = 0; event(EV_TACKLE); break;
            }
        }
        /* una intercepción: un pase tomado por el otro equipo en menos de 2 s (no un portero, no una entrada) */
        if (p1 == 1 && W.pass_at && holder && holder < 23 && holder != W.last_toucher) {
            const int t = g_chara_team(holder);
            if (t != W.pass_team && g_vblank - W.pass_at < 120 && holder != 1 && holder != 12 && touch != 10 && !W.corner_at)
                { g_icpt_player = holder; event(EV_INTERCEPTION); }
            W.pass_at = 0;
        }
        if (p1 == 1 && W.pass_at && g_vblank - W.pass_at >= 120) W.pass_at = 0;
        if (p1 == 1 && hstate == 0x19 && W.dribbler_state != 0x19 && (g_script || crand() % 3 == 0)) {
            g_name_player = holder;                                       /* los clips 7951-7956 y 7992-7994 de la raíz 20 llevan su nombre delante */
            event(EV_DRIBBLE);
        }
        /* narración: el nombre de un jugador nuevo con el balón, de vez en cuando */
        if (p1 == 1 && holder && holder < 23 && holder != W.last_toucher && !voice_speaking() &&
            !g_nseq && (!g_last_name || g_vblank - g_last_name > NAME_GLOBAL_GAP) && (!g_name_at[holder] || g_vblank - g_name_at[holder] > NAME_GAP) &&
            crand() % 100 < g_name_play) {   /* 0 = aún no se ha dicho ninguno */
            if (g_script && p2_has_root(9) && name_reception_ok(holder)) ps2_name_event(holder);
        }
    }
    /* una parada: un portero toca el balón en los 2 s tras un tiro y no hay gol en los 20 vblanks siguientes */
    if (p0 == 4 && W.shot_at && !W.save_at && g_vblank - W.shot_at < 120 && (holder == 1 || holder == 12) &&
        holder != W.shooter) {
        W.save_at = g_vblank;
        if (W.shot_hold) fire_shot();                    /* el portero lo toca: la línea del tiro va antes que la de la parada */
    }
    if (W.save_at && g_vblank - W.save_at >= 20) {
        /* la parada la dice la raíz 29 desde el anillo de toques (roots_r2.c); esto solo apunta que hubo un toque del portero tras el tiro (gol de rechace, raíz 67) */
        if (!goal) W.last_shot = 0;
        W.save_at = W.shot_at = 0;
    }
    if (g_script) r1_frame(&g_r1host, g_vblank);
    if (p0 == 4 && g_script) {     /* R2: control, saques de banda, centros, portero solo, despeje del portero y penalti */
        const r2_env env = { g_vblank, p0, p1, voice_idle() };
        r2_req rq[4];
        const int nq = r2_frame(&env, rq, 4);
        for (int i = 0; i < nq; i++) {
            /* Un toque del portero lanza las raíces 29 (la atrapa o para) y 30 (despeja o bloquea). En el PS2 la 30 corre un tick después y la 29 cinco: cuando
             * la 29 corre, la voz ya está ocupada con la línea de la 30 y calla. Aquí las dos esperan a que se libere la voz, y decían las dos ("fácil a las
             * manos del portero" y luego "espléndida parada") sobre la misma atrapada. Si una raíz del mismo toque ya habló, las demás callan. */
            if (rq[i].group && rq[i].group == g_r2_group_said) {
                if (g_log) plog("[comm] v%u raíz %d descartada: ya habló otra raíz del mismo toque", g_vblank, rq[i].root);
                continue;
            }
            if (rq[i].root == 31) r1_clearance();               /* la raíz 14 ("recogió el despeje") espera al toque siguiente a un despeje */
            if (r2_say(&rq[i]) > 0 && rq[i].group) g_r2_group_said = rq[i].group;
        }
    }
    if (p0 == 4) r3_frame();                           /* faltas, tarjetas y tiros libres (raíces 41, 42, 48) */
    r35_tick(p0, p1);                                      /* raíz 35: el comentario de Iñaki tras un tiro que no entró */
    /* R5: avisos de tiempo (raíz 78) y tiempo añadido (raíz 80); solo con el guion del PS2 cargado y el balón en juego */
    if (p0 == 4 && g_script && p2_has_root(78) && p2_has_root(80) && voice_active())
        r5_frame(g_vblank, g_level, voice_speaking() != 0 || g_nseq > 0, r5_fire, NULL);
    W.phase0 = p0; W.phase1 = p1; W.touch = touch; W.goal_flag = goal; W.dribbler_state = hstate;
    if (holder && holder < 23) W.last_toucher = holder;
    W.keeper_state[0] = ks[0]; W.keeper_state[1] = ks[1];
}

int director_load_script(const char *path, int level, uint64_t seed) {
    g_level = level < 0 ? 0 : level > 3 ? 3 : level;
    if (p2_load(path) != 0) { p2_free(); g_script = 0; return -1; }
    p2_seed(seed);
    p2_set_special(special_clip);
    p2_set_slot(slot_clip);
    { static const int prio[] = { 7, 20, 56 };         /* los eventos 2, 21 y 25 de la lista 0x3E1820 en español (el 117 no tiene raíz) */
      p2_set_priority_roots(prio, 3); }
    g_script = 1;
    return p2_roots();
}

int director_init(const bank_t *bank, uint64_t seed, int log_events) {
    g_bank = bank;
    g_log = log_events;
    r2_set_trace(log_events);                      /* A2: cada toque nuevo del anillo al log */
    g_rng = seed ? seed : 0x9E3779B97F4A7C15ull;
    g_vblank = 0;
    g_drop = 0;
    g_nseq = 0;
    g_intro_live = 0;
    memset(&W, 0, sizeof W);
    memset(g_event_at, 0, sizeof g_event_at);
    g_said = g_events = 0;
    g_voice_paused_now = 0;
    { const r3_env env = { r3_say, r3_voice_idle, r3_log }; r3_init(&env); }
    return 0;
}
