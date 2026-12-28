/* PES6PORT -- estadios de los mods (PSP) y estadios nativos P6M (docs/58, docs/P6M_FORMAT.md).
 *
 * Los estadios PS2 convertidos offline a `stadium_XX_slotNN.p6m` se indexan en assets.c
 * (<raiz>/assets/stadiums o PES6_ASSETS). Al elegirlos, el juego recibe un 9583 minimo
 * (bloques 0/1/2 vacios: no carga texturas ni modelos del estadio de la PSP) y el GE dibuja
 * las mallas P6M (p6mesh.c) con la camara de la escena. Si no se puede preparar el minimo,
 * se restaura el 9583 original y se ocultan sus primitivas VTYPE 0x19E. Los mods PSP
 * stad1_main.bin siguen sirviendose como 9583 suelto (paquete 55 a ceros).
 *
 * The match's stadium comes out of entry 55 of 0_text.afs, a package of 835 584 bytes holding
 * 9581-9584 among others, and the EBOOT's table at 0x089B1754 says which of those each match
 * takes. As pes6-kitserver does (PES-PSP): the package is served as zeros, so the game reads the
 * loose entry, the chosen mod is served as 9583 and the table points all four at it. Para un
 * estadio nativo P6PAK se sirve un 9583 minimo (sin mallas ni texturas de la PSP, con los
 * bloques de clima/camara del original) y el GE sustituye la escena.
 */
#include "stadiums.h"

#include "assets.h"
#include "ge.h"
#include "kserv.h"
#include "p6mesh.h"
#include "stadiums_ps2tex.h"

#include "weather.h"
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define PACK_ENTRY 55
#define LOOSE_ENTRY 9583
#define VLBN(i)    (0x00C00000u + (uint32_t)(i) * 0x400u)
#define PACK_BYTES 835584u
#define TABLE_ADDR 0x089B1754u
#define ID_9583    0x0001256Fu
#define MAX_STADIUMS 80
#define AFS_PATH "PSP_GAME/USRDIR/0_text.afs"
#define MIN_ENTRY_SLOT (MAX_STADIUMS + 1)

static const char *const STAD_NAMES[36] = {
    "Club House", "San Siro", "Catalonia Stadium", "Highbury", "Orange Arena", "Stade Louis II",
    "Old Trafford", "Nakhon Ratchasima", "Estadio Gran Chaco", "Cuito Cuanavale", "Amerigo Atlantis",
    "Delle Alpi", "Stadio Olimpico", "Stadio Ennio Tardini", "Red Cauldron", "Lutecia Park",
    "Massilia Stadium", "Santiago Bernabeu", "Borussia Stadion", "Stockholm Arena", "Magpie Park",
    "Rotterdam Stadion", "Blautraum Stadion", "Diamond Stadium", "Hauptstadtstadion", "Riazor",
    "Estadio Palo", "Nangsoh Stadium", "Kanji Dome", "Dietro Monte Stadium", "Porto Folio",
    "Queens land Park", "Haze Hills", "Kusunoki-Mihama Stadium", "Occhio Del Mar", "Ayase-Nakano Stadium"
};

typedef struct {
    char name[96];
    char file[800];
    int kind;                    /* 0 mod PSP, 3 estadio nativo P6M */
    int ps2idx;                  /* indice PS2 (0..35) de las mallas P6M */
    uint32_t len;                /* 0: no cargado aun */
} stad;

static struct {
    char root[600];
    stad st[MAX_STADIUMS];
    int n, sel, applied;         /* -1: the game's own */
    int weather;                 /* clima del partido para las texturas dinamicas (0/1/2) */
} S = { .sel = -1, .applied = -1 };

static uint32_t minimal_len;     /* 9583 minimo servido en MIN_ENTRY_SLOT (0: no preparado) */
static int minimal_kind = -1;    /* clima con el que se construyo (0 claro, 1 lluvia, 2 nieve) */
static uint32_t *swap_net[3], *swap_net2[3];   /* texeles 0xAABBGGRR por clima (red 0x274f/0x274e) */

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* Contenedor {n, 8, offsets[n]} vacio (todas las ranuras a 0), alineado a 16. */
static uint8_t *make_empty_sub(uint32_t n, size_t *out_len) {
    size_t len = 8 + 4 * (size_t)n;
    len = (len + 15u) & ~(size_t)15u;
    uint8_t *p = (uint8_t *)calloc(1, len);
    if (!p) return NULL;
    put32(p, n);
    put32(p + 4, 8);
    *out_len = len;
    return p;
}

/* Contenedor de texturas/modelos del bloque (n ranuras) conservando solo las ranuras indicadas
 * del original y sustituyendo las que se indiquen en rep[] (red 0x274e/0x274f y banderin 0x2750).
 * Se rearma el contenedor con el mismo numero de ranuras; las demas siguen vacias. */
typedef struct {
    uint32_t slot;
    const uint8_t *data;
    size_t len;
} keep_tex;

