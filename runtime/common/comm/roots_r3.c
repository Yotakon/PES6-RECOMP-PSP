/* Raíces 41, 42 y 48 del guion del PS2 (faltas, tarjetas, tiro libre). Ver roots_r3.h y docs/raices/R3.md.
 *
 * El PS2 lanza estas raíces desde unas tareas del ejecutable (FUN_00349350 / FUN_00348E70 / FUN_00344EA0 / FUN_003461A0)
 * que miran el estado del juego. Aquí se repite esa lógica con las mismas condiciones leídas de la RAM de la PSP:
 *   - la falta empieza cuando el silbato tiene causa 4 (o 5 con tiro libre) y el juego está en juego (FUN_00BD9DF0 ↔ 0x08FE45A0);
 *   - la raíz 41 sale cuando la escena es la de falta (2) en su fase 3 (FUN_00BD99D0 ↔ 0x08FE41A8);
 *   - la raíz 42 sale cuando esa escena llega al paso de la tarjeta (FUN_00BD9830 ↔ 0x08FE4110);
 *   - la raíz 48 sale cuando el tiro libre está colocado (FUN_00BDA030/00BDA260). */
#include "roots_r3.h"
#include "pes6.h"
#include <math.h>
#include <string.h>

static r3_env g_env;
static struct { uint32_t serial; unsigned type; int player; } g_rec;
static int g_adv_said;
static unsigned g_adv_at;                      /* rec+0x10 del PS2: tick (balón en juego) en que se vio la ventaja; 0 = no hubo */
static int g_was_live;
static int g_card44;                           /* DAT_003E9F90: la 43 sonó con tarjeta; la siguiente tarjeta sale por la raíz 44 */
static unsigned g_live_ticks;                 /* la raíz 44 ya sonó en esta escena */

void r3_init(const r3_env *env) { if (env) g_env = *env; else memset(&g_env, 0, sizeof g_env); r3_reset(); }

/* ---- lecturas de la RAM ---- */

int r3_event_flag(unsigned n) {
    if (n >= 46u) return 0;
    return n < 32u ? (int)((mem_r32(R3_A_EVFLAGS) >> n) & 1u) : (int)((mem_r32(R3_A_EVFLAGS + 4u) >> (n - 32u)) & 1u);
}

static int norm_player(int p) { return p == 0xFF ? 1 : p % 0x17; }

static uint32_t sheet_of(int p) {
    p = norm_player(p);
    const int team = mem_r8(g_chara(p) + PLAYER_TEAM), slot = mem_r8(g_chara(p) + PLAYER_SLOT);
    return A_SHEETS + (uint32_t)team * SHEET_TEAM_SIZE + (uint32_t)slot * SHEET_SIZE;
}

/* FUN_088E1404 de la PSP (FUN_00277360 del PS2): factor[b0] * tabla[b1 * 6 + b2], recortado a 16 bits. */
static int injury_at(uint32_t rec) {
    const unsigned b0 = mem_r8(rec), b1 = mem_r8(rec + 1), b2 = mem_r8(rec + 2);
    if (b0 >= 31u || b1 * 6u + b2 >= 36u) return 0;
    const float f = mem_rf(R3_A_INJ_FLT + b0 * 4u) * (float)mem_r16(R3_A_INJ_U16 + (b1 * 6u + b2) * 2u);
    uint32_t v;
    if (f < 2147483600.0f) v = (uint32_t)f;
    else v = (uint32_t)((int32_t)(f - 2147483600.0f)) | 0xFFFF8000u;
    v &= 0xFFFFu;
    return v == 0 ? 0 : v < 0x15u ? 1 : 2;
}

int r3_injury_level(int player) { return injury_at(sheet_of(player) + R3_SHEET_INJURY); }

