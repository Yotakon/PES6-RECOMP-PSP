/* PES6PORT — lector de VIF de los modelos de PS2 (ver vif.h). */
#include "vif.h"

#include <stdio.h>
#include <zlib.h>
#include <stdlib.h>
#include <string.h>

#define VU_WORDS 1024               /* quadwords de la memoria de datos de la VU1 */
#define VU_MAX_C  4

#define VIF_STCYCL 0x01
#define VIF_UNPACK 0x60

typedef struct {
    uint32_t addr;
    int vn, bits, n, cl, wl, usn;
    const uint8_t *data;            /* desde donde empiezan los datos */
} vif_op;

typedef struct {
    vif_op *op;
    int n, cap;
} op_list;

typedef struct {
    uint16_t q[VU_WORDS][VU_MAX_C];
    uint8_t w[VU_WORDS];            /* componentes escritos en cada quadword */
} vu_mem;

static int op_push(op_list *l, const vif_op *op) {
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 256;
        vif_op *p = realloc(l->op, (size_t)cap * sizeof *p);
        if (!p) return -1;
        l->op = p;
        l->cap = cap;
    }
    l->op[l->n++] = *op;
    return 0;
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

/* Escribe un UNPACK en la memoria de la VU1 con el direccionamiento de STCYCL
 * (wl palabras seguidas y salto de cl). Devuelve -1 si se sale de la memoria. */
static int vu_write(vu_mem *vu, const vif_op *op) {
    int per = op->vn;
    size_t step = (size_t)per * (size_t)op->bits / 8;
    if (op->bits == 5) return 0;                 /* V4-5: no lo usan estos modelos */
    for (int j = 0; j < op->n; j++) {
        int a = op->addr;
        a += (op->cl >= op->wl) ? (j / op->wl) * op->cl + (j % op->wl) : j;
        if (a < 0 || a >= VU_WORDS) return -1;
        const uint8_t *p = op->data + (size_t)j * step;
        int c = 0;
        if (op->bits == 16) {
            for (int k = 0; k < per && k < VU_MAX_C; k++) vu->q[a][k] = rd16(p + 2 * k);
            c = per;
        } else if (op->bits == 8) {
            for (int k = 0; k < per && k < VU_MAX_C; k++) vu->q[a][k] = p[k];
            c = per;
        } else if (op->bits == 32) {
            for (int k = 0; k < per && k < VU_MAX_C; k++)
                vu->q[a][k] = (uint16_t)(p[4 * k] | (p[4 * k + 1] << 8));
            c = per;
        }
        if (c > VU_MAX_C) c = VU_MAX_C;
        if (c > vu->w[a]) vu->w[a] = (uint8_t)c;
    }
    return 0;
}

/* Decodifica la cadena VIF de un trozo: guarda las operaciones y su escritura
 * en la VU1. `data` es el trozo entero; la cadena empieza en +0xB0. */
static int vif_decode(const uint8_t *data, size_t size, vu_mem *vu, op_list *ops, char *err) {
    size_t p = 0xB0;
    int cl = 1, wl = 1;
    while (p + 4 <= size) {
        uint32_t w = (uint32_t)data[p] | ((uint32_t)data[p + 1] << 8) |
                     ((uint32_t)data[p + 2] << 16) | ((uint32_t)data[p + 3] << 24);
        const int cmd = (int)(w >> 24) & 0x7F;
        const int num = (int)((w >> 16) & 0xFF);
        const int imm = (int)(w & 0xFFFF);
        p += 4;
        if (w == 0) continue;
        if (cmd == VIF_STCYCL) { cl = imm & 0xFF; wl = (imm >> 8) & 0xFF; continue; }
        if (cmd >= VIF_UNPACK) {
            vif_op op;
            static const int bits_by_vl[4] = { 32, 16, 8, 5 };
            memset(&op, 0, sizeof op);
            op.vn = ((cmd >> 2) & 3) + 1;
            op.bits = bits_by_vl[cmd & 3];
            op.n = num ? num : 256;
            op.addr = (uint32_t)(imm & 0x3FF);
            op.usn = (imm >> 14) & 1;
            op.cl = cl > 0 ? cl : 1;
            op.wl = wl > 0 ? wl : 1;
            size_t elem = (size_t)op.vn * (size_t)op.bits / 8;
            if (op.bits == 5) elem = 2;
            size_t bytes = elem * (size_t)op.n;
            size_t padded = (bytes + 3) & ~(size_t)3;
            if (p + padded > size) {
                snprintf(err, 128, "UNPACK fuera del trozo en 0x%zX", p);
                return -1;
            }
            op.data = data + p;
            if (vu_write(vu, &op) != 0) {
                snprintf(err, 128, "UNPACK fuera de la VU1 (0x%X)", op.addr);
                return -1;
            }
            if (op_push(ops, &op) != 0) { snprintf(err, 128, "sin memoria"); return -1; }
            p += padded;
            continue;
        }
        /* Resto de etiquetas: se saltan con su tamano (los modelos no las usan). */
        if (cmd == 0x20) p += 8;                               /* FLUSHE */
        else if (cmd == 0x30 || cmd == 0x31) p += 20;          /* STROW / STCOL */
        else if (cmd == 0x4A) p += 4 + (size_t)(num ? num : 256) * 8;   /* MPG */
    }
    return 0;
}

