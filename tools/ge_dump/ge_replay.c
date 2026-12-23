/* ge_replay <volcado.bin> <salida.ppm>: reproduce un volcado GE de PPSSPP (descomprimido con
 * ppdmp2bin.py) o una captura del propio port (ge.p6gd, ge_rec.c) en el GE del port. Con PES6_HAVE_GL, PES6_USE_VK y
 * PES6_VK_HEADLESS dibuja con Vulkan sin ventana; sin ellos, con el rasterizador de software.
 * Los volcados llevan datos del juego: no se versionan ni se publican. */
#include "ge.c"
#include "psprecomp/hle.h"
#if defined(PES6_HAVE_GL) && !defined(PES6_USE_VK)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif
/* Del codigo recompilado del juego, que el reproductor no enlaza (gancho de camara de ge.c). */
void (*psp_hook_camera_set_view)(void);
void psp_orig_camera_set_view(void) {}
void pes6_p6mbody_set_view(const float view[16]) { (void)view; }   /* los cuerpos vienen en el volcado */
#define valid inner_valid
#include "inner.c"   /* mesh_draw saca de aqui el color de la manga */
#undef valid
#define LIST_AT 0x08900000u
#define DATA_AT 0x09000000u
static uint32_t g_data = DATA_AT, g_words[1<<18], g_n;
static void w(uint32_t op, uint32_t arg) { g_words[g_n++] = op << 24 | (arg & 0xFFFFFF); }
static void run(void) {
    if (!g_n) return;
    w(0x0F, 0); w(0x0C, 0);                       /* FINISH, END */
    memcpy(psp_mem_ptr(LIST_AT, g_n * 4), g_words, g_n * 4);
    list_run_new(LIST_AT, 0, 1);
    g_n = 0;
}
static uint32_t put(const uint8_t *p, uint32_t sz) {
    if (g_data + sz > 0x09F00000u) { run(); g_data = DATA_AT; }
    uint32_t at = g_data; memcpy(psp_mem_ptr(at, sz), p, sz); g_data += (sz + 31) & ~15u; return at;
}
#if defined(PES6_HAVE_GL) && !defined(PES6_USE_VK)
/* An OpenGL ES 3 context with no window (Mesa's surfaceless platform). */
static int gl_context(void) {
    PFNEGLGETPLATFORMDISPLAYEXTPROC get = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay d = get ? get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL) : EGL_NO_DISPLAY;
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API)) return -1;
    const EGLint ca[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    EGLContext x = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
    return x != EGL_NO_CONTEXT && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, x) ? 0 : -1;
}
static int gl_capture(const char *path, uint32_t addr) {
    gl_flush();
    gl_target *t = gl_find_target(addr, 0);
    if (!t) { fprintf(stderr, "ge_replay: nothing was drawn at %08X\n", addr); return 1; }
    static uint8_t px[480 * 272 * 4];
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glReadPixels(0, 0, 480, 272, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (glGetError() != GL_NO_ERROR) fprintf(stderr, "ge_replay: GL error\n");
    FILE *o = fopen(path, "wb");
    if (!o) return 1;
    fprintf(o, "P6\n480 272\n255\n");
    for (int y = 271; y >= 0; y--)                 /* GL's rows go up */
        for (int x = 0; x < 480; x++) fwrite(px + (y * 480 + x) * 4, 1, 3, o);
    fclose(o);
    return 0;
}
#endif
#ifdef PES6_USE_VK
/* The Vulkan target of the displayed buffer, as a PPM. */
static int vk_capture(const char *path, uint32_t addr) {
    gl_flush();
    vkQueueWaitIdle(G.queue);
    gl_target *t = gl_find_target(addr, 0);
    if (!t) { fprintf(stderr, "ge_replay: nothing was drawn at %08X\n", addr); return 1; }
    VkBuffer b; VkDeviceMemory m; void *map = NULL;
    if (vk_make_buffer((VkDeviceSize)t->w * t->h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &b, &m, &map) != 0) return 1;
    VkCommandBuffer cb = vk_once_begin();
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy r = { 0 };
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; r.imageSubresource.layerCount = 1;
    r.imageExtent.width = (uint32_t)t->w; r.imageExtent.height = (uint32_t)t->h; r.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b, 1, &r);
    vk_once_end(cb);
    FILE *o = fopen(path, "wb");
    if (!o) return 1;
    fprintf(o, "P6\n%d %d\n255\n", t->w, t->h);
    for (int i = 0; i < t->w * t->h; i++) fwrite((const uint8_t *)map + i * 4, 1, 3, o);
    fclose(o);
    return 0;
}
#endif
static int backend_on(void) {
#ifdef PES6_USE_VK
    return pes6_ge_gl_enable(1) != 0;
#elif defined(PES6_HAVE_GL)
    if (gl_context() != 0 || pes6_ge_gl_enable(1) != 0) { fprintf(stderr, "ge_replay: no GL\n"); return 1; }
    return 0;
#else
    return 0;
#endif
}
static int g_full;
static int out_picture(const char *path, uint32_t addr, uint32_t stride, int format) {
#ifdef PES6_HAVE_GL
    if (g_full && gl_capture_full(path, addr) == 0) return 0;     /* captura del port: resolucion y ancho del equipo */
#endif
#ifdef PES6_USE_VK
    (void)stride; (void)format;
    return vk_capture(path, addr);
#elif defined(PES6_HAVE_GL)
    (void)stride; (void)format;
    return gl_capture(path, addr);
#else
    return pes6_ge_capture(path, addr, stride, format);
#endif
}
int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "uso: ge_replay <volcado.bin> <salida.ppm>\n"); return 2; }
    char magic[2] = { 0 };
    FILE *f = fopen(argv[1], "rb");
    if (!f || fread(magic, 1, 2, f) != 2) { fprintf(stderr, "ge_replay: no se puede leer %s\n", argv[1]); return 1; }
    if ((uint8_t)magic[0] == 0x1F && (uint8_t)magic[1] == 0x8B) {     /* captura del port (ge.p6gd, ge_rec.c) */
        fclose(f);
        psp_mem_init(); psp_hle_init(); pes6_ge_init();
        if (backend_on() != 0) return 1;
        uint32_t show[3];
        g_full = 1;
        if (pes6_ge_rec_replay(argv[1], show) != 0) { fprintf(stderr, "ge_replay: captura incompleta\n"); return 1; }
        fprintf(stderr, "display %08X stride %u fmt %u\n", show[0], show[1], show[2]);
        pes6_ge_report(stderr);
        return out_picture(argv[2], show[0], show[1], (int)show[2]);
    }
    rewind(f); fseek(f, 0, SEEK_END); long len = ftell(f); rewind(f);
    uint8_t *d = malloc(len); if (fread(d, 1, len, f) != (size_t)len) return 1;
    uint32_t nc, nb; memcpy(&nc, d, 4); memcpy(&nb, d + 4, 4);
    const uint8_t *C = d + 8, *B = C + nc * 9;
    psp_mem_init(); psp_hle_init(); pes6_ge_init();
    if (backend_on() != 0) return 1;
    if (getenv("PES6_REC")) { pes6_ge_rec_request(getenv("PES6_REC")); pes6_ge_rec_frame(0, 0, 0); }
    uint32_t bufw[8] = {0}, memdest = 0, daddr = 0, dstride = 512, dfmt = 3;
    for (uint32_t i = 0; i < nc; i++) {
        int t = C[i * 9]; uint32_t sz, p; memcpy(&sz, C + i * 9 + 1, 4); memcpy(&p, C + i * 9 + 5, 4);
        const uint8_t *s = B + p;
        if (t == 0) {                              /* INIT: contexto = lista de comandos desde la palabra 17 */
            const uint32_t *c = (const uint32_t *)s + 17;
            for (uint32_t k = 0; k + 17 < sz / 4 && (c[k] >> 24) != 0x0C; k++) {
                uint32_t op = c[k] >> 24;
                if ((op >= 0x04 && op <= 0x0F) || op == 0xC4 || op == 0xEA || op == 0x10 || op == 0x13 || op == 0x14) continue;
                g_words[g_n++] = c[k];
                if (op >= 0xA8 && op <= 0xAF) bufw[op - 0xA8] = c[k] & 0xFFFF;
            }
            run();
        } else if (t == 1) {
            for (uint32_t k = 0; k < sz / 4; k++) {
                uint32_t v; memcpy(&v, s + 4 * k, 4); uint32_t op = v >> 24;
                if (op == 0x0C || op == 0x0F || op == 0x08 || op == 0x09 || op == 0x0A || op == 0x0B || op == 0x13 || op == 0x14) continue;
                if (op >= 0xA8 && op <= 0xAF) bufw[op - 0xA8] = v & 0xFFFF;
                g_words[g_n++] = v;
            }
        } else if (t == 2 || t == 3) { uint32_t a = put(s, sz); w(0x10, a >> 8); w(t == 2 ? 0x01 : 0x02, a); }
        else if (t == 4) { uint32_t a = put(s, sz); w(0xB1, a >> 8); w(0xB0, a); }
        else if (t == 5) { uint32_t a = put(s, sz); w(0xB2, a); }
        else if (t == 6) { run(); uint32_t m[3]; memcpy(m, s, 12); memset(psp_mem_ptr(m[0], m[2]), (int)m[1], m[2]); }
        else if (t == 7) { memcpy(&memdest, s, 4); }
        else if (t == 8) { run(); memcpy(psp_mem_ptr(memdest, sz), s, sz); }
        else if (t == 9) { memcpy(&daddr, s, 4); memcpy(&dstride, s + 4, 4); memcpy(&dfmt, s + 8, 4); }
        else if (t >= 0x10 && t < 0x18) { int n = t - 0x10; uint32_t a = put(s, sz); w(0xA0 + n, a); w(0xA8 + n, ((a >> 8) & 0xFF0000) | bufw[n]); }
        else if (t >= 0x18) {                       /* textura leida de VRAM: {addr, bufw, flags, pad} + pixeles */
            run(); uint32_t h[4]; memcpy(h, s, 16); int n = t - 0x18;
            if (!(h[2] & 2)) memcpy(psp_mem_ptr(h[0], sz - 16), s + 16, sz - 16);
            w(0xA0 + n, h[0]); w(0xA8 + n, ((h[0] >> 8) & 0xFF0000) | h[1]);
        }
        if (g_n > 200000) run();
    }
    run();
    fprintf(stderr, "display %08X stride %u fmt %u\n", daddr, dstride, dfmt);
    pes6_ge_report(stderr);
    if (getenv("PES6_REC")) {                 /* la captura abarca dos fotogramas: el segundo, vacio */
        pes6_ge_rec_frame(daddr, dstride, (int)dfmt);
        w(0x00, 0); run();
        pes6_ge_rec_frame(daddr, dstride, (int)dfmt);
    }
    return out_picture(argv[2], daddr, dstride, (int)dfmt);
}