/* FUN_08FD7D10 (PSP, gemela de FUN_00BCC670): 0 el equipo sigue con 7 o más; 1 baja de 7 sin recambio; 2 baja de 7 con recambio. */
static int side_status(int side) {
    const uint32_t order = R3_A_ORDER + (uint32_t)side * 0x8Bu, sheets = R3_A_FIT_SHEETS + (uint32_t)side * 0x6900u;
    int flag[11], n = 0, flagged = 0;
    for (int i = 0; i < 11; i++) {
        const unsigned slot = mem_r8(order + 7u + i);
        const uint32_t sh = sheets + slot * 0x348u;
        flag[i] = 0;
        if (!mem_r8(sh + 0xD4u) && !mem_r8(sh + 0xD6u) && mem_r8(sh + 0xD5u) < 2u) {
            const int lv = injury_at(sh + R3_SHEET_INJURY);
            flag[i] = lv == 2 || mem_r8(sh + 0xF8u) != 0;
        }
        if (mem_r8(sh + 0xD4u)) n++;
        else if (flag[i]) {
            const unsigned subs = mem_r8(R3_A_SUBS_N + side), first = mem_r8(R3_A_SUBS_FIRST + side);
            for (unsigned k = 0; k < subs; k++)
                if (mem_r8(order + (first + k) * 8u + 0x53u) == slot) { n++; break; }
        }
    }
    if (n >= 7) return 0;
    if (mem_r32(R3_A_NO_SUBS)) return 1;
    for (int i = 0; i < 11; i++) flagged += flag[i];
    if (!flagged) return 1;
    int avail = 0;
    const int last = mem_r8(R3_A_SQUAD_LAST), left = mem_r8(R3_A_SUBS_MAX) - mem_r8(R3_A_SUBS_FIRST + side);
    for (int i = 11; i < last; i++) {
        const uint32_t sh = sheets + mem_r8(order + 7u + i) * 0x348u;
        if (mem_r8(sh + 0xD4u) && !mem_r8(sh + 0x14u) && !mem_r8(sh + 0xD7u)) avail++;
    }
    if (left <= avail) avail = left;
    return avail < 1 ? 1 : 2;
}
/* FUN_0030F050 (PS2) = FUN_00BCC980 == 1 */
static int match_abandoned(void) { return side_status(0) == 1 || side_status(1) == 1; }
/* FUN_0030DBA0 distinto de cero */
static int cut_blocked(void) {
    return mem_r8(R3_A_G_F12) != 0 || (!mem_r32(R3_A_G_E0C) && !mem_r32(R3_A_G_E10) && !mem_r8(R3_A_G_F24));
}

/* FUN_00349210: el nivel de la falta; 0 cuenta como 1. Un valor fuera de 0 a 4 no es una falta. */
int r3_card_level(void) {
    const unsigned c = mem_r8(R3_A_CARD_LEVEL);
    return c == 0 ? 1 : c <= 4 ? (int)c : 0;
}

/* FUN_00BD9DF0 (PS2) ↔ FUN_08FE45A0 (PSP): fase 0 = 4 (en juego), causa de la parada 4 (falta) y saque 4 o 5 (tiro libre, penalti). */
int r3_foul_in_progress(void) {
    const unsigned rt = mem_r8(A_RESTART_TYPE);
    return g_phase(0) == 4 && mem_r8(R3_A_STOP_DETAIL) == 1 && (rt == 4 || rt == 5) && g_stop_cause() == 4;
}

static float oriented(float v, int player) {
    return v * (float)(int16_t)mem_r16(g_chara(norm_player(player)) + R3_PLAYER_DIR);
}

/* ---- estado de la falta en curso ---- */

enum { T_NONE = 0, T_FAR = 2, T_HALF = 3, T_DEEP = 4, T_AREA = 5 };   /* rec+0x28 del PS2 */

static struct {
    int active;
    int level, culprit, victim, type;
    int done41, done42, done48, done47, done45, done50;
    unsigned frames, armed45_at;
    int armed45;
    int fclass;
    int resumed_frames;
} F;

/* rec+0x28 (FUN_00349350): el sitio del balón visto desde el que comete la falta.
 * 5 = su área (FUN_00340590); 4 = x < -7680 dentro del campo y el jugador más adelantado del rival pasa de 7680 (FUN_003407B0,
 * FUN_0030E750, FUN_0030F720); 3 = dentro del campo con x < 3840 (FUN_00340A20); 2 = el resto. */
static int foul_type(int culprit, float bx, float bz) {
    const int p = culprit == 0 || culprit == 0xFF ? 3 : culprit % 0x17;      /* FUN_00310A50 */
    const float x = oriented(bx, p), z = oriented(bz, p);
    const int in = fabsf(x) <= 13657.0f && fabsf(z) <= 8921.0f;
    if (x < -9241.0f && fabsf(z) < 5160.0f) return T_AREA;
    if (in && x < -7680.0f) {
        const int opp = p < 0xC ? 0xC : 1;                                   /* FUN_00AFBA70 */
        if (oriented(mem_rf(R3_A_TEAM_FRONT + (uint32_t)mem_r8(g_chara(opp) + R3_PLAYER_SIDE) * 4u), opp) > 7680.0f) return T_DEEP;
    }
    return in && x < 3840.0f ? T_HALF : T_FAR;
}

