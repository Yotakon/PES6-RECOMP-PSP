#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, rama pes6-kitserver (tools/analisis y tools/). Copia adaptada para PES6-RECOMP-PSP.
"""Decodifica los modelos VIF de una entrada de estadio de PS2 que hay en 0_text.afs de la PSP (9061 + 11k).

Uso: estadio_vif.py ENTRADA [--obj DIR] [--png ARCHIVO.png]
  Lista cada modelo del bloque 2 (cabecera `03 00 FF FF`) con los trozos, vertices e indices que salen y la caja de posiciones.
  Con --obj escribe un OBJ por modelo (posiciones / 4096); con --png dibuja una vista cenital y una lateral de todos los modelos.

Disposicion de un trozo de estadio (2026-11-23; distinta de la de los cuerpos de pes6_ps2model.py):
  UNPACK V4-16 (addr 0): cabecera con el inicio de vertices e indices; STMOD/STCYCL(cl=4, wl=1)
  UNPACK V3-32  addr 4 + 4*i : posicion, enteros con signo, 4096 = 1,0
  UNPACK V3-16  addr 5 + 4*i : normal (4096 = 1,0)
  UNPACK V2-16  addr 7 + 4*i : UV (4096 = 1,0)
  UNPACK V4-8   addr 336     : tabla auxiliar (sin interpretar)
  UNPACK V4-16  addr 356     : indices (la direccion la da la cabecera: segunda palabra, tercer valor; en trozos pequenos es 45 o parecida); cada u16 es la direccion del vertice y el bit 15 es el indicador ADC
"""
import os, struct, sys, zlib
AQUI = os.path.dirname(os.path.abspath(__file__))
import pes6_ps2model as pv  # noqa: E402

DATOS = os.environ.get('PES6_DATOS', '/projects/sandbox/data')
SIG = bytes.fromhex('0300ffff0800000080000000')


def bloque(d, k, i):
    s, n = struct.unpack_from('<II', d, 8 * k)
    c = d[s * 2048:(s + n) * 2048][0x20:]
    offs = struct.unpack_from('<5I', c, 8)
    b = c[offs[i]:]
    comp, _ = struct.unpack_from('<II', b, 4)
    return zlib.decompress(b[0x20:0x20 + comp])


def modelos(x):
    pos, p = [], 0
    while True:
        p = x.find(SIG, p)
        if p < 0:
            break
        pos.append(p)
        p += 4
    pos.append(len(x))
    return [(pos[i], x[pos[i]:pos[i + 1]]) for i in range(len(pos) - 1)]


