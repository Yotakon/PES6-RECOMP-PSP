/* PES6PORT — lector mínimo de P6M suelto o entrada P6M de un P6PAK v1 (docs/56, docs/P6M_FORMAT.md).
 * No depende del GE; reutiliza el lector canónico runtime/common/p6m.c. */
#include "asset.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static int fail(char *err, size_t errlen, const char *fmt, ...) {
    if (err && errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int render_asset_load_p6m(const char *path, long entry_id, p6m_model *m, char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (!f) return fail(err, errlen, "no puedo abrir %s", path);
    uint8_t head[16];
    if (fread(head, 1, 4, f) != 4) { fclose(f); return fail(err, errlen, "%s: archivo corto", path); }

    if (!memcmp(head, "P6M ", 4)) {
        fclose(f);
        return p6m_file_load(path, m, err, errlen);
    }
    if (memcmp(head, "P6PK", 4)) {
        fclose(f);
        return fail(err, errlen, "%s: no es P6M ni P6PAK", path);
    }
    if (fread(head + 4, 1, 12, f) != 12) { fclose(f); return fail(err, errlen, "%s: cabecera P6PAK corta", path); }
    const uint32_t ver = rd32(head + 4), n = rd32(head + 8);
    if (ver != 1) { fclose(f); return fail(err, errlen, "%s: P6PAK version %u", path, ver); }
    if (n > 4096u) { fclose(f); return fail(err, errlen, "%s: indice P6PAK enorme (%u)", path, n); }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return fail(err, errlen, "%s: seek", path); }
    const long flen = ftell(f);
    if (flen < 16 || (unsigned long)flen < 16ul + (unsigned long)n * 32ul) {
        fclose(f);
        return fail(err, errlen, "%s: indice P6PAK fuera del archivo", path);
    }
    uint8_t *idx = n ? (uint8_t *)malloc((size_t)n * 32u) : NULL;
    if (n && !idx) { fclose(f); return fail(err, errlen, "sin memoria"); }
    if (fseek(f, 16, SEEK_SET) != 0 || (n && fread(idx, 1, (size_t)n * 32u, f) != (size_t)n * 32u)) {
        free(idx);
        fclose(f);
        return fail(err, errlen, "%s: no puedo leer el indice P6PAK", path);
    }

    long found = -1;
    uint32_t off = 0, size = 0, flags = 0, crc = 0, reserved = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = idx + (size_t)i * 32u;
        const uint32_t id = rd32(e), type = rd32(e + 4), fl = rd32(e + 8);
        const uint32_t o = rd32(e + 12), sz = rd32(e + 16), c = rd32(e + 20);
        const uint32_t v = rd32(e + 24), res = rd32(e + 28);
        if (type != 2u || (id >> 24) != 2u) continue;       /* P6PAK type=2 MESH con payload P6M */
        if (entry_id >= 0 && (long)id != entry_id) continue;
        if (v != 1u || o < 16u + n * 32u || (uint64_t)o + sz > (uint64_t)flen || sz < 4u) continue;
        found = (long)i;
        off = o; size = sz; flags = fl; crc = c; reserved = res;
        break;
    }
    free(idx);
    if (found < 0) {
        fclose(f);
        return fail(err, errlen, "%s: no hay entrada P6PAK MESH%s", path,
                    entry_id >= 0 ? " con esa id" : "");
    }

    uint8_t *raw = (uint8_t *)malloc(size);
    if (!raw) { fclose(f); return fail(err, errlen, "sin memoria"); }
    if (fseek(f, (long)off, SEEK_SET) != 0 || fread(raw, 1, size, f) != size) {
        free(raw);
        fclose(f);
        return fail(err, errlen, "%s: no puedo leer la entrada P6PAK", path);
    }
    fclose(f);
    if (crc && (uint32_t)crc32(0L, raw, (uInt)size) != crc) {
        free(raw);
        return fail(err, errlen, "%s: CRC P6PAK malo", path);
    }

    int rc;
    if (flags & 1u) {
        if (!reserved || reserved > (1u << 30)) {
            free(raw);
            return fail(err, errlen, "%s: entrada P6PAK zlib sin tamano", path);
        }
        uint8_t *dec = (uint8_t *)malloc(reserved);
        uLongf dlen = (uLongf)reserved;
        if (!dec || uncompress(dec, &dlen, raw, (uLong)size) != Z_OK) {
            free(dec);
            free(raw);
            return fail(err, errlen, "%s: zlib P6PAK malo", path);
        }
        free(raw);
        rc = p6m_model_load(dec, (size_t)dlen, m, err, errlen);
        free(dec);
    } else {
        rc = p6m_model_load(raw, size, m, err, errlen);
        free(raw);
    }
    return rc;
}
