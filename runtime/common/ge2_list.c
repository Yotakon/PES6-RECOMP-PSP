/* ge2: procesador de órdenes gráficas nuevo, escrito desde cero (docs/94).
 * Paso 1: recorrer una display list y entregar cada dibujo con la dirección de sus vértices.
 * No toca ni lee el estado de ge.c. Se incluye desde ge.c solo para contrastarlo (PES6_GE2_CHECK=1). */

typedef struct { uint32_t prim, vtype, vaddr, iaddr; } ge2_draw;
typedef struct { uint32_t pc, depth, signal, ret[64][2]; } ge2_cursor;
typedef struct { uint32_t base, offset, vaddr, iaddr, vtype; } ge2_regs;

/* Tamaño en bytes de un vértice (todas sus posturas), según el formato VTYPE del GE. */
static uint32_t ge2_stride(uint32_t vt) {
    static const uint32_t num[4] = { 0, 1, 2, 4 };       /* nada, 8 bits, 16 bits, float */
    static const uint32_t col[8] = { 0, 0, 0, 0, 2, 2, 2, 4 };
    const uint32_t part[5][2] = {                          /* {cuántos, tamaño de cada uno} */
        { (vt >> 9 & 3) ? (vt >> 14 & 7) + 1 : 0, num[vt >> 9 & 3] },   /* pesos */
        { (vt & 3) ? 2 : 0, num[vt & 3] },                               /* uv */
        { col[vt >> 2 & 7] ? 1 : 0, col[vt >> 2 & 7] },                  /* color */
        { (vt >> 5 & 3) ? 3 : 0, num[vt >> 5 & 3] },                     /* normal */
        { (vt >> 7 & 3) ? 3 : 0, num[vt >> 7 & 3] },                     /* posición */
    };
    uint32_t size = 0, align = 1;
    for (int i = 0; i < 5; i++) {
        if (!part[i][0]) continue;
        const uint32_t a = part[i][1];
        size = (size + a - 1) / a * a + part[i][0] * a;
        if (a > align) align = a;
    }
    return (size + align - 1) / align * align * ((vt >> 18 & 7) + 1);
}

static void ge2_consume(ge2_regs *r, uint32_t count) {
    static const uint32_t isz[4] = { 0, 1, 2, 4 };
    const uint32_t idx = r->vtype >> 11 & 3;
    if (idx) r->iaddr += count * isz[idx];
    else     r->vaddr += count * ge2_stride(r->vtype);
}

static uint32_t ge2_target(const ge2_regs *r, uint32_t arg) { return ((r->base | arg) + r->offset) & 0x0FFFFFFFu; }

static void ge2_push(ge2_cursor *c, const ge2_regs *r) {
    if (c->depth < 64) { c->ret[c->depth][0] = c->pc; c->ret[c->depth][1] = r->offset; c->depth++; }
}
static void ge2_pop(ge2_cursor *c, ge2_regs *r) {
    if (c->depth) { c->depth--; c->pc = c->ret[c->depth][0]; r->offset = c->ret[c->depth][1]; }
}

/* Avanza desde c->pc hasta `stall` (0: hasta END). `emit` recibe cada dibujo en orden. */
static void ge2_walk(ge2_cursor *c, uint32_t stall, ge2_regs *r, void (*emit)(const ge2_draw *)) {
    for (uint32_t budget = 1u << 24; budget; budget--) {
        if (stall && c->pc == stall) return;
        const uint32_t at = c->pc, word = rd32(at), op = word >> 24, arg = word & 0xFFFFFFu;
        const uint32_t signal = c->signal;
        c->signal = 0;
        c->pc += 4;
        switch (op) {
        case 0x01: r->vaddr = ge2_target(r, arg); break;
        case 0x02: r->iaddr = ge2_target(r, arg); break;
        case 0x04: {                                        /* PRIM */
            const ge2_draw d = { arg, r->vtype, r->vaddr, r->iaddr };
            emit(&d);
            ge2_consume(r, arg & 0xFFFF);
            break;
        }
        case 0x05: case 0x06: ge2_consume(r, (arg & 0xFF) * (arg >> 8 & 0xFF)); break;   /* curvas */
        case 0x07: ge2_consume(r, arg & 0xFFFF); break;      /* caja de recorte */
        case 0x08: c->pc = ge2_target(r, arg) & ~3u; break;
        case 0x0A: ge2_push(c, r); c->pc = ge2_target(r, arg) & ~3u; break;
        case 0x0B: ge2_pop(c, r); break;
        case 0x0C: {                                         /* END, o segunda mitad de un SIGNAL */
            if (!signal) return;
            const uint32_t sig = signal - 1, how = sig >> 16 & 0xFF;
            const uint32_t to = ((sig & 0xFFFF) << 16 | (arg & 0xFFFF)) & 0x0FFFFFFCu;
            if (how == 0x10) c->pc = to;
            else if (how == 0x11) { ge2_push(c, r); c->pc = to; }
            else if (how == 0x12) ge2_pop(c, r);
            break;
        }
        case 0x0E: c->signal = arg + 1; break;
        case 0x10: r->base = (arg & 0x0F0000u) << 8; break;
        case 0x12: r->vtype = arg; break;
        case 0x13: r->offset = arg << 8; break;
        case 0x14: r->offset = at; break;
        default: break;
        }
    }
}