/* Dos filas de un UNPACK V4-16 (la cabecera del grupo). */
static void v4_rows(const vif_op *op, uint16_t row[2][4]) {
    memset(row, 0, 2 * 4 * sizeof row[0][0]);
    for (int r = 0; r < 2 && r < op->n; r++)
        for (int k = 0; k < 4; k++)
            row[r][k] = rd16(op->data + ((size_t)r * 4 + (size_t)k) * 2);
}

static int index_start_of(const op_list *ops) {
    for (int i = 0; i < ops->n; i++) {
        const vif_op *o = &ops->op[i];
        if (o->addr == 0 && o->vn == 4 && o->bits == 16 && o->n == 2 && o->cl == 1 && o->wl == 1) {
            uint16_t row[2][4];
            v4_rows(o, row);
            int v = row[1][2];
            return (v > 0 && v < 0x400) ? v : 0x40;
        }
    }
    return 0x40;
}

static void fill_vert(pes6_vif_vert *v, const vu_mem *vu, int addr) {
    memset(v, 0, sizeof *v);
    v->addr = addr;
    for (int k = 0; k < 3; k++) v->pos[k] = (int16_t)vu->q[addr][k];
    if (addr + 1 < VU_WORDS)
        for (int k = 0; k < 3; k++) v->nrm[k] = (int16_t)vu->q[addr + 1][k];
    if (addr + 2 < VU_WORDS && vu->w[addr + 2]) {
        v->nw = vu->w[addr + 2] > PES6_VIF_MAX_W ? PES6_VIF_MAX_W : vu->w[addr + 2];
        for (int k = 0; k < v->nw; k++) v->w[k] = vu->q[addr + 2][k];
    }
    if (addr + 3 < VU_WORDS) {
        v->uv[0] = (int16_t)vu->q[addr + 3][0];
        v->uv[1] = (int16_t)vu->q[addr + 3][1];
    }
}

