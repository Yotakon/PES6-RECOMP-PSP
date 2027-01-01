/* Captura de un fotograma del GE para depurar fallos graficos (como el GS dump de ARMSX2).
 * Se incluye desde ge.c. Formato P6GD (gzip): cabecera (version y tamanos), S, y registros:
 *   'P' pagina de memoria que cambio          'Z' estado del GE fuera de la memoria (side)
 *   'L' una ejecucion de lista                'B' bloque de datos de un mod (una vez, por su hash)
 *   'X' textura resuelta (la del mod, si hay) 'M' 'Y' 'A' 'S' 'O' 'T' lo que devolvio cada gancho
 *   'E' buffer mostrado
 * Los mods viven fuera de la memoria de la PSP: se guarda lo que cada gancho (cara, cuerpo, balon,
 * estadio, clima) devolvio en cada llamada y al reproducir se devuelve en el mismo orden.
 * El volcado lleva datos del juego: no se versiona ni se publica. */
#include <sys/stat.h>
#include <zlib.h>

#define REC_PAGE 4096u
#define REC_VERSION 3u
#define REC_BLOBS 65536u

static struct {
    atomic_int done;                 /* capturas terminadas: >0 bien, se lee desde el host */
    atomic_int failed;
    char dir[512];
    gzFile f;
    uint8_t *shadow;
    unsigned lists, frames, mark;
    int bad;
    uint64_t seen[REC_BLOBS];        /* grabando: bloques ya escritos */
    struct { uint64_t hash; void *data; uint32_t len; } blob[REC_BLOBS];   /* reproduciendo */
    gzFile in;                       /* reproduciendo */
} g_rec;

/* El estado del GE que no esta en S ni en la memoria: lo cambian trabajos que manda el juego entre
 * listas (faces.c, weather.c, los menus) y la camara. */
typedef struct {
    int mesh_skip, mesh_skipped, mesh_skinned, nface, hide2d_n, main_view_ok, scene_drawn, scene_world_on;
    int mesh_swap, morph_on, gl_scale, gl_wide, view_wide;
    uint32_t mesh_tex, mesh_node, node, face_done, hide_lo, hide_hi, hooks;
    uint32_t face[5][3], eye_lo[64], eye_next;
    float eye_d[64][2][2];               /* ojos del juego medidos en cuadros anteriores */
    float morph_w[15], eye_uv[4], hide2d[2][4], main_view[16], mesh_scale, mesh_off[3], mesh_rot[3];
    __typeof__(g_ov) ov;
    __typeof__(g_fb) fb;
} rec_side;



static const struct { uint32_t base, size; } REC_REGION[3] = {
    { PSP_SCRATCH_BASE, PSP_SCRATCH_SIZE }, { PSP_VRAM_BASE, PSP_VRAM_SIZE }, { PSP_RAM_BASE, PSP_RAM_SIZE },
};

static void rec_put(const void *p, size_t n) {
    if (g_rec.f && n && gzwrite(g_rec.f, p, (unsigned)n) != (int)n) g_rec.bad = 1;
}

static void rec_memory(void) {
    size_t off = 0;
    for (int r = 0; r < 3; r++) {
        const uint8_t *mem = (const uint8_t *)psp_mem_ptr(REC_REGION[r].base, REC_REGION[r].size);
        for (uint32_t a = 0; a < REC_REGION[r].size; a += REC_PAGE, off += REC_PAGE) {
            if (!mem || !memcmp(g_rec.shadow + off, mem + a, REC_PAGE)) continue;
            memcpy(g_rec.shadow + off, mem + a, REC_PAGE);   /* se escribe la copia: no cambia debajo */
            const uint32_t h[2] = { REC_REGION[r].base + a, REC_PAGE };
            rec_put("P", 1); rec_put(h, sizeof h); rec_put(g_rec.shadow + off, REC_PAGE);
        }
    }
}

static uint64_t rec_hash(const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    uint64_t h = 1469598103934665603ull ^ n, w;
    for (; n >= 8; n -= 8, b += 8) { memcpy(&w, b, 8); h = (h ^ w) * 1099511628211ull; h ^= h >> 29; }
    for (; n; n--, b++) h = (h ^ *b) * 1099511628211ull;
    return h ? h : 1;
}

