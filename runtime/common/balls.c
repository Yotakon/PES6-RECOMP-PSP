/* PES6PORT -- balls (docs/45): balls/map.txt of the mods folder, Kitserver 6's ballserver map.
 *
 * In 0_text.afs the entries 0-48 are the game's balls, laid out as BSERV (NUM_BALL_FILES 49,
 * NOT_A_BALL_FILE 38): for ball b (0-18) entry 2b is the model and 2b+1 the texture; 38 is not a
 * ball; from 39 on the model is the odd entry and the texture the even one. 24 balls. The game
 * reads the model and the texture of the ball chosen in the options when the match loads, so a mod
 * ball is served by pointing those entries at the mod's files (afs_mods.c, over the image in memory
 * or at a virtual extent, docs/48).
 *
 *   balls/map.txt   "Nombre","modelo","textura"      (# comments)
 *   model   "@N" (the game's own model of ball N, 0-23) or a .bin in balls/mdl/
 *   texture a PNG, or a .bin in balls/ (tools/balls/pes6_balls.py build turns a PNG into it)
 *
 * Every line is a ball of the strip screen's selector. The chosen one is served for all 48 entries,
 * through the game's table of 0_text.afs in memory (kserv.c), so it can change between matches. The
 * choice is kept in balls/last.txt; without it, the first line.
 */
#include "balls.h"

#include "afs_mods.h"
#include "balltex.h"
#include "kserv.h"
#include "ball3d.h"
#include "p6m.h"
#include "ge.h"
#include "png.h"

#include <psprecomp/hle.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define BALL_ENTRIES 49
#define NOT_A_BALL   38
#define GAME_BALLS   24

#define MAX_BALLS 64
#define VLBN_MODEL(i)   (0x00D00000u + (uint32_t)(i) * 0x400u)
#define VLBN_TEXTURE(i) (VLBN_MODEL(i) + 0x200u)
#define MAX_FILE        (0x200u * 2048u)

/* A PC ball model drawn by the GE in place of the game's ball 0 (which stands in for it). Built once per
 * ball and kept: the GE thread may still be reading it when another ball is chosen. */
typedef struct {
    pes6_ge_mesh mesh;
    float *v;
    uint32_t *idx, *px;
    uint32_t nh, hash[512];          /* the strips of the stand-in model, in drawing order */
} pcmesh;

typedef struct {
    char name[48];
    pcmesh *pc;
    int  game_model;                 /* >= 0: "@N"; -1: the file in model */
    char model[512];
    char texture[512];
    uint32_t model_lbn, model_len, tex_len;      /* model_len 0: not served yet */
} ball;

static struct {
    char root[600], log_path[600];
    ball b[MAX_BALLS];
    int n, sel, applied;             /* -1: the game's own */
} B;

/* The model entry of the game's ball N (0-23). */
static int game_model_entry(int n) { return n < 19 ? 2 * n : 39 + 2 * (n - 19); }

static int is_model_entry(int e) { return (e < NOT_A_BALL && (e & 1) == 0) || (e > NOT_A_BALL && (e & 1) == 1); }

/* "a","b","c" into up to max fields (the line is modified). 0 for a comment or a line without the
 * three quoted fields of Kitserver's map. */
static int quoted(char *line, char **out, int max) {
    int n = 0;
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '#' || *p == '\r' || *p == '\n' || *p == 0) return 0;
    while (n < max) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p != '"') break;
        char *a = ++p;
        char *b = strchr(p, '"');
        if (!b) break;
        *b = 0;
        out[n++] = a;
        p = b + 1;
    }
    return n;
}

/* The whole file, malloc'd, or NULL. */
static uint8_t *read_all(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    *len = ftell(f);
    if (*len <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *d = (uint8_t *)malloc((size_t)*len);
    if (d && fread(d, 1, (size_t)*len, f) != (size_t)*len) { free(d); d = NULL; }
    fclose(f);
    return d;
}

static int ends_with(const char *s, const char *tail) {
    const size_t n = strlen(s), m = strlen(tail);
    return n >= m && !strcmp(s + n - m, tail);
}

static int exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

static int is_p6m_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char h[4] = "";
    const int ok = fread(h, 1, 4, f) == 4 && !memcmp(h, "P6M ", 4);
    fclose(f);
    return ok;
}