static uint8_t *make_keep_sub(uint32_t nslots, const uint8_t *zblock, size_t zlen,
                              const uint32_t *keep, int nkeep,
                              const keep_tex *rep, int nrep, size_t *out_len) {
    if (!zblock || zlen < 0x20) return NULL;
    const uint32_t comp = le32(zblock + 4), dec = le32(zblock + 8);
    if (!dec || dec > 4u * 1024u * 1024u || comp > zlen - 0x20) return NULL;
    uint8_t *raw = (uint8_t *)malloc(dec);
    if (!raw) return NULL;
    uLongf dlen = (uLongf)dec;
    if (uncompress(raw, &dlen, zblock + 0x20, comp) != Z_OK || dlen < 8 + 4u * nslots) {
        free(raw);
        return NULL;
    }
    const uint32_t n = le32(raw);
    if (n != nslots) { free(raw); return NULL; }
    if (nkeep > 8) nkeep = 8;
    const uint8_t *src[8] = { 0 };
    size_t len[8] = { 0 };
    for (int k = 0; k < nkeep; k++) {
        const uint32_t i = keep[k];
        for (int r = 0; r < nrep; r++) {
            if (rep[r].slot == i && rep[r].data && rep[r].len) {
                src[k] = rep[r].data;
                len[k] = rep[r].len;
                break;
            }
        }
        if (src[k] || i >= n) continue;
        const uint32_t o = le32(raw + 8 + 4u * i);
        if (!o || o < 8 + 4u * n || o >= dlen) continue;
        uint32_t end = (uint32_t)dlen;
        for (uint32_t j = 0; j < n; j++) {
            const uint32_t q = le32(raw + 8 + 4u * j);
            if (q > o && q < end) end = q;
        }
        src[k] = raw + o;
        len[k] = end - o;
    }
    size_t need = 8 + 4u * (size_t)n;
    need = (need + 15u) & ~(size_t)15u;
    for (int k = 0; k < nkeep; k++) need += (len[k] + 15u) & ~(size_t)15u;
    uint8_t *out = (uint8_t *)calloc(1, need);
    if (!out) { free(raw); return NULL; }
    put32(out, n);
    put32(out + 4, 8);
    size_t cur = (8 + 4u * (size_t)n + 15u) & ~(size_t)15u;
    for (int k = 0; k < nkeep; k++) {
        if (!len[k] || !src[k]) continue;
        put32(out + 8 + 4u * keep[k], (uint32_t)cur);
        memcpy(out + cur, src[k], len[k]);
        cur += (len[k] + 15u) & ~(size_t)15u;
    }
    free(raw);
    *out_len = cur;
    return out;
}

/* Bloque comprimido como los del estadio: cabecera de 0x20 (00 06 01 00, comprimido, descomprimido) + zlib, a 16. */
static uint8_t *make_zblock(const uint8_t *src, size_t srclen, size_t *out_len) {
    uLongf clen = compressBound((uLong)srclen);
    uint8_t *b = (uint8_t *)calloc(1, 0x20 + (size_t)clen + 16);
    if (!b) return NULL;
    b[1] = 6;
    b[2] = 1;
    if (compress2(b + 0x20, &clen, src, (uLong)srclen, 9) != Z_OK) { free(b); return NULL; }
    put32(b + 4, (uint32_t)clen);
    put32(b + 8, (uint32_t)srclen);
    *out_len = (0x20 + (size_t)clen + 15u) & ~(size_t)15u;
    return b;
}

/* Copia una textura PSP y aplica el tinte fijo de clima del juego PS2 a su paleta RGB:
 * claro (250,240,240)/256, lluvia (200,200,200)/256, nieve (40,120,60)/256; el alfa no cambia.
 * Son los factores exactos que el juego PS2 aplica a las paletas 0x2a94/0x2a95 (red 0x274f y
 * 0x274e): (canal * k) >> 8 con truncamiento, sin aproximaciones. */
static uint8_t *make_tinted_tex(const uint8_t *base, size_t len, size_t ncolors,
                                unsigned kr, unsigned kg, unsigned kb) {
    uint8_t *t = (uint8_t *)malloc(len);
    if (!t) return NULL;
    memcpy(t, base, len);
    if (0x40u + 4u * ncolors > len) { free(t); return NULL; }
    for (size_t i = 0; i < ncolors; i++) {
        uint8_t *p = t + 0x40 + 4u * i;
        p[0] = (uint8_t)(((unsigned)p[0] * kr) >> 8);
        p[1] = (uint8_t)(((unsigned)p[1] * kg) >> 8);
        p[2] = (uint8_t)(((unsigned)p[2] * kb) >> 8);
    }
    return t;
}

/* Factores fijos por clima de las paletas PS2 0x2a94/0x2a95 (red 0x274f/0x274e):
 * (canal * k) >> 8, como en los savestates/GS dump del juego. */
