/* PES6PORT — GE display-list interpreter and software rasterizer. See ge.h.
 *
 * Layout of this file:
 *   1. state            the GE's command registers and matrices
 *   2. pixel formats    565/5551/4444/8888 <-> RGBA8888
 *   3. textures         formats, CLUT, swizzle
 *   4. pixel pipeline   texture function, alpha/depth test, blending
 *   5. rasterization    sprites (rectangles) and triangles
 *   6. vertices         decoding a vertex type, transform to screen space
 *   7. display lists    the command interpreter
 *   8. firmware calls   sceGeListEnQueue & co.
 *
 * Not implemented yet (each is counted or noted where it would apply):
 * lighting, fog, morphing beyond the first target,
 * lines/points,
 * bezier/spline patches, DXT textures, mipmaps, bilinear filtering, stencil,
 * logic ops, dithering, colour test.
 */
#include "ge.h"
#include "p6vk2d_types.h"
#include "ps2shadows.h"
#include "inner.h"
#include "png.h"
#include "p6mbody.h"
#include "faces.h"
#include "render_light.h"

#include <psprecomp/hle.h>
#include "eye_uv.h"
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>

#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

/* PES6_GE_PROFILE: keep the pipeline stages out of line so a sampling profiler can tell
 * them apart (docs/18 §7); no effect otherwise. */
#ifdef PES6_GE_PROFILE
#define GE_STAGE __attribute__((noinline))
#else
#define GE_STAGE
#endif

/* ---- 1. state ------------------------------------------------------------ */

/* Command opcodes (the ones that need more than "remember the argument"). */
enum {
    C_NOP = 0x00, C_VADDR = 0x01, C_IADDR = 0x02, C_PRIM = 0x04, C_BEZIER = 0x05,
    C_SPLINE = 0x06, C_BBOX = 0x07, C_JUMP = 0x08, C_BJUMP = 0x09, C_CALL = 0x0A,
    C_RET = 0x0B, C_END = 0x0C, C_SIGNAL = 0x0E, C_FINISH = 0x0F, C_BASE = 0x10,
    C_VTYPE = 0x12, C_OFFSETADDR = 0x13, C_ORIGIN = 0x14,
    C_LIGHTING = 0x17, C_CULLENABLE = 0x1D, C_TEXENABLE = 0x1E, C_BLENDENABLE = 0x21,
    C_ATESTENABLE = 0x22, C_ZTESTENABLE = 0x23, C_FOGENABLE = 0x1F,
    C_DITHERENABLE = 0x20, C_DITHER0 = 0xE2, C_REVNORMAL = 0x51, C_MATUPDATE = 0x53,
    C_MATEMISSIVE = 0x54, C_MATDIFFUSE = 0x56, C_AMBIENT = 0x5C, C_AMBIENTALPHA = 0x5D,
    C_LIGHTENABLE0 = 0x18, C_LIGHTTYPE0 = 0x5F, C_LIGHTPOS0 = 0x63, C_LIGHTATT0 = 0x7B,
    C_LIGHTAMB0 = 0x8F,
    C_TEXLEVEL = 0xC8,
    C_WORLDN = 0x3A, C_WORLDD = 0x3B, C_VIEWN = 0x3C, C_VIEWD = 0x3D,
    C_PROJN = 0x3E, C_PROJD = 0x3F, C_TGENN = 0x40, C_TGEND = 0x41,
    C_VPXSCALE = 0x42, C_VPYSCALE = 0x43, C_VPZSCALE = 0x44,
    C_VPXCENTER = 0x45, C_VPYCENTER = 0x46, C_VPZCENTER = 0x47,
    C_TEXSCALEU = 0x48, C_TEXSCALEV = 0x49, C_TEXOFFSETU = 0x4A, C_TEXOFFSETV = 0x4B,
    C_OFFSETX = 0x4C, C_OFFSETY = 0x4D, C_SHADEMODE = 0x50,
    C_MATAMBIENT = 0x55, C_MATALPHA = 0x58,
    C_CULL = 0x9B, C_FBP = 0x9C, C_FBW = 0x9D, C_ZBP = 0x9E, C_ZBW = 0x9F,
    C_TEXADDR0 = 0xA0, C_TEXBUFW0 = 0xA8, C_CLUTADDR = 0xB0, C_CLUTADDRHI = 0xB1,
    C_TRSRC = 0xB2, C_TRSRCW = 0xB3, C_TRDST = 0xB4, C_TRDSTW = 0xB5,
    C_TEXSIZE0 = 0xB8, C_TEXMODE = 0xC2, C_TEXFORMAT = 0xC3, C_LOADCLUT = 0xC4,
    C_CLUTFORMAT = 0xC5, C_TEXWRAP = 0xC7, C_TEXFUNC = 0xC9, C_TEXENVCOLOR = 0xCA,
    C_TEXFILTER = 0xC6, C_FOGEND = 0xCD, C_FOGSCALE = 0xCE, C_FOGCOLOR = 0xCF,
    C_FBFORMAT = 0xD2, C_CLEARMODE = 0xD3, C_SCISSOR1 = 0xD4, C_SCISSOR2 = 0xD5,
    C_ALPHATEST = 0xDB, C_ZTEST = 0xDE, C_BLENDMODE = 0xDF, C_BLENDFIXA = 0xE0,
    C_BLENDFIXB = 0xE1, C_ZWRITEDISABLE = 0xE7, C_MASKRGB = 0xE8, C_MASKALPHA = 0xE9,
    C_TRKICK = 0xEA, C_TRSRCPOS = 0xEB, C_TRDSTPOS = 0xEC, C_TRSIZE = 0xEE,
};

static struct {
    uint32_t cmd[256];           /* last argument written to each register */
    float    world[12], view[12], proj[16], tgen[12];
    float    bone[8 * 12];       /* skinning matrices, 4x3 each */
    uint32_t world_n, view_n, proj_n, tgen_n, bone_n;
    uint32_t base, offset;       /* address formation: (base | arg) + offset */
    uint32_t vaddr, iaddr;
    uint8_t  clut[1024];         /* loaded palette, raw bytes */
} S;

static pes6_ge_stats g_stats;
static uint32_t g_clut_gen;      /* bumped when a CLUT load changes the palette */
static atomic_int g_rec_on;      /* captura de un fotograma (ge_rec.c): 0 libre, 1 pedida, 2 grabando */
static uint32_t g_tex_epoch;     /* bumped when texels may have changed under the GE (texture_setup) */
static uint64_t g_tex_memo_hits, g_tex_memo_miss;
static uint64_t g_ophist[256];   /* commands executed, by opcode */
static int g_cull_mode;          /* PES6_GE_CULL: 0 off, 1 / 2 the two senses */
static long g_debug_prims;       /* PES6_GE_DEBUG=N[,skip] */
static int g_no_ztest;           /* PES6_GE_NOZ=1: ignore the depth test (diagnosis) */
static long g_zfail_log;         /* PES6_GE_ZFAIL=N: describe N depth-test failures */
static uint64_t g_debug_skip;
static uint64_t g_debug_at;       /* PES6_GE_DEBUG_AT=vblank: start describing there */