/* Escribe un bloque si no se habia escrito ya y devuelve su hash (0: no hay datos). */
static uint64_t rec_blob(const void *p, size_t n) {
    if (!p || !n) return 0;
    const uint64_t h = rec_hash(p, n);
    for (uint32_t i = 0; i < REC_BLOBS; i++) {
        uint64_t *slot = &g_rec.seen[(h + i) % REC_BLOBS];
        if (*slot == h) return h;
        if (*slot) continue;
        *slot = h;
        const uint32_t len = (uint32_t)n;
        rec_put("B", 1); rec_put(&h, sizeof h); rec_put(&len, sizeof len); rec_put(p, n);
        return h;
    }
    g_rec.bad = 1;
    return 0;
}

/* Reproduciendo: la siguiente marca, guardando por el camino los bloques. */
static int rec_tag(void) {
    for (;;) {
        const int tag = gzgetc(g_rec.in);
        if (tag != 'B') return tag;
        uint64_t h; uint32_t len;
        if (gzread(g_rec.in, &h, sizeof h) != sizeof h || gzread(g_rec.in, &len, sizeof len) != sizeof len) return -1;
        void *data = malloc(len);
        if (!data || gzread(g_rec.in, data, len) != (int)len) return -1;
        uint32_t i = 0;
        while (i < REC_BLOBS && g_rec.blob[(h + i) % REC_BLOBS].hash) i++;
        if (i == REC_BLOBS) return -1;
        g_rec.blob[(h + i) % REC_BLOBS].hash = h;
        g_rec.blob[(h + i) % REC_BLOBS].data = data;
        g_rec.blob[(h + i) % REC_BLOBS].len = len;
    }
}

static void *rec_data(uint64_t h) {
    if (!h) return NULL;
    for (uint32_t i = 0; i < REC_BLOBS; i++) {
        if (g_rec.blob[(h + i) % REC_BLOBS].hash == h) return g_rec.blob[(h + i) % REC_BLOBS].data;
        if (!g_rec.blob[(h + i) % REC_BLOBS].hash) break;
    }
    g_rec.bad = 1;
    return NULL;
}

static void rec_read(void *p, size_t n) {
    if (n && gzread(g_rec.in, p, (unsigned)n) != (int)n) { memset(p, 0, n); g_rec.bad = 1; }
}

static int rec_expect(int want) {
    const int tag = rec_tag();
    if (tag == want) return 1;
    if (!g_rec.bad) fprintf(stderr, "[captura] al reproducir se esperaba '%c' y viene %d\n", want, tag);
    g_rec.bad = 1;
    return 0;
}

/* --- texturas: lo que queda puesto despues de mods/ y de los cambios (caras, kits) --- */
typedef struct { uint64_t name, repl, hd; int ok, w, h, hd_w, hd_h; } rec_tex_t;

static void rec_texture(texture *t, int ok) {
    rec_tex_t r;
    memset(&r, 0, sizeof r);
    if (atomic_load_explicit(&g_rec_on, memory_order_relaxed) == 2) {
        r.ok = ok;
        if (ok) {
            r.name = t->name; r.w = t->w; r.h = t->h;
            r.repl = t->repl ? rec_blob(t->repl, (size_t)t->w * t->h * 4) : 0;
            if (t->hd) { r.hd_w = t->hd_w; r.hd_h = t->hd_h; r.hd = rec_blob(t->hd, (size_t)t->hd_w * t->hd_h * 4); }
        }
        rec_put("X", 1); rec_put(&r, sizeof r);
    } else if (rec_expect('X')) {
        rec_read(&r, sizeof r);
        if (!ok || !r.ok) { if (ok != r.ok) g_rec.bad = 1; return; }
        t->name = r.name;
        t->repl = (const uint32_t *)rec_data(r.repl);
        t->hd = (const uint32_t *)rec_data(r.hd);
        t->hd_w = r.hd_w; t->hd_h = r.hd_h;
    }
}

