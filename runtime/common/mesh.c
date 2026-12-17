/* PES6PORT — carga de caras/pelo P6M nativo (y P6M1 legado; ver mesh.h). */
#include "mesh.h"

#include "p6m.h"
#include "png.h"
#include "playerlist.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    pes6_mesh *m;
    int n, cap;
} mesh_list;

static mesh_list L;

static unsigned char *read_all(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 16) { fclose(f); return NULL; }
    rewind(f);
    unsigned char *p = malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); fclose(f); return NULL; }
    fclose(f);
    *size = (size_t)n;
    return p;
}

/* <nombre>.morf junto al .mesh: "P6MF" u32 version=1, nverts, ngestos=15; por gesto u32 n y n veces
 * (u32 vertice, f32 dx, dy, dz) en las unidades de la malla. Detras, u32 n (lista antigua, n indices)
 * y "PART" con los triangulos de ojos, cuencas y boca. */
static void load_morph(pes6_mesh *m) {
    char path[600];
    snprintf(path, sizeof path, "%s", m->path);
    char *dot = strrchr(path, '.');
    if (!dot) return;
    snprintf(dot, sizeof path - (size_t)(dot - path), ".morf");
    size_t size = 0;
    unsigned char *d = read_all(path, &size);
    if (!d) return;
    uint32_t h[3] = { 0, 0, 0 };
    if (size >= 16) memcpy(h, d + 4, 12);
    float *out = NULL;
    if (size >= 16 && !memcmp(d, "P6MF", 4) && h[0] == 1 && h[1] == m->nv && h[2] == PES6_MORPHS)
        out = calloc((size_t)PES6_MORPHS * m->nv * 3, sizeof *out);
    size_t at = 16;
    for (int t = 0; out && t < PES6_MORPHS; t++) {
        uint32_t n = 0;
        if (at + 4 <= size) memcpy(&n, d + at, 4);
        else { free(out); out = NULL; break; }
        at += 4;
        if (n > (size - at) / 16) { free(out); out = NULL; break; }
        for (uint32_t i = 0; i < n; i++, at += 16) {
            uint32_t v;
            memcpy(&v, d + at, 4);
            if (v < m->nv) memcpy(out + ((size_t)t * m->nv + v) * 3, d + at + 4, 12);
        }
    }
    if (out && at + 4 <= size) {          /* lista antigua (se salta) y piezas */
        uint32_t n = 0, part[3];
        memcpy(&n, d + at, 4);
        at += 4;
        if (n <= (size - at) / 4 && size - at - (size_t)n * 4 >= 16 && !memcmp(d + at + (size_t)n * 4, "PART", 4)) {
            memcpy(part, d + at + (size_t)n * 4 + 4, 12);
            if (part[0] <= m->nt && part[1] <= m->nt - part[0] && part[2] <= m->nt - part[0] - part[1])
                memcpy(m->part, part, 12);
        }
    }
    free(d);
    m->morph = out;
    fprintf(stderr, out ? "[mesh] %s: gestos\n" : "[mesh] %s: .morf no valido\n", path);
}

static uint32_t *texture_cap(uint32_t *px, int tw, int th, int *w, int *h) {
    if (!px || tw <= 512 && th <= 512) { *w = tw; *h = th; return px; }
    const int nw = tw > th ? 512 : (int)((long)tw * 512 / th);
    const int nh = th >= tw ? 512 : (int)((long)th * 512 / tw);
    uint32_t *sm = malloc((size_t)nw * nh * 4);
    if (!sm) { free(px); *w = *h = 0; return NULL; }
    for (int y = 0; y < nh; y++)
        for (int x = 0; x < nw; x++)
            sm[y * nw + x] = px[(size_t)((long)y * th / nh) * tw + (long)x * tw / nw];
    free(px);
    *w = nw; *h = nh;
    return sm;
}