/* A 24-bit command argument carrying the top 24 bits of a float. */
static float f24(uint32_t arg) {
    uint32_t bits = arg << 8;
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

static inline uint32_t rd32(uint32_t a) {
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(a, 4);
    uint32_t v = 0;
    if (p) memcpy(&v, p, 4);
    return v;
}

/* The GE addresses VRAM by offset as readily as by absolute address. */
static uint32_t vram_addr(uint32_t a) {
    return 0x04000000u | (a & 0x001FFFFFu);
}

/* ---- 2. pixel formats ---------------------------------------------------- */

/* Colours are 0xAABBGGRR throughout (the PSP's native 8888 layout). */
#define RGBA(r, g, b, a) ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16) | ((uint32_t)(a) << 24))
#define CR(c) ((int)((c) & 0xFF))
#define CG(c) ((int)(((c) >> 8) & 0xFF))
#define CB(c) ((int)(((c) >> 16) & 0xFF))
#define CA(c) ((int)((c) >> 24))

static inline uint32_t from565(uint32_t v) {
    int r = v & 0x1F, g = (v >> 5) & 0x3F, b = (v >> 11) & 0x1F;
    return RGBA((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255);
}
static inline uint32_t from5551(uint32_t v) {
    int r = v & 0x1F, g = (v >> 5) & 0x1F, b = (v >> 10) & 0x1F;
    return RGBA((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), (v & 0x8000) ? 255 : 0);
}
static inline uint32_t from4444(uint32_t v) {
    int r = v & 0xF, g = (v >> 4) & 0xF, b = (v >> 8) & 0xF, a = (v >> 12) & 0xF;
    return RGBA(r * 17, g * 17, b * 17, a * 17);
}
static inline uint32_t to16(int fmt, uint32_t c) {
    switch (fmt) {
    case 0:  return (uint32_t)(CR(c) >> 3) | ((uint32_t)(CG(c) >> 2) << 5) | ((uint32_t)(CB(c) >> 3) << 11);
    case 1:  return (uint32_t)(CR(c) >> 3) | ((uint32_t)(CG(c) >> 3) << 5) | ((uint32_t)(CB(c) >> 3) << 10) |
                    (CA(c) >= 128 ? 0x8000u : 0);
    default: return (uint32_t)(CR(c) >> 4) | ((uint32_t)(CG(c) >> 4) << 4) | ((uint32_t)(CB(c) >> 4) << 8) |
                    ((uint32_t)(CA(c) >> 4) << 12);
    }
}
static inline uint32_t from16(int fmt, uint32_t v) {
    return fmt == 0 ? from565(v) : fmt == 1 ? from5551(v) : from4444(v);
}

/* ---- 3. textures --------------------------------------------------------- */

typedef struct {
    const uint8_t *data;
    int w, h, bufw, fmt, swizzled;
    int clamp_u, clamp_v;
    int clut_fmt, clut_shift, clut_mask, clut_start;
    const uint32_t *repl;        /* replacement texels from mods/ (w x h), or NULL */
    const uint32_t *hd;          /* the replacement at its own, larger size (hd_w x hd_h): GPU only */
    int hd_w, hd_h;
    uint64_t name;               /* its texrepl name, when texture replacement is on (else 0) */
    uint32_t addr;               /* where its texels are (guest address) */
    int hashed;                  /* sample and clut_hash below are set (tex_hash, once per draw) */
    uint32_t sample, clut_hash;  /* content sample of the texels; palette and its use (0: none) */
} texture;

static inline uint32_t clut_lookup(const texture *t, uint32_t index) {
    uint32_t i = ((index >> t->clut_shift) & (uint32_t)t->clut_mask) | (uint32_t)t->clut_start;
    if (t->clut_fmt == 3) {
        uint32_t v;
        memcpy(&v, S.clut + ((i & 0xFF) << 2), 4);
        return v;
    }
    uint16_t v;
    memcpy(&v, S.clut + ((i & 0x1FF) << 1), 2);
    return from16(t->clut_fmt, v);
}

/* Byte offset of texel (x, y). A swizzled texture is stored as 16-byte-wide,
 * 8-row blocks laid out in raster order, which keeps a small neighbourhood of
 * texels inside one cache line on hardware. */
static inline uint32_t texel_offset(const texture *t, int bx, int y, int rowbytes) {
    if (!t->swizzled) return (uint32_t)(y * rowbytes + bx);
    return (uint32_t)(((y >> 3) * (rowbytes >> 4) + (bx >> 4)) * 128 + ((y & 7) << 4) + (bx & 15));
}

static inline uint32_t tex_fetch(const texture *t, int x, int y) {
    if (t->clamp_u) { if (x < 0) x = 0; else if (x >= t->w) x = t->w - 1; }
    else x &= t->w - 1;
    if (t->clamp_v) { if (y < 0) y = 0; else if (y >= t->h) y = t->h - 1; }
    else y &= t->h - 1;
    if (t->repl) return t->repl[y * t->w + x];

    switch (t->fmt) {
    case 0: case 1: case 2: {
        uint16_t v;
        memcpy(&v, t->data + texel_offset(t, x * 2, y, t->bufw * 2), 2);
        return from16(t->fmt, v);
    }
    case 3: {
        uint32_t v;
        memcpy(&v, t->data + texel_offset(t, x * 4, y, t->bufw * 4), 4);
        return v;
    }
    case 4: {
        uint8_t b = t->data[texel_offset(t, x >> 1, y, t->bufw >> 1)];
        return clut_lookup(t, (x & 1) ? (uint32_t)(b >> 4) : (uint32_t)(b & 0xF));
    }
    case 5:
        return clut_lookup(t, t->data[texel_offset(t, x, y, t->bufw)]);
    case 6: {
        uint16_t v;
        memcpy(&v, t->data + texel_offset(t, x * 2, y, t->bufw * 2), 2);
        return clut_lookup(t, v);
    }
    case 7: {
        uint32_t v;
        memcpy(&v, t->data + texel_offset(t, x * 4, y, t->bufw * 4), 4);
        return clut_lookup(t, v);
    }
    default:
        return 0xFFFF00FFu;          /* DXTn: not decoded yet -- visibly magenta */
    }
}

/* ---- 3b. texture replacement (mods) --------------------------------------
 * A texture is named by a 64-bit FNV-1a hash of its decoded texels (RGBA,
 * palette applied) and its size: the same image gets the same name whatever its
 * format, swizzling or address, and the same texels under another palette get
 * another. mods/<mod>/textures/<16 hex digits>.pam (RGBA PAM) replaces it; the
 * image is resampled to the texture's size. PES6_TEX_DUMP=dir writes every new
 * texture as <name>.pam, which is how the names are found (docs/16 §7).
 * PES6_MOD picks which mod directory applies (the game version, docs/17).
 *
 * Hashing decodes the whole texture, so the result is cached per (address,
 * shape, palette, content sample) -- the same check the GPU path's cache uses
 * -- and nothing runs at all without a mod or a dump directory. */
/* ge_rec.c: mientras se graba (g_rec_on 2) o se reproduce (3), lo que viene de fuera de la memoria
 * de la PSP pasa por estas. */
static void rec_texture(texture *t, int ok);
static void rec_overlay_tex(const uint32_t *px, int w, int h, const pes6_ge_tpt *pts, int count);
static const pes6_ge_mesh *hook_mesh(uint32_t a, int w, int h);
static int hook_body(const uint32_t *cmd, int ncmd, uint32_t v, uint32_t t, int n, const pes6_ge_mesh **mesh);
extern void pes6_render_bridge_capture_body(int db_id, int node, uint64_t tex_key,
                                            const uint32_t *abgr, int w, int h,
                                            float su, float sv, float ou, float ov,
                                            int blend, int blend_a, int blend_b, int blend_eq,
                                            int atest, int atest_ref, int clamp_u, int clamp_v,
                                            const render_lighting *light) __attribute__((weak));
extern void pes6_render_bridge_capture_ball_active(const float model[16],
                                                   const render_lighting *light) __attribute__((weak));
extern void pes6_render_bridge_capture_head_active(uint32_t node, int group, const float *pos, const float *nrm, const float *uv,
                                                   const uint32_t *rgba, uint32_t nv,
                                                   const uint32_t *tri, uint32_t nt, const float model[16],
                                                   const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                                   int blend, int blend_a, int blend_b, int blend_eq,
                                                   int atest, int atest_ref,
                                                   const render_lighting *light) __attribute__((weak));
extern void pes6_render_bridge_capture_ball_prim_active(const float *pos, const float *nrm, const float *uv,
                                                        const uint32_t *rgba, uint32_t nv,
                                                        const uint32_t *tri, uint32_t nt, const float model[16],
                                                        const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                                        int blend, int blend_a, int blend_b, int blend_eq,
                                                        int atest, int atest_ref, int ztest, int zwrite,
                                                        const render_lighting *light) __attribute__((weak));
extern int pes6_p6vk3d_owns3d(void) __attribute__((weak));
extern int pes6_p6vk3d_stream(void) __attribute__((weak));
extern int pes6_p6vk3d_view_wide(void) __attribute__((weak));
extern int pes6_p6vk3d_match(void) __attribute__((weak));
/* stream: P6VK dibuja lo que manda el juego (todas las escenas). bridge: modo de assets nuevos,
 * donde el 3D del partido lo reconstruye el puente y del GE solo sale el 2D. */
static inline int p6vk_stream(void) { return pes6_p6vk3d_stream && pes6_p6vk3d_stream(); }
static inline int p6vk3d_owns(void) { return pes6_p6vk3d_owns3d && pes6_p6vk3d_owns3d(); }
extern void pes6_render_bridge_capture_overlay_pts_active(const pes6_ge_pt *pts, int count) __attribute__((weak));
extern void pes6_render_bridge_capture_overlay_tex_active(const uint32_t *px, int w, int h,
                                                           const pes6_ge_tpt *pts, int count) __attribute__((weak));
extern void pes6_render_bridge_capture_face_active(int db_id, const float world[12],
                                                   const float morph[15], const float eye_uv[4],
                                                   const float eye_ref[4],
                                                   const render_lighting *light) __attribute__((weak));
static int hook_ball(pes6_ge_ball_fn fn, uint32_t v, uint32_t c, const pes6_ge_mesh **mesh);
static const pes6_ge_mesh *hook_scene(const float camera[12], int *count);
static int hook_overlay(const float view[12], pes6_ge_pt *out, int max);

typedef struct { uint64_t name; char path[480]; uint32_t *px; int w, h, common; uint32_t *hd; int hd_w, hd_h; } tr_file;
typedef struct {
    uint32_t addr, clut, sample, shape;
    const uint32_t *repl, *hd;
    int hd_w, hd_h;
    uint64_t name;
    int used;
} tr_slot;

#define TR_SLOTS 4096
static struct {
    int on, inited;
    const char *dump;
    FILE *uv;                    /* PES6_GE_UVDUMP=file,name: where texture `uv_name` lands */
    uint64_t uv_name;
    int uv_all;                  /* ...,all: the texture of every primitive instead */
    int uv_w, uv_h;              /* ...,WxH: every texture of that size, its name and vblank first */
    uint64_t uv_from;            /* PES6_GE_UVDUMP_FROM=vblank: per-vertex lines from then on */
    tr_file *files;
    int nfiles;
    tr_slot slot[TR_SLOTS];
    FILE *dl;                    /* PES6_GE_DLLOG=file: where in the display lists each texture is drawn */
} g_tr;

/* The display list running now: the command's address and the CALLs that led to it. */
#define CALL_DEPTH 32
static uint32_t g_dl_pc;
static const uint32_t (*g_dl_stack)[2];
static const int *g_dl_sp;

static int tr_cmp(const void *a, const void *b) {
    const uint64_t x = ((const tr_file *)a)->name, y = ((const tr_file *)b)->name;
    return x < y ? -1 : x > y;
}

/* ... and among equal names, the version's before mods/common's. */
static int tr_cmp_version_first(const void *a, const void *b) {
    const int c = tr_cmp(a, b);
    return c ? c : ((const tr_file *)a)->common - ((const tr_file *)b)->common;
}

#define TR_COMMON "common"           /* mods/common/: loaded with every mod version (not the original) */

static void tr_scan(const char *mods, const char *only) {
    DIR *top = opendir(mods);
    if (!top) return;
    struct dirent *m;
    while ((m = readdir(top))) {
        const int common = !strcmp(m->d_name, TR_COMMON);
        if (m->d_name[0] == '.' || (only && strcmp(m->d_name, only) && !(common && *only))) continue;
        char dir[400];
        snprintf(dir, sizeof dir, "%s/%s/textures", mods, m->d_name);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *f;
        while ((f = readdir(d))) {
            char *end;
            const uint64_t name = strtoull(f->d_name, &end, 16);
            if (end != f->d_name + 16 || strcmp(end, ".pam")) continue;
            tr_file *n = realloc(g_tr.files, sizeof *n * (size_t)(g_tr.nfiles + 1));
            if (!n) break;
            g_tr.files = n;
            memset(&n[g_tr.nfiles], 0, sizeof *n);
            n[g_tr.nfiles].name = name;
            n[g_tr.nfiles].common = common;
            snprintf(n[g_tr.nfiles].path, sizeof n->path, "%s/%s", dir, f->d_name);
            g_tr.nfiles++;
        }
        closedir(d);
    }
    closedir(top);
    qsort(g_tr.files, (size_t)g_tr.nfiles, sizeof *g_tr.files, tr_cmp_version_first);
    int k = 0;                                   /* one file per name: the version's */
    for (int i = 0; i < g_tr.nfiles; i++)
        if (!k || g_tr.files[i].name != g_tr.files[k - 1].name) g_tr.files[k++] = g_tr.files[i];
    g_tr.nfiles = k;
}

/* RGBA PAM (P7, DEPTH 4, MAXVAL 255) -> 0xAABBGGRR texels. */
static uint32_t *tr_read_pam(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char line[128];
    int depth = 0, maxval = 0;
    *w = *h = 0;
    if (!fgets(line, sizeof line, f) || strncmp(line, "P7", 2)) { fclose(f); return NULL; }
    while (fgets(line, sizeof line, f) && strncmp(line, "ENDHDR", 6)) {
        sscanf(line, "WIDTH %d", w); sscanf(line, "HEIGHT %d", h);
        sscanf(line, "DEPTH %d", &depth); sscanf(line, "MAXVAL %d", &maxval);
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

/* A replacement larger than the texture it replaces is kept at its own size too (*hd): the GPU
 * rasterizer draws it as it is (a sharper picture, docs/31); the software one samples px. */
static const uint32_t *tr_lookup(uint64_t name, int w, int h, const tr_file **hd) {
    tr_file key = { .name = name };
    tr_file *e = bsearch(&key, g_tr.files, (size_t)g_tr.nfiles, sizeof key, tr_cmp);
    *hd = NULL;
    if (!e) return NULL;
    if (!e->px || e->w != w || e->h != h) {
        int sw, sh;
        uint32_t *src = tr_read_pam(e->path, &sw, &sh);
        if (!src) { fprintf(stderr, "[ge] cannot read %s\n", e->path); return NULL; }
        uint32_t *px = malloc((size_t)w * (size_t)h * 4);
        if (!px) { free(src); return NULL; }
        for (int y = 0; y < h; y++)               /* nearest-neighbour resample */
            for (int x = 0; x < w; x++) px[y * w + x] = src[(y * sh / h) * sw + x * sw / w];
        free(e->px);
        free(e->hd);
        e->hd = NULL;
        if (sw > w || sh > h) { e->hd = src; e->hd_w = sw; e->hd_h = sh; }
        else free(src);
        e->px = px; e->w = w; e->h = h;
    }
    if (e->hd) *hd = e;
    return e->px;
}

static void tr_dump(uint64_t name, const uint32_t *px, int w, int h) {
    char path[600];
    snprintf(path, sizeof path, "%s/%016llx.pam", g_tr.dump, (unsigned long long)name);
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return; }
    if (!(f = fopen(path, "wb"))) return;
    fprintf(f, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", w, h);
    fwrite(px, 4, (size_t)w * (size_t)h, f);
    fclose(f);
    char png[600];
    snprintf(png, sizeof png, "%s/%016llx.png", g_tr.dump, (unsigned long long)name);
    pes6_png_save(png, px, w, h);        /* la misma textura ya decodificada, en PNG (docs/49) */
}

/* What identifies a bound texture's content, for the replacement lookup and the GPU path's texture
 * cache alike: 48 evenly spaced 8-byte samples of its texels, and its palette. Worked out once
 * per draw (both used to do it, and to hash the 1 KB palette byte by byte on each of its ~8 000
 * changes a second: 10 % of the game thread, docs/32). The palette's hash follows its generation. */
static void tex_hash(texture *t) {
    static const int BITS[8] = { 16, 16, 16, 32, 4, 8, 16, 32 };
    static uint32_t clut_gen = 0xFFFFFFFFu, clut_hash;
    if (t->hashed) return;
    t->hashed = 1;
    t->clut_hash = 0;
    if (t->fmt >= 4 && t->fmt <= 7) {
        if (clut_gen != g_clut_gen) {
            uint64_t a = 1469598103934665603ull, w;
            for (size_t i = 0; i < sizeof S.clut; i += 8) { memcpy(&w, S.clut + i, 8); a = (a ^ w) * 1099511628211ull; }
            clut_gen = g_clut_gen;
            clut_hash = (uint32_t)(a ^ (a >> 32));
        }
        t->clut_hash = clut_hash * 31u + (uint32_t)(t->clut_fmt | t->clut_shift << 4 | t->clut_mask << 12 | t->clut_start << 20);
    }
    const size_t bytes = (size_t)t->bufw * (size_t)t->h * (size_t)BITS[t->fmt & 7] / 8;
    uint64_t acc = 1469598103934665603ull;
    if (bytes >= 8)
        for (int i = 0; i < 48; i++) {
            uint64_t v;
            memcpy(&v, t->data + (bytes - 8) * (size_t)i / 47, 8);
            acc = (acc ^ v) * 1099511628211ull;
        }
    /* The game's glyph caches (128x128, 4-bit, menu text) gain a character in place, a few hundred
     * bytes the samples rarely hit (PES6_TEX_MISSCHECK found two before kick-off): the GPU path
     * would keep the cell's old texels. Small 4-bit textures are hashed whole, once per vblank and
     * address (~15 a vblank in a match, ~100 KB). */
    if (t->fmt == 4 && bytes <= 16384) {
        static struct { const uint8_t *data; uint64_t vblank; uint64_t hash; } memo[1024];
        const uint64_t vb = psp_display_vblanks();
        const size_t k = ((uintptr_t)t->data >> 5) & 1023;
        if (memo[k].data != t->data || memo[k].vblank != vb) {
            uint64_t f = 1469598103934665603ull, v;
            for (size_t i = 0; i + 8 <= bytes; i += 8) { memcpy(&v, t->data + i, 8); f = (f ^ v) * 1099511628211ull; }
            memo[k].data = t->data; memo[k].vblank = vb; memo[k].hash = f;
        }
        acc ^= memo[k].hash * 31u;
    }
    t->sample = (uint32_t)(acc ^ (acc >> 32));
    /* PES6_TEX_MISSCHECK=1: report a texture whose content changed while its identity did not.
     * Checked on its first draw of each vblank (cheap enough for the phone); the first 4 misses of
     * each address are logged, with the size in memory (bufw) that decides the hashing. */
    static int misscheck = -1;
    if (misscheck < 0) misscheck = getenv("PES6_TEX_MISSCHECK") != NULL;
    if (misscheck && bytes >= 8 && bytes <= 512 * 1024) {
        static struct { const uint8_t *data; uint64_t vblank; uint32_t sample; uint64_t hash; int told; } seen[4096];
        const uint64_t vb = psp_display_vblanks();
        const size_t k = ((uintptr_t)t->data >> 4) & 4095;
        if (seen[k].data != t->data || seen[k].vblank != vb) {
            uint64_t f = 1469598103934665603ull, v;
            for (size_t i = 0; i + 8 <= bytes; i += 8) { memcpy(&v, t->data + i, 8); f = (f ^ v) * 1099511628211ull; }
            if (seen[k].data == t->data && seen[k].sample == t->sample && seen[k].hash != f && seen[k].told < 4) {
                seen[k].told++;
                fprintf(stderr, "[texmiss] vblank %llu %dx%d bufw %d fmt %d swz %d (%zu bytes) at %08X: content changed, identity did not\n",
                        (unsigned long long)vb, t->w, t->h, t->bufw, t->fmt, t->swizzled, bytes,
                        (unsigned)((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8 | S.cmd[C_TEXADDR0]));
            }
            if (seen[k].data != t->data) seen[k].told = 0;
            seen[k].data = t->data; seen[k].vblank = vb; seen[k].sample = t->sample; seen[k].hash = f;
        }
    }
}

/* Copia ABGR (0xAABB GGRR) de la textura enlazada en el GE para el puente del motor propio.
 * Usa la sustitucion (mods/caras/kits) si existe; si no, decodifica la textura de la PSP una vez
 * por identidad de contenido y la guarda en una cache pequena. */
static const uint32_t *bridge_tex_snapshot(const texture *src, int *w, int *h, uint64_t *key) {
    texture t = *src;
    if ((t.repl || t.hd) && t.w > 0 && t.h > 0) {
        const uint32_t *px = t.hd && t.hd_w > 0 && t.hd_h > 0 ? t.hd : t.repl;
        if (!px) return NULL;
        const int tw = t.hd && t.hd_w > 0 && t.hd_h > 0 ? t.hd_w : t.w;
        const int th = t.hd && t.hd_w > 0 && t.hd_h > 0 ? t.hd_h : t.h;
        *w = tw; *h = th;
        *key = (uint64_t)(uintptr_t)px * 1099511628211ull ^ ((uint64_t)tw << 32) ^ (uint64_t)th;
        return px;
    }
    if (!t.data || t.w <= 0 || t.h <= 0 || t.w > 1024 || t.h > 1024) return NULL;
    tex_hash(&t);
    uint64_t k = (uint64_t)(uintptr_t)t.data * 1099511628211ull;
    k = (k ^ ((uint64_t)t.w << 32) ^ (uint64_t)t.h) * 1099511628211ull;
    k = (k ^ ((uint64_t)t.bufw << 16) ^ ((uint64_t)t.fmt << 48) ^ ((uint64_t)t.swizzled << 56)) * 1099511628211ull;
    k = (k ^ ((uint64_t)t.clut_hash << 1) ^ ((uint64_t)t.sample << 33)) * 1099511628211ull;
    k = (k ^ (uint64_t)t.clut_fmt ^ ((uint64_t)t.clut_shift << 8) ^ ((uint64_t)t.clut_mask << 16) ^ ((uint64_t)t.clut_start << 32));
    static struct { int used; uint64_t key, stamp; uint32_t *px; int w, h; } cache[64];
    static uint64_t clock;
    for (int i = 0; i < 64; i++) {
        if (!cache[i].used) continue;
        if (cache[i].key == k && cache[i].w == t.w && cache[i].h == t.h) {
            cache[i].stamp = ++clock;
            *w = cache[i].w; *h = cache[i].h; *key = k;
            return cache[i].px;
        }
    }
    int slot = -1;
    for (int i = 0; i < 64; i++) {
        if (!cache[i].used) { slot = i; break; }
        if (slot < 0 || cache[i].stamp < cache[slot].stamp) slot = i;
    }
    if (slot < 0) return NULL;
    const size_t n = (size_t)t.w * (size_t)t.h;
    uint32_t *px = (uint32_t *)malloc(n * sizeof *px);
    if (!px) return NULL;
    for (int y = 0; y < t.h; y++)
        for (int x = 0; x < t.w; x++)
            px[(size_t)y * (size_t)t.w + (size_t)x] = tex_fetch(&t, x, y);
    free(cache[slot].px);
    cache[slot].used = 1; cache[slot].key = k; cache[slot].stamp = ++clock;
    cache[slot].px = px; cache[slot].w = t.w; cache[slot].h = t.h;
    *w = t.w; *h = t.h; *key = k;
    return px;
}

static void texrepl_apply(texture *t, uint32_t addr) {
    tex_hash(t);
    const uint32_t ch = t->clut_hash, sample = t->sample;
    const uint32_t shape = (uint32_t)(t->w | t->h << 11 | t->fmt << 22 | t->swizzled << 26) ^ (uint32_t)t->bufw << 27;
    uint32_t hsh = (addr * 2654435761u) ^ (ch * 40503u) ^ sample ^ shape;
    hsh ^= hsh >> 15;
    tr_slot *victim = NULL;
    for (int p = 0; p < 8; p++) {
        tr_slot *e = &g_tr.slot[(hsh + (uint32_t)p) % TR_SLOTS];
        if (e->used && e->addr == addr && e->clut == ch && e->sample == sample && e->shape == shape) {
            t->repl = e->repl;
            t->hd = e->hd; t->hd_w = e->hd_w; t->hd_h = e->hd_h;
            t->name = e->name;
            return;
        }
        if (!victim || !e->used) victim = e;
    }

    static uint32_t px[1024 * 1024];
    uint64_t name = 1469598103934665603ull;
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            const uint32_t c = px[y * t->w + x] = tex_fetch(t, x, y);
            for (int k = 0; k < 4; k++) name = (name ^ ((c >> (8 * k)) & 0xFF)) * 1099511628211ull;
        }
    name = (name ^ (uint64_t)(t->w << 16 | t->h)) * 1099511628211ull;
    if (g_tr.dump) tr_dump(name, px, t->w, t->h);
    victim->used = 1;
    victim->addr = addr; victim->clut = ch; victim->sample = sample; victim->shape = shape;
    const tr_file *hd = NULL;
    victim->repl = g_tr.nfiles ? tr_lookup(name, t->w, t->h, &hd) : NULL;
    victim->hd = hd ? hd->hd : NULL;
    victim->hd_w = hd ? hd->hd_w : 0; victim->hd_h = hd ? hd->hd_h : 0;
    victim->name = t->name = name;
    t->repl = victim->repl;
    t->hd = victim->hd; t->hd_w = victim->hd_w; t->hd_h = victim->hd_h;
}

/* pes6_ge_set_tex_swap: the texture being bound, for base(). Several subscribers (faces, kits):
 * the first one that returns texels wins. */
#define MAX_SWAPS 6
static pes6_ge_tex_swap_fn g_swap[MAX_SWAPS];
static int g_nswap;
static struct { const uint32_t *px; int w, h; } g_swap_hd;   /* what the last swap offered as HD */
static const texture *g_swap_tex;

static const uint32_t *swap_base(void) {
    static uint32_t px[1024 * 1024];
    const texture *t = g_swap_tex;
    if (t->repl) return t->repl;
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) px[y * t->w + x] = tex_fetch(t, x, y);
    return px;
}

uint32_t *pes6_ge_mip_chain(const uint32_t *px, int w, int h, int max, pes6_mips *m) {
    if (!px || w <= 0 || h <= 0) return NULL;
    if (max > 16) max = 16;
    int n = 1;
    size_t total = (size_t)w * h;
    m->w[0] = w;
    m->h[0] = h;
    m->off[0] = 0;
    while (n < max && (m->w[n - 1] > 1 || m->h[n - 1] > 1)) {
        const int lw = m->w[n - 1] > 1 ? m->w[n - 1] / 2 : 1, lh = m->h[n - 1] > 1 ? m->h[n - 1] / 2 : 1;
        m->w[n] = lw;
        m->h[n] = lh;
        m->off[n] = total;
        total += (size_t)lw * lh;
        n++;
    }
    uint32_t *buf = malloc(total * 4);
    if (!buf) return NULL;
    memcpy(buf, px, (size_t)w * h * 4);
    for (int i = 1; i < n; i++) {
        const uint32_t *up = buf + m->off[i - 1];
        uint32_t *out = buf + m->off[i];
        const int pw = m->w[i - 1], ph = m->h[i - 1];
        for (int y = 0; y < m->h[i]; y++)
            for (int x = 0; x < m->w[i]; x++) {
                const uint32_t a = up[(size_t)(2 * y) * pw + 2 * x];
                const uint32_t b = up[(size_t)(2 * y) * pw + (2 * x + 1 < pw ? 2 * x + 1 : 2 * x)];
                const uint32_t c = up[(size_t)(2 * y + 1 < ph ? 2 * y + 1 : 2 * y) * pw + 2 * x];
                const uint32_t d = up[(size_t)(2 * y + 1 < ph ? 2 * y + 1 : 2 * y) * pw + (2 * x + 1 < pw ? 2 * x + 1 : 2 * x)];
                uint32_t r = ((a & 0xFF) + (b & 0xFF) + (c & 0xFF) + (d & 0xFF)) / 4;
                uint32_t g = (((a >> 8) & 0xFF) + ((b >> 8) & 0xFF) + ((c >> 8) & 0xFF) + ((d >> 8) & 0xFF)) / 4;
                uint32_t bl = (((a >> 16) & 0xFF) + ((b >> 16) & 0xFF) + ((c >> 16) & 0xFF) + ((d >> 16) & 0xFF)) / 4;
                uint32_t al = ((a >> 24) + (b >> 24) + (c >> 24) + (d >> 24)) / 4;
                out[(size_t)y * m->w[i] + x] = r | g << 8 | bl << 16 | al << 24;
            }
    }
    m->n = n;
    m->buf = buf;
    return buf;
}

void pes6_ge_swap_hd(const uint32_t *px, int w, int h) {
    g_swap_hd.px = px;
    g_swap_hd.w = w;
    g_swap_hd.h = h;
}

int pes6_ge_tex_format(void) {
    return g_swap_tex ? g_swap_tex->fmt : -1;
}

uint32_t pes6_ge_tex_clut(int index) {
    if (!g_swap_tex || !g_swap_tex->clut_mask) return 0;
    return clut_lookup(g_swap_tex, (uint32_t)index & 0xFF);
}

float pes6_ge_model_scale(void) {
    const float *W = S.world, *V = S.view, *P = S.proj;
    const float vx = W[9] * V[0] + W[10] * V[3] + W[11] * V[6] + V[9];
    const float vy = W[9] * V[1] + W[10] * V[4] + W[11] * V[7] + V[10];
    const float vz = W[9] * V[2] + W[10] * V[5] + W[11] * V[8] + V[11];
    const float cw = vx * P[3] + vy * P[7] + vz * P[11] + P[15];
    return cw > 1e-6f ? P[5] * 136.0f / cw : 1e9f;
}

void pes6_ge_set_tex_swap(pes6_ge_tex_swap_fn fn) {
    g_nswap = 0;
    g_swap[g_nswap++] = fn;
    g_tr.on = g_tr.on || fn;
}

void pes6_ge_add_tex_swap(pes6_ge_tex_swap_fn fn) {
    if (!fn) return;
    for (int i = 0; i < g_nswap; i++)                 /* already there (a second init) */
        if (g_swap[i] == fn) return;
    if (g_nswap == MAX_SWAPS) return;
    g_swap[g_nswap++] = fn;
    g_tr.on = 1;
}

/* Run on the first texture, not at GE init: the host may pick the game version
 * (and with it PES6_MOD) after starting the GE -- its launcher draws with it.
 * PES6_MOD=<name> loads only mods/<name>; set but empty (the original game), none; unset, all.
 * mods/common/ comes with every mod (a version's own file wins over its copy there). */
static void texrepl_init(void) {
    g_tr.inited = 1;
    const char *mods = getenv("PES6_MODS"), *only = getenv("PES6_MOD");
    tr_scan(mods && *mods ? mods : "mods", only);
    g_tr.dump = getenv("PES6_TEX_DUMP");
    if (g_tr.dump && !*g_tr.dump) g_tr.dump = NULL;
    /* PES6_GE_UVDUMP=file,<16 hex>: every vertex drawn with that texture, as
     * "u v x y z" (texels; model-space position, after skinning) -- which part of
     * a model each area of its texture covers (docs/28 §3); with "all" instead
     * of a name, one line per (texture, vertex buffer, vertex type), the first
     * time it is drawn: name, vblank, primitive, size, vertices, vertex type,
     * vertex address (which mesh it dresses); and every 30 vblanks, for skinned
     * textures of kit size, "P name vblank x y z" (the first bone's place in view
     * space: which side of the pitch a kit plays on); with WxH (e.g. 32x64, the faces), the
     * vertices of every texture of that size, each line starting with its name and vblank */
    const char *uv = getenv("PES6_GE_UVDUMP");
    const char *comma = uv ? strchr(uv, ',') : NULL;
    if (comma) {
        char path[400];
        snprintf(path, sizeof path, "%.*s", (int)(comma - uv), uv);
        g_tr.uv_name = strtoull(comma + 1, NULL, 16);
        g_tr.uv_all = !strcmp(comma + 1, "all");
        if (sscanf(comma + 1, "%dx%d", &g_tr.uv_w, &g_tr.uv_h) == 2) g_tr.uv_name = 0;
        else g_tr.uv_w = g_tr.uv_h = 0;
        const char *from = getenv("PES6_GE_UVDUMP_FROM");
        g_tr.uv_from = from ? strtoull(from, NULL, 10) : 0;
        g_tr.uv = fopen(path, "w");
    }
    /* PES6_GE_DLLOG=file: for each (texture, vertex buffer, vertex type), the first time,
     * "name WxH texels pc call..." -- where the texels are, the PRIM's address and the return addresses of the CALLs that
     * reached it (which display list, and which model inside it, draws a texture) */
    const char *dl = getenv("PES6_GE_DLLOG");
    if (dl && *dl && (g_tr.dl = fopen(dl, "w"))) setvbuf(g_tr.dl, NULL, _IOLBF, 0);
    g_tr.on = g_tr.nfiles > 0 || g_tr.dump || g_tr.uv || g_tr.dl || g_nswap > 0;
    if (g_tr.nfiles) fprintf(stderr, "[ge] %d replacement texture(s) from %s\n", g_tr.nfiles,
                             mods && *mods ? mods : "mods");
}

/* Resolve the level-0 texture from the registers. Returns 0 if texturing is
 * off or the texture cannot be read (then the primitive is drawn untextured,
 * which shows its shape and vertex colour instead of nothing). */
static int texture_setup_slow(texture *t, uint32_t addr);
static void texture_swap(texture *t, uint32_t addr) {
    if (!t->data || !g_nswap || !t->name) return;
    g_swap_tex = t;
    g_swap_hd.px = NULL;
    for (int i = 0; i < g_nswap; i++) {
        const uint32_t *r = g_swap[i](t->name, t->w, t->h, addr, swap_base);
        if (r) {
            t->repl = r;
            t->hd = NULL;
            if (g_swap_hd.px && g_swap_hd.w > t->w && g_swap_hd.h >= t->h) {
                t->hd = g_swap_hd.px;
                t->hd_w = g_swap_hd.w;
                t->hd_h = g_swap_hd.h;
            }
            return;
        }
    }
}

static int texture_setup_live(texture *t);
static int texture_setup(texture *t) {
    const int ok = texture_setup_live(t);
    if (atomic_load_explicit(&g_rec_on, memory_order_relaxed) >= 2) rec_texture(t, ok);
    return ok;
}

static int texture_setup_live(texture *t) {
    if (!(S.cmd[C_TEXENABLE] & 1)) return 0;
    uint32_t addr = ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0];
    if (addr < 0x04000000u) addr = vram_addr(addr);
    /* Most PRIMs draw with the texture of the one before. Resolving it again (48 scattered reads of
     * its texels, the replacement lookup) was ~15 % of the GE thread (docs/32 §13). Reused while the
     * registers, the palette and g_tex_epoch (new list, block transfer) are the same; textures in
     * VRAM (render targets) are always resolved again. The face swap depends on who is drawn: it
     * still runs every time. */
    static struct { uint32_t k[9]; texture t; int ok, valid; } memo;
    const uint32_t key[9] = { S.cmd[C_TEXADDR0], S.cmd[C_TEXBUFW0], S.cmd[C_TEXSIZE0], S.cmd[C_TEXFORMAT],
                              S.cmd[C_TEXMODE], S.cmd[C_TEXWRAP], S.cmd[C_CLUTFORMAT], g_clut_gen, g_tex_epoch };
    static int memo_on = -1;                     /* PES6_TEX_MEMO=0 turns it off (measuring) */
    if (memo_on < 0) { const char *e = getenv("PES6_TEX_MEMO"); memo_on = !(e && *e == '0'); }
    const int in_vram = !memo_on || (addr >= 0x04000000u && addr < 0x04800000u);
    if (memo.valid && !in_vram && !memcmp(memo.k, key, sizeof key)) {
        g_tex_memo_hits++;
        if (!memo.ok) return 0;
        *t = memo.t;
        texture_swap(t, addr);
        return t->data != NULL;
    }
    g_tex_memo_miss++;
    memo.valid = 0;
    const int ok = texture_setup_slow(t, addr);
    if (!in_vram) {
        memcpy(memo.k, key, sizeof key);
        memo.ok = ok;
        if (ok) { tex_hash(t); memo.t = *t; }
        memo.valid = 1;
    }
    texture_swap(t, addr);
    return ok;
}

static int texture_setup_slow(texture *t, uint32_t addr) {
    t->bufw = (int)(S.cmd[C_TEXBUFW0] & 0xFFFF);
    t->w = 1 << (S.cmd[C_TEXSIZE0] & 0xF);
    t->h = 1 << ((S.cmd[C_TEXSIZE0] >> 8) & 0xF);
    t->fmt = (int)(S.cmd[C_TEXFORMAT] & 0xF);
    t->swizzled = (int)(S.cmd[C_TEXMODE] & 1);
    t->clamp_u = (int)(S.cmd[C_TEXWRAP] & 1);
    t->clamp_v = (int)((S.cmd[C_TEXWRAP] >> 8) & 1);
    t->clut_fmt = (int)(S.cmd[C_CLUTFORMAT] & 3);
    t->clut_shift = (int)((S.cmd[C_CLUTFORMAT] >> 2) & 0x1F);
    t->clut_mask = (int)((S.cmd[C_CLUTFORMAT] >> 8) & 0xFF);
    t->clut_start = (int)(((S.cmd[C_CLUTFORMAT] >> 16) & 0x1F) << 4);
    if (t->bufw <= 0 || t->w > 1024 || t->h > 1024) return 0;
    if (t->bufw < t->w && t->fmt != 4) {
        /* A buffer narrower than the texture: sampling stays inside bufw. */
        if (t->bufw < 1) return 0;
    }
    static const int bytes_per_texel_x2[8] = { 4, 4, 4, 8, 1, 2, 4, 8 };
    if (t->fmt > 7) return 0;
    /* A swizzled texture is at least one 16-byte block wide: a 16x16 4-bit one (the replay
     * banner's single digits) has 16-byte rows although its bufw says 8. With the 8, its rows
     * 8-15 were read from rows 0-7: two squashed copies of the digit's top half (docs/13). */
    if (t->swizzled && t->bufw * bytes_per_texel_x2[t->fmt] < 32) t->bufw = 32 / bytes_per_texel_x2[t->fmt];
    uint32_t rowbytes = (uint32_t)t->bufw * (uint32_t)bytes_per_texel_x2[t->fmt] / 2;
    uint32_t rows = (uint32_t)(t->swizzled ? (t->h + 7) & ~7 : t->h);
    uint32_t need = rowbytes * rows;
    if (t->swizzled) need = (need + 127) & ~127u;
    t->data = (const uint8_t *)psp_mem_ptr(addr, need ? need : 4);
    t->repl = NULL;
    t->hd = NULL;
    t->hashed = 0;
    t->name = 0;
    t->addr = addr;
    if (!g_tr.inited) texrepl_init();
    if (t->data && g_tr.on) texrepl_apply(t, addr);
    return t->data != NULL;
}

/* ---- 4. pixel pipeline --------------------------------------------------- */

typedef struct {
    uint8_t  *fb;                /* host pointer to the colour buffer */
    uint16_t *zb;                /* host pointer to the depth buffer, or NULL */
    int fb_stride, zb_stride, fb_fmt;
    int sx0, sy0, sx1, sy1;      /* scissor, inclusive */

    int clear, clear_color, clear_alpha, clear_depth;
    int textured, tex_func, tex_alpha;
    int atest, atest_func, atest_ref, atest_mask;
    int ztest, ztest_func, zwrite;
    int blend, blend_a, blend_b, blend_eq;
    int gouraud;
    uint32_t write_mask;         /* bits set are NOT written */
    uint32_t fix_a, fix_b, env;
    texture tex;
    int linear;                  /* TEXFILTER asks for bilinear (magnifying) */
    int min_linear;              /* ...and when the texture is minified */
    int nmip;                    /* levels below the first (0: no mipmapping) */
    int mip_linear;              /* blend the two nearest levels */
    int lod_mode;                /* TEXLEVEL: 0 from the slope on screen, 1 the bias alone */
    float lod_bias;
    struct { const uint8_t *data; int w, h, bufw; } mip[7];
    int fog;                     /* fog on: vertices carry the factor */
    uint32_t fog_col;
    int dither;                  /* add dmx[y & 3][x & 3] before the colour is stored */
    int8_t dmx[4][4];
    uint64_t *npix;              /* where to count pixels (per thread) */
    int capture;                 /* P6VK: los triangulos van a su capa en vez de rasterizarse */
} draw_ctx;

static inline int compare(int func, int a, int b) {
    switch (func) {
    case 0: return 0;
    case 1: return 1;
    case 2: return a == b;
    case 3: return a != b;
    case 4: return a < b;
    case 5: return a <= b;
    case 6: return a > b;
    default: return a >= b;
    }
}

static inline uint32_t fb_read(const draw_ctx *c, int x, int y) {
    if (c->fb_fmt == 3) {
        uint32_t v;
        memcpy(&v, c->fb + ((size_t)y * (size_t)c->fb_stride + (size_t)x) * 4, 4);
        return v;
    }
    uint16_t v;
    memcpy(&v, c->fb + ((size_t)y * (size_t)c->fb_stride + (size_t)x) * 2, 2);
    return from16(c->fb_fmt, v);
}

static inline void fb_write(const draw_ctx *c, int x, int y, uint32_t col) {
    if (c->fb_fmt == 3) {
        memcpy(c->fb + ((size_t)y * (size_t)c->fb_stride + (size_t)x) * 4, &col, 4);
    } else {
        uint16_t v = (uint16_t)to16(c->fb_fmt, col);
        memcpy(c->fb + ((size_t)y * (size_t)c->fb_stride + (size_t)x) * 2, &v, 2);
    }
}

/* One blend factor, per channel (0..255). `self` is the colour the factor
 * multiplies' counterpart: for the source factor selector 0/1 mean the
 * destination colour, for the destination factor they mean the source. */
static inline void blend_factor(int sel, uint32_t other, int sa, int da, uint32_t fix, int f[3]) {
    int v;
    switch (sel) {
    case 0: f[0] = CR(other); f[1] = CG(other); f[2] = CB(other); return;
    case 1: f[0] = 255 - CR(other); f[1] = 255 - CG(other); f[2] = 255 - CB(other); return;
    case 2: v = sa; break;
    case 3: v = 255 - sa; break;
    case 4: v = da; break;
    case 5: v = 255 - da; break;
    case 6: v = 2 * sa; if (v > 255) v = 255; break;
    case 7: v = 255 - 2 * sa; if (v < 0) v = 0; break;
    case 8: v = 2 * da; if (v > 255) v = 255; break;
    case 9: v = 255 - 2 * da; if (v < 0) v = 0; break;
    default: f[0] = CR(fix); f[1] = CG(fix); f[2] = CB(fix); return;
    }
    f[0] = f[1] = f[2] = v;
}

static inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* Write one fragment: colour `col` (vertex colour already combined with the
 * texture), depth `z`. */
static inline void fragment(const draw_ctx *c, int x, int y, int z, uint32_t col) {
    if (c->clear) {
        uint32_t dst = fb_read(c, x, y), out = dst;
        if (c->clear_color) out = (out & 0xFF000000u) | (col & 0x00FFFFFFu);
        if (c->clear_alpha) out = (out & 0x00FFFFFFu) | (col & 0xFF000000u);
        if (out != dst || c->clear_color || c->clear_alpha) fb_write(c, x, y, out);
        if (c->clear_depth && c->zb) c->zb[(size_t)y * (size_t)c->zb_stride + (size_t)x] = (uint16_t)z;
        (*c->npix)++;
        return;
    }

    if (c->atest && !compare(c->atest_func, CA(col) & c->atest_mask, c->atest_ref & c->atest_mask))
        return;

    uint16_t *zp = c->zb ? &c->zb[(size_t)y * (size_t)c->zb_stride + (size_t)x] : NULL;
    if (c->ztest && zp && !compare(c->ztest_func, z, (int)*zp)) {
        if (g_zfail_log > 0) {
            g_zfail_log--;
            fprintf(stderr, "[ge] zfail at (%d,%d): fragment z=%d, buffer z=%d (prim %llu)\n", x, y, z,
                    (int)*zp, (unsigned long long)g_stats.prims);
        }
        return;
    }

    if (c->blend || c->write_mask) {
        uint32_t dst = fb_read(c, x, y);
        if (c->blend && c->blend_eq == 0 && c->blend_a == 2 && c->blend_b == 3 && CA(col) == 255) {
            /* Ordinary alpha blending of an opaque fragment: the source wins. */
            col = (col & 0x00FFFFFFu) | (dst & 0xFF000000u);
        } else if (c->blend) {
            int fa[3], fb[3];
            int sa = CA(col), da = CA(dst);
            blend_factor(c->blend_a, dst, sa, da, c->fix_a, fa);
            blend_factor(c->blend_b, col, sa, da, c->fix_b, fb);
            int s[3] = { CR(col), CG(col), CB(col) }, d[3] = { CR(dst), CG(dst), CB(dst) }, o[3];
            for (int i = 0; i < 3; i++) {
                switch (c->blend_eq) {
                case 0:  o[i] = (s[i] * fa[i] + d[i] * fb[i]) / 255; break;
                case 1:  o[i] = (s[i] * fa[i] - d[i] * fb[i]) / 255; break;
                case 2:  o[i] = (d[i] * fb[i] - s[i] * fa[i]) / 255; break;
                case 3:  o[i] = s[i] < d[i] ? s[i] : d[i]; break;
                case 4:  o[i] = s[i] > d[i] ? s[i] : d[i]; break;
                default: o[i] = abs(s[i] - d[i]); break;
                }
                o[i] = clamp255(o[i]);
            }
            /* The alpha channel is the stencil buffer on this hardware;
             * blending never touches it. */
            col = RGBA(o[0], o[1], o[2], da);
        }
        if (c->write_mask) col = (col & ~c->write_mask) | (dst & c->write_mask);
    }
    if (c->dither) {
        const int d = c->dmx[y & 3][x & 3];
        col = RGBA(clamp255(CR(col) + d), clamp255(CG(col) + d), clamp255(CB(col) + d), CA(col));
    }
    fb_write(c, x, y, col);
    if (zp && c->zwrite && c->ztest) *zp = (uint16_t)z;
    (*c->npix)++;
}

/* Four texels around (u, v), weighted in sixteenths as the GE does. */
static inline uint32_t tex_bilinear(const texture *t, float u, float v) {
    const int fu = (int)floorf(u * 16.0f) - 8, fv = (int)floorf(v * 16.0f) - 8;
    const int x = fu >> 4, y = fv >> 4, a = fu & 15, b = fv & 15;
    const uint32_t p = tex_fetch(t, x, y), q = tex_fetch(t, x + 1, y),
                   r = tex_fetch(t, x, y + 1), s = tex_fetch(t, x + 1, y + 1);
    const int wp = (16 - a) * (16 - b), wq = a * (16 - b), wr = (16 - a) * b, ws = a * b;
#define MIX(C) ((C(p) * wp + C(q) * wq + C(r) * wr + C(s) * ws) >> 8)
    return RGBA(MIX(CR), MIX(CG), MIX(CB), MIX(CA));
#undef MIX
}

/* Fade towards the fog colour: f = 1 leaves the fragment as it is. Alpha stays. */
static inline uint32_t fog_apply(uint32_t col, uint32_t fog, float f) {
    const int k = clamp255((int)(f * 255.0f + 0.5f));
#define MIX(C) ((C(col) * k + C(fog) * (255 - k) + 255) >> 8)
    return RGBA(MIX(CR), MIX(CG), MIX(CB), CA(col));
#undef MIX
}

/* Level `n` of the texture as a texture of its own (same format and palette). */
static inline texture mip_level(const draw_ctx *c, int n) {
    texture t = c->tex;
    if (n > 0) { t.data = c->mip[n - 1].data; t.w = c->mip[n - 1].w; t.h = c->mip[n - 1].h; t.bufw = c->mip[n - 1].bufw; }
    return t;
}

/* The texel colour at (u, v), in level-0 texels, with level of detail `lod`. */
static inline uint32_t tex_sample(const draw_ctx *c, float u, float v, float lod) {
    const int linear = lod > 0.0f ? c->min_linear : c->linear;
    if (!c->nmip || lod <= 0.0f)
        return linear ? tex_bilinear(&c->tex, u, v) : tex_fetch(&c->tex, (int)floorf(u), (int)floorf(v));
    if (lod > (float)c->nmip) lod = (float)c->nmip;
    const int l0 = c->mip_linear ? (int)lod : (int)(lod + 0.5f);
    const int k = c->mip_linear && l0 < c->nmip ? (int)((lod - (float)l0) * 16.0f) : 0;
    uint32_t col[2] = { 0, 0 };
    for (int i = 0; i < (k ? 2 : 1); i++) {
        const texture t = mip_level(c, l0 + i);
        const float su = u * (float)t.w / (float)c->tex.w, sv = v * (float)t.h / (float)c->tex.h;
        col[i] = linear ? tex_bilinear(&t, su, sv) : tex_fetch(&t, (int)floorf(su), (int)floorf(sv));
    }
    if (!k) return col[0];
#define MIX(C) ((C(col[0]) * (16 - k) + C(col[1]) * k) >> 4)
    return RGBA(MIX(CR), MIX(CG), MIX(CB), MIX(CA));
#undef MIX
}

/* Combine the interpolated vertex colour with the texel (the "texture
 * function"). */
static inline uint32_t shade(const draw_ctx *c, uint32_t vc, float u, float v, float lod) {
    if (!c->textured) return vc;
    const uint32_t t = tex_sample(c, u, v, lod);
    int r, g, b, a;
    switch (c->tex_func) {
    case 0:                                         /* modulate */
        r = CR(vc) * CR(t) / 255; g = CG(vc) * CG(t) / 255; b = CB(vc) * CB(t) / 255;
        a = c->tex_alpha ? CA(vc) * CA(t) / 255 : CA(vc);
        break;
    case 1:                                         /* decal */
        if (c->tex_alpha) {
            int ta = CA(t);
            r = (CR(vc) * (255 - ta) + CR(t) * ta) / 255;
            g = (CG(vc) * (255 - ta) + CG(t) * ta) / 255;
            b = (CB(vc) * (255 - ta) + CB(t) * ta) / 255;
        } else { r = CR(t); g = CG(t); b = CB(t); }
        a = CA(vc);
        break;
    case 2:                                         /* blend with the env colour */
        r = (CR(vc) * (255 - CR(t)) + CR(c->env) * CR(t)) / 255;
        g = (CG(vc) * (255 - CG(t)) + CG(c->env) * CG(t)) / 255;
        b = (CB(vc) * (255 - CB(t)) + CB(c->env) * CB(t)) / 255;
        a = c->tex_alpha ? CA(vc) * CA(t) / 255 : CA(vc);
        break;
    case 3:                                         /* replace */
        r = CR(t); g = CG(t); b = CB(t);
        a = c->tex_alpha ? CA(t) : CA(vc);
        break;
    default:                                        /* add */
        r = clamp255(CR(vc) + CR(t)); g = clamp255(CG(vc) + CG(t)); b = clamp255(CB(vc) + CB(t));
        a = c->tex_alpha ? CA(vc) * CA(t) / 255 : CA(vc);
        break;
    }
    return RGBA(r, g, b, a);
}

/* The smaller levels of the texture, when the minification filter uses them. A replaced texture
 * has only the one it was given. */
GE_STAGE static void mip_setup(draw_ctx *c) {
    c->nmip = 0;
    if (!c->textured || c->clear || !(S.cmd[C_TEXFILTER] & 4) || c->tex.repl || c->tex.hd) return;
    const int max = (int)((S.cmd[C_TEXMODE] >> 16) & 7);
    c->mip_linear = (int)((S.cmd[C_TEXFILTER] >> 1) & 1);
    c->lod_mode = (int)(S.cmd[C_TEXLEVEL] & 3);
    c->lod_bias = (float)(int8_t)((S.cmd[C_TEXLEVEL] >> 16) & 0xFF) / 16.0f;
    static const int BITS[8] = { 16, 16, 16, 32, 4, 8, 16, 32 };
    for (int i = 1; i <= max; i++) {
        uint32_t addr = ((S.cmd[C_TEXBUFW0 + i] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0 + i];
        if (addr < 0x04000000u) addr = vram_addr(addr);
        const int w = 1 << (S.cmd[C_TEXSIZE0 + i] & 0xF), h = 1 << ((S.cmd[C_TEXSIZE0 + i] >> 8) & 0xF);
        const int bufw = (int)(S.cmd[C_TEXBUFW0 + i] & 0xFFFF);
        if (bufw <= 0 || w > 512 || h > 512 || c->tex.fmt > 7) return;
        const uint32_t bytes = (uint32_t)((size_t)bufw * (size_t)h * (size_t)BITS[c->tex.fmt] / 8);
        const uint8_t *data = (const uint8_t *)psp_mem_ptr(addr, bytes);
        if (!data) return;
        c->mip[i - 1].data = data; c->mip[i - 1].w = w; c->mip[i - 1].h = h; c->mip[i - 1].bufw = bufw;
        c->nmip = i;
    }
}

/* Build the drawing context from the registers. Returns 0 if there is
 * nothing to draw into. */
GE_STAGE static int draw_setup(draw_ctx *c) {
    memset(c, 0, sizeof *c);
    c->npix = &g_stats.pixels;
    uint32_t fbp = ((S.cmd[C_FBW] & 0xFF0000u) << 8) | S.cmd[C_FBP];
    c->fb_stride = (int)(S.cmd[C_FBW] & 0xFFFF);
    c->fb_fmt = (int)(S.cmd[C_FBFORMAT] & 3);
    if (c->fb_stride <= 0) return 0;
    uint32_t bpp = c->fb_fmt == 3 ? 4 : 2;
    c->fb = (uint8_t *)psp_mem_ptr(vram_addr(fbp), (uint32_t)c->fb_stride * 272u * bpp);
    if (!c->fb) return 0;

    uint32_t zbp = ((S.cmd[C_ZBW] & 0xFF0000u) << 8) | S.cmd[C_ZBP];
    c->zb_stride = (int)(S.cmd[C_ZBW] & 0xFFFF);
    c->zb = c->zb_stride > 0
          ? (uint16_t *)psp_mem_ptr(vram_addr(zbp), (uint32_t)c->zb_stride * 272u * 2u) : NULL;

    c->sx0 = (int)(S.cmd[C_SCISSOR1] & 0x3FF);
    c->sy0 = (int)((S.cmd[C_SCISSOR1] >> 10) & 0x3FF);
    c->sx1 = (int)(S.cmd[C_SCISSOR2] & 0x3FF);
    c->sy1 = (int)((S.cmd[C_SCISSOR2] >> 10) & 0x3FF);
    if (c->sx1 >= 480) c->sx1 = 479;
    if (c->sy1 >= 272) c->sy1 = 271;
    if (c->sx1 >= c->fb_stride) c->sx1 = c->fb_stride - 1;

    c->clear = (int)(S.cmd[C_CLEARMODE] & 1);
    c->clear_color = (int)((S.cmd[C_CLEARMODE] >> 8) & 1);
    c->clear_alpha = (int)((S.cmd[C_CLEARMODE] >> 9) & 1);
    c->clear_depth = (int)((S.cmd[C_CLEARMODE] >> 10) & 1);
    if (c->clear) return 1;

    c->textured = texture_setup(&c->tex);
    c->tex_func = (int)(S.cmd[C_TEXFUNC] & 7);
    c->tex_alpha = (int)((S.cmd[C_TEXFUNC] >> 8) & 1);
    c->env = S.cmd[C_TEXENVCOLOR];
    c->atest = (int)(S.cmd[C_ATESTENABLE] & 1);
    c->atest_func = (int)(S.cmd[C_ALPHATEST] & 7);
    c->atest_ref = (int)((S.cmd[C_ALPHATEST] >> 8) & 0xFF);
    c->atest_mask = (int)((S.cmd[C_ALPHATEST] >> 16) & 0xFF);
    c->ztest = (int)(S.cmd[C_ZTESTENABLE] & 1) && !g_no_ztest;
    c->ztest_func = (int)(S.cmd[C_ZTEST] & 7);
    c->zwrite = !(S.cmd[C_ZWRITEDISABLE] & 1);
    c->blend = (int)(S.cmd[C_BLENDENABLE] & 1);
    c->blend_a = (int)(S.cmd[C_BLENDMODE] & 0xF);
    c->blend_b = (int)((S.cmd[C_BLENDMODE] >> 4) & 0xF);
    c->blend_eq = (int)((S.cmd[C_BLENDMODE] >> 8) & 7);
    c->fix_a = S.cmd[C_BLENDFIXA];
    c->fix_b = S.cmd[C_BLENDFIXB];
    c->gouraud = (int)(S.cmd[C_SHADEMODE] & 1);
    c->linear = (int)((S.cmd[C_TEXFILTER] >> 8) & 1);
    c->min_linear = (int)(S.cmd[C_TEXFILTER] & 1);
    mip_setup(c);
    c->fog = (int)(S.cmd[C_FOGENABLE] & 1) && !c->clear && !((S.cmd[C_VTYPE] >> 23) & 1);
    c->fog_col = S.cmd[C_FOGCOLOR] & 0xFFFFFFu;
    c->dither = (int)(S.cmd[C_DITHERENABLE] & 1) && !c->clear;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            const int n = (int)((S.cmd[C_DITHER0 + y] >> (x * 4)) & 0xF);
            c->dmx[y][x] = (int8_t)(n >= 8 ? n - 16 : n);
        }
    c->write_mask = (S.cmd[C_MASKRGB] & 0xFFFFFFu) | ((S.cmd[C_MASKALPHA] & 0xFFu) << 24);
    return 1;
}

/* ---- 5. rasterization ---------------------------------------------------- */

/* A vertex in screen space. u/v are in texels; iw is 1/w (1 in through
 * mode), for perspective-correct interpolation. */
typedef struct {
    float x, y, z, iw;
    float u, v;
    uint32_t col;
    int clipped;                 /* behind the near plane: x/y/z/iw are not set */
    float cx, cy, cz, cw;        /* clip space (transformed vertices only) */
    float fog;                   /* 1 = no fog, 0 = all fog colour */
    uint8_t wt[8];               /* skinning weights, 0..255 (PES6_GPU_XFORM=2) */
    int16_t nrm[4];              /* the model normal, 16-bit signed (PES6_GPU_XFORM=2) */
} svert;

static inline float edge(const svert *a, const svert *b, float px, float py) {
    return (b->x - a->x) * (py - a->y) - (b->y - a->y) * (px - a->x);
}
static inline int top_left(const svert *a, const svert *b) {
    float dy = b->y - a->y, dx = b->x - a->x;
    return dy < 0 || (dy == 0 && dx > 0);
}

static void p6vk_tri(const draw_ctx *c, const svert *const t[3], uint32_t flat);
static void p6vk_sprite(const svert *b, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1);
static void ge_emit(const draw_ctx *c, uint32_t type, uint32_t n);

static void draw_triangle(const draw_ctx *c, const svert *a, const svert *b, const svert *v2) {
    if (a->clipped || b->clipped || v2->clipped) return;
    const svert *cc = v2;
    float area = edge(a, b, cc->x, cc->y);
    if (area == 0 || !isfinite(area)) return;
    if (g_cull_mode && (S.cmd[C_CULLENABLE] & 1) && !c->clear && !((S.cmd[C_VTYPE] >> 23) & 1)) {
        int cw = area > 0;
        int want = (int)(S.cmd[C_CULL] & 1) ^ (g_cull_mode == 2);
        if (cw == want) return;
    }
    if (area < 0) { const svert *t = b; b = cc; cc = t; area = -area; }

    float fminx = fminf(a->x, fminf(b->x, cc->x)), fmaxx = fmaxf(a->x, fmaxf(b->x, cc->x));
    float fminy = fminf(a->y, fminf(b->y, cc->y)), fmaxy = fmaxf(a->y, fmaxf(b->y, cc->y));
    if (!(fmaxx >= c->sx0 && fminx <= c->sx1 + 1 && fmaxy >= c->sy0 && fminy <= c->sy1 + 1)) return;
    if (c->capture) { const svert *const t[3] = { a, b, cc }; p6vk_tri(c, t, v2->col); return; }
    int minx = fminx < c->sx0 ? c->sx0 : (int)floorf(fminx);
    int maxx = fmaxx > c->sx1 ? c->sx1 : (int)ceilf(fmaxx);
    int miny = fminy < c->sy0 ? c->sy0 : (int)floorf(fminy);
    int maxy = fmaxy > c->sy1 ? c->sy1 : (int)ceilf(fmaxy);
    if (maxx > c->sx1) maxx = c->sx1;
    if (maxy > c->sy1) maxy = c->sy1;

    /* Top-left fill rule: a pixel exactly on an edge belongs to the triangle
     * only if that edge is a top or left one, so two triangles sharing an
     * edge never both draw it (which would show as a seam when blending). */
    const float bias0 = top_left(b, cc) ? 0.0f : -1e-4f;
    const float bias1 = top_left(cc, a) ? 0.0f : -1e-4f;
    const float bias2 = top_left(a, b) ? 0.0f : -1e-4f;
    const float inv = 1.0f / area;
    const uint32_t flat = v2->col;

    /* The edge functions are affine in x, so each is one add per pixel; and a
     * triangle is convex, so a row is a single span -- stop at its right end,
     * and skip rows the bounding box covers but the triangle does not. */
    const float dx0 = -(cc->y - b->y), dx1 = -(a->y - cc->y), dx2 = -(b->y - a->y);
    const int tex = c->textured && !c->clear;
    const int early_z = !c->clear && c->ztest && c->zb && !g_no_ztest && g_zfail_log <= 0;

    for (int y = miny; y <= maxy; y++) {
        const float py = (float)y + 0.5f, px0 = (float)minx + 0.5f;
        float e0 = edge(b, cc, px0, py) + bias0, e1 = edge(cc, a, px0, py) + bias1,
              e2 = edge(a, b, px0, py) + bias2;
        int inside = 0;
        for (int x = minx; x <= maxx; x++, e0 += dx0, e1 += dx1, e2 += dx2) {
            if (e0 < 0 || e1 < 0 || e2 < 0) {
                if (inside) break;
                continue;
            }
            inside = 1;
            float w0 = (e0 - bias0) * inv, w1 = (e1 - bias1) * inv, w2 = (e2 - bias2) * inv;

            float z = w0 * a->z + w1 * b->z + w2 * cc->z;
            /* Round, don't truncate: interpolating three equal depths yields
             * e.g. 2794.9998, and a truncated 2794 then loses a GEQUAL test
             * against the 2795 its neighbour wrote -- speckle across every
             * flat 2D layer. */
            int zi = z < 0 ? 0 : z > 65535.0f ? 65535 : (int)(z + 0.5f);
            /* Early depth test: a fragment that will fail it needs no colour,
             * and most of a 3D scene's fragments are hidden ones. */
            if (early_z && !compare(c->ztest_func, zi, (int)c->zb[(size_t)y * (size_t)c->zb_stride + (size_t)x]))
                continue;

            uint32_t col = flat;
            if (c->gouraud) {
                col = RGBA(clamp255((int)(w0 * CR(a->col) + w1 * CR(b->col) + w2 * CR(cc->col))),
                           clamp255((int)(w0 * CG(a->col) + w1 * CG(b->col) + w2 * CG(cc->col))),
                           clamp255((int)(w0 * CB(a->col) + w1 * CB(b->col) + w2 * CB(cc->col))),
                           clamp255((int)(w0 * CA(a->col) + w1 * CA(b->col) + w2 * CA(cc->col))));
            }
            if (tex) {
                float q0 = w0 * a->iw, q1 = w1 * b->iw, q2 = w2 * cc->iw;
                float q = q0 + q1 + q2;
                if (q != 0) {
                    float u = (q0 * a->u + q1 * b->u + q2 * cc->u) / q;
                    float v = (q0 * a->v + q1 * b->v + q2 * cc->v) / q;
                    float lod = 0.0f;
                    if (c->nmip) {
                        if (c->lod_mode != 1) {
                            /* d(U/Q) = (dU - u dQ) / Q, with U and Q affine across the triangle. */
                            const float d0 = dx0 * inv * a->iw, d1 = dx1 * inv * b->iw, d2 = dx2 * inv * cc->iw;
                            const float e0y = (cc->x - b->x) * inv * a->iw, e1y = (a->x - cc->x) * inv * b->iw,
                                        e2y = (b->x - a->x) * inv * cc->iw;
                            const float dqx = d0 + d1 + d2, dqy = e0y + e1y + e2y;
                            const float dux = fabsf(d0 * a->u + d1 * b->u + d2 * cc->u - u * dqx),
                                        dvx = fabsf(d0 * a->v + d1 * b->v + d2 * cc->v - v * dqx),
                                        duy = fabsf(e0y * a->u + e1y * b->u + e2y * cc->u - u * dqy),
                                        dvy = fabsf(e0y * a->v + e1y * b->v + e2y * cc->v - v * dqy);
                            const float m = fmaxf(fmaxf(dux, dvx), fmaxf(duy, dvy)) / fabsf(q);
                            lod = m > 0.0f ? log2f(m) : 0.0f;
                        }
                        lod += c->lod_bias;
                    }
                    col = shade(c, col, u, v, lod);
                }
            }
            if (c->fog) {
                float q0 = w0 * a->iw, q1 = w1 * b->iw, q2 = w2 * cc->iw;
                float q = q0 + q1 + q2;
                if (q != 0) col = fog_apply(col, c->fog_col, (q0 * a->fog + q1 * b->fog + q2 * cc->fog) / q);
            }
            fragment(c, x, y, zi, col);
        }
    }
}

/* Widescreen (docs/31): the frame's width in PSP pixels; set by the GPU back ends, 480 in software. */
static int g_view_wide = 480;

/* The viewport's x scale. The match camera is told the wide screen (widescreen.c), so its projection
 * fits W pixels into -1..1, but the game still sets a viewport 480 across: stretched back here, or the
 * players come out narrow. Only for a projection with that shape (a 3D picture in a menu keeps 480). */
static inline float vp_xscale(void) {
    const float x = f24(S.cmd[C_VPXSCALE]);
    if (g_view_wide <= 480) return x;
    const float shape = (float)g_view_wide / 272.0f;
    const int wide_camera = fabsf(fabsf(S.proj[5]) - shape * fabsf(S.proj[0])) < 0.02f * shape * fabsf(S.proj[0]);
    return wide_camera ? x * (float)g_view_wide / 480.0f : x;
}

/* Clip space -> screen space, for a vertex in front of the near plane. */
static inline void project(svert *o) {
    const float iw = 1.0f / o->cw;
    o->x = o->cx * iw * vp_xscale() + f24(S.cmd[C_VPXCENTER]) - (float)(S.cmd[C_OFFSETX] & 0xFFFF) / 16.0f;
    o->y = o->cy * iw * f24(S.cmd[C_VPYSCALE]) + f24(S.cmd[C_VPYCENTER]) - (float)(S.cmd[C_OFFSETY] & 0xFFFF) / 16.0f;
    o->z = o->cz * iw * f24(S.cmd[C_VPZSCALE]) + f24(S.cmd[C_VPZCENTER]);
    o->iw = iw;
}

/* Signed distance to the near plane (z = -w), positive in front. */
static inline float near_dist(const svert *v) { return v->cz + v->cw; }

/* A triangle, clipped against the near plane first when it crosses it. The
 * part in front is a triangle or a quad; attributes are linear in clip
 * space, so the new vertices are plain interpolations. */
static void draw_triangle_clipped(const draw_ctx *c, const svert *a, const svert *b, const svert *v2) {
    const int nclip = a->clipped + b->clipped + v2->clipped;
    if (nclip == 0) { draw_triangle(c, a, b, v2); return; }
    if (nclip == 3) return;

    const svert *in[3] = { a, b, v2 };
    svert out[4];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const svert *p = in[i], *q = in[(i + 1) % 3];
        const float dp = near_dist(p), dq = near_dist(q);
        if (!p->clipped) out[n++] = *p;
        if (p->clipped != q->clipped) {
            /* A hair in front of the plane, so 1/w stays finite. */
            const float t = (dp - 1e-3f) / (dp - dq);
            svert *o = &out[n++];
            o->cx = p->cx + (q->cx - p->cx) * t;
            o->cy = p->cy + (q->cy - p->cy) * t;
            o->cz = p->cz + (q->cz - p->cz) * t;
            o->cw = p->cw + (q->cw - p->cw) * t;
            o->u = p->u + (q->u - p->u) * t;
            o->v = p->v + (q->v - p->v) * t;
            o->fog = p->fog + (q->fog - p->fog) * t;
            o->col = RGBA((int)(CR(p->col) + (CR(q->col) - CR(p->col)) * t),
                          (int)(CG(p->col) + (CG(q->col) - CG(p->col)) * t),
                          (int)(CB(p->col) + (CB(q->col) - CB(p->col)) * t),
                          (int)(CA(p->col) + (CA(q->col) - CA(p->col)) * t));
            o->clipped = 0;
            if (!(o->cw > 1e-6f)) return;                 /* degenerate: give up */
            project(o);
        }
    }
    /* Flat shading takes the last vertex's colour; keep that after clipping. */
    if (!c->gouraud) for (int i = 0; i < n; i++) out[i].col = v2->col;
    for (int i = 1; i + 1 < n; i++) draw_triangle(c, &out[0], &out[i], &out[i + 1]);
}

/* A sprite: two vertices giving opposite corners of an axis-aligned
 * rectangle. Colour and depth come from the second vertex; texture
 * coordinates run linearly between the two. */
static void draw_sprite(const draw_ctx *c, const svert *a, const svert *b) {
    if (a->clipped || b->clipped) return;
    float x0 = a->x, x1 = b->x, y0 = a->y, y1 = b->y;
    float u0 = a->u, u1 = b->u, v0 = a->v, v1 = b->v;
    if (x0 > x1) { float t = x0; x0 = x1; x1 = t; t = u0; u0 = u1; u1 = t; }
    if (y0 > y1) { float t = y0; y0 = y1; y1 = t; t = v0; v0 = v1; v1 = t; }
    if (!isfinite(x0) || !isfinite(x1) || !isfinite(y0) || !isfinite(y1)) return;
    if (c->capture) { p6vk_sprite(b, x0, y0, x1, y1, u0, v0, u1, v1); return; }

    /* Pixel centres inside [x0, x1): adjacent sprites tile without overlap. */
    int ix0 = (int)ceilf(x0 - 0.5f), ix1 = (int)ceilf(x1 - 0.5f) - 1;
    int iy0 = (int)ceilf(y0 - 0.5f), iy1 = (int)ceilf(y1 - 0.5f) - 1;
    if (ix0 < c->sx0) ix0 = c->sx0;
    if (iy0 < c->sy0) iy0 = c->sy0;
    if (ix1 > c->sx1) ix1 = c->sx1;
    if (iy1 > c->sy1) iy1 = c->sy1;
    if (ix0 > ix1 || iy0 > iy1) return;

    float dudx = x1 > x0 ? (u1 - u0) / (x1 - x0) : 0;
    float dvdy = y1 > y0 ? (v1 - v0) / (y1 - y0) : 0;
    float zf = b->z;
    int z = zf < 0 ? 0 : zf > 65535.0f ? 65535 : (int)zf;
    int tex = c->textured && !c->clear;

    for (int y = iy0; y <= iy1; y++) {
        float v = v0 + ((float)y + 0.5f - y0) * dvdy;
        for (int x = ix0; x <= ix1; x++) {
            uint32_t col = b->col;
            if (tex) col = shade(c, col, u0 + ((float)x + 0.5f - x0) * dudx, v, 0.0f);
            if (c->fog) col = fog_apply(col, c->fog_col, b->fog);
            fragment(c, x, y, z, col);
        }
    }
}

/* ---- 6. vertices --------------------------------------------------------- */

typedef struct {
    int tc, col, nrm, pos, wt, idx, nweights, morph, through;
    int wt_off, tc_off, col_off, pos_off, nrm_off;
    int size;                    /* bytes per vertex (one morph target) */
} vformat;

GE_STAGE static void vformat_decode(uint32_t vt, vformat *f) {
    static const int SZ[4] = { 0, 1, 2, 4 };
    f->tc = (int)(vt & 3);
    f->col = (int)((vt >> 2) & 7);
    f->nrm = (int)((vt >> 5) & 3);
    f->pos = (int)((vt >> 7) & 3);
    f->wt = (int)((vt >> 9) & 3);
    f->idx = (int)((vt >> 11) & 3);
    f->nweights = (int)((vt >> 14) & 7) + 1;
    f->morph = (int)((vt >> 18) & 7) + 1;
    f->through = (int)((vt >> 23) & 1);

    /* Components are packed in a fixed order, each aligned to its own size,
     * and the whole vertex to the largest. */
    int off = 0, maxa = 1, a;
#define ALIGN(o, al) (((o) + (al) - 1) & ~((al) - 1))
    if (f->wt)  { a = SZ[f->wt];  off = ALIGN(off, a); f->wt_off = off; off += a * f->nweights; if (a > maxa) maxa = a; }
    if (f->tc)  { a = SZ[f->tc];  off = ALIGN(off, a); f->tc_off = off; off += 2 * a; if (a > maxa) maxa = a; }
    if (f->col) { a = f->col == 7 ? 4 : 2; off = ALIGN(off, a); f->col_off = off; off += a; if (a > maxa) maxa = a; }
    if (f->nrm) { a = SZ[f->nrm]; off = ALIGN(off, a); f->nrm_off = off; off += 3 * a; if (a > maxa) maxa = a; }
    if (f->pos) { a = SZ[f->pos]; off = ALIGN(off, a); f->pos_off = off; off += 3 * a; if (a > maxa) maxa = a; }
    f->size = ALIGN(off, maxa);
#undef ALIGN
}

static inline float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }
static inline int   rds16(const uint8_t *p) { int16_t v; memcpy(&v, p, 2); return v; }
static inline int   rdu16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }

static void eye_ref_measure(const vformat *f, uint32_t vaddr, const uint8_t *ip, uint32_t count,
                            float su, float ou, float sv, float ov);
static const float *eye_ref_get(int lado);

/* What every vertex of one primitive shares (draw_prim works it out once, docs/32). */
typedef struct {
    float su, ou, sv, ov;        /* texture scale and offset (TEXSCALE/TEXOFFSET) */
    float tw, th;                /* texture size */
    uint32_t ambient;            /* the material colour, for vertices without one */
    int screen;                  /* project to screen space too (software raster, GL sprites) */
    int fog;                     /* fog factor = (view z + fog_end) * fog_scale */
    float fog_z[4];              /* the row of view x world that gives view z */
    float fog_end, fog_scale;
    float m[16];                 /* !screen: projection x view x world, column-major (vshared_matrix) */
    int lit;                     /* the vertex colour comes from the lights */
    int nlights;
    struct { float v[3], att[3], amb[3], dif[3]; int point; } light[4];
    float emissive[3], ambient_g[3], mat_amb[3], mat_dif[3], alpha;
    int mat_update;              /* which of those the vertex colour replaces */
    float nsign;
} vshared;

static inline void rgb01(uint32_t c, float o[3]) {
    o[0] = (float)CR(c) / 255.0f; o[1] = (float)CG(c) / 255.0f; o[2] = (float)CB(c) / 255.0f;
}

GE_STAGE static void vshared_lights(vshared *sh) {
    sh->nlights = 0;
    for (int i = 0; i < 4; i++) {
        if (!(S.cmd[C_LIGHTENABLE0 + i] & 1)) continue;
        const int n = sh->nlights++;
        sh->light[n].point = ((S.cmd[C_LIGHTTYPE0 + i] >> 8) & 3) != 0;
        for (int k = 0; k < 3; k++) {
            sh->light[n].v[k] = f24(S.cmd[C_LIGHTPOS0 + i * 3 + k]);
            sh->light[n].att[k] = f24(S.cmd[C_LIGHTATT0 + i * 3 + k]);
        }
        rgb01(S.cmd[C_LIGHTAMB0 + i * 3], sh->light[n].amb);
        rgb01(S.cmd[C_LIGHTAMB0 + i * 3 + 1], sh->light[n].dif);
    }
    rgb01(S.cmd[C_MATEMISSIVE], sh->emissive);
    rgb01(S.cmd[C_AMBIENT], sh->ambient_g);
    rgb01(S.cmd[C_MATAMBIENT], sh->mat_amb);
    rgb01(S.cmd[C_MATDIFFUSE], sh->mat_dif);
    sh->alpha = (float)((S.cmd[C_AMBIENTALPHA] & 0xFF) * (S.cmd[C_MATALPHA] & 0xFF)) / (255.0f * 255.0f);
    sh->mat_update = (int)(S.cmd[C_MATUPDATE] & 7);
    sh->nsign = (S.cmd[C_REVNORMAL] & 1) ? -1.0f : 1.0f;
}

/* Copia el estado de luces/material/niebla que el GE usa al dibujar una primitiva. */
static void capture_lighting(render_lighting *L, const draw_ctx *c) {
    memset(L, 0, sizeof *L);
    L->enabled = 1;
    L->lit = (int)(S.cmd[C_LIGHTING] & 1) && !c->clear;
    L->nsign = (S.cmd[C_REVNORMAL] & 1) ? -1.0f : 1.0f;
    if (L->lit) {
        vshared sh;
        memset(&sh, 0, sizeof sh);
        vshared_lights(&sh);
        L->nlights = sh.nlights;
        for (int i = 0; i < sh.nlights && i < 4; i++) {
            for (int k = 0; k < 3; k++) {
                L->light[i].pos[k] = sh.light[i].v[k];
                L->light[i].att[k] = sh.light[i].att[k];
                L->light[i].amb[k] = sh.light[i].amb[k];
                L->light[i].dif[k] = sh.light[i].dif[k];
            }
            L->light[i].point = sh.light[i].point;
        }
        for (int k = 0; k < 3; k++) {
            L->emissive[k] = sh.emissive[k];
            L->ambient_g[k] = sh.ambient_g[k];
            L->mat_amb[k] = sh.mat_amb[k];
            L->mat_dif[k] = sh.mat_dif[k];
        }
        L->mat_alpha = sh.alpha;
    } else {
        rgb01(S.cmd[C_MATAMBIENT], L->mat_amb);
        rgb01(S.cmd[C_MATDIFFUSE], L->mat_dif);
        L->mat_alpha = (float)(S.cmd[C_MATALPHA] & 0xFF) / 255.0f;
        if (L->mat_alpha <= 0.0f) L->mat_alpha = 1.0f;
    }
    L->fog = c->fog;
    if (c->fog) {
        rgb01(c->fog_col, L->fog_color);
        L->fog_end = f24(S.cmd[C_FOGEND]);
        L->fog_scale = f24(S.cmd[C_FOGSCALE]);
    }
}

/* Triangulos del balon original de la PSP (tiras sin P6M): pos/UV/normal a espacio de modelo. */
static void bridge_capture_ball_prim(int type, const vformat *f, uint32_t stride, uint32_t vaddr,
                                     uint32_t count, const draw_ctx *c) {
    if (!pes6_render_bridge_capture_ball_prim_active) return;
    enum { BALL_MAXV = 1024 };
    if (count < 3 || count > BALL_MAXV) return;
    if (type != 3 && type != 4 && type != 5) return;
    const uint8_t *vp = (const uint8_t *)psp_mem_ptr(vaddr, count * stride);
    if (!vp) return;
    static float pos[BALL_MAXV * 3], nrm[BALL_MAXV * 3], uv[BALL_MAXV * 2];
    static uint32_t rgba[BALL_MAXV], tri[BALL_MAXV * 3];
    const float su = f24(S.cmd[C_TEXSCALEU]), sv = f24(S.cmd[C_TEXSCALEV]);
    const float ou = f24(S.cmd[C_TEXOFFSETU]), ov = f24(S.cmd[C_TEXOFFSETV]);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *p = vp + (size_t)i * stride;
        float x = 0, y = 0, z = 0, u = 0, v = 0, nx = 0, ny = 0, nz = 1;
        if (f->pos == 1) { x = (int8_t)p[f->pos_off] / 128.0f; y = (int8_t)p[f->pos_off + 1] / 128.0f;
                           z = (int8_t)p[f->pos_off + 2] / 128.0f; }
        else if (f->pos == 2) { x = rds16(p + f->pos_off) / 32768.0f; y = rds16(p + f->pos_off + 2) / 32768.0f;
                                z = rds16(p + f->pos_off + 4) / 32768.0f; }
        else if (f->pos == 3) { x = rdf(p + f->pos_off); y = rdf(p + f->pos_off + 4); z = rdf(p + f->pos_off + 8); }
        if (f->tc == 1) { u = p[f->tc_off] / 128.0f; v = p[f->tc_off + 1] / 128.0f; }
        else if (f->tc == 2) { u = rdu16(p + f->tc_off) / 32768.0f; v = rdu16(p + f->tc_off + 2) / 32768.0f; }
        else if (f->tc == 3) { u = rdf(p + f->tc_off); v = rdf(p + f->tc_off + 4); }
        if (f->nrm == 1) { nx = (int8_t)p[f->nrm_off] / 127.0f; ny = (int8_t)p[f->nrm_off + 1] / 127.0f;
                           nz = (int8_t)p[f->nrm_off + 2] / 127.0f; }
        else if (f->nrm == 2) { nx = rds16(p + f->nrm_off) / 32767.0f; ny = rds16(p + f->nrm_off + 2) / 32767.0f;
                                nz = rds16(p + f->nrm_off + 4) / 32767.0f; }
        else if (f->nrm == 3) { nx = rdf(p + f->nrm_off); ny = rdf(p + f->nrm_off + 4); nz = rdf(p + f->nrm_off + 8); }
        pos[3u * i] = x; pos[3u * i + 1] = y; pos[3u * i + 2] = z;
        nrm[3u * i] = nx; nrm[3u * i + 1] = ny; nrm[3u * i + 2] = nz;
        uv[2u * i] = u * su + ou; uv[2u * i + 1] = v * sv + ov;
        uint32_t col = 0xFFFFFFFFu;
        if (f->col == 4) col = from565(rdu16(p + f->col_off));
        else if (f->col == 5) col = from5551(rdu16(p + f->col_off));
        else if (f->col == 6) col = from4444(rdu16(p + f->col_off));
        else if (f->col == 7) memcpy(&col, p + f->col_off, 4);
        rgba[i] = col;
    }
    uint32_t nt = 0;
    if (type == 3) {
        for (uint32_t i = 0; i + 2 < count; i += 3, nt++) {
            tri[3u * nt] = i; tri[3u * nt + 1] = i + 1; tri[3u * nt + 2] = i + 2;
        }
    } else if (type == 4) {
        for (uint32_t i = 0; i + 2 < count; i++, nt++) {
            tri[3u * nt] = i; tri[3u * nt + 1] = i + 1; tri[3u * nt + 2] = i + 2;
        }
    } else {
        for (uint32_t i = 1; i + 1 < count; i++, nt++) {
            tri[3u * nt] = 0; tri[3u * nt + 1] = i; tri[3u * nt + 2] = i + 1;
        }
    }
    if (!nt) return;
    int tw = 0, th = 0;
    uint64_t tk = 0;
    const uint32_t *px = bridge_tex_snapshot(&c->tex, &tw, &th, &tk);
    if (!px) return;
    const float W[12] = { S.world[0], S.world[1], S.world[2], S.world[3], S.world[4], S.world[5],
                          S.world[6], S.world[7], S.world[8], S.world[9], S.world[10], S.world[11] };
    const float m[16] = { W[0], W[1], W[2], 0.0f, W[3], W[4], W[5], 0.0f,
                          W[6], W[7], W[8], 0.0f, W[9], W[10], W[11], 1.0f };
    render_lighting light;
    capture_lighting(&light, c);
    pes6_render_bridge_capture_ball_prim_active(pos, nrm, uv, rgba, count, tri, nt, m, px, tw, th, tk,
                                                c->blend, c->blend_a, c->blend_b, c->blend_eq,
                                                c->atest, c->atest_ref, c->ztest, c->zwrite, &light);
}

/* The GE's vertex lighting: emissive + ambient + the diffuse term of each light, with directional
 * and point lights. Specular and spot lights are left out: PES 6's match uses neither. (px, py, pz)
 * and (nx, ny, nz) are in model space after skinning; the lights are in world space. */
GE_STAGE static uint32_t light_vertex(const vshared *sh, float px, float py, float pz,
                                      float nx, float ny, float nz, uint32_t vcol, int has_col) {
    const float *W = S.world;
    float wn[3], wp[3];
    for (int k = 0; k < 3; k++) {
        wn[k] = (nx * W[k] + ny * W[3 + k] + nz * W[6 + k]) * sh->nsign;
        wp[k] = px * W[k] + py * W[3 + k] + pz * W[6 + k] + W[9 + k];
    }
    const float nl = sqrtf(wn[0] * wn[0] + wn[1] * wn[1] + wn[2] * wn[2]);
    if (nl > 0) { wn[0] /= nl; wn[1] /= nl; wn[2] /= nl; }

    float vc[3], amb[3], dif[3], out[3], a = sh->alpha;
    rgb01(vcol, vc);
    for (int k = 0; k < 3; k++) {
        amb[k] = has_col && (sh->mat_update & 1) ? vc[k] : sh->mat_amb[k];
        dif[k] = has_col && (sh->mat_update & 2) ? vc[k] : sh->mat_dif[k];
        out[k] = sh->emissive[k] + sh->ambient_g[k] * amb[k];
    }
    if (has_col && (sh->mat_update & 1)) a *= (float)CA(vcol) / (float)((S.cmd[C_MATALPHA] & 0xFF) | 1);
    for (int i = 0; i < sh->nlights; i++) {
        float L[3] = { sh->light[i].v[0], sh->light[i].v[1], sh->light[i].v[2] };
        if (sh->light[i].point) { L[0] -= wp[0]; L[1] -= wp[1]; L[2] -= wp[2]; }
        const float d = sqrtf(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
        float att = 1.0f;
        if (sh->light[i].point) {
            const float q = sh->light[i].att[0] + sh->light[i].att[1] * d + sh->light[i].att[2] * d * d;
            att = q > 0 ? 1.0f / q : 1.0f;
            if (att > 1.0f) att = 1.0f;
        }
        float dot = d > 0 ? (L[0] * wn[0] + L[1] * wn[1] + L[2] * wn[2]) / d : 0.0f;
        if (dot < 0) dot = 0;
        for (int k = 0; k < 3; k++)
            out[k] += att * (sh->light[i].amb[k] * amb[k] + sh->light[i].dif[k] * dif[k] * dot);
    }
    return RGBA(clamp255((int)(out[0] * 255.0f)), clamp255((int)(out[1] * 255.0f)),
                clamp255((int)(out[2] * 255.0f)), clamp255((int)(a * 255.0f + 0.5f)));
}

/* Cabeza original del juego (jugador sin P6M en assets/heads): misma decodificacion que
 * vertex_transform, pero guardando pos/normal en espacio de modelo, UV finales y el color ya
 * iluminado por light_vertex (el puente la dibuja sin luces en P6VK). */
static void bridge_capture_head_prim(int type, const vformat *f, uint32_t stride, uint32_t vaddr,
                                     uint32_t count, const draw_ctx *c, const vshared *sh, uint32_t node, int group) {
    if (!pes6_render_bridge_capture_head_active) return;
    enum { HEAD_MAXV = 2048 };
    if (count < 3 || count > HEAD_MAXV) return;
    if (type != 3 && type != 4 && type != 5) return;
    const uint8_t *vp = (const uint8_t *)psp_mem_ptr(vaddr, count * stride);
    if (!vp) return;
    const uint8_t *ip = f->idx ? (const uint8_t *)psp_mem_ptr(S.iaddr, count * (f->idx == 1 ? 1u : f->idx == 2 ? 2u : 4u)) : NULL;
    static float pos[HEAD_MAXV * 3], nrm[HEAD_MAXV * 3], uv[HEAD_MAXV * 2];
    static uint32_t rgba[HEAD_MAXV], tri[HEAD_MAXV * 3];
    const float su = f24(S.cmd[C_TEXSCALEU]), sv = f24(S.cmd[C_TEXSCALEV]);
    const float ou = f24(S.cmd[C_TEXOFFSETU]), ov = f24(S.cmd[C_TEXOFFSETV]);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t index = i;
        if (f->idx) {
            if (!ip) return;
            if (f->idx == 1) index = ip[i];
            else if (f->idx == 2) index = (uint32_t)rdu16(ip + i * 2);
            else memcpy(&index, ip + i * 4, 4);
        }
        const uint8_t *p = vp + (size_t)index * stride;
        float x = 0, y = 0, z = 0, u = 0, v = 0;
        if (f->pos == 1) { x = (int8_t)p[f->pos_off] / 128.0f; y = (int8_t)p[f->pos_off + 1] / 128.0f;
                           z = (int8_t)p[f->pos_off + 2] / 128.0f; }
        else if (f->pos == 2) { x = rds16(p + f->pos_off) / 32768.0f; y = rds16(p + f->pos_off + 2) / 32768.0f;
                                z = rds16(p + f->pos_off + 4) / 32768.0f; }
        else if (f->pos == 3) { x = rdf(p + f->pos_off); y = rdf(p + f->pos_off + 4); z = rdf(p + f->pos_off + 8); }
        if (f->tc == 1) { u = p[f->tc_off] / 128.0f; v = p[f->tc_off + 1] / 128.0f; }
        else if (f->tc == 2) { u = rdu16(p + f->tc_off) / 32768.0f; v = rdu16(p + f->tc_off + 2) / 32768.0f; }
        else if (f->tc == 3) { u = rdf(p + f->tc_off); v = rdf(p + f->tc_off + 4); }
        float nx = 0, ny = 0, nz = 1;
        if (f->nrm == 1) { nx = (int8_t)p[f->nrm_off] / 127.0f; ny = (int8_t)p[f->nrm_off + 1] / 127.0f;
                           nz = (int8_t)p[f->nrm_off + 2] / 127.0f; }
        else if (f->nrm == 2) { nx = rds16(p + f->nrm_off) / 32767.0f; ny = rds16(p + f->nrm_off + 2) / 32767.0f;
                                nz = rds16(p + f->nrm_off + 4) / 32767.0f; }
        else if (f->nrm == 3) { nx = rdf(p + f->nrm_off); ny = rdf(p + f->nrm_off + 4); nz = rdf(p + f->nrm_off + 8); }
        uint32_t col = sh->ambient;
        if (f->col == 4) col = from565((uint32_t)rdu16(p + f->col_off));
        else if (f->col == 5) col = from5551((uint32_t)rdu16(p + f->col_off));
        else if (f->col == 6) col = from4444((uint32_t)rdu16(p + f->col_off));
        else if (f->col == 7) memcpy(&col, p + f->col_off, 4);
        if (f->wt && !f->through) {
            float sx = 0, sy = 0, sz = 0, tx = 0, ty = 0, tz = 0;
            for (int b = 0; b < f->nweights; b++) {
                const uint8_t *wp = p + f->wt_off;
                float w = f->wt == 1 ? (float)wp[b] / 128.0f
                        : f->wt == 2 ? (float)rdu16(wp + b * 2) / 32768.0f : rdf(wp + b * 4);
                if (w == 0) continue;
                const float *B = S.bone + b * 12;
                sx += w * (x * B[0] + y * B[3] + z * B[6] + B[9]);
                sy += w * (x * B[1] + y * B[4] + z * B[7] + B[10]);
                sz += w * (x * B[2] + y * B[5] + z * B[8] + B[11]);
                if (sh->lit) {
                    tx += w * (nx * B[0] + ny * B[3] + nz * B[6]);
                    ty += w * (nx * B[1] + ny * B[4] + nz * B[7]);
                    tz += w * (nx * B[2] + ny * B[5] + nz * B[8]);
                }
            }
            x = sx; y = sy; z = sz;
            if (sh->lit) { nx = tx; ny = ty; nz = tz; }
        }
        if (f->col == 0) col = 0xFFFFFFFFu;   /* la luz del shader usa el material capturado */
        pos[3u * i] = x; pos[3u * i + 1u] = y; pos[3u * i + 2u] = z;
        nrm[3u * i] = nx; nrm[3u * i + 1u] = ny; nrm[3u * i + 2u] = nz;
        uv[2u * i] = u * su + ou; uv[2u * i + 1u] = v * sv + ov;
        rgba[i] = col;
    }
    uint32_t nt = 0;
    if (type == 3) {
        for (uint32_t i = 0; i + 2 < count; i += 3, nt++) {
            tri[3u * nt] = i; tri[3u * nt + 1] = i + 1; tri[3u * nt + 2] = i + 2;
        }
    } else if (type == 4) {
        for (uint32_t i = 0; i + 2 < count; i++, nt++) {
            tri[3u * nt] = i; tri[3u * nt + 1] = i + 1; tri[3u * nt + 2] = i + 2;
        }
    } else {
        for (uint32_t i = 1; i + 1 < count; i++, nt++) {
            tri[3u * nt] = 0; tri[3u * nt + 1] = i; tri[3u * nt + 2] = i + 1;
        }
    }
    if (!nt) return;
    int tw = 0, th = 0;
    uint64_t tk = 0;
    const uint32_t *px = bridge_tex_snapshot(&c->tex, &tw, &th, &tk);
    if (!px) return;
    const float W[12] = { S.world[0], S.world[1], S.world[2], S.world[3], S.world[4], S.world[5],
                          S.world[6], S.world[7], S.world[8], S.world[9], S.world[10], S.world[11] };
    const float m[16] = { W[0], W[1], W[2], 0.0f, W[3], W[4], W[5], 0.0f,
                          W[6], W[7], W[8], 0.0f, W[9], W[10], W[11], 1.0f };
    render_lighting light;
    capture_lighting(&light, c);
    pes6_render_bridge_capture_head_active(node, group, pos, nrm, uv, rgba, count, tri, nt, m, px, tw, th, tk,
                                           c->blend, c->blend_a, c->blend_b, c->blend_eq, c->atest, c->atest_ref,
                                           &light);
}

extern void pes6_render_bridge_capture_decal(const uint32_t *abgr, int w, int h, int linear, int clamp_u,
                                             int clamp_v, const pes6_ge_tpt *pts, int count,
                                             const float *fog, uint32_t fog_color) __attribute__((weak));

