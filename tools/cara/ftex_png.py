#!/usr/bin/env python3
"""FTEX de PES 2021 -> PNG (texturas de cara/pelo/ojo).

Formato medido en el mod de Valderrama (`face_bsm_alp.ftex`):
  cabecera FTEX (0x40 B) + tabla; los pixeles van en bloques zlib de 16 384 B,
  cada uno un tile de 128x128 en DXT5 (BC3). El numero de bloques es la cadena
  de mips: 64 + 16 + 4 + 1 = 85 para 1024x1024; 16+4+1 para 512x512, etc.
  El mip base son los ULTIMOS bloques del fichero, en orden de filas.

Uso:
  ftex_png.py ENTRADA.ftex SALIDA.png
  ftex_png.py ENTRADA.ftex SALIDA.png --mip 1     # segundo mip (512x512)

Necesita Pillow. Si el fichero no trae bloques de 16 KB, avisa y no escribe.
"""
import argparse
import io
import struct
import sys
import zlib

from PIL import Image


def bloques(d):
    """Bloques zlib de 16 384 B (tile 128x128 DXT5) en orden de fichero."""
    out = []
    for i in range(len(d) - 1):
        if d[i] != 0x78 or d[i + 1] not in (0x9C, 0xDA, 0x01):
            continue
        try:
            b = zlib.decompressobj().decompress(d[i:])
        except zlib.error:
            continue
        if len(b) == 16384:
            out.append(b)
    return out


def dds(w, h, datos):
    """Contenedor DDS DXT5 minimo para que Pillow decodifique el tile."""
    hdr = (b"DDS " + struct.pack("<I", 124) + struct.pack("<I", 0x81007) +
           struct.pack("<II", h, w) + struct.pack("<I", 0) + struct.pack("<I", 0) +
           struct.pack("<I", 1) + b"\0" * 44)
    pf = struct.pack("<I", 32) + struct.pack("<I", 4) + b"DXT5" + b"\0" * 20
    caps = struct.pack("<I", 0x1000) + b"\0" * 16
    return hdr + pf + caps + datos


def tamano_base(n):
    """Bloques del mip base a partir del total (base + base/4 + ...)."""
    for base in (1, 4, 16, 64, 256, 1024):
        total = base + base // 4 + base // 16 + base // 64
        if total == n:
            return base
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ftex")
    ap.add_argument("png")
    ap.add_argument("--mip", type=int, default=0, help="0 = base (por defecto), 1 = mitad, ...")
    a = ap.parse_args()
    d = open(a.ftex, "rb").read()
    if d[:4] != b"FTEX":
        sys.exit("no es FTEX")
    bs = bloques(d)
    base = tamano_base(len(bs))
    if not base:
        sys.exit("bloques inesperados: %d" % len(bs))
    resto = len(bs) - base
    # mip 1 tiene base/4, mip 2 base/16, mip 3 base/64
    mips = [base]
    while mips[-1] > 1:
        mips.append(mips[-1] // 4)
    if a.mip >= len(mips):
        sys.exit("mip %d; hay %d" % (a.mip, len(mips)))
    inicio = len(bs) - sum(mips[:a.mip + 1])
    n = mips[a.mip]
    lado_tiles = int(round(n ** 0.5))
    datos = bs[inicio:inicio + n]
    if len(datos) != n:
        sys.exit("faltan bloques del mip %d" % a.mip)
    lado = lado_tiles * 128
    raw = b"".join(datos)
    try:
        im = Image.open(io.BytesIO(dds(lado, lado, raw)))
        im.load()
    except Exception as e:
        sys.exit("no se pudo decodificar DXT5: %s" % e)
    im.convert("RGBA").save(a.png)
    print("%s -> %s (%dx%d, mip %d, %d bloques)" % (a.ftex, a.png, lado, lado, a.mip, n))


if __name__ == "__main__":
    main()