/* A path from the map: separators as on the disc, and a PNG/BMP texture is the .bin it was built
 * into (tools/balls/pes6_balls.py build), because the game reads its own texture format. */
static int resolve(const char *root, const char *sub, const char *file, char *out, size_t cap) {
    char rel[400];
    snprintf(rel, sizeof rel, "%s", file);
    for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
    if (*sub && !strncasecmp(rel, sub, strlen(sub))) sub = "";     /* "mdl/x.bin" as well as "x.bin" */
    snprintf(out, cap, "%s/balls/%s%s", root, sub, rel);
    if (exists(out)) return 1;
    const size_t n = strlen(out);
    if (n > 4 && (!strcasecmp(out + n - 4, ".png") || !strcasecmp(out + n - 4, ".bmp"))) {
        snprintf(out + n - 4, cap - (n - 4), ".bin");
        if (exists(out)) return 1;
    }
    return 0;
}

static int cmp_nombre(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

/* Assets nativos de balon: <raiz>/assets/balls/<nombre>.p6m, al mismo nivel que
 * assets/stadiums y assets/heads. Se anaden a la lista del selector delante de los mods
 * heredados de balls/map.txt; no necesitan map.txt ni carpeta mods/. */
static void scan_native(const char *root) {
    char shared[700];
    snprintf(shared, sizeof shared, "%s", root);
    size_t n = strlen(shared);
    while (n > 1 && shared[n - 1] == '/') shared[--n] = 0;
    if (n > 5 && !strcmp(shared + n - 5, "/mods")) shared[n - 5] = 0;
    else if (!strcmp(shared, "mods")) snprintf(shared, sizeof shared, ".");
    char dir[760];
    snprintf(dir, sizeof dir, "%s/assets/balls", shared);
    DIR *d = opendir(dir);
    if (!d) return;
    char names[MAX_BALLS][64];
    int nn = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && nn < MAX_BALLS) {
        const size_t l = strlen(e->d_name);
        if (l <= 4 || l >= sizeof names[0] || strcasecmp(e->d_name + l - 4, ".p6m")) continue;
        snprintf(names[nn++], sizeof names[0], "%s", e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)nn, sizeof names[0], cmp_nombre);
    int added = 0;
    for (int k = 0; k < nn && B.n < MAX_BALLS; k++) {
        char path[900];
        snprintf(path, sizeof path, "%s/%s", dir, names[k]);
        if (!exists(path) || !is_p6m_file(path)) {
            fprintf(stderr, "[balls] nativo %s: no es un P6M valido\n", path);
            continue;
        }
        ball *b = &B.b[B.n];
        memset(b, 0, sizeof *b);
        b->game_model = -1;
        snprintf(b->name, sizeof b->name, "%s", names[k]);
        char *dot = strrchr(b->name, '.');
        if (dot) *dot = 0;
        snprintf(b->model, sizeof b->model, "%s", path);
        b->texture[0] = 0;                 /* P6M autosuficiente */
        B.n++;
        added++;
    }
    if (added) fprintf(stderr, "[balls] %d ball(s) nativos en %s\n", added, dir);
}

int pes6_balls_count(void) { return B.n; }
const char *pes6_balls_name(void) { return B.sel >= 0 && B.sel < B.n ? B.b[B.sel].name : NULL; }

const char *pes6_balls_p6m_path(void) {
    if (B.sel < 0 || B.sel >= B.n) return NULL;
    const ball *b = &B.b[B.sel];
    return b->model[0] && is_p6m_file(b->model) ? b->model : NULL;
}

void pes6_balls_debug(const char *line) {
    fprintf(stderr, "[balls] %s\n", line);        /* pes6.log; ya no se crea balls_log.txt */
}