static const unsigned k_tint[3][3] = {
    { 250, 240, 240 },              /* dia despejado */
    { 200, 200, 200 },              /* lluvia */
    { 40, 120, 60 },                /* nieve (red verde, como PS2) */
};

/* Decodifica una textura PSP 8 bits (paleta 0x40 + indices swizzle 16x8 en 0x440) a texeles
 * lineales 0xAABBGGRR con la paleta tintada del clima; es lo que muestrea el GE para la red
 * (mismos texeles que usa el hash FNV de nombre PES6_PS2_NET_NAMES/NET2_NAMES). */
static void swap_decode_psp8(const uint8_t *t, int w, int h, const unsigned k[3], uint32_t *out) {
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) {
        const uint8_t *p = t + 0x40 + 4 * i;
        pal[i] = (uint32_t)(((unsigned)p[0] * k[0]) >> 8) |
                 (uint32_t)(((unsigned)p[1] * k[1]) >> 8) << 8 |
                 (uint32_t)(((unsigned)p[2] * k[2]) >> 8) << 16 |
                 (uint32_t)p[3] << 24;
    }
    const uint8_t *d = t + 0x440;
    size_t o = 0;
    for (int by = 0; by < h; by += 8)
        for (int bx = 0; bx < w; bx += 16)
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 16; x++)
                    out[(size_t)(by + y) * w + bx + x] = pal[d[o++]];
}

#define NET_LEN  (sizeof PES6_PS2_NET_TEX)
#define NET2_LEN (sizeof PES6_PS2_NET2_TEX)
#define FLAG_LEN (sizeof PES6_PS2_FLAG_TEX)
static uint8_t net_pak[sizeof PES6_PS2_NET_TEX + sizeof PES6_PS2_NET2_TEX + sizeof PES6_PS2_FLAG_TEX];
static const uint8_t *cur_net = PES6_PS2_NET_TEX, *cur_net2 = PES6_PS2_NET2_TEX, *cur_flag = PES6_PS2_FLAG_TEX;
static int cur_net_key = -1;             /* estadio*8+variante del paquete; -1: las incrustadas */
static void reset_swap(void);

/* Redes y banderin del estadio y variante elegidos; un .p6pak anterior sin ellas deja las
 * incrustadas (PS2 7609). */
static void select_nets(int ps2idx) {
    const int variant = (S.weather >= 0 && S.weather <= 2 ? S.weather : 0) + (pes6_weather_night() ? 3 : 0);
    const char *path;
    uint32_t off, size, crc;
    int key = -1;
    if (pes6_assets_net(ps2idx, variant, &path, &off, &size, &crc) && size == sizeof net_pak)
        key = ps2idx * 8 + variant;
    if (key == cur_net_key) return;
    if (key >= 0) {
        static uint8_t tmp[sizeof net_pak];
        FILE *f = fopen(path, "rb");
        const int ok = f && fseek(f, (long)off, SEEK_SET) == 0 && fread(tmp, 1, size, f) == size &&
                       (uint32_t)crc32(0L, tmp, (uInt)size) == crc;
        if (f) fclose(f);
        if (ok) memcpy(net_pak, tmp, sizeof net_pak);
        else key = -1;
    }
    cur_net_key = key;
    cur_net = key >= 0 ? net_pak : PES6_PS2_NET_TEX;
    cur_net2 = key >= 0 ? net_pak + NET_LEN : PES6_PS2_NET2_TEX;
    cur_flag = key >= 0 ? net_pak + NET_LEN + NET2_LEN : PES6_PS2_FLAG_TEX;
    reset_swap();
    fprintf(stderr, "[stadiums] redes: %s (estadio %d variante %d)\n",
            key >= 0 ? "del estadio" : "incrustadas", ps2idx, variant);
}

static int build_swap_textures(void) {
    static int built;
    if (built) return 1;
    int ok = 1;
    for (int k = 0; k < 3 && ok; k++) {
        swap_net[k] = (uint32_t *)malloc(64 * 64 * sizeof(uint32_t));
        swap_net2[k] = (uint32_t *)malloc(128 * 128 * sizeof(uint32_t));
        if (!swap_net[k] || !swap_net2[k]) { ok = 0; break; }
        swap_decode_psp8(cur_net, 64, 64, k_tint[k], swap_net[k]);
        swap_decode_psp8(cur_net2, 128, 128, k_tint[k], swap_net2[k]);
    }
    if (!ok) {
        for (int k = 0; k < 3; k++) { free(swap_net[k]); free(swap_net2[k]); swap_net[k] = swap_net2[k] = NULL; }
        return 0;
    }
    built = 1;
    return 1;
}

/* Hook de textura del GE: las mallas dinamicas de red de PS2 se cargan del 9583 con la
 * textura base; aqui se sustituyen por los texeles lineales de la paleta del clima actual
 * (claro/lluvia/nieve), sin depender de cuando el juego lea el 9583. Se identifican por su
 * canal alfa (la silueta de la malla, que el tinte de clima no cambia) comparando los texeles
 * base que daria el GE, con cache por nombre FNV. */