/* Una primitiva de la capa de suelo del juego, en espacio de camara, para P6VK. */
static void bridge_capture_decal_prim(int type, const vformat *f, uint32_t stride, uint32_t vaddr,
                                      uint32_t count, const draw_ctx *c, const vshared *sh) {
    enum { DECAL_MAXV = 256 };
    if (!pes6_render_bridge_capture_decal) return;
    const int ok = c->textured && f->pos == 3 && !f->idx && !f->wt && !sh->lit && (type == 3 || type == 4 || type == 5)
                   && count >= 3 && count <= DECAL_MAXV && c->blend && c->blend_a == 2 && c->blend_b == 3
                   && c->blend_eq == 0 && c->tex_func == 0 && c->tex_alpha && (!c->ztest || c->ztest_func == 1);
    if (!ok) {
        static int told;
        if (told++ < 10) fprintf(stderr, "[p6vk-decal] estado sin soporte: vt %06X type %d count %u\n",
                                 S.cmd[C_VTYPE], type, count);
        return;
    }
    const uint8_t *vp = (const uint8_t *)psp_mem_ptr(vaddr, count * stride);
    int tw = 0, th = 0;
    uint64_t tk = 0;
    const uint32_t *px = bridge_tex_snapshot(&c->tex, &tw, &th, &tk);
    if (!vp || !px) return;
    const float su = f24(S.cmd[C_TEXSCALEU]), sv = f24(S.cmd[C_TEXSCALEV]);
    const float ou = f24(S.cmd[C_TEXOFFSETU]), ov = f24(S.cmd[C_TEXOFFSETV]);
    static pes6_ge_tpt v[DECAL_MAXV], out[3 * DECAL_MAXV];
    static float vf[DECAL_MAXV], outf[3 * DECAL_MAXV];
    const float fend = f24(S.cmd[C_FOGEND]), fscale = f24(S.cmd[C_FOGSCALE]);
    const float *W = S.world, *V = S.view;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *p = vp + (size_t)i * stride;
        const float x = rdf(p + f->pos_off), y = rdf(p + f->pos_off + 4), z = rdf(p + f->pos_off + 8);
        float w[3];
        for (int k = 0; k < 3; k++) w[k] = x * W[k] + y * W[3 + k] + z * W[6 + k] + W[9 + k];
        v[i].x = w[0] * V[0] + w[1] * V[3] + w[2] * V[6] + V[9];
        v[i].y = w[0] * V[1] + w[1] * V[4] + w[2] * V[7] + V[10];
        v[i].z = w[0] * V[2] + w[1] * V[5] + w[2] * V[8] + V[11];
        v[i].u = f->tc == 3 ? rdf(p + f->tc_off) * su + ou : 0.0f;
        v[i].v = f->tc == 3 ? rdf(p + f->tc_off + 4) * sv + ov : 0.0f;
        uint32_t col = sh->ambient;
        if (f->col == 7) memcpy(&col, p + f->col_off, 4);
        else if (f->col == 4) col = from565((uint32_t)rdu16(p + f->col_off));
        else if (f->col == 5) col = from5551((uint32_t)rdu16(p + f->col_off));
        else if (f->col == 6) col = from4444((uint32_t)rdu16(p + f->col_off));
        v[i].rgba = col;
        /* niebla del GE por vertice: (z de vista + fin) * escala, recortado a 0..1 */
        const float fk = (v[i].z + fend) * fscale;
        vf[i] = !c->fog ? 1.0f : fk > 0.0f ? (fk < 1.0f ? fk : 1.0f) : 0.0f;
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i + 2 < count; i += type == 3 ? 3 : 1) {
        const uint32_t t[3] = { type == 5 ? 0 : i, i + 1, i + 2 };
        for (int m = 0; m < 3; m++) { out[n] = v[t[m]]; outf[n++] = vf[t[m]]; }
    }
    pes6_render_bridge_capture_decal(px, tw, th, c->linear, c->tex.clamp_u, c->tex.clamp_v, out, (int)n,
                                     c->fog ? outf : NULL, S.cmd[C_FOGCOLOR] & 0xFFFFFFu);
}

/* projection x view x world, column-major: the four matrices of the GE as one. */
static void pvw_matrix(float *mm) {
    const float *W = S.world, *V = S.view, *P = S.proj;
    float mv[12];                                /* view x world, 4x3 */
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 3; r++) {
            float s = V[0 * 3 + r] * W[c * 3 + 0] + V[1 * 3 + r] * W[c * 3 + 1] + V[2 * 3 + r] * W[c * 3 + 2];
            if (c == 3) s += V[9 + r];
            mv[c * 3 + r] = s;
        }
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = P[0 * 4 + r] * mv[c * 3 + 0] + P[1 * 4 + r] * mv[c * 3 + 1] + P[2 * 4 + r] * mv[c * 3 + 2];
            if (c == 3) s += P[12 + r];
            mm[c * 4 + r] = s;
        }
}

/* GL path: the three matrices folded into one per primitive. 16 multiply-adds a vertex instead of
 * 34; the rounding is not the chained one, so the software raster (the reference the regression
 * checks) keeps the chain. */
static void vshared_matrix(vshared *sh) { pvw_matrix(sh->m); }


/* Hardware vertex transform (PES6_GPU_XFORM, docs/43-vulkan.md).
 *   1 (stage 1): geometry that is not skinned. A vertex keeps its model position (w = 1) and the
 *     shader multiplies it by the primitive's projection x view x world, clipping in clip space
 *     instead of the CPU. Colour, fog and texture coordinates are still worked out here.
 *   2 (stage 2): also the skinned models. The shader blends the eight bones, lights the vertex and
 *     works out its fog factor; the CPU only decodes the model position, the weights (8 bits) and
 *     the normal.
 * 0 (the default) keeps every vertex on the CPU path. g_xf_prim is set by draw_prim for one
 * primitive at a time; g_xf_backend says what the GPU back end can take (today only Vulkan). */
#define XF_BLOCK_FLOATS 256          /* 1 KB, the same as VK_XF_BLOCK: 59 vec4 in use */
#ifndef XF_MAX_BLOCKS
#define XF_MAX_BLOCKS 12000          /* the back end's ring (VK_XF_RING): past this, the CPU transforms */
#endif
static int g_xf_prim;
static int g_xf_bone = -1;           /* the block of the current skinned primitive */
static float *g_xf_blocks;           /* the blocks of the flush being built */
static int g_xf_nblocks, g_xf_maxblocks;
static int g_xf_capped;              /* primitives that fell back to the CPU (the ring was full) */
static int g_xf_last1 = -1, g_xf_last1_mode;   /* the last block, to share it when the state repeats */
#ifdef PES6_HAVE_GL
static int g_xf_backend;
static int g_xf_env = -1;
static float g_xf_m[16];

/* How much of the transform the shader takes: 0 off, 1 unskinned, 2 also skinned. Read once. */
static int xf_wanted(void) {
    if (g_xf_env < 0) {
        const char *e = getenv("PES6_GPU_XFORM");
        /* Por defecto la transformacion la hace la GPU (Vulkan): el hilo de la GE hacia las matrices,
         * luces y niebla en la CPU y a 60 Hz eso calienta. PES6_GPU_XFORM=0 la devuelve a la CPU. */
        int v = e && *e ? atoi(e) : 2;
        if (v == 0 && e && *e && *e != '0') v = 1;      /* "on", "yes": the first stage */
        if (v < 0) v = 0;
        if (v > 2) v = 2;
        g_xf_env = v;
    }
    return g_xf_env < g_xf_backend ? g_xf_env : g_xf_backend;
}
#endif

#ifdef PES6_HAVE_GL
static float g_xf_morph[36];         /* lo propio del bloque en modo 3 (mesh_draw) */
static float g_xf_cloth;             /* modo 2: donde estan los desplazamientos de la tela (0 = no) */
/* The block the vertex shader reads for one skinned draw, laid out as vec4 arrays (std140): eight
 * bone matrices (four columns each), the world matrix, the four lights, the material and the fog
 * row. It mirrors what light_vertex does, so the GPU and the CPU agree. Returns its index, or -1. */
GE_STAGE static int xf_block_new(const vshared *sh, int has_col, int mode) {
    if (g_xf_nblocks >= XF_MAX_BLOCKS) {            /* the ring is full: this one on the CPU */
        g_xf_capped++;
        return -1;
    }
    if (g_xf_nblocks == g_xf_maxblocks) {
        const int n = g_xf_maxblocks ? g_xf_maxblocks * 2 : 64;
        float *p = (float *)realloc(g_xf_blocks, (size_t)n * XF_BLOCK_FLOATS * sizeof(float));
        if (!p) return -1;
        g_xf_blocks = p; g_xf_maxblocks = n;
    }
    /* Only the fields the shader reads are written: no 1 KB memset per primitive (the match sends
     * thousands). An unskinned primitive that shares the previous matrix shares its block too. */
    float *b = g_xf_blocks + (size_t)g_xf_nblocks * XF_BLOCK_FLOATS;
    memcpy(b + 236, g_xf_m, 16 * sizeof(float));        /* model -> clip */
    b[252] = (float)mode;
    if (mode == 3) {                                    /* face gestures: ge.vert, bone[0..8] */
        memset(b, 0, 128 * sizeof(float));
        memcpy(b, g_xf_morph, sizeof g_xf_morph);
    }
    for (int i = 0; mode == 2 && i < 8; i++) {          /* columns of the 4x3, translation last */
        const float *B = S.bone + i * 12;
        float *o = b + i * 16;
        o[0] = B[0]; o[1] = B[1]; o[2] = B[2];
        o[4] = B[3]; o[5] = B[4]; o[6] = B[5];
        o[8] = B[6]; o[9] = B[7]; o[10] = B[8];
        o[12] = B[9]; o[13] = B[10]; o[14] = B[11];
    }
    if (mode == 2) b[3] = g_xf_cloth;                   /* bone[0].w, libre en los huesos */
    for (int k = 0; k < 3; k++) {                       /* world: wp = p*x + y + z + translation */
        b[128 + k] = S.world[k];
        b[132 + k] = S.world[3 + k];
        b[136 + k] = S.world[6 + k];
        b[140 + k] = S.world[9 + k];
    }
    for (int i = 0; i < sh->nlights && i < 4; i++) {
        b[144 + i * 4] = sh->light[i].v[0]; b[145 + i * 4] = sh->light[i].v[1];
        b[146 + i * 4] = sh->light[i].v[2]; b[147 + i * 4] = sh->light[i].point ? 1.0f : 0.0f;
        b[160 + i * 4] = sh->light[i].att[0]; b[161 + i * 4] = sh->light[i].att[1];
        b[162 + i * 4] = sh->light[i].att[2];
        b[176 + i * 4] = sh->light[i].amb[0]; b[177 + i * 4] = sh->light[i].amb[1];
        b[178 + i * 4] = sh->light[i].amb[2];
        b[192 + i * 4] = sh->light[i].dif[0]; b[193 + i * 4] = sh->light[i].dif[1];
        b[194 + i * 4] = sh->light[i].dif[2];
    }
    b[208] = sh->emissive[0]; b[209] = sh->emissive[1]; b[210] = sh->emissive[2]; b[211] = sh->alpha;
    b[212] = sh->ambient_g[0]; b[213] = sh->ambient_g[1]; b[214] = sh->ambient_g[2];
    b[215] = (float)sh->mat_update;
    b[216] = sh->mat_amb[0]; b[217] = sh->mat_amb[1]; b[218] = sh->mat_amb[2]; b[219] = sh->nsign;
    b[220] = sh->mat_dif[0]; b[221] = sh->mat_dif[1]; b[222] = sh->mat_dif[2]; b[223] = (float)sh->nlights;
    b[224] = sh->fog_z[0]; b[225] = sh->fog_z[1]; b[226] = sh->fog_z[2]; b[227] = sh->fog_z[3];
    b[228] = sh->fog_end; b[229] = sh->fog_scale; b[230] = sh->fog ? 1.0f : 0.0f; b[231] = sh->lit ? 1.0f : 0.0f;
    b[232] = has_col ? 1.0f : 0.0f; b[233] = (float)((S.cmd[C_MATALPHA] & 0xFF) | 1);
    /* The same state as the primitive before (same model, same player, same lights) shares the block:
     * the match sends thousands with the same matrices. */
    if (g_xf_last1 >= 0 && g_xf_last1_mode == mode) {
        const float *p = g_xf_blocks + (size_t)g_xf_last1 * XF_BLOCK_FLOATS;
        /* Mode 1 only writes 236..252 (model->clip and mode): world/lights/bones are not used by
         * the shader there and the rest of a fresh block is uninitialised. Mode 2 writes 0..252. */
        const int from = mode < 2 ? 236 : 0;
        if (memcmp(p + from, b + from, (size_t)(253 - from) * sizeof(float)) == 0) return g_xf_last1;
    }
    g_xf_last1 = g_xf_nblocks;
    g_xf_last1_mode = mode;
    return g_xf_nblocks++;
}
#endif

/* Decode one vertex and take it to screen space. */
GE_STAGE static void vertex_transform(const vformat *f, const uint8_t *p, const vshared *sh, int textured,
                             svert *o) {
    float x = 0, y = 0, z = 0, u = 0, v = 0;

    switch (f->pos) {
    case 1: x = (int8_t)p[f->pos_off]; y = (int8_t)p[f->pos_off + 1]; z = (int8_t)p[f->pos_off + 2];
            if (!f->through) { x /= 128.0f; y /= 128.0f; z /= 128.0f; }
            break;
    case 2: x = (float)rds16(p + f->pos_off); y = (float)rds16(p + f->pos_off + 2);
            if (f->through) z = (float)rdu16(p + f->pos_off + 4);
            else { z = (float)rds16(p + f->pos_off + 4); x /= 32768.0f; y /= 32768.0f; z /= 32768.0f; }
            break;
    case 3: x = rdf(p + f->pos_off); y = rdf(p + f->pos_off + 4); z = rdf(p + f->pos_off + 8); break;
    default: break;
    }
    switch (f->tc) {
    case 1: u = p[f->tc_off]; v = p[f->tc_off + 1];
            if (!f->through) { u /= 128.0f; v /= 128.0f; }
            break;
    case 2: u = (float)rdu16(p + f->tc_off); v = (float)rdu16(p + f->tc_off + 2);
            if (!f->through) { u /= 32768.0f; v /= 32768.0f; }
            break;
    case 3: u = rdf(p + f->tc_off); v = rdf(p + f->tc_off + 4); break;
    default: break;
    }
    switch (f->col) {
    case 4: o->col = from565((uint32_t)rdu16(p + f->col_off)); break;
    case 5: o->col = from5551((uint32_t)rdu16(p + f->col_off)); break;
    case 6: o->col = from4444((uint32_t)rdu16(p + f->col_off)); break;
    case 7: memcpy(&o->col, p + f->col_off, 4); break;
    default:
        /* No per-vertex colour: the material's ambient colour stands in. */
        o->col = sh->ambient;
        break;
    }

    float nx = 0, ny = 0, nz = 1;
    if (sh->lit) {
        const uint8_t *np = p + f->nrm_off;
        if (f->nrm == 1) { nx = (int8_t)np[0] / 127.0f; ny = (int8_t)np[1] / 127.0f; nz = (int8_t)np[2] / 127.0f; }
        else if (f->nrm == 2) { nx = rds16(np) / 32767.0f; ny = rds16(np + 2) / 32767.0f; nz = rds16(np + 4) / 32767.0f; }
        else if (f->nrm == 3) { nx = rdf(np); ny = rdf(np + 4); nz = rdf(np + 8); }
    }

    if (g_xf_prim) {
        /* The shader does the matrix (and, with bones, the blend), the lights and the fog; the CPU
         * only leaves the model position, the colour, the normal and, with bones, the eight weights
         * (8 bits, 0..1). No near-plane test: the pipeline clips. Fog off is "no fog", as on the CPU
         * path. This is what makes the stadium (no bones) cheap too: light_vertex and the fog factor
         * are a square root and three lights a vertex, and they move to the GPU. */
        o->clipped = 0;
        o->fog = 1.0f;
        if (g_xf_prim == 2) {
            for (int i = 0; i < 8; i++) {
                float w = 0.0f;
                if (i < f->nweights) {
                    const uint8_t *wp = p + f->wt_off;
                    w = f->wt == 1 ? (float)wp[i] / 128.0f
                      : f->wt == 2 ? (float)rdu16(wp + i * 2) / 32768.0f : rdf(wp + i * 4);
                }
                /* The GE's weights are not limited to 1 (u8 weights are /128, so up to ~1,99):
                 * clamping them at 1 shortened the blend and folded the model over itself. */
                o->wt[i] = (uint8_t)(w <= 0.0f ? 0 : w >= 1.992f ? 255 : (int)(w * 128.0f + 0.5f));
            }
        }
        const float nc[3] = { nx, ny, nz };
        for (int k = 0; k < 3; k++)
            o->nrm[k] = (int16_t)(nc[k] <= -1.0f ? -32767 : nc[k] >= 1.0f ? 32767 : (int)(nc[k] * 32767.0f));
        o->nrm[3] = 0;
        o->cx = x; o->cy = y; o->cz = z; o->cw = 1.0f;
        if (textured) {
            o->u = (u * sh->su + sh->ou) * sh->tw;
            o->v = (v * sh->sv + sh->ov) * sh->th;
        } else {
            o->u = o->v = 0;
        }
        return;
    }

    /* Skinning: the position is a weighted blend of its images under up to
     * eight bone matrices; the world matrix then applies as usual. */
    if (f->wt && !f->through) {
        float sx = 0, sy = 0, sz = 0, tx = 0, ty = 0, tz = 0;
        for (int i = 0; i < f->nweights; i++) {
            const uint8_t *wp = p + f->wt_off;
            float w = f->wt == 1 ? (float)wp[i] / 128.0f
                    : f->wt == 2 ? (float)rdu16(wp + i * 2) / 32768.0f : rdf(wp + i * 4);
            if (w == 0) continue;
            const float *B = S.bone + i * 12;
            sx += w * (x * B[0] + y * B[3] + z * B[6] + B[9]);
            sy += w * (x * B[1] + y * B[4] + z * B[7] + B[10]);
            sz += w * (x * B[2] + y * B[5] + z * B[8] + B[11]);
            if (sh->lit) {
                tx += w * (nx * B[0] + ny * B[3] + nz * B[6]);
                ty += w * (nx * B[1] + ny * B[4] + nz * B[7]);
                tz += w * (nx * B[2] + ny * B[5] + nz * B[8]);
            }
        }
        x = sx; y = sy; z = sz;
        if (sh->lit) { nx = tx; ny = ty; nz = tz; }
        static int gbox = -1;                  /* por vertice: getenv se lee una sola vez */
        if (gbox < 0) gbox = getenv("PES6_GBOX") != NULL;
        if (gbox) {              /* caja de los vertices skineados del propio juego */
            static float blo[3] = { 1e9f, 1e9f, 1e9f }, bhi[3] = { -1e9f, -1e9f, -1e9f };
            static uint32_t lastb;
            const uint32_t nowb = (uint32_t)psp_display_vblanks();
            if (x < blo[0]) blo[0] = x; if (y < blo[1]) blo[1] = y; if (z < blo[2]) blo[2] = z;
            if (x > bhi[0]) bhi[0] = x; if (y > bhi[1]) bhi[1] = y; if (z > bhi[2]) bhi[2] = z;
            if (nowb - lastb >= 60) {
                lastb = nowb;
                fprintf(stderr, "[gbox] x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f\n",
                        blo[0], bhi[0], blo[1], bhi[1], blo[2], bhi[2]);
                blo[0] = blo[1] = blo[2] = 1e9f;
                bhi[0] = bhi[1] = bhi[2] = -1e9f;
            }
        }
    }
    if (sh->lit) o->col = light_vertex(sh, x, y, z, nx, ny, nz, o->col, f->col >= 4);

    o->clipped = 0;
    o->fog = 1.0f;
    if (sh->fog && !f->through) {
        const float vz = x * sh->fog_z[0] + y * sh->fog_z[1] + z * sh->fog_z[2] + sh->fog_z[3];
        const float k = (vz + sh->fog_end) * sh->fog_scale;
        o->fog = k > 0.0f ? (k < 1.0f ? k : 1.0f) : 0.0f;
    }
    if (f->through) {
        /* Already in screen space, texture coordinates already in texels. */
        o->x = x; o->y = y; o->z = z; o->iw = 1.0f; o->u = u; o->v = v;
        return;
    }


    if (!sh->screen) {
        const float *M = sh->m;
        const float cx = x * M[0] + y * M[4] + z * M[8] + M[12];
        const float cy = x * M[1] + y * M[5] + z * M[9] + M[13];
        const float cz = x * M[2] + y * M[6] + z * M[10] + M[14];
        const float cw = x * M[3] + y * M[7] + z * M[11] + M[15];
        o->cx = cx; o->cy = cy; o->cz = cz; o->cw = cw;
        if (textured) {
            o->u = (u * sh->su + sh->ou) * sh->tw;
            o->v = (v * sh->sv + sh->ov) * sh->th;
        } else {
            o->u = o->v = 0;
        }
        if (!(cw > 1e-6f) || cz + cw < 0.0f) o->clipped = 1;
        return;
    }
    /* model -> world -> view (4x3 each, column-major), then projection. */
    const float *W = S.world, *V = S.view, *P = S.proj;
    float wx = x * W[0] + y * W[3] + z * W[6] + W[9];
    float wy = x * W[1] + y * W[4] + z * W[7] + W[10];
    float wz = x * W[2] + y * W[5] + z * W[8] + W[11];
    float vx = wx * V[0] + wy * V[3] + wz * V[6] + V[9];
    float vy = wx * V[1] + wy * V[4] + wz * V[7] + V[10];
    float vz = wx * V[2] + wy * V[5] + wz * V[8] + V[11];
    float cx = vx * P[0] + vy * P[4] + vz * P[8] + P[12];
    float cy = vx * P[1] + vy * P[5] + vz * P[9] + P[13];
    float cz = vx * P[2] + vy * P[6] + vz * P[10] + P[14];
    float cw = vx * P[3] + vy * P[7] + vz * P[11] + P[15];
    o->cx = cx; o->cy = cy; o->cz = cz; o->cw = cw;
    if (textured) {
        o->u = (u * sh->su + sh->ou) * sh->tw;
        o->v = (v * sh->sv + sh->ov) * sh->th;
    } else {
        o->u = o->v = 0;
    }
    /* Behind the near plane (z < -w) a vertex cannot be projected; triangles
     * that cross it are clipped in draw_triangle_clipped. */
    if (!(cw > 1e-6f) || cz + cw < 0.0f) { o->clipped = 1; return; }
    /* GL takes triangles in clip space and divides on the GPU: only the software raster and
     * GL sprites need the vertex on screen (docs/32 §13). */
    if (sh->screen == 1) project(o);
}

#define MAX_VERTS 65536
static svert g_verts[MAX_VERTS];

/* Rasterize the n transformed vertices in g_verts as primitive `type`,
 * within c's scissor. */
static void raster(const draw_ctx *c, uint32_t type, uint32_t n) {
    switch (type) {
    case 3:
        for (uint32_t i = 0; i + 2 < n; i += 3)
            draw_triangle_clipped(c, &g_verts[i], &g_verts[i + 1], &g_verts[i + 2]);
        break;
    case 4:
        /* A strip alternates winding; keep it consistent for culling. */
        for (uint32_t i = 0; i + 2 < n; i++) {
            if (i & 1) draw_triangle_clipped(c, &g_verts[i + 1], &g_verts[i], &g_verts[i + 2]);
            else       draw_triangle_clipped(c, &g_verts[i], &g_verts[i + 1], &g_verts[i + 2]);
        }
        break;
    case 5:
        for (uint32_t i = 1; i + 1 < n; i++)
            draw_triangle_clipped(c, &g_verts[0], &g_verts[i], &g_verts[i + 1]);
        break;
    default:
        for (uint32_t i = 0; i + 1 < n; i += 2)
            draw_sprite(c, &g_verts[i], &g_verts[i + 1]);
        break;
    }
}

/* ---- parallel rasterization ----------------------------------------------
 * A primitive is split into horizontal bands, one per thread: each thread
 * runs the whole primitive with the scissor narrowed to its band. Bands do
 * not overlap and a primitive is finished before the next starts, so the
 * result is bit-identical to the single-threaded one.
 *
 * Small primitives are not worth the hand-over and run inline. (Spinning
 * helpers so that every primitive could be split was tried: it starved the
 * main and audio threads and made everything slower.)
 * PES6_GE_THREADS=N sets the thread count (1 = off; default: cores, max 8). */
#define MAX_RASTER_THREADS 8
#define PARALLEL_MIN_AREA  12000.0f      /* bounding-box pixels; smaller ones run inline */
#define SPIN_BEFORE_SLEEP  4000          /* a few microseconds of polling */

static struct {
    int n;                               /* helper threads (0 = serial) */
    pthread_mutex_t mu;
    pthread_cond_t wake;
    atomic_ullong gen;                   /* bumped once per job */
    atomic_int pending;                  /* helpers still working on it */
    atomic_int sleepers;
    draw_ctx ctx[MAX_RASTER_THREADS];
    uint64_t pix[MAX_RASTER_THREADS];
    uint32_t type, count;
} W = { .mu = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER };

static void *raster_worker(void *arg) {
    const int id = (int)(intptr_t)arg;
    unsigned long long seen = 0;
    for (;;) {
        int spins = 0;
        while (atomic_load_explicit(&W.gen, memory_order_acquire) == seen) {
            if (++spins < SPIN_BEFORE_SLEEP) continue;
            pthread_mutex_lock(&W.mu);
            atomic_fetch_add(&W.sleepers, 1);
            while (atomic_load(&W.gen) == seen) pthread_cond_wait(&W.wake, &W.mu);
            atomic_fetch_sub(&W.sleepers, 1);
            pthread_mutex_unlock(&W.mu);
        }
        seen = atomic_load_explicit(&W.gen, memory_order_acquire);
        raster(&W.ctx[id], W.type, W.count);
        atomic_fetch_sub_explicit(&W.pending, 1, memory_order_release);
    }
    return NULL;
}

static void raster_threads_init(void) {
    const char *e = getenv("PES6_GE_THREADS");
    long n = e && *e ? atol(e) : sysconf(_SC_NPROCESSORS_ONLN);
    if (n > MAX_RASTER_THREADS) n = MAX_RASTER_THREADS;
    for (long i = 0; i + 1 < n; i++) {
        pthread_t th;
        if (pthread_create(&th, NULL, raster_worker, (void *)(intptr_t)i) != 0) break;
        pthread_detach(th);
        W.n++;
    }
}

static void raster_parallel(const draw_ctx *c, uint32_t type, uint32_t n) {
    const int rows = c->sy1 - c->sy0 + 1;
    int parallel = W.n > 0 && rows >= 8 * (W.n + 1) && g_zfail_log <= 0;
    if (parallel) {
        /* Area of the vertices' bounding box inside the scissor. A vertex
         * behind the near plane has no screen position: assume the worst. */
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (uint32_t i = 0; i < n; i++) {
            const svert *v = &g_verts[i];
            if (v->clipped) { x0 = y0 = -1e9f; x1 = y1 = 1e9f; break; }
            if (!isfinite(v->x) || !isfinite(v->y)) continue;
            if (v->x < x0) x0 = v->x;
            if (v->x > x1) x1 = v->x;
            if (v->y < y0) y0 = v->y;
            if (v->y > y1) y1 = v->y;
        }
        if (x0 < (float)c->sx0) x0 = (float)c->sx0;
        if (y0 < (float)c->sy0) y0 = (float)c->sy0;
        if (x1 > (float)c->sx1 + 1) x1 = (float)c->sx1 + 1;
        if (y1 > (float)c->sy1 + 1) y1 = (float)c->sy1 + 1;
        parallel = x1 > x0 && y1 > y0 && (x1 - x0) * (y1 - y0) >= PARALLEL_MIN_AREA;
    }
    if (!parallel) { raster(c, type, n); return; }

    const int parts = W.n + 1;
    draw_ctx mine = *c;
    for (int i = 0; i < parts; i++) {
        draw_ctx *b = i < W.n ? &W.ctx[i] : &mine;
        *b = *c;
        b->sy0 = c->sy0 + rows * i / parts;
        b->sy1 = c->sy0 + rows * (i + 1) / parts - 1;
        if (i < W.n) { W.pix[i] = 0; b->npix = &W.pix[i]; }
    }
    W.type = type;
    W.count = n;
    atomic_store_explicit(&W.pending, W.n, memory_order_release);
    atomic_fetch_add_explicit(&W.gen, 1, memory_order_release);
    if (atomic_load(&W.sleepers)) {
        pthread_mutex_lock(&W.mu);
        pthread_cond_broadcast(&W.wake);
        pthread_mutex_unlock(&W.mu);
    }

    raster(&mine, type, n);

    while (atomic_load_explicit(&W.pending, memory_order_acquire) != 0) { /* spin: helpers are mid-band */ }
    for (int i = 0; i < W.n; i++) g_stats.pixels += W.pix[i];
}

/* ---- 6b. the GE on a thread of its own (docs/32 §11) -----------------------
 *
 * With pes6_ge_thread_start, display lists, vertices, texture identification and every GL call
 * leave the game's thread. One queue, one consumer: lists, presents and the marks of faces.c run
 * in exactly the order the game produced them, so the picture is the one the inline GE draws. */
#include <sched.h>
#include <signal.h>
#include <time.h>

#define GE_RING      4096u           /* a match frame is about 70 lists */
#define GE_CB_RING   16384u          /* far above what a frame can owe; never waited on */
#define GE_STACK     (4u << 20)

typedef struct { pes6_ge_job fn; uint64_t a, b; } ge_op;
typedef struct { uint32_t fn, a0, a1; } ge_cb;

static struct {
    int on;
    pthread_t th;
    void (*start)(void);
    ge_op ring[GE_RING];
    _Atomic uint32_t head, tail;     /* the game writes head, the GE thread tail */
    atomic_int sleeping, waiting;
    pthread_mutex_t mu;
    pthread_cond_t wake, idle;
    ge_cb cb[GE_CB_RING];
    _Atomic uint32_t cb_head, cb_tail;
    atomic_uint_fast64_t cpu_ns, wait_ns;
} T = { .mu = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER, .idle = PTHREAD_COND_INITIALIZER };

static inline int on_ge_thread(void) { return T.on && pthread_equal(pthread_self(), T.th); }
static inline int ge_elsewhere(void) { return T.on && !pthread_equal(pthread_self(), T.th); }

static inline void cpu_pause(void) {
#if defined(__aarch64__)
    __asm__ volatile("yield");
#elif defined(__x86_64__)
    __asm__ volatile("pause");
#endif
}

static void *ge_thread(void *arg) {
    (void)arg;
    /* Timers and ^C belong to the game's thread (the report reads the guest as it stands). */
    sigset_t all;
    sigfillset(&all);
    sigdelset(&all, SIGSEGV); sigdelset(&all, SIGBUS); sigdelset(&all, SIGILL);
    sigdelset(&all, SIGFPE); sigdelset(&all, SIGABRT);
    sigdelset(&all, SIGUSR2);           /* la pila que pide el vigilante (crash.c) */
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    if (T.start) T.start();
    for (;;) {
        uint32_t tail = atomic_load_explicit(&T.tail, memory_order_relaxed);
        int spin = 0;
        while (atomic_load_explicit(&T.head, memory_order_acquire) == tail) {
            if (++spin < 2000) { cpu_pause(); continue; }    /* lists come in bursts: no sleep between two */
            struct timespec c;
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c);
            atomic_store_explicit(&T.cpu_ns, (uint64_t)c.tv_sec * 1000000000ull + (uint64_t)c.tv_nsec, memory_order_relaxed);
            pthread_mutex_lock(&T.mu);
            atomic_store(&T.sleeping, 1);
            if (atomic_load(&T.head) == tail) pthread_cond_wait(&T.wake, &T.mu);
            atomic_store(&T.sleeping, 0);
            pthread_mutex_unlock(&T.mu);
            spin = 0;
        }
        const ge_op op = T.ring[tail % GE_RING];
        op.fn(op.a, op.b);
        atomic_store_explicit(&T.tail, tail + 1, memory_order_release);
        if (atomic_load(&T.waiting)) {
            pthread_mutex_lock(&T.mu);
            pthread_cond_broadcast(&T.idle);
            pthread_mutex_unlock(&T.mu);
        }
    }
    return NULL;
}

int pes6_ge_thread_start(void (*on_thread)(void)) {
    if (T.on) return 0;
    T.start = on_thread;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, GE_STACK);
    T.on = 1;
    const int rc = pthread_create(&T.th, &at, ge_thread, NULL);
    pthread_attr_destroy(&at);
    if (rc != 0) { T.on = 0; return -1; }
    return 0;
}

int pes6_ge_thread_on(void) { return T.on; }

/* Until everything posted so far has run. */
static void ge_drain(void) {
    if (!ge_elsewhere()) return;
    const uint32_t want = atomic_load_explicit(&T.head, memory_order_relaxed);
    if (atomic_load_explicit(&T.tail, memory_order_acquire) == want) return;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    pthread_mutex_lock(&T.mu);
    atomic_store(&T.waiting, 1);
    while (atomic_load(&T.tail) != want) pthread_cond_wait(&T.idle, &T.mu);
    atomic_store(&T.waiting, 0);
    pthread_mutex_unlock(&T.mu);
    clock_gettime(CLOCK_MONOTONIC, &b);
    atomic_fetch_add_explicit(&T.wait_ns, (uint64_t)((b.tv_sec - a.tv_sec) * 1000000000ll + (b.tv_nsec - a.tv_nsec)),
                              memory_order_relaxed);
}

