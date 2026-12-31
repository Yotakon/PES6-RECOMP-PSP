#!/usr/bin/env python3
"""Genera runtime/common/body_ids.h: qué cuerpos (modelo N, entrada 1129+N del 0_text.afs de PSP)
contienen cada bloque de vértices con huesos. El port reconoce así el modelo que el juego carga.
Uso: ids.py 0_text.afs-de-PSP > runtime/common/body_ids.h"""
import struct
import sys
import zlib

SECTOR, MODELS = 2048, 149
TRAINING = 1128          # cuerpo único del entrenamiento (peto); se anota como modelo MODELS (149)


def fnv(data):
    h = 2166136261
    for x in data:
        h = ((h ^ x) * 16777619) & 0xFFFFFFFF
    return h


def entries(f):
    first = struct.unpack("<I", f.read(4))[0]
    f.seek(0)
    raw = f.read(first * SECTOR)
    out = []
    for i in range(len(raw) // 8):
        s, c = struct.unpack_from("<II", raw, 8 * i)
        if s == 0 and c == 0:
            break
        out.append((s * SECTOR, c * SECTOR))
    return out


def vertex_blocks(d):
    a = 0
    while a < len(d) - 0x100:
        size, = struct.unpack_from("<I", d, a)
        off, = struct.unpack_from("<I", d, a + 8)
        nv, = struct.unpack_from("<I", d, a + 0x10)
        vt, = struct.unpack_from("<I", d, a + 0x2C)
        if vt & 0x3FFF == 0x522 and 0xB0 < size < 0x40000 and off < size and 0 < nv <= 2000:
            n = nv * (2 * (((vt >> 14) & 7) + 1) + 14)
            if off + n <= size and a + off + n <= len(d):
                yield d[a + off:a + off + n]
                a += max(16, size & ~15)
                continue
        a += 16


def main(path):
    table = {}
    with open(path, "rb") as f:
        toc = entries(f)
        for model, entry in [(m, 1129 + m) for m in range(MODELS)] + [(MODELS, TRAINING)]:
            off, size = toc[entry]
            f.seek(off)
            data = zlib.decompressobj().decompress(f.read(size)[0x20:])
            for block in vertex_blocks(data):
                table[fnv(block)] = table.get(fnv(block), 0) | 1 << model
    print("/* Generado por tools/body/ids.py: no editar. {hash de los vértices, modelos que los tienen} */")
    for h in sorted(table):
        m = table[h]
        print("{0x%08Xu,{0x%Xull,0x%Xull,0x%Xull}}," % (h, m & (2**64 - 1), m >> 64 & (2**64 - 1), m >> 128))


if __name__ == "__main__":
    main(sys.argv[1])