def walk(m, start, end):
    """Cadena VIF -> lista de (addr, vn, bits, n, usn, datos). Se detiene en la primera orden que no entiende."""
    p, out = start, []
    while p + 4 <= end:
        w = struct.unpack_from('<I', m, p)[0]
        cmd, num, imm = (w >> 24) & 0x7F, (w >> 16) & 0xFF, w & 0xFFFF
        if cmd >= 0x60:
            vn, bits = ((cmd >> 2) & 3) + 1, (32, 16, 8, 5)[cmd & 3]
            sz = ((bits * vn * (num or 256) + 31) // 32) * 4
            out.append((imm & 0x3FF, vn, bits, num, (imm >> 14) & 1, m[p + 4:p + 4 + sz]))
            p += 4 + sz
        elif cmd in (0x20, 0x30, 0x31):
            p += 20
        elif cmd in (0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x10, 0x11, 0x13, 0x14, 0x15, 0x17):
            p += 4
        else:
            break
    return out


def trozo(m, c, s):
    """(posiciones, normales, uv, indices) de un trozo de estadio."""
    ops = walk(m, c + 0xB0, c + s)
    pos, nor, uv, idx = {}, {}, {}, []
    ini_idx = 100
    for addr, vn, bits, n, usn, data in ops:
        if addr == 0 and (vn, bits, n) == (4, 16, 2):  # cabecera: (0,0,inicio vertices,fin), (0,0,inicio indices,fin)
            ini_idx = struct.unpack_from('<4H', data, 8)[2]
            break
    for addr, vn, bits, n, usn, data in ops:
        if (vn, bits) == (3, 32) and addr >= 4 and n >= 1:
            for i in range(n):
                pos[addr + 4 * i] = struct.unpack_from('<3i', data, 12 * i)
        elif (vn, bits) == (3, 16) and addr >= 4 and n >= 1:
            for i in range(n):
                nor[addr + 4 * i] = struct.unpack_from('<3h', data, 6 * i)  # 6 bytes por vertice, sin relleno por quadword
        elif (vn, bits) == (2, 16) and addr >= 4 and n >= 1:
            for i in range(n):
                uv[addr + 4 * i] = struct.unpack_from('<2H', data, 4 * i)
        elif (vn, bits) == (4, 16) and addr >= ini_idx and usn == 1 and addr != 0:
            for i in range(n):
                for x in struct.unpack_from('<4H', data, 8 * i):
                    idx.append((x & 0x7FFF, x >> 15))
    return pos, nor, uv, idx


def triangulos(idx):
    """Tiras: el indicador ADC=1 marca un vertice que no cierra triangulo (inicio de tira)."""
    tris = []
    for j in range(2, len(idx)):
        if idx[j][1] == 0:
            a, b, c = idx[j - 2][0], idx[j - 1][0], idx[j][0]
            tris.append((a, b, c) if j % 2 == 0 else (b, a, c))
    return tris


def main():
    k = int(sys.argv[1])
    objdir = sys.argv[sys.argv.index('--obj') + 1] if '--obj' in sys.argv else None
    png = sys.argv[sys.argv.index('--png') + 1] if '--png' in sys.argv else None
    d = open(os.path.join(DATOS, '0_text.afs'), 'rb').read()
    x = bloque(d, k, 2)
    todos = []
    for mi, (p0, m) in enumerate(modelos(x)):
        chs = pv.ps2_chunks(m)
        nv = ni = faltan = nt = 0
        V, F = [], []
        for c, s in chs:
            pos, nor, uv, idx = trozo(m, c, s)
            base = len(V)
            keys = sorted(pos)
            ix = {a: base + i + 1 for i, a in enumerate(keys)}
            V.extend(pos[a] for a in keys)
            nv += len(keys)
            ni += len(idx)
            for t in triangulos(idx):
                if all(a in ix for a in t):
                    F.append(tuple(ix[a] for a in t))
                else:
                    faltan += 1
        nt = len(F)
        lo = [min(v[a] for v in V) / 4096 for a in range(3)] if V else None
        hi = [max(v[a] for v in V) / 4096 for a in range(3)] if V else None
        print('modelo %2d @%#8x len %7d trozos %3d vertices %6d indices %6d triangulos %6d huerfanos %4d  caja %s .. %s' %
              (mi, p0, len(m), len(chs), nv, ni, nt, faltan,
               [round(v, 1) for v in lo] if lo else '-', [round(v, 1) for v in hi] if hi else '-'))
        todos.append((mi, V, F))
        if objdir and F:
            os.makedirs(objdir, exist_ok=True)
            with open(os.path.join(objdir, '%d_m%02d.obj' % (k, mi)), 'w') as f:
                for v in V:
                    f.write('v %g %g %g\n' % (v[0] / 4096, v[1] / 4096, v[2] / 4096))
                for t in F:
                    f.write('f %d %d %d\n' % t)
    if png:
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt
        from matplotlib.collections import LineCollection
        fig, ax = plt.subplots(1, 2, figsize=(16, 8))
        for mi, V, F in todos:
            for (a, b), pl in (((0, 2), ax[0]), ((0, 1), ax[1])):
                segs = []
                for t in F[::1]:
                    p = [(V[i - 1][a] / 4096, V[i - 1][b] / 4096) for i in t]
                    segs += [(p[0], p[1]), (p[1], p[2]), (p[2], p[0])]
                pl.add_collection(LineCollection(segs, linewidths=0.2))
        for pl, tt in ((ax[0], 'vista cenital (x, z)'), (ax[1], 'vista lateral (x, y)')):
            pl.autoscale(); pl.set_aspect('equal'); pl.set_title(tt)
        fig.savefig(png, dpi=90)


if __name__ == '__main__':
    main()