typedef struct { uint64_t name; signed char which; signed char found; } swap_cache;
#define SWAP_CACHE 1024
static swap_cache swap_cache_tbl[SWAP_CACHE];

/* Con otras redes: vuelve a decodificarlas y olvida los nombres ya identificados. */
static void reset_swap(void) {
    if (swap_net[0] && swap_net2[0])
        for (int k = 0; k < 3; k++) {
            swap_decode_psp8(cur_net, 64, 64, k_tint[k], swap_net[k]);
            swap_decode_psp8(cur_net2, 128, 128, k_tint[k], swap_net2[k]);
        }
    memset(swap_cache_tbl, 0, sizeof swap_cache_tbl);
}

static int alpha_match(const uint32_t *a, const uint32_t *b, int n) {
    for (int i = 0; i < n; i++)
        if ((a[i] >> 24) != (b[i] >> 24)) return 0;
    return 1;
}

static const uint32_t *stadiums_swap(uint64_t name, int w, int h, uint32_t addr, const uint32_t *(*base)(void)) {
    (void)addr;
    if (!(w == 64 && h == 64) && !(w == 128 && h == 128)) return NULL;
    if (!swap_net[0] || !swap_net2[0]) return NULL;
    const uint32_t idx0 = (uint32_t)((name ^ (name >> 33)) * 2654435761ull) & (SWAP_CACHE - 1);
    swap_cache *ce = NULL, *slot = NULL;
    for (int i = 0; i < 16; i++) {
        swap_cache *e = &swap_cache_tbl[(idx0 + (uint32_t)i) & (SWAP_CACHE - 1)];
        if (e->found) {
            if (e->name == name) { ce = e; break; }
        } else if (!slot) slot = e;
    }
    if (!ce) {
        if (!slot) return NULL;
        int which = -1;
        const uint32_t *b = base ? base() : NULL;
        if (b) {
            if (w == 64 && h == 64)
                which = alpha_match(b, swap_net[0], 64 * 64) ? 0 : -1;
            else
                which = alpha_match(b, swap_net2[0], 128 * 128) ? 1 : -1;
        }
        slot->name = name;
        slot->which = (signed char)which;
        slot->found = 1;
        ce = slot;
        if (which >= 0) {
            static int said[3][2];
            int kind = S.weather;
            if (kind < 0 || kind > 2) kind = 0;
            if (!said[kind][which]) {
                said[kind][which] = 1;
                const uint32_t *out = which ? swap_net2[kind] : swap_net[kind];
                fprintf(stderr, "[stadiums] swap red PS2 %s clima %d (base %08x -> %08x)\n",
                        which ? "0x274e" : "0x274f", kind, b ? b[0] : 0u, out[0]);
            }
        }
    }
    if (ce->which < 0) return NULL;
    int kind = S.weather;
    if (kind < 0 || kind > 2) kind = 0;
    return ce->which ? swap_net2[kind] : swap_net[kind];
}

/* Prepara un 9583 minimo para los estadios nativos P6M: los bloques 0/1/2 (texturas y modelos de la
 * PSP, ~710 KB descomprimidos) van con el mismo numero de ranuras pero todas vacias, de modo que el
 * juego no carga ni dibuja el estadio por defecto; se conservan los bloques 3 y 4 (parametros de
 * clima/luz/camara) copiados del 9583 original del disco. Se sirve como 9583 suelto con la 55 a ceros. */