static int parse_chunk(const uint8_t *block, size_t off, size_t size,
                       const int *nodes, int nnodes, pes6_vif_chunk *ch, char *err) {
    const uint8_t *data = block + off;
    vu_mem *vu = calloc(1, sizeof *vu);
    op_list ops;
    memset(&ops, 0, sizeof ops);
    if (!vu) { snprintf(err, 128, "sin memoria"); return -1; }
    if (vif_decode(data, size, vu, &ops, err) != 0) { free(vu); free(ops.op); return -1; }

    ch->n1 = (int)((uint32_t)data[0x1C] | ((uint32_t)data[0x1D] << 8) |
                   ((uint32_t)data[0x1E] << 16) | ((uint32_t)data[0x1F] << 24));
    ch->n2 = (int)((uint32_t)data[0x24] | ((uint32_t)data[0x25] << 8) |
                   ((uint32_t)data[0x26] << 16) | ((uint32_t)data[0x27] << 24));
    ch->bone_base = 0;
    if (ch->n1 >= 0 && ch->n2 >= 0 && ch->n1 + ch->n2 <= 64 && 0x90u + 2u * (uint32_t)(ch->n1 + ch->n2) <= size) {
        ch->bone_list = calloc((size_t)(ch->n1 + ch->n2), sizeof *ch->bone_list);
        if (ch->bone_list)
            for (int k = 0; k < ch->n1 + ch->n2; k++)
                ch->bone_list[k] = (uint16_t)(data[0x90 + 2 * k] | (data[0x91 + 2 * k] << 8));
    }
    ch->node = (int)((uint32_t)data[0x34] | ((uint32_t)data[0x35] << 8) |
                     ((uint32_t)data[0x36] << 16) | ((uint32_t)data[0x37] << 24));
    ch->cat = data[0x43];
    ch->node_id = (ch->node >= 0 && ch->node < nnodes) ? nodes[ch->node] : -1;

    const int i0 = index_start_of(&ops);
    if (getenv("PES6_VIF_OPS")) {
        fprintf(stderr, "[vifops] trozo nodo %d: %d ops, i0 %d\n", ch->node, ops.n, i0);
        for (int i = 0; i < ops.n && i < 40; i++) {
            const vif_op *o = &ops.op[i];
            fprintf(stderr, "[vifops]  %2d addr %4d vn %d bits %2d n %2d cl %d wl %d usn %d\n", i, (int)o->addr,
                    o->vn, o->bits, o->n, o->cl, o->wl, o->usn);
        }
    }
    int nctrl = 0, ninfo = 0;
    for (int i = 0; i < ops.n; i++) {
        const vif_op *o = &ops.op[i];
        if ((int)o->addr >= i0) continue;
        if (o->vn == 4 && o->bits == 16 && o->n == 2 && o->cl == 1 && o->wl == 1) nctrl++;
        if (o->vn == 2 && o->bits == 16 && o->n == 1 && o->cl == 1 && o->wl == 1) ninfo++;
    }
    if (nctrl < 1 || ninfo != nctrl - 1) {
        snprintf(err, 128, "grupos inconsistentes (%d cabeceras, %d fichas)", nctrl, ninfo);
        free(vu); free(ops.op);
        return -1;
    }
    ch->groups = calloc((size_t)ninfo, sizeof *ch->groups);
    if (!ch->groups) { snprintf(err, 128, "sin memoria"); free(vu); free(ops.op); return -1; }
    {
        int ic = 0, ii = 0, first = 1;
        for (int i = 0; i < ops.n; i++) {
            const vif_op *o = &ops.op[i];
            if ((int)o->addr >= i0) continue;
            if (o->vn == 4 && o->bits == 16 && o->n == 2 && o->cl == 1 && o->wl == 1) {
                if (first) {                                 /* cabecera raiz: su fin es la base de las matrices */
                    first = 0;
                    uint16_t row[2][4];
                    v4_rows(o, row);
                    ch->bone_base = row[0][3];
                    continue;
                }
                uint16_t row[2][4];
                v4_rows(o, row);
                pes6_vif_group *g = &ch->groups[ic++];
                g->start = row[0][2];
                g->end = row[0][3];
                for (int k = 0; k < 4; k++) {
                    g->bones[k] = row[1][k];
                    g->slots[k] = row[1][k] ? ((int)row[1][k] - ch->bone_base) / 4 : -1;
                }
                g->nbones = 0;
                for (int k = 0; k < 4; k++) if (g->bones[k]) g->nbones++;
                if (g->nbones < 1) g->nbones = 1;
            } else if (o->vn == 2 && o->bits == 16 && o->n == 1 && o->cl == 1 && o->wl == 1) {
                pes6_vif_group *g = &ch->groups[ii++];
                g->nverts = rd16(o->data);
                g->nweights = rd16(o->data + 2);
                if (g->nweights > 6) g->nweights = 6;
            }
        }
        if (ic != ninfo || ii != ninfo) {
            snprintf(err, 128, "grupos incompletos (%d/%d/%d)", ic, ii, ninfo);
            free(vu); free(ops.op); free(ch->groups); ch->groups = NULL;
            return -1;
        }
        ch->ngroups = ninfo;
    }

    if (getenv("PES6_VIF_MATS") && ch->ngroups) {
        /* The matrices the chunk uploads to the VU1, at the address its first group asks for. */
        const int a = ch->groups[0].bones[0];
        if (a > 0 && a + 4 <= VU_WORDS) {
            fprintf(stderr, "[vifmats] trozo %d slot %d:\n", ch->node, a);
            for (int r = 0; r < 4; r++)
                fprintf(stderr, "[vifmats]   %.3f %.3f %.3f %.3f\n",
                        vu->q[a + r][0], vu->q[a + r][1], vu->q[a + r][2], vu->q[a + r][3]);
        }
    }

    /* Indices: UNPACK V4-16 con cl=wl=1 a partir de i0. */
    int cap = 256;
    ch->idx = malloc((size_t)cap * sizeof *ch->idx);
    if (!ch->idx) { snprintf(err, 128, "sin memoria"); free(vu); free(ops.op); return -1; }
    for (int i = 0; i < ops.n; i++) {
        const vif_op *o = &ops.op[i];
        if ((int)o->addr < i0) continue;
        if (o->vn != 4 || o->bits != 16 || o->cl != 1 || o->wl != 1 || !o->usn) continue;
        for (int j = 0; j < o->n; j++) {
            for (int k = 0; k < 4; k++) {
                if (ch->nidx == cap) {
                    cap *= 2;
                    int *p = realloc(ch->idx, (size_t)cap * sizeof *p);
                    if (!p) { snprintf(err, 128, "sin memoria"); free(vu); free(ops.op); return -1; }
                    ch->idx = p;
                }
                ch->idx[ch->nidx++] = rd16(o->data + ((size_t)j * 4 + (size_t)k) * 2);
            }
        }
    }

    /* Vertices: direcciones unicas de los indices, en orden de aparicion. */
    int *map = malloc(VU_WORDS * sizeof *map);
    if (!map) { snprintf(err, 128, "sin memoria"); free(vu); free(ops.op); return -1; }
    for (int i = 0; i < VU_WORDS; i++) map[i] = -1;
    int vcap = 256;
    ch->verts = malloc((size_t)vcap * sizeof *ch->verts);
    if (!ch->verts) { snprintf(err, 128, "sin memoria"); free(map); free(vu); free(ops.op); return -1; }
    for (int i = 0; i < ch->nidx; i++) {
        int a = ch->idx[i] & 0x7FFF;
        if (a >= VU_WORDS) { snprintf(err, 128, "vertice 0x%X fuera de la VU1", a); goto fail; }
        if (map[a] >= 0) continue;
        if (ch->nverts == vcap) {
            vcap *= 2;
            pes6_vif_vert *p = realloc(ch->verts, (size_t)vcap * sizeof *p);
            if (!p) { snprintf(err, 128, "sin memoria"); goto fail; }
            ch->verts = p;
        }
        fill_vert(&ch->verts[ch->nverts], vu, a);
        map[a] = ch->nverts++;
    }
    for (int i = 0; i < ch->nverts; i++) {
        int a = ch->verts[i].addr, ok = 0;
        for (int g = 0; g < ch->ngroups; g++)
            if (a >= ch->groups[g].start && a < ch->groups[g].end) {
                if (!ch->groups[g].vert_count) ch->groups[g].first_vert = i + 1;
                ch->groups[g].vert_count++;
                ok = 1;
                break;
            }
        if (!ok) { snprintf(err, 128, "vertice 0x%X fuera de los grupos", a); goto fail; }
    }
    /* Grupo de cada vertice (los grupos no van en el orden de los vertices): lo usa el cuerpo PS2. */
    if (ch->ngroups && (ch->vgroup = malloc((size_t)ch->nverts * sizeof *ch->vgroup)))
        for (int k = 0; k < ch->nverts; k++) {
            int gg = -1;
            for (int g = 0; g < ch->ngroups; g++)
                if (ch->verts[k].addr >= ch->groups[g].start && ch->verts[k].addr < ch->groups[g].end) { gg = g; break; }
            ch->vgroup[k] = (int16_t)gg;
        }

    /* Rachas de ADC=0 con la paridad del indice global. */
    int flat_cap = ch->nidx + 64;
    ch->run_idx = malloc((size_t)flat_cap * sizeof *ch->run_idx);
    ch->runs = malloc((size_t)64 * sizeof *ch->runs);
    if (!ch->run_idx || !ch->runs) { snprintf(err, 128, "sin memoria"); goto fail; }
    int rcap = 64, flat_n = 0;
    for (int i = 2; i < ch->nidx; ) {
        if (ch->idx[i] & 0x8000) { i++; continue; }
        int i0r = i;
        while (i < ch->nidx && !(ch->idx[i] & 0x8000)) i++;
        int first = i0r - 2, n = i - first, outn = 0;
        int dup = i0r % 2;
        if (n <= 0) continue;
        while (flat_n + n + dup > flat_cap) {
            flat_cap *= 2;
            int *p = realloc(ch->run_idx, (size_t)flat_cap * sizeof *p);
            if (!p) { snprintf(err, 128, "sin memoria"); goto fail; }
            ch->run_idx = p;
        }
        if (ch->nruns == rcap) {
            rcap *= 2;
            pes6_vif_run *p = realloc(ch->runs, (size_t)rcap * sizeof *p);
            if (!p) { snprintf(err, 128, "sin memoria"); goto fail; }
            ch->runs = p;
        }
        if (dup) ch->run_idx[flat_n++] = map[ch->idx[first] & 0x7FFF];
        for (int k = 0; k < n; k++) {
            int a = ch->idx[first + k] & 0x7FFF;
            if (map[a] < 0) { snprintf(err, 128, "vertice 0x%X sin leer", a); goto fail; }
            ch->run_idx[flat_n++] = map[a];
            outn++;
        }
        ch->runs[ch->nruns].first = flat_n - outn - (dup ? 1 : 0);
        ch->runs[ch->nruns].count = outn + (dup ? 1 : 0);
        if (ch->runs[ch->nruns].count > 2) ch->ntris += ch->runs[ch->nruns].count - 2;
        ch->nruns++;
    }
    ch->nrun_idx = flat_n;

fail:
    free(map);
    free(vu);
    free(ops.op);
    return err[0] ? -1 : 0;
}