/* --- mallas --- */
#define REC_PTRS 7
static void rec_mesh_put(const pes6_ge_mesh *m) {
    const uint8_t present = 1;
    const uint64_t h[REC_PTRS] = {
        rec_blob(m->v, (size_t)m->nv * 8 * sizeof(float)), rec_blob(m->idx, (size_t)m->nt * 3 * 4),
        rec_blob(m->col, (size_t)m->nv * 4), rec_blob(m->px, (size_t)m->tw * m->th * 4),
        rec_blob(m->morph, (size_t)15 * m->nv * 3 * sizeof(float)), rec_blob(m->wt, (size_t)m->nv * 8),
        rec_blob(m->batch, (size_t)m->nbatch * sizeof *m->batch),
    };
    pes6_ge_mesh plain = *m;
    plain.v = NULL; plain.idx = NULL; plain.col = NULL; plain.px = NULL; plain.hair = NULL;
    plain.morph = NULL; plain.wt = NULL; plain.batch = NULL;
    plain.probe_uv = NULL; plain.probe_out = NULL; plain.probe_n = 0;   /* solo devuelven un color al mod */
    rec_put(&present, 1); rec_put(&plain, sizeof plain); rec_put(h, sizeof h);
    const uint8_t hair = m->hair != NULL;
    rec_put(&hair, 1);
}
/* Cada malla es un registro 'm' (con sus bloques delante); el pelo, la siguiente. */
static void rec_mesh_emit(const pes6_ge_mesh *m) {
    for (; m; m = m->hair) {
        rec_blob(m->v, (size_t)m->nv * 8 * sizeof(float)); rec_blob(m->idx, (size_t)m->nt * 3 * 4);
        rec_blob(m->col, (size_t)m->nv * 4); rec_blob(m->px, (size_t)m->tw * m->th * 4);
        rec_blob(m->morph, (size_t)15 * m->nv * 3 * sizeof(float)); rec_blob(m->wt, (size_t)m->nv * 8);
        rec_blob(m->batch, (size_t)m->nbatch * sizeof *m->batch);
        rec_put("m", 1);
        rec_mesh_put(m);                       /* sus bloques ya estan: no escribe ninguno */
    }
}
static void rec_mesh_get(pes6_ge_mesh *m) {   /* m->hair sale de malloc; vive hasta salir */
    uint8_t present = 0, hair = 0;
    uint64_t h[REC_PTRS];
    memset(m, 0, sizeof *m);
    if (!rec_expect('m')) return;
    rec_read(&present, 1); rec_read(m, sizeof *m); rec_read(h, sizeof h); rec_read(&hair, 1);
    m->v = rec_data(h[0]); m->idx = rec_data(h[1]); m->col = rec_data(h[2]); m->px = rec_data(h[3]);
    m->morph = rec_data(h[4]); m->wt = rec_data(h[5]); m->batch = rec_data(h[6]);
    if (hair) {
        pes6_ge_mesh *next = (pes6_ge_mesh *)malloc(sizeof *next);
        if (next) rec_mesh_get(next);
        m->hair = next;
    }
}

static const pes6_ge_mesh *rep_mesh_result(int tag, int *mine) {
    static pes6_ge_mesh m;
    int32_t h[2] = { 0, 0 };
    if (!rec_expect(tag)) return NULL;
    rec_read(h, sizeof h);
    if (mine) *mine = h[0];
    if (!h[1]) return NULL;
    rec_mesh_get(&m);
    return &m;
}
static void rec_mesh_result(const char *tag, int mine, const pes6_ge_mesh *m) {
    const int32_t h[2] = { mine, m != NULL };
    rec_put(tag, 1); rec_put(h, sizeof h);
    if (m) rec_mesh_emit(m);
}