void pes6_ge_post(pes6_ge_job fn, uint64_t a, uint64_t b) {
    if (!ge_elsewhere()) { fn(a, b); return; }
    const uint32_t head = atomic_load_explicit(&T.head, memory_order_relaxed);
    while (head - atomic_load_explicit(&T.tail, memory_order_acquire) >= GE_RING) sched_yield();
    T.ring[head % GE_RING] = (ge_op){ fn, a, b };
    atomic_store_explicit(&T.head, head + 1, memory_order_release);
    if (atomic_load(&T.sleeping)) {
        pthread_mutex_lock(&T.mu);
        pthread_cond_signal(&T.wake);
        pthread_mutex_unlock(&T.mu);
    }
}

static void call_job(uint64_t a, uint64_t b) { (void)b; ((void (*)(void))(uintptr_t)a)(); }

void pes6_ge_call(void (*fn)(void)) {
    if (!ge_elsewhere()) { fn(); return; }
    pes6_ge_post(call_job, (uint64_t)(uintptr_t)fn, 0);
    ge_drain();
}

void pes6_ge_thread_stats(uint64_t *cpu_ns, uint64_t *wait_ns) {
    *cpu_ns = atomic_load_explicit(&T.cpu_ns, memory_order_relaxed);
    *wait_ns = atomic_load_explicit(&T.wait_ns, memory_order_relaxed);
}

/* P6M: estadisticas por ventana de log para la ruta de lotes fijos en GPU (Vulkan). */
static int g_p6m_scene_active;
static struct {
    uint64_t scenes, meshes, tris;
    uint64_t fixed_hits, fixed_new;
    uint64_t fallback_flag, fallback_xf, fallback_mem, fallback_other;
    uint64_t cpu_ns;
} g_p6m;

#ifdef PES6_HAVE_GL
#include "ge_vk.c"          /* GPU rasterization, Vulkan 1.1 (docs/43-vulkan.md); shares this file's private types */
#endif

static uint32_t g_fixed_hits, g_fixed_new;   /* mallas fijas, para el log de los cuerpos */

/* ---- a mesh from the mods in place of the game's (docs/48, docs/49) ------------------------- */
static pes6_ge_mesh_fn g_mesh;
static int g_mesh_skip;                 /* la malla entera ya sustituyo a la cabeza del juego... */
static uint32_t g_mesh_tex;             /* ...y solo se oculta lo que use su textura de cara */
static float g_hide2d[2][4];             /* screen rectangles (480x272) whose 2D primitives are not drawn */
static int g_hide2d_n;
void pes6_ge_hide_2d(const float (*r)[4], int n) {
    if (n > 2) n = 2;
    for (int i = 0; i < n; i++) memcpy(g_hide2d[i], r[i], sizeof g_hide2d[i]);
    __atomic_store_n(&g_hide2d_n, n, __ATOMIC_RELEASE);
}
static int g_mesh_skinned;              /* la primitiva actual lleva huesos (cuerpo animado) */
static uint32_t g_mesh_node;            /* ...but only this node (the head): eyes, ears and brows of the
                                         * game keep being drawn (they are animated and textured) */
static int g_mesh_skipped;
static float g_morph_w[15];             /* gestos de la cara que se dibuja (pes6_ge_morph_weight) */
static float g_eye_uv[4] = {1.0f, 1.0f, 0.0f, 0.0f}; /* matriz UV de ojos del juego: su, sv, ou, ov */
static void set_eye_uv_job(uint64_t a, uint64_t b) {
    const uint32_t w[4] = { (uint32_t)a, (uint32_t)(a >> 32), (uint32_t)b, (uint32_t)(b >> 32) };
    memcpy(g_eye_uv, w, sizeof w);
}
void pes6_ge_face_eye_uv(float su, float sv, float ou, float ov) {
    uint32_t w[4];
    memcpy(&w[0], &su, 4); memcpy(&w[1], &sv, 4); memcpy(&w[2], &ou, 4); memcpy(&w[3], &ov, 4);
    pes6_ge_post(set_eye_uv_job, (uint64_t)w[0] | (uint64_t)w[1] << 32, (uint64_t)w[2] | (uint64_t)w[3] << 32);
}
void pes6_ge_face_eye_uv_get(float out[4]) { memcpy(out, g_eye_uv, 4 * sizeof(float)); }
static int g_morph_on = 1;              /* PES6_MORPH=0 */
static int gpu_morph_on(void) {         /* PES6_GPU_MORPH=0: los gestos en la CPU */
    static int on = -1;
    if (on < 0) { const char *e = getenv("PES6_GPU_MORPH"); on = !(e && *e == '0'); }
    return on;
}
static int g_mesh_env = -1;
enum { GE_FACE_MAX = 64 };
static struct { uint32_t lo, hi, slot; } g_face[GE_FACE_MAX]; /* trozos de cabeza/pelo del jugador actual */
static int g_nface;
static uint32_t g_hide_lo, g_hide_hi;                 /* el pelo del juego del modelo en curso */
static float g_mesh_scale = 1.0f / 32768.0f;
static float g_mesh_off[3];
static int g_mesh_swap;
static float g_mesh_rot[3];

static pes6_ge_body_fn g_body;
void pes6_ge_set_body(pes6_ge_body_fn fn) { g_body = fn; }
uint32_t pes6_ge_target(void) { return ((S.cmd[C_FBW] & 0xFF0000u) << 8) | S.cmd[C_FBP]; }
void pes6_ge_set_mesh(pes6_ge_mesh_fn fn) { g_mesh = fn; }

#if defined(PES6_HAVE_GL) && defined(PES6_USE_VK)
int pes6_ge_cloth_ready(void) {          /* PES6_GPU_CLOTH=0: la tela en la CPU */
    static int off = -1;
    if (off < 0) { const char *e = getenv("PES6_GPU_CLOTH"); off = e && *e == '0'; }
    return !off && G.on && g_cl_pipe && xf_wanted() >= 2;
}
int pes6_ge_cloth_slot(uint32_t slot, const pes6_ge_cloth_shape *shape) { return cloth_vk_slot(slot, shape); }
void pes6_ge_cloth_step(uint32_t slot, const pes6_ge_cloth_plan *plan, const float *from, const float *to,
                        const float *acc, const float *pose, uint32_t nbones) {
    cloth_vk_step(slot, plan, from, to, acc, pose, nbones);
}
#else
int pes6_ge_cloth_ready(void) { return 0; }
int pes6_ge_cloth_slot(uint32_t slot, const pes6_ge_cloth_shape *shape) { (void)slot; (void)shape; return 0; }
void pes6_ge_cloth_step(uint32_t slot, const pes6_ge_cloth_plan *plan, const float *from, const float *to,
                        const float *acc, const float *pose, uint32_t nbones) {
    (void)slot; (void)plan; (void)from; (void)to; (void)acc; (void)pose; (void)nbones;
}
#endif
static pes6_ge_ball_fn g_ball;
void pes6_ge_set_ball(pes6_ge_ball_fn fn) { __atomic_store_n(&g_ball, fn, __ATOMIC_RELEASE); }
pes6_ge_mesh_fn pes6_ge_mesh_current(void) { return g_mesh; }
uint32_t pes6_ge_node(void) { return g_mesh_node; }
int pes6_ge_skinned(void) { return g_mesh_skinned; }
int pes6_ge_bones(const float **m) { *m = S.bone; return S.bone_n; }
static uint32_t g_node;                     /* node of the model being drawn (PES6_BONE_LOG) */
static int g_ground_decal;                  /* las primitivas son de la capa de suelo (escudos) */
static void set_ground_decal_job(uint64_t on, uint64_t unused) { (void)unused; g_ground_decal = (int)on; }
void pes6_ge_set_ground_decal(int on) { pes6_ge_post(set_ground_decal_job, (uint64_t)on, 0); }
static void set_node_job(uint64_t node, uint64_t unused) { (void)unused; g_node = (uint32_t)node; }
void pes6_ge_set_node(uint32_t node) { pes6_ge_post(set_node_job, node, 0); }
void pes6_ge_mesh_model_start(void) {
    g_mesh_skip = 0; g_mesh_tex = 0; g_mesh_skipped = 0;
    g_nface = 0;
    g_hide_lo = g_hide_hi = 0;
    memset(g_morph_w, 0, sizeof g_morph_w);
    g_eye_uv[0] = g_eye_uv[1] = 1.0f; g_eye_uv[2] = g_eye_uv[3] = 0.0f;
}
void pes6_ge_hide(uint64_t lo, uint64_t hi) { g_hide_lo = (uint32_t)lo; g_hide_hi = (uint32_t)hi; }
void pes6_ge_face_part(uint64_t range, uint64_t slot) {
    if (g_nface >= GE_FACE_MAX) return;
    g_face[g_nface].lo = (uint32_t)range; g_face[g_nface].hi = (uint32_t)(range >> 32);
    g_face[g_nface++].slot = (uint32_t)slot & 0xFFu;
}
/* Densidad UV del ojo que carga el propio juego para cada cabeza (clave: su trozo de ojos). Se mide
 * al enviar ese trozo; en el primer cuadro de una cabeza aun no hay dato y la mirada va sin escalar. */
static struct { uint32_t lo; float d[2][2]; } g_eye_ref[64];
static unsigned g_eye_ref_next;
static uint32_t eye_piece_lo(void) {
    for (int i = 0; i < g_nface; i++) if (g_face[i].slot == 1) return g_face[i].lo;
    return 0;
}
static const float *eye_ref_get(int lado) {
    const uint32_t lo = eye_piece_lo();
    for (int i = 0; lo && i < 64; i++) if (g_eye_ref[i].lo == lo) return g_eye_ref[i].d[lado];
    return NULL;
}
/* El ojo del juego: posiciones en unidades int16 y UV finales (con su escala de textura). */
static void eye_ref_measure(const vformat *f, uint32_t vaddr, const uint8_t *ip, uint32_t count,
                            float su, float ou, float sv, float ov) {
    enum { MAXV = 1024 };
    static float v[MAXV * 5];
    static uint8_t seen[MAXV];
    const uint32_t lo = eye_piece_lo(), stride = (uint32_t)f->size * (uint32_t)f->morph;
    if (!lo || f->through || f->wt || f->pos < 2 || !f->tc || (f->idx && !ip)) return;
    uint32_t nmax = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t ix = !f->idx ? i : f->idx == 1 ? ip[i] : f->idx == 2 ? (uint32_t)rdu16(ip + i * 2) : MAXV;
        if (ix < MAXV && ix + 1 > nmax) nmax = ix + 1;
    }
    const uint8_t *vp = nmax ? (const uint8_t *)psp_mem_ptr(vaddr, nmax * stride) : NULL;
    if (!vp) return;
    memset(seen, 0, sizeof seen);
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t ix = !f->idx ? i : f->idx == 1 ? ip[i] : f->idx == 2 ? (uint32_t)rdu16(ip + i * 2) : MAXV;
        if (ix >= MAXV || seen[ix]) continue;
        seen[ix] = 1;
        const uint8_t *p = vp + (size_t)ix * stride;
        float *o = v + n * 5;
        for (int k = 0; k < 3; k++)
            o[k] = f->pos == 2 ? (float)rds16(p + f->pos_off + 2 * k) : rdf(p + f->pos_off + 4 * k) * 32768.0f;
        float tu, tv;
        if (f->tc == 1) { tu = p[f->tc_off] / 128.0f; tv = p[f->tc_off + 1] / 128.0f; }
        else if (f->tc == 2) { tu = (float)rdu16(p + f->tc_off) / 32768.0f; tv = (float)rdu16(p + f->tc_off + 2) / 32768.0f; }
        else { tu = rdf(p + f->tc_off); tv = rdf(p + f->tc_off + 4); }
        o[3] = tu * su + ou; o[4] = tv * sv + ov;
        n++;
    }
    float d[2][2];
    pes6_eye_uv_density(v, n, 5, d);
    if (d[0][0] == 0.0f && d[1][0] == 0.0f) return;
    /* el juego dibuja cada ojo en una primitiva aparte: se guarda el lado que traiga esta */
    unsigned s = 0;                                     /* se vuelve a medir: la RAM se reutiliza */
    while (s < 64u && g_eye_ref[s].lo != lo) s++;
    if (s == 64u) {
        s = g_eye_ref_next++ % 64u;
        memset(g_eye_ref[s].d, 0, sizeof g_eye_ref[s].d);
        g_eye_ref[s].lo = lo;
    }
    for (int lado = 0; lado < 2; lado++)
        if (d[lado][0] != 0.0f) memcpy(g_eye_ref[s].d[lado], d[lado], sizeof d[lado]);
}

static int face_slot(uint32_t vaddr) {
    for (int i = 0; i < g_nface; i++)
        if ((vaddr & 0x0FFFFFFFu) >= g_face[i].lo && (vaddr & 0x0FFFFFFFu) < g_face[i].hi) return (int)g_face[i].slot;
    return -1;
}

/* La cabeza P6M que el GE acaba de dibujar (faces_mesh): su mundo, gestos y ojos van al puente. */
static void bridge_capture_face(const draw_ctx *c) {
    if (!pes6_render_bridge_capture_face_active) return;
    const int fid = pes6_faces_current();
    if (fid <= 0) return;
    float er[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const float *r0 = eye_ref_get(0), *r1 = eye_ref_get(1);
    if (r0) { er[0] = r0[0]; er[1] = r0[1]; }
    if (r1) { er[2] = r1[0]; er[3] = r1[1]; }
    render_lighting light;
    capture_lighting(&light, c);
    pes6_render_bridge_capture_face_active(fid, S.world, g_morph_w, g_eye_uv, er, &light);
}
void pes6_ge_morph_weight(uint64_t i, uint64_t bits) {   /* el peso tal cual, con su signo */
    const uint32_t b = (uint32_t)bits;
    if (i < 15) memcpy(&g_morph_w[i], &b, 4);
}

/* PES6_MESH=0 turns it off; PES6_MESH_SCALE (the mesh's units) and PES6_MESH_OFF="x,y,z" place it
 * inside the model; PES6_MESH_SWAP=PES6_MESH_ROT adapt the axes of a foreign mesh. */
static void mesh_env(void) {
    g_mesh_env = 1;
    const char *e = getenv("PES6_MESH");
    if (e && *e == '0') { g_mesh = NULL; return; }
    e = getenv("PES6_MORPH");
    g_morph_on = !(e && *e == '0');
    e = getenv("PES6_MESH_SCALE");
    if (e && *e) g_mesh_scale = (float)atof(e);
    e = getenv("PES6_MESH_OFF");
    if (e && *e) sscanf(e, "%f,%f,%f", &g_mesh_off[0], &g_mesh_off[1], &g_mesh_off[2]);
    e = getenv("PES6_MESH_SWAP");
    g_mesh_swap = e && *e && *e != '0';
    e = getenv("PES6_MESH_ROT");
    if (e && *e) sscanf(e, "%f,%f,%f", &g_mesh_rot[0], &g_mesh_rot[1], &g_mesh_rot[2]);
}

/* P6M en Vulkan: lotes estaticos guardados una vez en los buffers fijos (gl_fixed_*), con la
 * camara en el bloque de transformacion (modo 1). PES6_P6M_BATCH=0 desactiva la ruta y deja el
 * camino anterior (transformar en CPU y subir vertices cada cuadro) para medir A/B.
 * PES6_P6M_FIXED=0 desactiva solo los buffers fijos (deja agrupados los lotes de p6mesh). */
static int g_p6m_batch_env = -1, g_p6m_fixed_env = -1, g_p6m_opt_logged;

static int p6m_batch_on(void) {
    if (g_p6m_batch_env < 0) {
        const char *e = getenv("PES6_P6M_BATCH");
        g_p6m_batch_env = !(e && *e == '0');
    }
    return g_p6m_batch_env;
}

static int p6m_fixed_on(void) {
    if (g_p6m_fixed_env < 0) {
        const char *e = getenv("PES6_P6M_FIXED");
        g_p6m_fixed_env = (e && *e) ? (atoi(e) != 0) : p6m_batch_on();
    }
    return p6m_batch_on() && g_p6m_fixed_env;
}

static void p6m_opt_log(void) {
    if (g_p6m_opt_logged) return;
    g_p6m_opt_logged = 1;
    fprintf(stderr, "[p6m] ruta GPU fija %s (PES6_P6M_BATCH=%d, PES6_P6M_FIXED=%d)\n",
            p6m_fixed_on() ? "activa" : "desactivada", p6m_batch_on(), p6m_fixed_on());
}

void pes6_ge_p6m_report(FILE *out) {
    if (!out) return;
    ge_drain();
    if (!g_p6m.scenes) return;
    const double frames = (double)g_p6m.scenes;
    fprintf(out, "[p6m] %.2f ms/cuadro CPU escena (%.1f mallas, %.0f tris); fijas GPU %llu reutilizadas, "
                 "%llu nuevas; fallback CPU: flag %llu, xf %llu, buffer %llu, otros %llu",
            (double)g_p6m.cpu_ns / 1e6 / frames, (double)g_p6m.meshes / frames,
            (double)g_p6m.tris / frames, (unsigned long long)g_p6m.fixed_hits,
            (unsigned long long)g_p6m.fixed_new, (unsigned long long)g_p6m.fallback_flag,
            (unsigned long long)g_p6m.fallback_xf, (unsigned long long)g_p6m.fallback_mem,
            (unsigned long long)g_p6m.fallback_other);
#ifdef PES6_HAVE_GL
    gl_p6m_extra(out, g_p6m.scenes);
#endif
    fputc('\n', out);
    memset(&g_p6m, 0, sizeof g_p6m);
}

/* Malla P6M completa (cara, pelo, cuerpo, estadio): sus piezas van encadenadas en `hair`. */
#ifdef PES6_HAVE_GL
static int p6vk_geometry_ok(const draw_ctx *c);
static int p6vk_geometry_begin(const vshared *sh, int has_col, int mode);
#endif

GE_STAGE static void mesh_draw(const pes6_ge_mesh *m, const draw_ctx *base) {
    if (p6vk3d_owns()) return;               /* 3D en P6VK: se conservan las capturas */
    if (!g_mesh_env) mesh_env();
    if (!m || !m->v || !m->nv || !m->idx || !m->nt) return;
    uint32_t first = 0, last = m->nt;
    draw_ctx ctx = *base, *c = &ctx;
    if (m->probe_n && m->probe_out && !m->px && c->textured) {   /* color de la manga (docs/87) */
        const float su = f24(S.cmd[C_TEXSCALEU]), ou = f24(S.cmd[C_TEXOFFSETU]);
        const float sv = f24(S.cmd[C_TEXSCALEV]), ov = f24(S.cmd[C_TEXOFFSETV]);
        uint32_t texel[256];
        const uint32_t n = m->probe_n < 256 ? m->probe_n : 256;
        for (uint32_t i = 0; i < n; i++) {
            const float u = (1.0f + m->probe_uv[2 * i] / 8.0f) * su + ou;
            const float v = (1.0f + m->probe_uv[2 * i + 1] / 8.0f) * sv + ov;
            texel[i] = tex_fetch(&c->tex, (int)floorf(u * (float)c->tex.w), (int)floorf(v * (float)c->tex.h));
        }
        *m->probe_out = pes6_inner_dominant(texel, n);
    }
    if (m->px) {                /* el atlas del mod trae alfa: se corta (atest) y no se mezcla,
                                         * o la cara sale translucida (la paleta de PS2 va a 0x80) */
        c->atest = 1; c->atest_func = 7; c->atest_ref = m->atest_ref ? m->atest_ref : 0x80; c->atest_mask = 0xFF;
        c->blend = m->blend ? 1 : 0;    /* capas de estadio con alfa real: mezcla; el resto, opaco */
        if (m->blend) { c->blend_eq = 0; c->blend_a = 2; c->blend_b = 3;
                        if (!m->blend_zwrite) c->zwrite = 0; }
        if (m->bilinear) c->linear = 1;    /* PS2: TEX1 bilineal (mag/min) en las texturas */
        if (m->ground_decal) {
            c->ztest = 0;                  /* PS2: TEST.ZTST=ALWAYS para lineas/decales de suelo */
            c->zwrite = 0;
        }
        /* the mesh's own atlas (RGBA texels, not the game's format) */
        c->tex.repl = m->px;
        c->tex.hd = NULL;
        c->tex.data = (const uint8_t *)m->px;
        c->tex.w = m->tw; c->tex.h = m->th; c->tex.bufw = m->tw;
        c->tex.fmt = 7;
        c->tex.swizzled = 0;
        c->tex.clamp_u = 0; c->tex.clamp_v = 0;   /* UV directas de P6M2: repetir (lineas/césped) */
        c->tex.clut_hash = 0; c->tex.name = 0;
        if (m->tex_hash) { c->tex.hashed = 1; c->tex.sample = m->tex_hash; }  /* atlas inmutable de P6M */
        else { c->tex.hashed = 0; c->tex.sample = 0; }
        c->mip_linear = 0; c->textured = 1;
#ifdef PES6_HAVE_GL
        /* P6M estatico en GPU: cadena de mips generada al subir la textura (sin ella el patron de
         * sillas/rejas parpadea y hace moire al alejarse). En software se queda sin mips. */
        c->nmip = (G.on && m->uid && !m->fixed_lod) ? 16 : 0;
#else
        c->nmip = 0;
#endif
    }
    /* La forma original de la malla: si el juego estira la cabeza (ancho y alto de Editar), los tres
     * ejes se igualan a su media geometrica; el giro, la posicion y el tamano medio son los suyos. */
    float world[12];
    memcpy(world, S.world, sizeof world);
    float len[3];
    for (int k = 0; k < 3; k++)
        len[k] = sqrtf(world[k * 3] * world[k * 3] + world[k * 3 + 1] * world[k * 3 + 1] +
                       world[k * 3 + 2] * world[k * 3 + 2]);
    const float mean = cbrtf(len[0] * len[1] * len[2]);
    if (mean > 0.0f) {
        for (int k = 0; k < 9; k++) S.world[k] = world[k] * (mean / len[k / 3]);
        static int told, log = -1;
        if (log < 0) { const char *e = getenv("PES6_MESH_LOG"); log = e && *e && *e != '0'; }
        if (log && told < 8 && (fabsf(len[0] / mean - 1.0f) > 0.01f || fabsf(len[1] / mean - 1.0f) > 0.01f ||
                                fabsf(len[2] / mean - 1.0f) > 0.01f)) {
            told++;
            fprintf(stderr, "[mesh] el juego estira la cabeza: %.3f %.3f %.3f (se anula)\n",
                    len[0] / mean, len[1] / mean, len[2] / mean);
        }
    }
    vshared sh;
    memset(&sh, 0, sizeof sh);              /* estado limpio: el bloque fijo se deduplica por memcmp */
    sh.su = f24(S.cmd[C_TEXSCALEU]); sh.ou = f24(S.cmd[C_TEXOFFSETU]);
    sh.sv = f24(S.cmd[C_TEXSCALEV]); sh.ov = f24(S.cmd[C_TEXOFFSETV]);
    if (m->ad_anim) { sh.su = m->ad_su; sh.ou = m->ad_ou; sh.sv = m->ad_sv; sh.ov = m->ad_ov; }
    sh.tw = (float)c->tex.w; sh.th = (float)c->tex.h;
    sh.ambient = (S.cmd[C_MATAMBIENT] & 0xFFFFFFu) | ((S.cmd[C_MATALPHA] & 0xFFu) << 24);
    sh.screen = 1;
    sh.fog = c->fog;
    sh.lit = (int)(S.cmd[C_LIGHTING] & 1) && !c->clear;
    if (sh.lit) vshared_lights(&sh);
    /* Textura sin iluminar: el pelo se ve con los colores del atlas (el GE lo atenuaba ~0.75
     * con las luces del partido). El color de vertice blanco evita que el ambiente lo tiña. */
    if (m->unlit) { sh.lit = 0; sh.ambient = 0xFFFFFFFFu; }
    if (c->fog) {
        for (int k = 0; k < 4; k++)
            sh.fog_z[k] = S.view[2] * S.world[k * 3] + S.view[5] * S.world[k * 3 + 1] +
                          S.view[8] * S.world[k * 3 + 2] + (k == 3 ? S.view[11] : 0.0f);
        sh.fog_end = f24(S.cmd[C_FOGEND]);
        sh.fog_scale = f24(S.cmd[C_FOGSCALE]);
    }
#ifdef PES6_HAVE_GL
    if (G.on && !p6vk_stream()) sh.screen = 0;
#endif
    if (!sh.screen) vshared_matrix(&sh);
#ifdef PES6_HAVE_GL
    /* Una malla rigida P6M no tiene huesos: no debe tomar el camino de huesos de la GPU (se
     * colapsaria a un punto). Un cuerpo P6M con pesos lo vuelve a pedir por tramo mas abajo. */
    const int xf_saved = g_xf_prim, xf_bone_saved = g_xf_bone;
    g_xf_prim = 0;
#endif

    const float mscale = m->scale != 0.0f ? m->scale : g_mesh_scale;
    const float rx = g_mesh_rot[0] * 3.14159265f / 180.0f, ry = g_mesh_rot[1] * 3.14159265f / 180.0f,
                rz = g_mesh_rot[2] * 3.14159265f / 180.0f;
    const float cx = cosf(rx), sx_ = sinf(rx), cy = cosf(ry), sy_ = sinf(ry), cz = cosf(rz), sz = sinf(rz);

    vformat f;
    memset(&f, 0, sizeof f);
    f.size = 32; f.morph = 1;
    f.pos = 3; f.pos_off = 0;
    f.tc = 3;  f.tc_off = 12;
    f.nrm = 3; f.nrm_off = 20;
    if (m->col) { f.col = 7; f.col_off = 32; f.size = 36; }
    const int skinned = m->wt && m->batch && m->nbatch;
    float bones_saved[8 * 12];
    if (skinned) {
        f.size = 40;
        f.wt = 1; f.wt_off = 32; f.nweights = 8;
        memcpy(bones_saved, S.bone, sizeof bones_saved);
    }

    const uint32_t cull = S.cmd[C_CULLENABLE];
    S.cmd[C_CULLENABLE] = 0;                       /* a foreign mesh has its own winding */
    /* Cada vértice se transforma una vez por llamada: en una malla cerrada lo comparten varios
     * triángulos (los cuerpos de PS2, unas tres esquinas por vértice). */
    static svert cache[MAX_VERTS];
    static uint32_t stamp[MAX_VERTS], gen;
    if (++gen == 0) { memset(stamp, 0, sizeof stamp); gen = 1; }
    for (uint32_t tramo = 0; tramo < (skinned ? m->nbatch : 1u); tramo++) {
    if (skinned) {
        const pes6_ge_batch *b = &m->batch[tramo];
        first = b->first; last = b->first + b->count;
        memcpy(S.bone, b->bone, sizeof bones_saved);
#ifdef PES6_HAVE_GL
        g_xf_prim = 0;
        g_xf_bone = -1;
        if (p6vk_geometry_ok(c)) p6vk_geometry_begin(&sh, f.col >= 4, 2);
        else if (G.on && !p6vk_stream() && !c->clear && xf_wanted() >= 2) {
            pvw_matrix(g_xf_m);
            const int bi = xf_block_new(&sh, 0, 2);
            if (bi >= 0) { g_xf_prim = 2; g_xf_bone = bi; }
        }
#endif
    }
    uint32_t done = first;
#if defined(PES6_HAVE_GL) && defined(PES6_USE_VK)
    /* Malla fija: los vértices del tramo se preparan una vez y se quedan en la GPU.
     * Cuerpos PS2: modo 2 (huesos). P6M estatico (m->uid rigido): modo 1 (solo la matriz de
     * camara en el bloque), sin transformar vertices ni subirlos cada cuadro. */
    uint64_t fixed_key = 0;
    static uint32_t fixed_src[MAX_VERTS];            /* de qué vértice de la malla viene cada esquina */
    int fixed_mode = skinned ? 2 : 0;
    if (!skinned) { g_xf_prim = 0; g_xf_bone = -1; }     /* cada pasada decide su ruta */
    int fixed_try = fixed_mode && m->uid && g_xf_prim == 2 && !p6vk_stream();    /* la malla fija es de ge_vk */
    /* Tela en la GPU: solo en la malla fija (el shader busca el nodo por el indice del vertice). */
    const uint32_t cloth_at = skinned && m->cloth_uid && m->cloth_node ? cloth_vk_offsets(m->cloth_slot) : 0;
    /* Cara con gestos: vértices y los 15 desplazamientos quedan en la GPU (modo 3); la CPU solo
     * manda los pesos, la matriz y las UV del dibujo. PES6_GPU_MORPH=0: como antes, en la CPU. */
    int64_t morph_base = -1;
    if (!skinned && m->morph && m->morph_uid && !m->ad_anim && G.on && !p6vk_stream() && !c->clear &&
        m->nv <= MAX_VERTS && gpu_morph_on() && xf_wanted() >= 2) {
        morph_base = gl_morph_ready(m->morph_uid, m->nv, m->morph);
        if (morph_base >= 0) {
            memset(g_xf_morph, 0, sizeof g_xf_morph);
            for (int t = 0; g_morph_on && t < 15; t++) g_xf_morph[t] = g_morph_w[t];
            for (int a = 0; a < 3; a++) {        /* columna a: la imagen del eje a (mismas cuentas
                                                  * que la ruta de CPU, más abajo) */
                const float q[3] = { a == 0, a == 1, a == 2 };
                const float x = g_mesh_swap ? q[2] : q[0], y = q[1], z = g_mesh_swap ? q[0] : q[2];
                const float y1 = y * cx - z * sx_, z1 = y * sx_ + z * cx;
                const float x2 = x * cy + z1 * sy_, z2 = -x * sy_ + z1 * cy;
                const float x3 = x2 * cz - y1 * sz, y3 = x2 * sz + y1 * cz;
                g_xf_morph[16 + a] = x3 * mscale;
                g_xf_morph[20 + a] = y3 * mscale;
                g_xf_morph[24 + a] = z2 * mscale;
            }
            for (int a = 0; a < 3; a++) g_xf_morph[19 + a * 4] = g_mesh_off[a];
            for (int l = 0; c->textured && l < 2; l++) {
                float *k = g_xf_morph + 28 + l * 4;          /* Au, Av, Bu, Bv */
                const float s_[2] = { sh.su, sh.sv }, o_[2] = { sh.ou, sh.ov }, t_[2] = { sh.tw, sh.th };
                for (int a = 0; a < 2; a++) {
                    float mul = 1.0f, add = 0.0f;            /* fu = p * mul + add */
                    if (m->eye_uv && !m->game_uv) {
                        const float *d = m->eye_dens[l], *r = eye_ref_get(l);
                        mul = m->eye_scale[a];
                        add = m->eye_off[a] * (r && r[a] != 0.0f && d[a] != 0.0f ? d[a] / r[a] : 1.0f);
                    }
                    if (m->game_uv) {                        /* (1 + p/8) * s + o */
                        k[a] = s_[a] * t_[a] / 8.0f;
                        k[2 + a] = (s_[a] + o_[a]) * t_[a];
                    } else if (s_[a] != 0.0f) {
                        k[a] = mul * t_[a];
                        k[2 + a] = add * t_[a];
                    } else {
                        k[2 + a] = o_[a] * t_[a];
                    }
                }
            }
            pvw_matrix(g_xf_m);
            fixed_mode = 3;
            fixed_try = 1;
        }
    }
    if (morph_base < 0 && !skinned && m->uid && !m->ad_anim) {
        p6m_opt_log();
        fixed_try = 1;
        if (!p6m_fixed_on()) { fixed_try = 0; if (g_p6m_scene_active) g_p6m.fallback_flag++; }
        else if (!G.on || p6vk_stream() || xf_wanted() < 1) { fixed_try = 0; if (g_p6m_scene_active) g_p6m.fallback_xf++; }
        else if (sh.lit || c->fog || m->morph || m->eye_uv || m->wt || m->scale != 1.0f || m->game_uv) {
            fixed_try = 0; if (g_p6m_scene_active) g_p6m.fallback_other++;
        } else {
            fixed_mode = 1;
            pvw_matrix(g_xf_m);                 /* la camara de la escena va en el bloque (modo 1) */
        }
    }
    if (fixed_try) {
        const uint32_t n3 = (last - first) * 3;
        const uint64_t id = fixed_mode == 3 ? m->morph_uid : m->uid;
        const uint32_t what[] = { (uint32_t)id, (uint32_t)(id >> 32),
                                  fixed_mode == 3 ? first : tramo, sh.ambient,
                                  (uint32_t)sh.lit | ((uint32_t)fixed_mode << 8),
                                  fixed_mode == 3 ? last : 0u,
                                  (uint32_t)m->cloth_uid, (uint32_t)(m->cloth_uid >> 32) };
        /* en modo 3 el vértice guarda las UV crudas y las del dibujo van en el bloque */
        const float how[] = { sh.su, sh.sv, sh.ou, sh.ov, sh.tw, sh.th };
        uint64_t key = 1469598103934665603ull;
        for (size_t q = 0; q < sizeof what / 4; q++) key = (key ^ what[q]) * 1099511628211ull;
        for (size_t q = 0; fixed_mode != 3 && q < sizeof how / 4; q++) {
            uint32_t bits_of;
            memcpy(&bits_of, &how[q], 4);
            key = (key ^ bits_of) * 1099511628211ull;
        }
        const gl_fixed *e = gl_fixed_find(key);
        const int ready = n3 <= MAX_VERTS && gl_fixed_ready(e ? 0 : n3);
        if (ready) {
            /* un vaciado al hacer sitio olvida el bloque: se vuelve a hacer */
            g_xf_cloth = (float)cloth_at;
            const int bi = xf_block_new(&sh, 0, fixed_mode);
            g_xf_cloth = 0.0f;
            e = gl_fixed_find(key);
            if (bi >= 0) {
                g_xf_prim = fixed_mode;
                g_xf_bone = bi;
                if (e) {
                    g_fixed_hits++;
                    if (g_p6m_scene_active && fixed_mode == 1) g_p6m.fixed_hits++;
                    gl_draw_fixed(c, e);
                    continue;
                }
                fixed_key = key;
            } else {
                g_xf_prim = 0;
                if (g_p6m_scene_active && fixed_mode == 1) g_p6m.fallback_mem++;
            }
        } else {
            if (g_p6m_scene_active && fixed_mode == 1) g_p6m.fallback_mem++;
        }
    }
#endif
#ifdef PES6_HAVE_GL
    /* P6VK: las mallas rigidas (estadio, piezas de cabeza) tambien las mueve la GPU. */
    if (!skinned && p6vk_geometry_ok(c)) p6vk_geometry_begin(&sh, f.col >= 4, 1);
#endif
    while (done < last) {
        uint32_t n = 0;
        for (; done < last && n + 3 <= MAX_VERTS; done++) {
            const uint32_t *t = m->idx + (size_t)done * 3;
            for (int k = 0; k < 3; k++, n++) {
                uint32_t i = t[k];
                if (i >= m->nv) i = 0;
#if defined(PES6_HAVE_GL) && defined(PES6_USE_VK)
                if (fixed_key) fixed_src[n] = i < MAX_VERTS ? i : 0xFFFFFFFFu;
#endif
                if (i < MAX_VERTS && stamp[i] == gen) { g_verts[n] = cache[i]; continue; }
                const float *p = m->v + (size_t)i * 8;
                if (skinned) {                   /* espacio del modelo: sin giros ni escala de mods */
                    float vb[10];
                    memcpy(vb, p, 8 * sizeof(float));
                    if (m->own_uv) {             /* se anulan la escala y el desplazamiento del juego */
                        vb[3] = sh.su != 0.0f ? (p[3] - sh.ou) / sh.su : p[3];
                        vb[4] = sh.sv != 0.0f ? (p[4] - sh.ov) / sh.sv : p[4];
                    } else {
                        vb[3] = 1.0f + p[3] / 8.0f;
                        vb[4] = 1.0f + p[4] / 8.0f;
                    }
                    memcpy(vb + 8, m->wt + (size_t)i * 8, 8);
                    vertex_transform(&f, (const uint8_t *)vb, &sh, c->textured, &g_verts[n]);
                    if (i < MAX_VERTS) { cache[i] = g_verts[n]; stamp[i] = gen; }
                    continue;
                }
#if defined(PES6_HAVE_GL) && defined(PES6_USE_VK)
                if (fixed_key && fixed_mode == 3) {  /* crudo: gestos, giro y UV en el shader */
                    float vb[9];
                    memcpy(vb, p, 8 * sizeof(float));
                    if (m->col) memcpy(vb + 8, &m->col[i], 4);
                    vshared raw = sh;
                    raw.su = raw.sv = raw.tw = raw.th = 1.0f;
                    raw.ou = raw.ov = 0.0f;
                    vertex_transform(&f, (const uint8_t *)vb, &raw, c->textured, &g_verts[n]);
                    if (i < MAX_VERTS) { cache[i] = g_verts[n]; stamp[i] = gen; }
                    continue;
                }
#endif
                float q[3] = { p[0], p[1], p[2] };
                for (int t = 0; m->morph && g_morph_on && t < 15; t++) {
                    if (g_morph_w[t] == 0.0f) continue;
                    const float *d = m->morph + ((size_t)t * m->nv + i) * 3;
                    for (int a = 0; a < 3; a++) q[a] += g_morph_w[t] * d[a];
                }
                const float x = g_mesh_swap ? q[2] : q[0], y = q[1], z = g_mesh_swap ? q[0] : q[2];
                const float y1 = y * cx - z * sx_, z1 = y * sx_ + z * cx;
                const float x2 = x * cy + z1 * sy_, z2 = -x * sy_ + z1 * cy;
                const float x3 = x2 * cz - y1 * sz, y3 = x2 * sz + y1 * cz;
                float buf[9];
                buf[0] = x3 * mscale + g_mesh_off[0];
                buf[1] = y3 * mscale + g_mesh_off[1];
                buf[2] = z2 * mscale + g_mesh_off[2];
                /* en las piezas del juego las UV van crudas como las suyas (1 + u/8), para que les
                 * aplique su escala y su desplazamiento (la mirada); en el atlas se anulan */
                float fu = p[3], fv = p[4];
                if (m->eye_uv && !m->game_uv) {   /* la mirada, en UV finales del juego */
                    /* la matriz es la de los ojos del juego: mismo recorrido del iris que en ellos */
                    const int l = p[2] > 0;
                    const float *d = m->eye_dens[l], *r = eye_ref_get(l);
                    fu = m->eye_scale[0] * fu + m->eye_off[0] * (r && r[0] != 0.0f && d[0] != 0.0f ? d[0] / r[0] : 1.0f);
                    fv = m->eye_scale[1] * fv + m->eye_off[1] * (r && r[1] != 0.0f && d[1] != 0.0f ? d[1] / r[1] : 1.0f);
                }
                float uv_u = m->game_uv ? 1.0f + p[3] / 8.0f : sh.su != 0.0f ? (fu - sh.ou) / sh.su : fu;
                float uv_v = m->game_uv ? 1.0f + p[4] / 8.0f : sh.sv != 0.0f ? (fv - sh.ov) / sh.sv : fv;
                buf[3] = uv_u; buf[4] = uv_v;
                buf[5] = p[5]; buf[6] = p[6]; buf[7] = p[7];
                if (m->ad_anim) { buf[3] = p[3]; buf[4] = p[4]; }
                if (m->col) memcpy((uint8_t *)buf + 32, &m->col[i], 4);
                vertex_transform(&f, (const uint8_t *)buf, &sh, c->textured, &g_verts[n]);
                if (i < MAX_VERTS) { cache[i] = g_verts[n]; stamp[i] = gen; }
            }
        }
#if defined(PES6_HAVE_GL) && defined(PES6_USE_VK)
        const gl_fixed *kept = fixed_key ? gl_fixed_add(fixed_key, n, fixed_src, fixed_mode == 3 ? morph_base : -1,
                                                   cloth_at ? m->cloth_node : NULL) : NULL;
        if (kept) {
            g_fixed_new++;
            if (!skinned && g_p6m_scene_active && fixed_key) g_p6m.fixed_new++;
            gl_draw_fixed(c, kept);
        } else {
            if (!skinned && g_p6m_scene_active && fixed_key) g_p6m.fallback_mem++;
            if (fixed_key && cloth_at) g_xf_bone = xf_block_new(&sh, 0, 2);   /* sin tela: no hay indice */
            ge_emit(c, 3, n);
        }
#else
        ge_emit(c, 3, n);
#endif
    }
    }                                               /* tramos */
    if (skinned) memcpy(S.bone, bones_saved, sizeof bones_saved);
    S.cmd[C_CULLENABLE] = cull;
    memcpy(S.world, world, sizeof world);
#ifdef PES6_HAVE_GL
    g_xf_prim = xf_saved;
    g_xf_bone = xf_bone_saved;
#endif
    if (m->hair) mesh_draw(m->hair, base);                   /* piezas encadenadas (pelo, ojos, inner...) */
}

/* ---- the overlay (weather.c): see pes6_ge_set_overlay ------------------- */

/* La vista principal de la camara, capturada en el hilo del juego cuando camera_apply llama a
 * camera_set_view (retorno 0x08839240). La copia de 0x089D66D0 no se puede leer desde el hilo GE:
 * el juego la cambia en los pases de capas 2D/renders temporales y la escena P6M salia con otra
 * camara (detras del estadio). */
extern void (*psp_hook_camera_set_view)(void);
void psp_orig_camera_set_view(void);
extern void pes6_render_bridge_capture_active_view(const float view[16]) __attribute__((weak));
static float g_main_view[16];
static int g_main_view_ok;
enum { VIEW_RING = 64 };
static struct { float m[16]; } g_view_ring[VIEW_RING];
static uint32_t g_view_ring_n;
static void view_capture_job(uint64_t a, uint64_t b) {
    (void)b;
    if (pes6_render_bridge_capture_active_view)
        pes6_render_bridge_capture_active_view(g_view_ring[a % VIEW_RING].m);
}
static void camera_set_view_hook(void) {
    if (psp_cpu.r[31] == 0x08839240u) {
        const uint32_t a0 = psp_cpu.r[4];
        if (a0 >= 0x08000000u && a0 < 0x0A000000u) {
            float m[16];
            int ok = 1;
            for (int i = 0; i < 16; i++) {
                const uint32_t w = psp_read32(a0 + 4u * (uint32_t)i);
                memcpy(&m[i], &w, 4);
                if (!isfinite(m[i]) || fabsf(m[i]) > 1e6f) ok = 0;
            }
            if (ok) {
                memcpy(g_main_view, m, sizeof m); g_main_view_ok = 1; pes6_p6mbody_set_view(m);
                if (pes6_render_bridge_capture_active_view) {
                    const uint32_t slot = g_view_ring_n++ % VIEW_RING;
                    memcpy(g_view_ring[slot].m, m, sizeof m);
                    pes6_ge_post(view_capture_job, slot, 0);
                }
            }
        }
    }
    psp_orig_camera_set_view();
}
static int main_camera_view(float out[12]) {
    if (!g_main_view_ok) return 0;
    static const int pick[12] = { 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14 };
    float sum = 0.0f;
    for (int i = 0; i < 12; i++) {
        const float v = g_main_view[pick[i]];
        if (!isfinite(v) || fabsf(v) > 1e6f) return 0;
        out[i] = v;
        sum += fabsf(v);
    }
    return sum > 0.5f;
}

#define OVERLAY_MAX 8192
static pes6_ge_overlay_fn g_overlay;
static pes6_ge_scene_fn g_scene_mesh;
static int g_scene_world_on;
void pes6_ge_set_scene(pes6_ge_scene_fn fn) { g_scene_mesh = fn; }
/* Textured overlay batches are drawn on the spot while the overlay callback runs: the
 * callback owns the vertex array and may reuse it for the next batch. */
static void overlay_tex_pts_draw(const uint32_t *src_cmd, const float *src_proj, const float camera[12],
                                 const uint32_t *px, int w, int h, const pes6_ge_tpt *pts, int count);
static int g_ov_call;
static const uint32_t *g_ov_call_cmd;
static const float *g_ov_call_proj;
static float g_ov_call_cam[12];
void pes6_ge_overlay_tex(const uint32_t *px, int w, int h, const pes6_ge_tpt *pts, int count) {
    if (!g_ov_call || !px || !pts || count < 3 || w <= 0 || h <= 0) return;
    rec_overlay_tex(px, w, h, pts, count);
    if (pes6_render_bridge_capture_overlay_tex_active)
        pes6_render_bridge_capture_overlay_tex_active(px, w, h, pts, count);
    overlay_tex_pts_draw(g_ov_call_cmd, g_ov_call_proj, g_ov_call_cam, px, w, h, pts, count);
}
#define OVERLAY_CAMS 8
static struct {
    int n, cam;                        /* matrices seen this frame; the one picked */
    struct { float world[12], view[12]; uint32_t verts; } m[OVERLAY_CAMS];
    uint32_t cmd[256];
    float proj[16];
} g_ov;
/* Estado 3D minimo de la ventana actual (primer/cada primitivo en perspectiva, aunque sea con
 * huesos): con el estadio PSP vacio (9583 minimo) pueden no existir primitivos estaticos que
 * alimenten g_ov, y la escena P6M se dibuja igualmente con la vista de la camara del juego. */
static struct {
    int valid, drawn;
    uint32_t cmd[256];
    float proj[16];
} g_fb;
static int g_scene_drawn;            /* escena P6M dibujada en el cuadro actual */

void pes6_ge_set_overlay(pes6_ge_overlay_fn fn) { g_overlay = fn; }

/* The camera of the scene being drawn. Animated models come already in view space (identity
 * matrices: the bones carry the camera), so it is the matrix of the static geometry: the one
 * that draws the most vertices in the frame (objects with a placement of their own draw few). */
static void overlay_mark(uint32_t verts) {
    int i = 0;
    while (i < g_ov.n && (memcmp(g_ov.m[i].world, S.world, sizeof g_ov.m[i].world) ||
                          memcmp(g_ov.m[i].view, S.view, sizeof g_ov.m[i].view))) i++;
    if (i == g_ov.n) {
        if (i == OVERLAY_CAMS) return;
        if (!i) { memcpy(g_ov.cmd, S.cmd, sizeof g_ov.cmd); memcpy(g_ov.proj, S.proj, sizeof g_ov.proj); }
        memcpy(g_ov.m[i].world, S.world, sizeof g_ov.m[i].world);
        memcpy(g_ov.m[i].view, S.view, sizeof g_ov.m[i].view);
        g_ov.m[i].verts = 0;
        g_ov.n++;
    }
    g_ov.m[i].verts += verts;
}

/* view * world (both 4x3, columns first) */
static int overlay_best(void) {
    int best = 0;
    for (int i = 1; i < g_ov.n; i++)
        if (g_ov.m[i].verts > g_ov.m[best].verts) best = i;
    return best;
}
static void overlay_camera_idx(int best, float out[12]) {
    const float *W = g_ov.m[best].world, *V = g_ov.m[best].view;
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 3; r++)
            out[c * 3 + r] = V[r] * W[c * 3] + V[r + 3] * W[c * 3 + 1] + V[r + 6] * W[c * 3 + 2] +
                             (c == 3 ? V[r + 9] : 0.0f);
}