static int serve_minimal(int ps2idx) {
    static int minimal_net = -2;
    select_nets(ps2idx);
    if (minimal_len && minimal_kind == S.weather && minimal_net == cur_net_key) return 1;
    const unsigned kr = k_tint[S.weather < 0 || S.weather > 2 ? 0 : S.weather][0];
    const unsigned kg = k_tint[S.weather < 0 || S.weather > 2 ? 0 : S.weather][1];
    const unsigned kb = k_tint[S.weather < 0 || S.weather > 2 ? 0 : S.weather][2];
    uint8_t toc[8];
    uint8_t *orig = NULL, *sub0 = NULL, *sub1 = NULL, *sub2 = NULL;
    uint8_t *b0 = NULL, *b1 = NULL, *b2 = NULL, *e = NULL;
    uint8_t *tex_net = NULL, *tex_net2 = NULL, *tex_flag = NULL;
    int ok = 0;
    if (psp_io_disc_read(AFS_PATH, 8ll * LOOSE_ENTRY, toc, 8) != 0) goto done;
    const uint32_t sec = le32(toc), cnt = le32(toc + 4);
    if (!sec || !cnt || cnt > 512) goto done;
    const size_t olen = (size_t)cnt * 2048u;
    orig = (uint8_t *)malloc(olen);
    if (!orig) goto done;
    if (psp_io_disc_read(AFS_PATH, (int64_t)sec * 2048, orig, (uint32_t)olen) != 0) goto done;
    tex_net = make_tinted_tex(cur_net, NET_LEN, 256, kr, kg, kb);
    tex_net2 = make_tinted_tex(cur_net2, NET2_LEN, 256, kr, kg, kb);
    tex_flag = (uint8_t *)malloc(FLAG_LEN);
    if (tex_flag) memcpy(tex_flag, cur_flag, FLAG_LEN);
    if (!tex_net || !tex_net2 || !tex_flag) goto done;
    const uint32_t used = le32(orig + 4);
    const uint8_t *c = orig + 0x20;
    if (used < 0x40 || used > olen || le32(c) != 5) goto done;
    uint32_t boff[5];
    for (int k = 0; k < 5; k++) boff[k] = le32(c + 8 + 4 * k);
    if (boff[0] < 0x20 || !boff[3] || !boff[4] || boff[3] >= boff[4] || boff[4] >= used - 0x20) goto done;
    const size_t len3 = (size_t)(boff[4] - boff[3]);
    const size_t len4 = (size_t)(used - 0x20 - boff[4]);
    size_t s0 = 0, s1 = 0, s2 = 0, l0 = 0, l1 = 0, l2 = 0;
    /* Del 9583 original solo se conservan las texturas que usa el codigo del juego con sus
     * propios modelos: 0x274e/0x274f (red de porteria), 0x2750 (banderin) y 0x27d8 (publico).
     * Los modelos 24/25 del bloque 2 (paneles grises de esquina con textura 0x2716) son del
     * estadio por defecto de la PSP y se veian como un trozo de estadio al llevar la camara
     * al extremo de la cancha: se quitan junto con 0x2716; los bloques 0 y 2 van vacios. */
    static const uint32_t keep1[] = { 42, 43, 44, 58 }; /* 0x274e, 0x274f red, 0x2750 banderin, 0x27d8 publico */
    const keep_tex rep1[] = {
        { 42, tex_net2, sizeof PES6_PS2_NET2_TEX },
        { 43, tex_net,  sizeof PES6_PS2_NET_TEX },
        { 44, tex_flag, sizeof PES6_PS2_FLAG_TEX },
    };
    if (boff[0] < boff[1] && boff[1] < boff[2] && boff[2] < boff[3]) {
        sub1 = make_keep_sub(59, orig + 0x20 + boff[1], (size_t)(boff[2] - boff[1]),
                             keep1, 4, rep1, 3, &s1);
    }
    if (!sub0) sub0 = make_empty_sub(12, &s0);
    if (!sub1) sub1 = make_empty_sub(59, &s1);
    if (!sub2) sub2 = make_empty_sub(27, &s2);
    if (!sub0 || !sub1 || !sub2) goto done;
    b0 = make_zblock(sub0, s0, &l0);
    b1 = make_zblock(sub1, s1, &l1);
    b2 = make_zblock(sub2, s2, &l2);
    if (!b0 || !b1 || !b2) goto done;
    const uint8_t *srcs[5] = { b0, b1, b2, orig + 0x20 + boff[3], orig + 0x20 + boff[4] };
    const size_t lens[5] = { l0, l1, l2, len3, len4 };
    size_t raw = 0x20 + 0x20;
    for (int k = 0; k < 5; k++) raw += lens[k];
    const size_t flen = (raw + 2047u) & ~(size_t)2047u;
    e = (uint8_t *)calloc(1, flen);
    if (!e) goto done;
    e[1] = 6;
    put32(e + 4, (uint32_t)raw);
    uint8_t *nc = e + 0x20;
    put32(nc, 5);
    put32(nc + 4, 8);
    size_t off = 0x20;
    for (int k = 0; k < 5; k++) {
        put32(nc + 8 + 4 * k, (uint32_t)off);
        memcpy(nc + off, srcs[k], lens[k]);
        off += lens[k];
    }
    if (psp_io_disc_virtual(VLBN(MIN_ENTRY_SLOT), e, (uint32_t)flen) == 0) {
        minimal_len = (uint32_t)flen;
        minimal_kind = S.weather;
        minimal_net = cur_net_key;
        fprintf(stderr, "[stadiums] 9583 minimo listo: %u bytes (clima %d: red 0x274e/0x274f y banderin 0x2750 PS2 tintados)\n",
                (unsigned)flen, S.weather);
        ok = 1;
    }
done:
    free(e); free(b0); free(b1); free(b2); free(sub0); free(sub1); free(sub2); free(orig);
    free(tex_net); free(tex_net2); free(tex_flag);
    return ok;
}

static long size_of(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    const long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    fclose(f);
    return n;
}

static int by_name(const void *a, const void *b) {
    return strcmp(((const stad *)a)->name, ((const stad *)b)->name);
}

int pes6_stadiums_count(void) { return S.n; }
const char *pes6_stadiums_name(void) { return S.sel >= 0 ? S.st[S.sel].name : NULL; }
int pes6_stadiums_current_ps2(void) {
    if (S.applied < 0 || S.applied >= S.n) return -1;
    return S.st[S.applied].kind == 3 ? S.st[S.applied].ps2idx : -1;
}