int r3_foul_type(void) { return F.active ? F.type : T_NONE; }

void r3_reset(void) { memset(&F, 0, sizeof F); g_adv_said = 0; g_adv_at = 0; g_was_live = 0; g_card44 = 0; g_live_ticks = 0; memset(&g_rec, 0, sizeof g_rec); }

static void say(int root, const int *bits, int n) {
    if (g_env.say) g_env.say(root, bits, n);
    if (g_env.log) g_env.log("[r3] raíz %d (%d bits)", root, n);
}

/* amarillas de la que comete la falta contadas como el PS2 después de sacar la tarjeta: la bandera de la escena dice si es
 * la primera o la segunda; sin bandera, la ficha. */
static int culprit_yellows(void) {
    if (r3_event_flag(R3_EVF_YELLOW2) || r3_event_flag(R3_EVF_ADV_Y2)) return 2;
    if (r3_event_flag(R3_EVF_YELLOW1) || r3_event_flag(R3_EVF_ADV_Y1)) return 1;
    return mem_r8(sheet_of(F.culprit) + R3_SHEET_YELLOWS);
}

typedef struct { int b[24]; int n; } bitset_t;
static void put(bitset_t *s, int bit, int on) { if (on && s->n < 24) s->b[s->n++] = bit; }

/* FUN_009B3070 (PS2) = FUN_08DCF7C8 (PSP, confianza alta): diferencia de ángulos de 16 bits plegada a 0..0x8000. */
static unsigned angle_diff(uint16_t a, uint16_t b) {
    uint16_t d = (uint16_t)(b - a);
    if (d > 0x8000u) d = (uint16_t)(0u - d);
    return d;
}

/* FUN_003469F0 (PS2): la clase de falta, para la raíz 47. Solo las clases que se pueden medir con direcciones comprobadas:
 * 1 = la víctima iba por delante de todos (falta para cortar una ocasión), 2 = víctima muy cansada (la raíz 47 no tiene
 * hoja), 3 = entrada al portero dentro de su área, 4 = el que la comete ya tiene amarilla, 5 = entrada por detrás (auditoría A5:
 * el que la comete está en el estado 0xD y los tres ángulos están a menos de 0x3000). La clase 9 (partido duro) necesita
 * FUN_00310CF0, DAT_00591BD0 y FUN_00339440 (capa de comentarios, sin gemela); sin ella, cuando el PS2 diría "ambos equipos han
 * empezado a jugar duro" el plugin puede decir la 5 o callar. Las clases 7 y 8 no tienen hoja en la raíz 47. */
static int foul_class(int culprit, int victim) {
    const uint32_t rc = g_chara(norm_player(culprit)), rv = g_chara(norm_player(victim));
    const float front = mem_rf(R3_A_TEAM_FRONT + (uint32_t)mem_r8(rv + 0x13) * 4u);
    const float back = mem_rf(R3_A_TEAM_BACK + (uint32_t)mem_r8(rc + 0x13) * 4u);
    if (fabsf(front - back) < 1280.0f && mem_rf(rv + PLAYER_POS) == front) return 1;
    if ((mem_r8(sheet_of(victim) + R3_SHEET_FORM) & 0x7Fu) >= 0x5Bu) return 2;
    if (mem_r8(rv + 0x10) == 0) {
        const float d = (float)(int16_t)mem_r16(rv + R3_PLAYER_DIR);
        if (mem_rf(rv + PLAYER_POS) * d < -9241.0f && fabsf(mem_rf(rv + PLAYER_POS + 8) * d) < 5160.0f) return 3;
    }
    const int y = mem_r8(sheet_of(culprit) + R3_SHEET_YELLOWS);
    if (y == 1 || y == 2) return 4;
    if (mem_r8(rc + PLAYER_STATE) == R3_STATE_TACKLE) {
        const uint16_t va = (uint16_t)mem_r16(rv + R3_PLAYER_ANG_A), vb = (uint16_t)mem_r16(rv + R3_PLAYER_ANG_B);
        const uint16_t cb = (uint16_t)mem_r16(rc + R3_PLAYER_ANG_B);
        const uint16_t ct = (uint16_t)mem_r16(rc + R3_PLAYER_ANG_TAB + (uint32_t)mem_r8(rv) * 2u);
        if (angle_diff(va, cb) < 0x3000u && angle_diff(vb, cb) < 0x3000u && angle_diff(va, ct) < 0x3000u) return 5;
    }
    return 0;
}