/* La vista que trae la propia lista de la GE (C_VIEWD) es la del cuadro que se esta dibujando:
 * leer 0x089D66D0 desde el hilo GE se adelantaba al hilo del juego, que lo reescribe en otros
 * pases de la lista, y el estadio P6M salia detras del estadio o cambiaba de sitio. */
static int view_ok(const float m[12]) {
    if (!m) return 0;
    float sum = 0.0f;
    for (int i = 0; i < 12; i++) {
        if (!isfinite(m[i]) || fabsf(m[i]) > 1e6f) return 0;
        sum += fabsf(m[i]);
    }
    return sum > 0.5f;
}

/* Dibuja las mallas P6PAK del estadio nativo con la camara de la escena. */
static void scene_mesh_draw(const uint32_t *src_cmd, const float *src_proj, int best, const float camera[12]) {
    if (!g_scene_mesh) return;
    if (p6vk3d_owns()) { g_scene_world_on = 1; return; }
    int count = 0;
    const pes6_ge_mesh *list = hook_scene(camera, &count);
    if (!list || count <= 0) { g_scene_world_on = 0; return; }
    (void)best;
    g_scene_world_on = 1;
    static uint32_t cmd[256];
    float world[12], view[12], proj[16];
    memcpy(cmd, S.cmd, sizeof cmd);
    memcpy(world, S.world, sizeof world);
    memcpy(view, S.view, sizeof view);
    memcpy(proj, S.proj, sizeof proj);

    memcpy(S.cmd, src_cmd, 256 * sizeof(uint32_t));
    memcpy(S.view, camera, sizeof S.view);
    memcpy(S.proj, src_proj, sizeof g_ov.proj);
    memset(S.world, 0, sizeof S.world);
    /* El P6M PS2 esta girado 180 grados respecto al mundo de la PSP (el techo y el
     * marcador salian en el lado contrario): rotacion de 180 sobre Y (x->-x, z->-z). */
    S.world[0] = -1.0f;
    S.world[4] = 1.0f;
    S.world[8] = -1.0f;
    S.cmd[C_CULLENABLE] = 0;
    S.cmd[C_LIGHTING] = 0;                     /* color horneado en P6M2 */
    S.cmd[C_MATAMBIENT] = 0xFFFFFFu;
    S.cmd[C_MATALPHA] = 0xFFu;
    S.cmd[C_TEXSCALEU] = S.cmd[C_TEXSCALEV] = 0x3F8000u;   /* UV de P6M2 directas */
    S.cmd[C_TEXOFFSETU] = S.cmd[C_TEXOFFSETV] = 0;
    /* No heredar el TEXFUNC del primer primitivo capturado en g_ov.cmd: con el estadio PSP
     * vacio (9583 minimo) puede ser de otra capa (p. ej. blend con env) y deja el cesped
     * plano/amarillento y las lineas y sombras transparentes. P6M usa modulate + alfa textura. */
    S.cmd[C_TEXFUNC] = 0x100u;
    S.cmd[C_DITHERENABLE] = 0;
    S.cmd[C_MASKRGB] = 0;
    S.cmd[C_MASKALPHA] = 0;

    draw_ctx c;
    if (draw_setup(&c)) {
        c.clear = 0; c.textured = 1; c.tex_alpha = 1; c.tex_func = 0; c.env = 0; c.atest = 0;
        c.blend = 0; c.fog = 0; c.gouraud = 1; c.dither = 0; c.write_mask = 0;
        c.nmip = 0; c.min_linear = 0; c.linear = 0;
        c.ztest = 1; c.zwrite = 1; c.ztest_func = 7;   /* GEQUAL: mayor profundidad = mas cerca */
        struct timespec ct0, ct1;
        clock_gettime(CLOCK_MONOTONIC, &ct0);
        g_p6m_scene_active = 1;
        uint64_t drawn = 0;
        for (int i = 0; i < count; i++) {
            if (list[i].hidden) continue;   /* ranura/subnodo oculto por la logica PSP del estadio */
            /* El cielo P6M (textura 0x2718) es una sala alrededor del campo en el modelo
             * PS2: se dibuja primero como fondo, sin escribir ni probar profundidad, para
             * que gradas/jugadores/redes lo tapen y no oculte la estructura exterior. */
            if (list[i].sky) { c.ztest = 0; c.zwrite = 0; }
            else { c.ztest = 1; c.zwrite = 1; c.ztest_func = 7; }
            mesh_draw(&list[i], &c);
            g_p6m.tris += list[i].nt;
            drawn++;
        }
        g_p6m_scene_active = 0;
        clock_gettime(CLOCK_MONOTONIC, &ct1);
        g_p6m.scenes++;
        g_p6m.meshes += drawn;
        g_p6m.cpu_ns += (uint64_t)((ct1.tv_sec - ct0.tv_sec) * 1000000000ll + (ct1.tv_nsec - ct0.tv_nsec));
    }
    memcpy(S.cmd, cmd, sizeof cmd);
    memcpy(S.world, world, sizeof world);
    memcpy(S.view, view, sizeof view);
    memcpy(S.proj, proj, sizeof proj);
}

/* Draws world-space triangles from a stage callback (weather) with the scene's
 * camera, depth-tested against the 3D scene, without writing depth, and alpha-blended. */
static void overlay_pts_draw(const uint32_t *src_cmd, const float *src_proj, const float camera[12],
                             const pes6_ge_pt *pts, int count, int use_ztest) {
    if (count < 3 || p6vk3d_owns()) return;
    static uint32_t cmd[256];
    float world[12], view[12], proj[16];
    memcpy(cmd, S.cmd, sizeof cmd);
    memcpy(world, S.world, sizeof world);
    memcpy(view, S.view, sizeof view);
    memcpy(proj, S.proj, sizeof proj);

    memcpy(S.cmd, src_cmd, 256 * sizeof(uint32_t));
    memcpy(S.view, camera, sizeof S.view);
    memcpy(S.proj, src_proj, sizeof g_ov.proj);
    memset(S.world, 0, sizeof S.world);       /* camera is already view * world */
    S.world[0] = S.world[4] = S.world[8] = 1.0f;
    S.cmd[C_CULLENABLE] = 0;

    draw_ctx c;
    if (draw_setup(&c)) {
        c.textured = 0; c.clear = 0; c.atest = 0; c.fog = 0; c.gouraud = 1; c.nmip = 0;
        c.ztest = use_ztest; c.zwrite = 0;
        c.ztest_func = 7;                    /* GEQUAL: the PSP's larger z is the nearer one */
        c.blend = 1; c.blend_eq = 0; c.blend_a = 2; c.blend_b = 3;

        vshared sh;
        memset(&sh, 0, sizeof sh);
        sh.su = sh.sv = 1.0f; sh.tw = sh.th = 1.0f;
        sh.ambient = 0xFFFFFFFFu;
        sh.screen = 1;
#ifdef PES6_HAVE_GL
        if (G.on && !p6vk_stream()) sh.screen = 0;
        const int xf_saved = g_xf_prim;
        g_xf_prim = 0;
#endif
        if (!sh.screen) vshared_matrix(&sh);

        vformat f;
        memset(&f, 0, sizeof f);
        f.size = (int)sizeof(pes6_ge_pt); f.morph = 1;
        f.pos = 3; f.pos_off = 0;
        f.col = 7; f.col_off = 12;

        for (int done = 0; done < count; ) {
            uint32_t n = 0;
            for (; done < count && n < MAX_VERTS - MAX_VERTS % 3; done++, n++)
                vertex_transform(&f, (const uint8_t *)&pts[done], &sh, 0, &g_verts[n]);
            ge_emit(&c, 3, n);
        }
#ifdef PES6_HAVE_GL
        g_xf_prim = xf_saved;
#endif
    }
    memcpy(S.cmd, cmd, sizeof cmd);
    memcpy(S.world, world, sizeof world);
    memcpy(S.view, view, sizeof view);
    memcpy(S.proj, proj, sizeof proj);
}

/* Textured triangles from the overlay callback: same world/camera/depth/blend as
 * overlay_pts_draw, with the caller's RGBA texture (PSMT4/8 already decoded to 0xAABBGGRR). */
static void overlay_tex_pts_draw(const uint32_t *src_cmd, const float *src_proj, const float camera[12],
                                 const uint32_t *px, int w, int h, const pes6_ge_tpt *pts, int count) {
    if (!px || !pts || count < 3 || p6vk3d_owns()) return;
    static uint32_t cmd[256];
    float world[12], view[12], proj[16];
    memcpy(cmd, S.cmd, sizeof cmd);
    memcpy(world, S.world, sizeof world);
    memcpy(view, S.view, sizeof view);
    memcpy(proj, S.proj, sizeof proj);

    memcpy(S.cmd, src_cmd, 256 * sizeof(uint32_t));
    memcpy(S.view, camera, sizeof S.view);
    memcpy(S.proj, src_proj, sizeof g_ov.proj);
    memset(S.world, 0, sizeof S.world);
    S.world[0] = S.world[4] = S.world[8] = 1.0f;
    S.cmd[C_CULLENABLE] = 0;

    draw_ctx c;
    if (draw_setup(&c)) {
        c.clear = 0; c.textured = 1; c.tex_func = 0; c.tex_alpha = 1; c.env = 0;
        c.atest = 0; c.fog = 0; c.gouraud = 1; c.dither = 0; c.nmip = 0;
        c.linear = 1; c.min_linear = 1;
        c.ztest = 1; c.zwrite = 0; c.ztest_func = 7;
        c.blend = 1; c.blend_eq = 0; c.blend_a = 2; c.blend_b = 3;
        c.write_mask = 0;
        texture *t = &c.tex;
        memset(t, 0, sizeof *t);
        t->data = (const uint8_t *)px;
        t->repl = px;
        t->hd = NULL;
        t->w = w; t->h = h; t->bufw = w; t->fmt = 7; t->swizzled = 0;
        t->clamp_u = 1; t->clamp_v = 1;
        t->hashed = 1;
        t->sample = (uint32_t)(uintptr_t)px ^ (uint32_t)(w << 16 | h);
        t->clut_hash = 0; t->name = 0; t->addr = 0;

        vshared sh;
        memset(&sh, 0, sizeof sh);
        sh.su = sh.sv = 1.0f; sh.ou = sh.ov = 0.0f;
        sh.tw = (float)w; sh.th = (float)h;
        sh.ambient = 0xFFFFFFFFu;
        sh.screen = 1;
#ifdef PES6_HAVE_GL
        if (G.on && !p6vk_stream()) sh.screen = 0;
        const int xf_saved = g_xf_prim;
        g_xf_prim = 0;
#endif
        if (!sh.screen) vshared_matrix(&sh);

        vformat f;
        memset(&f, 0, sizeof f);
        f.size = (int)sizeof(pes6_ge_tpt); f.morph = 1;
        f.pos = 3; f.pos_off = 0;
        f.tc = 3; f.tc_off = 12;
        f.col = 7; f.col_off = 20;
        for (int done = 0; done < count; ) {
            uint32_t n = 0;
            for (; done < count && n < MAX_VERTS - MAX_VERTS % 3; done++, n++)
                vertex_transform(&f, (const uint8_t *)&pts[done], &sh, 1, &g_verts[n]);
            ge_emit(&c, 3, n);
        }
#ifdef PES6_HAVE_GL
        g_xf_prim = xf_saved;
#endif
    }
    memcpy(S.cmd, cmd, sizeof cmd);
    memcpy(S.world, world, sizeof world);
    memcpy(S.view, view, sizeof view);
    memcpy(S.proj, proj, sizeof proj);
}

static pes6_ge_pt g_pts[OVERLAY_MAX];

static void overlay_draw(void) {
    float camera[12];
    int best = 0;
    /* La vista principal se captura en el hilo del juego al aplicar la camara, no se lee
     * 0x089D66D0 desde el hilo GE. V*W de g_ov queda como respaldo. */
    if (!main_camera_view(camera)) {
        if (!g_ov.n) { g_ov.n = 0; g_fb.valid = 0; g_fb.drawn = 1; return; }
        best = overlay_best();
        overlay_camera_idx(best, camera);
    }
    const uint32_t *src_cmd;
    const float *src_proj;
    if (g_fb.valid) {
        src_cmd = g_fb.cmd;
        src_proj = g_fb.proj;
    } else if (g_ov.n) {
        src_cmd = g_ov.cmd;
        src_proj = g_ov.proj;
    } else {
        g_ov.n = 0; g_fb.valid = 0; g_fb.drawn = 1;
        return;
    }
    (void)best;
    /* La escena P6M se dibuja al empezar el 3D (draw_prim), antes de los modelos del juego
     * (jugadores, redes, banderines, vallas): aqui solo van sombras dinamicas y clima. */
    g_ov.n = 0;
    g_fb.valid = 0;
    g_fb.drawn = 1;
    g_ov_call_cmd = src_cmd;
    g_ov_call_proj = src_proj;
    memcpy(g_ov_call_cam, camera, sizeof g_ov_call_cam);
    g_ov_call = 1;
    /* Sombras PS2 de jugadores/balon: triangulos negros con alfa sobre el cesped, ya
     * dibujados todos los cuerpos. Es una pasada de overlay aparte que guarda y restaura
     * S.cmd/world/view/proj; no cambia la luz ni el estado GE de los cuerpos. */
    int shn = 0;
    const pes6_ge_pt *shp = pes6_ps2shadows_build(camera, &shn);
    if (shp && shn >= 3) overlay_pts_draw(src_cmd, src_proj, camera, shp, shn, 1);
    const int count = g_overlay ? hook_overlay(camera, g_pts, OVERLAY_MAX) : 0;
    g_ov_call = 0;
    if (count >= 3) {
        if (pes6_render_bridge_capture_overlay_pts_active)
            pes6_render_bridge_capture_overlay_pts_active(g_pts, count);
        overlay_pts_draw(src_cmd, src_proj, camera, g_pts, count, 1);
    }
}

/* PES6_GE_NODRAW=1: lists, signals and vertex addresses as ever, but no triangle set up or drawn -- for
 * long headless runs that only need the match (bot matches). */
static int g_nodraw;

/* Lo que cuestan los cuerpos P6M en este hilo, cada 10 s y por cuadro: reconocerlos y dibujarlos. */
static void body_cost(uint64_t find_ns, uint64_t draw_ns) {
    static uint64_t find, draw, since, frames, prims, last_vblank;
    const uint64_t vb = psp_display_vblanks();
    find += find_ns; draw += draw_ns; prims++;
    if (pes6_ge_target() != since) { since = pes6_ge_target(); frames++; }
    if (vb - last_vblank < 600) return;
    if (frames)
        fprintf(stderr, "[p6mbody] por cuadro: %.1f ms reconociendo %u primitivas, %.1f ms dibujando; "
                "mallas en la GPU %u reutilizadas, %u nuevas\n",
                (double)find / 1e6 / (double)frames, (unsigned)(prims / frames), (double)draw / 1e6 / (double)frames,
                (unsigned)(g_fixed_hits / frames), (unsigned)(g_fixed_new / frames));
    find = draw = frames = prims = 0;
    g_fixed_hits = g_fixed_new = 0;
    last_vblank = vb;
}

static void draw_prim(uint32_t arg);

/* PES6_SLOW_LOG: en qué se va el hilo de dibujo, por clase de primitiva. Cada 10 s: ms por cuadro de
 * media y el reparto del cuadro que más costó (los tirones son picos). */
static void draw_timed(uint32_t arg) {
    static int on = -1;
    if (on < 0) on = getenv("PES6_SLOW_LOG") != NULL;
    if (!on) { draw_prim(arg); return; }
    enum { D2, SKIN, SCENE, PLAIN, KINDS };
    static const char *const NAME[KINDS] = { "2D (marcador, menus)", "jugadores y cabezas",
                                             "escenario", "sin textura" };
    static uint64_t sum[KINDS], cur[KINDS], worst[KINDS], worst_ns, flip, since_flip, last_vblank;
    static uint32_t prims[KINDS];
    const uint32_t vt = S.cmd[C_VTYPE];
    const uint64_t f = psp_display_flips();
    if (f != flip) {
        uint64_t all = 0;
        for (int k = 0; k < KINDS; k++) all += cur[k];
        if (all > worst_ns) { worst_ns = all; memcpy(worst, cur, sizeof worst); }
        memset(cur, 0, sizeof cur);
        flip = f;
    }
    const int kind = (vt >> 23 & 1) ? D2 : (vt >> 9 & 3) ? SKIN : (S.cmd[C_TEXENABLE] & 1) ? SCENE : PLAIN;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    draw_prim(arg);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const uint64_t ns = (uint64_t)((t1.tv_sec - t0.tv_sec) * 1000000000ll + (t1.tv_nsec - t0.tv_nsec));
    sum[kind] += ns; cur[kind] += ns; prims[kind]++;
    const uint64_t vb = psp_display_vblanks();
    if (vb - last_vblank < 600) return;
    const uint64_t n = f - since_flip;
    if (n) {
        fprintf(stderr, "[dibujo] ms por cuadro (media / peor cuadro, primitivas):");
        for (int k = 0; k < KINDS; k++)
            fprintf(stderr, " %s %.1f/%.1f (%u);", NAME[k], (double)sum[k] / 1e6 / (double)n,
                    (double)worst[k] / 1e6, (unsigned)(prims[k] / n));
        fputc('\n', stderr);
    }
    memset(sum, 0, sizeof sum); memset(prims, 0, sizeof prims);
    worst_ns = 0; since_flip = f; last_vblank = vb;
}

extern int pes6_p6vk2d_need_texture(uint64_t key) __attribute__((weak));
extern int pes6_p6vk2d_texture_opaque(uint64_t key) __attribute__((weak));
extern void pes6_p6vk2d_texture(uint64_t key, const uint32_t *abgr, int w, int h) __attribute__((weak));
extern void pes6_p6vk2d_clear(uint32_t fb) __attribute__((weak));
extern int pes6_p6vk2d_hw_blend(void) __attribute__((weak));
extern void pes6_p6vk2d_prim_xf(uint32_t fb, const pes6_p6vk2d_state *st, const render_p2d_xvert *v, uint32_t nv,
                                const uint32_t *idx, uint32_t ni, const float *block) __attribute__((weak));
extern void pes6_p6vk2d_prim(uint32_t fb, const pes6_p6vk2d_state *st, const pes6_p6vk2d_vert *v,
                             uint32_t nv) __attribute__((weak));

/* Identidad de la textura: los bytes del guest (todos los niveles), la paleta y el formato. */
static uint64_t p6vk2d_key(const draw_ctx *c) {
    const texture *t = &c->tex;
    uint64_t h = 1469598103934665603ull;
#define H64(x) (h = (h ^ (uint64_t)(x)) * 1099511628211ull)
    H64(t->w); H64(t->h); H64(t->fmt); H64(t->swizzled); H64(c->nmip);
    static const int BPP[8] = { 16, 16, 16, 32, 4, 8, 16, 32 };
    if (!t->repl && t->fmt > 7) return 0;        /* DXT: el GE tampoco lo decodifica */
    for (int l = 0; l <= c->nmip; l++) {
        const texture m = mip_level(c, l);
        H64(m.w); H64(m.h); H64(m.bufw);
        if (m.repl) { for (int i = 0; i < m.w * m.h; i++) H64(m.repl[i]); continue; }
        const uint32_t row = (((uint32_t)m.bufw * BPP[m.fmt] / 8u) + 15u) & ~15u;
        const uint32_t n = row * (((uint32_t)m.h + 7u) & ~7u);
        for (uint32_t i = 0; i + 8 <= n; i += 8) { uint64_t v; memcpy(&v, m.data + i, 8); H64(v); }
    }
    if (!t->repl && t->fmt >= 4) for (int i = 0; i < (t->fmt == 4 ? 16 : 256); i++) H64(clut_lookup(t, (uint32_t)i));
#undef H64
    return h | 1;
}

/* Triangulos de la primitiva en curso, ya recortados y descartados por las reglas del GE. */
static pes6_p6vk2d_vert *g_p6v;
static uint32_t g_p6n, g_p6cap;

static pes6_p6vk2d_vert *p6vk_more(uint32_t n) {
    if (g_p6n + n > g_p6cap) {
        const uint32_t cap = g_p6cap ? g_p6cap * 2 + n : 4096;
        pes6_p6vk2d_vert *v = (pes6_p6vk2d_vert *)realloc(g_p6v, (size_t)cap * sizeof *v);
        if (!v) return NULL;
        g_p6v = v; g_p6cap = cap;
    }
    pes6_p6vk2d_vert *o = g_p6v + g_p6n;
    g_p6n += n;
    return o;
}

static void p6vk_tri(const draw_ctx *c, const svert *const t[3], uint32_t flat) {
    pes6_p6vk2d_vert *o = p6vk_more(3);
    if (!o) return;
    for (int i = 0; i < 3; i++)
        o[i] = (pes6_p6vk2d_vert){ .x = t[i]->x, .y = t[i]->y, .z = t[i]->z, .iw = t[i]->iw,
                                   .u = t[i]->u, .v = t[i]->v, .fog = c->fog ? t[i]->fog : 1.0f,
                                   .col = c->gouraud ? t[i]->col : flat };
}

