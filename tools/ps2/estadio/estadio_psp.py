#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, rama pes6-kitserver (tools/analisis y tools/). Copia adaptada para PES6-RECOMP-PSP.
"""Lee los modelos de estadio de la PSP (0_text.afs, entradas 9581-9584): trozos con lista de comandos de la GPU y vertices.

Uso: estadio_psp.py ENTRADA [--obj DIR]
  Por cada modelo del bloque 2 lista los trozos (VERTEXTYPE, tamano de vertice, vertices, bytes sobrantes tras los vertices) y la caja de
  posiciones. Con --obj escribe un OBJ por modelo (posiciones tal cual, sin escalar).

Formato de un trozo (comprobado en 9581 y 9583, 290 trozos; 2026-11-23):
  +0x00 tamano del trozo, +0x10 n.o de vertices, +0x2C VERTEXTYPE; lista de comandos de la GPU desde +0xB0 hasta RET (0x0B), y detras
  los vertices (n * tamano; sobran 4 o 12 bytes de relleno al final).
  Vertice de estadio: [pesos si VERTEXTYPE los pide] UV u16 x 2 (0x8000 + u * 0x1000) | color RGBA8888 | posicion float x 3 (sin normal).
  VERTEXTYPE vistos: 0x019E (20 bytes, 228 trozos), 0x459E (24), 0xC59E (28, 4 pesos u16), 0x1051E (32)... la posicion son siempre los ultimos 12 bytes.
"""
import os, struct, sys
AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI)
import estadio_vif as ev  # noqa: E402
import pes6_ps2model as pv  # noqa: E402

DATOS = os.environ.get('PES6_DATOS', '/projects/sandbox/data')

def tam_vertice(vt):
    """Tamano segun el VERTEXTYPE de la GPU (UV, color, normal, posicion, pesos; cada campo alineado a su tamano)."""
    sz = {0: 0, 1: 1, 2: 2, 3: 4}
    tex, col, nor, pos, wt = vt & 3, (vt >> 2) & 7, (vt >> 5) & 3, (vt >> 7) & 3, (vt >> 9) & 3
    nw = ((vt >> 14) & 7) + 1
    off, mx = 0, 1
    def add(n, a):
        nonlocal off, mx
        off = (off + a - 1) // a * a + n
        mx = max(mx, a)
    if wt: add(sz[wt] * nw, sz[wt])
    if tex: add({1: 2, 2: 4, 3: 8}[tex], sz[tex])
    if col: add({4: 2, 5: 2, 6: 2, 7: 4}[col], min({4: 2, 5: 2, 6: 2, 7: 4}[col], 4))
    if nor: add({1: 3, 2: 6, 3: 12}[nor], sz[nor])
    if pos: add({1: 3, 2: 6, 3: 12}[pos], sz[pos])
    return (off + mx - 1) // mx * mx


def trozos(m):
    for c, s in pv.ps2_chunks(m):
        nv = struct.unpack_from('<I', m, c + 0x10)[0]
        vt = struct.unpack_from('<I', m, c + 0x2C)[0]
        p = c + 0xB0
        while struct.unpack_from('<I', m, p)[0] >> 24 != 0x0B:
            p += 4
        yield c, s, nv, vt, p + 4


def main():
    k = int(sys.argv[1])
    objdir = sys.argv[sys.argv.index('--obj') + 1] if '--obj' in sys.argv else None
    d = open(os.path.join(DATOS, '0_text.afs'), 'rb').read()
    x = ev.bloque(d, k, 2)
    for mi, (p0, m) in enumerate(ev.modelos(x)):
        lo, hi, tot, malos, vts = [1e9] * 3, [-1e9] * 3, 0, 0, set()
        pts = []
        for c, s, nv, vt, datos in trozos(m):
            vs = tam_vertice(vt)
            vts.add((hex(vt), vs))
            if c + s - datos - nv * vs not in (4, 12, 0):
                malos += 1
            for i in range(nv):
                q = datos + vs * i + vs - 12
                v = struct.unpack_from('<3f', m, q)
                pts.append(v)
                for a in range(3):
                    lo[a] = min(lo[a], v[a]); hi[a] = max(hi[a], v[a])
            tot += nv
        print('modelo %2d @%#8x trozos %3d vertices %6d tamano_raro %d vtype %s caja %s .. %s' %
              (mi, p0, len(pv.ps2_chunks(m)), tot, malos, sorted(vts), [round(a) for a in lo], [round(a) for a in hi]))
        if objdir and pts:
            os.makedirs(objdir, exist_ok=True)
            with open(os.path.join(objdir, '%d_m%02d.obj' % (k, mi)), 'w') as f:
                for v in pts:
                    f.write('v %g %g %g\n' % v)


if __name__ == '__main__':
    main()
