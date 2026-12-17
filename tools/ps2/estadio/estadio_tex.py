#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, rama pes6-kitserver (tools/analisis y tools/). Copia adaptada para PES6-RECOMP-PSP.
"""Convierte las texturas de estadio de PS2 (bloques 0 y 1 de las entradas 9061+11k de 0_text.afs) al formato de textura de PSP.

Formatos (comprobado el 2026-11-23 dibujandolas):
  PS2 8 bits: cabecera 0x80 (+0x00 magic 0x29857294, +0x08 tamano de datos, +0x0C id, +0x14 = (alto<<16)|ancho), paleta de 256 RGBA en +0x80
              (alfa 0x80 = opaco; reordenamiento de paleta de PS2: en cada grupo de 32, los bloques de 8 entradas 8-15 y 16-23 se intercambian),
              y detras los indices en orden lineal (ancho*alto bytes).
  PSP 8 bits: cabecera 0x40 (mismos campos; +0x08 = 0x440 + ancho*alto), paleta de 256 RGBA en +0x40 (alfa 0xFF = opaco, sin reordenar),
              y detras los indices con el 'swizzle' de la GPU de PSP: bloques de 16 bytes de ancho x 8 filas, por filas de bloques.
Solo se convierten las de 8 bits (tamano de datos = 0x480 + ancho*alto). Las de 4 bits (256x256) se dejan sin convertir.

Uso: estadio_tex.py ENTRADA [--png DIR]   (env PES6_DATOS = carpeta con 0_text.afs; comprueba y lista lo convertible)
"""
import os, struct, sys
AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI)
import estadio_armar as ea  # noqa: E402

DATOS = os.environ.get('PES6_DATOS', '/projects/sandbox/data')
MAGIA = 0x29857294


def dims(t):
    """(ancho, alto) de una textura PS2 de 8 bits, o None si no lo es."""
    w = struct.unpack_from('<8I', t, 0)
    ancho, alto = w[5] & 0xFFFF, w[5] >> 16
    if w[0] == MAGIA and w[2] == 0x480 + ancho * alto and len(t) >= 0x480 + ancho * alto:
        return ancho, alto
    return None


def paleta_ps2(t):
    """Paleta de 256 RGBA de una textura PS2, con el reordenamiento deshecho y el alfa llevado a 0..255."""
    raw = t[0x80:0x480]
    out = bytearray()
    for g in range(0, 256, 32):
        for i in range(32):
            j = i + 8 if 8 <= i < 16 else i - 8 if 16 <= i < 24 else i
            r, gg, b, a = raw[(g + j) * 4:(g + j) * 4 + 4]
            out += bytes((r, gg, b, min(255, a * 2)))
    return bytes(out)


def swizzle(px, ancho, alto):
    """Orden lineal -> orden de la GPU de PSP (bloques de 16 bytes x 8 filas)."""
    out = bytearray(len(px))
    o = 0
    for by in range(0, alto, 8):
        for bx in range(0, ancho, 16):
            for y in range(8):
                s = (by + y) * ancho + bx
                out[o:o + 16] = px[s:s + 16]
                o += 16
    return bytes(out)


def deswizzle(px, ancho, alto):
    out = bytearray(len(px))
    o = 0
    for by in range(0, alto, 8):
        for bx in range(0, ancho, 16):
            for y in range(8):
                d = (by + y) * ancho + bx
                out[d:d + 16] = px[o:o + 16]
                o += 16
    return bytes(out)


def _log2(n):
    return n.bit_length() - 1