/* Sprite: color, profundidad y niebla del segundo vertice; sin perspectiva. */
static void p6vk_sprite(const svert *b, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1) {
    pes6_p6vk2d_vert *o = p6vk_more(6);
    if (!o) return;
    const float X[6] = { x0, x1, x0, x1, x1, x0 }, Y[6] = { y0, y0, y1, y0, y1, y1 };
    const float U[6] = { u0, u1, u0, u1, u1, u0 }, V[6] = { v0, v0, v1, v0, v1, v1 };
    const float z = b->z < 0 ? 0 : b->z > 65535.0f ? 65535.0f : (float)(int)b->z;
    for (int i = 0; i < 6; i++)
        o[i] = (pes6_p6vk2d_vert){ .x = X[i], .y = Y[i], .z = z, .iw = 1.0f, .u = U[i], .v = V[i],
                                   .fog = b->fog, .col = b->col };
}

#ifdef PES6_HAVE_GL
/* Geometria para la GPU (docs/92): con PES6_P6VK_GPUGEO=0, o si el estado lee el destino, la CPU
 * transforma como siempre. Solo en partido, donde la mezcla la hace la GPU. */
static int p6vk_geometry_ok(const draw_ctx *c) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("PES6_P6VK_GPUGEO"); on = !(e && *e == '0'); }
    if (!on || !pes6_p6vk2d_prim_xf || !pes6_p6vk2d_hw_blend || !pes6_p6vk3d_match) return 0;
    if (!p6vk_stream() || !pes6_p6vk3d_match() || c->clear || !c->gouraud || c->write_mask) return 0;
    if (!c->blend) return 1;
    return pes6_p6vk2d_hw_blend() && c->blend_eq == 0 && c->blend_a == 2 && c->blend_b == 3;
}

/* El bloque del dibujo que leera p2d_xf.vert. Devuelve 1 y deja g_xf_prim puesto. */
static int p6vk_geometry_begin(const vshared *sh, int has_col, int mode) {
    pvw_matrix(g_xf_m);
    g_xf_nblocks = 0; g_xf_last1 = -1;               /* P6VK copia cada bloque: basta uno */
    if (g_xf_maxblocks) memset(g_xf_blocks, 0, XF_BLOCK_FLOATS * sizeof(float));
    const int bi = xf_block_new(sh, has_col, mode);
    if (bi < 0) return 0;
    g_xf_prim = mode; g_xf_bone = bi;
    return 1;
}

/* Los vertices de g_verts (espacio del modelo) como lista de triangulos indexada. */
static void p6vk_geometry(const draw_ctx *c, const pes6_p6vk2d_state *st, uint32_t type, uint32_t n) {
    static render_p2d_xvert *xv;
    static uint32_t *ix;
    if (!xv) xv = (render_p2d_xvert *)malloc(sizeof *xv * MAX_VERTS);
    if (!ix) ix = (uint32_t *)malloc(sizeof *ix * MAX_VERTS * 3);
    if (!xv || !ix || n < 3 || g_xf_bone < 0) return;
    for (uint32_t i = 0; i < n; i++) {
        const svert *s = &g_verts[i];
        render_p2d_xvert *o = &xv[i];
        o->pos[0] = s->cx; o->pos[1] = s->cy; o->pos[2] = s->cz;
        o->uv[0] = s->u; o->uv[1] = s->v; o->col = s->col;
        if (g_xf_prim == 2) memcpy(o->wt, s->wt, 8); else memset(o->wt, 0, 8);
        memcpy(o->nrm, s->nrm, sizeof o->nrm);
    }
    uint32_t ni = 0;
    if (type == 3)
        for (uint32_t i = 0; i < n - n % 3u; i++) ix[ni++] = i;
    else
        for (uint32_t i = 0; i + 2 < n; i++) {
            ix[ni++] = type == 5 ? 0 : i; ix[ni++] = i + 1; ix[ni++] = i + 2;
        }
    float block[P2D_XF_FLOATS] = { 0 };
    memcpy(block, g_xf_blocks + (size_t)g_xf_bone * XF_BLOCK_FLOATS, XF_BLOCK_FLOATS * sizeof(float));
    block[256] = vp_xscale();
    block[257] = f24(S.cmd[C_VPXCENTER]) - (float)(S.cmd[C_OFFSETX] & 0xFFFF) / 16.0f - 240.0f;
    block[258] = f24(S.cmd[C_VPYSCALE]);
    block[259] = f24(S.cmd[C_VPYCENTER]) - (float)(S.cmd[C_OFFSETY] & 0xFFFF) / 16.0f;
    block[260] = f24(S.cmd[C_VPZSCALE]) / 65535.0f;
    block[261] = f24(S.cmd[C_VPZCENTER]) / 65535.0f;
    (void)c;
    pes6_p6vk2d_prim_xf(vram_addr(S.cmd[C_FBP]) & 0x1FFFFF, st, xv, n, ix, ni, block);
}
#endif

/* Una primitiva para P6VK, con los vertices ya en g_verts. */
static void p6vk2d_capture(const draw_ctx *c, uint32_t type, uint32_t n) {
    if (type < 3) return;                        /* lineas y puntos: el GE tampoco los dibuja */
    pes6_p6vk2d_state st;
    memset(&st, 0, sizeof st);
    st.sx0 = c->sx0; st.sy0 = c->sy0; st.sx1 = c->sx1; st.sy1 = c->sy1;
    st.zfunc = 1;
    st.through = (int)((S.cmd[C_VTYPE] >> 23) & 1);
    const int stream = p6vk_stream();
    render_p2d_state *g = &st.gs;
    g->fmt = (uint32_t)c->fb_fmt;
    if (c->clear) {                              /* borrado: color y/o alfa y/o profundidad */
        g->write_mask = (c->clear_color ? 0u : 0x00FFFFFFu) | (c->clear_alpha ? 0u : 0xFF000000u);
        st.zwrite = c->clear_depth;
    } else {
        if (c->ztest && c->ztest_func != 1) {
            st.zfunc = c->ztest_func;
            if (!stream) {
                /* Modo assets: el Z-buffer es el de la escena del puente, sin la escala del GE: el
                 * HUD usa GEQUAL con z = 65534 (delante de todo). Otra cosa no se puede comparar. */
                for (uint32_t i = 0; i < n; i++)
                    if (g_verts[i].z < 65534.0f) {
                        static int told;
                        if (!told++) fprintf(stderr, "[p6vk2d] 2D de partido con profundidad %d z %.0f: sin dibujar\n",
                                             c->ztest_func, g_verts[i].z);
                        return;
                    }
                st.zfunc = 1;
            }
        }
        st.zwrite = stream && c->ztest && c->zwrite;
        g->textured = (uint32_t)c->textured;
        g->tex_func = (uint32_t)c->tex_func; g->tex_alpha = (uint32_t)c->tex_alpha; g->env = c->env & 0xFFFFFFu;
        g->atest = (uint32_t)c->atest; g->atest_func = (uint32_t)c->atest_func;
        g->atest_ref = (uint32_t)c->atest_ref; g->atest_mask = (uint32_t)c->atest_mask;
        g->blend = (uint32_t)c->blend; g->blend_a = (uint32_t)c->blend_a; g->blend_b = (uint32_t)c->blend_b;
        g->blend_eq = (uint32_t)c->blend_eq; g->fix_a = c->fix_a & 0xFFFFFFu; g->fix_b = c->fix_b & 0xFFFFFFu;
        g->write_mask = c->write_mask;
        if (c->dither)
            for (int y = 0; y < 4; y++) g->dmx[y] = (S.cmd[C_DITHER0 + y] & 0xFFFFu) | 0x10000u;
        if (c->fog) { g->tp[1] |= P2D_FOG; g->tp[3] = c->fog_col; }
    }
    if (g->textured) {
        draw_ctx tc = *c;                        /* niveles de mipmap que cuadran con la cadena */
        for (int l = 1; l <= tc.nmip; l++) {
            const int w = tc.tex.w >> l, h = tc.tex.h >> l;
            if (tc.mip[l - 1].w != (w ? w : 1) || tc.mip[l - 1].h != (h ? h : 1)) {
                static int told;
                if (!told++) fprintf(stderr, "[p6vk2d] mipmap %d de %dx%d con tamano distinto\n", l, tc.tex.w, tc.tex.h);
                tc.nmip = l - 1;
            }
        }
        st.tex_key = p6vk2d_key(&tc);
        if (!st.tex_key) { static int told; if (!told++) fprintf(stderr, "[p6vk2d] formato %d: el GE tampoco lo decodifica\n", c->tex.fmt); return; }
        g->tp[0] = (uint32_t)c->tex.w | (uint32_t)c->tex.h << 16;
        g->tp[1] |= (c->linear ? P2D_LINEAR : 0) | (c->min_linear ? P2D_MIN_LINEAR : 0) |
                    (c->tex.clamp_u ? P2D_CLAMP_U : 0) | (c->tex.clamp_v ? P2D_CLAMP_V : 0) |
                    (tc.nmip && c->mip_linear ? P2D_MIP_LINEAR : 0) | (tc.nmip && c->lod_mode == 1 ? P2D_LOD_FIXED : 0);
        g->tp[2] = (uint32_t)tc.nmip | ((uint32_t)(int)lroundf(c->lod_bias * 16.0f) & 0xFFu) << 8;
        if (pes6_p6vk2d_need_texture(st.tex_key)) {
            int rows = 0;                        /* niveles apilados de arriba abajo */
            for (int l = 0; l <= tc.nmip; l++) rows += mip_level(&tc, l).h;
            uint32_t *px = (uint32_t *)calloc((size_t)c->tex.w * (size_t)rows, 4u);
            if (!px) return;
            for (int l = 0, at = 0; l <= tc.nmip; l++) {
                const texture m = mip_level(&tc, l);
                for (int y = 0; y < m.h; y++)
                    for (int x = 0; x < m.w; x++) px[(at + y) * c->tex.w + x] = tex_fetch(&m, x, y);
                at += m.h;
            }
            pes6_p6vk2d_texture(st.tex_key, px, c->tex.w, rows);
            free(px);
        }
    }
    /* Mezcla "alfa de la fuente" con alfa 255 en todo el lote: el resultado es el color de la fuente y
     * el alfa del destino (stencil) no cambia. No hace falta leer el destino ni separar solapes. */
    if (stream && !c->clear && !g_xf_prim && g->blend && !g->write_mask && g->blend_eq == 0 && g->blend_a == 2 &&
        g->blend_b == 3 &&
        (!g->textured || !g->tex_alpha || pes6_p6vk2d_texture_opaque(st.tex_key))) {
        uint32_t a = 0xFF000000u;
        for (uint32_t i = 0; i < n; i++) a &= g_verts[i].col;
        if (a == 0xFF000000u) {
            g->blend = 0;
            if (g->fmt != 0) g->tp[1] |= P2D_KEEP_ALPHA;    /* 565 no guarda alfa: se escribe 255 */
        }
    }
    /* un borrado completo tapa todo lo anterior */
    if (c->clear && c->clear_color && c->clear_alpha && c->clear_depth && c->sx0 <= 0 && c->sy0 <= 0 &&
        c->sx1 >= 479 && c->sy1 >= 271)
        pes6_p6vk2d_clear(vram_addr(S.cmd[C_FBP]) & 0x1FFFFF);
    draw_ctx mine = *c;
    mine.capture = 1;
    /* 16:9: el 3D de pantalla completa llega tambien a los margenes (el recorte del juego es 0..479) */
    if (stream && !st.through && pes6_p6vk3d_view_wide && c->sx0 <= 0 && c->sx1 >= 479) {
        const int pad = (pes6_p6vk3d_view_wide() - 480 + 1) / 2;
        mine.sx0 -= pad; mine.sx1 += pad;
    }
#ifdef PES6_HAVE_GL
    if (g_xf_prim) { p6vk_geometry(&mine, &st, type, n); return; }
#endif
    g_p6n = 0;
    raster(&mine, type, n);
    if (g_p6n) pes6_p6vk2d_prim(vram_addr(S.cmd[C_FBP]) & 0x1FFFFF, &st, g_p6v, g_p6n);
}

/* Todo lo que se dibuja pasa por aqui. */
static void ge_emit(const draw_ctx *c, uint32_t type, uint32_t n) {
    if (p6vk_stream() && pes6_p6vk2d_prim) { p6vk2d_capture(c, type, n); return; }
#ifdef PES6_HAVE_GL
    if (G.on) { gl_draw(c, type, n); return; }
#endif
    raster_parallel(c, type, n);
}

GE_STAGE static void draw_prim(uint32_t arg) {
    uint32_t count = arg & 0xFFFF, type = (arg >> 16) & 7;
    vformat f;
    vformat_decode(S.cmd[C_VTYPE], &f);
    const uint32_t stride = (uint32_t)(f.size * f.morph);
    static const uint32_t ISZ[4] = { 0, 1, 2, 4 };

    g_stats.prims++;
    g_stats.prims_by_type[type]++;
    g_stats.vertices += count;
    /* El estadio nativo P6M se dibuja al empezar el 3D del cuadro, antes de los modelos del
     * juego: asi las redes, banderines y vallas del juego (transparentes o no) quedan encima
     * del cesped P6M en vez de que el cesped las tape al pintarse al final. */
    if (g_scene_mesh && !f.through && count && !g_scene_drawn &&
        S.proj[11] != 0.0f && !(S.cmd[C_CLEARMODE] & 1)) {
        float cam[12];
        int have_cam = main_camera_view(cam);
        if (!have_cam && !f.wt) {
            const float *W = S.world, *V = S.view;
            for (int c = 0; c < 4; c++)
                for (int r = 0; r < 3; r++)
                    cam[c * 3 + r] = V[r] * W[c * 3] + V[r + 3] * W[c * 3 + 1] +
                                     V[r + 6] * W[c * 3 + 2] + (c == 3 ? V[r + 9] : 0.0f);
            have_cam = view_ok(cam);
        }
        if (have_cam && g_scene_mesh && !g_scene_drawn) {
            scene_mesh_draw(S.cmd, S.proj, -1, cam);
            g_scene_drawn = 1;
        }
    }
    if (g_overlay || g_scene_mesh) {
        if (S.cmd[C_CLEARMODE] & 1) {
            /* el borrado de cuadro empieza una ventana nueva */
            g_ov.n = 0; g_fb.valid = 0; g_fb.drawn = 0; g_scene_drawn = 0;
        } else if (f.through) {
            const int ready = (g_ov.n || (g_fb.valid && !g_fb.drawn));
            const uint32_t *cmp = g_fb.valid ? g_fb.cmd : (g_ov.n ? g_ov.cmd : NULL);
            if (ready && cmp && S.cmd[C_FBP] == cmp[C_FBP]) overlay_draw();
        } else if (S.proj[11] != 0.0f) {         /* 3D en perspectiva (estatico o con huesos) */
            if (g_fb.drawn) { g_ov.n = 0; g_fb.valid = 0; g_fb.drawn = 0; }
            memcpy(g_fb.cmd, S.cmd, sizeof g_fb.cmd);
            memcpy(g_fb.proj, S.proj, sizeof g_fb.proj);
            g_fb.valid = 1;
            if (!f.wt) overlay_mark(count);      /* geometria estatica: respaldo de camara V*W */
        }
    }

    draw_ctx c;
    int drawable = !g_nodraw && count && stride && f.pos && draw_setup(&c);
    if (drawable && !(type == 3 || type == 4 || type == 5 || type == 6)) {
        g_stats.skipped_prims++;             /* points and lines */
        drawable = 0;
    }

    if (drawable && __atomic_load_n(&g_hide2d_n, __ATOMIC_ACQUIRE) && !f.idx && !f.wt && count && count <= 64) {
        /* the game's own mini-kit under a mod's (pes6_ge_hide_2d): small 2D primitives inside the rectangles */
        const uint8_t *vp = (const uint8_t *)psp_mem_ptr(S.vaddr, count * stride);
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (uint32_t i = 0; vp && f.through && (f.pos == 2 || f.pos == 3) && i < count; i++) {
            const uint8_t *q = vp + i * stride + f.pos_off;
            const float x = f.pos == 2 ? (float)rds16(q) : rdf(q), y = f.pos == 2 ? (float)rds16(q + 2) : rdf(q + 4);
            x0 = fminf(x0, x); x1 = fmaxf(x1, x); y0 = fminf(y0, y); y1 = fmaxf(y1, y);
        }
        int hide = 0, near = 0;
        for (int r = 0; vp && r < g_hide2d_n; r++) {
            if (x0 >= g_hide2d[r][0] && y0 >= g_hide2d[r][1] && x1 <= g_hide2d[r][2] && y1 <= g_hide2d[r][3]) hide = 1;
            if (x1 >= g_hide2d[r][0] && x0 <= g_hide2d[r][2] && y1 >= g_hide2d[r][1] && y0 <= g_hide2d[r][3]) near = 1;
        }
        static int logged, other;
        if ((hide || near) ? logged < 40 : (!f.through && other < 25)) {
            if (hide || near) logged++; else other++;
            fprintf(stderr, "[minikit] primitiva del juego %s: tipo %u, %u vertices, vtype %06x%s, (%g,%g)-(%g,%g)\n",
                    hide ? "oculta" : near ? "cercana" : "otra", type, count, S.cmd[C_VTYPE] & 0xFFFFFF,
                    f.through ? " through" : "", x0, y0, x1, y1);
        }
        if (hide) drawable = 0;
    }
    /* Solo lo que dibuja con la textura de esa cara: el marcador, el cesped y lo demas que venga antes
     * del siguiente modelo no son suyos (ocultandolo, la pantalla parpadeaba o se quedaba congelada). */
    if (drawable && g_mesh_skip && c.textured &&
        ((((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0]) & 0x0FFFFFFFu) == g_mesh_tex) {
        drawable = 0;
        g_mesh_skipped++;
    }
    if (drawable) {
        if (c.textured) g_stats.textured_prims++;
        const uint8_t *ip = f.idx ? (const uint8_t *)psp_mem_ptr(S.iaddr, count * ISZ[f.idx]) : NULL;
        vshared sh;
        sh.su = f24(S.cmd[C_TEXSCALEU]); sh.ou = f24(S.cmd[C_TEXOFFSETU]);
        sh.sv = f24(S.cmd[C_TEXSCALEV]); sh.ov = f24(S.cmd[C_TEXOFFSETV]);
        sh.tw = (float)c.tex.w; sh.th = (float)c.tex.h;
        sh.ambient = (S.cmd[C_MATAMBIENT] & 0xFFFFFFu) | ((S.cmd[C_MATALPHA] & 0xFFu) << 24);
        sh.screen = 1;
        sh.fog = c.fog;
        if (p6vk_stream() && pes6_p6vk3d_view_wide) g_view_wide = pes6_p6vk3d_view_wide();
        sh.lit = (int)(S.cmd[C_LIGHTING] & 1) && !f.through && !c.clear;
        if (sh.lit) vshared_lights(&sh);
        if (c.fog) {
            for (int k = 0; k < 4; k++)
                sh.fog_z[k] = S.view[2] * S.world[k * 3] + S.view[5] * S.world[k * 3 + 1] +
                              S.view[8] * S.world[k * 3 + 2] + (k == 3 ? S.view[11] : 0.0f);
            sh.fog_end = f24(S.cmd[C_FOGEND]);
            sh.fog_scale = f24(S.cmd[C_FOGSCALE]);
        }
#ifdef PES6_HAVE_GL
        if (G.on && !p6vk_stream() && type != 6 && g_debug_prims <= 0 && !g_tr.uv) sh.screen = 0;
#endif
        if (!sh.screen && !f.through) {
            static int fold = -1;                /* PES6_GE_FOLD=0: the chained matrices (measuring) */
            if (fold < 0) { const char *e = getenv("PES6_GE_FOLD"); fold = !(e && *e == '0'); }
            if (fold) vshared_matrix(&sh);
            else sh.screen = 2;                  /* chained, still no projection */
        }
        g_xf_prim = 0;
        g_xf_bone = -1;
#ifdef PES6_HAVE_GL
        /* Hardware transform (PES6_GPU_XFORM, docs/43-vulkan.md), once per primitive. !screen
         * takes the projection this primitive already folded; the chained mode (PES6_GE_FOLD=0)
         * folds it once here, still not per vertex. Skinned geometry needs the whole block. */
        const int xf = xf_wanted();
        if (!f.through && type >= 3 && type <= 5 && p6vk_geometry_ok(&c))
            p6vk_geometry_begin(&sh, f.col >= 4, f.wt ? 2 : 1);
        else if (xf && G.on && !p6vk_stream() && !p6vk3d_owns() && !f.through && type != 6 && !c.clear) {
            const int skin = f.wt && xf >= 2;
            if (!f.wt) {
                if (!sh.screen) memcpy(g_xf_m, sh.m, sizeof g_xf_m);
                else pvw_matrix(g_xf_m);
            } else if (skin) {
                pvw_matrix(g_xf_m);
            }
            if (!f.wt || skin) {
                const int bi = xf_block_new(&sh, f.col >= 4, skin ? 2 : 1);
                if (bi >= 0) { g_xf_prim = skin ? 2 : 1; g_xf_bone = bi; }
            }
        }
#endif
        /* A mesh from the mods in place of the game's model (a PS2 body, a head): the first primitive
         * whose texture the hook recognizes is replaced by it and the instance's rest is hidden. */
        static int bone_log = -1;              /* por primitiva: getenv se lee una sola vez */
        if (bone_log < 0) bone_log = getenv("PES6_BONE_LOG") != NULL;
        if (f.wt && bone_log) {
            static uint32_t seen[64];
            static int nseen;
            const uint32_t key = (g_node << 8) | (uint32_t)f.nweights;
            int k = 0;
            while (k < nseen && seen[k] != key) k++;
            if (k == nseen && nseen < 64) {
                seen[nseen++] = key;
                fprintf(stderr, "[bone] nodo %08X huesos %d:", g_node, f.nweights);
                for (int b = 0; b < f.nweights && b < 8; b++)
                    fprintf(stderr, " (%.2f %.2f %.2f)", S.bone[b * 12 + 9], S.bone[b * 12 + 10], S.bone[b * 12 + 11]);
                fprintf(stderr, " verts %u tex %dx%d mundo %.1f %.1f %.1f\n", count, c.tex.w, c.tex.h,
                        S.world[9], S.world[10], S.world[11]);
            }
        }

        g_mesh_skinned = f.wt != 0 && f.nweights > 0;   /* primitiva con huesos: cuerpo de jugador */
        const pes6_ge_mesh *sub = NULL;
        if ((S.vaddr & 0x0FFFFFFFu) >= g_hide_lo && (S.vaddr & 0x0FFFFFFFu) < g_hide_hi) drawable = 0;
        /* Respaldo del estadio nativo P6M (p6mesh.c): stadiums.c sirve un 9583 minimo sin modelos
         * ni texturas, pero si no se puede preparar se carga el original; todas sus variantes de
         * VERTEXTYPE (0x19E, 0x459E, 0xC59E, 0x1059E, 0x1C59E, 0x1459E, 0x859E) comparten los bits
         * bajos 0x19E (cuerpos/jugadores/balon usan 0x122) y se ocultan para no superponerlos. */
        if (drawable && !f.through && !c.clear && g_scene_world_on &&
            (S.cmd[C_VTYPE] & 0x1FF) == 0x19E)
            drawable = 0;
        const int slot = g_mesh && g_nface && c.textured ? face_slot(S.vaddr) : -1;
        const pes6_ge_mesh *face = slot >= 0 ? hook_mesh(PES6_ANY_TEX, 0, 0) : NULL;
        static int prim_log_env = -1, prim_log_n;
        if (prim_log_env < 0) prim_log_env = getenv("PES6_P6VK_PRIM_LOG") != NULL;
        if (slot >= 0 && !face && p6vk3d_owns() && prim_log_env && prim_log_n < 40) {
            const int nlog = prim_log_n++;
            if (nlog < 40)
                fprintf(stderr, "[p6vk-prim] slot=%d node=%08X type=%u count=%u vtype=%06X wt=%d nw=%d tex=%dx%d addr=%08X vaddr=%08X t=%.1f %.1f %.1f\n",
                        slot, g_node, type, count, S.cmd[C_VTYPE], f.wt, f.nweights, c.tex.w, c.tex.h,
                        ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0], S.vaddr,
                        S.world[9], S.world[10], S.world[11]);
        }
        if (g_ground_decal && p6vk3d_owns() && drawable && !f.through && !c.clear)
            bridge_capture_decal_prim(type, &f, stride, S.vaddr, count, &c, &sh);
        if (slot >= 0 && !face && p6vk3d_owns() && drawable) {
            const int group = (uint32_t)slot == PES6_GE_FACE_SLOT_HAIR ? 1 : 0;
            bridge_capture_head_prim(type, &f, stride, S.vaddr, count, &c, &sh, g_node, group);
            drawable = 0;
        }
        if (slot == 1 && face)
            eye_ref_measure(&f, S.vaddr,
                            f.idx ? (const uint8_t *)psp_mem_ptr(S.iaddr, count * ISZ[f.idx]) : NULL, count,
                            f24(S.cmd[C_TEXSCALEU]), f24(S.cmd[C_TEXOFFSETU]),
                            f24(S.cmd[C_TEXSCALEV]), f24(S.cmd[C_TEXOFFSETV]));
        if (face && slot > 0) drawable = 0;   /* los ojos/boca del juego los dibuja la cabeza P6M */
        if (drawable && g_body && c.textured && g_mesh_skinned) {
            const uint32_t ta = ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0];
            const pes6_ge_mesh *bm = NULL;
            struct timespec t0, t1, t2;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            /* la orden en curso y los CALL que llevan a ella, de dentro afuera (docs/88) */
            uint32_t at[1 + CALL_DEPTH];
            int nat = 0;
            at[nat++] = g_dl_pc;
            for (int d = g_dl_sp ? *g_dl_sp - 1 : -1; d >= 0; d--) at[nat++] = g_dl_stack[d][0] - 4;
            pes6_p6mbody_set_render_node(g_node);
            const int mine = hook_body(at, nat, S.vaddr, ta & 0x0FFFFFFFu, f.nweights, &bm);
            clock_gettime(CLOCK_MONOTONIC, &t1);
            if (mine) {
                if ((bm || p6vk3d_owns()) && pes6_render_bridge_capture_body) {
                    int node = -1, pid = -1;
                    pes6_p6mbody_last_node_player(&node, &pid);
                    int tw = 0, th = 0;
                    uint64_t tk = 0;
                    const uint32_t *px = bridge_tex_snapshot(&c.tex, &tw, &th, &tk);
                    if (px && pid > 0) {
                        render_lighting light;
                        capture_lighting(&light, &c);
                        pes6_render_bridge_capture_body(pid, node, tk, px, tw, th,
                            f24(S.cmd[C_TEXSCALEU]), f24(S.cmd[C_TEXSCALEV]),
                            f24(S.cmd[C_TEXOFFSETU]), f24(S.cmd[C_TEXOFFSETV]),
                            c.blend, c.blend_a, c.blend_b, c.blend_eq, c.atest, c.atest_ref,
                            c.tex.clamp_u, c.tex.clamp_v, &light);
                    }
                }
                if (bm) mesh_draw(bm, &c);
                drawable = 0;
            }
            clock_gettime(CLOCK_MONOTONIC, &t2);
            body_cost((uint64_t)((t1.tv_sec - t0.tv_sec) * 1000000000ll + (t1.tv_nsec - t0.tv_nsec)),
                      (uint64_t)((t2.tv_sec - t1.tv_sec) * 1000000000ll + (t2.tv_nsec - t1.tv_nsec)));
        }
        if (drawable && c.textured && !f.through && !f.wt && !f.idx && count >= 3 && (S.cmd[C_VTYPE] & 0xFFFFFF) == 0x122) {
            const pes6_ge_ball_fn bf = __atomic_load_n(&g_ball, __ATOMIC_ACQUIRE);
            const pes6_ge_mesh *bm = NULL;
            if (bf && hook_ball(bf, S.vaddr, count, &bm)) {                 /* the mod's PC ball instead of the game's */
                if (bm) {
                    pes6_ps2shadows_capture_ball(S.world, bm);
                    if (pes6_render_bridge_capture_ball_active) {
                        const float W[12] = { S.world[0], S.world[1], S.world[2], S.world[3], S.world[4], S.world[5],
                                              S.world[6], S.world[7], S.world[8], S.world[9], S.world[10], S.world[11] };
                        const float m[16] = { W[0], W[1], W[2], 0.0f, W[3], W[4], W[5], 0.0f,
                                              W[6], W[7], W[8], 0.0f, W[9], W[10], W[11], 1.0f };
                        render_lighting light;
                        capture_lighting(&light, &c);
                        pes6_render_bridge_capture_ball_active(m, &light);
                    }
                    mesh_draw(bm, &c);
                }
                drawable = 0;
            } else if (drawable) {
                bridge_capture_ball_prim(type, &f, stride, S.vaddr, count, &c);
            }
        }
        if (drawable && g_mesh && !g_mesh_skip) {
            if (!g_mesh_env) mesh_env();
            if (g_mesh && c.textured) {
                uint32_t ta = ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0];
                sub = hook_mesh(ta & 0x0FFFFFFFu, c.tex.w, c.tex.h);
            }
        }
        if (sub) { bridge_capture_face(&c); mesh_draw(sub, &c); g_mesh_skip = 1;
            g_mesh_tex = (((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0]) & 0x0FFFFFFFu;
            g_mesh_node = g_node; g_mesh_skipped = 0; }

        /* La primitiva ya la sustituyo una malla (cara/pelo/cuerpo PS2): no transformar sus
         * vertices en CPU para descartarlos despues. */
        /* Con P6VK el 3D sale del puente; el 2D se transforma aqui y va a su capa. */
        const int two_d = p6vk3d_owns() && f.through && pes6_p6vk2d_prim;
        if (two_d && drawable && c.clear && c.clear_color)
            pes6_p6vk2d_clear(vram_addr(S.cmd[C_FBP]) & 0x1FFFFF);
        if (drawable && !sub && (!p6vk3d_owns() || two_d)) {
        uint32_t n = 0;
        for (uint32_t i = 0; i < count && i < MAX_VERTS; i++, n++) {
            uint32_t index = i;
            if (f.idx) {
                if (!ip) break;
                if (f.idx == 1) index = ip[i];
                else if (f.idx == 2) index = (uint32_t)rdu16(ip + i * 2);
                else memcpy(&index, ip + i * 4, 4);
            }
#if defined(PSP_MEM_FAST) && !defined(PSPRECOMP_TRACE)
            const uint8_t *p = PSP_HOST(S.vaddr + index * stride);       /* the whole space is mapped */
#else
            const uint8_t *p = (const uint8_t *)psp_mem_ptr(S.vaddr + index * stride, (uint32_t)f.size);
            if (!p) break;
#endif
            vertex_transform(&f, p, &sh, c.textured, &g_verts[i]);
            if (g_tr.uv && g_tr.uv_all && c.textured && !f.through && i == 0 && f.wt &&
                (c.tex.w == 256 || c.tex.w == 128) && c.tex.w == 2 * c.tex.h && psp_display_vblanks() % 30 < 2)
                /* where a skinned kit-sized texture is drawn: which side a kit is on */
                fprintf(g_tr.uv, "P %016llx %llu %.1f %.1f %.1f\n", (unsigned long long)c.tex.name,
                        (unsigned long long)psp_display_vblanks(), S.bone[9], S.bone[10], S.bone[11]);
            if (g_tr.dl && c.textured && !f.through && i == 0 && g_dl_sp) {
                static uint64_t seen_dl[1 << 16];
                uint64_t key = (c.tex.name ^ (uint64_t)S.vaddr * 0x9E3779B97F4A7C15ull ^ S.cmd[C_VTYPE]) | 1;
                uint32_t k = (uint32_t)(key >> 40) & 0xFFFF;
                while (seen_dl[k] && seen_dl[k] != key) k = (k + 1) & 0xFFFF;
                if (!seen_dl[k]) {
                    seen_dl[k] = key;
                    fprintf(g_tr.dl, "%016llx %dx%d %08X %08X", (unsigned long long)c.tex.name, c.tex.w,
                            c.tex.h, c.tex.addr, g_dl_pc);
                    for (int d = *g_dl_sp - 1; d >= 0; d--) fprintf(g_tr.dl, " %08X", g_dl_stack[d][0]);
                    fputc('\n', g_tr.dl);
                }
            }
            if (g_tr.uv && g_tr.uv_all && c.textured && !f.through && i == 0) {
                /* each (texture, vertex buffer, vertex type) once */
                static uint64_t seen[1 << 16];
                uint64_t key = (c.tex.name ^ (uint64_t)S.vaddr * 0x9E3779B97F4A7C15ull ^ S.cmd[C_VTYPE]) | 1;
                uint32_t k = (uint32_t)(key >> 40) & 0xFFFF;
                while (seen[k] && seen[k] != key) k = (k + 1) & 0xFFFF;
                if (!seen[k]) {
                    seen[k] = key;
                    fprintf(g_tr.uv, "%016llx %llu %llu %dx%d %u %06X %08X\n", (unsigned long long)c.tex.name,
                            (unsigned long long)psp_display_vblanks(), (unsigned long long)g_stats.prims, c.tex.w,
                            c.tex.h, count, S.cmd[C_VTYPE] & 0xFFFFFF, S.vaddr);
                }
            }
            const int uv_size = g_tr.uv_w && c.tex.w == g_tr.uv_w && c.tex.h == g_tr.uv_h;
            if (g_tr.uv && !g_tr.uv_all && c.textured && (uv_size || (!g_tr.uv_w && c.tex.name == g_tr.uv_name)) &&
                !f.through && psp_display_vblanks() >= g_tr.uv_from) {
                float x = 0, y = 0, z = 0;
                if (f.pos == 2) { x = rds16(p + f.pos_off) / 32768.0f; y = rds16(p + f.pos_off + 2) / 32768.0f;
                                  z = rds16(p + f.pos_off + 4) / 32768.0f; }
                else if (f.pos == 3) { x = rdf(p + f.pos_off); y = rdf(p + f.pos_off + 4); z = rdf(p + f.pos_off + 8); }
                else if (f.pos == 1) { x = (int8_t)p[f.pos_off] / 128.0f; y = (int8_t)p[f.pos_off + 1] / 128.0f;
                                       z = (int8_t)p[f.pos_off + 2] / 128.0f; }
                if (f.wt) {                      /* skinned: the model's pose, not the bones' frames */
                    float sx = 0, sy = 0, sz = 0;
                    for (int b = 0; b < f.nweights; b++) {
                        const uint8_t *wp = p + f.wt_off;
                        float w = f.wt == 1 ? (float)wp[b] / 128.0f
                                : f.wt == 2 ? (float)rdu16(wp + b * 2) / 32768.0f : rdf(wp + b * 4);
                        const float *B = S.bone + b * 12;
                        sx += w * (x * B[0] + y * B[3] + z * B[6] + B[9]);
                        sy += w * (x * B[1] + y * B[4] + z * B[7] + B[10]);
                        sz += w * (x * B[2] + y * B[5] + z * B[8] + B[11]);
                    }
                    x = sx; y = sy; z = sz;
                }
                if (uv_size)
                    fprintf(g_tr.uv, "%016llx %llu ", (unsigned long long)c.tex.name,
                            (unsigned long long)psp_display_vblanks());
                fprintf(g_tr.uv, "%.2f %.2f %.4f %.4f %.4f %llu %.3f %.3f %.3f %.3f %.3f %.3f\n", g_verts[i].u, g_verts[i].v,
                        x, y, z, (unsigned long long)g_stats.prims, S.world[9], S.world[10], S.world[11],
                        S.bone[9], S.bone[10], S.bone[11]);
            }
        }

        if (g_debug_prims > 0 && g_stats.prims > g_debug_skip &&
            (!g_debug_at || psp_display_vblanks() >= g_debug_at)) {
            /* PES6_GE_DEBUG=N[,skip]: describe N primitives after `skip`. */
            g_debug_prims--;
            fprintf(stderr, "[ge] vaddr=0x%08X stride=%u\n", S.vaddr, stride);
            fprintf(stderr, "[ge] prim type=%u n=%u vtype=0x%06X%s clear=%X tex=%d(%dx%d fmt%d func%d a%d) "
                    "blend=%d(%d,%d,%d) atest=%d(f%d ref%d) ztest=%d(f%d) fb=fmt%d\n",
                    type, n, S.cmd[C_VTYPE], f.through ? " through" : "", (int)(S.cmd[C_CLEARMODE] & 0xFFF), c.textured,
                    c.tex.w, c.tex.h, c.tex.fmt, c.tex_func, c.tex_alpha, c.blend, c.blend_a,
                    c.blend_b, c.blend_eq, c.atest, c.atest_func, c.atest_ref, c.ztest,
                    c.ztest_func, c.fb_fmt);
            fprintf(stderr, "[ge]   scissor=(%d,%d)-(%d,%d) mask=%08X zwrite=%d\n", c.sx0, c.sy0, c.sx1, c.sy1,
                    c.write_mask, c.zwrite);
            for (uint32_t i = 0; i < n && i < 4; i++)
                fprintf(stderr, "[ge]   v%u xy=(%.1f,%.1f) z=%.0f uv=(%.1f,%.1f) col=%08X%s\n", i,
                        g_verts[i].x, g_verts[i].y, g_verts[i].z, g_verts[i].u, g_verts[i].v,
                        g_verts[i].col, g_verts[i].clipped ? " CLIPPED" : "");
            if (!f.through)
                fprintf(stderr, "[ge]   world t=(%.1f,%.1f,%.1f) view t=(%.1f,%.1f,%.1f) proj=(%.2f,%.2f,%.2f,%.2f) "
                        "light=%d matamb=%06X/%02X cull=%d/%d fog=%d\n",
                        S.world[9], S.world[10], S.world[11], S.view[9], S.view[10], S.view[11],
                        S.proj[0], S.proj[5], S.proj[10], S.proj[14], S.cmd[C_LIGHTING] & 1,
                        S.cmd[C_MATAMBIENT] & 0xFFFFFF, S.cmd[C_MATALPHA] & 0xFF,
                        S.cmd[C_CULLENABLE] & 1, S.cmd[C_CULL] & 1, S.cmd[0x1F] & 1);
            if (f.wt && !f.through) {
                const uint8_t *vp = (const uint8_t *)psp_mem_ptr(S.vaddr, (uint32_t)f.size);
                fprintf(stderr, "[ge]   skin wt=%d n=%d raw v0:", f.wt, f.nweights);
                for (int b = 0; vp && b < f.size; b++) fprintf(stderr, " %02X", vp[b]);
                fprintf(stderr, "\n");
                for (int b = 0; b < f.nweights; b++)
                    fprintf(stderr, "[ge]   bone%d [%.2f %.2f %.2f | %.2f %.2f %.2f | %.2f %.2f %.2f | %.1f %.1f %.1f]\n", b,
                            S.bone[b*12], S.bone[b*12+1], S.bone[b*12+2], S.bone[b*12+3], S.bone[b*12+4],
                            S.bone[b*12+5], S.bone[b*12+6], S.bone[b*12+7], S.bone[b*12+8], S.bone[b*12+9],
                            S.bone[b*12+10], S.bone[b*12+11]);
            }
            if (c.textured) {
                fprintf(stderr, "[ge]   texel(0,0)=%08X texel(mid)=%08X bufw=%d swz=%d clut(fmt%d sh%d mask%02X start%d)\n",
                        tex_fetch(&c.tex, 0, 0), tex_fetch(&c.tex, c.tex.w / 2, c.tex.h / 2),
                        c.tex.bufw, c.tex.swizzled, c.tex.clut_fmt, c.tex.clut_shift,
                        c.tex.clut_mask, c.tex.clut_start);
                /* PES6_GE_TEXDUMP=dir: write each texture seen as RGBA-on-grey PPM. */
                const char *dir = getenv("PES6_GE_TEXDUMP");
                if (dir && *dir) {
                    char path[512];
                    uint32_t addr = ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0];
                    snprintf(path, sizeof path, "%s/tex_%08X_%dx%d_f%d_p%llu.ppm", dir, addr, c.tex.w,
                             c.tex.h, c.tex.fmt, (unsigned long long)g_stats.prims);
                    FILE *tf = fopen(path, "wb");
                    if (tf) {
                        fprintf(tf, "P6\n%d %d\n255\n", c.tex.w, c.tex.h);
                        for (int ty = 0; ty < c.tex.h; ty++)
                            for (int tx = 0; tx < c.tex.w; tx++) {
                                uint32_t t = tex_fetch(&c.tex, tx, ty);
                                int a = CA(t);
                                unsigned char rgb[3] = { (unsigned char)((CR(t) * a + 128 * (255 - a)) / 255),
                                                         (unsigned char)((CG(t) * a + 128 * (255 - a)) / 255),
                                                         (unsigned char)((CB(t) * a + 128 * (255 - a)) / 255) };
                                fwrite(rgb, 1, 3, tf);
                            }
                        fclose(tf);
                    }
                }
            }
        }

        if (drawable && !sub && p6vk3d_owns()) {
            static int miss_env = -1, miss_n;
            if (miss_env < 0) miss_env = getenv("PES6_P6VK_MISS_LOG") != NULL;
            if (miss_env && miss_n < 60 && type >= 3 && type <= 5 && !f.through && !c.clear) {
                const uint32_t ta = ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0];
                static uint32_t seen[64];
                static int nseen;
                const uint32_t key = g_node ^ ta ^ ((uint32_t)c.tex.w << 16) ^ (uint32_t)c.tex.h ^ (S.cmd[C_VTYPE] << 8);
                int k = 0;
                while (k < nseen && seen[k] != key) k++;
                if (k == nseen && nseen < 64) {
                    seen[nseen++] = key;
                    miss_n++;
                    fprintf(stderr, "[p6vk-miss] node=%08X type=%u count=%u vtype=%06X wt=%d tex=%dx%d addr=%08X bloom=%d clear=%d\n",
                            g_node, type, count, S.cmd[C_VTYPE], f.wt, c.tex.w, c.tex.h, ta,
                            (int)(S.cmd[C_CLEARMODE] & 0xFFF), c.clear);
                }
            }
        }
        /* Menus: el framebuffer PSP entero es de P6VK, borrados incluidos. En partido detras va el 3D
         * y un borrado de color solo vacia la lista 2D (arriba). */
        if (!sub && drawable && two_d && !c.clear) p6vk2d_capture(&c, type, n);
        if (!sub && drawable && !p6vk3d_owns()) {    /* drawable = 0: la pieza la sustituye la malla */
            ge_emit(&c, type, n);
        }
        }
    }

    /* The vertex (or index) pointer runs on, so consecutive PRIMs without a
     * new VADDR continue through the same buffer. */
    if (f.idx) S.iaddr += count * ISZ[f.idx];
    else       S.vaddr += count * stride;
}

