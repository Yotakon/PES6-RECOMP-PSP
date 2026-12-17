/* PES6PORT — validador, hex dump y exportador OBJ para P6M (docs/P6M_FORMAT.md). */
#include "p6m_validate.h"

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static void add_issue(p6m_report *r, int level, const char *fmt, ...) {
    if (r->nissues >= P6M_MAX_ISSUES) return;
    if (level == P6M_ISSUE_FAIL) r->nfail++;
    else if (level == P6M_ISSUE_WARN) r->nwarn++;
    p6m_issue *it = &r->issues[r->nissues++];
    it->level = level;
    va_list ap; va_start(ap, fmt);
    vsnprintf(it->msg, sizeof it->msg, fmt, ap);
    va_end(ap);
}

void p6m_validate_model(const p6m_model *m, uint32_t want_profile, p6m_report *r) {
    memset(r, 0, sizeof *r);
    if (!m) { add_issue(r, P6M_ISSUE_FAIL, "modelo nulo"); return; }
    r->profile = want_profile ? want_profile : (m->profile ? m->profile : p6m_model_infer_profile(m));
    r->inferred_flags = p6m_model_infer_flags(m);
    r->hdr_flags = m->hdr_flags;

    /* GEOM */
    if (!m->nv || !m->nt) add_issue(r, P6M_ISSUE_FAIL, "GEOM: sin geometria (nv=%u nt=%u)", m->nv, m->nt);
    if (m->nsec == 0) add_issue(r, P6M_ISSUE_FAIL, "GEOM: sin secciones");
    if (m->nv && (!m->pos || !m->nrm || !m->uv || !m->rgba || !m->joints || !m->weights))
        add_issue(r, P6M_ISSUE_FAIL, "GEOM: arrays de vertices nulos");
    if (m->nt && !m->idx) add_issue(r, P6M_ISSUE_FAIL, "GEOM: indices nulos");
    if (m->nsec && !m->sec) add_issue(r, P6M_ISSUE_FAIL, "GEOM: secciones nulas");

    if (m->nv && m->pos) {
        r->has_bounds = 1;
        for (int k = 0; k < 3; k++) { r->bmin[k] = 1e30f; r->bmax[k] = -1e30f; }
        uint32_t bad_pos = 0, bad_nrm = 0, bad_uv = 0;
        for (uint32_t i = 0; i < m->nv; i++) {
            for (int k = 0; k < 3; k++) {
                float v = m->pos[3 * i + k];
                if (!isfinite(v)) bad_pos++;
                else { if (v < r->bmin[k]) r->bmin[k] = v; if (v > r->bmax[k]) r->bmax[k] = v; }
                if (m->nrm && !isfinite(m->nrm[3 * i + k])) bad_nrm++;
            }
            if (m->uv && (!isfinite(m->uv[2 * i]) || !isfinite(m->uv[2 * i + 1]))) bad_uv++;
        }
        if (bad_pos) add_issue(r, P6M_ISSUE_FAIL, "GEOM: posiciones no finitas (%u)", bad_pos);
        if (bad_nrm) add_issue(r, P6M_ISSUE_FAIL, "GEOM: normales no finitas (%u)", bad_nrm);
        if (bad_uv) add_issue(r, P6M_ISSUE_WARN, "GEOM: UV no finitas (%u)", bad_uv);
    }

    r->idx_min = 0xFFFFFFFFu; r->idx_max = 0;
    if (m->nt && m->idx) {
        uint32_t bad = 0;
        for (uint32_t i = 0; i < m->nt * 3; i++) {
            uint32_t v = m->idx[i];
            if (v >= m->nv) bad++;
            else { if (v < r->idx_min) r->idx_min = v; if (v > r->idx_max) r->idx_max = v; }
        }
        if (bad) add_issue(r, P6M_ISSUE_FAIL, "GEOM: %u indices fuera de rango (0..%u)", bad, m->nv ? m->nv - 1 : 0);
        if (!bad && m->pos) {
            for (uint32_t t = 0; t < m->nt; t++) {
                uint32_t a = m->idx[3 * t], b = m->idx[3 * t + 1], c = m->idx[3 * t + 2];
                if (a == b || b == c || a == c) { r->degenerate_tris++; continue; }
                const float *pa = m->pos + 3 * a, *pb = m->pos + 3 * b, *pc = m->pos + 3 * c;
                float ux = pb[0]-pa[0], uy = pb[1]-pa[1], uz = pb[2]-pa[2];
                float vx = pc[0]-pa[0], vy = pc[1]-pa[1], vz = pc[2]-pa[2];
                float cx = uy*vz - uz*vy, cy = uz*vx - ux*vz, cz = ux*vy - uy*vx;
                if (cx*cx + cy*cy + cz*cz < 1e-24f) r->degenerate_tris++;
            }
        }
        if (r->degenerate_tris) add_issue(r, P6M_ISSUE_WARN, "GEOM: %u triangulos degenerados", r->degenerate_tris);
    }

    /* Secciones */
    if (m->sec && m->nsec) {
        uint64_t covered = 0;
        for (uint32_t i = 0; i < m->nsec; i++) {
            const p6m_section *s = &m->sec[i];
            if (s->index_count % 3) add_issue(r, P6M_ISSUE_FAIL, "GEOM: seccion %u index_count %u no multiplo de 3", i, s->index_count);
            if ((uint64_t)s->first_index + s->index_count > (uint64_t)m->nt * 3)
                add_issue(r, P6M_ISSUE_FAIL, "GEOM: seccion %u indices fuera (%u+%u > %u)", i, s->first_index, s->index_count, m->nt * 3);
            if (m->nmats && s->mat >= m->nmats)
                add_issue(r, P6M_ISSUE_FAIL, "GEOM: seccion %u material %u fuera (nmats=%u)", i, s->mat, m->nmats);
            else if (!m->nmats && s->mat)
                add_issue(r, P6M_ISSUE_WARN, "GEOM: seccion %u material %u sin bloque MATL", i, s->mat);
            covered += s->index_count;
        }
        if (m->nsec > 1) add_issue(r, P6M_ISSUE_INFO, "GEOM: %u secciones (multi-parte)", m->nsec);
        if (covered != (uint64_t)m->nt * 3)
            add_issue(r, P6M_ISSUE_WARN, "GEOM: secciones cubren %llu de %llu indices",
                      (unsigned long long)covered, (unsigned long long)m->nt * 3);
    }

    /* Pesos / huesos */
    if (m->weights && m->joints) {
        uint32_t badsum = 0, badjoint = 0;
        for (uint32_t i = 0; i < m->nv; i++) {
            const uint8_t *w = m->weights + 4ull * i;
            uint32_t sum = (uint32_t)w[0] + w[1] + w[2] + w[3];
            if (sum == 0) continue;
            r->skinned_verts++;
            if (sum != 128) badsum++;
            for (int k = 0; k < 4; k++)
                if (w[k] && m->joints[4ull * i + k] >= m->nbones) badjoint++;
        }
        if (badsum) add_issue(r, P6M_ISSUE_FAIL, "SKIN: %u vertices con peso != 128", badsum);
        if (badjoint) add_issue(r, P6M_ISSUE_FAIL, "SKIN: %u pesos con hueso fuera de rango", badjoint);
        if (r->skinned_verts && !m->nbones)
            add_issue(r, P6M_ISSUE_FAIL, "SKIN: %u vertices con pesos sin huesos", r->skinned_verts);
    }

    /* Materiales y texturas */
    if (m->mats) {
        for (uint32_t i = 0; i < m->nmats; i++) {
            const p6m_mat *x = &m->mats[i];
            if (x->tex < -1 || x->tex >= (int)m->ntex)
                add_issue(r, P6M_ISSUE_FAIL, "MATL: material %u textura %d fuera (ntex=%u)", i, x->tex, m->ntex);
            for (int k = 0; k < 2; k++)
                if (!isfinite(x->uv_scale[k]) || !isfinite(x->uv_offset[k]))
                    add_issue(r, P6M_ISSUE_FAIL, "MATL: material %u uv no finita", i);
            for (int k = 0; k < 4; k++)
                if (!isfinite(x->base_color[k]))
                    add_issue(r, P6M_ISSUE_FAIL, "MATL: material %u color no finito", i);
        }
    }
    for (uint32_t i = 0; i < m->ntex; i++) {
        const p6m_tex *t = &m->tex[i];
        if (!t->data || t->w <= 0 || t->h <= 0 || t->w > 4096 || t->h > 4096)
            add_issue(r, P6M_ISSUE_FAIL, "TEX: textura %u invalida (%dx%d)", i, t->w, t->h);
        else if (t->len != (size_t)t->w * (size_t)t->h * 4)
            add_issue(r, P6M_ISSUE_WARN, "TEX: textura %u len %zu != %zu RGBA", i, t->len, (size_t)t->w * t->h * 4);
        if (t->w > 0 && t->h > 0 && (t->w & (t->w - 1) || t->h & (t->h - 1)))
            add_issue(r, P6M_ISSUE_INFO, "TEX: textura %u no es potencia de 2 (%dx%d)", i, t->w, t->h);
    }

    /* Morphs / blendshapes: cada canal referencia la malla base por vidx */
    if (m->nmorph && !m->morph) add_issue(r, P6M_ISSUE_FAIL, "MORPH: lista de canales nula");
    for (uint32_t i = 0; m->morph && i < m->nmorph; i++) {
        const p6m_morph_chan *c = &m->morph[i];
        if (!c->name[0]) add_issue(r, P6M_ISSUE_WARN, "MORPH: canal %u sin nombre", i);
        if (c->flags & ~(uint32_t)(P6M_MORPH_POS | P6M_MORPH_NRM | P6M_MORPH_UV))
            add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u flags 0x%x desconocidos", i, c->flags);
        if (!isfinite(c->weight) || c->weight < 0.0f || c->weight > 1.0f)
            add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u peso inicial %g fuera de 0..1", i, c->weight);
        if (c->count > m->nv)
            add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u count %u > nv %u", i, c->count, m->nv);
        if (c->count && !c->vidx) add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u vidx nulo", i);
        if (c->count && !c->dv) add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u dv nulo", i);
        if ((c->flags & P6M_MORPH_NRM) && c->count && !c->dnv)
            add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u flag NRM sin dnv", i);
        if ((c->flags & P6M_MORPH_UV) && c->count && !c->duv)
            add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u flag UV sin duv", i);
        if (!c->vidx) continue;
        for (uint32_t k = 0; k < c->count; k++) {
            if (c->vidx[k] >= m->nv) {
                add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u indice %u fuera (nv=%u)", i, c->vidx[k], m->nv);
                break;
            }
            for (uint32_t q = 0; q < k; q++)
                if (c->vidx[q] == c->vidx[k]) {
                    add_issue(r, P6M_ISSUE_WARN, "MORPH: canal %u indice %u duplicado", i, c->vidx[k]);
                    k = c->count; break;
                }
        }
        for (uint32_t k = 0; c->dv && k < c->count; k++) {
            if (!isfinite(c->dv[3*k]) || !isfinite(c->dv[3*k+1]) || !isfinite(c->dv[3*k+2])) {
                add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u delta pos no finito", i); break;
            }
            if (c->dnv && (!isfinite(c->dnv[3*k]) || !isfinite(c->dnv[3*k+1]) || !isfinite(c->dnv[3*k+2]))) {
                add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u delta normal no finito", i); break;
            }
            if (c->duv && (!isfinite(c->duv[2*k]) || !isfinite(c->duv[2*k+1]))) {
                add_issue(r, P6M_ISSUE_FAIL, "MORPH: canal %u delta uv no finito", i); break;
            }
        }
    }
    for (int k = 0; k < 3; k++)
        if (m->part[k] > m->nt)
            add_issue(r, P6M_ISSUE_WARN, "MORPH: part[%d]=%u > nt=%u", k, m->part[k], m->nt);

    /* Esqueleto */
    for (uint32_t i = 0; i < m->nbones; i++) {
        const p6m_bone *b = &m->bones[i];
        if (b->parent != 0xFFFFFFFFu && b->parent >= m->nbones)
            add_issue(r, P6M_ISSUE_FAIL, "SKEL: hueso %u padre %u fuera", i, b->parent);
        for (int k = 0; k < 3; k++) if (!isfinite(b->t[k]) || !isfinite(b->s[k]))
            add_issue(r, P6M_ISSUE_FAIL, "SKEL: hueso %u TRS no finito", i);
        for (int k = 0; k < 4; k++) if (!isfinite(b->r[k]))
            add_issue(r, P6M_ISSUE_FAIL, "SKEL: hueso %u rotacion no finita", i);
        for (int k = 0; k < 16; k++) if (!isfinite(b->inv_bind[k]))
            add_issue(r, P6M_ISSUE_FAIL, "SKEL: hueso %u inv_bind no finita", i);
    }
    if (m->nbones > 8) add_issue(r, P6M_ISSUE_INFO, "SKEL: %u huesos (GE usa lotes de 8)", m->nbones);

    /* Animaciones */
    for (uint32_t i = 0; i < m->nanims; i++) {
        const p6m_anim *a = &m->anims[i];
        if (!isfinite(a->duration) || a->duration < 0 || !isfinite(a->fps) || a->fps <= 0)
            add_issue(r, P6M_ISSUE_FAIL, "ANIM: clip %u duracion/fps invalidos", i);
        for (uint32_t k = 0; k < a->nch; k++) {
            const p6m_chan *c = &a->ch[k];
            if (c->bone >= m->nbones) { add_issue(r, P6M_ISSUE_FAIL, "ANIM: clip %u canal %u hueso %u fuera", i, k, c->bone); continue; }
            if (c->path > 2) add_issue(r, P6M_ISSUE_FAIL, "ANIM: clip %u canal %u path %u invalido", i, k, c->path);
            if (!c->nkeys) add_issue(r, P6M_ISSUE_WARN, "ANIM: clip %u canal %u sin claves", i, k);
            for (uint32_t j = 0; j < c->nkeys; j++) {
                if (!isfinite(c->times[j])) { add_issue(r, P6M_ISSUE_FAIL, "ANIM: clip %u tiempo no finito", i); break; }
                if (j && c->times[j] < c->times[j-1]) { add_issue(r, P6M_ISSUE_WARN, "ANIM: clip %u tiempos desordenados", i); break; }
                for (int v = 0; v < 4; v++)
                    if (!isfinite(c->vals[4*j+v])) { add_issue(r, P6M_ISSUE_FAIL, "ANIM: clip %u valor no finito", i); j = c->nkeys; break; }
            }
        }
    }

    /* Cabecera/perfil */
    if (m->hdr_flags && m->hdr_flags != r->inferred_flags)
        add_issue(r, P6M_ISSUE_WARN, "META: flags cabecera 0x%x != inferidos 0x%x", m->hdr_flags, r->inferred_flags);
    if (m->hdr_flags & ~0x7Fu)
        add_issue(r, P6M_ISSUE_FAIL, "META: flags cabecera reservados activos 0x%x", m->hdr_flags & ~0x7Fu);
    if (m->profile && m->profile != P6M_PROFILE_SIMPLE && m->profile != P6M_PROFILE_FULL)
        add_issue(r, P6M_ISSUE_FAIL, "META: perfil %u desconocido", m->profile);
    if (r->profile == P6M_PROFILE_SIMPLE) {
        if (m->nbones || r->skinned_verts) add_issue(r, P6M_ISSUE_FAIL, "PERFIL SIMPLE: no admite huesos/pesos (%u huesos, %u v skin)", m->nbones, r->skinned_verts);
        if (m->nanims) add_issue(r, P6M_ISSUE_FAIL, "PERFIL SIMPLE: no admite animaciones (%u)", m->nanims);
        if (m->nsec > 1) add_issue(r, P6M_ISSUE_FAIL, "PERFIL SIMPLE: requiere 1 seccion (hay %u)", m->nsec);
    } else if (r->profile == P6M_PROFILE_FULL) {
        if (m->nsec <= 1) add_issue(r, P6M_ISSUE_INFO, "PERFIL FULL: modelo de 1 seccion (puede usar SIMPLE)");
    } else {
        add_issue(r, P6M_ISSUE_FAIL, "PERFIL: desconocido %u", r->profile);
    }
}