/* P6M nativo: GEOM -> v[8] (x,y,z,u,v,nx,ny,nz), TEX del material -> tex_px, MORPH -> 15 gestos. */
static int fill_from_p6m(const p6m_model *pm, pes6_mesh *m) {
    if (!pm->nv || !pm->nt || !pm->idx || !pm->pos || !pm->nrm || !pm->uv) return -1;
    m->v = malloc((size_t)pm->nv * 8 * sizeof(float));
    m->idx = malloc((size_t)pm->nt * 3 * sizeof(uint32_t));
    if (!m->v || !m->idx) return -1;
    for (uint32_t i = 0; i < pm->nv; i++) {
        float *o = m->v + (size_t)i * 8;
        o[0] = pm->pos[3*i]; o[1] = pm->pos[3*i+1]; o[2] = pm->pos[3*i+2];
        o[3] = pm->uv[2*i]; o[4] = pm->uv[2*i+1];
        o[5] = pm->nrm[3*i]; o[6] = pm->nrm[3*i+1]; o[7] = pm->nrm[3*i+2];
    }
    memcpy(m->idx, pm->idx, (size_t)pm->nt * 3 * sizeof(uint32_t));
    m->nv = pm->nv; m->nt = pm->nt;
    int ti = -1;
    for (uint32_t s = 0; s < pm->nsec && ti < 0; s++) {
        const uint32_t mi = pm->sec[s].mat;
        if (mi < pm->nmats && pm->mats[mi].tex >= 0) ti = pm->mats[mi].tex;
    }
    for (uint32_t i = 0; i < pm->nmats && ti < 0; i++)
        if (pm->mats[i].tex >= 0) ti = pm->mats[i].tex;
    if (ti >= 0 && (uint32_t)ti < pm->ntex && pm->tex[ti].data && pm->tex[ti].w > 0 && pm->tex[ti].h > 0) {
        const p6m_tex *t = &pm->tex[ti];
        int tw = t->w, th = t->h;
        uint32_t *px = malloc((size_t)tw * th * sizeof *px);
        if (px) {
            const uint8_t *q = t->data;
            for (int i = 0; i < tw * th; i++) {
                const uint8_t *c = q + (size_t)i * 4;     /* P6M TEX RGBA8 lineal */
                px[i] = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
            }
            m->tex_px = texture_cap(px, tw, th, &m->tex_w, &m->tex_h);
        }
    }
    if (pm->nmorph && pm->morph) {
        m->morph = calloc((size_t)PES6_MORPHS * m->nv * 3, sizeof(float));
        if (m->morph) {
            for (uint32_t i = 0; i < pm->nmorph && i < 64; i++) {
                const p6m_morph_chan *c = &pm->morph[i];
                int g = (int)i;
                if (!strncmp(c->name, "gesture_", 8)) g = atoi(c->name + 8);
                if (g < 0 || g >= PES6_MORPHS || !c->dv || !c->vidx) continue;
                for (uint32_t k = 0; k < c->count; k++) {
                    const uint32_t v = c->vidx[k];
                    if (v >= m->nv) continue;
                    memcpy(m->morph + ((size_t)g * m->nv + v) * 3, c->dv + (size_t)k * 3, 12);
                }
            }
        }
    }
    if (pm->part[0] + pm->part[1] + pm->part[2] <= m->nt) {
        m->part[0] = pm->part[0]; m->part[1] = pm->part[1]; m->part[2] = pm->part[2];
    }
    return 0;
}