/* Ruta del ultimo estadio: se guarda junto a los assets (assets/stadiums/last.txt). Si el
 * llamador pasa la carpeta mods heredada, se usa la raiz hermana. */
static void stadiums_last_path(const char *root, char *out, size_t n) {
    char shared[700];
    snprintf(shared, sizeof shared, "%s", root && *root ? root : ".");
    size_t l = strlen(shared);
    while (l > 1 && shared[l - 1] == '/') shared[--l] = 0;
    if (l > 5 && !strcmp(shared + l - 5, "/mods")) shared[l - 5] = 0;
    else if (!strcmp(shared, "mods")) snprintf(shared, sizeof shared, ".");
    snprintf(out, n, "%s/assets/stadiums/last.txt", shared);
}

/* Sombras PS2 del estadio base de la PSP: las entradas 9581..9584 llevan en el bloque 3 la
 * rejilla de cobertura (subbloque con cabecera 0x0c + 900 celdas) y el blob de clima/luces
 * (416 B). La entrada activa la elige el juego con 0x089F5F78 y la noche (tabla 0x089B1754).
 * Solo lectura del disco; se cachea la ultima entrada leida. */
static struct {
    int entry, ok;
    uint8_t *grid, *blob;
    uint32_t grid_sz, blob_sz;
} g_base_sh;

int pes6_stadiums_base_shadow(const uint8_t **grid, uint32_t *grid_sz,
                              const uint8_t **blob, uint32_t *blob_sz) {
    if (grid) *grid = NULL;
    if (blob) *blob = NULL;
    if (grid_sz) *grid_sz = 0;
    if (blob_sz) *blob_sz = 0;
    if (S.sel >= 0 || S.applied >= 0) return 0;      /* no es el estadio base del juego */
    const int night = psp_read8(0x089F5F76u) != 0;
    const int sel = psp_read8(0x089F5F78u);
    const int idx = 2 * sel + night;
    int entry = 9581 + (idx >= 0 && idx <= 3 ? idx : (night ? 3 : 2));
    if (idx >= 0 && idx <= 3) {
        const uint32_t id = psp_read32(TABLE_ADDR + 4u * (uint32_t)idx);
        if (id >= 0x10000u && id < 0x20000u) entry = (int)(id - 0x10000u);
    }
    if (entry < 9581 || entry > 9584) return 0;
    if (g_base_sh.entry != entry) {
        free(g_base_sh.grid); free(g_base_sh.blob);
        memset(&g_base_sh, 0, sizeof g_base_sh);
        g_base_sh.entry = entry;
        uint8_t toc[8];
        uint8_t *raw = NULL, *d3 = NULL;
        if (psp_io_disc_read(AFS_PATH, 8ll * entry, toc, 8) != 0) goto done;
        const uint32_t sec = le32(toc), cnt = le32(toc + 4);
        if (!sec || !cnt || cnt > 512) goto done;
        const size_t olen = (size_t)cnt * 2048u;
        raw = (uint8_t *)malloc(olen);
        if (!raw || psp_io_disc_read(AFS_PATH, (int64_t)sec * 2048, raw, (uint32_t)olen) != 0) goto done;
        const uint32_t used = le32(raw + 4);
        const uint8_t *c = raw + 0x20;
        if (used < 0x40 || used > olen || le32(c) != 5) goto done;
        uint32_t bo[5];
        for (int k = 0; k < 5; k++) bo[k] = le32(c + 8 + 4 * k);
        if (bo[3] < 0x20 || bo[3] >= bo[4] || bo[4] >= used - 0x20) goto done;
        const uint8_t *b3 = c + bo[3];
        const uint32_t l3 = bo[4] - bo[3];
        if (l3 < 0x20 || le32(b3 + 4) > l3 - 0x20) goto done;
        const uint32_t comp = le32(b3 + 4), dec = le32(b3 + 8);
        if (!dec || dec > 4u * 1024u * 1024u) goto done;
        d3 = (uint8_t *)malloc(dec);
        if (!d3) goto done;
        uLongf dl = (uLongf)dec;
        if (uncompress(d3, &dl, b3 + 0x20, comp) != Z_OK || dl != dec) goto done;
        const uint32_t n = le32(d3);
        if (n < 2 || n > 16 || 8 + 4 * n > dec) goto done;
        uint32_t off[16];
        for (uint32_t i = 0; i < n; i++) off[i] = le32(d3 + 8 + 4 * i);
        for (uint32_t i = 0; i < n; i++) {
            if (!off[i] || off[i] >= dec) continue;
            uint32_t end = dec;
            for (uint32_t j = 0; j < n; j++) if (off[j] > off[i] && off[j] < end) end = off[j];
            const uint8_t *p = d3 + off[i];
            const uint32_t len = end - off[i];
            if (len == 416 && !g_base_sh.blob) {
                g_base_sh.blob = (uint8_t *)malloc(416);
                if (g_base_sh.blob) { memcpy(g_base_sh.blob, p, 416); g_base_sh.blob_sz = 416; }
            } else if (len >= 12 + 900 * 8 && le32(p) == 12 && !g_base_sh.grid) {
                const uint32_t o0 = le32(p), o1 = le32(p + 4), o2 = le32(p + 8);
                if (o1 >= o0 + 900 * 8 && o1 <= len && o2 <= len) {
                    g_base_sh.grid = (uint8_t *)malloc(len);
                    if (g_base_sh.grid) { memcpy(g_base_sh.grid, p, len); g_base_sh.grid_sz = len; }
                }
            }
        }
        g_base_sh.ok = g_base_sh.grid && g_base_sh.blob;
    done:
        free(raw); free(d3);
        if (g_base_sh.ok)
            fprintf(stderr, "[stadiums] sombras base PSP: entrada=%d grid=%u blob=%u\n",
                    entry, g_base_sh.grid_sz, g_base_sh.blob_sz);
        else
            fprintf(stderr, "[stadiums] sombras base PSP: entrada=%d sin rejilla/blob\n", entry);
    }
    if (!g_base_sh.ok) return 0;
    if (grid) *grid = g_base_sh.grid;
    if (grid_sz) *grid_sz = g_base_sh.grid_sz;
    if (blob) *blob = g_base_sh.blob;
    if (blob_sz) *blob_sz = g_base_sh.blob_sz;
    return 1;
}

