#!/usr/bin/env python3
"""Extrae el atlas de máscaras de sombra de PES 6 PS2 (textura 0x0081 de 0_text.afs).

La textura 0x0081 (entrada 5451 por defecto) es un atlas 128x128 PSMT4 con tres
máscaras de solo alfa (RGB negro, 16 niveles de alfa 0..100):
  - sombra          (cuadrante superior izquierdo): silueta diagonal
  - sombra de punto (cuadrante superior derecho):   mancha redonda
  - sombra estrella (mitad inferior):               X de 4 brazos

Uso:
  pes6_shadow_masks.py 0_text.afs --out DIR [--entry 5451] [--id 0x81]
  pes6_shadow_masks.py 0_text.afs --list
  pes6_shadow_masks.py psp_0_text.afs --psp-entry 5584 --header runtime/common/shadow_mask_psp.h

Opciones:
  --entry N   entrada del AFS que contiene el pack (por defecto 5451)
  --id HEX    id PS2 de la imagen (por defecto 0x81)
  --out DIR   escribe shadow_atlas.png y los tres recortes con nombre
  --list      solo lista las imágenes del pack de esa entrada
  --help      muestra esta ayuda

Requiere `pes6data/ps2_0_text.afs` (o la ruta que se pase); no usa la SDCard.
La decodificación usa el layout PSMT4 real de la GS (gsdump_inspect._unswizzle4) y
la paleta intercalada de la CLUT; con el layout Swizzle4to32 antiguo se veía ruido.
"""
import argparse
import os
import struct
import sys
import zlib

AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI)
sys.path.insert(0, os.path.normpath(os.path.join(AQUI, "..")))
import gsdump_inspect as G  # noqa: E402
import p6_import as I  # noqa: E402
import pes6_afs  # noqa: E402
import pes2_tex  # noqa: E402


def unpack_pes4(t):
    """Imagen PES PS2 4bpp (cabecera 0x80 + paleta 16 RGBA + texels PSMT4) -> RGBA."""
    w = struct.unpack_from("<H", t, 0x14)[0]
    h = struct.unpack_from("<H", t, 0x16)[0]
    total = struct.unpack_from("<I", t, 8)[0]
    if not w or not h or total != 0x80 + w * h // 2 or len(t) < total:
        raise ValueError("no es una imagen PS2 4bpp valida (%dx%d, total %d)" % (w, h, total))
    pal = t[0x40:0x80]
    idx = G._unswizzle4(t[0x80:total], w, h)
    out = bytearray(w * h * 4)
    for i, v in enumerate(idx):
        o = i * 4
        r, g, b, a = pal[4 * v:4 * v + 4]
        out[o:o + 4] = bytes((r, g, b, min(255, a * 2)))
    return w, h, bytes(out)


def write_png(path, w, h, rgba):
    import zlib
    raw = b"".join(b"\x00" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))

    def chunk(tag, data):
        c = tag + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


def crop_rgba(rgba, w, x0, y0, x1, y1):
    cw, ch = x1 - x0, y1 - y0
    out = bytearray(cw * ch * 4)
    for y in range(ch):
        src = ((y0 + y) * w + x0) * 4
        out[y * cw * 4:(y + 1) * cw * 4] = rgba[src:src + cw * 4]
    return cw, ch, bytes(out)



