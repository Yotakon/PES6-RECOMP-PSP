/* PES6PORT — FLOW's pictograms: what a button does, drawn instead of its name (settings.flow_icons).
 * Strokes in a square from -1 to 1 (y down). The match turns them into cells of its lettering's
 * distance field (runtime/android/main.c) and the Controls page draws them from the same numbers
 * (launcher.c), so both look alike. */
#ifndef PES6_FLOW_ICONS_H
#define PES6_FLOW_ICONS_H
#include <math.h>

enum {
    FI_NONE = -1,
    FI_SHOOT, FI_PASS, FI_CROSS, FI_THROUGH, FI_SWAP, FI_RUN, FI_SKILL, FI_PUSH, FI_BURST, FI_CANCEL, FI_SUPPORT,
    FI_MARK, FI_SLIDE, FI_KEEPER, FI_CLEAR, FI_HEAD, FI_HEAD_LONG, FI_DROP, FI_CORNER, FI_BALL, FI_CURVE_L,
    FI_CURVE_R, FI_JUMP, FI_STAY, FI_WALL, FI_PENALTY, FI_SHIELD, FI_ATTACK, FI_COUNT
};

#define PES6_ICON_STROKE 0.095f

/* L: a stroke from (a,b) to (c,d). O: a ring at (a,b), radius c. D: a filled disc. */
typedef struct { char t; float a, b, c, d; } pes6_icon_part;
#define FI_MAX_PARTS 14
#define L_(a, b, c, d) { 'L', a, b, c, d }
#define O_(x, y, r) { 'O', x, y, r, 0 }
#define D_(x, y, r) { 'D', x, y, r, 0 }
#define HEAD_R(x, y) L_(x, y, (x) - .30f, (y) - .26f), L_(x, y, (x) - .30f, (y) + .26f)      /* an arrow's point, rightwards */
#define HEAD_U(x, y) L_(x, y, (x) - .26f, (y) + .30f), L_(x, y, (x) + .26f, (y) + .30f)      /* ...upwards */

