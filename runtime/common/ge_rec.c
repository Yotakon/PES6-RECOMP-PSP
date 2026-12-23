/* Captura de un fotograma del GE para depurar fallos graficos (como el GS dump de ARMSX2).
 * Se incluye desde ge.c. Formato P6GD (gzip): "P6GD", u32 version, u32 sizeof(S), u32 sizeof(ge_list),
 * S, y registros: 'P' u32 dir u32 len datos (memoria que cambio), 'L' ge_list (una ejecucion de lista),
 * 'E' u32 dir u32 stride u32 formato (buffer mostrado). La memoria se compara por paginas con una
 * copia que empieza a cero, asi que la reproduccion ve lo mismo que vio cada lista al empezar.
 * El volcado lleva datos del juego: no se versiona ni se publica. */
#include <sys/stat.h>
#include <zlib.h>

#define REC_PAGE 4096u
#define REC_VERSION 1u

static struct {
    atomic_int done;                 /* capturas terminadas: >0 bien, se lee desde el host */
    atomic_int failed;
    char dir[512];
    gzFile f;
    uint8_t *shadow;
    unsigned lists, frames, mark;
    int bad;
} g_rec;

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

static void rec_list(const ge_list *l) {
    rec_memory();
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
    if (!g_rec.f) {
        fprintf(stderr, "[captura] no se pudo crear %s\n", path);
        free(g_rec.shadow); g_rec.shadow = NULL;
        atomic_fetch_add(&g_rec.failed, 1);
        atomic_store(&g_rec_on, 0);
        return;
    }
    const uint32_t h[3] = { REC_VERSION, (uint32_t)sizeof S, (uint32_t)sizeof(ge_list) };
    rec_put("P6GD", 4); rec_put(h, sizeof h); rec_put(&S, sizeof S);
    rec_memory();
    atomic_store(&g_rec_on, 2);
}

/* La imagen del juego (sin controles), en PNG. El alfa del buffer es el esencil: se fuerza opaco. */
static int rec_picture(uint32_t addr, uint32_t stride, int format) {
    static uint32_t px[1024 * 272];
    int w = 480, got = 0;
#ifdef PES6_HAVE_GL
    got = gl_read_rgba_w(px, addr, &w) == 0;
#endif
    if (!got) { w = 480; if (read_rgba_here(px, addr, stride, format) != 0) return -1; }
    for (int i = 0; i < w * 272; i++) px[i] |= 0xFF000000u;
    char path[600];
    snprintf(path, sizeof path, "%s/pantalla.png", g_rec.dir);
    return pes6_png_save(path, px, w, 272);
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
    uint32_t h[3];
    int rc = -1;
    if (gzread(f, magic, 4) != 4 || memcmp(magic, "P6GD", 4) || gzread(f, h, sizeof h) != sizeof h ||
        h[0] != REC_VERSION || h[1] != sizeof S || h[2] != sizeof(ge_list) || gzread(f, &S, sizeof S) != sizeof S)
        goto out;
    g_clut_gen++;
    for (int tag; (tag = gzgetc(f)) >= 0;) {
        if (tag == 'P') {
            uint32_t p[2];
            if (gzread(f, p, sizeof p) != sizeof p || p[1] != REC_PAGE) goto out;
            void *mem = psp_mem_ptr(p[0], p[1]);
            if (!mem || gzread(f, mem, p[1]) != (int)p[1]) goto out;
        } else if (tag == 'L') {
            static ge_list l;
            if (gzread(f, &l, sizeof l) != sizeof l || l.sp < 0 || l.sp > CALL_DEPTH) goto out;
            run_list(&l);
        } else if (tag == 'E') {
            if (gzread(f, out, 3 * sizeof *out) != 3 * sizeof *out) goto out;
            rc = 0;
        } else goto out;
    }
out:
    gzclose(f);
    return rc;
}