def cabecera_psp(ident, ancho, alto):
    """Cabecera de 0x40 bytes de una textura PSP de 8 bits (misma forma que 0x2af8, 128x128: 17 472 bytes)."""
    w = [MAGIA, 1, 0x440 + ancho * alto, ident, 0x400440, (alto << 16) | ancho,
         (_log2(alto) << 24) | (_log2(ancho) << 16) | 0x500 | ancho, 0x01000301,
         ancho * alto // 16, 0x40, (alto << 16) | ancho, 0x500 | ancho, 0, 0, 0, 1]
    return struct.pack('<16I', *w)


def convertir(t):
    """Textura PS2 de 8 bits -> textura PSP de 8 bits (bytes); None si no es de 8 bits."""
    d = dims(t)
    if not d:
        return None
    ancho, alto = d
    ident = struct.unpack_from('<I', t, 0x0C)[0]
    return cabecera_psp(ident, ancho, alto) + paleta_ps2(t) + swizzle(t[0x480:0x480 + ancho * alto], ancho, alto)


def leer_psp(t):
    """Textura PSP de 8 bits -> (ancho, alto, paleta RGBA, indices lineales)."""
    ancho, alto = struct.unpack_from('<HH', t, 0x14)
    return ancho, alto, t[0x40:0x440], deswizzle(t[0x440:0x440 + ancho * alto], ancho, alto)


# ---- 4 bits (16 colores): es el formato de casi todas las texturas de estadio de la PSP (8 320 bytes para 128x128) ----

def swizzle4(px, ancho, alto):
    """Orden lineal de nibbles (ancho*alto indices) -> bytes con el swizzle de PSP: filas de ancho/2 bytes, bloques de 16 bytes x 8 filas.
    El primer pixel va en el nibble bajo."""
    fila = ancho // 2
    lin = bytearray(fila * alto)
    for i in range(0, ancho * alto, 2):
        lin[i // 2] = (px[i] & 15) | ((px[i + 1] & 15) << 4)
    return swizzle(bytes(lin), fila, alto)


def deswizzle4(b, ancho, alto):
    fila = ancho // 2
    lin = deswizzle(b, fila, alto)
    out = bytearray()
    for v in lin:
        out += bytes((v & 15, v >> 4))
    return bytes(out)


def cabecera_psp4(ident, ancho, alto):
    w = [MAGIA, 1, 0x80 + ancho * alto // 2, ident, 0x400080, (alto << 16) | ancho,
         (_log2(alto) << 24) | (_log2(ancho) << 16) | 0x400 | ancho, 0x01100301,
         ancho * alto // 32, 4, (alto << 16) | ancho, 0x400 | ancho, 0, 0, 0, 1]
    return struct.pack('<16I', *w)


def convertir4(t):
    """Textura PS2 de 8 bits -> textura PSP de 4 bits (cuantiza a 16 colores con PIL; pierde calidad pero pesa la mitad). None si no es de 8 bits."""
    d = dims(t)
    if not d:
        return None
    from PIL import Image
    ancho, alto = d
    pal = paleta_ps2(t)
    px = t[0x480:0x480 + ancho * alto]
    im = Image.new('RGBA', (ancho, alto))
    im.putdata([tuple(pal[v * 4:v * 4 + 4]) for v in px])
    while ancho > 128 or alto > 128:     # 0x2751 (pantallas del marcador, 256x256) no cabe en el presupuesto de memoria: se reduce a la mitad (2026-11-24)
        ancho, alto = ancho // 2, alto // 2
        im = im.resize((ancho, alto), Image.Resampling.LANCZOS)
    q = im.quantize(colors=16, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
    p = q.getpalette(rawmode='RGBA')
    p = bytes(p[:64]) + b'\0' * (64 - len(p[:64]))
    idx = bytes(q.getdata())
    ident = struct.unpack_from('<I', t, 0x0C)[0]
    return cabecera_psp4(ident, ancho, alto)[:0x40] + p + swizzle4(idx, ancho, alto)


def leer_psp4(t):
    ancho, alto = struct.unpack_from('<HH', t, 0x14)
    return ancho, alto, t[0x40:0x80], deswizzle4(t[0x80:0x80 + ancho * alto // 2], ancho, alto)


def dims4(t):
    """(ancho, alto) de una textura PS2 de 4 bits (cabecera 0x40, paleta de 16 en +0x40, nibbles lineales en +0x80), o None."""
    w = struct.unpack_from('<8I', t, 0)
    ancho, alto = w[5] & 0xFFFF, w[5] >> 16
    if w[0] == MAGIA and ancho and alto and w[2] == 0x80 + ancho * alto // 2 and len(t) >= 0x80 + ancho * alto // 2:
        return ancho, alto
    return None


def convertir_ps2_4(t, maximo=128, grande=64):
    """Textura PS2 de 4 bits -> PSP de 4 bits; si mide mas de 'maximo' se reduce (tomando 1 de cada 2 pixeles, misma paleta).
    Comprobado 2026-11-23: 0x2710 de 9061 es el cesped (256x256) y 0x2724 la mascara de lineas (paleta solo con alfa)."""
    d = dims4(t)
    if not d:
        return None
    ancho, alto = d
    if ancho > 128 or alto > 128:   # el cesped de PS2 (256x256) se deja en 64x64, como el de la PSP (0x2710 de 9583): pesa poco y cabe
        maximo = grande
    raw = t[0x80:0x80 + ancho * alto // 2]
    px = bytearray()
    for v in raw:
        px += bytes((v & 15, v >> 4))
    while ancho > maximo or alto > maximo:
        px = bytearray(px[y * ancho + x] for y in range(0, alto, 2) for x in range(0, ancho, 2))
        ancho //= 2; alto //= 2
    pal = bytearray()
    for i in range(16):
        r, g, b, a = t[0x40 + 4 * i:0x44 + 4 * i]
        pal += bytes((r, g, b, min(255, a * 2)))
    ident = struct.unpack_from('<I', t, 0x0C)[0]
    cab = cabecera_psp4(ident, ancho, alto)
    datos = swizzle4(bytes(px), ancho, alto)
    if ancho == 64 and alto == 64:   # la PSP original lleva mipmaps en las de 64x64: sin ellos la GPU lee mas alla de los datos y sale blanco
        w = list(struct.unpack('<16I', cab))
        w[11] |= 0x40000000
        w[12], w[13] = (0xA0 << 16) | 0x80, (0xB8 << 16) | 0xB0
        cab = struct.pack('<16I', *w)
        datos += mipmaps4(bytes(px), ancho, alto, bytes(pal))
    return cab + bytes(pal) + datos


def mipmaps4(px, ancho, alto, pal):
    """Cadena de 4 niveles (32, 16, 8 y 4 de ancho) para una textura de 4 bits de 64x64, como la PSP original (0x2710 de 9583, comprobado 2026-11-23):
    detras del nivel 0 (+0x80 + ancho*alto/2) van los niveles con swizzle y ancho de fila de 32 pixeles (16 bytes), con 32, 16, 8 y 8 filas
    (512, 256, 128 y 128 bytes). Cabecera: w11 |= 0x40000000, w12 = ((nivel2>>4)<<16)|(nivel1>>4), w13 = ((nivel4>>4)<<16)|(nivel3>>4), con los
    desplazamientos contados desde el inicio de los datos. Promedio 2x2 en RGBA y vuelta al indice de paleta mas cercano."""
    def col(i):
        return pal[4 * i:4 * i + 4]
    cur, w, h = bytes(px), ancho, alto
    out = b''
    for nivel in range(4):
        nw, nh = w // 2, h // 2
        nuevo = bytearray()
        for y in range(nh):
            for x in range(nw):
                q = [col(cur[(2 * y + dy) * w + 2 * x + dx]) for dy in (0, 1) for dx in (0, 1)]
                m = [sum(c[k] for c in q) / 4 for k in range(4)]
                nuevo.append(min(range(16), key=lambda i: sum((col(i)[k] - m[k]) ** 2 for k in range(4))))
        cur, w, h = bytes(nuevo), nw, nh
        pitch = max(32, w)
        filas = max(8, h)
        buf = bytearray(pitch * filas)
        for y in range(h):
            buf[y * pitch:y * pitch + w] = cur[y * w:(y + 1) * w]
        out += swizzle4(bytes(buf), pitch, filas)
    return out


def convertir_cualquiera4(t):
    """8 bits -> 4 bits cuantizada; 4 bits -> 4 bits (reducida a 128). None si no se reconoce."""
    return convertir4(t) or convertir_ps2_4(t)


def main():
    k = int(sys.argv[1])
    png = sys.argv[sys.argv.index('--png') + 1] if '--png' in sys.argv else None
    d = open(os.path.join(DATOS, '0_text.afs'), 'rb').read()
    bl = ea.partir(ea.leer_entrada(d, k))
    ok = no = 0
    for b in (0, 1):
        for i, t in enumerate(ea.sub_partir(bl[b][1])):
            if not t:
                continue
            c = convertir(t)
            if c is None:
                no += 1
                print('bloque %d ranura %2d: %6d bytes, no es de 8 bits (sin convertir)' % (b, i, len(t)))
                continue
            ok += 1
            if png:
                from PIL import Image
                a, h, pal, px = leer_psp(c)
                im = Image.new('RGBA', (a, h))
                im.putdata([tuple(pal[v * 4:v * 4 + 4]) for v in px])
                os.makedirs(png, exist_ok=True)
                im.save(os.path.join(png, '%d_b%d_%02d.png' % (k, b, i)))
    print('convertibles %d, sin convertir %d' % (ok, no))


if __name__ == '__main__':
    main()
