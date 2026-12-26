/* PES6PORT -- importador nativo de GDB/boots a assets/boots.p6pak (ver boots_import.h). */
#include "boots_import.h"

#include "playerlist.h"
#include "png.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#define TYPE_BOOT_TEX 13u
#define TYPE_BOOT_MAP 14u

typedef struct { int player; int file; } rule;
typedef struct { char rel[512]; uint32_t bid; uint8_t *png; size_t pnglen; } filesrc;
typedef struct { uint32_t id, off, size, crc; uint8_t *payload; size_t len; int owned; } pakent;

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
    return s;
}

static int mkdirs(const char *path) {
    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s", path);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = 0;
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) { *p = '/'; return 0; }
        *p = '/';
    }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST;
}

static int mkdir_parent(const char *file) {
    char dir[1400];
    snprintf(dir, sizeof dir, "%s", file);
    char *s = strrchr(dir, '/');
    if (!s) return 1;
    *s = 0;
    return mkdirs(dir);
}

static int file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

/* Compone el PNG de origen a 256x128 (3 paneles iguales), igual que tools/boots_pack.py y
 * el antiguo boots.c. Devuelve 1 bien, 0 si la imagen no sirve. */
static int compose(const uint32_t *src, int w, int h, uint32_t **out) {
    if (!src || h < 64 || w < h * 170 / 256) return 0;
    int k = h / 128;
    if (k < 1) k = 1;
    if (k > 4) k = 4;
    const int pw = 85 * k;
    const int sw = (h * 170 + 128) / 256;
    const int cw = 256 * k, ch = 128 * k;
    uint32_t *px = malloc((size_t)256 * 128 * sizeof *px);
    if (!px) return 0;
    for (int y = 0; y < 128; y++) {
        const int cy = (2 * y + 1) * ch / (2 * 128);
        const int sy = (2 * cy + 1) * h / (2 * ch);
        for (int x = 0; x < 256; x++) {
            const int cx = (2 * x + 1) * cw / (2 * 256);
            const int u = cx < 3 * pw ? cx % pw : pw - 1;
            const int sx = (2 * u + 1) * sw / (2 * pw);
            px[(size_t)y * 256 + (size_t)x] = src[(size_t)sy * (size_t)w + (size_t)sx];
        }
    }
    *out = px;
    return 1;
}