void pes6_balls_init(const char *root) {
    memset(&B, 0, sizeof B);
    B.sel = B.applied = -1;
    snprintf(B.root, sizeof B.root, "%s", root);
    {
        const char *off = getenv("PES6_BALLS");
        if (off && *off == '0') { pes6_balls_debug("PES6_BALLS=0: balls off"); return; }
    }
    scan_native(root);
    char path[700];
    snprintf(path, sizeof path, "%s/balls/map.txt", root);
    FILE *f = fopen(path, "r");
    if (!f) pes6_balls_debug("no balls/map.txt");
    char line[1024];
    while (f && B.n < MAX_BALLS && fgets(line, sizeof line, f)) {
        char *fd[3];
        char *text = strncmp(line, "\xEF\xBB\xBF", 3) ? line : line + 3;   /* UTF-8 BOM (Notepad) */
        if (quoted(text, fd, 3) < 3 || !fd[0][0]) continue;
        ball *b = &B.b[B.n];
        memset(b, 0, sizeof *b);
        b->game_model = -1;
        if (fd[1][0] == '@') {
            char *end;
            const long n = strtol(fd[1] + 1, &end, 10);
            if (*end || n < 0 || n >= GAME_BALLS) {
                fprintf(stderr, "[balls] model \"%s\": use @0 to @%d\n", fd[1], GAME_BALLS - 1);
                continue;
            }
            b->game_model = (int)n;
        } else if (!resolve(root, "mdl/", fd[1], b->model, sizeof b->model)) {
            fprintf(stderr, "[balls] model not found: %s/balls/mdl/%s\n", root, fd[1]);
            char why[600];
            snprintf(why, sizeof why, "model not found: balls/mdl/%s", fd[1]);
            pes6_balls_debug(why);
            continue;
        }
        if (!resolve(root, "", fd[2], b->texture, sizeof b->texture)) {
            if (exists(b->model) && is_p6m_file(b->model)) {
                b->texture[0] = 0;             /* P6M autosuficiente; PNG externo es opcional */
            } else {
                fprintf(stderr, "[balls] texture not found: %s/balls/%s\n", root, fd[2]);
                char why[600];
                snprintf(why, sizeof why, "texture not found: balls/%s", fd[2]);
                pes6_balls_debug(why);
                continue;
            }
        }
        snprintf(b->name, sizeof b->name, "%s", fd[0]);
        B.n++;
    }
    if (f) { fclose(f); fprintf(stderr, "[balls] %d ball(s) in the map\n", B.n); }
    if (!B.n) return;
    B.sel = 0;
    snprintf(path, sizeof path, "%s/balls/last.txt", root);
    f = fopen(path, "r");
    if (f) {
        char last[64] = "";
        if (fgets(last, sizeof last, f)) last[strcspn(last, "\r\n")] = 0;
        fclose(f);
        if (!last[0]) B.sel = -1;
        for (int i = 0; i < B.n; i++)
            if (!strcmp(B.b[i].name, last)) B.sel = i;
    }
}

void pes6_balls_step(int dir) {
    if (!B.n) return;
    B.sel = (B.sel + 1 + (dir > 0 ? 1 : B.n)) % (B.n + 1) - 1;
}

static pcmesh *volatile g_pc_active;

/* ge.c asks for each strip of the game's ball model: the first strip of the stand-in draws the PC mesh and the
 * rest are hidden. */
static int ball_hook(uint32_t vaddr, uint32_t count, const pes6_ge_mesh **mesh) {
    pcmesh *pc = __atomic_load_n(&g_pc_active, __ATOMIC_ACQUIRE);
    if (!pc || count < 3) return 0;
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(vaddr, 42);
    if (!p) return 0;
    uint32_t h = 2166136261u;
    for (int k = 0; k < 42; k++) h = (h ^ p[k]) * 16777619u;
    for (uint32_t i = 0; i < pc->nh; i++)
        if (pc->hash[i] == h) { *mesh = i == 0 ? &pc->mesh : NULL; return 1; }
    return 0;
}