int p6m_export_obj(const p6m_model *m, const char *path, char *err, size_t errlen) {
    if (!m || !path) { if (err) snprintf(err, errlen, "export obj: argumentos"); return -1; }
    FILE *f = fopen(path, "w");
    if (!f) { if (err) snprintf(err, errlen, "no puedo escribir %s", path); return -1; }
    fprintf(f, "# P6M OBJ export: %u verts, %u tris, %u secciones\n", m->nv, m->nt, m->nsec);
    fprintf(f, "o p6m\n");
    for (uint32_t i = 0; i < m->nv; i++) {
        fprintf(f, "v %.7g %.7g %.7g\n", m->pos[3*i], m->pos[3*i+1], m->pos[3*i+2]);
        fprintf(f, "vt %.7g %.7g\n", m->uv ? m->uv[2*i] : 0.0f, m->uv ? m->uv[2*i+1] : 0.0f);
        fprintf(f, "vn %.7g %.7g %.7g\n", m->nrm ? m->nrm[3*i] : 0.0f,
                m->nrm ? m->nrm[3*i+1] : 0.0f, m->nrm ? m->nrm[3*i+2] : 0.0f);
    }
    for (uint32_t t = 0; t < m->nt; t++) {
        uint32_t a = m->idx[3*t] + 1, b = m->idx[3*t+1] + 1, c = m->idx[3*t+2] + 1;
        fprintf(f, "f %u/%u/%u %u/%u/%u %u/%u/%u\n", a, a, a, b, b, b, c, c, c);
    }
    int ok = fclose(f) == 0;
    if (!ok) { if (err) snprintf(err, errlen, "error cerrando %s", path); return -1; }
    return 0;
}