int pes6_stadiums_init(const char *root) {
    char dir[700], path[800];
    if (build_swap_textures()) pes6_ge_add_tex_swap(stadiums_swap);
    snprintf(S.root, sizeof S.root, "%s", root);
    snprintf(dir, sizeof dir, "%s/stadiums", root);
    DIR *d = opendir(dir);
    struct dirent *e;
    S.n = 0;
    while (d && (e = readdir(d)) && S.n < MAX_STADIUMS - 36) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof S.st[0].name) continue;
        snprintf(path, sizeof path, "%s/%s/stad1_main.bin", dir, e->d_name);
        if (size_of(path) <= 0) snprintf(path, sizeof path, "%s/%s/1_day_fine/stad1_main.bin", dir, e->d_name);
        if (size_of(path) <= 0) continue;
        stad *q = &S.st[S.n++];
        memset(q, 0, sizeof *q);
        snprintf(q->name, sizeof q->name, "%s", e->d_name);
        snprintf(q->file, sizeof q->file, "%s", path);
        q->kind = 0;
        q->ps2idx = -1;
    }
    if (d) closedir(d);
    /* Estadios nativos P6M de <assets>/stadiums: los que traen la malla principal (slot 8). */
    for (int s = 0; s < 36 && S.n < MAX_STADIUMS; s++) {
        if (!pes6_p6mesh_has_stadium(s)) continue;
        stad *q = &S.st[S.n++];
        memset(q, 0, sizeof *q);
        snprintf(q->name, sizeof q->name, "PS2 %02d %s", s, STAD_NAMES[s]);
        q->kind = 3;
        q->ps2idx = s;
    }
    qsort(S.st, (size_t)S.n, sizeof S.st[0], by_name);
    S.sel = -1;
    stadiums_last_path(root, path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(path, sizeof path, "%s/last.txt", dir); f = fopen(path, "r"); }
    char last[96] = "";
    if (f && fgets(last, sizeof last, f)) last[strcspn(last, "\r\n")] = 0;
    if (f) fclose(f);
    for (int i = 0; i < S.n; i++)
        if (!strcmp(S.st[i].name, last)) S.sel = i;
    if (S.n) fprintf(stderr, "[stadiums] %d in %s\n", S.n, dir);
    return S.n;
}

void pes6_stadiums_step(int dir) {
    if (!S.n) return;
    S.sel = (S.sel + 1 + (dir > 0 ? 1 : S.n)) % (S.n + 1) - 1;
}

static int zeros(void) {
    static int done;
    if (done) return 1;
    uint8_t *z = calloc(1, PACK_BYTES);
    done = z && psp_io_disc_virtual(VLBN(MAX_STADIUMS), z, PACK_BYTES) == 0;
    free(z);
    return done;
}

/* Mod PSP: carga el archivo en su ranura virtual la primera vez. El paquete de ceros, que el
 * juego descarta para leer el 9583 suelto, va despues del ultimo estadio. */
static int serve(int i) {
    if (i < 0 || i >= S.n) return 0;
    stad *q = &S.st[i];
    if (q->len) return 1;
    if (q->kind != 0) return 0;
    const long sl = size_of(q->file);
    if (sl <= 0 || sl > (long)PACK_BYTES) return 0;
    const size_t flen = (size_t)sl;
    uint8_t *data = (uint8_t *)malloc(flen);
    FILE *f = fopen(q->file, "rb");
    const int rd = data && f && fread(data, 1, flen, f) == flen;
    if (f) fclose(f);
    if (!rd) { free(data); return 0; }
    const int ok = psp_io_disc_virtual(VLBN(i), data, (uint32_t)flen) == 0;
    free(data);
    if (!ok) return 0;
    q->len = (uint32_t)flen;
    return 1;
}

