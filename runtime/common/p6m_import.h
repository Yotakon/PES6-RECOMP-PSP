/* PES6PORT — capa modular de importadores a p6m_model (formato canonico).
 *
 * Todos los importadores traducen a la misma estructura p6m_model antes de
 * escribir P6M (docs/P6M_FORMAT.md). Versiones de PES y modelos propios:
 *   p6m   formato unico P6M (lector canonico)
 *   p6m1  P6M1 .mesh (+ .morf P6MF opcional), migracion caras/pelo/balones
 *   p6m2  P6M2 suelto o de P6PAK (migracion; p6pak embebe sus P6TX)
 *   p6pak P6PAK con una malla P6M2 y sus texturas P6TX (migracion)
 *   obj   Wavefront OBJ + MTL/PNG opcional
 *   gltf  glTF 2.0 (.gltf/.glb)
 *   fbx   reservado (pendiente; error claro)
 */
#ifndef PES6_P6M_IMPORT_H
#define PES6_P6M_IMPORT_H

#include "p6m.h"

#include <stddef.h>
#include <stdint.h>

typedef enum {
    P6M_FMT_AUTO = 0,
    P6M_FMT_P6M,
    P6M_FMT_P6M1,
    P6M_FMT_P6M2,
    P6M_FMT_P6PAK,
    P6M_FMT_OBJ,
    P6M_FMT_GLTF,
    P6M_FMT_GLB,
    P6M_FMT_FBX
} p6m_format;

typedef struct {
    p6m_format fmt;
    const char *name;   /* "p6m", "p6m1", "p6m2", "obj", "gltf", "glb", "fbx" */
} p6m_importer_desc;

/* Lista de importadores disponibles (terminada en fmt AUTO/name NULL). */
const p6m_importer_desc *p6m_importers(void);

/* Detecta formato por firma binaria y extension del nombre. */
p6m_format p6m_format_detect(const char *path, const uint8_t *data, size_t len);
const char *p6m_format_name(p6m_format fmt);
p6m_format p6m_format_by_name(const char *name);

/* Importa forzando formato (P6M_FMT_AUTO = detectar) al modelo canonico. */
int p6m_import_file_as(const char *format, const char *path, p6m_model *m,
                       char *err, size_t errlen);
/* Igual, pero para P6PAK permite elegir la entrada de malla por id. has_entry=0 usa la
 * unica malla del pack (error claro si hay varias o ninguna). */
int p6m_import_file_entry(const char *format, const char *path, uint32_t entry_id, int has_entry,
                          p6m_model *m, char *err, size_t errlen);
/* Igual desde memoria (P6M nativo o P6M1 por firma; hint_path puede ser NULL). */
int p6m_import_mem(const uint8_t *data, size_t len, const char *hint_path, p6m_model *m,
                   char *err, size_t errlen);

#endif