/* The mesh of a PC model: from the model's bytes, the stand-in's strips and the PNG. */
static pcmesh *make_pc(ball *b, const uint8_t *pcmodel, uint32_t pclen, const uint8_t *stand, uint32_t standlen) {
    if (b->pc) return b->pc;
    if (!ends_with(b->texture, ".png") && !ends_with(b->texture, ".PNG")) return NULL;
    pcmesh *m = (pcmesh *)calloc(1, sizeof *m);
    if (!m) return NULL;
    float radius = 90.0f;
    int w = 0, h = 0;
    m->nh = (uint32_t)pes6_ball3d_prim_hashes(stand, standlen, m->hash, 512, &radius);
    uint32_t nv = 0, nt = 0;
    m->px = pes6_png_load(b->texture, &w, &h);
    if (!m->nh || !m->px || !pes6_ball3d_pc_mesh(pcmodel, pclen, radius, &m->v, &nv, &m->idx, &nt)) {
        free(m->px); free(m->v); free(m->idx); free(m);
        return NULL;
    }
    m->mesh.v = m->v; m->mesh.nv = nv; m->mesh.idx = m->idx; m->mesh.nt = nt;
    m->mesh.px = m->px; m->mesh.tw = w; m->mesh.th = h;
    m->mesh.scale = 1.0f / 32768.0f;
    b->pc = m;
    return m;
}

/* Texels embebidos en un P6M (RGBA8 lineal -> 0xAABBGGRR), o NULL. */
static uint32_t *p6m_tex_bytes(const uint8_t *data, uint32_t len, int *w, int *h) {
    p6m_model M;
    char err[128] = "";
    if (p6m_model_load(data, len, &M, err, sizeof err) != 0) return NULL;
    int ti = -1;
    for (uint32_t i = 0; i < M.nmats && ti < 0; i++)
        if (M.mats[i].tex >= 0) ti = M.mats[i].tex;
    if (ti < 0) for (uint32_t i = 0; i < M.ntex && ti < 0; i++) ti = (int)i;
    uint32_t *px = NULL;
    if (ti >= 0 && (uint32_t)ti < M.ntex && M.tex[ti].data && M.tex[ti].w > 0 && M.tex[ti].h > 0) {
        const p6m_tex *t = &M.tex[ti];
        px = malloc((size_t)t->w * t->h * sizeof *px);
        if (px) {
            for (int i = 0; i < t->w * t->h; i++) {
                const uint8_t *c = t->data + (size_t)i * 4;
                px[i] = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
            }
            *w = t->w; *h = t->h;
        }
    }
    p6m_model_free(&M);
    return px;
}

static uint32_t *tex_cap_ball(uint32_t *px, int tw, int th, int *w, int *h) {
    if (!px || (tw <= 512 && th <= 512)) { *w = tw; *h = th; return px; }
    const int nw = tw > th ? 512 : (int)((long)tw * 512 / th);
    const int nh = th >= tw ? 512 : (int)((long)th * 512 / tw);
    uint32_t *sm = malloc((size_t)nw * nh * sizeof *sm);
    if (!sm) { free(px); return NULL; }
    for (int y = 0; y < nh; y++)
        for (int x = 0; x < nw; x++)
            sm[y * nw + x] = px[(size_t)((long)y * th / nh) * tw + (long)x * tw / nw];
    free(px);
    *w = nw; *h = nh;
    return sm;
}

/* Balon P6M: la geometria del P6M y su textura; la puerta abierta de balones permite que un
 * PNG externo del mapa sustituya a la textura embebida (mayor resolucion o cambiar solo textura). */
