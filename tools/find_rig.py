#!/usr/bin/env python3
"""Busca el rig (una tirada de matrices 4x4 ortonormales con traslaciones distintas) en un volcado de
RAM de PES 6, el que deja `tools/ppsspp_ramdump.py`.

Las matrices que el juego anima son **4x3** (12 floats: tres filas de rotación y la traslación en
9..11; el estado del GE lee S.bone[b*12+9..11]); las 19 matrices del modelo en +0x80 de 0_text.afs
son 4x4. `--stride 48` (por defecto) busca las 4x3 y `--stride 64` las 4x4. Un rig es una racha larga
de ellas; las que no son rig (identidades, normales con traslación 0, basura) caen por el filtro de
"sitios distintos".

Uso:
    python3 tools/find_rig.py ram.bin [--stride 48] [--min 10] [--distinct 6] [--top 20]

Opciones:
    --stride N     48 (4x3 del juego, por defecto) o 64 (4x4 del modelo)
    --min N        mínimo de matrices seguidas (por defecto 10; el cuerpo PS2 tiene 19 huesos)
    --distinct N   mínimo de traslaciones distintas (por defecto 6)
    --transposed   (4x4) busca la traslación en m[3], m[7], m[11] en vez de m[12..14]
    --top N        cuántas rachas imprimir (por defecto 20)
    --base ADDR    dirección de la RAM en el volcado, para imprimir direcciones del juego
    --save-dir DIR escribe cada racha (las matrices) a DIR/rig_<offset>.bin
"""
import argparse
import os
import sys

import numpy as np


def aligned_matrices(buf, off, base, stride):
    """Vista (n, stride/4) float32 de las matrices que empiezan en buf[off], con su dirección."""
    n = (len(buf) - off) // stride
    if n <= 0:
        return np.empty((0, stride // 4), np.float32), 0
    k = stride // 4
    a = np.frombuffer(buf, dtype=np.float32, count=n * k, offset=off)
    return a.reshape(n, k), base + off


def orthonormal(m, stride):
    """Las tres filas de rotación de longitud 1 (0.5..2) y perpendiculares (|cos| < 0.3)."""
    rw = 3 if stride == 48 else 4              # fila de la 4x3 o de la 4x4
    rows = [m[:, r * rw:r * rw + 3].astype(np.float32) for r in range(3)]
    ok = np.ones(len(m), bool)
    for c in rows:
        n = np.sqrt(c[:, 0] ** 2 + c[:, 1] ** 2 + c[:, 2] ** 2)
        ok &= np.isfinite(n) & (n > 0.50) & (n < 2.0)
    for a, b in ((0, 1), (0, 2), (1, 2)):
        d = rows[a][:, 0] * rows[b][:, 0] + rows[a][:, 1] * rows[b][:, 1] + rows[a][:, 2] * rows[b][:, 2]
        ok &= np.isfinite(d) & (np.abs(d) < 0.30)
    return ok


def runs(ok):
    """(inicio, longitud) de las rachas de True."""
    if not len(ok):
        return []
    d = np.diff(np.concatenate(([0], ok.astype(np.int8), [0])))
    starts = np.flatnonzero(d == 1)
    ends = np.flatnonzero(d == -1)
    return list(zip(starts.tolist(), (ends - starts).tolist()))


def translations(m, stride, transposed):
    if stride == 48:
        return m[:, [9, 10, 11]]
    if transposed:
        return m[:, [3, 7, 11]]
    return m[:, [12, 13, 14]]


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dump")
    ap.add_argument("--min", type=int, default=10)
    ap.add_argument("--distinct", type=int, default=6)
    ap.add_argument("--top", type=int, default=20)
    ap.add_argument("--base", type=lambda v: int(v, 0), default=0x08800000)
    ap.add_argument("--stride", type=int, choices=(48, 64), default=48,
                    help="48 = matrices 4x3 del juego (por defecto); 64 = 4x4 del modelo")
    ap.add_argument("--transposed", action="store_true")
    ap.add_argument("--save-dir")
    a = ap.parse_args()
    if a.min < 2 or a.distinct < 1:
        ap.error("--min >= 2 y --distinct >= 1")

    buf = np.fromfile(a.dump, dtype=np.uint8)
    print("[rig] %s: %d MB desde 0x%08X, matrices de %d B" % (a.dump, len(buf) >> 20, a.base, a.stride))
    found = []
    for off in range(0, a.stride, 4):                # cualquier alineación de 4 bytes
        m, addr = aligned_matrices(buf, off, a.base, a.stride)
        if not len(m):
            continue
        ok = orthonormal(m, a.stride)
        for start, ln in runs(ok):
            if ln < a.min:
                continue
            tr = translations(m[start:start + ln], a.stride, a.transposed)
            if not np.all(np.isfinite(tr)):
                continue
            # sitios distintos (redondeo a 1 unidad, como el chequeo del port)
            sites = np.unique(np.round(tr, 0).astype(np.int64), axis=0)
            if len(sites) < a.distinct:
                continue
            found.append((ln, addr + start * a.stride, len(sites), tr))
    found.sort(key=lambda r: (-r[0], r[1]))
    if not found:
        print("[rig] ninguna racha de %d matrices con %d sitios distintos" % (a.min, a.distinct))
        return 1
    print("[rig] %d rachas; las %d mejores:" % (len(found), min(a.top, len(found))))
    for ln, addr, nsites, tr in found[:a.top]:
        print("  %08X  %3d matrices  %2d sitios  %s" %
              (addr, ln, nsites,
               " ".join("(%.0f,%.0f,%.0f)" % tuple(tr[i]) for i in range(min(ln, 8)))))
    if a.save_dir:
        os.makedirs(a.save_dir, exist_ok=True)
        for ln, addr, nsites, tr in found[:a.top]:
            rel = addr - a.base
            raw = buf[rel:rel + ln * a.stride]
            with open(os.path.join(a.save_dir, "rig_%08X.bin" % addr), "wb") as f:
                f.write(raw.tobytes())
        print("[rig] matrices guardadas en %s" % a.save_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
