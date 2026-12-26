/* PES6PORT — players' own faces (docs/28 §5).
 *
 * The PSP builds each player's face texture from his face settings in the database (32x64:
 * the front of the face; characters with the same settings share one) and draws his head with
 * it. A version can bring a face per player instead: mods/<id>/faces/<db id>.pam (made by
 * tools/pech_faces.py from a PC patch's faces), with faces/index.txt listing those ids.
 *
 * Which character is being drawn: model_render (renderer) draws one model instance into a
 * display list of its own, which the GE runs right there, and the pieces hung on its bones
 * (the head among them) right after it, the same way; its matrix argument sits in the
 * instance's render node, and every match character's object points to its node. So the hook
 * finds the character, its team sheet, its database id and where its face texels are; until
 * the next model drawn, the GE (faces_swap) draws that player's face instead when it binds
 * exactly those texels. PES6_FACES=0 leaves the game's own faces (a control, docs/28 §5). */
#include "faces.h"
#include "playerlist.h"

#include "boots.h"
#include "kserv.h"
#include "ge.h"
#include "p6mbody.h"
#include "inner.h"
#include "mesh.h"
#include "png.h"
#include "pes6_game.h"
#include "weather.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <zlib.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PES6_HOOK(name, prog, addr, what) extern void (*psp_hook_##name)(void); void psp_orig_##name(void);
#include "pes6_hooks.h"
#undef PES6_HOOK

/* A player's face, loaded when first drawn and then kept (the GL backend may still hold the
 * texels by this pointer); px NULL: not loaded yet, w < 0: unreadable. */
typedef struct { int id; int w, h; uint32_t *px; char *png; uint32_t *small; int sw, sh; } face_tex;

static struct {
    int inited, on;
    char dir[600];                     /* mods/<id>/faces */
    face_tex *faces;                   /* sorted by id */
    int nfaces;
    int current;                       /* database id of the player being drawn, or -1 */
    int boot;                          /* ... and his own boots (boots.c), or -1 */
    int nboots;
    uint32_t texels;                   /* ... and where the game's face texels for him are */
    float near;                        /* model scale (pes6_ge_model_scale) from which the game's face is drawn */
    int look_dump;                     /* PES6_LOOK_DUMP=1 (look_dump) */
    int log;                           /* PES6_FACE_LOG=1: each player seen, once; 2: every swap (with the model's
                                          screen scale); 3: a flat colour per player; 5: also
                                          one per texture size for his other textures */
    int edit;                          /* la cabeza en curso es la vista previa de Editar (escena 6) */
    int hair_id;                       /* id de pelo que el juego usa para el jugador en curso */
} F = { .current = -1, .boot = -1, .hair_id = -1 };

static int face_cmp(const void *a, const void *b) { return ((const face_tex *)a)->id - ((const face_tex *)b)->id; }

/* Escenas donde se dibujan las caras propias: partido, entrenamiento y WIRELESS; en Editar
 * (escena 6) solo la vista previa del jugador que se esta editando (F.edit). */
static int escena_cara_flags(uint32_t sc, int edit) {
    return sc == PES6_SCENE_MATCH || sc == PES6_SCENE_TRAINING || sc == PES6_SCENE_WIRELESS ||
           (sc == PES6_SCENE_EDIT && edit);
}
static int escena_cara(uint32_t sc) { return escena_cara_flags(sc, F.edit); }

/* RGBA PAM (P7, DEPTH 4, MAXVAL 255) -> 0xAABBGGRR texels. */
static uint32_t *read_pam(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char line[128];
    int depth = 0, maxval = 0;
    *w = *h = 0;
    uint32_t *px = NULL;
    if (fgets(line, sizeof line, f) && !strncmp(line, "P7", 2)) {
        while (fgets(line, sizeof line, f) && strncmp(line, "ENDHDR", 6)) {
            sscanf(line, "WIDTH %d", w); sscanf(line, "HEIGHT %d", h);
            sscanf(line, "DEPTH %d", &depth); sscanf(line, "MAXVAL %d", &maxval);
        }
        if (depth == 4 && maxval == 255 && *w > 0 && *h > 0 && *w <= 1024 && *h <= 1024 &&
            (px = malloc((size_t)*w * (size_t)*h * 4)) &&
            fread(px, 4, (size_t)*w * (size_t)*h, f) != (size_t)*w * (size_t)*h) {
            free(px);
            px = NULL;
        }
    }
    fclose(f);
    return px;
}

/* The version's faces/ (the same mods directory and version as texture replacement, ge.c). */
/* faces/map.txt: <id jugador>,"<cara>.bin": la textura de ese jugador es <cara>.png (cualquier tamano
 * mayor que el del juego). Las lineas .mesh las lee mesh.c, con su propia textura. */
static void faces_map(void) {
    char path[700], line[512];
    snprintf(path, sizeof path, "%s/map.txt", F.dir);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        int id = -1;
        char name[256];
        if (!pes6_playerlist_line(line, &id, name, sizeof name)) continue;
        for (char *c = name; *c; c++) if (*c == '\\') *c = '/';   /* rutas de Kitserver (Windows) */
        char *dot = strrchr(name, '.');
        if (id < 0 || !dot || strncmp(dot, ".bin", 4)) continue;
        *dot = 0;
        char png[700];
        snprintf(png, sizeof png, "%s/%s.png", F.dir, name);
        FILE *t = fopen(png, "rb");
        if (!t) continue;
        fclose(t);
        face_tex *n = realloc(F.faces, sizeof *n * (size_t)(F.nfaces + 1));
        if (!n) break;
        F.faces = n;
        F.faces[F.nfaces++] = (face_tex){ .id = id, .png = strdup(png) };
        fprintf(stderr, "[faces] %d -> %s (map.txt)\n", id, png);
    }
    if (f) fclose(f);
}

static void faces_load(void) {
    F.inited = 1;
    const char *off = getenv("PES6_FACES");          /* PES6_FACES=0: the game's own faces */
    if (off && *off == '0') return;
    const char *mods = getenv("PES6_MODS"), *only = getenv("PES6_MOD");
    /* the version's faces/ or, with the Original (no version), the mods root (faces/map.txt) */
    if (only && *only) snprintf(F.dir, sizeof F.dir, "%s/%s/faces", mods && *mods ? mods : "mods", only);
    else snprintf(F.dir, sizeof F.dir, "%s/faces", mods && *mods ? mods : "mods");
    if (pes6_mesh_count() == 0 && mods && *mods) {                        /* shared storage may come later */
        char root[600];
        snprintf(root, sizeof root, "%s", mods);
        const size_t rl = strlen(root);
        if (rl > 5 && !strcmp(root + rl - 5, "/mods")) root[rl - 5] = 0;
        pes6_mesh_scan_native(root);
        pes6_mesh_scan(mods);
    }
    char path[700], line[64];
    snprintf(path, sizeof path, "%s/index.txt", F.dir);      /* the database ids with a face */
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        face_tex *n = realloc(F.faces, sizeof *n * (size_t)(F.nfaces + 1));
        if (!n) break;
        F.faces = n;
        F.faces[F.nfaces++] = (face_tex){ .id = atoi(line) };
    }
    if (f) fclose(f);
    faces_map();
    qsort(F.faces, (size_t)F.nfaces, sizeof *F.faces, face_cmp);
    /* heads from the mods (the .mesh files): the player tracking is needed even without index.txt */
    char root[600];                                          /* boots/ is next to faces/ */
    snprintf(root, sizeof root, "%.*s", (int)(strlen(F.dir) - strlen("/faces")), F.dir);
    F.nboots = pes6_boots_init(root);
    F.on = F.nfaces > 0 || pes6_mesh_count() > 0 || F.nboots > 0;
    fprintf(stderr, "[faces] %d face(s), %d malla(s) from %s (nativas en assets/heads)\n",
            F.nfaces, pes6_mesh_count(), F.dir);
}