static const pes6_ge_mesh *rep_mesh(uint32_t a, int w, int h) { (void)a; (void)w; (void)h; return rep_mesh_result('M', NULL); }
static int rep_body(const uint32_t *cmd, int ncmd, uint32_t v, uint32_t t, int n, const pes6_ge_mesh **mesh) {
    int mine = 0;
    (void)cmd; (void)ncmd; (void)v; (void)t; (void)n;
    *mesh = rep_mesh_result('Y', &mine);
    return mine;
}
static int rep_ball(uint32_t v, uint32_t c, const pes6_ge_mesh **mesh) {
    int mine = 0;
    (void)v; (void)c;
    *mesh = rep_mesh_result('A', &mine);
    return mine;
}
static const pes6_ge_mesh *rep_scene(const float camera[12], int *count) {
    static pes6_ge_mesh *list;
    static int cap;
    int32_t n = 0;
    (void)camera;
    *count = 0;
    if (!rec_expect('S')) return NULL;
    rec_read(&n, sizeof n);
    if (n <= 0) return NULL;
    if (n > cap) {
        pes6_ge_mesh *grown = (pes6_ge_mesh *)realloc(list, (size_t)n * sizeof *list);
        if (!grown) { g_rec.bad = 1; return NULL; }
        list = grown; cap = n;
    }
    for (int i = 0; i < n; i++) rec_mesh_get(&list[i]);
    *count = n;
    return list;
}
static int rep_overlay(const float view[12], pes6_ge_pt *out, int max) {
    (void)view;
    for (;;) {
        const int tag = rec_tag();
        int32_t h[3];
        if (tag == 'T') {                    /* una tanda con textura, dibujada dentro del gancho */
            uint64_t px, pts;
            rec_read(h, sizeof h); rec_read(&px, sizeof px); rec_read(&pts, sizeof pts);
            pes6_ge_overlay_tex(rec_data(px), h[0], h[1], rec_data(pts), h[2]);
        } else if (tag == 'O') {
            rec_read(h, sizeof(int32_t));
            if (h[0] < 0 || h[0] > max) { g_rec.bad = 1; return 0; }
            rec_read(out, (size_t)h[0] * sizeof *out);
            return h[0];
        } else { g_rec.bad = 1; return 0; }
    }
}

static void rec_overlay_tex(const uint32_t *px, int w, int h, const pes6_ge_tpt *pts, int count) {
    if (atomic_load_explicit(&g_rec_on, memory_order_relaxed) != 2 || !px || !pts || count < 3 || w <= 0 || h <= 0) return;
    const int32_t n[3] = { w, h, count };
    const uint64_t a = rec_blob(px, (size_t)w * h * 4), b = rec_blob(pts, (size_t)count * sizeof *pts);
    rec_put("T", 1); rec_put(n, sizeof n); rec_put(&a, sizeof a); rec_put(&b, sizeof b);
}

/* --- las llamadas de ge.c a los ganchos pasan por aqui mientras se graba --- */
#define REC_NOW (atomic_load_explicit(&g_rec_on, memory_order_relaxed) == 2)
static const pes6_ge_mesh *hook_mesh(uint32_t a, int w, int h) {
    const pes6_ge_mesh *m = g_mesh(a, w, h);
    if (REC_NOW) rec_mesh_result("M", 0, m);
    return m;
}
static int hook_body(const uint32_t *cmd, int ncmd, uint32_t v, uint32_t t, int n, const pes6_ge_mesh **mesh) {
    const int mine = g_body(cmd, ncmd, v, t, n, mesh);
    if (REC_NOW) rec_mesh_result("Y", mine, mine ? *mesh : NULL);
    return mine;
}
static int hook_ball(pes6_ge_ball_fn fn, uint32_t v, uint32_t c, const pes6_ge_mesh **mesh) {
    const int mine = fn(v, c, mesh);
    if (REC_NOW) rec_mesh_result("A", mine, mine ? *mesh : NULL);
    return mine;
}
static const pes6_ge_mesh *hook_scene(const float camera[12], int *count) {
    const pes6_ge_mesh *list = g_scene_mesh(camera, count);
    if (REC_NOW) {
        const int32_t n = list && *count > 0 ? *count : 0;
        rec_put("S", 1); rec_put(&n, sizeof n);
        for (int i = 0; i < n; i++) rec_mesh_emit(&list[i]);
    }
    return list;
}
static int hook_overlay(const float view[12], pes6_ge_pt *out, int max) {
    /* Un solo bloque 'O' con el colector agregado (clima + overlays independientes). En
     * reproduccion rec_side_get deja g_overlay = rep_overlay y los extras vacios. */
    const int n = overlay_collect(view, out, max);
    if (REC_NOW) {
        const int32_t k = n < 0 ? 0 : n > max ? max : n;
        rec_put("O", 1); rec_put(&k, sizeof k); rec_put(out, (size_t)k * sizeof *out);
    }
    return n;
}