/* Rectangular copy between two buffers, in 16- or 32-bit pixels. */
static void block_transfer(uint32_t arg) {
    uint32_t src = ((S.cmd[C_TRSRCW] & 0xFF0000u) << 8) | S.cmd[C_TRSRC];
    uint32_t dst = ((S.cmd[C_TRDSTW] & 0xFF0000u) << 8) | S.cmd[C_TRDST];
    uint32_t srcw = S.cmd[C_TRSRCW] & 0xFFFF, dstw = S.cmd[C_TRDSTW] & 0xFFFF;
    uint32_t sx = S.cmd[C_TRSRCPOS] & 0x3FF, sy = (S.cmd[C_TRSRCPOS] >> 10) & 0x3FF;
    uint32_t dx = S.cmd[C_TRDSTPOS] & 0x3FF, dy = (S.cmd[C_TRDSTPOS] >> 10) & 0x3FF;
    uint32_t w = (S.cmd[C_TRSIZE] & 0x3FF) + 1, h = ((S.cmd[C_TRSIZE] >> 10) & 0x3FF) + 1;
    uint32_t bpp = (arg & 1) ? 4 : 2;
    if (src < 0x04000000u) src = vram_addr(src);
    if (dst < 0x04000000u) dst = vram_addr(dst);
    if (p6vk3d_owns() && (dst & 0x1F000000u) == 0x04000000u) {
        static int told;
        if (!told++) fprintf(stderr, "[p6vk2d] copia de bloques a VRAM %x: P6VK no la ve\n", dst);
    }

    g_stats.transfers++;
    for (uint32_t y = 0; y < h; y++) {
        const void *s = psp_mem_ptr(src + ((sy + y) * srcw + sx) * bpp, w * bpp);
        void *d = psp_mem_ptr(dst + ((dy + y) * dstw + dx) * bpp, w * bpp);
        if (!s || !d) break;
        memmove(d, s, w * bpp);
    }
}

/* ---- 7. display lists ---------------------------------------------------- */

#define MAX_LISTS  64

typedef struct {
    int used, done;
    uint32_t id, pc, stall;
    uint32_t stack[CALL_DEPTH][2];   /* return pc, saved offset */
    int sp;
    uint32_t signal;                 /* argument of a pending SIGNAL, +1 */
} ge_list;

static ge_list g_list[MAX_LISTS];
static uint32_t g_next_id = 1;

static uint32_t rel_addr(uint32_t arg) { return ((S.base | arg) + S.offset) & 0x0FFFFFFFu; }

static void matrix_data(float *m, uint32_t *n, uint32_t count, uint32_t arg) {
    if (*n < count) m[*n] = f24(arg);
    (*n)++;
}

/* sceGeSetCallback: PspGeCallbackData = { signal_func, signal_arg,
 * finish_func, finish_arg }. On hardware the GE interrupt calls them. The inline
 * GE runs a list inside the enqueue/stall-update call, on the guest thread, so
 * they are called right there; the GE thread can't run guest code, so it leaves
 * them for the game's next call to the GE, DrawSync at the latest -- once a frame.
 * PES6's libgu forwards FINISH to the game, which keeps the id of the last
 * finished frame -- its display-list ring allocator frees memory by it
 * (FUN_08813efc), and without it a penalty never starts. */
static uint32_t g_cb[4];

static void call_guest_cb(uint32_t fn, uint32_t a0, uint32_t a1) {
    if (!fn) return;
    psp_cpu_state saved = psp_cpu;
    psp_cpu.r[PSP_REG_A0] = a0;
    psp_cpu.r[PSP_REG_A1] = a1;
    psp_cpu.r[PSP_REG_SP] = (saved.r[PSP_REG_SP] - 0x200) & ~15u;
    psp_cpu.r[PSP_REG_RA] = 0;
    psp_dispatch(fn);
    psp_cpu = saved;
}

/* The game's FINISH goes through libgu's handler (0x08987460: a0 = id & 0xFFFF, a1 = libgu's context, whose
 * word +4 is the game's own finish function) to dl_ring_set_done_id (0x08814354), which is a single store:
 * *(0x089D7760) = id, the last finished frame. The display-list ring (dl_ring_submit) waits on that word
 * without calling the firmware, and the callback was left for the game's next GE call; a frame the GE thread
 * is late with (the first one with PS2 bodies) filled the ring and the game thread spun for ever (the freeze
 * the vigilante showed in psp_body_08813E04, with the GE thread idle). That store is done right here, from
 * the GE thread. */
#define LIBGU_FINISH_HANDLER 0x08987460u
#define DL_RING_SET_DONE_ID  0x08814354u
#define DL_RING_DONE_WORD    0x089D7760u

static void ge_callback(uint32_t fn, uint32_t a0, uint32_t a1) {
    if (!on_ge_thread()) { call_guest_cb(fn, a0, a1); return; }
    if (!fn) return;
    if (fn == LIBGU_FINISH_HANDLER) {
        const uint32_t *cb = (const uint32_t *)psp_mem_ptr(a1 + 4, 4);
        uint32_t *w = (uint32_t *)psp_mem_ptr(DL_RING_DONE_WORD, 4);
        if (cb && w && __atomic_load_n(cb, __ATOMIC_ACQUIRE) == DL_RING_SET_DONE_ID) {
            __atomic_store_n(w, a0 & 0xFFFFu, __ATOMIC_RELEASE);
            return;
        }
    }
    const uint32_t head = atomic_load_explicit(&T.cb_head, memory_order_relaxed);
    if (head - atomic_load_explicit(&T.cb_tail, memory_order_acquire) >= GE_CB_RING) {
        fprintf(stderr, "ge: a callback was dropped\n");
        return;
    }
    T.cb[head % GE_CB_RING] = (ge_cb){ fn, a0, a1 };
    atomic_store_explicit(&T.cb_head, head + 1, memory_order_release);
}

/* On the guest's thread, inside a firmware call: what the GE thread left. */
static void ge_deliver(void) {
    static int busy;
    if (busy || !T.on) return;           /* a callback that calls the GE itself */
    busy = 1;
    uint32_t tail = atomic_load_explicit(&T.cb_tail, memory_order_relaxed);
    while (tail != atomic_load_explicit(&T.cb_head, memory_order_acquire)) {
        const ge_cb c = T.cb[tail % GE_CB_RING];
        atomic_store_explicit(&T.cb_tail, ++tail, memory_order_release);
        call_guest_cb(c.fn, c.a0, c.a1);
    }
    busy = 0;
}

/* Entrega en el hilo guest los callbacks que dejó el hilo GE (vblank, flip o llamada GE). */
void pes6_ge_pump(void) { ge_deliver(); }

static void rec_list(const ge_list *l);

static void run_list(ge_list *l) {
    /* A list whose JUMPs form a cycle is ordinary (a game parks the GE on one
     * while it builds the next frame), so execution is bounded. */
    uint64_t budget = 1u << 24;

    if (atomic_load_explicit(&g_rec_on, memory_order_relaxed) == 2) rec_list(l);
    g_stats.lists++;
    g_tex_epoch++;                   /* the CPU may have written texels since the last list */
    g_dl_stack = l->stack;
    g_dl_sp = &l->sp;
    while (budget--) {
        if (l->stall && l->pc == l->stall) return;

        const uint32_t word = rd32(l->pc);
        const uint32_t cmd = word >> 24, arg = word & 0x00FFFFFFu;
        const uint32_t at = l->pc;
        g_dl_pc = at;
        l->pc += 4;
        g_stats.commands++;
        g_ophist[cmd]++;

        const uint32_t pending_signal = l->signal;
        l->signal = 0;

        switch (cmd) {
        case C_VADDR: S.vaddr = rel_addr(arg); break;
        case C_IADDR: S.iaddr = rel_addr(arg); break;
        case C_PRIM:  draw_timed(arg); break;
        case C_BEZIER: case C_SPLINE: g_stats.skipped_prims++; break;
        case C_BBOX:  break;                 /* treated as "visible" */
        case C_BJUMP: break;                 /* ...so the conditional skip is not taken */

        case C_JUMP: l->pc = rel_addr(arg) & ~3u; break;
        case C_CALL:
            if (l->sp < CALL_DEPTH) {
                l->stack[l->sp][0] = l->pc;
                l->stack[l->sp][1] = S.offset;
                l->sp++;
            }
            l->pc = rel_addr(arg) & ~3u;
            break;
        case C_RET:
            if (l->sp > 0) {
                l->sp--;
                l->pc = l->stack[l->sp][0];
                S.offset = l->stack[l->sp][1];
            }
            break;

        case C_SIGNAL: l->signal = arg + 1; break;
        case C_FINISH:                       /* the END that follows ends the list */
            ge_callback(g_cb[2], arg & 0xFFFF, g_cb[3]);
            break;
        case C_END:
            if (pending_signal) {
                /* SIGNAL + END is a software interrupt. Three of its
                 * behaviours are plain control flow, carried out here; the
                 * rest ask the CPU for something and then continue. */
                uint32_t sig = pending_signal - 1;
                uint32_t behaviour = (sig >> 16) & 0xFF;
                uint32_t target = (((sig & 0xFFFF) << 16) | (arg & 0xFFFF)) & 0x0FFFFFFFu;
                if (behaviour >= 1 && behaviour <= 3)       /* HANDLER_SUSPEND / CONTINUE / PAUSE */
                    ge_callback(g_cb[0], sig & 0xFFFF, g_cb[1]);
                if (behaviour == 0x10) l->pc = target & ~3u;
                else if (behaviour == 0x11) {
                    if (l->sp < CALL_DEPTH) {
                        l->stack[l->sp][0] = l->pc;
                        l->stack[l->sp][1] = S.offset;
                        l->sp++;
                    }
                    l->pc = target & ~3u;
                } else if (behaviour == 0x12) {
                    if (l->sp > 0) {
                        l->sp--;
                        l->pc = l->stack[l->sp][0];
                        S.offset = l->stack[l->sp][1];
                    }
                }
                break;
            }
            l->done = 1;
            return;

        case C_BASE:       S.base = (arg & 0x000F0000u) << 8; break;
        case C_OFFSETADDR: S.offset = arg << 8; break;
        case C_ORIGIN:     S.offset = at; break;

        case 0x2A:     S.bone_n = arg & 0x7F; break;                 /* BONEMATRIXNUMBER */
        case 0x2B:     matrix_data(S.bone, &S.bone_n, 96, arg); break;  /* BONEMATRIXDATA */
        case C_WORLDN: S.world_n = arg & 0xF; break;
        case C_WORLDD: matrix_data(S.world, &S.world_n, 12, arg); break;
        case C_VIEWN:  S.view_n = arg & 0xF; break;
        case C_VIEWD:  matrix_data(S.view, &S.view_n, 12, arg); break;
        case C_PROJN:  S.proj_n = arg & 0xF; break;
        case C_PROJD:  matrix_data(S.proj, &S.proj_n, 16, arg); break;
        case C_TGENN:  S.tgen_n = arg & 0xF; break;
        case C_TGEND:  matrix_data(S.tgen, &S.tgen_n, 12, arg); break;

        case C_LOADCLUT: {
            uint32_t addr = ((S.cmd[C_CLUTADDRHI] & 0xFF0000u) << 8) | S.cmd[C_CLUTADDR];
            uint32_t bytes = (arg & 0x3F) * 32;
            if (bytes > sizeof S.clut) bytes = sizeof S.clut;
            const void *p = psp_mem_ptr(addr, bytes ? bytes : 4);
            /* The game reloads the palette before every texture bind (a million times in the
             * reference match), mostly with the same bytes. Only a real change bumps the
             * generation, which is what makes the palette hashes (ge_vk.c, texrepl_apply)
             * recompute: they depend on the content alone (docs/18 §7). */
            if (p && bytes && memcmp(S.clut, p, bytes) != 0) {
                memcpy(S.clut, p, bytes);
                g_clut_gen++;
            }
            S.cmd[cmd] = arg;
            break;
        }
        case C_TRKICK: block_transfer(arg); g_tex_epoch++; break;

        default:
            S.cmd[cmd] = arg;
            break;
        }
    }
}

/* ---- 8. firmware calls --------------------------------------------------- */

static ge_list *find_list(uint32_t id) {
    for (int i = 0; i < MAX_LISTS; i++)
        if (g_list[i].used && g_list[i].id == id) return &g_list[i];
    return NULL;
}

/* sceGeListEnQueue(list, stall, cbid, arg). Hardware runs the list in the
 * background. So does the GE thread. Without it the list runs to completion (or
 * to its stall address) before returning, which is indistinguishable to the
 * game: every way it has of observing progress then reports "done". */
static int list_run_new(uint32_t pc, uint32_t stall, uint32_t id) {
    ge_list *l = NULL;
    for (int i = 0; i < MAX_LISTS; i++)
        if (!g_list[i].used || g_list[i].done) { l = &g_list[i]; break; }
    if (!l) return -1;
    memset(l, 0, sizeof *l);
    l->used = 1;
    l->id = id;
    l->pc = pc;
    l->stall = stall;
    run_list(l);
    return 0;
}

static void list_job(uint64_t pc_stall, uint64_t id) {
    if (list_run_new((uint32_t)pc_stall, (uint32_t)(pc_stall >> 32), (uint32_t)id) != 0)
        fprintf(stderr, "ge: out of list slots\n");
}

static void stall_job(uint64_t id, uint64_t stall) {
    ge_list *l = find_list((uint32_t)id);
    if (!l) return;
    l->stall = (uint32_t)stall;
    if (!l->done) run_list(l);
}

static void hle_ListEnQueue(void) {
    ge_deliver();
    const uint32_t pc = psp_arg(0) & 0x0FFFFFFCu, stall = psp_arg(1) & 0x0FFFFFFCu;
    const uint32_t id = g_next_id;
    if (T.on) {
        pes6_ge_post(list_job, (uint64_t)pc | (uint64_t)stall << 32, id);
    } else if (list_run_new(pc, stall, id) != 0) {
        psp_ret(0x80000022u);                    /* out of list slots */
        return;
    }
    if (++g_next_id >= 0x08000000u) g_next_id = 1;
    psp_ret(id);
}

static void hle_ListUpdateStallAddr(void) {
    ge_deliver();
    const uint32_t id = psp_arg(0), stall = psp_arg(1) & 0x0FFFFFFCu;
    if (T.on) { pes6_ge_post(stall_job, id, stall); psp_ret(0); return; }
    ge_list *l = find_list(id);
    if (!l) { psp_ret(0x80000100u); return; }    /* invalid list id */
    stall_job(id, stall);
    psp_ret(0);
}

static void hle_Sync(void) {
    ge_drain();
    ge_deliver();
    psp_ret(0);
}

static void hle_SetCallback(void) {
    const uint32_t d = psp_arg(0);
    for (int i = 0; i < 4; i++) g_cb[i] = d ? psp_read32(d + 4u * (uint32_t)i) : 0;
    psp_ret(0);                                  /* callback id */
}
static void hle_UnsetCallback(void) { memset(g_cb, 0, sizeof g_cb); psp_ret(0); }

/* sceGeGetCmd(cmd): the current value of a command register. */
static void hle_GetCmd(void) {
    ge_drain();
    uint32_t c = psp_arg(0) & 0xFF;
    psp_ret((c << 24) | (S.cmd[c] & 0xFFFFFFu));
}

void pes6_ge_init(void) {
    memset(&S, 0, sizeof S);
    memset(g_list, 0, sizeof g_list);
    memset(&g_stats, 0, sizeof g_stats);
    /* Power-on state a game may rely on without setting it. */
    S.cmd[C_MATAMBIENT] = 0xFFFFFF;
    S.cmd[C_MATALPHA] = 0xFF;
    S.cmd[C_SCISSOR2] = (271u << 10) | 479u;
    S.cmd[C_FBW] = 512;
    S.cmd[C_TEXSCALEU] = S.cmd[C_TEXSCALEV] = 0x3F8000;      /* 1.0f >> 8 */
    S.world[0] = S.world[4] = S.world[8] = 1.0f;
    S.view[0] = S.view[4] = S.view[8] = 1.0f;
    S.proj[0] = S.proj[5] = S.proj[10] = S.proj[15] = 1.0f;

    raster_threads_init();
    const char *cull = getenv("PES6_GE_CULL");
    g_cull_mode = cull && *cull ? atoi(cull) : 0;
    const char *zf = getenv("PES6_GE_ZFAIL");
    g_zfail_log = zf && *zf ? atol(zf) : 0;
    const char *nd = getenv("PES6_GE_NODRAW");
    g_nodraw = nd && *nd && *nd != '0';
    const char *noz = getenv("PES6_GE_NOZ");
    g_no_ztest = noz && *noz && *noz != '0';
    const char *dbg = getenv("PES6_GE_DEBUG");
    if (dbg && *dbg) {
        char *end;
        g_debug_prims = strtol(dbg, &end, 10);
        if (*end == ',') g_debug_skip = strtoull(end + 1, NULL, 10);
        const char *at = getenv("PES6_GE_DEBUG_AT");
        if (at) g_debug_at = strtoull(at, NULL, 10);
    }

    psp_hle_register(0xAB49E76A, "sceGe_user", "sceGeListEnQueue",         hle_ListEnQueue);
    psp_hle_register(0x1C0D95A6, "sceGe_user", "sceGeListEnQueueHead",     hle_ListEnQueue);
    psp_hle_register(0xE0D68148, "sceGe_user", "sceGeListUpdateStallAddr", hle_ListUpdateStallAddr);
    psp_hle_register(0x03444EB4, "sceGe_user", "sceGeListSync",            hle_Sync);
    psp_hle_register(0xB287BD61, "sceGe_user", "sceGeDrawSync",            hle_Sync);
    psp_hle_register(0xA4FC06A4, "sceGe_user", "sceGeSetCallback",         hle_SetCallback);
    psp_hle_register(0x05DB22CE, "sceGe_user", "sceGeUnsetCallback",       hle_UnsetCallback);
    psp_hle_register(0xDC93CFEF, "sceGe_user", "sceGeGetCmd",              hle_GetCmd);
    psp_hook_camera_set_view = camera_set_view_hook;
}

const pes6_ge_stats *pes6_ge_get_stats(void) { return &g_stats; }
int      pes6_ge_fb_format(void) { ge_drain(); return (int)(S.cmd[C_FBFORMAT] & 3); }
uint32_t pes6_ge_fb_stride(void) { ge_drain(); return S.cmd[C_FBW] & 0xFFFF; }

void pes6_ge_report(FILE *out) {
    ge_drain();
    static const char *PRIM[8] = { "points", "lines", "line-strip", "triangles",
                                   "tri-strip", "tri-fan", "sprites", "?" };
    fprintf(out, "ge: %llu lists, %llu commands, %llu prims (%llu textured), %llu vertices, %llu pixels, %llu transfers\n",
            (unsigned long long)g_stats.lists, (unsigned long long)g_stats.commands,
            (unsigned long long)g_stats.prims, (unsigned long long)g_stats.textured_prims,
            (unsigned long long)g_stats.vertices, (unsigned long long)g_stats.pixels,
            (unsigned long long)g_stats.transfers);
    fprintf(out, "ge texture memo: %llu reused, %llu resolved\n", (unsigned long long)g_tex_memo_hits,
            (unsigned long long)g_tex_memo_miss);
    if (getenv("PES6_GE_OPHIST")) {              /* which commands the game actually uses */
        fprintf(out, "ge opcodes:");
        for (int i = 0; i < 256; i++)
            if (g_ophist[i]) fprintf(out, " %02X=%llu", i, (unsigned long long)g_ophist[i]);
        fprintf(out, "\n");
    }
#ifdef PES6_HAVE_GL
    gl_report(out);
#endif
    fprintf(out, "ge prims:");
    for (int i = 0; i < 7; i++)
        if (g_stats.prims_by_type[i])
            fprintf(out, " %s=%llu", PRIM[i], (unsigned long long)g_stats.prims_by_type[i]);
    fprintf(out, "  (not drawn: %llu)\n", (unsigned long long)g_stats.skipped_prims);
    fprintf(out, "ge depth: zb=0x%08X stride=%u test=%u func=%u write=%u  clearmode=0x%X  minz=%u maxz=%u\n",
            vram_addr(((S.cmd[C_ZBW] & 0xFF0000u) << 8) | S.cmd[C_ZBP]), S.cmd[C_ZBW] & 0xFFFF,
            S.cmd[C_ZTESTENABLE] & 1, S.cmd[C_ZTEST] & 7, !(S.cmd[C_ZWRITEDISABLE] & 1),
            S.cmd[C_CLEARMODE], S.cmd[0xD6], S.cmd[0xD7]);
    fprintf(out, "ge target: fb=0x%08X stride=%u fmt=%u  tex=0x%08X %ux%u fmt=%u%s\n",
            vram_addr(((S.cmd[C_FBW] & 0xFF0000u) << 8) | S.cmd[C_FBP]), S.cmd[C_FBW] & 0xFFFF,
            S.cmd[C_FBFORMAT] & 3, ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0],
            1u << (S.cmd[C_TEXSIZE0] & 0xF), 1u << ((S.cmd[C_TEXSIZE0] >> 8) & 0xF),
            S.cmd[C_TEXFORMAT] & 0xF, (S.cmd[C_TEXMODE] & 1) ? " swizzled" : "");
}

/* Raw little-endian 16-bit depth buffer, 480x272, for offline inspection. */
int pes6_ge_capture_depth(const char *path) {
    ge_drain();
    uint32_t stride = S.cmd[C_ZBW] & 0xFFFF;
    const uint8_t *zb = (const uint8_t *)psp_mem_ptr(
        vram_addr(((S.cmd[C_ZBW] & 0xFF0000u) << 8) | S.cmd[C_ZBP]), stride * 272u * 2u);
    if (!zb || !stride) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    for (uint32_t y = 0; y < 272; y++) fwrite(zb + y * stride * 2, 2, 480, f);
    fclose(f);
    return 0;
}

static int read_rgba_here(uint32_t *out, uint32_t addr, uint32_t stride, int format) {
#ifdef PES6_HAVE_GL
    if (gl_read_rgba(out, addr) == 0) return 0;      /* the GPU holds this buffer */
#endif
    if (!stride) stride = 512;
    const uint32_t bpp = format == 3 ? 4 : 2;
    const uint8_t *fb = (const uint8_t *)psp_mem_ptr(vram_addr(addr), stride * 272u * bpp);
    if (!fb) return -1;
    for (uint32_t y = 0; y < 272; y++) {
        if (format == 3) {
            memcpy(out + y * 480, fb + y * stride * 4, 480 * 4);
        } else {
            const uint8_t *row = fb + y * stride * 2;
            for (uint32_t x = 0; x < 480; x++) {
                uint16_t v;
                memcpy(&v, row + x * 2, 2);
                out[y * 480 + x] = from16(format, v);
            }
        }
    }
    return 0;
}

static int capture_here(const char *path, uint32_t addr, uint32_t stride, int format) {
#ifdef PES6_HAVE_GL
    {
        if (getenv("PES6_CAPTURE_FULL") && gl_capture_full(path, addr) == 0) return 0;
        static uint32_t img[1024 * 272];
        int w = 480;
        if (gl_read_rgba_w(img, addr, &w) == 0) {      /* the whole frame, wider in widescreen (docs/31) */
            FILE *gf = fopen(path, "wb");
            if (!gf) return -1;
            fprintf(gf, "P6\n%d 272\n255\n", w);
            for (int i = 0; i < w * 272; i++) fwrite(&img[i], 1, 3, gf);
            fclose(gf);
            return 0;
        }
    }
#endif
    if (!stride) stride = 512;
    const uint32_t bpp = format == 3 ? 4 : 2;
    const uint8_t *fb = (const uint8_t *)psp_mem_ptr(vram_addr(addr), stride * 272u * bpp);
    if (!fb) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n480 272\n255\n");
    for (uint32_t y = 0; y < 272; y++) {
        for (uint32_t x = 0; x < 480; x++) {
            uint32_t c;
            if (format == 3) memcpy(&c, fb + (y * stride + x) * 4, 4);
            else {
                uint16_t v;
                memcpy(&v, fb + (y * stride + x) * 2, 2);
                c = from16(format, v);
            }
            const unsigned char rgb[3] = { (unsigned char)CR(c), (unsigned char)CG(c), (unsigned char)CB(c) };
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
    return 0;
}

/* The GPU's pictures can only be read from the thread that owns GL, after what's queued. */
static struct { const char *path; uint32_t *out, addr, stride; int format, rc; } g_read;
static void read_job(void) { g_read.rc = read_rgba_here(g_read.out, g_read.addr, g_read.stride, g_read.format); }
static void capture_job(void) { g_read.rc = capture_here(g_read.path, g_read.addr, g_read.stride, g_read.format); }

int pes6_ge_read_rgba(uint32_t *out, uint32_t addr, uint32_t stride, int format) {
    if (!ge_elsewhere()) return read_rgba_here(out, addr, stride, format);
    g_read.out = out; g_read.addr = addr; g_read.stride = stride; g_read.format = format;
    pes6_ge_call(read_job);
    return g_read.rc;
}

int pes6_ge_capture(const char *path, uint32_t addr, uint32_t stride, int format) {
    if (!ge_elsewhere()) return capture_here(path, addr, stride, format);
    g_read.path = path; g_read.addr = addr; g_read.stride = stride; g_read.format = format;
    pes6_ge_call(capture_job);
    return g_read.rc;
}

#include "ge_rec.c"
