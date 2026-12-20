#!/usr/bin/env python3
"""FTEX de PES 2021 -> PNG (texturas de cara, pelo y ojos de mods FMDL).

El FTEX es un contenedor con cabecera de 0x40 B. En ella, u32 en 0x08 = (ancho<<16)|formato
y u32 en 0x0C (16 bits bajos) = alto. Formatos medidos en el mod de Valderrama:
  - formato 2  (DXT1/BC1): flujos zlib de la cadena de mips en orden de menor a mayor
    (p. ej. oral_bsm.ftex 512x512: 512+2048+8192+32768+131072 B); el mip base son los
    ultimos w*h/2 bytes.
  - formato 4  (DXT5/BC3): pixeles en bloques zlib de 16 384 B; cada bloque es un tile
    128x128 en DXT5. El numero de bloques es la cadena de mips (64+16+4+1 para 1024x1024,
    16+4+1 para 512x512...). El mip base son los ultimos bloques del fichero. Soporta
    texturas rectangulares cuyo mip base ocupa varios tiles de 16 KiB, como
    face_eyelash_alp 512x256 (8 tiles, ultimos 8 bloques).
  - formato 11 (BC7U): un flujo zlib por mip con los datos BC7 crudos (ancho*alto B en el
    mip base). Se envuelven en un DDS con cabecera DX10 (DXGI_FORMAT_BC7_UNORM) y lo
    decodifica Pillow (>= 11). Decodificar los ojos como DXT5/BC1 daba ruido. Los FTEX
    de PES 2020/2019 trocean la cadena de mips en flujos zlib de 1 KiB..64 KiB (p. ej.
    face_bsm_alp 1024: 1024,4096,16384 y 21x65536, de menor a mayor); se concatenan y
    se toma el tramo BC7 del mip pedido.

  ftex_png.py ENTRADA.ftex SALIDA.png [--mip N]

Uso tipico con un mod de cara PES 2021:
  ftex_png.py .../face_bsm_alp.ftex cara.png
  ftex_png.py .../eye_sclera_bsm.ftex ojos.png        # BC7: antes salia ruido
  ftex_png.py .../hair_parts_bsm_alp.ftex pelo.png
  # pes2021_a_p6m.py ya lo llama automaticamente para importar un mod PES 2021 -> P6M

Necesita numpy solo para el flujo DXT5; Pillow para decodificar ambos formatos.
"""
import argparse
import io
import struct
import sys
import zlib

from PIL import Image


def cabecera(d):
    """(ancho, alto, formato) de la cabecera FTEX."""
    if len(d) < 0x40 or d[:4] != b"FTEX":
        sys.exit("no es FTEX")
    w_fmt = struct.unpack_from("<I", d, 0x08)[0]
    h = struct.unpack_from("<I", d, 0x0C)[0] & 0xFFFF
    return w_fmt >> 16, h, w_fmt & 0xFFFF


def flujos_zlib(d):
    """Flujos zlib completos del fichero: lista de (bytes crudos, datos)."""
    out = []
    i = 0x40
    while i < len(d) - 1:
        if d[i] == 0x78 and d[i + 1] in (0x9C, 0xDA, 0x01):
            try:
                z = zlib.decompressobj()
                b = z.decompress(d[i:])
                if z.eof:
                    out.append((len(b), b, i))
                    i = len(d) - len(z.unused_data)
                    continue
            except zlib.error:
                pass
        i += 1
    return out


def es_bc7_troceado(d):
    """True si es un FTEX BC7 (formato 11) con la cadena de mips troceada en flujos
    zlib independientes, como las caras oficiales de PES 2020 (no un flujo unico BC7
    de PES 2021 ni DXT5)."""
    w, h, fmt = cabecera(d)
    if fmt != 11:
        return False
    flujos = flujos_zlib(d)
    return bool(flujos) and not any(n == w * h for n, _b, _p in flujos)


def bloques_dxt5(d):
    """Bloques zlib de 16 384 B (tile 128x128 en DXT5) en orden de fichero."""
    return [b for n, b, _ in flujos_zlib(d) if n == 16384]


def dds_dxt1(w, h, datos):
    """Contenedor DDS DXT1 minimo para que Pillow decodifique el mip."""
    hdr = (b"DDS " + struct.pack("<I", 124) + struct.pack("<I", 0x81007) +
           struct.pack("<II", h, w) + struct.pack("<I", 0) + struct.pack("<I", 0) +
           struct.pack("<I", 1) + b"\0" * 44)
    pf = struct.pack("<I", 32) + struct.pack("<I", 4) + b"DXT1" + b"\0" * 20
    caps = struct.pack("<I", 0x1000) + b"\0" * 16
    return hdr + pf + caps + datos