static face_tex *face_of(int id) {
    face_tex key = { .id = id };
    face_tex *t = bsearch(&key, F.faces, (size_t)F.nfaces, sizeof key, face_cmp);
    if (t && !t->px && t->w >= 0) {
        char path[700];
        snprintf(path, sizeof path, "%s/%d.pam", F.dir, id);
        t->px = t->png ? pes6_png_load(t->png, &t->w, &t->h) : read_pam(path, &t->w, &t->h);
        if (!t->px) t->w = -1;
    }
    return t && t->px ? t : NULL;
}

/* ge.c asks at every texture bind: the face texels of the player being drawn become his own
 * face (the same size as the game's, as tools/pech_faces.py makes them). */
/* La piel del cuerpo del jugador con cara convertida, llevada al color de su cara. Las 8 texturas de
 * piel del juego (una por tono; tools/pech_kits.py SKINS) se comparten entre jugadores: se entrega
 * una copia propia. neck_rgb es el color de la cara en el aro del cuello (medido al convertir).
 * Tono: ganancia por canal = neck_rgb / mediana de la textura (brazos y piernas). El cuello (columnas
 * 75..127 de 128) aclara ademas su sombra pintada: cada texel mas oscuro que neck_rgb sube en
 * luminancia hacia la de neck_rgb, como mucho lo que le falta a su borde superior (los texeles que
 * tocan la cara: UV de los vertices del cuerpo en el aro, leidas del dibujo del juego). Ninguno la
 * sobrepasa por este ajuste. */
static const uint32_t *piel_del_cuerpo(uint64_t name, int w, int h, const uint32_t *(*base)(void)) {
    static const uint64_t piel[8] = {
        0xdec5d36b42a7c17eull, 0x59265e6055fe431full, 0xb868210b536c18adull, 0xeed782bb28648e7full,
        0x5a1d85278ea08271ull, 0x3643078a0246d7f5ull, 0x6c6a6a4e5d641d18ull, 0x80b67f42005cbfd6ull };
    int k = 0;
    while (k < 8 && piel[k] != name) k++;
    if (k == 8 || F.current < 0 || !escena_cara(pes6_scene())) return NULL;
    const pes6_mesh *m = pes6_mesh_for_player(F.current);
    if (!m || !m->neck_rgb[3]) return NULL;
    enum { COPIAS = 64, MAX_PX = 256 * 128 };
    static struct { int player; uint64_t name; uint32_t px[MAX_PX]; } c[COPIAS];
    static int n, next;
    for (int i = 0; i < n; i++)
        if (c[i].player == F.current && c[i].name == name) return c[i].px;
    const uint32_t *src = w * h <= MAX_PX ? base() : NULL;
    if (!src) return NULL;
    /* mediana por canal de toda la textura */
    float cuerpo[3];
    for (int ch = 0; ch < 3; ch++) {
        uint32_t hist[256] = { 0 };
        for (int q = 0; q < w * h; q++) hist[src[q] >> (8 * ch) & 255]++;
        int v = 0;
        for (uint32_t acc = hist[0]; 2 * acc < (uint32_t)(w * h); acc += hist[++v]) { }
        cuerpo[ch] = (float)v;
    }
    static const uint8_t aro[9][2] = {   /* texel (x,y) en la textura de 128x64 */
        { 76, 49 }, { 83, 49 }, { 89, 49 }, { 96, 49 }, { 108, 43 },
        { 119, 43 }, { 122, 43 }, { 124, 43 }, { 127, 43 } };
    float union_[3] = { 0 };
    for (int p = 0; p < 9; p++) {
        const uint32_t t = src[(aro[p][1] * h / 64) * w + aro[p][0] * w / 128];
        for (int ch = 0; ch < 3; ch++) union_[ch] += (float)(t >> (8 * ch) & 255) / 9.0f;
    }
    float g[3];
    for (int ch = 0; ch < 3; ch++) {
        g[ch] = cuerpo[ch] > 0 ? (float)m->neck_rgb[ch] / cuerpo[ch] : 1.0f;
    }
    /* el cuello sube solo de luminancia (Rec. 601): el tono es el de brazos y piernas, el de la cara */
    static const float Y[3] = { 0.299f, 0.587f, 0.114f };
    float yc = 0, yu = 0;
    for (int ch = 0; ch < 3; ch++) { yc += Y[ch] * m->neck_rgb[ch]; yu += Y[ch] * union_[ch] * g[ch]; }
    const float sube = yu > 0 && yc > yu ? yc / yu : 1.0f;   /* lo que le falta a la union */
    const int i = n < COPIAS ? n++ : next++ % COPIAS;
    c[i].player = F.current; c[i].name = name;
    for (int q = 0; q < w * h; q++) {
        uint32_t out = src[q] & 0xFF000000u;
        float f = 1.0f;                   /* cuello: se aclara la sombra, sin pasar de la cara */
        if (q % w >= w * 75 / 128) {
            float yt = 0;
            for (int ch = 0; ch < 3; ch++) yt += Y[ch] * (float)(src[q] >> (8 * ch) & 255) * g[ch];
            if (yt > 0 && yc > yt) f = yc / yt < sube ? yc / yt : sube;
        }
        for (int ch = 0; ch < 3; ch++) {
            const int v = (int)((float)(src[q] >> (8 * ch) & 255) * g[ch] * f + 0.5f);
            out |= (uint32_t)(v > 255 ? 255 : v) << (8 * ch);
        }
        c[i].px[q] = out;
    }
    /* La costura: cada columna toma el color que tiene la cara en ese punto y se funde hasta la
     * ultima fila de la malla del cuello. Columna y fila de cada punto: las UV de la malla (128x64);
     * los colores vienen ya en el orden de estas columnas. */
    if (m->neck_seam[0][3]) {
        uint32_t *copia = c[i].px;
        static const float su[9] = { 83.5f, 89.5f, 76.0f, 97.0f, 108.0f, 119.5f, 122.0f, 125.0f, 127.5f };
        /* La diferencia se mide solo en los 9 puntos (media del texel de la fila de la costura hasta
         * la mitad de camino a sus vecinos) y se interpola: columna a columna salian rayas. */
        float dif[9][3];
        for (int i = 0; i < 9; i++) {
            const float fila = su[i] <= 97.0f ? 49.0f : 43.0f;
            const float u0 = i ? 0.5f * (su[i - 1] + su[i]) : su[0], u1 = i < 8 ? 0.5f * (su[i] + su[i + 1]) : su[8];
            const int x0 = (int)(u0 * (float)w / 128.0f);
            int x1 = (int)(u1 * (float)w / 128.0f);
            x1 = x1 >= w ? w - 1 : x1;
            const int y0 = (int)(fila * (float)h / 64.0f);
            float media[3] = { 0 };
            for (int x = x0; x <= x1; x++) {
                const uint32_t t = copia[y0 * w + x];
                for (int ch = 0; ch < 3; ch++) media[ch] += (float)(t >> (8 * ch) & 255) / (float)(x1 - x0 + 1);
            }
            for (int ch = 0; ch < 3; ch++) dif[i][ch] = (float)m->neck_seam[i][ch] - media[ch];
        }
        for (int x = w * 76 / 128; x < w; x++) {
            const float u = ((float)x + 0.5f) * 128.0f / (float)w;
            int k = 0;
            while (k < 7 && u > su[k + 1]) k++;
            float t = (u - su[k]) / (su[k + 1] - su[k]);
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float fila = u <= 97.0f ? 49.0f : u >= 108.0f ? 43.0f : 49.0f - 6.0f * (u - 97.0f) / 11.0f;
            const int y0 = (int)(fila * (float)h / 64.0f);
            float d[3];
            for (int ch = 0; ch < 3; ch++) d[ch] = dif[k][ch] + (dif[k + 1][ch] - dif[k][ch]) * t;
            for (int y = y0 - 1; y < h; y++) {
                const float f = y <= y0 ? 1.0f : (float)(h - 1 - y) / (float)(h - 1 - y0);
                uint32_t out = copia[y * w + x] & 0xFF000000u;
                for (int ch = 0; ch < 3; ch++) {
                    int v = (int)((float)(copia[y * w + x] >> (8 * ch) & 255) + d[ch] * f + 0.5f);
                    out |= (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v) << (8 * ch);
                }
                copia[y * w + x] = out;
            }
        }
    }
    fprintf(stderr, "[faces] piel %d: cara %u,%u,%u cuerpo %.0f,%.0f,%.0f union %.0f,%.0f,%.0f (%dx%d %016llx)\n", F.current,
            m->neck_rgb[0], m->neck_rgb[1], m->neck_rgb[2], cuerpo[0], cuerpo[1], cuerpo[2], union_[0], union_[1], union_[2], w, h,
            (unsigned long long)name);
    return c[i].px;
}