static int all_digits(const char *s) {
    if (!*s) return 0;
    for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

/* Devuelve 1 si e1 es el mismo jugador que ya hay en rules[0..n). */
static int has_player(const rule *r, int n, int player) {
    for (int i = 0; i < n; i++) if (r[i].player == player) return 1;
    return 0;
}

static int file_of(filesrc **fs, int *nf, int *cap, const char *rel) {
    for (int i = 0; i < *nf; i++) if (!strcmp((*fs)[i].rel, rel)) return i;
    if (*nf == *cap) {
        int nc = *cap ? *cap * 2 : 16;
        filesrc *q = realloc(*fs, (size_t)nc * sizeof *q);
        if (!q) return -1;
        *fs = q; *cap = nc;
    }
    filesrc *f = &(*fs)[*nf];
    memset(f, 0, sizeof *f);
    snprintf(f->rel, sizeof f->rel, "%s", rel);
    return (*nf)++;
}

int pes6_boots_import_folder(const char *gdb_dir, const char *out_pak,
                             int *textures, int *players, int *skipped,
                             char *msg, size_t msglen) {
    if (textures) *textures = 0;
    if (players) *players = 0;
    if (skipped) *skipped = 0;
    if (msg && msglen) msg[0] = 0;
    if (!gdb_dir || !*gdb_dir || !out_pak || !*out_pak) {
        snprintf(msg, msglen, "%s", "Elige la carpeta GDB/boots y la salida.");
        return -1;
    }

    char base[1200], map[1400];
    snprintf(base, sizeof base, "%s", gdb_dir);
    size_t bl = strlen(base);
    while (bl > 1 && base[bl - 1] == '/') base[--bl] = 0;
    snprintf(map, sizeof map, "%s/map.txt", base);
    if (!file_exists(map)) {
        snprintf(map, sizeof map, "%s/boots/map.txt", base);
        if (file_exists(map)) snprintf(base, sizeof base, "%s/boots", gdb_dir);
        else {
            snprintf(msg, msglen, "%s", "No hay map.txt en la carpeta (elige GDB/boots).");
            return -1;
        }
    }
    FILE *f = fopen(map, "r");
    if (!f) {
        snprintf(msg, msglen, "%s", "No se pudo leer map.txt.");
        return -1;
    }
    rule *rules = NULL;
    int nrules = 0, crules = 0;
    filesrc *fs = NULL;
    int nfs = 0, cfs = 0;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
        p = trim(p);
        if (!*p || *p == '#' || *p == ';') continue;
        char *comma = strchr(p, ',');
        if (!comma) continue;
        *comma = 0;
        char *first = trim(p);
        char *second = trim(comma + 1);
        if (*second == '"') {
            second++;
            char *q = strchr(second, '"');
            if (q) *q = 0;
        } else {
            char *q = strchr(second, ',');
            if (q) *q = 0;
            second = trim(second);
        }
        if (!*first || !*second) continue;
        int pid = -1;
        if (all_digits(first)) {
            char *end = NULL;
            const long v = strtol(first, &end, 10);
            if (end && *end == 0 && v > 0 && v < 8192) pid = (int)v;
        } else {
            const int v = pes6_playerlist_field(first, NULL);
            if (v > 0 && v < 8192) pid = v;
        }
        if (pid < 0) continue;
        char rel[512];
        size_t k = 0;
        for (const char *q = second; *q && k + 1 < sizeof rel; q++) rel[k++] = *q == '\\' ? '/' : *q;
        rel[k] = 0;
        if (strstr(rel, "..") || rel[0] == '/') continue;
        if (has_player(rules, nrules, pid)) continue;
        const int fi = file_of(&fs, &nfs, &cfs, rel);
        if (fi < 0) break;
        if (nrules == crules) {
            int nc = crules ? crules * 2 : 32;
            rule *q = realloc(rules, (size_t)nc * sizeof *q);
            if (!q) break;
            rules = q; crules = nc;
        }
        rules[nrules++] = (rule){ pid, fi };
    }
    fclose(f);
    if (!nrules) {
        free(rules); free(fs);
        snprintf(msg, msglen, "%s", "map.txt no tiene ningun jugador con botin.");
        return -1;
    }

    int nok = 0, nskip_rules = 0;
    for (int i = 0; i < nfs; i++) {
        char path[1800];
        snprintf(path, sizeof path, "%s/%s", base, fs[i].rel);
        int w = 0, h = 0;
        uint32_t *src = pes6_png_load(path, &w, &h);
        uint32_t *out = NULL;
        if (!src || !compose(src, w, h, &out)) {
            if (src) fprintf(stderr, "[boots] %s: no sirve para botin (%dx%d)\n", fs[i].rel, w, h);
            free(src);
            continue;
        }
        free(src);
        if (pes6_png_encode(out, 256, 128, &fs[i].png, &fs[i].pnglen) != 0) {
            free(out);
            continue;
        }
        free(out);
        fs[i].bid = (uint32_t)(++nok);
    }
    if (!nok) {
        free(rules); free(fs);
        snprintf(msg, msglen, "%s", "No hay PNG de botin validos en la carpeta.");
        return -1;
    }
    /* Solo cuentan como omitidos las reglas cuya textura no se pudo componer. */
    for (int i = 0; i < nrules; i++) if (!fs[rules[i].file].bid) nskip_rules++;
    const int nmap = nrules - nskip_rules;
    if (!nmap) {
        free(rules); free(fs);
        snprintf(msg, msglen, "%s", "Ningun jugador apunta a una textura valida.");
        return -1;
    }

    const int nent = nok + nmap;
    pakent *ents = calloc((size_t)nent, sizeof *ents);
    if (!ents) { free(rules); free(fs); snprintf(msg, msglen, "%s", "Sin memoria."); return -1; }
    int ne = 0;
    for (int i = 0; i < nfs; i++) {
        if (!fs[i].bid) continue;
        pakent *e = &ents[ne++];
        e->id = (TYPE_BOOT_TEX << 24) | fs[i].bid;
        e->payload = fs[i].png;
        e->len = fs[i].pnglen;
        e->owned = 0;
    }
    for (int i = 0; i < nrules; i++) {
        if (!fs[rules[i].file].bid) continue;
        pakent *e = &ents[ne++];
        e->id = (TYPE_BOOT_MAP << 24) | (uint32_t)rules[i].player;
        e->payload = malloc(4);
        if (!e->payload) { snprintf(msg, msglen, "%s", "Sin memoria."); goto fail; }
        const uint32_t bid = fs[rules[i].file].bid;
        e->payload[0] = (uint8_t)bid; e->payload[1] = (uint8_t)(bid >> 8);
        e->payload[2] = (uint8_t)(bid >> 16); e->payload[3] = (uint8_t)(bid >> 24);
        e->len = 4;
        e->owned = 1;
    }
    for (int a = 0; a < ne; a++)
        for (int b = a + 1; b < ne; b++)
            if (ents[b].id < ents[a].id) { pakent t = ents[a]; ents[a] = ents[b]; ents[b] = t; }

    uint64_t pos = 16ull + (uint64_t)ne * 32ull;
    for (int i = 0; i < ne; i++) {
        pos = (pos + 15u) & ~15ull;
        ents[i].off = (uint32_t)pos;
        if (pos > 0x7FFFFFFFull) { snprintf(msg, msglen, "%s", "El PAK resultante es demasiado grande."); goto fail; }
        uLong c = crc32(0L, Z_NULL, 0);
        c = crc32(c, ents[i].payload, (uInt)ents[i].len);
        ents[i].crc = (uint32_t)c;
        ents[i].size = (uint32_t)ents[i].len;
        pos += ents[i].len;
    }
    const size_t total = (size_t)pos;
    if (!mkdir_parent(out_pak)) { snprintf(msg, msglen, "%s", "No se pudo crear la carpeta assets."); goto fail; }
    char tmp[1500];
    snprintf(tmp, sizeof tmp, "%s.tmp", out_pak);
    FILE *o = fopen(tmp, "wb");
    if (!o) { snprintf(msg, msglen, "%s", "No se pudo crear el PAK (permisos/espacio)."); goto fail; }
    int wok = 1;
    uint8_t head[16];
    memcpy(head, "P6PK", 4);
    head[4] = 1; head[5] = head[6] = head[7] = 0;
    head[8] = (uint8_t)ne; head[9] = (uint8_t)(ne >> 8); head[10] = (uint8_t)(ne >> 16); head[11] = (uint8_t)(ne >> 24);
    head[12] = head[13] = head[14] = head[15] = 0;
    if (fwrite(head, 1, 16, o) != 16) wok = 0;
    size_t at = 16;
    for (int i = 0; i < ne && wok; i++) {
        uint8_t row[32];
        uint32_t v[8] = { ents[i].id, (ents[i].id >> 24) == TYPE_BOOT_TEX ? TYPE_BOOT_TEX : TYPE_BOOT_MAP,
                          0, ents[i].off, ents[i].size, ents[i].crc, 1, 0 };
        for (int k = 0; k < 8; k++) {
            row[4 * k] = (uint8_t)v[k]; row[4 * k + 1] = (uint8_t)(v[k] >> 8);
            row[4 * k + 2] = (uint8_t)(v[k] >> 16); row[4 * k + 3] = (uint8_t)(v[k] >> 24);
        }
        if (fwrite(row, 1, 32, o) != 32) wok = 0;
        at += 32;
    }
    const uint8_t zeros[16] = { 0 };
    for (int i = 0; i < ne && wok; i++) {
        while (at < ents[i].off) {
            size_t z = ents[i].off - at;
            if (z > sizeof zeros) z = sizeof zeros;
            if (fwrite(zeros, 1, z, o) != z) { wok = 0; break; }
            at += z;
        }
        if (wok && fwrite(ents[i].payload, 1, ents[i].len, o) != ents[i].len) wok = 0;
        at += ents[i].len;
    }
    if (wok && fwrite(zeros, 1, total - at, o) != total - at) wok = 0;
    if (fclose(o) != 0) wok = 0;
    if (!wok || rename(tmp, out_pak) != 0) {
        remove(tmp);
        snprintf(msg, msglen, "%s", "No se pudo escribir assets/boots.p6pak.");
        goto fail;
    }
    if (textures) *textures = nok;
    if (players) *players = nmap;
    if (skipped) *skipped = nskip_rules;
    fprintf(stderr, "[boots] importados %d textura(s), %d jugador(es)%s%s%s en %s\n", nok, nmap,
            nskip_rules ? ", " : "", nskip_rules ? "omitidos " : "", nskip_rules ? "" : "", out_pak);
    for (int i = 0; i < ne; i++) if (ents[i].owned) free(ents[i].payload);
    free(ents); free(rules);
    for (int i = 0; i < nfs; i++) free(fs[i].png);
    free(fs);
    return 0;
fail:
    for (int i = 0; i < ne; i++) if (ents[i].owned) free(ents[i].payload);
    free(ents); free(rules);
    for (int i = 0; i < nfs; i++) free(fs[i].png);
    free(fs);
    return -1;
}