int pes6_mesh_load(const char *path, pes6_mesh *m) {
    memset(m, 0, sizeof *m);
    m->id = -1;
    size_t size = 0;
    unsigned char *d = read_all(path, &size);
    if (!d) return -1;
    int is_p6m = size >= 4 && !memcmp(d, "P6M ", 4);
    if (is_p6m) {
        p6m_model pm;
        char err[128] = "";
        int ok = 0;
        if (p6m_model_load(d, size, &pm, err, sizeof err) == 0) {
            if (fill_from_p6m(&pm, m) == 0) ok = 1;
            else pes6_mesh_free(m);
            p6m_model_free(&pm);
        } else {
            fprintf(stderr, "[mesh] %s: P6M invalido (%s)\n", path, err);
        }
        free(d);
        if (!ok) return -1;
    } else {
        if (memcmp(d, "P6M1", 4) != 0) { free(d); return -1; }
        uint32_t ver, nv, nt;
        memcpy(&ver, d + 4, 4);
        memcpy(&nv, d + 8, 4);
        memcpy(&nt, d + 12, 4);
        if (ver != 1 || nv == 0 || nt == 0 || 16 + (size_t)nv * 32 + (size_t)nt * 12 > size) {
            free(d);
            return -1;
        }
        m->v = malloc((size_t)nv * 8 * sizeof(float));
        m->idx = malloc((size_t)nt * 3 * sizeof(uint32_t));
        if (!m->v || !m->idx) { free(d); pes6_mesh_free(m); return -1; }
        memcpy(m->v, d + 16, (size_t)nv * 32);
        memcpy(m->idx, d + 16 + (size_t)nv * 32, (size_t)nt * 12);
        m->nv = nv;
        m->nt = nt;
        free(d);
        load_morph(m);
    }
    snprintf(m->path, sizeof m->path, "%s", path);
    {   /* <id>.p6m/.mesh -> id */
        const char *base = strrchr(path, '/');
        base = base ? base + 1 : path;
        char *end = NULL;
        long id = strtol(base, &end, 10);
        if (end && *end == '.' ) m->id = (int)id;
        const size_t bl = strlen(base);
        if (bl > 10 && (!strcasecmp(base + bl - 10, "_pelo.p6m") || !strcasecmp(base + bl - 10, "_pelo.mesh")))
            m->alpha = 1;
    }
    return 0;
}

void pes6_mesh_free(pes6_mesh *m) {
    if (!m) return;
    free(m->v);
    free(m->idx);
    free(m->morph);
    free(m->tex_px);
    memset(m, 0, sizeof *m);
}

static void add(const char *path) {
    if (L.n == L.cap) {
        int cap = L.cap ? L.cap * 2 : 8;
        pes6_mesh *p = realloc(L.m, (size_t)cap * sizeof *p);
        if (!p) return;
        L.m = p;
        L.cap = cap;
    }
    pes6_mesh m;
    if (pes6_mesh_load(path, &m) != 0) {
        fprintf(stderr, "[mesh] %s: no es P6M/P6M1 valido\n", path);
        return;
    }
    L.m[L.n++] = m;
    fprintf(stderr, "[mesh] %s: %u vertices, %u triangulos, id %d\n", path, m.nv, m.nt, m.id);
}

/* faces/map.txt: <id jugador>,"<archivo>" (el mismo de Kitserver; toda la info va ahi).
 * De aqui solo se toman las lineas que apuntan a un .mesh (P6M1); las .bin de caras y
 * pelos del juego se dejan para kserv, que a su vez ignora las .mesh. El nombre
 * <id>.mesh vale si no hay mapa. */
static void set_id(const char *path, int id) {
    for (int i = 0; i < L.n; i++)
        if (!strcmp(L.m[i].path, path)) {
            if (L.m[i].id != id) {
                fprintf(stderr, "[mesh] %s: id %d -> %d (map.txt)\n", path, L.m[i].id, id);
                L.m[i].id = id;
            }
            return;
        }
    int before = L.n;
    add(path);
    if (L.n > before) L.m[L.n - 1].id = id;
}

static void scan_map_file(const char *dir, const char *file) {
    char path[700];
    snprintf(path, sizeof path, "%s/%s", dir, file);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#' || *p == ';' || *p == '\n' || *p == '\r') continue;
        const char *end = NULL;
        const long id = pes6_playerlist_field(p, &end);       /* ID o nombre (playerlist.txt) */
        if (id < 0) continue;
        p = (char *)end;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p == '"') p++;
        char name[256];
        size_t k = 0;
        while (*p && *p != '"' && *p != ',' && *p != '\n' && *p != '\r' && k + 1 < sizeof name)
            name[k++] = *p++;
        name[k] = 0;
        while (k && (name[k - 1] == ' ' || name[k - 1] == '\t')) name[--k] = 0;
        if (!k) continue;
        for (char *c = name; *c; c++) if (*c == '\\') *c = '/';   /* rutas de Kitserver (Windows) */
        const size_t ln = strlen(name);
        if (ln < 5 || (strcasecmp(name + ln - 5, ".p6m") && strcasecmp(name + ln - 5, ".mesh")))
            continue;   /* not ours: kserv's entry */
        char full[900];
        if (name[0] == '/') snprintf(full, sizeof full, "%s", name);
        else snprintf(full, sizeof full, "%s/%s", dir, name);
        set_id(full, (int)id);
    }
    fclose(f);
}