static const uint32_t *faces_swap(uint64_t name, int w, int h, uint32_t addr, const uint32_t *(*base)(void)) {
    const uint32_t *piel = piel_del_cuerpo(name, w, h, base);
    if (piel) return piel;
    const uint32_t *boot = pes6_boots_swap(F.boot, w, h, addr);
    if (boot) return boot;
    if (F.log == 5 && F.current >= 0 && (addr & 0x0FFFFFFFu) != F.texels && w * h <= 256 * 256) {
        /* every other texture of the player being drawn: a flat colour per size */
        static uint32_t buf[16][256 * 256];
        static int done[16];
        const int k = (__builtin_ctz((unsigned)w) * 3 + __builtin_ctz((unsigned)h)) & 15;
        static const uint32_t pal[8] = { 0xFF0000FFu, 0xFFFF0000u, 0xFF00FFFFu, 0xFFFF00FFu,
                                         0xFFFFFF00u, 0xFFFFFFFFu, 0xFF0080FFu, 0xFF80FF00u };
        if (!done[k]) {
            for (int i = 0; i < 256 * 256; i++) buf[k][i] = pal[k & 7];
            done[k] = 1;
            fprintf(stderr, "[faces] size %dx%d -> colour %08X\n", w, h, pal[k & 7]);
        }
        return buf[k];
    }
    if (F.current < 0 || (addr & 0x0FFFFFFFu) != F.texels) return NULL;
    /* Only in the match: the line-up and the menus draw the players with other matrices and the
     * mesh (a foreign display list) came out wrong there (the app closed at the line-up). */
    if (!escena_cara(pes6_scene())) return NULL;
    /* Close to the camera (goal celebrations, replays, cut-scenes) the game animates the face:
     * the jaw opens onto a band of the face texture made for it (open mouth, teeth) and the brows
     * move. A PC face has its own anatomy there (beard, higher brows) and comes out stretched, so
     * from this size on the game's own face is drawn (docs/28 §5). */
    const float scale = fabsf(pes6_ge_model_scale());
    if (F.log == 2)                    /* PES6_FACE_LOG=2: every bind of a face, with its scale */
        fprintf(stderr, "[faces] vblank %llu: %d on %08X (%dx%d) scale %.2f%s\n",
                (unsigned long long)psp_display_vblanks(), F.current, addr, w, h, scale,
                scale >= F.near ? " (game's face)" : "");
    face_tex *t = face_of(F.current);
    /* Una textura mas grande que la del juego (con su mismo reparto) es para verse de cerca: se usa
     * tambien en las repeticiones. */
    const int hd = t && t->w > w && t->h >= h;
    if (scale >= F.near && !hd) return NULL;
    if ((F.log == 3 || F.log == 5) && t) {   /* PES6_FACE_LOG=3: a flat colour per player (who is where) */
        static uint32_t flat[64][32 * 64];
        static int flat_id[64];
        const int k = F.current & 63;
        if (flat_id[k] != F.current + 1) {
            const uint32_t c = 0xFF000000u | ((uint32_t)F.current * 2654435761u & 0x00FFFFFFu);
            for (int i = 0; i < 32 * 64; i++) flat[k][i] = c;
            flat_id[k] = F.current + 1;
            fprintf(stderr, "[faces] colour %06X = %d\n", c & 0xFFFFFFu, F.current);
        }
        return w * h <= 32 * 64 ? flat[k] : NULL;
    }
    if (hd) {
        /* El GE pide ademas los texels al tamano del juego; la grande va aparte (como los uniformes).
         * El buffer pequeno es de esta cara, no uno compartido: si no, todas las caras HD comparten
         * puntero en la cache del GE y el jugador cambia de cara segun el orden de dibujado. */
        if (w * h > 64 * 128) return NULL;
        if (!t->small || t->sw != w || t->sh != h) {
            uint32_t *nb = realloc(t->small, (size_t)w * (size_t)h * 4);
            if (!nb) return NULL;
            t->small = nb; t->sw = w; t->sh = h;
        }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                t->small[y * w + x] = t->px[(size_t)(y * t->h / h) * (size_t)t->w + (size_t)(x * t->w / w)];
        pes6_ge_swap_hd(t->px, t->w, t->h);
        return t->small;
    }
    return t && t->w == w && t->h == h ? t->px : NULL;
}

/* PES6_LOOK_DUMP=1: for each player, once, the appearance the game decoded into his character
 * object (+0x30, 42 bytes, and +0x1F9/+0x1FA: what the head builder FUN_08841d20 reads) and his
 * 124-byte database record, to map the record's appearance fields (tools/pes6_looks.py). */
static void look_dump(uint32_t node) {
    static uint8_t seen[0x10000 / 8];
    for (int i = 1; i < PES6_CHARAS; i++) {
        pes6_chara *c = pes6_chara_at(i);
        const uint32_t obj = c && c->anim ? psp_read32(c->anim) : 0;
        if (!obj || psp_read32(obj + PES6_CHARA_OBJ_NODE) != node) continue;
        pes6_sheet *s = pes6_chara_sheet(c);
        const uint32_t db = psp_read32(PES6_PLAYER_DB_PTR);
        if (!s || !db || s->db_id >= 5000 || (seen[s->db_id >> 3] & (1 << (s->db_id & 7)))) return;
        seen[s->db_id >> 3] |= (uint8_t)(1 << (s->db_id & 7));
        fprintf(stderr, "[look] %u obj", s->db_id);
        for (uint32_t k = 0x30; k < 0x5A; k++) fprintf(stderr, " %02x", psp_read8(obj + k));
        fprintf(stderr, " %02x %02x rec", psp_read8(obj + 0x1F9), psp_read8(obj + 0x1FA));
        for (uint32_t k = 0; k < PES6_PLAYER_DB_SIZE; k++) fprintf(stderr, " %02x", psp_read8(db + s->db_id * PES6_PLAYER_DB_SIZE + k));
        fprintf(stderr, "\n");
        return;
    }
}

/* En Editar, las vistas previas del jugador editado son los charas de las ranuras de
 * 0x90569B8 (pares (1,2), (12,13), (3,4)) y el chara 22 que usa 0x8F3DAE8. */
static int chara_es_edit(int chara) {
    return chara == 22 || chara == 1 || chara == 2 || chara == 3 || chara == 4 ||
           chara == 12 || chara == 13;
}