static void rec_side_put(void) {
    static rec_side z;
    memset(&z, 0, sizeof z);
    z.mesh_skip = g_mesh_skip; z.mesh_skipped = g_mesh_skipped; z.mesh_skinned = g_mesh_skinned;
    z.mesh_tex = g_mesh_tex; z.mesh_node = g_mesh_node; z.node = g_node;
    z.nface = g_nface; z.face_done = g_face_done; z.hide_lo = g_hide_lo; z.hide_hi = g_hide_hi;
    for (int i = 0; i < 5; i++) { z.face[i][0] = g_face[i].lo; z.face[i][1] = g_face[i].hi; z.face[i][2] = g_face[i].slot; }
    for (int i = 0; i < 64; i++) { z.eye_lo[i] = g_eye_ref[i].lo; memcpy(z.eye_d[i], g_eye_ref[i].d, sizeof z.eye_d[i]); }
    z.eye_next = g_eye_ref_next;
    z.hide2d_n = __atomic_load_n(&g_hide2d_n, __ATOMIC_ACQUIRE);
    memcpy(z.hide2d, g_hide2d, sizeof z.hide2d);
    memcpy(z.morph_w, g_morph_w, sizeof z.morph_w); memcpy(z.eye_uv, g_eye_uv, sizeof z.eye_uv);
    memcpy(z.main_view, g_main_view, sizeof z.main_view); z.main_view_ok = g_main_view_ok;
    z.scene_drawn = g_scene_drawn; z.scene_world_on = g_scene_world_on;
    if (!g_mesh_env) mesh_env();
    z.mesh_scale = g_mesh_scale; z.mesh_swap = g_mesh_swap; z.morph_on = g_morph_on;
    memcpy(z.mesh_off, g_mesh_off, sizeof z.mesh_off); memcpy(z.mesh_rot, g_mesh_rot, sizeof z.mesh_rot);
    z.hooks = (g_mesh ? 1u : 0) | (g_body ? 2u : 0) | (__atomic_load_n(&g_ball, __ATOMIC_ACQUIRE) ? 4u : 0) |
              (g_scene_mesh ? 8u : 0) | (overlay_any() ? 16u : 0);
    z.gl_scale = 1; z.gl_wide = 480;
    z.view_wide = g_view_wide;               /* 16:9: cuanto se ensancha la vista 3D (vertex_transform) */
#ifdef PES6_HAVE_GL
    if (G.on) { z.gl_scale = G.scale; z.gl_wide = G.wide; }
#endif
    memcpy(&z.ov, &g_ov, sizeof g_ov); memcpy(&z.fb, &g_fb, sizeof g_fb);
    rec_put("Z", 1); rec_put(&z, sizeof z);
}