/* ¿Está lesionada la víctima de la falta en curso? La respuesta de Iñaki "Sí, aquí todavía está en el suelo" (raíz 47, clips 4903 a 4906) solo vale entonces. */
int r3_victim_hurt(void) { return F.victim > 0 && F.victim < 0x17 && r3_injury_level(F.victim) > 0; }

/* FUN_00346CD0: evento 75, raíz 47 */
static void emit_47(void) {
    bitset_t s; s.n = 0;
    const int c = F.fclass;
    put(&s, 0, c != 0);
    put(&s, 1, c == 1);
    put(&s, 5, c == 2); put(&s, 6, c == 2);
    put(&s, 0x0E, c == 3);
    put(&s, 0x11, c == 4);
    put(&s, 0x14, c == 5);
    say(47, s.b, s.n);
}

/* Raíz 40 (FUN_00348010, evento 57, la falta): bits que salen de dónde está el balón, visto desde el sentido de ataque de la víctima, y de las faltas del que la comete.
 *   0 = en el área (o voz libre);  1 = en el área rival de la víctima (puede ser penalti);  5 = fuera del área;  3 = x < 9497 o a más de 4904 del eje (fuera del área sin duda);
 *   8 = x > 8985 y a menos de 5416 del eje;  14 = la víctima es el portero y está en su propia área;  39 = x > 4488,33: "tiro libre en una zona (muy) peligrosa";
 *   38 = el equipo del que comete la falta lleva menos de 3 faltas y 40 = 3 o más ("Concedió tiro libre por esa fuerte entrada").
 * `fouls` son las faltas del equipo del que la comete, contada esta. Devuelve cuántos bits escribe, o -1 si no hay jugadores válidos. */
int r3_foul40_bits(int fouls, int *bits, int max) {
    const int cu = mem_r8(R3_A_FOUL_CULPRIT), vi = mem_r8(R3_A_FOUL_VICTIM);
    if (cu < 1 || cu > 22 || vi < 1 || vi > 22) return -1;
    const float x = oriented(mem_rf(R3_A_BALL_X), vi), z = oriented(mem_rf(R3_A_BALL_Z), vi);
    const int box = x > 9241.0f && fabsf(z) < 5160.0f;
    const float vx = oriented(mem_rf(g_chara(vi) + PLAYER_POS), vi), vz = oriented(mem_rf(g_chara(vi) + PLAYER_POS + 8u), vi);
    const int keeper = (vi == 1 || vi == 12) && vx < -9241.0f && fabsf(vz) < 5160.0f;
    int n = 0;
#define B(b, c) do { if ((c) && n < max) bits[n++] = (b); } while (0)
    B(0, 1); B(1, box); B(5, !box); B(3, x < 9497.0f || fabsf(z) > 4904.0f); B(8, x > 8985.0f && fabsf(z) < 5416.0f);
    B(14, keeper); B(39, x > 4488.3335f); B(38, fouls < 3); B(40, fouls > 2);
#undef B
    return n;
}

/* Raíz 49 (FUN_00345A00, evento 59): la espera del tiro libre. Todo se mide con la x del balón vista desde el sentido de ataque del que lo saca (FUN_0030EBB0):
 *   0 = x > 6732,5: la condición de la raíz. Un tiro libre en el campo propio o en el propio área NO enciende nada y el guion calla (antes el plugin dejaba el bit 0 siempre
 *       encendido y la hoja general decía "no será fácil desde ahí" también cuando el que saca solo quiere sacar la falta; queja del usuario);
 *   31 y 37 = lo mismo (padres de la barrera y de los compañeros en el área);  27 = x >= 6681;  28 = x < 6681 (con el 0 nunca coinciden: la hoja "no será fácil" de ese bit está
 *       muerta en el guion; la frase 5001 "no será fácil desde ahí" sale de la hoja general 5000 a 5003);  43 = x > 7961;
 *   38 a 42 = 2 a 6 compañeros del que saca en el área rival (FUN_003405E0), contando a los diez jugadores de campo.
 * Sin medir: el tamaño de la barrera (32 a 35), 8, 13, 19, 44, 45, 50 y 51. Devuelve cuántos bits escribe, o -1 si no se sabe quién saca. */
