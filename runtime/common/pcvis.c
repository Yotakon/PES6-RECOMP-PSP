/* PES6PORT — qué piezas del cuerpo ve cada jugador (ver pcvis.h). Transcripción de la función
 * 00965EA0 de PES6.exe, solo el nivel 0 (el cuerpo detallado). */
#include "pcvis.h"

/* La máscara del juego lleva el nivel 0 en el bit 0: sin él la llamada OCULTA la pieza en ese nivel. */
#define SHOW(c) (v |= 1ull << (c))
#define HIDE(c) (v &= ~(1ull << (c)))

uint64_t pes6_pcvis(const uint8_t *o, const uint8_t *p, uint8_t boot_type) {
    /* Tacos: tabla 00D44F1C de PES6.exe, por tipo de botín. */
    static const uint8_t studs[17] = { 49, 49, 49, 50, 50, 50, 52, 52, 52, 52, 51, 51, 51, 51, 51, 51, 51 };
    const uint32_t role = (uint32_t)o[0xC] | (uint32_t)o[0xD] << 8 | (uint32_t)o[0xE] << 16 | (uint32_t)o[0xF] << 24;
    uint64_t v = 0;
    SHOW(0);
    if (role == 0 || role == 1) {
        if (!o[0x1FF]) {                                 /* manga corta */
            SHOW(3);
            SHOW(o[0x207] ? 0x1E : 0x1F);
            if (role == 0) {
                if (o[0x1FE]) SHOW(0x35); else { SHOW(0x22); SHOW(0x23); }
            } else if (o[0x1FE]) {
                SHOW(0x26);
            } else {
                SHOW((o[0x208] & 1) ? 0x24 : 0x22);
                SHOW((o[0x208] & 2) ? 0x25 : 0x23);
            }
        } else {                                         /* manga larga */
            if (role == 1) SHOW(0x17); else { HIDE(0x17); SHOW(0x27); }
            SHOW(4);
            SHOW(o[0x207] ? 0x20 : 0x21);
            if (role == 0) {
                if (o[0x1FE]) SHOW(0x35); else { SHOW(0x22); SHOW(0x23); }
            }
        }
    }
    if (o[0x204] == 1) SHOW(0x2D);
    if (o[0x204] == 2) SHOW(0x2E);
    /* Manos y guante (categorías 1 y 2): esta función nunca las enseña en el nivel 0; lo hace game.ovl. */
    SHOW(p[0xA] ? 0x29 : 0x28);
    if (o[0x202] == 1) SHOW(0x10);
    if (o[0x203] == 1) SHOW(0x2F);
    if (o[0x203] == 2) SHOW(0x30);
    if (p[2] & 1) SHOW(0x1B);
    if (p[2] & 2) SHOW(0x1C);
    SHOW(o[0x201] ? 0x14 : 0x13);
    SHOW(o[0x206] ? 0xD : 0xC);
    if (o[0x209] & 1) SHOW(8);
    if (o[0x209] & 2) SHOW(9);
    if (o[0x30] != 0xC0) {
        if (o[0x1FD] == 0) SHOW(5);
        if (o[0x1FD] == 1) SHOW(6);
        if (o[0x1FD] == 2) SHOW(7);
    } else {
        SHOW(role == 1 ? 5 : 6);
    }
    SHOW((o[0x20A] & 1) ? 0x16 : 0x15);
    if (p[8] == 1) SHOW(0xE);
    if (p[8] == 2) SHOW(o[0x201] ? 0x1D : 0xF);
    SHOW(p[0xB] ? 0x12 : 0x11);
    if (p[4] == 1) SHOW(0x18);
    if (p[4] == 2) SHOW(0x19);
    if (p[0xC] == 1) SHOW(0xA);
    if (p[0xC] == 2) {
        if (o[0x201]) { HIDE(0xB); SHOW(0x1A); } else SHOW(0xB);
    }
    if (p[0xD] & 1) SHOW(0x2B);
    if (p[0xD] & 2) SHOW(0x2C);
    if (boot_type < sizeof studs) SHOW(studs[boot_type]);
    return v;
}

uint64_t pes6_pcvis_live(uint64_t bits, const uint8_t *state_vis) {
    if (!state_vis) return bits;
    static const uint8_t cats[] = { 0x0B, 0x0F, 0x13, 0x14, 0x1A, 0x1D };
    uint64_t out = bits & ~PES6_PCVIS_SHIRT_MASK;
    for (unsigned i = 0; i < sizeof cats / sizeof cats[0]; i++)
        if (state_vis[cats[i]]) out |= 1ull << cats[i];
    return out;
}
