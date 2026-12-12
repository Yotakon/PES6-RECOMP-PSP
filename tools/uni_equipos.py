#!/usr/bin/env python3
"""Genera la guía de equipos de PES 6 PSP para `mods/uni/equipos.txt` (Kitserver).

Cada equipo tiene su kit en la entrada K de 0_text.afs `5606 + 12*id + 3*ranura`
(ga 0, gb 3 porteros; pa 6, pb 9 jugadores). El id es el de la tabla del juego
(0x089AA89C, docs/21 §2c); los nombres salen de la lista del comentarista original
(`tools/commentary/teams_s_sound_original.txt`, que trae el id en la primera columna).

Las texturas de kit son 2:1: PSP 256x128 (+128x64), PS2 512x256 (el mismo atlas al
doble) y HD de Kitserver 1024x512. El orden de equipos del PS2 no es el de la PSP: el
id de esta guía es el de PSP y el equivalente de PS2 se saca emparejando por imagen.

Uso:
    python3 tools/uni_equipos.py [SALIDA]        (por defecto tools/data/uni_equipos.txt)
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAMES = os.path.join(ROOT, "tools", "commentary", "teams_s_sound_original.txt")
BASE = 5606


def rows():
    out = []
    with open(NAMES, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(r"^(\d+)\s+(\d+)\s+#\s*(.+?)\s*$", line)
            if m:
                out.append((int(m.group(1)), m.group(3)))
    out.sort()
    return out


def main(argv):
    if len(argv) > 1 and argv[1] in ("-h", "--help"):
        print(__doc__)
        return 0
    dest = argv[1] if len(argv) > 1 else os.path.join(ROOT, "tools", "data", "uni_equipos.txt")
    r = rows()
    out = [
        "LISTA DE EQUIPOS DE PES 6 PSP (ULES00476) Y SU ID DE KIT",
        "=" * 62,
        "",
        "id   = indice del equipo en la tabla del juego (0x089AA89C); es el mismo que usa el",
        "       kit: entrada K de 0_text.afs = 5606 + 12*id + 3*ranura.",
        "       ranuras: ga 0, gb 3 (porteros, 3 imagenes), pa 6, pb 9 (jugadores, 2 imagenes).",
        "tipo = seleccion (0-63, incluidas las clasicas) | club (64 en adelante).",
        "",
        "TEXTURAS: 2:1. PSP 256x128 (+128x64); PS2 512x256 (el mismo atlas al doble);",
        "HD de Kitserver 1024x512. NO se usan cuadradas.",
        "El ORDEN DE EQUIPOS DEL PS2 NO ES EL MISMO que el de la PSP: el id de arriba es el de",
        "PSP; para sacar el kit equivalente de PS2 hay que emparejarlos por la imagen",
        "(pes6_kbin.py match, de PES-PSP).",
        "",
        "  id  tipo       ga    gb    pa    pb    NOMBRE",
        "-" * 62,
    ]
    for i, name in r:
        tipo = "seleccion" if i < 64 else "club     "
        out.append("%4d  %s  %5d %5d %5d %5d  %s" %
                   (i, tipo, BASE + 12 * i, BASE + 12 * i + 3, BASE + 12 * i + 6,
                    BASE + 12 * i + 9, name))
    with open(dest, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print("[uni] %d equipos -> %s" % (len(r), dest))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
