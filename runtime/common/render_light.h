/* P6M — estado de luces y niebla del GE para el motor propio (render.c).
 *
 * Reproduce la iluminacion de vertice del GE: emisiva + ambiente + terminos difusos de hasta
 * cuatro luces direccionales o puntuales, y la niebla por z de vista ((z + fog_end) * fog_scale).
 * `enabled = 0` deja el sombreado simple anterior del motor (pruebas y mallas sin captura). */
#ifndef PES6_RENDER_LIGHT_H
#define PES6_RENDER_LIGHT_H

typedef struct {
    float pos[3], att[3], amb[3], dif[3];
    int point;
} render_light_src;

typedef struct {
    int enabled;              /* 1: camino GE (lit o unlit); 0: sombreado simple del motor */
    int lit;                  /* 1: luces GE; 0: color de material/vertice sin luces */
    int nlights;
    float nsign;              /* C_REVNORMAL: -1 invierte normales */
    float emissive[3];
    float ambient_g[3];       /* C_AMBIENT */
    float mat_amb[3];         /* C_MATAMBIENT */
    float mat_dif[3];         /* C_MATDIFFUSE */
    float mat_alpha;          /* (C_AMBIENTALPHA/255) * (C_MATALPHA/255) */
    render_light_src light[4];
    int fog;                  /* 1: aplicar niebla */
    float fog_color[3];
    float fog_end, fog_scale;
} render_lighting;

#endif