static pcmesh *make_p6m_mesh(ball *b, const uint8_t *data, uint32_t len,
                             const uint8_t *stand, uint32_t standlen) {
    if (b->pc) return b->pc;
    p6m_model M;
    char err[128] = "";
    if (p6m_model_load(data, len, &M, err, sizeof err) != 0) return NULL;
    pcmesh *m = (pcmesh *)calloc(1, sizeof *m);
    if (!m) { p6m_model_free(&M); return NULL; }
    float radius = 90.0f;
    m->nh = (uint32_t)pes6_ball3d_prim_hashes(stand, standlen, m->hash, 512, &radius);
    int tw = 0, th = 0;
    const int ext_png = ends_with(b->texture, ".png") || ends_with(b->texture, ".PNG");
    if (ext_png) m->px = pes6_png_load(b->texture, &tw, &th);
    if (m->px) m->px = tex_cap_ball(m->px, tw, th, &tw, &th);
    if (!m->px) {
        m->px = p6m_tex_bytes(data, len, &tw, &th);
        if (m->px) m->px = tex_cap_ball(m->px, tw, th, &tw, &th);
    }
    const uint32_t nv = M.nv, nt = M.nt;
    m->v = nv ? malloc((size_t)nv * 8 * sizeof(float)) : NULL;
    m->idx = nt ? malloc((size_t)nt * 3 * sizeof(uint32_t)) : NULL;
    if (!m->nh || !m->px || !m->v || !m->idx || !M.pos || !M.uv || !M.nrm) {
        free(m->px); free(m->v); free(m->idx); free(m); p6m_model_free(&M); return NULL;
    }
    for (uint32_t i = 0; i < nv; i++) {
        float *o = m->v + (size_t)i * 8;
        o[0] = M.pos[3*i]; o[1] = M.pos[3*i+1]; o[2] = M.pos[3*i+2];
        o[3] = M.uv[2*i]; o[4] = M.uv[2*i+1];
        o[5] = M.nrm[3*i]; o[6] = M.nrm[3*i+1]; o[7] = M.nrm[3*i+2];
    }
    memcpy(m->idx, M.idx, (size_t)nt * 3 * sizeof(uint32_t));
    p6m_model_free(&M);
    m->mesh.v = m->v; m->mesh.nv = nv; m->mesh.idx = m->idx; m->mesh.nt = nt;
    m->mesh.px = m->px; m->mesh.tw = tw; m->mesh.th = th;
    m->mesh.scale = 1.0f / 32768.0f;
    b->pc = m;
    return m;
}