static void rec_side_get(void) {
    static rec_side z;
    rec_read(&z, sizeof z);
    g_mesh_skip = z.mesh_skip; g_mesh_skipped = z.mesh_skipped; g_mesh_skinned = z.mesh_skinned;
    g_mesh_tex = z.mesh_tex; g_mesh_node = z.mesh_node; g_node = z.node;
    g_nface = z.nface; g_face_done = z.face_done; g_hide_lo = z.hide_lo; g_hide_hi = z.hide_hi;
    for (int i = 0; i < 5; i++) { g_face[i].lo = z.face[i][0]; g_face[i].hi = z.face[i][1]; g_face[i].slot = z.face[i][2]; }
    for (int i = 0; i < 64; i++) { g_eye_ref[i].lo = z.eye_lo[i]; memcpy(g_eye_ref[i].d, z.eye_d[i], sizeof z.eye_d[i]); }
    g_eye_ref_next = z.eye_next;
    memcpy(g_hide2d, z.hide2d, sizeof g_hide2d); g_hide2d_n = z.hide2d_n;
    memcpy(g_morph_w, z.morph_w, sizeof g_morph_w); memcpy(g_eye_uv, z.eye_uv, sizeof g_eye_uv);
    memcpy(g_main_view, z.main_view, sizeof g_main_view); g_main_view_ok = z.main_view_ok;
    g_scene_drawn = z.scene_drawn; g_scene_world_on = z.scene_world_on;
    g_mesh_env = 1;
    g_view_wide = z.view_wide;
    g_mesh_scale = z.mesh_scale; g_mesh_swap = z.mesh_swap; g_morph_on = z.morph_on;
    memcpy(g_mesh_off, z.mesh_off, sizeof g_mesh_off); memcpy(g_mesh_rot, z.mesh_rot, sizeof g_mesh_rot);
    g_mesh = z.hooks & 1 ? rep_mesh : NULL;
    g_body = z.hooks & 2 ? rep_body : NULL;
    g_ball = z.hooks & 4 ? rep_ball : NULL;
    g_scene_mesh = z.hooks & 8 ? rep_scene : NULL;
    g_overlay = z.hooks & 16 ? rep_overlay : NULL;
    for (int i = 0; i < PES6_GE_OVERLAY_SLOTS; i++)
        __atomic_store_n(&g_extra_overlay[i], NULL, __ATOMIC_RELEASE);
#ifdef PES6_HAVE_GL
    if (G.on) {                              /* la misma resolucion y el mismo ancho (16:9) */
        G.scale = z.gl_scale < 1 ? 1 : z.gl_scale > 4 ? 4 : z.gl_scale;
        G.wide = G.wide_max = z.gl_wide;
    }
#endif
    memcpy(&g_ov, &z.ov, sizeof g_ov); memcpy(&g_fb, &z.fb, sizeof g_fb);
}

static void rec_list(const ge_list *l) {
    rec_memory();
    rec_side_put();
    rec_put("L", 1); rec_put(l, sizeof *l);
    g_rec.lists++;
}

int pes6_ge_rec_request(const char *dir) {
    if (atomic_load(&g_rec_on) != 0) return -1;
    snprintf(g_rec.dir, sizeof g_rec.dir, "%s", dir);
    atomic_store(&g_rec_on, 1);
    return 0;
}

int pes6_ge_rec_done(void) { return atomic_load(&g_rec.done); }
int pes6_ge_rec_failed(void) { return atomic_load(&g_rec.failed); }

static void rec_start(void) {
    char path[600];
    mkdir(g_rec.dir, 0775);
    snprintf(path, sizeof path, "%s/ge.p6gd", g_rec.dir);
    g_rec.shadow = (uint8_t *)calloc(1, PSP_SCRATCH_SIZE + PSP_VRAM_SIZE + PSP_RAM_SIZE);
    g_rec.f = g_rec.shadow ? gzopen(path, "wb1") : NULL;
    g_rec.lists = g_rec.frames = g_rec.mark = 0;
    g_rec.bad = 0;
    memset(g_rec.seen, 0, sizeof g_rec.seen);
    if (!g_rec.f) {
        fprintf(stderr, "[captura] no se pudo crear %s\n", path);
        free(g_rec.shadow); g_rec.shadow = NULL;
        atomic_fetch_add(&g_rec.failed, 1);
        atomic_store(&g_rec_on, 0);
        return;
    }
    const uint32_t h[5] = { REC_VERSION, (uint32_t)sizeof S, (uint32_t)sizeof(ge_list),
                            (uint32_t)sizeof(rec_side), (uint32_t)sizeof(pes6_ge_mesh) };
    rec_put("P6GD", 4); rec_put(h, sizeof h); rec_put(&S, sizeof S);
    rec_memory();
    atomic_store(&g_rec_on, 2);
}

/* La imagen del juego (sin controles), en PNG y a la resolucion interna con que se dibuja (hasta 4x).
 * El alfa del buffer es el esencil: se fuerza opaco. */
