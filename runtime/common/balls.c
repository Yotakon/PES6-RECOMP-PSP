/* PES6PORT -- balones: solo assets nativos, <raiz>/assets/balls/<nombre>.p6m (formato P6M).
 *
 * En 0_text.afs las entradas 0-48 son los balones del juego (BSERV: 49 entradas, 38 no es balon;
 * para el balon b (0-18) la entrada 2b es el modelo y 2b+1 la textura; desde 39 el modelo es la
 * impar y la textura la par). El juego lee el modelo y la textura del balon elegido al cargar el
 * partido.
 *
 * El balon P6M elegido (con su textura embebida) se sirve para todas las entradas mediante la tabla
 * en memoria de 0_text.afs (kserv.c): el motor del juego recibe su propio balon 0 como sustituto y
 * la textura convertida del P6M; el GE dibuja la malla P6M en lugar de las tiras del balon 0. La
 * eleccion se guarda en balls/last.txt; sin el, el primer P6M por orden alfabetico. No se leen PNG
 * ni map.txt de mods. */
#include "balls.h"

#include "afs_mods.h"
#include "ball3d.h"
#include "balltex.h"
#include "ge.h"
#include "kserv.h"
#include "p6m.h"

#include <psprecomp/hle.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define BALL_ENTRIES 49
#define NOT_A_BALL   38
#define VLBN_MODEL(i)   (0x00D00000u + (uint32_t)(i) * 0x400u)
#define VLBN_TEXTURE(i) (VLBN_MODEL(i) + 0x200u)
#define MAX_FILE        (16u * 1024u * 1024u)   /* los P6M de balon miden hasta ~4,3 MB */
#define MAX_BALLS 64

/* Malla P6M dibujada por el GE en lugar del balon 0 del juego (que hace de sustituto). Se
 * construye una vez por balon y se conserva: el hilo del GE puede leerla al cambiar de balon. */
typedef struct {
    pes6_ge_mesh mesh;
    float *v;
    uint32_t *idx, *px;
    uint32_t nh, hash[512];          /* las tiras del modelo sustituto, en orden de dibujo */
} pcmesh;

typedef struct {
    char name[64];
    pcmesh *pc;
    char model[1200];
    uint32_t model_lbn, model_len, tex_len;
} ball;

static struct {
    char root[600];
    ball b[MAX_BALLS];
    int n, sel, applied;             /* -1: el del juego */
} B;

/* La entrada del modelo del balon N del juego (0-23). */
static int game_model_entry(int n) { return n < 19 ? 2 * n : 39 + 2 * (n - 19); }
static int is_model_entry(int e) { return (e < NOT_A_BALL && (e & 1) == 0) || (e > NOT_A_BALL && (e & 1) == 1); }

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

static int cmp_nombre(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

static void balls_root(const char *root, char out[700]) {
    snprintf(out, 700, "%s", root && *root ? root : ".");
    size_t n = strlen(out);
    while (n > 1 && out[n - 1] == '/') out[--n] = 0;
    if (n > 5 && !strcmp(out + n - 5, "/mods")) out[n - 5] = 0;
    else if (!strcmp(out, "mods")) snprintf(out, 700, ".");
}

/* Assets nativos de balon: <raiz>/assets/balls/<nombre>.p6m, al mismo nivel que assets/stadiums
 * y assets/heads. */
static void scan_native(const char *root) {
    char shared[700];
    balls_root(root, shared);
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
        char path[1000];
        snprintf(path, sizeof path, "%s/%s", dir, names[k]);
        if (!exists(path) || !is_p6m_file(path)) {
            fprintf(stderr, "[balls] nativo %s: no es un P6M valido\n", path);
            continue;
        }
        ball *b = &B.b[B.n++];
        memset(b, 0, sizeof *b);
        snprintf(b->name, sizeof b->name, "%s", names[k]);
        char *dot = strrchr(b->name, '.');
        if (dot) *dot = 0;
        snprintf(b->model, sizeof b->model, "%s", path);
        added++;
    }
    if (added) fprintf(stderr, "[balls] %d balon(es) P6M nativo(s) en %s\n", added, dir);
}

int pes6_balls_count(void) { return B.n; }
const char *pes6_balls_name(void) { return B.sel >= 0 && B.sel < B.n ? B.b[B.sel].name : NULL; }

const char *pes6_balls_p6m_path(void) {
    if (B.sel < 0 || B.sel >= B.n) return NULL;
    const ball *b = &B.b[B.sel];
    return b->model[0] && is_p6m_file(b->model) ? b->model : NULL;
}

void pes6_balls_debug(const char *line) {
    fprintf(stderr, "[balls] %s\n", line ? line : "");
}