int pes6_vif_load(const uint8_t *data, size_t size, pes6_vif_model *m) {
    memset(m, 0, sizeof *m);
    /* Tabla 2 del modelo (+0x14 cuantas, +0x18 pares (marco, padre), +0x1C locales 4x4): el juego
     * compone la ranura j como local_j x (tabla 1 animada del padre). FUN_08815f8c (docs/48). */
    if (size >= 0x20) {
        uint32_t cnt = 0, poff = 0, loff = 0;
        memcpy(&cnt, data + 0x14, 4); memcpy(&poff, data + 0x18, 4); memcpy(&loff, data + 0x1C, 4);
        if (cnt > 0 && cnt <= 64 && poff + 4 * (size_t)cnt <= size && loff + 64 * (size_t)cnt <= size) {
            m->t2_pair = malloc(4 * (size_t)cnt);
            m->t2_local = malloc(64 * (size_t)cnt);
            if (m->t2_pair && m->t2_local) {
                memcpy(m->t2_pair, data + poff, 4 * (size_t)cnt);
                memcpy(m->t2_local, data + loff, 64 * (size_t)cnt);
                m->t2_count = (int)cnt;
            } else { free(m->t2_pair); free(m->t2_local); m->t2_pair = NULL; m->t2_local = NULL; }
        }
    }
    if (!data || size < 0x80 || memcmp(data, "\x03\x00\xFF\xFF", 4) != 0) {
        snprintf(m->err, sizeof m->err, "no es un bloque de modelo (03 00 FF FF)");
        return -1;
    }
    uint32_t nn = 0, noff = 0;
    memcpy(&nn, data + 0x38, 4);
    memcpy(&noff, data + 0x3C, 4);
    if (nn > 64 || (nn && (size_t)noff + 4 * (size_t)nn > size)) {
        snprintf(m->err, sizeof m->err, "tabla de nodos invalida (%u en 0x%X)", nn, noff);
        return -1;
    }
    for (uint32_t i = 0; i < nn; i++) {
        uint32_t id = 0;
        memcpy(&id, data + noff + 4 * i, 4);
        m->nodes[i] = (int)id;
    }
    m->nnodes = (int)nn;

    /* Trozos: +0x24 apunta al primero; cada trozo empieza por su tamano. */
    uint32_t c = 0;
    memcpy(&c, data + 0x24, 4);
    int cap = 16;
    m->chunks = calloc((size_t)cap, sizeof *m->chunks);
    if (!m->chunks) { snprintf(m->err, sizeof m->err, "sin memoria"); return -1; }
    while ((size_t)c + 0xB0 < size) {
        uint32_t s = 0;
        memcpy(&s, data + c, 4);
        if (!s || (size_t)c + s > size) break;
        if (m->nchunks == cap) {
            cap *= 2;
            pes6_vif_chunk *p = realloc(m->chunks, (size_t)cap * sizeof *p);
            if (!p) { snprintf(m->err, sizeof m->err, "sin memoria"); return -1; }
            m->chunks = p;
        }
        pes6_vif_chunk *ch = &m->chunks[m->nchunks];
        memset(ch, 0, sizeof *ch);
        if (parse_chunk(data, c, s, m->nodes, m->nnodes, ch, m->err) != 0) {
            char why[128];
            snprintf(why, sizeof why, "%s", m->err[0] ? m->err : "trozo ilegible");
            pes6_vif_free(m);
            snprintf(m->err, sizeof m->err, "trozo en 0x%X: %s", c, why);
            return -1;
        }
        m->nchunks++;
        c += s;
    }
    if (m->nchunks == 0) {
        snprintf(m->err, sizeof m->err, "sin trozos");
        return -1;
    }
    return 0;
}

