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
int pes6_bank_delete(const char *a) { (void)a; return 0; }
int pes6_bank_installed(const char *a, char *b, int c, char *d, int e, char *f, int g) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g; return -1; }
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
    l.page = page;
    if (getenv("DRV")) { s.gfx = GFX_VK; snprintf(s.vk_driver, sizeof s.vk_driver, "turnip-b"); pes6_launcher_set_drivers(&l, getenv("DRV")); }
    if (argc > 4) l.cat = atoi(argv[4]);                 /* page 0: 0 the hub, 1..7 a category */
    if (argc > 5) { if (l.cat) l.sel = atoi(argv[5]); else l.hub_sel = atoi(argv[5]); }
    snprintf(l.pad_name, sizeof l.pad_name, "%s", argc > 6 ? argv[6] : "");
    if (getenv("NOTICE")) pes6_launcher_notice(&l, atoi(getenv("NOTICE")), getenv("NTITLE"), getenv("NBODY"));
    int sw = 480, sh = 272, w, h;
    if (getenv("SCREEN")) sscanf(getenv("SCREEN"), "%dx%d", &sw, &sh);
    pes6_launcher_scale_for(sw, sh);
    pes6_launcher_image_size(k, &w, &h);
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
