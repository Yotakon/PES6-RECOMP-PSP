#!/usr/bin/env python3
"""Saca los 149 cuerpos VIF (entradas 996-1144) del 0_text.afs de tu copia de PES 6 PS2.

Uso:  python sacar_vif.py 0_text.afs [carpeta_de_salida]
La carpeta por defecto es "models"; copia sus .vif a PES6Recomp/mods/models/ en el teléfono.
"""
import os
import struct
import sys

FIRST, LAST = 996, 1144


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    out = sys.argv[2] if len(sys.argv) == 3 else "models"
    with open(sys.argv[1], "rb") as afs:
        magic, count = struct.unpack("<4sI", afs.read(8))
        if magic != b"AFS\0" or count <= LAST:
            sys.exit("Ese archivo no es el 0_text.afs de PES 6 PS2.")
        table = afs.read(8 * count)
        os.makedirs(out, exist_ok=True)
        for i in range(FIRST, LAST + 1):
            offset, size = struct.unpack_from("<II", table, 8 * i)
            afs.seek(offset)
            data = afs.read(size)
            # los cuerpos empiezan por 00 06 01 00; otra cosa es otro juego u otra edición
            if len(data) != size or data[:4] != b"\x00\x06\x01\x00":
                sys.exit(f"La entrada {i} no es un cuerpo VIF: ¿es el 0_text.afs de PES 6 PS2?")
            with open(os.path.join(out, f"body{i:04d}.vif"), "wb") as f:
                f.write(data)
    print(f"Listo: {LAST - FIRST + 1} modelos en {out}")


if __name__ == "__main__":
    main()