int pes6_vif_load_entry(const uint8_t *data, size_t size, int block, pes6_vif_model *m) {
    memset(m, 0, sizeof *m);
    memset(m, 0, sizeof *m);
    if (!data || size < 8) {
        snprintf(m->err, sizeof m->err, "entrada demasiado corta");
        return -1;
    }
    const uint8_t *buf = data;
    size_t n = size;
    unsigned char *tmp = NULL;
    if (memcmp(data, "\x03\x00\xFF\xFF", 4) != 0) {
        /* Envuelta del AFS: 00 00 01|00, tamano comprimido en +4, original en +8. */
        if (size > 0x20 && data[0] == 0 && data[2] == 1 && data[3] == 0) {
            uint32_t comp = 0, orig = 0;
            memcpy(&comp, data + 4, 4);
            memcpy(&orig, data + 8, 4);
            if (comp && orig && (size_t)0x20 + comp <= size && orig <= (8u << 20)) {
                tmp = malloc(orig);
                uLongf out = orig;
                if (tmp && uncompress(tmp, &out, data + 0x20, comp) == Z_OK && out == orig) {
                    buf = tmp;
                    n = orig;
                } else {
                    free(tmp);
                    tmp = NULL;
                }
            }
        }
        /* Contenedor de bloques: {n, 8, offsets[n]} (los cuerpos llevan 5). */
        uint32_t nb = 0, eight = 0;
        if (n >= 8) { memcpy(&nb, buf, 4); memcpy(&eight, buf + 4, 4); }
        if (eight == 8 && nb > 0 && nb <= 4096 && 8 + (size_t)4 * nb <= n) {
            if (block < 0 || (uint32_t)block >= nb) {
                snprintf(m->err, sizeof m->err, "bloque %d de %u", block, nb);
                free(tmp);
                return -1;
            }
            uint32_t off = 0, end = (uint32_t)n;
            memcpy(&off, buf + 8 + 4 * (size_t)block, 4);
            if ((uint32_t)block + 1 < nb) memcpy(&end, buf + 8 + 4 * (size_t)(block + 1), 4);
            if (off >= end || end > n) {
                snprintf(m->err, sizeof m->err, "bloque %d fuera (0x%X..0x%X de 0x%zX)", block, off, end, n);
                free(tmp);
                return -1;
            }
            int rc = pes6_vif_load(buf + off, (size_t)(end - off), m);
            free(tmp);
            return rc;
        }
    }
    int rc = pes6_vif_load(buf, n, m);
    free(tmp);
    return rc;
}

void pes6_vif_free(pes6_vif_model *m) {
    if (!m) return;
    for (int i = 0; i < m->nchunks; i++) {
        free(m->chunks[i].bone_list);
        free(m->chunks[i].vgroup);
        free(m->chunks[i].groups);
        free(m->chunks[i].verts);
        free(m->chunks[i].idx);
        free(m->chunks[i].runs);
        free(m->chunks[i].run_idx);
    }
    free(m->chunks);
    free(m->t2_pair);
    free(m->t2_local);
    memset(m, 0, sizeof *m);
}
