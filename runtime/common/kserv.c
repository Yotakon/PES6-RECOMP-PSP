/* PES6PORT -- Kitserver-style mods (docs/45): a player's own face and hair from faces/map.txt and
 * hair/map.txt of the root folder. The way the pes6-kitserver plugin does it:
 *   - the site hook player_face_store (pes6_sites.h) runs where the game copies a player's record to its
 *     match structure and gives the player a face type 2 (normal) with a FaceID / hair id whose AFS entry
 *     index falls in a VIRTUAL entry (>= 12288, past the real ones);
 *   - the game's in-memory table of 0_text.afs is replaced by a copy with those entries, each pointing at
 *     a fake sector; opening that sector serves the player's .bin (psp_io_disc_virtual);
 *   - the tables by hair id / face id answer for the virtual ids. */
#include "kserv.h"
#include "faces.h"
#include "pes6_game.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PES6_SITE(name, prog, addr, what) void (*psp_site_##name)(void);
#include "pes6_sites.h"
#undef PES6_SITE
#define PES6_HOOK(name, prog, addr, what) extern void (*psp_hook_##name)(void); void psp_orig_##name(void);
#include "pes6_hooks.h"
#undef PES6_HOOK

#define PLAYER_SLOTS   0x08A30158u      /* 840 B a player, 32 a team */
#define SLOT_STRIDE    0x348u
#define SLOT_ID_OFFSET 0x46u
#define PLAYER_IDS     0x08A2AA98u      /* u16 [team*32 + position] */
#define TOC_PTR_TABLE  0x089F5E28u      /* pointers to each AFS's table */
#define TOC_REAL       12032            /* 0x17800 / 8 */
#define VIRT_FIRST     12288
#define MAX_VFILES     1024
#define VLBN_BASE      0x00A00000u
#define VSLOT_SECT     0x400u           /* 2 MB a virtual file */
#define PROBE_ENTRY    2058
#define HAIR_BASE      3537
#define CALL_HAIR_TRANSP 0x08842080u
#define CALL_FACE_ATTR_A 0x089363BCu
#define CALL_FACE_ATTR_B 0x089599FCu
static const uint16_t face_base[4] = { 2535, 2897, 2464, 2417 };

typedef struct { int id; char path[700]; int transp; } mapent;
typedef struct { mapent *e; int n; } mapt;

static struct {
    char root[600];
    mapt face, hair;
    int toc_state;                   /* 0 not tried, 1 installed, -1 failed */
    uint32_t vtoc;                   /* guest address of the extended table */
    int absolute;
    int64_t afs_lbn;
    struct { char path[700]; int transp; } vf[MAX_VFILES];
    int nvf;
    int log;
} K;

static int map_load(mapt *m, const char *file) {
    char path[700];
    snprintf(path, sizeof path, "%s/%s", K.root, file);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char dir[700], line[1024];
    snprintf(dir, sizeof dir, "%s/%.*s", K.root, (int)(strrchr(file, '/') - file), file);
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p < '0' || *p > '9') continue;
        int id = (int)strtol(p, &p, 10);
        while (*p == ' ' || *p == '\t') p++;
        if (*p != ',') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        char *a = p, *b;
        if (*p == '"') { a = ++p; b = strchr(p, '"'); if (!b) continue; p = b + 1; }
        else { b = strpbrk(p, ",\r\n"); if (!b) b = p + strlen(p); p = b; }
        *b = 0;
        for (char *c = a; c < b; c++) if (*c == '\\') *c = '/';   /* rutas de Kitserver (Windows) */
        /* Only the game's own entries (.bin): .mesh/.png/.pam are the other readers' (docs/45);
         * a .mesh served as the game's face entry was the indirect call to 0x00000000. */
        {
            const char *e = a + strlen(a);
            while (e > a && e[-1] != '.') e--;
            if (!strcasecmp(e, "mesh") || !strcasecmp(e, "png") || !strcasecmp(e, "pam")) continue;
        }
        int transp = 255;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p >= '0' && *p <= '9') transp = atoi(p) > 255 ? 255 : atoi(p);
        int dup = 0;
        for (int i = 0; i < m->n; i++) if (m->e[i].id == id) { dup = 1; break; }   /* the first line of a player wins */
        if (dup || id <= 0) continue;
        mapent *g = (mapent *)realloc(m->e, (size_t)(m->n + 1) * sizeof *g);
        if (!g) break;
        m->e = g;
        m->e[m->n].id = id;
        m->e[m->n].transp = transp;
        snprintf(m->e[m->n].path, sizeof m->e[m->n].path, "%s/%s", dir, a);
        m->n++;
    }
    fclose(f);
    return m->n;
}

static const mapent *map_find(const mapt *m, int id) {
    for (int i = 0; i < m->n; i++) if (m->e[i].id == id) return &m->e[i];
    return NULL;
}