int r3_fk_wait_bits(int *bits, int max) {
    const int taker = mem_r8(R3_A_FK_TAKER);
    if (taker < 1 || taker > 22) return -1;
    const float x = oriented(mem_rf(R3_A_BALL_X), taker);
    int n = 0;
#define B(b, c) do { if ((c) && n < max) bits[n++] = (b); } while (0)
    B(0, x > 6732.5f); B(31, x > 6732.5f); B(37, x > 6732.5f);
    B(27, x >= 6681.0f); B(28, x < 6681.0f); B(43, x > 7961.0f);
    int first = taker < 12 ? 1 : 12, inbox = 0;
    for (int p = first + 1; p <= first + 10; p++) {
        const float px = oriented(mem_rf(g_chara(p) + PLAYER_POS), p), pz = oriented(mem_rf(g_chara(p) + PLAYER_POS + 8u), p);
        if (px > 9241.0f && fabsf(pz) < 5160.0f) inbox++;
    }
    if (x > 6732.5f && inbox >= 2 && inbox <= 6) B(36 + inbox, 1);
#undef B
    return n;
}

/* FUN_00311FB0: el jugador lesionado (0xFF si no hay). PS2 gp-0x4C3 (bGpffffb43d) ↔ PSP 0x090BAF91 (FUN_08FF5FF8 es su FUN_00BEC560). */
static int injured_id(void) {
    const unsigned id = mem_r8(R3_A_INJURED_ID);
    return id == 0 || id > 0x16 ? 0xFF : (int)id;
}

/* FUN_00992AE0: la animación del jugador de la escena (0x59D / 0x59C: caído) */
static int scene_player_anim(void) {
    const int p = mem_r8(R3_A_SCENE_PLAYER);
    const uint32_t obj = mem_r32(g_chara(p == 0xFF ? 1 : p % 0x17) + 4u);
    const unsigned a = mem_r16(obj + 0x30u);
    return a == 0x59D ? 2 : a == 0x59C ? 1 : 0;
}

/* FUN_00BD9680 (escena 0xC, fase 3) y FUN_00BD98D0 (escena 10, fase 4 con las banderas 0x1C o 0x1D): las dos escenas de la lesión.
 * La PSP no tiene gemelas de estas dos funciones; se reescriben con la fase, la escena y las banderas (mismo código de escena). */
static int scene_injury(void) {
    if (g_phase(1) != 12) return 0;
    const unsigned scene = mem_r8(R3_A_SCENE_ID);
    if (scene == 0x0C && g_phase(3) == 3) return 1;
    return scene == 10 && g_phase(3) == 4 && (r3_event_flag(0x1C) || r3_event_flag(0x1D));
}

/* FUN_003521F0: evento 69, raíz 45 */
static void emit_45(int id) {
    bitset_t s; s.n = 0;
    const int valid = id != 0xFF;
    const int inj_now = r3_injury_level(id == 0xFF ? 1 : id) > 0;      /* FUN_00992B70 (usa el registro 1 si no hay jugador) */
    const int anim = scene_player_anim();
    put(&s, 0, 1);
    put(&s, 1, !inj_now && valid);
    put(&s, 4, inj_now && valid);
    put(&s, 7, valid && r3_injury_level(id) == 2);
    put(&s, 0x0B, anim == 1);
    put(&s, 0x0C, anim == 0);
    say(45, s.b, s.n);
}

/* FUN_00BD99D0 ↔ FUN_08FE41A8 */
static int scene_foul_phase3(void) { return g_phase(1) == 12 && mem_r8(R3_A_SCENE_ID) == 2 && g_phase(3) == 3; }
/* FUN_00BD9830 ↔ FUN_08FE4110 */
static int scene_foul_card(void) {
    return g_phase(0) == 4 && g_phase(1) == 12 && g_phase(3) != 0 && mem_r8(R3_A_SCENE_ID) == 2 &&
           (mem_r32(R3_A_CUT_FLAGS) & 0x20u) != 0;
}


