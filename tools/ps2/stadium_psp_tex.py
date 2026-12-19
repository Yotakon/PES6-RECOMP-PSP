#!/usr/bin/env python3
"""Genera las texturas PSP de las mallas dinamicas del estadio PS2 (red 0x274e/0x274f y banderin 0x2750).

Uso:
  stadium_psp_tex.py --iso ISO_PS2 --entry 7609 --out runtime/common/stadiums_ps2tex.h
  stadium_psp_tex.py --afs 0_text.afs --entry 7609 --out runtime/common/stadiums_ps2tex.h

--entry es la entrada del paquete de estadio PS2 (tabla 0x398F00 de SLES_543.62:
  estadio*6 + variante; Nou Camp dia despejado = 7601, modelo = entrada+8).
La entrada se lee con p6_import.Ps2Source/entry_tree. Escribe arrays C con el
formato de textura PSP que carga el motor del juego:
  - PES6_PS2_NET2_TEX: 0x274e PS2 8 bits 128x128 -> PSP 8 bits 128x128 (0x4440 B),
    paleta con el reorden CSM1 de PS2 y alfa PS2*2; sin mips (como la ranura 42).
  - PES6_PS2_FLAG_TEX: 0x2750 PS2 4 bits 32x32 -> PSP 4 bits 32x32 (0x280 B),
    paleta de 16 colores RGBA (alfa*2) e indices con swizzle4 de PSP.
Incluye tambien 0x274f (red 64x64 8 bits con mips 32..4).
Los tintes por clima se aplican en runtime a la paleta: clear (250,240,240)/256,
rain (200,200,200)/256 y snow (40,120,60)/256, los mismos factores fijos que
el juego PS2 aplica a las paletas 0x2a94/0x2a95 de sus savestates (docs/69).
"""
import argparse
import os
import struct
import sys

AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI)
sys.path.insert(0, os.path.join(AQUI, "estadio"))
import p6_import  # noqa: E402
import estadio_tex  # noqa: E402

NET_ID = 0x274f
NET2_ID = 0x274e
FLAG_ID = 0x2750


def _find_texture(raws, tid):
    for sb in raws:
        if sb[:4] == b"\x94\x72\x85\x29" and p6_import.u32(sb, 0x0C) == tid:
            return sb
    raise ValueError("textura 0x%04x no encontrada en la entrada" % tid)


