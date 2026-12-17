/* PES6PORT — validador, hex dump y exportador OBJ para P6M (docs/P6M_FORMAT.md). */
#ifndef PES6_P6M_VALIDATE_H
#define PES6_P6M_VALIDATE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "p6m.h"

#define P6M_MAX_ISSUES 256

enum { P6M_ISSUE_INFO = 0, P6M_ISSUE_WARN = 1, P6M_ISSUE_FAIL = 2 };

typedef struct {
    int level;                  /* P6M_ISSUE_* */
    char msg[220];
} p6m_issue;

typedef struct {
    int nissues, nwarn, nfail;
    p6m_issue issues[P6M_MAX_ISSUES];
    int has_bounds;
    float bmin[3], bmax[3];
    uint32_t idx_min, idx_max;
    uint32_t degenerate_tris;
    uint32_t skinned_verts;
    uint32_t profile, hdr_flags, inferred_flags;
} p6m_report;

/* Valida el modelo canonico contra el perfil (0 = auto, SIMPLE o FULL). */
void p6m_validate_model(const p6m_model *m, uint32_t want_profile, p6m_report *r);

/* Exportacion de prueba a Wavefront OBJ. 0 = ok, -1 = error. */
int p6m_export_obj(const p6m_model *m, const char *path, char *err, size_t errlen);

/* Hex dump formateado: offset hex + 16 bytes/fila + ASCII. */
void p6m_hexdump_stream(const uint8_t *data, size_t len, FILE *f, size_t max_bytes);
int p6m_hexdump_file(const char *path, const char *out, size_t max_bytes,
                     char *err, size_t errlen);

#endif