void p6m_hexdump_stream(const uint8_t *data, size_t len, FILE *f, size_t max_bytes) {
    size_t lim = (max_bytes && max_bytes < len) ? max_bytes : len;
    for (size_t off = 0; off < lim; off += 16) {
        fprintf(f, "%08zx  ", off);
        for (size_t i = 0; i < 16; i++) {
            if (off + i < lim) fprintf(f, "%02x ", data[off + i]);
            else fprintf(f, "   ");
            if (i == 7) fputc(' ', f);
        }
        fputc(' ', f);
        for (size_t i = 0; i < 16 && off + i < lim; i++) {
            uint8_t c = data[off + i];
            fputc(c >= 32 && c < 127 ? c : '.', f);
        }
        fputc('\n', f);
    }
    if (lim < len) fprintf(f, "... truncado a %zu de %zu bytes\n", lim, len);
}

int p6m_hexdump_file(const char *path, const char *out, size_t max_bytes,
                     char *err, size_t errlen) {
    FILE *in = fopen(path, "rb");
    if (!in) { if (err) snprintf(err, errlen, "no puedo abrir %s", path); return -1; }
    fseek(in, 0, SEEK_END); long n = ftell(in); fseek(in, 0, SEEK_SET);
    if (n < 0) { fclose(in); if (err) snprintf(err, errlen, "tamano invalido"); return -1; }
    uint8_t *d = malloc((size_t)n ? (size_t)n : 1);
    if (!d || (n && fread(d, 1, (size_t)n, in) != (size_t)n)) {
        free(d); fclose(in); if (err) snprintf(err, errlen, "no puedo leer %s", path); return -1;
    }
    fclose(in);
    FILE *o = fopen(out, "w");
    if (!o) { free(d); if (err) snprintf(err, errlen, "no puedo escribir %s", out); return -1; }
    fprintf(o, "# hex dump %s (%ld bytes)\n", path, n);
    p6m_hexdump_stream(d, (size_t)n, o, max_bytes);
    int ok = fclose(o) == 0;
    free(d);
    if (!ok) { if (err) snprintf(err, errlen, "error cerrando %s", out); return -1; }
    return 0;
}