/* El clima del partido se decide en la carga (weather.c, hook scene3d_set_flags), despues de
 * preparar el 9583 minimo en el menu. Se rehace el contenido virtual con la paleta PS2 del clima
 * antes de que el juego abra la entrada (mismo tamano de archivo; solo cambia la paleta). */
void pes6_stadiums_set_weather(int kind) {
    if (kind < 0 || kind > 2) kind = 0;
    static int last_night = -1;
    const int night = pes6_weather_night() ? 1 : 0;
    if (S.weather == kind && last_night == night) return;
    last_night = night;
    S.weather = kind;
    if (!minimal_len) return;
    if (S.applied >= 0 && S.applied < S.n && S.st[S.applied].kind == 3) {
        if (!serve_minimal(S.st[S.applied].ps2idx))
            fprintf(stderr, "[stadiums] no se pudo actualizar el 9583 minimo para clima %d\n", kind);
        else if (!pes6_kserv_toc_point(LOOSE_ENTRY, VLBN(MIN_ENTRY_SLOT), minimal_len))
            fprintf(stderr, "[stadiums] no se pudo apuntar el 9583 minimo actualizado\n");
    }
}

void pes6_stadiums_apply(void) {
    if (S.sel == S.applied) return;
    /* the table as the EBOOT has it, or as this left it: anything else is not the game yet */
    const uint32_t now = psp_read32(TABLE_ADDR);
    if (now != ID_9583 && now != ID_9583 - 2u) return;
    const int i = S.sel;
    if (i >= 0 && S.st[i].kind == 3) {
        /* Estadio nativo P6M: el juego carga un 9583 minimo (sin texturas ni modelos de la PSP)
         * y el GE dibuja las mallas P6M. Si no se puede preparar, se usa el 9583 original y
         * ge.c oculta sus primitivas como respaldo. */
        const int minimal = serve_minimal(S.st[i].ps2idx) && zeros();
        if (minimal) {
            pes6_kserv_toc_point(PACK_ENTRY, VLBN(MAX_STADIUMS), PACK_BYTES);
            pes6_kserv_toc_point(LOOSE_ENTRY, VLBN(MIN_ENTRY_SLOT), minimal_len);
            for (uint32_t k = 0; k < 4; k++) psp_write32(TABLE_ADDR + 4 * k, ID_9583);
        } else {
            pes6_kserv_toc_point(PACK_ENTRY, 0, 0);
            pes6_kserv_toc_point(LOOSE_ENTRY, 0, 0);
            for (uint32_t k = 0; k < 4; k++) psp_write32(TABLE_ADDR + 4 * k, ID_9583 - 2u + k);
        }
        pes6_p6mesh_select(S.st[i].ps2idx);
        S.applied = i;
        char path[900];
        stadiums_last_path(S.root, path, sizeof path);
        FILE *f = fopen(path, "w");
        if (f) { fprintf(f, "%s\n", pes6_stadiums_name() ? pes6_stadiums_name() : ""); fclose(f); }
        fprintf(stderr, "[stadiums] %s (nativo P6M estadio %d%s)\n",
                pes6_stadiums_name() ? pes6_stadiums_name() : "", S.st[i].ps2idx,
                minimal ? ", 9583 minimo" : ", 9583 original");
        return;
    }
    pes6_p6mesh_select(-1);                  /* la escena vuelve al estadio del juego/PSP */
    if (i >= 0 && (!serve(i) || !zeros())) {
        fprintf(stderr, "[stadiums] cannot use %s\n", i >= 0 ? S.st[i].name : "");
        S.sel = S.applied;
        return;
    }
    /* A file of the package's size is a whole entry 55; a smaller one, a loose 9583. */
    const int whole = i >= 0 && S.st[i].len == PACK_BYTES;
    int ok = pes6_kserv_toc_point(PACK_ENTRY, whole ? VLBN(i) : VLBN(MAX_STADIUMS), i >= 0 ? PACK_BYTES : 0);
    ok &= pes6_kserv_toc_point(LOOSE_ENTRY, i >= 0 ? VLBN(i) : 0, i >= 0 && !whole ? S.st[i].len : 0);
    if (!ok) return;
    for (uint32_t k = 0; k < 4; k++) psp_write32(TABLE_ADDR + 4 * k, i >= 0 ? ID_9583 : ID_9583 - 2u + k);
    S.applied = i;
    char path[900];
    stadiums_last_path(S.root, path, sizeof path);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", pes6_stadiums_name() ? pes6_stadiums_name() : ""); fclose(f); }
    fprintf(stderr, "[stadiums] %s\n", pes6_stadiums_name() ? pes6_stadiums_name() : "the game's own");
}