/* FUN_00345260: evento 123, raíz 41 */
static void emit_41(void) {
    bitset_t s; s.n = 0;
    const int L = F.level, Y = culprit_yellows(), inj = r3_injury_level(F.victim) > 0;
    const unsigned kind = mem_r8(R3_A_CUT_KIND), step = mem_r8(R3_A_CUT_STEP);
    /* FUN_0030D4E0: el paso del guion de la escena es uno de estos */
    const int step_ok = step == 0x24 || (step >= 3 && step <= 0x11 && step != 0x0A && step != 0x0B) ;
    put(&s, 0x2b, L < 3);
    put(&s, 0x2c, F.type == T_AREA);
    put(&s, 0x2d, inj);            put(&s, 0x2e, !inj);
    put(&s, 0x2f, F.type != T_AREA);
    put(&s, 0x30, inj);            put(&s, 0x31, !inj);
    put(&s, 0x32, kind == 6);
    put(&s, 0x33, step_ok);
    put(&s, 0x34, kind == 8);
    put(&s, 0x35, kind == 7);
    put(&s, 0x36, L > 2);
    put(&s, 0x37, inj);
    put(&s, 0x38, F.type == T_AREA);
    put(&s, 0x39, L == 4);
    put(&s, 0x3a, L == 3 && Y == 2);
    put(&s, 0x3b, L == 3 && Y == 1);
    say(41, s.b, s.n);
}

/* FUN_00345010: evento 72, raíz 42 */
static void emit_42(void) {
    bitset_t s; s.n = 0;
    const int L = F.level, Y = culprit_yellows(), inj = r3_injury_level(F.victim) > 0;
    put(&s, 0x3c, L > 2);
    put(&s, 0x3d, inj);
    put(&s, 0x3e, F.type != T_AREA);
    put(&s, 0x3f, L == 4);
    put(&s, 0x40, L == 3 && Y == 2);
    put(&s, 0x41, L == 3 && Y == 1);
    put(&s, 0x42, !inj);
    put(&s, 0x43, F.type == T_AREA);
    put(&s, 0x44, L == 4);
    put(&s, 0x45, L == 3 && Y == 2);
    put(&s, 0x46, L == 3 && Y == 1);
    put(&s, 0x47, F.type != T_AREA);
    put(&s, 0x48, L == 4);
    put(&s, 0x49, L == 3 && Y == 2);
    put(&s, 0x4a, L == 3 && Y == 1);
    say(42, s.b, s.n);
}

/* FUN_00345F80: evento 58, raíz 48. Se miden el sentido del balón visto desde el que saca (0, 2, 7) y la clase del tiro libre que
 * dejó el silbato (9 y 10; auditoría A5). Faltan 1 (contadores FUN_00341AA0) y 3 (ángulo FUN_00A9C660 con FUN_00341C90). */
static void emit_48(void) {
    bitset_t s; s.n = 0;
    const int taker = mem_r8(R3_A_FK_TAKER);
    const float x = oriented(mem_rf(R3_A_BALL_X), taker);
    const unsigned kind = mem_r8(R3_A_FK_KIND);
    put(&s, 0, x > 0.0f);
    put(&s, 2, x > 5401.0f);
    put(&s, 7, x < 5401.0f);
    put(&s, 9, kind == 0);
    put(&s, 10, kind == 1);
    say(48, s.b, s.n);
}

/* FUN_00BDA030 / FUN_00BDA260: el tiro libre (o el penalti) está colocado y espera su saque */
static int freekick_ready(void) {
    if (g_phase(0) != 4 || g_phase(1) != 0x0E || mem_r8(R3_A_STOP_DETAIL) != 1) return 0;
    const unsigned rt = mem_r8(A_RESTART_TYPE);
    return (rt == 4 && g_phase(2) == 0x10) || rt == 5;
}

/* FUN_00356A90: evento 186, raíz 44. La tarjeta que quedó pendiente tras una ventaja. DAT_003E9F90 (bit 1) vale 0: FUN_00356D30,
 * la rama del español, lo borra antes. FUN_0030ED20 lee las amarillas de la ficha del que hizo la falta. */