/* En Editar (escena 6), el chara i es la vista previa del jugador editado. Mientras la
 * pantalla de edicion del jugador (0x8F4EF08) esta activa (estado != 0), todos esos charas
 * son el jugador de ctx+0xFA aunque su ficha aun no tenga copiado el aspecto o el juego
 * este cargando la cara especial/normal: se devuelve su id sin mirar la ficha. Fuera de esa
 * pantalla (otras vistas de Editar que reutilizan las ranuras) solo se acepta si la ficha
 * tiene copiado el bloque de aspecto 0x24 B del registro pes6_db_player de ctx+0x70
 * (0x8F3DAE8 para el chara 22 y 0x8CEC2B0 para las ranuras); el chara 22 ademas cambia
 * la cara especial (tipo 1) por normal (tipo 2), asi que ahi se ignoran solo los bytes
 * +0x0C..+0x0E (id/tipo de cara). Devuelve el id del jugador o -1. */
static int editor_preview_id(int chara, const pes6_sheet *s) {
    if (pes6_scene() != PES6_SCENE_EDIT || !s || !chara_es_edit(chara)) return -1;
    const uint32_t ctx = psp_read32(PES6_EDIT_CTX_PTR);
    if (ctx < 0x08800000u || ctx >= 0x0A000000u || !psp_mem_ptr(ctx, 0x110)) return -1;
    const int id = (int)psp_read16(ctx + PES6_EDIT_CTX_PLAYER);
    if (id <= 0 || id >= 8192) return -1;
    if (psp_read32(PES6_EDIT_STATE) != 0) return id;
    const uint32_t rec = psp_read32(ctx + PES6_EDIT_CTX_RECORD);
    if (!psp_mem_ptr(rec, 0x7Cu)) return -1;
    const uint8_t *app = (const uint8_t *)s + PES6_SHEET_APPEARANCE;
    const uint8_t *want = (const uint8_t *)psp_mem_ptr(rec + PES6_DB_APPEARANCE,
                                                       PES6_DB_APPEARANCE_LEN);
    if (!want) return -1;
    for (unsigned k = 0; k < PES6_DB_APPEARANCE_LEN; k++) {
        if (chara == 22 && k >= 0x0Cu && k <= 0x0Eu) continue;
        if (app[k] != want[k]) return -1;
    }
    return id;
}

static void set_boot(uint64_t boot, uint64_t unused) {
    (void)unused;
    F.boot = (int)(int64_t)boot;
}

static void set_current(uint64_t id, uint64_t texels) {
    F.current = (int)(int64_t)id;
    F.edit = (int)(texels >> 63);             /* bit alto: vista previa de Editar */
    F.texels = (uint32_t)(texels & 0x7FFFFFFFu);
    pes6_ge_mesh_model_start();          /* another model: the previous one's mesh no longer replaces */
}

/* model_render(model, instance, matrix): which match character owns the matrix's node. The answer
 * goes down the GE's queue: the lists drawn from here on are his, whenever they run. */
/* PES6_SKEL_LOG=1: where the model's skeleton lives. The bones of a PES 6 model are 4x4 matrices
 * (orthonormal columns and a translation), one after another; the object is scanned for the longest
 * run of them, which is the rig. Knowing where it is lets the PS2 bodies be drawn with the game's
 * animation (docs/48). */
static int ortho4(const float *m) {
    for (int c = 0; c < 3; c++) {
        const float x = m[c], y = m[4 + c], z = m[8 + c];
        const float n = sqrtf(x * x + y * y + z * z);
        if (!(n > 0.50f && n < 2.0f)) return 0;
    }
    const float d01 = m[0] * m[4] + m[1] * m[5] + m[2] * m[6];
    const float d02 = m[0] * m[8] + m[1] * m[9] + m[2] * m[10];
    const float d12 = m[4] * m[8] + m[5] * m[9] + m[6] * m[10];
    return fabsf(d01) < 0.30f && fabsf(d02) < 0.30f && fabsf(d12) < 0.30f;
}

/* The longest run of consecutive 4x4 matrices that looks like a rig: orthonormal columns and at least
 * six different translations (a run of identity or null matrices is not a skeleton). */
static void scan_rig(uint32_t base, uint32_t size, const char *tag) {
    if (base < 0x08800000u || base >= 0x0A000000u) return;
    int best = 0, best_off = 0, run = 0, run_off = 0;
    for (uint32_t off = 0; off + 0x40 <= size; off += 4) {
        const float *m = (const float *)psp_mem_ptr(base + off, 0x40);
        if (!m) break;
        if (ortho4(m)) {
            if (!run) run_off = (int)off;
            run++;
        } else {
            if (run > best) { best = run; best_off = run_off; }
            run = 0;
        }
    }
    if (run > best) { best = run; best_off = run_off; }
    int distinct = 0;                                      /* how many different places, in the best run */
    for (int i = 0; i < best && i < 32; i++) {
        const float *m = (const float *)psp_mem_ptr(base + (uint32_t)best_off + (uint32_t)i * 0x40, 0x40);
        if (!m) break;
        int dup = 0;
        for (int j = 0; j < i && !dup; j++) {
            const float *n = (const float *)psp_mem_ptr(base + (uint32_t)best_off + (uint32_t)j * 0x40, 0x40);
            if (n && fabsf(m[12] - n[12]) < 0.5f && fabsf(m[13] - n[13]) < 0.5f &&
                fabsf(m[14] - n[14]) < 0.5f) dup = 1;
        }
        if (!dup) distinct++;
    }
    if (best >= 8 && distinct >= 6) {
        fprintf(stderr, "[skel]   %s %08X: %d matrices 4x4 in a row at +0x%03X, %d sitios",
                tag, base, best, best_off, distinct);
        for (int i = 0; i < best && i < 20; i++) {
            const float *m = (const float *)psp_mem_ptr(base + (uint32_t)best_off + (uint32_t)i * 0x40, 0x40);
            if (!m) break;
            fprintf(stderr, " (%.0f %.0f %.0f)", m[12], m[13], m[14]);
        }
        fputc('\n', stderr);
    }
}

/* The bones the game animates and sends to the VU1 are **4x3** matrices: 12 floats, three rows of
 * rotation and the translation in the last three (the GE state reads S.bone[b*12+9..11]). The model's
 * bind matrices at +0x80 are 4x4, which is why scanning for 0x40-byte matrices only found identity
 * runs with translation 0. */
static int ortho3(const float *m) {
    for (int r = 0; r < 3; r++) {
        const float x = m[r * 3], y = m[r * 3 + 1], z = m[r * 3 + 2];
        const float n = sqrtf(x * x + y * y + z * z);
        if (!(n > 0.50f && n < 2.0f)) return 0;
    }
    const float d01 = m[0] * m[3] + m[1] * m[4] + m[2] * m[5];
    const float d02 = m[0] * m[6] + m[1] * m[7] + m[2] * m[8];
    const float d12 = m[3] * m[6] + m[4] * m[7] + m[5] * m[8];
    return fabsf(d01) < 0.30f && fabsf(d02) < 0.30f && fabsf(d12) < 0.30f;
}