/* The model and texture of ball i: read, shown in the preview, and put in virtual sectors. */
static int serve(int i) {
    ball *b = &B.b[i];
    uint8_t *model = NULL, *tex = NULL;
    uint32_t mlen = 0, tlen = 0;
    int64_t off = 0;
    int gm = b->game_model;                 /* the game's model served for it, -1: the file */
    uint8_t *pc = NULL;                     /* modelo PC o P6M: la previa/GE lo dibuja en su lugar */
    uint32_t pclen = 0;
    int is_p6m = 0;
    if (gm < 0) {
        long l = 0;
        model = read_all(b->model, &l);
        if (model && l > 0 && l >= 4 && !memcmp(model, "P6M ", 4)) {
            pc = model; pclen = (uint32_t)l; model = NULL; is_p6m = 1;
            gm = 0;                         /* el motor del juego usa su balon 0; la GE dibuja el P6M */
            fprintf(stderr, "[balls] \"%s\": modelo P6M, la GE lo dibuja en lugar del balon 0\n", b->name);
        } else if (model && l <= (long)MAX_FILE && pes6_ball3d_is_pc(model, (uint32_t)l)) {
            pc = model; pclen = (uint32_t)l; model = NULL;
            gm = 0;                         /* the game's own ball 0 stands in: it cannot read the PC format */
            fprintf(stderr, "[balls] \"%s\": PC model, the preview uses it and the game keeps its ball 0 shape\n", b->name);
        } else if (model && l <= (long)MAX_FILE) mlen = (uint32_t)l;
    }
    if (gm >= 0) {
        uint32_t len = 0;
        if (pes6_afs_entry_extent("0_text", game_model_entry(gm), &off, &len) && len && len <= MAX_FILE) {
            model = (uint8_t *)malloc(len);
            if (model && psp_io_disc_read("PSP_GAME/USRDIR/0_text.afs", off, model, len) == 0) mlen = len;
        }
    }
    const int png = b->texture[0] && (ends_with(b->texture, ".png") || ends_with(b->texture, ".PNG"));
    if (png) {
        if (!pes6_balltex_from_png(b->texture, &tex, &tlen)) tlen = 0;
    } else if (b->texture[0]) {
        long l = 0;
        tex = read_all(b->texture, &l);
        if (tex) tlen = (uint32_t)l;
    }
    if (is_p6m && !tlen) {               /* P6M autosuficiente: textura embebida para el AFS del juego */
        int w = 0, h = 0;
        uint32_t *px = p6m_tex_bytes(pc, pclen, &w, &h);
        if (px) {
            if (!pes6_balltex_from_px(px, w, h, &tex, &tlen)) tlen = 0;
            free(px);
        }
    }
    int ok = mlen && tlen && tlen <= MAX_FILE;
    pes6_ball3d_init(ok && (png || is_p6m || b->texture[0]) ? (pc ? pc : model) : NULL,
                     pc ? pclen : mlen, b->texture[0] ? b->texture : NULL);
    __atomic_store_n(&g_pc_active, NULL, __ATOMIC_RELEASE);
    if (ok && pc) {
        pcmesh *m = is_p6m ? make_p6m_mesh(b, pc, pclen, model, mlen)
                           : make_pc(b, pc, pclen, model, mlen);
        pes6_ge_set_ball(ball_hook);
        __atomic_store_n(&g_pc_active, m, __ATOMIC_RELEASE);
        fprintf(stderr, "[balls] \"%s\": %s\n", b->name,
                m ? (is_p6m ? "P6M mesh drawn by the GE" : "PC mesh drawn by the GE") : "the mesh could not be built");
    }
    if (ok && !b->model_len) {
        if (gm >= 0) {
            const int64_t afs = psp_io_disc_lbn("PSP_GAME/USRDIR/0_text.afs");
            ok = afs >= 0;
            b->model_lbn = (uint32_t)(afs + off / 2048);
        } else {
            b->model_lbn = VLBN_MODEL(i);
            ok = psp_io_disc_virtual(b->model_lbn, model, mlen) == 0;
        }
        ok = ok && psp_io_disc_virtual(VLBN_TEXTURE(i), tex, tlen) == 0;
        if (ok) { b->model_len = mlen; b->tex_len = tlen; }
    }
    free(model);
    free(pc);
    free(tex);
    return ok;
}

void pes6_balls_apply(void) {
    if (B.sel == B.applied) return;
    const int i = B.sel;
    if (i >= 0 && !serve(i)) {
        fprintf(stderr, "[balls] \"%s\": model or texture not usable\n", B.b[i].name);
        B.sel = B.applied;
        return;
    }
    if (i < 0) { __atomic_store_n(&g_pc_active, NULL, __ATOMIC_RELEASE); pes6_ball3d_init(NULL, 0, NULL); }
    for (int e = 0; e < BALL_ENTRIES; e++) {
        if (e == NOT_A_BALL) continue;
        const int m = is_model_entry(e);
        const uint32_t lbn = i < 0 ? 0 : m ? B.b[i].model_lbn : VLBN_TEXTURE(i);
        const uint32_t len = i < 0 ? 0 : m ? B.b[i].model_len : B.b[i].tex_len;
        if (!pes6_kserv_toc_point(e, lbn, len)) return;       /* the game's table is not there yet */
    }
    B.applied = i;
    char path[700];
    snprintf(path, sizeof path, "%s/balls/last.txt", B.root);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", pes6_balls_name() ? pes6_balls_name() : ""); fclose(f); }
    pes6_balls_debug(pes6_balls_name() ? pes6_balls_name() : "the game's own balls");
}