def psp_mask(afs, entry=5584):
    """Devuelve (w, h, rgba) de la textura 0x81 en el 0_text.afs de PSP."""
    with open(afs, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        off, size = ents[entry]
        f.seek(off)
        raw = f.read(size)
    d = None
    for magic in (b"\x00\x06\x01\x00", b"\x00\x00\x01\x00", b"\x00\x04\x01\x00"):
        if raw[:4] == magic:
            comp, orig = struct.unpack_from("<II", raw, 4)
            d = zlib.decompress(raw[0x20:0x20 + comp])
            break
    if d is None:
        raise ValueError("entrada PSP %d no comprime con cabecera conocida" % entry)
    p = d.find(b"\x94\x72\x85\x29")
    if p < 0:
        raise ValueError("entrada PSP %d sin textura" % entry)
    te = p + 0x80 + 128 * 128 // 2
    t = d[p:te]
    return pes2_tex.decode_psp(t, False)


def write_alpha_header(path, w, h, rgba):
    alpha = rgba[3::4]
    rows = []
    for i in range(0, len(alpha), 16):
        rows.append("    " + ",".join(str(x) for x in alpha[i:i + 16]) + ",")
    with open(path, "w") as f:
        f.write("/* Alfa exacta (128x128) de la mascara de sombra 0x0081 de PSP (entrada 5584).\n"
                " * Generado por tools/ps2/pes6_shadow_masks.py --header; no editar a mano. */\n"
                "#ifndef PES6_SHADOW_MASK_PSP_H\n#define PES6_SHADOW_MASK_PSP_H\n"
                "#include <stdint.h>\n#define SHADOW_MASK_W %d\n#define SHADOW_MASK_H %d\n"
                "static const uint8_t shadow_mask_psp_alpha[%d] = {\n%s\n};\n#endif\n" %
                (w, h, w * h, "\n".join(rows)))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", help="0_text.afs de PS2 (AFS\\0)")
    ap.add_argument("--entry", type=lambda s: int(s, 0), default=5451)
    ap.add_argument("--id", type=lambda s: int(s, 0), default=0x81)
    ap.add_argument("--out", help="directorio de salida")
    ap.add_argument("--list", action="store_true", help="lista las imagenes del pack")
    ap.add_argument("--psp-entry", type=lambda s: int(s, 0), default=None,
                    help="extrae la mascara de un 0_text.afs de PSP (entrada 5584 por defecto)")
    ap.add_argument("--header", help="genera cabecera C con el alfa exacto (con --psp-entry)")
    a = ap.parse_args()
    if a.psp_entry is not None:
        entry = a.psp_entry or 5584
        w, h, rgba = psp_mask(a.afs, entry)
        alpha = rgba[3::4]
        print("PSP textura 0x81 entrada %d: %dx%d, alfa %d..%d" %
              (entry, w, h, min(alpha), max(alpha)))
        if a.header:
            write_alpha_header(a.header, w, h, rgba)
            print("cabecera -> %s" % a.header)
        return 0
    src = I.Ps2Source(a.afs)
    if not (0 <= a.entry < len(src.ent)):
        sys.exit("entrada %d fuera de rango (0..%d)" % (a.entry, len(src.ent) - 1))
    raw = src.entry(a.entry)
    _, texts = I.entry_tree(raw)
    imgs = []
    for t in texts:
        if len(t) >= 0x40 and t[:4] == b"\x94\x72\x85\x29":
            imgs.append(t)
    if a.list:
        for t in imgs:
            print("%#06x %dx%d len=%d" % (struct.unpack_from("<I", t, 0x0c)[0],
                                          struct.unpack_from("<H", t, 0x14)[0],
                                          struct.unpack_from("<H", t, 0x16)[0], len(t)))
        if not imgs:
            print("(sin imagenes)")
        return 0
    t = next((x for x in imgs if struct.unpack_from("<I", x, 0x0c)[0] == a.id), None)
    if t is None:
        sys.exit("no encontrada la textura %#x en la entrada %d" % (a.id, a.entry))
    w, h, rgba = unpack_pes4(t)
    alpha = rgba[3::4]
    print("textura %#x entrada %d: %dx%d, alfa %d..%d" % (a.id, a.entry, w, h, min(alpha), max(alpha)))
    if a.out:
        os.makedirs(a.out, exist_ok=True)
        write_png(os.path.join(a.out, "shadow_atlas.png"), w, h, rgba)
        if (w, h) == (128, 128):
            for name, box in (("sombra", (0, 0, 60, 60)), ("sombra_punto", (60, 0, 128, 60)),
                              ("sombra_estrella", (0, 60, 128, 128))):
                cw, ch, c = crop_rgba(rgba, w, *box)
                write_png(os.path.join(a.out, name + ".png"), cw, ch, c)
        print("escrito en %s" % a.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