static void scan_rig43(uint32_t base, uint32_t size, const char *tag) {
    if (base < 0x08800000u || base >= 0x0A000000u) return;
    int best = 0, best_off = 0, run = 0, run_off = 0;
    for (uint32_t off = 0; off + 0x30 <= size; off += 4) {
        const float *m = (const float *)psp_mem_ptr(base + off, 0x30);
        if (!m) break;
        if (ortho3(m)) {
            if (!run) run_off = (int)off;
            run++;
        } else {
            if (run > best) { best = run; best_off = run_off; }
            run = 0;
        }
    }
    if (run > best) { best = run; best_off = run_off; }
    int distinct = 0;
    for (int i = 0; i < best && i < 32; i++) {
        const float *m = (const float *)psp_mem_ptr(base + (uint32_t)best_off + (uint32_t)i * 0x30, 0x30);
        if (!m) break;
        int dup = 0;
        for (int j = 0; j < i && !dup; j++) {
            const float *n = (const float *)psp_mem_ptr(base + (uint32_t)best_off + (uint32_t)j * 0x30, 0x30);
            if (n && fabsf(m[9] - n[9]) < 0.5f && fabsf(m[10] - n[10]) < 0.5f &&
                fabsf(m[11] - n[11]) < 0.5f) dup = 1;
        }
        if (!dup) distinct++;
    }
    if (best >= 10 && distinct >= 6) {
        fprintf(stderr, "[skel]   %s %08X: %d matrices 4x3 in a row at +0x%03X, %d sitios",
                tag, base, best, best_off, distinct);
        for (int i = 0; i < best && i < 20; i++) {
            const float *m = (const float *)psp_mem_ptr(base + (uint32_t)best_off + (uint32_t)i * 0x30, 0x30);
            if (!m) break;
            fprintf(stderr, " (%.0f %.0f %.0f)", m[9], m[10], m[11]);
        }
        fputc('\n', stderr);
    }
}

/* PES6_SKEL_LOG=1: one scan of the whole user RAM for the rig, the first time (the matrices may not
 * live next to the model or the instance: the game builds them per frame and sends them to the VU1).
 * The rig is a run of 4x3 bone matrices (or 4x4, as the model's bind pose) with distinct translations;
 * a whole-RAM pass costs a second once, and the line says where it is (docs/48). */
static void scan_all_ram(void) {
    static int done;
    if (done) return;
    done = 1;
    fprintf(stderr, "[skel] barrido de la RAM (una vez)...\n");
    for (uint32_t base = 0x08800000u; base < 0x0A000000u; base += 0x0FF000u) {
        scan_rig43(base, 0x100000, "RAM43 ");
        scan_rig(base, 0x100000, "RAM4x4");
    }
    fprintf(stderr, "[skel] fin del barrido\n");
}

static void skel_probe(uint32_t model, uint32_t inst, uint32_t mtx) {
    static uint32_t seen[32];
    static int nseen;
    for (int i = 0; i < nseen; i++) if (seen[i] == model) return;
    if (nseen < 32) seen[nseen++] = model;
    fprintf(stderr, "[skel] model %08X instance %08X matrix %08X\n", model, inst, mtx);
    /* El rig, por el código (docs/48): el objeto de animación en 0x089E3B2C -> +0 es el array de
     * matrices 4x4 de los huesos (64 B cada una); la instancia del modelo lleva en +28 cuántos huesos
     * dibuja y en +32 el desplazamiento de su lista de índices u16. Es el mismo dato que lee
     * sceGuBoneMatrix (0x089862CC) para subir los huesos al GE. */
    {
        const uint32_t anim = psp_read32(0x089E3B2Cu);
        const uint32_t mats = anim ? psp_read32(anim) : 0;
        const uint32_t nb = psp_read32(inst + 28u), loff = psp_read32(inst + 32u);
        fprintf(stderr, "[skel] rig: anim %08X matrices %08X huesos %u lista +0x%X\n", anim, mats, nb, loff);
        for (uint32_t i = 0; i < nb && i < 24 && mats; i++) {
            const uint32_t idx = psp_read16(inst + loff + 2u * i);
            const float *m = (const float *)psp_mem_ptr(mats + idx * 64u, 0x40);
            if (!m) break;
            fprintf(stderr, "[skel]   %2u: idx %2u (%.1f %.1f %.1f)\n", i, idx, m[12], m[13], m[14]);
        }
    }
    /* El barrido de la RAM tarda demasiado en el teléfono (congelaba el primer cuadro y Android sacaba
     * el diálogo de "no responde"): sólo con PES6_SKEL_ALL=1, aparte de la sonda normal. */
    if (getenv("PES6_SKEL_ALL")) scan_all_ram();
    scan_rig(model, 0x2000, "modelo ");
    scan_rig(inst, 0x2000, "instanc");
    scan_rig(mtx & 0xFFFFFFFCu, 0x1000, "matriz ");
    scan_rig43(model, 0x2000, "modelo43");
    scan_rig43(inst, 0x3000, "inst43 ");
    scan_rig43(mtx & 0xFFFFFFFCu, 0x1000, "mat43  ");
}

static int g_morph_player = -1;      /* jugador del modelo en curso (hilo del juego), para el registro */
static int g_morph_edit;             /* ... y si es la vista previa de Editar */

/* La cabeza deformable tiene 4 o 5 trozos segun la cara. La pieza se reconoce por su id (+0x10):
 * 17 ojos, 81 cuencas y orejas (75 en una cara, la 3072), 16 boca, 83 un segundo trozo de cara (se
 * oculta); el resto es la cabeza. Ranura que se manda: 0 cabeza, 1 ojos, 2 cuencas, 3 boca, 4 ocultar.
 * Se anuncia en model_render_attached, que es quien dibuja la cabeza (model_render dibuja el cuerpo),
 * y no en model_morph: asi no depende de que el juego aplique gestos en ese plano. */
static void face_parts(uint32_t model) {
    const uint32_t *n = (const uint32_t *)psp_mem_ptr(model + 0x4C, 4);
    if (!n || *n != PES6_MORPHS) return;                 /* solo cabezas (las manos tienen 9) */
    const uint32_t *hd = (const uint32_t *)psp_mem_ptr(model + 0x20, 8);
    if (!hd || (hd[0] != 4 && hd[0] != 5)) return;
    uint32_t at = model + hd[1];
    for (uint32_t k = 0; k < hd[0]; k++) {
        const uint32_t *ch = (const uint32_t *)psp_mem_ptr(at, 0x38);
        if (!ch || ch[0] < 0x38 || ch[0] > 0x10000) break;
        const uint32_t lo = at & 0x0FFFFFFFu;
        const uint32_t slot = ch[4] == 17u ? 1u : ch[4] == 81u || ch[4] == 75u ? 2u : ch[4] == 16u ? 3u :
                              ch[4] == 83u ? 4u : 0u;
        pes6_ge_post(pes6_ge_face_part, lo | (uint64_t)(lo + ch[0]) << 32, slot | (k ? 0u : 0x100u));
        at += ch[0];
    }
}

/* model_morph(model, instance): the weights the game is about to apply to a face, for the mod's one. */
static void faces_model_morph(void) {
    const uint32_t model = psp_cpu.r[4], inst = psp_cpu.r[5];
    const uint32_t *n = (const uint32_t *)psp_mem_ptr(model + 0x4C, 4);
    const uint32_t *at = (const uint32_t *)psp_mem_ptr(inst + 0x18, 4);
    const float *w = n && *n == PES6_MORPHS && at ? (const float *)psp_mem_ptr(*at, PES6_MORPHS * 4) : NULL;
    for (int i = 0; w && i < PES6_MORPHS; i++) {
        uint32_t bits;
        memcpy(&bits, &w[i], 4);
        pes6_ge_post(pes6_ge_morph_weight, (uint64_t)i, bits);
    }
    const uint32_t *hd = (const uint32_t *)psp_mem_ptr(model + 0x20, 8);
    /* Diagnostico opcional: sin PES6_FACE_LOG no se escribe en /sdcard en mitad del partido (cada
     * escritura bloquea el hilo del juego; era un tiron cada ~1,4 s con una cara propia). */
    if (F.log && w && g_morph_player >= 0 && hd && (hd[0] == 4 || hd[0] == 5) && pes6_mesh_for_player(g_morph_player)) {
        static unsigned calls, lines;
        if ((calls++ & 63u) == 0 && lines < 80) {
            lines++;
            fprintf(stderr, "[faces] gestos %d:", g_morph_player);
            for (int i = 0; i < PES6_MORPHS; i++) fprintf(stderr, " %.2f", w[i]);
            fprintf(stderr, "\n");
        }
    }
    psp_orig_model_morph();
}