static const pes6_icon_part PES6_ICONS[FI_COUNT][FI_MAX_PARTS] = {
    [FI_SHOOT]     = { D_(.45f, 0, .34f), L_(-.85f, -.35f, -.20f, -.35f), L_(-.95f, 0, -.15f, 0), L_(-.85f, .35f, -.20f, .35f) },
    [FI_PASS]      = { D_(-.62f, 0, .22f), L_(-.20f, 0, .80f, 0), HEAD_R(.80f, 0) },
    [FI_CROSS]     = { D_(-.72f, .50f, .17f), L_(-.60f, .20f, -.35f, -.30f), L_(-.35f, -.30f, 0, -.52f), L_(0, -.52f, .40f, -.30f),
                       L_(.40f, -.30f, .66f, .40f), L_(.66f, .40f, .84f, .02f), L_(.66f, .40f, .34f, .18f) },
    [FI_THROUGH]   = { D_(-.10f, -.62f, .22f), D_(-.10f, .62f, .22f), L_(-.85f, 0, .82f, 0), HEAD_R(.82f, 0) },
    [FI_SWAP]      = { L_(-.70f, -.34f, .70f, -.34f), HEAD_R(.70f, -.34f), L_(-.70f, .34f, .70f, .34f),
                       L_(-.70f, .34f, -.40f, .08f), L_(-.70f, .34f, -.40f, .60f) },
    [FI_RUN]       = { L_(-.62f, -.55f, -.05f, 0), L_(-.05f, 0, -.62f, .55f), L_(.10f, -.55f, .67f, 0), L_(.67f, 0, .10f, .55f) },
    [FI_SKILL]     = { L_(-.80f, .45f, -.40f, -.45f), L_(-.40f, -.45f, .02f, .45f), L_(.02f, .45f, .55f, -.45f),
                       L_(.55f, -.45f, .20f, -.38f), L_(.55f, -.45f, .62f, -.08f) },
    [FI_PUSH]      = { D_(-.68f, 0, .22f), L_(-.30f, 0, -.10f, 0), L_(.12f, 0, .32f, 0), L_(.50f, 0, .82f, 0), HEAD_R(.82f, 0) },
    [FI_BURST]     = { L_(-.80f, -.50f, -.35f, 0), L_(-.35f, 0, -.80f, .50f), L_(-.20f, -.50f, .25f, 0), L_(.25f, 0, -.20f, .50f),
                       L_(.40f, -.50f, .85f, 0), L_(.85f, 0, .40f, .50f) },
    [FI_CANCEL]    = { O_(0, 0, .68f), L_(-.48f, .48f, .48f, -.48f) },
    [FI_SUPPORT]   = { D_(-.40f, -.42f, .24f), L_(-.74f, .58f, -.40f, .04f), L_(-.40f, .04f, -.06f, .58f),
                       D_(.42f, -.42f, .24f), L_(.08f, .58f, .42f, .04f), L_(.42f, .04f, .76f, .58f) },
    [FI_MARK]      = { D_(0, -.45f, .28f), L_(-.55f, .62f, -.30f, .06f), L_(-.30f, .06f, .30f, .06f), L_(.30f, .06f, .55f, .62f) },
    [FI_SLIDE]     = { D_(-.62f, -.34f, .22f), L_(-.48f, -.04f, -.02f, .30f), L_(-.02f, .30f, .78f, .30f), L_(-.02f, .30f, .28f, -.06f),
                       L_(-.85f, .62f, .85f, .62f) },
    [FI_KEEPER]    = { L_(-.34f, .10f, -.34f, -.46f), L_(-.08f, .10f, -.08f, -.70f), L_(.18f, .10f, .18f, -.66f),
                       L_(.44f, .10f, .44f, -.44f), L_(-.34f, .10f, -.34f, .42f), L_(.44f, .10f, .44f, .40f),
                       L_(-.34f, .42f, -.10f, .66f), L_(-.10f, .66f, .20f, .66f), L_(.20f, .66f, .44f, .40f),
                       L_(-.34f, .30f, -.72f, -.04f) },
    [FI_CLEAR]     = { D_(-.55f, .52f, .22f), L_(-.22f, .22f, .66f, -.66f), L_(.66f, -.66f, .20f, -.62f), L_(.66f, -.66f, .62f, -.20f) },
    [FI_HEAD]      = { O_(-.30f, .30f, .40f), D_(.30f, -.40f, .21f), L_(.36f, .24f, .80f, .24f), HEAD_R(.80f, .24f) },
    [FI_HEAD_LONG] = { O_(-.46f, .36f, .36f), D_(-.08f, -.34f, .18f), L_(.18f, -.46f, .52f, -.46f), L_(.52f, -.46f, .76f, .20f),
                       L_(.76f, .20f, .88f, -.14f), L_(.76f, .20f, .46f, .02f) },
    [FI_DROP]      = { L_(0, -.80f, 0, -.05f), L_(0, -.05f, -.28f, -.34f), L_(0, -.05f, .28f, -.34f), D_(0, .30f, .21f),
                       L_(-.80f, .66f, .80f, .66f) },
    [FI_CORNER]    = { L_(-.45f, -.72f, -.45f, .68f), L_(-.45f, -.70f, .22f, -.44f), L_(.22f, -.44f, -.45f, -.18f),
                       L_(-.78f, .68f, .70f, .68f), D_(.30f, .36f, .20f) },
    [FI_BALL]      = { O_(0, 0, .66f), D_(0, 0, .24f), L_(0, -.24f, 0, -.66f), L_(.22f, -.07f, .62f, -.21f),
                       L_(.14f, .19f, .38f, .53f), L_(-.14f, .19f, -.38f, .53f), L_(-.22f, -.07f, -.62f, -.21f) },
    [FI_CURVE_L]   = { L_(.50f, .66f, .46f, .08f), L_(.46f, .08f, .16f, -.28f), L_(.16f, -.28f, -.62f, -.36f),
                       L_(-.62f, -.36f, -.32f, -.64f), L_(-.62f, -.36f, -.32f, -.08f) },
    [FI_CURVE_R]   = { L_(-.50f, .66f, -.46f, .08f), L_(-.46f, .08f, -.16f, -.28f), L_(-.16f, -.28f, .62f, -.36f),
                       L_(.62f, -.36f, .32f, -.64f), L_(.62f, -.36f, .32f, -.08f) },
    [FI_JUMP]      = { L_(-.48f, .30f, -.48f, -.55f), HEAD_U(-.48f, -.55f), L_(.48f, .30f, .48f, -.55f), HEAD_U(.48f, -.55f),
                       L_(-.85f, .66f, .85f, .66f) },
    [FI_STAY]      = { L_(-.55f, -.50f, -.55f, .50f), L_(0, -.50f, 0, .50f), L_(.55f, -.50f, .55f, .50f), L_(-.85f, .66f, .85f, .66f) },
    [FI_WALL]      = { L_(-.82f, -.50f, .10f, -.50f), L_(-.82f, 0, .10f, 0), L_(-.82f, .50f, .10f, .50f), L_(-.82f, -.50f, -.82f, .50f),
                       L_(.10f, -.50f, .10f, .50f), L_(-.36f, -.50f, -.36f, 0), L_(-.58f, 0, -.58f, .50f), L_(-.12f, 0, -.12f, .50f),
                       L_(.30f, 0, .86f, 0), HEAD_R(.86f, 0) },
    [FI_PENALTY]   = { L_(-.78f, .60f, -.78f, -.56f), L_(-.78f, -.56f, .78f, -.56f), L_(.78f, -.56f, .78f, .60f), D_(0, .34f, .24f) },
    [FI_SHIELD]    = { L_(-.62f, -.62f, .62f, -.62f), L_(-.62f, -.62f, -.55f, .12f), L_(.62f, -.62f, .55f, .12f),
                       L_(-.55f, .12f, 0, .74f), L_(.55f, .12f, 0, .74f) },
    [FI_ATTACK]    = { L_(-.55f, -.05f, 0, -.62f), L_(0, -.62f, .55f, -.05f), L_(-.55f, .55f, 0, -.02f), L_(0, -.02f, .55f, .55f) },
};
#undef L_
#undef O_
#undef D_
#undef HEAD_R
#undef HEAD_U

/* How far (x, y) is from the icon's ink: <= 0 inside it. */
static inline float pes6_icon_dist(int icon, float x, float y) {
    float best = 9.0f;
    if (icon < 0 || icon >= FI_COUNT) return best;
    for (int i = 0; i < FI_MAX_PARTS && PES6_ICONS[icon][i].t; i++) {
        const pes6_icon_part *p = &PES6_ICONS[icon][i];
        float d;
        if (p->t == 'L') {
            const float px = x - p->a, py = y - p->b, dx = p->c - p->a, dy = p->d - p->b;
            float t = (px * dx + py * dy) / (dx * dx + dy * dy);
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            d = hypotf(px - dx * t, py - dy * t) - PES6_ICON_STROKE;
        } else if (p->t == 'O') {
            d = fabsf(hypotf(x - p->a, y - p->b) - p->c) - PES6_ICON_STROKE;
        } else {
            d = hypotf(x - p->a, y - p->b) - p->c;
        }
        if (d < best) best = d;
    }
    return best;
}

#endif
