/* PES6PORT — visor 3D software de modelos P6M (docs/59, Etapa 2). */
#ifndef PES6_P6M_VIEW_H
#define PES6_P6M_VIEW_H

#include <stdint.h>
#include "p6m.h"

enum {
    P6M_VIEW_SOLID = 0,
    P6M_VIEW_TEXTURE = 1,
    P6M_VIEW_WIRE = 2,
    P6M_VIEW_NORMALS = 4,
    P6M_VIEW_SKELETON = 8,
    P6M_VIEW_UV = 16
};

typedef struct {
    float yaw, pitch;       /* grados */
    float dist;             /* distancia / radio */
    float panx, pany;       /* desplazamiento en pantalla (-1..1) */
    int mode;               /* mascara P6M_VIEW_* */
    int anim;               /* indice de animacion, -1 = reposo */
    float time, fps;
    int playing;
} p6m_view;

void p6m_view_default(p6m_view *v);
void p6m_view_reset(p6m_view *v);
void p6m_view_preset(p6m_view *v, int preset);   /* 0 frente,1 lado,2 arriba,3 atras */
/* The distance (view->dist) at which the whole model fits a w x h picture at the view's angles. */
float p6m_view_fit(const p6m_model *m, const p6m_view *v, int w, int h);
void p6m_view_advance(p6m_view *v, const p6m_model *m, float dt);
/* Dibuja en px (w*h, formato 0xAABBGGRR). */
void p6m_view_render(const p6m_model *m, const p6m_view *v, uint32_t *px, int w, int h);

#endif
