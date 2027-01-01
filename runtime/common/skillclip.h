/* skillclip: SkillClipSpec (manifiesto por finta) y controlador hibrido sin iman ni patinaje.
 * El manifiesto lo hornea tools/fintas_skill.py; el runtime lo carga si existe
 * <io root>/assets/animations/feints/skillclips/<id>.json y lo aplica de forma acotada.
 * Ver docs/feints-calibration.md y docs/95-fintas-skillclip.md. */
#ifndef PES6_SKILLCLIP_H
#define PES6_SKILLCLIP_H

#include <stdint.h>

#define SKILL_MAX_CONTACTS 8
#define SKILL_MAX_LOCKS 4
#define SKILL_MAX_CURVE 8

enum { SKILL_FOOT_L = 0, SKILL_FOOT_R = 1 };
enum { SKILL_TOUCH_APPROACH = 0, SKILL_TOUCH_FEINT = 1, SKILL_TOUCH_EXIT = 2 };

typedef struct { float t, w; } skillclip_pt;
typedef struct {
    float time;
    int foot;                 /* SKILL_FOOT_L / SKILL_FOOT_R */
    int type;                 /* SKILL_TOUCH_* */
    float impulse[3];         /* m/s estimados del pie en el contacto */
    float spin;               /* vueltas/rad s del ultimo toque */
    float radius_offset;      /* hueco superficie pie-balon medido (m) */
    float foot_speed;
} skillclip_contact;
typedef struct {
    int foot;
    float start_time, end_time;
    int lock_xz, lock_y;
    float max_allowed_slip;
} skillclip_footlock;
typedef struct {
    float blend_in, blend_out;
    float max_snap_distance;  /* metros */
    skillclip_pt pos_curve[SKILL_MAX_CURVE];
    int n_pos;
    skillclip_pt rot_curve[SKILL_MAX_CURVE];
    int n_rot;
    int preserve_spin;
} skillclip_ballconstraint;
typedef struct {
    float min_play_rate, max_play_rate, blend_time;
} skillclip_speedcomp;
typedef struct {
    char id[48], clip[64];
    float duration;
    float fps;
    int motion_fps;
    int root_motion_mode;     /* 0 baked_hybrid, 1 clip_driven, 2 code_assisted */
    skillclip_contact contacts[SKILL_MAX_CONTACTS];
    int n_contacts;
    skillclip_ballconstraint ball;
    skillclip_footlock locks[SKILL_MAX_LOCKS];
    int n_locks;
    skillclip_speedcomp speed;
    /* metricas horneadas (se usan en tests/validacion, no cambian la fisica) */
    float contact_gap_m, baseline_slip_xz, baseline_slip_y, new_slip_xz, new_slip_y;
    float ball_speed_jump_mps, exit_velocity_error;
} skillclip_spec;

/* Carga un manifiesto JSON (subconjunto generado por tools/fintas_skill.py). 0 = ok. */
int skillclip_load(skillclip_spec *out, const char *path);
/* Envolvente 0..1 de la ventana de contacto mas cercana a `time` (blendIn/blendOut en s). */
float skillclip_contact_weight(const skillclip_spec *s, float time, int *contact_idx);
/* Peso de la curva posicional/rotacional en u=0..1. */
float skillclip_curve(const skillclip_pt *pts, int n, float u);
/* Limita el destino (tx,tz) a maxSnapDistance del balon actual (bx,bz) si hay peso de contacto.
 * Devuelve el peso aplicado; *steered = 1 si el destino se degrado a steering correctivo. */
float skillclip_limit_target(const skillclip_spec *s, float time, float bx, float bz,
                             float *tx, float *tz, int *steered);
/* Ritmo de reproduccion acotado a [minPlayRate,maxPlayRate]. */
float skillclip_clamp_play_rate(const skillclip_spec *s, float desired);
/* 1 si el pie esta en una ventana footLock en `time`; devuelve peso 0..1 de bloqueo. */
float skillclip_footlock_weight(const skillclip_spec *s, float time, int foot, float *max_slip);
/* Liberacion en exit_touch: escribe impulso (m/s) y spin transferidos, escalados por peso 0..1. */
void skillclip_release(const skillclip_spec *s, float time, float weight, float impulse_out[3], float *spin_out);
/* Debug visual (PES6_SKILL_DEBUG=1): puntos en unidades de campo, y=arriba. */
void skillclip_debug_clear(void);
void skillclip_debug_set(float ball_x, float ball_z, float exp_x, float exp_z,
                         float imp_x, float imp_z, float foot_x, float foot_z, int foot_state);
/* Devuelve triangulos (pes6_ge_pt: x,y,z,rgba) en out, como weather.c; 0 sin debug. */
int pes6_skill_debug_overlay(void *out, int max);
int pes6_skill_debug_active(void);

#endif