/* The game's table of 0_text.afs, replaced by a copy with room for the virtual entries. */
static int toc_install(void) {
    if (K.toc_state) return K.toc_state > 0;
    K.afs_lbn = psp_io_disc_lbn("PSP_GAME/USRDIR/0_text.afs");
    uint8_t probe[8];
    if (K.afs_lbn < 0 || psp_io_disc_read("PSP_GAME/USRDIR/0_text.afs", 8 * (int64_t)PROBE_ENTRY, probe, 8) != 0) return 0;
    const uint32_t ps = probe[0] | probe[1] << 8 | probe[2] << 16 | (uint32_t)probe[3] << 24;
    const uint32_t pc = probe[4] | probe[5] << 8 | probe[6] << 16 | (uint32_t)probe[7] << 24;
    for (int i = 0; i < 8; i++) {
        const uint32_t p = psp_read32(TOC_PTR_TABLE + 4u * (uint32_t)i);
        if (p < 0x08800000u || p >= 0x0A000000u) continue;
        if (psp_read32(p + PROBE_ENTRY * 8 + 4) != pc) continue;
        const uint32_t s = psp_read32(p + PROBE_ENTRY * 8);
        if (s == ps) K.absolute = 0;
        else if (s == ps + (uint32_t)K.afs_lbn) K.absolute = 1;
        else continue;
        const uint32_t bytes = (uint32_t)(VIRT_FIRST + MAX_VFILES) * 8;
        const uint32_t nt = psp_sysmem_alloc(bytes, 1);
        if (!nt) { fprintf(stderr, "[kserv] no memory for the extended table\n"); K.toc_state = -1; return 0; }
        for (uint32_t o = 0; o < (uint32_t)TOC_REAL * 8; o += 4) psp_write32(nt + o, psp_read32(p + o));
        for (uint32_t o = (uint32_t)TOC_REAL * 8; o < bytes; o += 4) psp_write32(nt + o, 0);
        psp_write32(TOC_PTR_TABLE + 4u * (uint32_t)i, nt);
        K.vtoc = nt;
        K.toc_state = 1;
        fprintf(stderr, "[kserv] 0_text.afs table replaced (pointer %d, %s sectors)\n", i, K.absolute ? "absolute" : "relative");
        return 1;
    }
    static int said;                                    /* not loaded yet: asked again later */
    if (!said++) fprintf(stderr, "[kserv] the table of 0_text.afs was not found\n");
    return 0;
}

/* Points member `entry` of 0_text.afs, in the game's table in memory, at virtual sector `lbn` (`len`
 * bytes); len 0 puts the game's own back (docs/45, stadiums). Returns 1 on success. */
int pes6_kserv_toc_point(int entry, uint32_t lbn, uint32_t len) {
    static struct { int entry; uint32_t start, sectors; } own[64];                                 /* 48 of the balls, 2 of the stadiums */
    static int n;
    if (entry < 0 || entry >= TOC_REAL || !toc_install()) return 0;
    const uint32_t at = K.vtoc + (uint32_t)entry * 8;
    int i = 0;
    while (i < n && own[i].entry != entry) i++;
    if (i == n) {
        if (n >= 64) return 0;
        own[n].entry = entry;
        own[n].start = psp_read32(at);
        own[n++].sectors = psp_read32(at + 4);
    }
    psp_write32(at, !len ? own[i].start : K.absolute ? lbn : lbn - (uint32_t)K.afs_lbn);
    psp_write32(at + 4, !len ? own[i].sectors : (len + 2047u) / 2048u);
    return 1;
}

/* The virtual entry of a player's .bin, or -1. */
static int vfile_of(const char *path, int transp) {
    for (int k = 0; k < K.nvf; k++) if (!strcmp(K.vf[k].path, path)) return k;
    if (K.nvf >= MAX_VFILES || !toc_install()) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > (long)VSLOT_SECT * 2048) { fclose(f); return -1; }
    uint8_t *d = (uint8_t *)malloc((size_t)len);
    int ok = d && fread(d, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    const int k = K.nvf;
    const uint32_t lbn = VLBN_BASE + (uint32_t)k * VSLOT_SECT;
    if (ok) ok = psp_io_disc_virtual(lbn, d, (uint32_t)len) == 0;
    free(d);
    if (!ok) return -1;
    snprintf(K.vf[k].path, sizeof K.vf[k].path, "%s", path);
    K.vf[k].transp = transp;
    K.nvf++;
    psp_write32(K.vtoc + (uint32_t)(VIRT_FIRST + k) * 8, K.absolute ? lbn : lbn - (uint32_t)K.afs_lbn);
    psp_write32(K.vtoc + (uint32_t)(VIRT_FIRST + k) * 8 + 4, ((uint32_t)len + 2047u) / 2048u);
    return k;
}