static void scan_map(const char *dir) {
    scan_map_file(dir, "map.txt");      /* the Kitserver file, shared: .mesh lines only */
}

static void scan_dir(const char *dir, int hair) {
    const int first = L.n;
    DIR *d = opendir(dir);
    if (!d) {
        if (!hair) fprintf(stderr, "[mesh] no puedo abrir %s\n", dir);
        return;
    }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t n = strlen(e->d_name);
        if (n > 5 && (!strcasecmp(e->d_name + n - 5, ".p6m") || !strcasecmp(e->d_name + n - 5, ".mesh"))) {
            char path[700];
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            add(path);
        }
    }
    closedir(d);
    scan_map(dir);
    for (int i = first; hair && i < L.n; i++) L.m[i].is_hair = L.m[i].alpha = 1;
}

/* Misma version: las dos rutas cuelgan de la misma carpeta (la de encima de faces/ o hair/). */
static int same_root(const char *a, const char *af, const char *b, const char *bf) {
    const char *x = strstr(a, af), *y = strstr(b, bf);
    return x && y && x - a == y - b && !strncmp(a, b, (size_t)(x - a));
}

int pes6_mesh_scan(const char *mods) {
    if (!mods || !*mods) return 0;
    char dir[600];
    snprintf(dir, sizeof dir, "%s/faces", mods);
    scan_dir(dir, 0);
    snprintf(dir, sizeof dir, "%s/hair", mods);
    scan_dir(dir, 1);
    DIR *top = opendir(mods);
    if (top) {
        struct dirent *e;
        while ((e = readdir(top)) != NULL) {
            if (e->d_name[0] == '.') continue;
            if (!strcmp(e->d_name, "faces") || !strcmp(e->d_name, "hair")) continue;
            snprintf(dir, sizeof dir, "%s/%s/faces", mods, e->d_name);
            scan_dir(dir, 0);
            snprintf(dir, sizeof dir, "%s/%s/hair", mods, e->d_name);
            scan_dir(dir, 1);
        }
        closedir(top);
    }
    /* <nombre>_pelo.p6m/.mesh se dibuja con <nombre>.p6m/.mesh */
    for (int i = 0; i < L.n; i++) {
        const size_t pl = strlen(L.m[i].path);
        if (pl <= 10 || (strcasecmp(L.m[i].path + pl - 10, "_pelo.p6m") &&
                          strcasecmp(L.m[i].path + pl - 10, "_pelo.mesh"))) continue;
        char base[600];
        snprintf(base, sizeof base, "%.*s%s", (int)(pl - 10), L.m[i].path, L.m[i].path + pl - 5);
        for (int j = 0; j < L.n; j++)
            if (!strcmp(L.m[j].path, base)) {
                L.m[j].hair = &L.m[i];
                L.m[i].id = -1;                  /* el pelo no se busca por jugador */
                fprintf(stderr, "[mesh] pelo %s -> %s\n", L.m[i].path, L.m[j].path);
                break;
            }
    }
    /* hair/<id>.p6m o hair/map.txt: el pelo de ese jugador (manda sobre _pelo) */
    for (int i = 0; i < L.n; i++) {
        if (!L.m[i].is_hair || L.m[i].id < 0) continue;
        for (int j = 0; j < L.n; j++)
            if (!L.m[j].is_hair && L.m[j].id == L.m[i].id
                && same_root(L.m[j].path, "/faces/", L.m[i].path, "/hair/")) {
                L.m[j].hair = &L.m[i];
                fprintf(stderr, "[mesh] pelo %s -> %s\n", L.m[i].path, L.m[j].path);
            }
    }
    if (L.n) fprintf(stderr, "[mesh] %d malla(s) de cara/pelo\n", L.n);
    return L.n;
}

