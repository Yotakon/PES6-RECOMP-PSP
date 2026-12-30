/* Banco de prueba del menu previo: dibuja una pagina a un PPM sin abrir el juego.
 *   gcc -O1 -Iruntime/common tools/launcher_shot.c runtime/common/launcher.c runtime/common/settings.c \
 *       -lm -o build/launcher_shot && build/launcher_shot out.ppm [pagina] [escala] [categoria] [seleccion] [mando]
 * SCREEN=2400x1080 da al lienzo la forma de esa pantalla. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "launcher.h"
#include "lang.h"
#include "online.h"
#include "patch.h"

int pes6_lang = PES6_LANG_ES;
int pes6_online_active(void) { return 0; }
void pes6_online_create(const char *a, const char *b) { (void)a;(void)b; }
void pes6_online_get(pes6_online_view *o) { memset(o, 0, sizeof *o); }
void pes6_online_join(const char *a, const char *b) { (void)a;(void)b; }
void pes6_online_leave(void) {}
void pes6_online_refresh(void) {}
void pes6_online_set_identity(const char *a, int b, const char *c) { (void)a;(void)b;(void)c; }
int pes6_online_start(const char *a, const char *b, int c, const char *d) { (void)a;(void)b;(void)c;(void)d; return 0; }
void pes6_patch_clean(const char *a) { (void)a; }
int pes6_patch_delete(const char *a, const char *b) { (void)a;(void)b; return 0; }
int pes6_patch_list(const char *a, pes6_patch *o, int m) { (void)a;(void)o;(void)m; return 0; }
int pes6_versions_list(const char *a, pes6_version *o, int m) { (void)a;(void)o;(void)m; return 0; }
int pes6_version_find(const pes6_version *v, int n, const char *id) { (void)v;(void)n;(void)id; return -1; }

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "launcher.ppm";
    const int page = argc > 2 ? atoi(argv[2]) : 0;
    const int k = argc > 3 ? atoi(argv[3]) : 3;
    pes6_settings s;
    pes6_settings_load(&s, "/nonexistent");
    pes6_launcher l;
    memset(&l, 0, sizeof l);
    static const pes6_version one = { .id = "original", .title = "PES 6 (original)" };
    pes6_launcher_init(&l, &one, 1, 0, &s, 1);
    pes6_launcher_set_online(&l);                        /* como en la app */
    if (getenv("ROOT")) pes6_launcher_set_root(&l, getenv("ROOT"));
    l.page = page;
    if (argc > 4) l.cat = atoi(argv[4]);                 /* page 0: 0 the hub, 1..7 a category */
    if (argc > 5) { if (l.cat) l.sel = atoi(argv[5]); else l.hub_sel = atoi(argv[5]); }
    snprintf(l.pad_name, sizeof l.pad_name, "%s", argc > 6 ? argv[6] : "");
    if (getenv("NOTICE")) pes6_launcher_notice(&l, atoi(getenv("NOTICE")), getenv("NTITLE"), getenv("NBODY"));
    int sw = 480, sh = 272, w, h;
    if (getenv("SCREEN")) sscanf(getenv("SCREEN"), "%dx%d", &sw, &sh);
    pes6_launcher_scale_for(sw, sh);
    if (getenv("UPD")) pes6_launcher_set_update(&l, "Nueva beta", "- Prueba");
    /* TAPS="x,y x,y": toques en unidades del lienzo (272 de alto), uno detras de otro. */
    pes6_launcher_image_size(1, &w, &h);
    for (const char *t = getenv("TAPS"); t && *t; ) {
        float x, y; int used = 0;
        if (sscanf(t, "%f,%f %n", &x, &y, &used) < 2) break;
        t += used;
        const int r = pes6_launcher_update(&l, 0, 1, x / w, y / h);
        fprintf(stderr, "tap %g,%g -> %d page=%d cat=%d sel=%d hub=%d notice=%d channel=%d\n", x, y, r, l.page, l.cat, l.sel, l.hub_sel, l.notice, s.channel);
    }
    pes6_launcher_image_size(k, &w, &h);
    /* PAD="u d l r x": el mando, una pulsacion por letra. */
    for (const char *p = getenv("PAD"); p && *p; p++) {
        const uint32_t b = *p == 'u' ? 0x10 : *p == 'r' ? 0x20 : *p == 'd' ? 0x40 : *p == 'l' ? 0x80 : *p == 'x' ? 0x4000 : 0;
        if (!b) continue;
        pes6_launcher_update(&l, b, 0, 0, 0);
        pes6_launcher_update(&l, 0, 0, 0, 0);
        fprintf(stderr, "%c -> page=%d cat=%d hub=%d\n", *p, l.page, l.cat, l.hub_sel);
    }
    uint32_t *px = calloc((size_t)w * h, 4);
    pes6_launcher_draw(&l, px, k);
    FILE *f = fopen(out, "wb");
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        const unsigned char c[3] = { px[i] & 255, (px[i] >> 8) & 255, (px[i] >> 16) & 255 };
        fwrite(c, 1, 3, f);
    }
    fclose(f);
    return 0;
}