#define KSERV_IDS 8192
static uint16_t g_hair_of[KSERV_IDS];   /* el id de pelo del juego de cada jugador, + 1 */

/* just before "sb a1,0x33(s0)": a0 = the source record (+0x11 slot, +0x12 team), s0 = destination, a1 = face type */
static void kserv_face_store(void) {
    const uint32_t a0 = psp_cpu.r[4], dest = psp_cpu.r[16];
    if (a0 < 0x08800000u || a0 >= 0x0A000000u || dest < 0x08800000u || dest >= 0x0A000000u) return;
    const uint32_t idx = (uint32_t)psp_read8(a0 + 0x12) * 32u + psp_read8(a0 + 0x11);
    if (idx >= 64u) return;
    const uint32_t src = PLAYER_SLOTS + idx * SLOT_STRIDE;
    int id = psp_read16(src + SLOT_ID_OFFSET);
    if (!id) id = psp_read16(PLAYER_IDS + idx * 2u);
    if (id <= 0) return;
    uint32_t faceset = psp_cpu.r[5] & 3u;
    const uint32_t skin = psp_read8(dest + 0x31) & 3u;
    const mapent *fe = K.face.n ? map_find(&K.face, id) : NULL;
    int k;
    if (fe && (k = vfile_of(fe->path, 255)) >= 0) {
        psp_write16(dest + 0x40, (uint16_t)(VIRT_FIRST + k - face_base[skin]));
        faceset = 2;
        psp_cpu.r[5] = faceset;
        if (K.log) fprintf(stderr, "[kserv] player %d: face %s\n", id, fe->path);
    }
    const mapent *he = K.hair.n ? map_find(&K.hair, id) : NULL;
    if (he && faceset != 1 && (k = vfile_of(he->path, he->transp)) >= 0) {
        psp_write16(dest + 0x34, (uint16_t)(VIRT_FIRST + k - HAIR_BASE));
        if (K.log) fprintf(stderr, "[kserv] player %d: hair %s\n", id, he->path);
    }
    /* Con pelo propio el juego ni siquiera carga el suyo: se le pone el peinado 0 (calvo, solo el
     * cuero cabelludo, que faces.c tambien oculta). */
    if (pes6_faces_own_hair(id)) {
        fprintf(stderr, "[kserv] jugador %d: peinado %u del juego quitado\n", id, psp_read16(dest + 0x34));
        psp_write16(dest + 0x34, 0);
    }
    if (id < KSERV_IDS) g_hair_of[id] = (uint16_t)(psp_read16(dest + 0x34) + 1u);
}

int pes6_kserv_hair(int id) { return id > 0 && id < KSERV_IDS ? (int)g_hair_of[id] - 1 : -1; }

/* the transparency of a custom hair: the map's third field */
static void kserv_hair_transp(void) {
    const uint32_t ra = psp_cpu.r[31], a0 = psp_cpu.r[4];
    psp_orig_hair_transp();
    if (ra != CALL_HAIR_TRANSP + 8 || K.toc_state <= 0) return;
    if (a0 < 0x08800000u || a0 >= 0x0A000000u || psp_read8(a0 + 0x33) == 1) return;
    const uint32_t hid = psp_read16(a0 + 0x34);
    const uint32_t min = (uint32_t)VIRT_FIRST - HAIR_BASE;
    if (hid >= min && hid - min < (uint32_t)K.nvf) psp_cpu.r[2] = (uint32_t)K.vf[hid - min].transp;
}

/* a custom face is of type 0 */
static void kserv_face_attr(void) {
    const uint32_t ra = psp_cpu.r[31], a0 = psp_cpu.r[4];
    psp_orig_face_attr();
    if ((ra != CALL_FACE_ATTR_A + 8 && ra != CALL_FACE_ATTR_B + 8) || K.toc_state <= 0) return;
    if (a0 < 0x08800000u || a0 >= 0x0A000000u || psp_read8(a0 + 0x33) != 2) return;
    if (psp_read16(a0 + 0x40) >= (uint32_t)VIRT_FIRST - 2535u - 400u) psp_cpu.r[2] = 0;
}

void pes6_kserv_init(const char *root) {
    memset(&K, 0, sizeof K);
    snprintf(K.root, sizeof K.root, "%s", root ? root : ".");
    const char *lg = getenv("PES6_KSERV_LOG");
    K.log = lg && *lg == '1';
    const int nf = map_load(&K.face, "faces/map.txt"), nh = map_load(&K.hair, "hair/map.txt");
    if (nf || nh) fprintf(stderr, "[kserv] faces/map.txt: %d players, hair/map.txt: %d players\n", nf, nh);
    psp_site_player_face_store = kserv_face_store;
    psp_hook_hair_transp = kserv_hair_transp;
    psp_hook_face_attr = kserv_face_attr;
}