/* El pelo del juego de un jugador con pelo propio: es otro modelo (entrada 3537 + id de 0_text.afs),
 * sin gestos, asi que no se anuncia como la cara. Se reconoce comparando el modelo que se va a dibujar
 * con su entrada del disco: tamano e id de cada trozo y el principio de sus vertices. */
/* HAIRSIG-BEGIN */
typedef struct { int hid, ok; uint32_t n, first; struct { uint32_t size, id, vb; uint8_t v[64]; } c[16]; } hair_sig;

static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void hair_sig_read(hair_sig *s, int hid) {
    static const char *const AFS = "PSP_GAME/USRDIR/0_text.afs";
    uint8_t t[8], *raw = NULL, *d = NULL;
    memset(s, 0, sizeof *s);
    s->hid = hid;
    if (psp_io_disc_read(AFS, 8 * (int64_t)(3537 + hid), t, 8) != 0) return;
    const uint32_t len = le32(t + 4) * 2048u;
    if (len < 0x40 || len > 0x40000 || !(raw = malloc(len)) ||
        psp_io_disc_read(AFS, (int64_t)le32(t) * 2048, raw, len) != 0) goto out;
    const uint32_t comp = le32(raw + 4), orig = le32(raw + 8);
    uLongf got = orig;
    if (comp > len - 0x20 || orig < 0x140 || orig > 0x100000 || !(d = malloc(orig)) ||
        uncompress(d, &got, raw + 0x20, comp) != Z_OK || got != orig) goto out;
    const uint32_t m = le32(d + 8);                     /* el primer bloque del contenedor */
    if (m + 0x100 > orig) goto out;
    s->n = le32(d + m + 0x20);
    s->first = le32(d + m + 0x24);
    if (s->n < 1 || s->n > 16) goto out;
    uint32_t at = m + s->first;
    for (uint32_t k = 0; k < s->n; k++) {
        if (at + 0x60 > orig) goto out;
        s->c[k].size = le32(d + at);
        s->c[k].id = le32(d + at + 0x10);
        s->c[k].vb = le32(d + at + 8);
        if (s->c[k].size < 0x60 || s->c[k].size > orig - at || s->c[k].vb > s->c[k].size - 64) goto out;
        memcpy(s->c[k].v, d + at + s->c[k].vb, 64);
        at += s->c[k].size;
    }
    s->ok = 1;
out:
    free(raw);
    free(d);
}
/* HAIRSIG-END */

/* Los bytes que ocupa el modelo si es ese pelo, o 0. */
static uint32_t hair_sig_match(const hair_sig *s, uint32_t model, int vertices) {
    const uint32_t *h = s->ok ? (const uint32_t *)psp_mem_ptr(model + 0x20, 8) : NULL;
    if (!h || h[0] != s->n || h[1] != s->first) return 0;
    uint32_t at = s->first;
    for (uint32_t k = 0; k < s->n; k++) {
        const uint32_t *c = (const uint32_t *)psp_mem_ptr(model + at, 0x14);
        if (!c || c[0] != s->c[k].size || c[4] != s->c[k].id) return 0;
        const void *v = psp_mem_ptr(model + at + s->c[k].vb, 64);
        if (!v || (vertices && memcmp(v, s->c[k].v, 64))) return 0;
        at += s->c[k].size;
    }
    return at;
}

/* Firma del pelo del juego cacheada por id, sin tope fijo: antes solo habia 8 y con varios mods
 * de pelo se volvian a leer del ISO en pleno partido (congelaba el hilo del juego). */
static hair_sig *hair_sig_of(int hid) {
    static hair_sig *sig;
    static int n, cap;
    for (int k = 0; k < n; k++) if (sig[k].hid == hid) return &sig[k];
    if (n == cap) {
        const int c = cap ? cap * 2 : 8;
        hair_sig *q = realloc(sig, sizeof *q * (size_t)c);
        if (!q) return NULL;
        sig = q; cap = c;
    }
    hair_sig *s = &sig[n++];
    hair_sig_read(s, hid);
    if (F.log) fprintf(stderr, "[faces] pelo del juego %d %s\n", hid, s->ok ? "leido" : "ilegible");
    return s;
}

/* La textura del pelo propio, si existe (PNG o PAM): un mapa que apunta a un pelo sin textura no
 * debe dejar calvo al jugador; se sigue dibujando el pelo normal del juego (mixto cara + pelo). */
static int mesh_hair_ready(const pes6_mesh *h) {
    if (!h) return 0;
    if (h->tex_px) return 1;                    /* P6M: textura embebida */
    char path[600];
    snprintf(path, sizeof path, "%s", h->path);
    char *dot = strrchr(path, '.');
    if (!dot) return 0;
    static const char *const ext[2] = { ".png", ".pam" };
    for (int i = 0; i < 2; i++) {
        snprintf(dot, sizeof path - (size_t)(dot - path), "%s", ext[i]);
        FILE *f = fopen(path, "rb");
        if (f) { fclose(f); return 1; }
    }
    return 0;
}

/* Oculta el modelo si es el pelo del juego de quien se dibuja. Solo con un jugador conocido: los
 * modelos sin cara mod (current < 0) no tienen pelo que ocultar y antes recorrian todas las mallas
 * en cada model_render. */
static void hide_game_hair(uint32_t model, int current, int edit) {
    static uint8_t told[8192 / 8];
    const char *pelo = getenv("PES6_PELO");
    if (pelo && *pelo == '0') return;
    const uint32_t sc = pes6_scene();
    if (!escena_cara_flags(sc, edit)) return;  /* solo donde se dibuja la nuestra (faces_mesh) */
    if (current <= 0 || current >= 8192) return;
    const pes6_mesh *m = pes6_mesh_for_player(current);
    if (!m || m->is_hair || !m->hair || !mesh_hair_ready(m->hair)) return;
    int hid = sc == PES6_SCENE_EDIT ? F.hair_id : pes6_kserv_hair(m->id);
    if (hid < 0) hid = F.hair_id;               /* pelo que el juego carga en obj+0x34 */
    if (hid < 0 || hid >= 4096) return;
    hair_sig *s = hair_sig_of(hid);
    if (!s) return;
    /* con el dueño sabido bastan los trozos */
    const uint32_t len = hair_sig_match(s, model, 0);
    if (!len) return;
    const uint32_t lo = model & 0x0FFFFFFFu;
    pes6_ge_post(pes6_ge_hide, lo, lo + len);
    if (F.log && !(told[m->id >> 3] & (1 << (m->id & 7)))) {
        told[m->id >> 3] |= (uint8_t)(1 << (m->id & 7));
        fprintf(stderr, "[faces] pelo del juego oculto: jugador %d\n", m->id);
    }
}

/* Lo que cuelga del jugador que se acaba de dibujar (g_morph_player): si es su pelo, se oculta. */
static void faces_model_render_attached(void) {
    const uint32_t model = psp_cpu.r[4];
    if (F.on && g_morph_player >= 0) face_parts(model);
    if (F.on && g_morph_player >= 0 && pes6_mesh_for_player(g_morph_player)) {
        if (F.log) {
            const uint32_t *h = (const uint32_t *)psp_mem_ptr(model + 0x20, 8);
            static uint32_t seen[24];
            static int nseen;
            int k = 0;
            while (k < nseen && seen[k] != model) k++;
            if (h && k == nseen && nseen < 24) {
                seen[nseen++] = model;
                fprintf(stderr, "[faces] jugador %d: modelo colgado de %u trozos\n", g_morph_player, h[0]);
            }
        }
        hide_game_hair(model, g_morph_player, g_morph_edit);
    }
    psp_orig_model_render_attached();
}