def dds_dxt5(w, h, datos):
    """Contenedor DDS DXT5 minimo para que Pillow decodifique el tile."""
    hdr = (b"DDS " + struct.pack("<I", 124) + struct.pack("<I", 0x81007) +
           struct.pack("<II", h, w) + struct.pack("<I", 0) + struct.pack("<I", 0) +
           struct.pack("<I", 1) + b"\0" * 44)
    pf = struct.pack("<I", 32) + struct.pack("<I", 4) + b"DXT5" + b"\0" * 20
    caps = struct.pack("<I", 0x1000) + b"\0" * 16
    return hdr + pf + caps + datos


def dds_bc7(w, h, datos):
    """Contenedor DDS con cabecera DX10 (DXGI_FORMAT_BC7_UNORM = 98), un mip."""
    hdr = (b"DDS " + struct.pack("<I", 124) + struct.pack("<I", 0x1007) +
           struct.pack("<II", h, w) + struct.pack("<I", 0) + struct.pack("<I", 0) +
           struct.pack("<I", 1) + b"\0" * 44)
    pf = struct.pack("<I", 32) + struct.pack("<I", 4) + b"DX10" + b"\0" * 20
    caps = struct.pack("<I", 0x1000) + b"\0" * 16
    dx10 = struct.pack("<IIIII", 98, 3, 0, 1, 0)
    return hdr + pf + caps + dx10 + datos


def tamano_base(n):
    """Bloques del mip base a partir del total (base + base/4 + ...)."""
    for base in (1, 4, 16, 64, 256, 1024):
        total = base + base // 4 + base // 16 + base // 64
        if total == n:
            return base
    return None