/* ---- textura (.pam RGBA) tal cual, la del atlas del mesh ---- */
static uint32_t *read_pam(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char line[128];
    int depth = 0, maxval = 0;
    *w = *h = 0;
    if (!fgets(line, sizeof line, f) || strncmp(line, "P7", 2)) { fclose(f); return NULL; }
    while (fgets(line, sizeof line, f) && strncmp(line, "ENDHDR", 6)) {
        sscanf(line, "WIDTH %d", w);
        sscanf(line, "HEIGHT %d", h);
        sscanf(line, "DEPTH %d", &depth);
        sscanf(line, "MAXVAL %d", &maxval);
    }
    uint32_t *px = NULL;
    if (depth == 4 && maxval == 255 && *w > 0 && *h > 0 && *w <= 2048 && *h <= 2048 &&
        (px = malloc((size_t)*w * (size_t)*h * 4)) &&
        fread(px, 4, (size_t)*w * (size_t)*h, f) != (size_t)*w * (size_t)*h) {
        free(px);
        px = NULL;
    }
    fclose(f);
    return px;
}

/* <mesh>.pam, the atlas as it is (0xAABBGGRR texels); loaded once and kept.
 * La lista crece: antes tenia 32 entradas fijas y, con mas caras/pelos en un partido, las
 * texturas que no cabian se volvian a leer del PNG en cada dibujo (tirones y fugas). */
typedef struct { const pes6_mesh *m; uint32_t *px; int w, h; } mesh_tex;
static mesh_tex *g_mtex;
static int g_nmtex, g_cmtex;

const uint32_t *pes6_mesh_texture(const pes6_mesh *m, int *w, int *h) {
    if (!m || !w || !h) return NULL;
    if (m->tex_px) { *w = m->tex_w; *h = m->tex_h; return m->tex_px; }
    for (int i = 0; i < g_nmtex; i++)
        if (g_mtex[i].m == m) { *w = g_mtex[i].w; *h = g_mtex[i].h; return g_mtex[i].px; }
    static int log = -1;
    if (log < 0) { const char *e = getenv("PES6_MESH_LOG"); log = e && *e && *e != '0'; }
    char path[600];
    snprintf(path, sizeof path, "%s", m->path);
    char *dot = strrchr(path, '.');
    if (!dot) return NULL;
    int tw = 0, th = 0;
    uint32_t *px = NULL;
    snprintf(dot, sizeof path - (size_t)(dot - path), ".png");
    px = pes6_png_load(path, &tw, &th);          /* PNG (lo normal en los mods) */
    if (!px) {                                   /* ... y el .pam de antes, si está */
        snprintf(dot, sizeof path - (size_t)(dot - path), ".pam");
        px = read_pam(path, &tw, &th);
        if (px && log) fprintf(stderr, "[mesh] %s: PAM (mejor en PNG)\n", path);
    }
    if (!px) {
        if (log) fprintf(stderr, "[mesh] %s: sin textura\n", path);
        tw = th = 0;
    } else {
        px = texture_cap(px, tw, th, &tw, &th);
    }
    if (g_nmtex == g_cmtex) {
        const int cap = g_cmtex ? g_cmtex * 2 : 8;
        mesh_tex *n = realloc(g_mtex, sizeof *n * (size_t)cap);
        if (n) { g_mtex = n; g_cmtex = cap; }
    }
    if (g_nmtex < g_cmtex) {
        g_mtex[g_nmtex++] = (mesh_tex){ m, px, tw, th };   /* tambien los fallos: no reintentar cada cuadro */
    }
    *w = tw;
    *h = th;
    return px;
}

int pes6_mesh_count(void) { return L.n; }
const pes6_mesh *pes6_mesh_get(int i) { return i >= 0 && i < L.n ? &L.m[i] : NULL; }

const pes6_mesh *pes6_mesh_for_player(int id) {
    for (int i = 0; i < L.n; i++)
        if (!L.m[i].is_hair && L.m[i].id == id) return &L.m[i];
    return NULL;
}