/* Carga al entrar al partido las texturas y firmas de los jugadores que juegan: asi el primer
 * plano de cada uno no lee el PNG/ISO en mitad del partido (tirones al girar la camara). Corre en
 * el hilo del GE, que es el que usa las texturas, antes de encolar el cuadro actual. */
static void preload_match(void) {
    for (int i = 1; i < PES6_CHARAS; i++) {
        pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim || !psp_read32(c->anim)) continue;
        pes6_sheet *s = pes6_chara_sheet(c);
        if (!s || s->db_id >= 5000) continue;
        const pes6_mesh *m = pes6_mesh_for_player(s->db_id);
        int w = 0, h = 0;
        if (m) {
            pes6_mesh_texture(m, &w, &h);
            if (m->hair) {
                pes6_mesh_texture(m->hair, &w, &h);
                const int hid = pes6_kserv_hair(s->db_id);
                if (hid >= 0 && hid < 4096) hair_sig_of(hid);
            }
        }
        if (F.nfaces) face_of(s->db_id);
        if (F.nboots) pes6_boots_prepare(s->db_id);
    }
}

static void faces_model_render(void) {
    if (!F.inited) faces_load();
    {
        const uint32_t sc0 = pes6_scene();
        const int match = sc0 == PES6_SCENE_MATCH || sc0 == PES6_SCENE_TRAINING ||
                          sc0 == PES6_SCENE_WIRELESS;
        static int was_match;
        if (match != was_match) {
            if (match) pes6_ge_call(preload_match);
            was_match = match;
        }
    }
    if (getenv("PES6_SKEL_LOG")) skel_probe(psp_cpu.r[4], psp_cpu.r[5], psp_cpu.r[6]);
    pes6_weather_model_render(psp_cpu.r[6] - PES6_NODE_MATRIX, psp_cpu.r[5], psp_cpu.r[6]);
    int current = -1, boot = -1, chara_idx = -1, edit = 0, hair_id = -1;
    uint32_t texels = 0;
    if (F.look_dump) look_dump(psp_cpu.r[6] - PES6_NODE_MATRIX);
    if (F.on) {
        const uint32_t node = psp_cpu.r[6] - PES6_NODE_MATRIX;
        const uint32_t sc = pes6_scene();
        for (int i = 1; i < PES6_CHARAS; i++)
            if (pes6_chara_render_node(i) == node) {
                pes6_chara *c = pes6_chara_at(i);
                pes6_sheet *s = pes6_chara_sheet(c);
                int pid = s ? s->db_id : -1, es_edit = 0;
                if (s && sc == PES6_SCENE_EDIT) {
                    const int eid = editor_preview_id(i, s);
                    if (eid >= 0) { pid = eid; es_edit = 1; }
                }
                if (s && pid >= 0 && (face_of(pid) || pes6_mesh_for_player(pid))) {
                    texels = pes6_chara_face_texels(i);
                    /* con cabeza P6M no hace falta esperar a que el builder del juego tenga
                     * texeles: la malla se dibuja por las piezas de la cabeza del modelo */
                    if (texels || pes6_mesh_for_player(pid)) {
                        current = pid; chara_idx = i; edit = es_edit;
                        const uint32_t obj = c && c->anim ? psp_read32(c->anim) : 0;
                        hair_id = obj ? (int)psp_read16(obj + 0x34) : -1;
                    }
                }
                if (s && F.nboots) boot = pes6_boots_prepare(s->db_id);
                if (F.log && s) {
                    static uint8_t seen[0x10000 / 8];
                    if (pid >= 0 && !(seen[pid >> 3] & (1 << (pid & 7)))) {
                        seen[pid >> 3] |= (uint8_t)(1 << (pid & 7));
                        fprintf(stderr, "[faces] chara %d: %d%s %s%s\n", i, pid,
                                es_edit ? " (Editar)" : "", s->name, current >= 0 ? "" : " (no face)");
                    }
                }
                break;
            }
    }
    F.hair_id = hair_id;
    pes6_ge_set_node(psp_cpu.r[6] - PES6_NODE_MATRIX);   /* which part of the model comes next (docs/48) */
    pes6_ge_post(set_current, (uint64_t)(int64_t)current,
                 (uint64_t)texels | (edit ? (1ull << 63) : 0));
    /* La matriz UV de ojos que el juego mantiene en obj+0x28 (0x088E4B3C): su pieza de ojos la usa
     * en 0x08817034; la pieza P6M de ojos aplica m[0], m[5], m[12], m[13] a sus UV. */
    if (F.on && chara_idx >= 0) {
        pes6_chara *c = pes6_chara_at(chara_idx);
        const uint32_t obj = c && c->anim ? psp_read32(c->anim) : 0;
        const uint32_t mp = obj ? psp_read32(obj + 0x28) : 0;
        const uint8_t *m = mp ? (const uint8_t *)psp_mem_ptr(mp, 0x40) : NULL;
        if (m) {
            float v[4];
            memcpy(&v[0], m + 0, 4);       /* m[0] */
            memcpy(&v[1], m + 20, 4);      /* m[5] */
            memcpy(&v[2], m + 48, 4);      /* m[12] */
            memcpy(&v[3], m + 52, 4);      /* m[13] */
            pes6_ge_face_eye_uv(v[0], v[1], v[2], v[3]);
        }
    }
    pes6_ge_post(set_boot, (uint64_t)(int64_t)boot, 0);
    {   /* de quien es el modelo, para su inner (docs/87); no depende de los mods de caras */
        int p = -1;
        if (pes6_inner_any()) {
            const uint32_t node = psp_cpu.r[6] - PES6_NODE_MATRIX;
            for (int i = 1; i < PES6_CHARAS; i++)
                if (pes6_chara_render_node(i) == node) {
                    pes6_sheet *s = pes6_chara_sheet(pes6_chara_at(i));
                    if (s) p = pes6_scene() == PES6_SCENE_EDIT ? editor_preview_id(i, s) : s->db_id;
                    break;
                }
        }
        pes6_p6mbody_model_player(p);
        pes6_ge_post(pes6_p6mbody_set_player, (uint64_t)(int64_t)p, 0);
    }
    if (F.on) hide_game_hair(psp_cpu.r[4], current, edit);
    g_morph_player = current;
    g_morph_edit = edit;
    psp_orig_model_render();           /* F.current stays for the pieces drawn after it */
    pes6_p6mbody_capture_node(psp_cpu.r[6] - PES6_NODE_MATRIX);
}

/* The GE asks per primitive: the face texels of the player being drawn become his .mesh (a P6M1
 * head, drawn with the game's matrices). Only in the match: the line-up and the menus draw the
 * players with other matrices (docs/49). */