def decodifica_dxt1(d, w, h, mip):
    """Mip `mip` de un FTEX DXT1 (formato 2): la cadena viene de menor a mayor."""
    if mip < 0:
        sys.exit("mip negativo")
    mw, mh = w, h
    sizes = []
    while mw >= 4 and mh >= 4:
        sizes.append((mw // 4) * (mh // 4) * 8)
        if mw == 4 or mh == 4:
            break
        mw = max(4, mw // 2); mh = max(4, mh // 2)
    # los FTEX de PES 2021 comunes paran en mips de 32x32 (oral_bsm 512: 5 mips)
    raw = b"".join(b for _n, b, _p in flujos_zlib(d))
    base = (w // 4) * (h // 4) * 8
    if len(raw) < base or (len(raw) - base) % 1:
        sys.exit("DXT1 inesperado: %d B para %dx%d" % (len(raw), w, h))
    # la cadena almacenada es el final de la lista de mips (hasta 32x32)
    mw, mh = w >> mip, h >> mip
    if mw < 4 or mh < 4 or mw % 4 or mh % 4:
        sys.exit("mip %d de %dx%d no es multiplo de 4 para DXT1" % (mip, w, h))
    # tamano de cada mip desde el base hasta 32x32
    cadena = []
    cw, ch = w, h
    while cw >= 32 and ch >= 32:
        cadena.append((cw // 4) * (ch // 4) * 8)
        cw //= 2; ch //= 2
    total = sum(cadena)
    if len(raw) >= total and sum(cadena[:mip + 1]) <= len(raw):
        start = len(raw) - sum(cadena[:mip + 1])
        end = len(raw) - (sum(cadena[:mip]) if mip > 0 else 0)
        datos = raw[start:end]
    else:
        if mip > 0:
            sys.exit("no encuentro el mip %d DXT1 (%d B, cadena %s)" % (mip, len(raw), cadena))
        datos = raw[-base:]
    try:
        im = Image.open(io.BytesIO(dds_dxt1(mw, mh, datos)))
        im.load()
    except Exception as e:
        sys.exit("no se pudo decodificar DXT1: %s" % e)
    return im.convert("RGBA"), "%dx%d (DXT1, mip %d)" % (mw, mh, mip)


def decodifica_dxt5(d, mip, w=None, h=None):
    bs = bloques_dxt5(d)
    if w is not None and h is not None and mip == 0:
        base_bytes = ((w + 3) // 4) * ((h + 3) // 4) * 16
        if base_bytes % 16384 == 0:
            need = base_bytes // 16384
            if len(bs) < need:
                sys.exit("faltan bloques DXT5 para el mip base %dx%d: %d de %d" % (
                    w, h, len(bs), need))
            datos = b"".join(bs[-need:])
            try:
                im = Image.open(io.BytesIO(dds_dxt5(w, h, datos)))
                im.load()
            except Exception as e:
                sys.exit("no se pudo decodificar DXT5: %s" % e)
            return im.convert("RGBA"), "%dx%d (DXT5, mip 0, %d bloques)" % (w, h, need)
    base = tamano_base(len(bs))
    if not base:
        sys.exit("bloques DXT5 inesperados: %d" % len(bs))
    mips = [base]
    while mips[-1] > 1:
        mips.append(mips[-1] // 4)
    if mip >= len(mips):
        sys.exit("mip %d; en DXT5 hay %d" % (mip, len(mips)))
    inicio = len(bs) - sum(mips[:mip + 1])
    n = mips[mip]
    lado_tiles = int(round(n ** 0.5))
    datos = bs[inicio:inicio + n]
    if len(datos) != n:
        sys.exit("faltan bloques del mip %d" % mip)
    lado = lado_tiles * 128
    try:
        im = Image.open(io.BytesIO(dds_dxt5(lado, lado, b"".join(datos))))
        im.load()
    except Exception as e:
        sys.exit("no se pudo decodificar DXT5: %s" % e)
    return im.convert("RGBA"), "%dx%d (DXT5, mip %d, %d bloques)" % (lado, lado, mip, n)


def decodifica_bc7(d, w, h, mip):
    mw, mh = max(1, w >> mip), max(1, h >> mip)
    if mw < 4 or mh < 4 or mw % 4 or mh % 4:
        sys.exit("mip %d de %dx%d no es multiplo de 4 para BC7" % (mip, w, h))
    esperado = mw * mh                      # BC7 = 8 bpp = 1 byte por pixel
    flujos = flujos_zlib(d)
    datos = [b for n, b, _ in flujos if n == esperado]
    if datos:
        bloque = datos[0]
    else:
        # PES 2019/2020: cadena de mips troceada en flujos zlib independientes y guardada
        # de menor a mayor. El numero de niveles varia (algunos acaban en 64x64 en vez de
        # 32x32): se busca la cadena exacta que suma len(raw).
        raw = b"".join(b for _n, b, _p in flujos)
        cadena = [w * h]                    # BC7 = 1 byte/pixel
        cw, ch = w, h
        while cw > 4 or ch > 4:
            cw = max(4, cw // 2); ch = max(4, ch // 2)
            cadena.append(cw * ch)
        niveles = None
        for nv in range(1, len(cadena) + 1):
            if sum(cadena[:nv]) == len(raw):
                niveles = nv
                break
        if niveles is None or mip >= niveles:
            sys.exit("no encuentro el flujo BC7 del mip %d (%d B; %d B en flujos; hay %s)" % (
                mip, esperado, len(raw), sorted((n for n, _, _ in flujos), reverse=True)))
        # cadena es de mayor a menor, pero en el fichero los mips van de menor a mayor:
        # el mip 0 son los ultimos bytes y cada mip k va justo antes de los k anteriores.
        fin = len(raw) - sum(cadena[:mip])
        inicio = fin - cadena[mip]
        bloque = raw[inicio:fin]
    try:
        im = Image.open(io.BytesIO(dds_bc7(mw, mh, bloque)))
        im.load()
    except Exception as e:
        sys.exit("no se pudo decodificar BC7 (¿Pillow viejo?): %s" % e)
    return im.convert("RGBA"), "%dx%d (BC7/DX10, mip %d)" % (mw, mh, mip)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ftex", help="textura FTEX de PES 2021 (face_bsm_alp, eye_sclera_bsm, hair_parts_bsm_alp...)")
    ap.add_argument("png", help="PNG RGBA de salida")
    ap.add_argument("--mip", type=int, default=0, help="0 = base (por defecto), 1 = mitad, ...")
    a = ap.parse_args()
    d = open(a.ftex, "rb").read()
    w, h, fmt = cabecera(d)
    if fmt == 2:
        im, info = decodifica_dxt1(d, w, h, a.mip)
    elif fmt == 4:
        im, info = decodifica_dxt5(d, a.mip, w, h)
    elif fmt == 11:
        im, info = decodifica_bc7(d, w, h, a.mip)
    else:
        sys.exit("formato FTEX %d no soportado (conocidos: 2 DXT1, 4 DXT5, 11 BC7U)" % fmt)
    im.save(a.png)
    print("%s -> %s: %s" % (a.ftex, a.png, info))


if __name__ == "__main__":
    main()