static void emit_44(void) {
    bitset_t s; s.n = 0;
    const int L = r3_card_level(), Y = mem_r8(sheet_of(mem_r8(R3_A_FOUL_CULPRIT)) + R3_SHEET_YELLOWS);
    put(&s, 0, L > 2);
    put(&s, 1, g_card44);
    put(&s, 2, L == 4);
    put(&s, 3, L == 3 && Y == 2);
    put(&s, 4, L == 3 && Y == 1);
    put(&s, 6, L == 4);
    put(&s, 7, L == 3);
    put(&s, 8, Y == 2);
    put(&s, 9, Y == 1);
    say(44, s.b, s.n);
}

/* FUN_00356E00 → FUN_00356D30 → FUN_00356920: con la tarjeta pendiente, la escena de falta llega a su paso de tarjeta. No pasa por
 * el silbato de una falta, así que va fuera del estado F. */
static void advantage_card_frame(void) {
    if (!scene_foul_phase3()) { g_adv_said = 0; return; }
    if (!g_adv_said && mem_r8(R3_A_ADVANTAGE) && !cut_blocked() && scene_foul_card()) {
        g_adv_said = 1;
        g_card44 = 0;                                        /* FUN_00356D30 la borra antes de la 44 */
        if (!match_abandoned()) emit_44();          /* FUN_00356920 */
    }
}

/* rec+0x74 del PS2: copia del último toque que hace la tarea FUN_0031B900. No copia toques de tipo 0 o 0x10, ni el segundo 4
 * seguido, ni con la falta pitada (bandera 0xB de la tarea de falta). Las banderas 0xF a 0x14 de FUN_003335A0 solo se ponen entre
 * periodos. */
static void record_frame(void) {
    const uint32_t serial = mem_r32(R3_A_RING + 0x1Cu);
    const unsigned type = mem_r32(R3_A_RING + 4u);
    if (serial == g_rec.serial || type == 0 || type == 0x10) return;
    if (type == 4 && mem_r32(R3_A_RING + 0x44u) == 4) return;
    if (mem_r8(R3_A_FK_STOPPED) == 0 && r3_foul_in_progress()) return;
    g_rec.serial = serial; g_rec.type = type; g_rec.player = mem_r8(R3_A_RING + 8u);
}

/* FUN_00345810: evento 60, raíz 50. La tarea de la falta la lanza cuando el juego sigue tras un tiro libre fuera del área (FUN_00348E70).
 * Zonas: FUN_00340880 y FUN_00340980. */
static void emit_50(void) {
    const unsigned type = g_rec.type;
    const int p = g_rec.player, idx = p == 0xFF ? 1 : p % 0x17;
    const float x = oriented(mem_rf(g_chara(idx) + PLAYER_POS), idx), z = oriented(mem_rf(g_chara(idx) + PLAYER_POS + 8u), idx);
    const int in = fabsf(x) <= 13657.0f && fabsf(z) <= 8921.0f;
    const int deep = in && x > 7680.0f, half = in && x > 3840.0f && x < 7680.0f;
    bitset_t s; s.n = 0;
    put(&s, 1, mem_r8(A_RESTART_TYPE) == 4 && mem_r8(R3_A_FK_BIT1) != 0);
    put(&s, 3, type == 3);
    put(&s, 4, deep);
    put(&s, 5, half);
    if (g_env.cut) g_env.cut(50, type == 3 && (deep || half));
    say(50, s.b, s.n);
}

/* contador +0x3C de la tarea FUN_003393E0: ticks sin pausa en los que FUN_0030DBA0 no es cero (balón en juego), en todo el partido */
void r3_tick(int paused) { if (!paused && cut_blocked()) g_live_ticks++; }
unsigned r3_live_ticks(void) { return g_live_ticks; }

/* FUN_00355090 (rama del español): con una ventaja en juego (FUN_00B96680 != 0) guarda el momento en rec+0x10 y no lo
 * vuelve a guardar en 20 s (FUN_00355010). El registro se borra al reanudarse el juego (FUN_0031BC70). */
static void advantage_stamp_frame(void) {
    const int live = cut_blocked();                          /* FUN_0030DBA0 */
    if (live && !g_was_live) g_adv_at = 0;
    g_was_live = live;
    if (!live || !mem_r8(R3_A_ADV_PLAY)) return;
    if (!g_adv_at || g_live_ticks >= g_adv_at + 20u * 60u) g_adv_at = g_live_ticks;
}