static int rec_picture(uint32_t addr, uint32_t stride, int format) {
    char path[600], tmp[600];
    snprintf(path, sizeof path, "%s/pantalla.png", g_rec.dir);
    snprintf(tmp, sizeof tmp, "%s/pantalla.ppm", g_rec.dir);
    uint32_t *px = NULL;
    int w = 480, h = 272;
#ifdef PES6_HAVE_GL
    if (gl_capture_full(tmp, addr) == 0) {
        FILE *f = fopen(tmp, "rb");
        if (f && fscanf(f, "P6 %d %d 255", &w, &h) == 2 && fgetc(f) == '\n' && w > 0 && h > 0) {
            px = (uint32_t *)malloc((size_t)w * h * 4);
            for (int i = 0; px && i < w * h; i++) {
                uint8_t c[3];
                if (fread(c, 1, 3, f) != 3) { free(px); px = NULL; break; }
                px[i] = c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | 0xFF000000u;
            }
        }
        if (f) fclose(f);
        remove(tmp);
    }
#endif
    if (!px) {
        w = 480; h = 272;
        px = (uint32_t *)malloc((size_t)w * h * 4);
        if (!px || read_rgba_here(px, addr, stride, format) != 0) { free(px); return -1; }
        for (int i = 0; i < w * h; i++) px[i] |= 0xFF000000u;
    }
    const int rc = pes6_png_save(path, px, w, h);
    free(px);
    return rc;
}

/* En el hilo del GE, una vez por fotograma nuevo del juego, detras de sus listas. */
void pes6_ge_rec_frame(uint32_t addr, uint32_t stride, int format) {
    const int state = atomic_load(&g_rec_on);
    if (state == 1) { rec_start(); return; }
    if (state != 2 || g_rec.lists == g_rec.mark) return;   /* un flip sin listas: seguir esperando */
    /* Dos fotogramas: el juego puede mostrar uno dibujado antes del flip anterior, y el que se
     * muestra al final tiene que haberse dibujado entero dentro de la grabacion. */
    g_rec.mark = g_rec.lists;
    if (++g_rec.frames < 2) return;
    const uint32_t h[3] = { addr, stride, (uint32_t)format };
    rec_put("E", 1); rec_put(h, sizeof h);
    if (gzclose(g_rec.f) != Z_OK) g_rec.bad = 1;
    g_rec.f = NULL;
    free(g_rec.shadow); g_rec.shadow = NULL;
    if (rec_picture(addr, stride, format) != 0) g_rec.bad = 1;
    fprintf(stderr, "[captura] %s: %u listas%s\n", g_rec.dir, g_rec.lists, g_rec.bad ? " (CON ERRORES)" : "");
    atomic_fetch_add(g_rec.bad ? &g_rec.failed : &g_rec.done, 1);
    atomic_store(&g_rec_on, 0);
}

/* Reproduce un P6GD; deja en out[3] el buffer mostrado. */
int pes6_ge_rec_replay(const char *path, uint32_t out[3]) {
    gzFile f = gzopen(path, "rb");
    if (!f) return -1;
    char magic[4];
    uint32_t h[5];
    int rc = -1;
    if (gzread(f, magic, 4) != 4 || memcmp(magic, "P6GD", 4) || gzread(f, h, sizeof h) != sizeof h ||
        h[0] != REC_VERSION || h[1] != sizeof S || h[2] != sizeof(ge_list) || h[3] != sizeof(rec_side) ||
        h[4] != sizeof(pes6_ge_mesh) || gzread(f, &S, sizeof S) != sizeof S) {
        gzclose(f);
        return -1;
    }
    g_rec.in = f;
    g_rec.bad = 0;
    g_nswap = 0;                             /* las texturas de los mods vienen en el volcado */
    atomic_store(&g_rec_on, 3);
    g_clut_gen++;
    for (int tag; !g_rec.bad && (tag = rec_tag()) >= 0;) {
        if (tag == 'P') {
            uint32_t p[2];
            rec_read(p, sizeof p);
            void *mem = p[1] == REC_PAGE ? psp_mem_ptr(p[0], p[1]) : NULL;
            if (!mem) { g_rec.bad = 1; break; }
            rec_read(mem, p[1]);
        } else if (tag == 'Z') {
            rec_side_get();
        } else if (tag == 'L') {
            static ge_list l;
            rec_read(&l, sizeof l);
            if (l.sp < 0 || l.sp > CALL_DEPTH) { g_rec.bad = 1; break; }
            run_list(&l);
        } else if (tag == 'E') {
            rec_read(out, 3 * sizeof *out);
            rc = 0;
        } else g_rec.bad = 1;
    }
    atomic_store(&g_rec_on, 0);
    gzclose(f);
    g_rec.in = NULL;
    return g_rec.bad ? -1 : rc;
}
