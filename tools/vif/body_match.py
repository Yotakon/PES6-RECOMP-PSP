#!/usr/bin/env python3
"""Empareja los modelos de cuerpo de PS2 con los de PSP por geometria (sin abrir el juego).

Los dos juegos guardan los cuerpos en el mismo orden de entradas (PSP 1129+n, PS2 996+n), pero eso
hay que comprobarlo: aqui se comparan los conjuntos de POSICIONES (x,y,z en s16) de cada modelo PS2
con cada modelo PSP y se busca el emparejamiento de maxima coincidencia. Si el mejor para el cuerpo
PS2 n es el PSP n, el offset 1129/996 es correcto.

Uso: body_match.py <psp_0_text.afs> <ps2_0_text.afs> [--models 16] [--block 0]
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "..", "..", "PES-PSP", "kitserver11", "tools", "pes6_port"))
import pes6_afs          # noqa: E402
import pes6_models as pm  # noqa: E402
import pes6_ps2model as p2  # noqa: E402

FIRST_PSP, FIRST_PS2 = 1129, 996


def psp_positions(path, entry):
    f = open(path, "rb")
    fmt, ents = pes6_afs.read_toc(f)
    parts = pm.load_model(f, ents, entry)
    f.close()
    if not parts or len(parts) < 2:
        return set()
    out = set()
    for ch in pm.parse_chunks(parts[1]):
        for _t, strip in ch["strips"]:
            for v in strip:
                p = v.get("p")
                if p:
                    # el lector PSP da las posiciones normalizadas a 1.0; se pasan a unidades s16
                    out.add((int(round(p[0] * 32768)), int(round(p[1] * 32768)), int(round(p[2] * 32768))))
    return out


def ps2_positions(path, entry, block):
    f = open(path, "rb")
    fmt, ents = pes6_afs.read_toc(f)
    data = p2.load_block(path, entry, block) if hasattr(p2, "load_block") else None
    f.close()
    if data is None:
        return set()
    out = set()
    for c, s in p2.ps2_chunks(data):
        mem, idx = p2.chunk_mesh(data, c, s)
        for a, _adc in idx:
            p = mem.get(a)
            if p:
                out.add((p[0], p[1], p[2]))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("psp")
    ap.add_argument("ps2")
    ap.add_argument("--models", type=int, default=16)
    ap.add_argument("--block", type=int, default=0)
    a = ap.parse_args()

    psp = [psp_positions(a.psp, FIRST_PSP + i) for i in range(a.models)]
    print("%d modelos PSP, %d modelos PS2 (bloque %d)" % (a.models, a.models, a.block))
    print("      " + "".join("%6d" % i for i in range(a.models)))
    best = []
    for n in range(a.models):
        ps = ps2_positions(a.ps2, FIRST_PS2 + n, a.block)
        row = []
        for i in range(a.models):
            if not ps or not psp[i]:
                row.append(0.0)
                continue
            row.append(100.0 * len(ps & psp[i]) / len(ps))
        b = max(range(a.models), key=lambda i: row[i])
        best.append((row[b], b))
        print("PS2 %2d" % n + "".join("%6.1f" % v for v in row) + "   mejor PSP %d (%.1f%%)" % (b, row[b]))
    ok = sum(1 for n, (pct, b) in enumerate(best) if b == n)
    print("emparejados en el mismo orden: %d/%d" % (ok, a.models))
    return 0 if ok == a.models else 1


if __name__ == "__main__":
    sys.exit(main())