def ps2_4bit_a_psp(t):
    """Textura PS2 4 bits (cabecera 0x80, paleta 16 en +0x40, nibbles lineales) -> PSP 4 bits."""
    if t[:4] != b"\x94\x72\x85\x29":
        raise ValueError("magic PS2 invalido")
    w = struct.unpack_from("<H", t, 0x14)[0]
    h = struct.unpack_from("<H", t, 0x16)[0]
    ident = struct.unpack_from("<I", t, 0x0C)[0]
    if p6_import.u32(t, 8) != 0x80 + w * h // 2:
        raise ValueError("textura 0x%04x no es 4 bits %dx%d" % (ident, w, h))
    pal = bytearray()
    for i in range(16):
        r, g, b, a = t[0x40 + 4 * i:0x44 + 4 * i]
        pal += bytes((r, g, b, min(255, a * 2)))
    px = bytearray(w * h)
    raw = t[0x80:0x80 + w * h // 2]
    for i in range(w * h):
        v = raw[i >> 1]
        px[i] = (v & 15) if (i & 1) == 0 else (v >> 4)
    out = estadio_tex.cabecera_psp4(ident, w, h) + bytes(pal) + estadio_tex.swizzle4(bytes(px), w, h)
    if len(out) != 0x40 + 0x40 + w * h // 2:
        raise ValueError("tamano PSP 4 bits inesperado %d" % len(out))
    return bytes(out), w, h


def ps2_8bit_a_psp(t):
    """Textura PS2 8 bits -> PSP 8 bits usando el conversor de estadio_tex (CSM1 + alfa*2)."""
    out = estadio_tex.convertir(t)
    if out is None:
        raise ValueError("textura PS2 no es 8 bits")
    w, h, _pal, _idx = estadio_tex.leer_psp(out)
    if len(out) != 0x440 + w * h:
        raise ValueError("tamano PSP 8 bits inesperado %d" % len(out))
    return out, w, h


def _premul_mip(cur, w, h, pal):
    """Baja un nivel 2x y elige el indice de paleta mas cercano en RGBA premultiplicado."""
    nw, nh = w // 2, h // 2
    out = bytearray(nw * nh)
    colors = [tuple(pal[4 * i:4 * i + 4]) for i in range(256)]
    for y in range(nh):
        for x in range(nw):
            sr = sg = sb = sa = 0
            for dy in (0, 1):
                row = (2 * y + dy) * w + 2 * x
                for dx in (0, 1):
                    r, g, b, a = colors[cur[row + dx]]
                    sr += r * a; sg += g * a; sb += b * a; sa += a
            best_i, best_d = 0, None
            for i, (r, g, b, a) in enumerate(colors):
                d = ((4 * r * a - sr) ** 2 + (4 * g * a - sg) ** 2 +
                     (4 * b * a - sb) ** 2 + (sa - 4 * a) ** 2)
                if best_d is None or d < best_d:
                    best_d, best_i = d, i
            out[y * nw + x] = best_i
    return bytes(out)


def ps2_net_a_psp(t):
    """Red 0x274f: PS2 128x128 8 bits -> PSP 64x64 8 bits con mips 32..4 (0x1a40 B).

    Paleta exacta de 256 colores del PS2 reordenada CSM1 y alfa*2. El nivel 0 toma de cada
    bloque 2x2 el pixel de mayor alfa (los huecos de la malla siguen transparentes); los mips
    promedian RGBA premultiplicado y eligen el color de paleta mas cercano. Cabecera y
    desplazamientos de mips (en bloques de 16 B desde el inicio del nivel 0) como la textura
    0x274f original de la PSP: w11|=0x40000000, w12=(mip2<<16)|mip1, w13=(mip4<<16)|mip3.
    """
    if t[:4] != b"\x94\x72\x85\x29":
        raise ValueError("magic PS2 invalido")
    w = struct.unpack_from("<H", t, 0x14)[0]
    h = struct.unpack_from("<H", t, 0x16)[0]
    ident = struct.unpack_from("<I", t, 0x0C)[0]
    if (w, h) != (128, 128) or p6_import.u32(t, 8) != 0x480 + w * h:
        raise ValueError("textura 0x%04x no es 8 bits 128x128" % ident)
    pal = estadio_tex.paleta_ps2(t)
    px = t[0x480:0x480 + w * h]
    small = bytearray(64 * 64)
    for y in range(64):
        for x in range(64):
            best, best_a = 0, -1
            for dy in (0, 1):
                for dx in (0, 1):
                    idx = px[(2 * y + dy) * w + 2 * x + dx]
                    a = pal[4 * idx + 3]
                    if a > best_a:
                        best_a, best = a, idx
            small[y * 64 + x] = best
    level0 = estadio_tex.swizzle(bytes(small), 64, 64)
    cur, cw, ch = bytes(small), 64, 64
    levels = []
    for _ in range(4):
        cur = _premul_mip(cur, cw, ch, pal)
        cw //= 2; ch //= 2
        pitch, rows = max(cw, 16), max(ch, 8)
        buf = bytearray(pitch * rows)
        for y in range(ch):
            buf[y * pitch:y * pitch + cw] = cur[y * cw:(y + 1) * cw]
        levels.append(estadio_tex.swizzle(bytes(buf), pitch, rows))
    hdr = list(struct.unpack("<16I", estadio_tex.cabecera_psp(ident, 64, 64)))
    hdr[11] |= 0x40000000
    offs, off = [], len(level0)
    for lv in levels:
        offs.append(off // 16)
        off += len(lv)
    hdr[12] = (offs[1] << 16) | offs[0]
    hdr[13] = (offs[3] << 16) | offs[2]
    out = struct.pack("<16I", *hdr) + pal + level0 + b"".join(levels)
    if len(out) != 0x1a40:
        raise ValueError("tamano PSP red inesperado %d" % len(out))
    return out, 64, 64

WEATHER_TINTS = ((250, 240, 240), (200, 200, 200), (40, 120, 60))  # clear, rain, snow


def _fmix64_name(px, w, h):
    """Nombre FNV-1a de ge.c (texrepl_apply): texeles 0xAABBGGRR y (w<<16|h)."""
    x = 1469598103934665603
    for c in px:
        for k in range(4):
            x = ((x ^ ((c >> (8 * k)) & 0xFF)) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    x = ((x ^ (((w << 16) | h) & 0xFFFFFFFF)) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return x


def _psp8_pixels_weather(tex, w, h, kr, kg, kb):
    """Decodifica una textura PSP 8 bits (swizzle 16x8) con la paleta tintada del clima."""
    pal = tex[0x40:0x440]
    cols = []
    for i in range(256):
        r, g, b, a = pal[4 * i:4 * i + 4]
        cols.append((((r * kr) >> 8)) | (((g * kg) >> 8) << 8) |
                    (((b * kb) >> 8) << 16) | (a << 24))
    data = tex[0x440:0x440 + w * h]
    px = [0] * (w * h)
    o = 0
    for by in range(0, h, 8):
        for bx in range(0, w, 16):
            for y in range(8):
                for k in range(16):
                    px[(by + y) * w + bx + k] = cols[data[o]]
                    o += 1
    return px

def c_array(name, data):
    lines = ["static const unsigned char %s[0x%x] = {" % (name, len(data))]
    for i in range(0, len(data), 16):
        lines.append("    " + ",".join("0x%02x" % b for b in data[i:i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--iso", help="ISO de PS2 que contiene PSP_GAME/USRDIR/0_text.afs")
    src.add_argument("--afs", help="0_text.afs de PS2")
    ap.add_argument("--entry", type=lambda x: int(x, 0), required=True,
                    help="entrada del paquete de estadio (modelo, p. ej. 7609)")
    ap.add_argument("--out", required=True, help="cabecera C de salida")
    a = ap.parse_args()
    source = p6_import.Ps2Source(a.iso or a.afs)
    try:
        raw = source.entry(a.entry)
    finally:
        source.close()
    _models, raws = p6_import.entry_tree(raw)
    net, wn, hn = ps2_net_a_psp(_find_texture(raws, NET_ID))
    net2, w2, h2 = ps2_8bit_a_psp(_find_texture(raws, NET2_ID))
    flag, wf, hf = ps2_4bit_a_psp(_find_texture(raws, FLAG_ID))
    header = """/* PES6PORT -- texturas PSP de las mallas dinamicas del estadio PS2 (generado por
 * tools/ps2/stadium_psp_tex.py; entrada PS2 %d).
 * 0x274f 64x64 8 bits con mips (0x1a40 B), 0x274e 128x128 8 bits (0x4440 B)
 * y 0x2750 32x32 4 bits (0x280 B). La paleta se tinta en stadiums.c con los
 * factores fijos de clima del juego PS2 (clear/rain/snow). */
""" % a.entry
    header += c_array("PES6_PS2_NET_TEX", net) + "\n\n"
    header += c_array("PES6_PS2_NET2_TEX", net2) + "\n\n"
    header += c_array("PES6_PS2_FLAG_TEX", flag) + "\n\n"
    def names(tex, w, h):
        return [_fmix64_name(_psp8_pixels_weather(tex, w, h, *k), w, h) for k in WEATHER_TINTS]
    nn = names(net, 64, 64)
    n2 = names(net2, 128, 128)
    header += "static const unsigned long long PES6_PS2_NET_NAMES[3] = { %s };\n" % ", ".join("0x%016xull" % x for x in nn)
    header += "static const unsigned long long PES6_PS2_NET2_NAMES[3] = { %s };\n" % ", ".join("0x%016xull" % x for x in n2)
    with open(a.out, "w") as f:
        f.write(header)
    print("stadium_psp_tex: 0x%04x %dx%d -> %d B; 0x%04x %dx%d -> %d B; 0x%04x %dx%d -> %d B; %s" % (
        NET_ID, wn, hn, len(net), NET2_ID, w2, h2, len(net2),
        FLAG_ID, wf, hf, len(flag), a.out))


if __name__ == "__main__":
    main()