static const pes6_ge_mesh *faces_mesh(uint32_t texaddr, int w, int h) {
    (void)w; (void)h;
    if (F.current < 0 || (texaddr != PES6_ANY_TEX && (texaddr & 0x0FFFFFFFu) != F.texels)) return NULL;
    const uint32_t sc = pes6_scene();
    if (!escena_cara(sc)) return NULL;
    const pes6_mesh *m = pes6_mesh_for_player(F.current);
    if (!m) return NULL;
    static int log = -1;
    if (log < 0) { const char *e = getenv("PES6_MESH_LOG"); log = e && *e && *e != '0'; }
    if (log) fprintf(stderr, "[mesh] dibuja jugador %d (%u v, %u tris) escena %u\n", F.current, m->nv, m->nt, sc);
    static pes6_ge_mesh g, gh, gm, gy, goc, ge, gl;
    int tw = 0, th = 0;
    const uint32_t *px = pes6_mesh_texture(m, &tw, &th);
    g.v = m->v; g.nv = m->nv; g.idx = m->idx; g.nt = m->nt;
    g.px = px; g.tw = tw; g.th = th;
    g.tex_hash = px == m->tex_px ? m->tex_hash : 0;
    g.alpha = m->alpha; g.atest_ref = m->atest_ref; g.blend = m->blend;
    g.line_layer = g.ground_decal = g.bilinear = g.sky = g.ad_anim = 0;
    g.unlit = 0;
    g.hair = NULL; g.morph = m->morph; g.morph_uid = m->morph_uid; memcpy(g.part, m->part, sizeof g.part);
    const pes6_ge_mesh **tail = &g.hair;
    static int pelo = -1;
    if (pelo < 0) { const char *e = getenv("PES6_PELO"); pelo = !(e && *e == '0'); }
    if (m->hair && pelo) {                /* el pelo del mismo jugador, con su atlas */
        int hw = 0, hh = 0;
        const uint32_t *hpx = pes6_mesh_texture(m->hair, &hw, &hh);
        if (hpx) {
            gh.v = m->hair->v; gh.nv = m->hair->nv; gh.idx = m->hair->idx; gh.nt = m->hair->nt;
            gh.morph = NULL; memset(gh.part, 0, sizeof gh.part); gh.px = hpx; gh.tex_hash = hpx == m->hair->tex_px ? m->hair->tex_hash : 0; gh.tw = hw; gh.th = hh;
            gh.alpha = 1; gh.atest_ref = m->hair->atest_ref; gh.blend = m->hair->blend;
            gh.line_layer = gh.ground_decal = gh.bilinear = gh.sky = gh.ad_anim = 0;
            gh.unlit = 0;                        /* pelo iluminado como la cara: coincide con el pelo pintado del atlas */
            gh.hair = NULL;
            *tail = &gh; tail = &gh.hair;
        }
    }
    if (m->mouth) {                       /* dientes/boca interior, con su textura y morphs */
        int mw2 = 0, mh2 = 0;
        const uint32_t *mpx = pes6_mesh_texture(m->mouth, &mw2, &mh2);
        if (mpx) {
            memset(&gm, 0, sizeof gm);
            gm.v = m->mouth->v; gm.nv = m->mouth->nv;
            gm.idx = m->mouth->idx; gm.nt = m->mouth->nt;
            gm.morph = m->mouth->morph; gm.morph_uid = m->mouth->morph_uid; gm.px = mpx; gm.tex_hash = mpx == m->mouth->tex_px ? m->mouth->tex_hash : 0; gm.tw = mw2; gm.th = mh2;
            gm.alpha = m->mouth->alpha; gm.atest_ref = m->mouth->atest_ref;
            gm.blend = m->mouth->blend;
            gm.hair = NULL;
            *tail = &gm; tail = &gm.hair;
        }
    }
    if (m->eyes) {                        /* globos oculares comunes, con eye_sclera */
        int ew = 0, eh = 0;
        const uint32_t *epx = pes6_mesh_texture(m->eyes, &ew, &eh);
        if (epx) {
            memset(&gy, 0, sizeof gy);
            gy.v = m->eyes->v; gy.nv = m->eyes->nv;
            gy.idx = m->eyes->idx; gy.nt = m->eyes->nt;
            gy.morph = m->eyes->morph; gy.morph_uid = m->eyes->morph_uid; gy.px = epx; gy.tex_hash = epx == m->eyes->tex_px ? m->eyes->tex_hash : 0; gy.tw = ew; gy.th = eh;
            gy.alpha = m->eyes->alpha; gy.atest_ref = m->eyes->atest_ref;
            gy.blend = m->eyes->blend;
            {
                float uv[4];
                pes6_ge_face_eye_uv_get(uv);
                gy.eye_uv = 1;
                gy.eye_scale[0] = uv[0]; gy.eye_scale[1] = uv[1];
                gy.eye_off[0] = uv[2]; gy.eye_off[1] = uv[3];
                memcpy(gy.eye_dens, m->eyes->eye_dens, sizeof gy.eye_dens);
            }
            gy.hair = NULL;
            *tail = &gy; tail = &gy.hair;
        }
    }
    /* piezas del ojo del FMDL PES 2021: oclusion (alfa sobre el globo), eyeline humedo y
     * pestañas con su textura real; cada una lleva sus morphs de parpado. */
    if (m->eyeoccl) {
        int ow = 0, oh = 0;
        const uint32_t *opx = pes6_mesh_texture(m->eyeoccl, &ow, &oh);
        if (opx) {
            memset(&goc, 0, sizeof goc);
            goc.v = m->eyeoccl->v; goc.nv = m->eyeoccl->nv;
            goc.idx = m->eyeoccl->idx; goc.nt = m->eyeoccl->nt;
            goc.morph = m->eyeoccl->morph; goc.morph_uid = m->eyeoccl->morph_uid; goc.px = opx; goc.tex_hash = opx == m->eyeoccl->tex_px ? m->eyeoccl->tex_hash : 0; goc.tw = ow; goc.th = oh;
            goc.alpha = m->eyeoccl->alpha; goc.atest_ref = m->eyeoccl->atest_ref;
            goc.blend = m->eyeoccl->blend;
            goc.hair = NULL;
            *tail = &goc; tail = &goc.hair;
        }
    }
    if (m->eyeline) {
        int lw = 0, lh = 0;
        const uint32_t *lpx = pes6_mesh_texture(m->eyeline, &lw, &lh);
        if (lpx) {
            memset(&ge, 0, sizeof ge);
            ge.v = m->eyeline->v; ge.nv = m->eyeline->nv;
            ge.idx = m->eyeline->idx; ge.nt = m->eyeline->nt;
            ge.morph = m->eyeline->morph; ge.morph_uid = m->eyeline->morph_uid; ge.px = lpx; ge.tex_hash = lpx == m->eyeline->tex_px ? m->eyeline->tex_hash : 0; ge.tw = lw; ge.th = lh;
            ge.alpha = m->eyeline->alpha; ge.atest_ref = m->eyeline->atest_ref;
            ge.blend = m->eyeline->blend;
            ge.hair = NULL;
            *tail = &ge; tail = &ge.hair;
        }
    }
    if (m->eyelash) {
        int sw = 0, sh = 0;
        const uint32_t *spx = pes6_mesh_texture(m->eyelash, &sw, &sh);
        if (spx) {
            memset(&gl, 0, sizeof gl);
            gl.v = m->eyelash->v; gl.nv = m->eyelash->nv;
            gl.idx = m->eyelash->idx; gl.nt = m->eyelash->nt;
            gl.morph = m->eyelash->morph; gl.morph_uid = m->eyelash->morph_uid; gl.px = spx; gl.tex_hash = spx == m->eyelash->tex_px ? m->eyelash->tex_hash : 0; gl.tw = sw; gl.th = sh;
            gl.alpha = m->eyelash->alpha; gl.atest_ref = m->eyelash->atest_ref;
            gl.blend = m->eyelash->blend;
            gl.hair = NULL;
            *tail = &gl; tail = &gl.hair;
        }
    }
    (void)tail;
    return &g;
}

int pes6_faces_current(void) { return F.current; }

void pes6_faces_init(void) {
    const char *log = getenv("PES6_FACE_LOG");
    F.log = log && *log >= '1' && *log <= '9' ? *log - '0' : 0;
    F.look_dump = getenv("PES6_LOOK_DUMP") != NULL;
    const char *near = getenv("PES6_FACE_NEAR");     /* measured: 0.25-1.5 in play, 2-14 in close-ups */
    F.near = near && *near ? (float)atof(near) : 1.75f;
    psp_hook_model_render = faces_model_render;
    psp_hook_model_render_attached = faces_model_render_attached;
    psp_hook_model_morph = faces_model_morph;
    pes6_ge_set_tex_swap(faces_swap);
    pes6_ge_set_mesh(faces_mesh);
}