void pes6_balls_init(const char *root) {
    memset(&B, 0, sizeof B);
    B.sel = B.applied = -1;
    snprintf(B.root, sizeof B.root, "%s", root && *root ? root : ".");
    const char *off = getenv("PES6_BALLS");
    if (off && *off == '0') { pes6_balls_debug("PES6_BALLS=0: balls off"); return; }
    scan_native(root);
    if (!B.n) { pes6_balls_debug("no hay assets/balls/*.p6m"); return; }
    B.sel = 0;
    char shared[700], path[1000];
    balls_root(B.root, shared);
    snprintf(path, sizeof path, "%s/assets/balls/last.txt", shared);
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(path, sizeof path, "%s/balls/last.txt", B.root);
        f = fopen(path, "r");
    }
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

/* ge.c pregunta por cada tira del balon del juego: la primera tira del sustituto dibuja la malla
 * P6M y el resto se oculta. */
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

/* Malla P6M del balon: su geometria y la textura embebida, y el radio del modelo sustituto. */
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
    m->px = p6m_tex_bytes(data, len, &tw, &th);
    if (m->px) m->px = tex_cap_ball(m->px, tw, th, &tw, &th);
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

/* El modelo y la textura del balon i: leer el P6M, preparar la previa y la malla de la GE, y
 * apuntar la tabla de 0_text.afs al modelo del balon 0 del juego y a la textura convertida. */
static int serve(int i) {
    ball *b = &B.b[i];
    long l = 0;
    uint8_t *pc = read_all(b->model, &l);
    if (!pc || l < 4 || memcmp(pc, "P6M ", 4) || l > (long)MAX_FILE) {
        fprintf(stderr, "[balls] \"%s\": no es un P6M valido\n", b->name);
        free(pc);
        return 0;
    }
    const uint32_t pclen = (uint32_t)l;
    int64_t off = 0;
    uint32_t gm_len = 0;
    uint8_t *model = NULL;
    uint32_t mlen = 0;
    if (!pes6_afs_entry_extent("0_text", game_model_entry(0), &off, &gm_len) || !gm_len || gm_len > MAX_FILE) {
        fprintf(stderr, "[balls] \"%s\": no se encontro el balon 0 del juego\n", b->name);
        free(pc);
        return 0;
    }
    model = (uint8_t *)malloc(gm_len);
    if (!model || psp_io_disc_read("PSP_GAME/USRDIR/0_text.afs", off, model, gm_len) != 0) {
        free(model); free(pc);
        return 0;
    }
    mlen = gm_len;
    uint8_t *tex = NULL;
    uint32_t tlen = 0;
    int w = 0, h = 0;
    uint32_t *px = p6m_tex_bytes(pc, pclen, &w, &h);
    if (px) {
        if (!pes6_balltex_from_px(px, w, h, &tex, &tlen)) tlen = 0;
        free(px);
    }
    const int ok = mlen && tlen && tlen <= MAX_FILE;
    pes6_ball3d_init(ok ? pc : NULL, ok ? pclen : 0);
    __atomic_store_n(&g_pc_active, NULL, __ATOMIC_RELEASE);
    if (ok) {
        pcmesh *m = make_p6m_mesh(b, pc, pclen, model, mlen);
        pes6_ge_set_ball(ball_hook);
        __atomic_store_n(&g_pc_active, m, __ATOMIC_RELEASE);
        fprintf(stderr, "[balls] \"%s\": %s\n", b->name,
                m ? "P6M nativo dibujado por la GE" : "no se pudo construir la malla P6M");
    }
    if (ok) {
        const int64_t afs = psp_io_disc_lbn("PSP_GAME/USRDIR/0_text.afs");
        int good = afs >= 0;
        b->model_lbn = good ? (uint32_t)(afs + off / 2048) : 0;
        b->model_len = mlen;
        b->tex_len = tlen;
        good = good && psp_io_disc_virtual(VLBN_TEXTURE(i), tex, tlen) == 0;
        if (!good) {
            b->model_len = b->tex_len = 0;
            fprintf(stderr, "[balls] \"%s\": no se pudo servir la textura\n", b->name);
        }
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
        fprintf(stderr, "[balls] \"%s\": P6M no usable\n", B.b[i].name);
        B.sel = B.applied;
        return;
    }
    if (i < 0) {
        __atomic_store_n(&g_pc_active, NULL, __ATOMIC_RELEASE);
        pes6_ball3d_init(NULL, 0);
    }
    for (int e = 0; e < BALL_ENTRIES; e++) {
        if (e == NOT_A_BALL) continue;
        const int m = is_model_entry(e);
        const uint32_t lbn = i < 0 ? 0 : m ? B.b[i].model_lbn : VLBN_TEXTURE(i);
        const uint32_t len = i < 0 ? 0 : m ? B.b[i].model_len : B.b[i].tex_len;
        if (!pes6_kserv_toc_point(e, lbn, len)) return;       /* la tabla del juego aun no esta */
    }
    B.applied = i;
    char shared[700], path[1000];
    balls_root(B.root, shared);
    snprintf(path, sizeof path, "%s/assets/balls/last.txt", shared);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", pes6_balls_name() ? pes6_balls_name() : ""); fclose(f); }
    pes6_balls_debug(pes6_balls_name() ? pes6_balls_name() : "los balones del juego");
}
