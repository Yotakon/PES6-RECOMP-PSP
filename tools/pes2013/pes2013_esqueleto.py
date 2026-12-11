#!/usr/bin/env python3
"""Extrae el esqueleto (huesos KTMDL) de una entrada de un IMG de PES 2013 PC.

Procedencia: copia de `~/PES-PSP/kitserver11/tools/pes2013_esqueleto.py` (repo
Yotakon/PES-PSP, rama PES2011PSP) para el port nativo de PES 2013.

Por cada bloque KTMDL de la entrada escribe:
  <nombre>_chunkN.ktmdl          bloque tal cual (descomprimido)
  <nombre>_chunkN_huesos.txt     indice, padre, x, y, z (traslacion de la matriz bind)
  <nombre>_chunkN_matrices.txt   matriz bind 4x4 fila mayor + padre
  <nombre>.bin                   entrada completa tal cual esta en el AFS (WESYS)

KTMDL: cabecera 0xC0 B; boneCount en +0x18, boneOffset (i32) en +0x1C;
hueso 0xB0 B: matriz 4x4 float en +0x10 (bind, traslacion en la 4a fila),
invertMatrix en +0x50, padre i32 en +0xAC.

Uso:
  pes2013_esqueleto.py IMG ID [--salida DIR] [--sin-bin]

Ejemplos:
  pes2013_esqueleto.py ".../dt09.img" 357 --salida /sdcard/Download/esqueletos
  pes2013_esqueleto.py ".../dt0c.img" 1
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pes2013_img as IMG


def main():
    ap = argparse.ArgumentParser(description="Extrae huesos KTMDL (padres + bind) de PES 2013.")
    ap.add_argument("img")
    ap.add_argument("id", type=lambda s: int(s, 0), help="unnamed_ID")
    ap.add_argument("--salida", default=".")
    ap.add_argument("--sin-bin", action="store_true", help="no escribir la entrada completa")
    args = ap.parse_args()

    f, n, _, ents = IMG.abrir_img(args.img)
    if not 0 <= args.id - 1 < n or not ents[args.id - 1][1]:
        sys.exit("ID fuera de rango o vacio")
    datos = IMG.leer_entrada(f, ents, args.id - 1)
    _, _, cuerpo = IMG.descomprimir(datos)
    if cuerpo is None:
        sys.exit("la entrada no es WESYS")
    os.makedirs(args.salida, exist_ok=True)
    nombre = "unnamed_%d" % args.id
    if not args.sin_bin:
        with open(os.path.join(args.salida, nombre + ".bin"), "wb") as g:
            g.write(datos)
    k = struct.unpack_from("<I", cuerpo, 0)[0]
    for ci in range(k):
        o, s, _ = struct.unpack_from("<III", cuerpo, 8 + 12 * ci)
        if not s:
            continue
        c = cuerpo[o:o + s]
        if not c.startswith(b"KTMDL"):
            continue
        bc = struct.unpack_from("<I", c, 0x18)[0]
        bo = struct.unpack_from("<i", c, 0x1C)[0]
        base = os.path.join(args.salida, "%s_chunk%d" % (nombre, ci))
        with open(base + ".ktmdl", "wb") as g:
            g.write(c)
        with open(base + "_huesos.txt", "w") as g:
            g.write("# %s chunk %d: %d huesos\n# idx parent x y z\n" % (nombre, ci, bc))
            for b in range(bc):
                q = bo + b * 0xB0
                m = struct.unpack_from("<16f", c, q + 0x10)
                par = struct.unpack_from("<i", c, q + 0xAC)[0]
                g.write("%3d %4d %.4f %.4f %.4f\n" % (b, par, m[12], m[13], m[14]))
        with open(base + "_matrices.txt", "w") as g:
            g.write("# %s chunk %d: %d huesos; matriz bind 4x4 (fila mayor) + padre\n" %
                    (nombre, ci, bc))
            for b in range(bc):
                q = bo + b * 0xB0
                m = struct.unpack_from("<16f", c, q + 0x10)
                par = struct.unpack_from("<i", c, q + 0xAC)[0]
                g.write("bone %d parent %d\n" % (b, par))
                for r in range(4):
                    g.write("  %.6f %.6f %.6f %.6f\n" % tuple(m[4 * r:4 * r + 4]))
        print("%s chunk %d: %d huesos -> %s.ktmdl" % (nombre, ci, bc, base))


if __name__ == "__main__":
    main()