/* FUN_00349350: la falta pitada entre 1 y 4 s después de la ventaja sale por la raíz 43 en vez de la 40. Devuelve las
 * banderas DAT_003E9F94 (1; 3 si pasaron más de 3 s) o 0. */
int r3_foul43_due(void) {
    if (!g_adv_at) return 0;
    const unsigned dt = g_live_ticks - g_adv_at;             /* DAT_00591BE4 = 60 */
    if (dt <= 60u || dt >= 4u * 60u) return 0;
    return dt > 3u * 60u ? 3 : 1;
}

/* FUN_00356D60 → FUN_00354E30: evento 120, raíz 43. El corte de voz (FUN_00333320(1)) lo hace quien llama. */
void r3_emit_43(int flags) {
    bitset_t s; s.n = 0;
    const int L = mem_r8(R3_A_CARD_LEVEL);
    put(&s, 0, 1); put(&s, 1, 1); put(&s, 6, 1); put(&s, 10, 1);
    put(&s, 11, !(flags & 2)); put(&s, 12, (flags & 2) != 0);
    if (L == 3 || L == 4) g_card44 = 1;                      /* FUN_00345490 > 2 */
    say(43, s.b, s.n);
}

void r3_frame(void) {
    record_frame();
    advantage_stamp_frame();
    advantage_card_frame();
    if (!F.active) {
        if (r3_foul_in_progress()) {
            F.active = 1;
            F.level = r3_card_level();
            F.culprit = mem_r8(R3_A_FOUL_CULPRIT);
            F.victim = mem_r8(R3_A_FOUL_VICTIM);
            F.type = foul_type(F.culprit, mem_rf(R3_A_BALL_X), mem_rf(R3_A_BALL_Z));
            F.done41 = F.done42 = F.done48 = F.done47 = F.done45 = F.done50 = 0;
            F.frames = 0; F.armed45 = 0;
            F.resumed_frames = 0;
            if (g_env.log) g_env.log("[r3] falta: nivel %d, la comete %d, la sufre %d, tipo %d", F.level, F.culprit, F.victim, F.type);
        } else {
            return;
        }
    }
    /* FUN_00348E70: la raíz 47 sale una vez, junto con la primera línea de la falta, cuando se conocen los dos jugadores */
    if (!F.done47 && F.culprit && F.culprit < 0x17 && F.victim && F.victim < 0x17) {
        F.done47 = 1;
        F.fclass = foul_class(F.culprit, F.victim);
        emit_47();
    }
    /* FUN_00344EA0: primero la 41; la 42 solo después de la 41 */
    if (!cut_blocked()) {                                    /* FUN_00344EA0 espera a que FUN_0030DBA0 sea 0 */
        if (!F.done41) {
            if (scene_foul_phase3()) { F.done41 = 1; emit_41(); }
        } else if (!F.done42) {
            if (scene_foul_card()) { F.done42 = 1; if (!match_abandoned()) { if (g_card44) emit_44(); else emit_42(); } }   /* FUN_0030F050; FUN_00344EA0 elige por DAT_003E9F90 */
        }
    }
    /* FUN_00356E00 / FUN_003521F0: con un jugador lesionado se arma la raíz 45 (20 s como mucho) y sale en la escena de la lesión */
    F.frames++;
    if (!F.done45 && !F.armed45 && injured_id() != 0xFF) { F.armed45 = 1; F.armed45_at = F.frames; }
    if (F.armed45 && !F.done45) {
        if (scene_injury()) { F.done45 = 1; emit_45(injured_id()); }
        else if (F.frames - F.armed45_at > 20u * 60u) F.done45 = 1;
    }
    /* FUN_003461A0: el tiro libre (no el penalti) abre la raíz 48 */
    if (!F.done48 && F.type != T_AREA && freekick_ready()) { F.done48 = 1; emit_48(); }
    /* done48 = el tiro libre quedó colocado; FUN_0030F330 deja de valer cuando se saca */
    if (F.done48 && !F.done50 && !(mem_r8(R3_A_FK_STOPPED) == 0 && r3_foul_in_progress())) { F.done50 = 1; emit_50(); }
    /* la falta acaba cuando el balón vuelve a estar vivo */
    if (g_phase(1) == 1) { if (++F.resumed_frames > 30) F.active = 0; } else F.resumed_frames = 0;
}
