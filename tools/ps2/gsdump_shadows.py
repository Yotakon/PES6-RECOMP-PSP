#!/usr/bin/env python3
"""Analiza las sombras y capas oscuras de un GS dump de PES 6 PS2.

Uso:
  gsdump_shadows.py frames DUMP.gs|DUMP.gs.zst
  gsdump_shadows.py scan   DUMP [--frame N]
  gsdump_shadows.py group  DUMP --group N [--frame N] [--out DIR]
  gsdump_shadows.py lights DUMP --group N [--frame N]

  frames  Compara los frames del dump (hash, grupos, vertices, ADC) y resume si
          son iguales o solo hay microvariaciones.
  scan    Lista grupos oscuros (color de vertice negro o casi negro) con su
          estado GS, caja en pantalla y histograma de alfas. Sirve para separar
          la pasada de sombras (g033 en el dump de referencia) de otros grupos
          negros degenerados o texturados.
  group   Reconstruye los triangulos de un grupo con la regla del GS: un vertice
          con ADC=1 no dibuja el triangulo que acaba en el, pero la tira sigue;
          el resto de vertices cierra (j-2,j-1,j) con la paridad de tira (j
          impar intercambia b y c). Separa componentes conexas por coordenadas,
          resume triangulos, caja, alfas y z, y opcionalmente escribe PNGs de
          previsualizacion en --out.
  lights  Para un grupo con varias copias de una misma malla (una por foco),
          agrupa las copias por topologia, estima la altura relativa de cada
          vertice de la plantilla y las direcciones de proyeccion en pantalla.

Formato del dump: cabecera 0xFFFFFFFF (GS dump moderno), estado congelado con
VRAM de 4 MB, bloque de registros privados de 0x2000 B y paquetes GIF; se
reutilizan el lector y el parseo de gsdump_inspect.py. Solo biblioteca estandar.
"""
import argparse
import collections
import hashlib
import math
import os
import struct
import sys
import zlib

AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI)
import gsdump_inspect as G  # noqa: E402


def load_groups(dump, frame):
    d = G.load_dump(dump)
    hdr = G.read_header(d, dump)
    frames = G.read_packets(d, hdr)
    if frame < 0 or frame >= len(frames):
        sys.exit('gsdump_shadows: frame %d fuera de rango (0..%d)' % (frame, len(frames) - 1))
    groups, _ = G.parse_gif_frame(frames[frame][1])
    return d, hdr, frames, groups


def is_dark_group(g):
    cols = {(v[3], v[4], v[5]) for v in g['verts']}
    return all(max(c) <= 8 for c in cols)


def cmd_frames(a):
    d = G.load_dump(a.dump)
    hdr = G.read_header(d, a.dump)
    frames = G.read_packets(d, hdr)
    print('dump %s: %d frames' % (a.dump, len(frames)))
    parsed = []
    for i, (field, trs, cnt) in enumerate(frames):
        data = b''.join(trs)
        gs, _ = G.parse_gif_frame(trs)
        parsed.append(gs)
        print('  f%d field=%d bytes=%d sha256=%s grupos=%d verts=%d adc=%d' % (
            i, field, len(data), hashlib.sha256(data).hexdigest()[:16], len(gs),
            sum(g['count'] for g in gs), sum(g['adc'] for g in gs)))
    if len(parsed) > 1:
        g0 = parsed[0]
        for fi in range(1, len(parsed)):
            gi = parsed[fi]
            if len(gi) != len(g0):
                print('  f0 vs f%d: distinto numero de grupos' % fi)
                continue
            keys = sum(1 for x, y in zip(g0, gi) if x['key'] != y['key'])
            cdiff = sum(1 for x, y in zip(g0, gi) if x['count'] != y['count'])
            vdiff = sum(1 for x, y in zip(g0, gi) for p, q in zip(x['verts'], y['verts']) if p != q)
            gdiff = sum(1 for x, y in zip(g0, gi) if x['verts'] != y['verts'])
            md = 0
            for x, y in zip(g0, gi):
                for p, q in zip(x['verts'], y['verts']):
                    md = max(md, abs(p[0] - q[0]), abs(p[1] - q[1]), abs(p[2] - q[2]))
            print('  f0 vs f%d: estados distintos=%d conteos=%d grupos_con_diff=%d verts_distintos=%d max_delta_xyz=%d/16 px' % (
                fi, keys, cdiff, gdiff, vdiff, md))
    return 0


def cmd_scan(a):
    _, _, frames, groups = load_groups(a.dump, a.frame)
    print('frame %d: %d grupos, %d vertices' % (a.frame, len(groups), sum(g['count'] for g in groups)))
    print('grupos oscuros (RGB <= 8 en todos sus vertices):')
    for gi, g in enumerate(groups):
        if not is_dark_group(g):
            continue
        s = G.decode_state(g['key'])
        xs = [(v[0] - s['ofx']) / 16.0 for v in g['verts']]
        ys = [(v[1] - s['ofy']) / 16.0 for v in g['verts']]
        ah = collections.Counter(v[6] for v in g['verts'])
        cols = collections.Counter((v[3], v[4], v[5], v[6]) for v in g['verts'])
        print('g%03d n=%4d adc=%4d prim=%X type=%d tme=%d fge=%d abe=%d iip=%d '
              'ate=%d atst=%d zte=%d ztst=%d alpha=%02X %s bbox=%.1f..%.1f,%.1f..%.1f '
              'alfas=%s colores=%d' % (
                  gi, g['count'], g['adc'], s['prim_raw'], s['ptype'], s['tme'], s['fge'], s['abe'],
                  s['iip'], s['ate'], s['atst'], s['zte'], s['ztst'], s['alpha'],
                  G.blend_recipe(s), min(xs), max(xs), min(ys), max(ys),
                  sorted(ah.items()), len(cols)))
    return 0


def reconstruct_tris(g, state):
    """Devuelve (tris, verts) con la regla ADC + paridad de tira del GS."""
    V = g['verts']
    tris = []
    for j in range(2, len(V)):
        if V[j][11]:          # ADC=1: no hay drawing kick; el vertice entra en la cola
            continue
        a, b, c = j - 2, j - 1, j
        if j & 1:
            b, c = c, b
        tris.append((a, b, c))
    return tris


def components_from_tris(V, tris):
    parent = {}

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[ra] = rb

    for v in V:
        parent.setdefault((v[0], v[1], v[2]), (v[0], v[1], v[2]))
    for a, b, c in tris:
        ks = [(V[k][0], V[k][1], V[k][2]) for k in (a, b, c)]
        union(ks[0], ks[1])
        union(ks[1], ks[2])
    comps = collections.OrderedDict()
    for t in tris:
        r = find((V[t[0]][0], V[t[1]][1] * 0 + V[t[0]][1], V[t[0]][2]))
        comps.setdefault(r, []).append(t)
    return sorted(comps.values(), key=lambda x: -len(x))


def write_png_rgb(path, w, h, rgb):
    raw = b''.join(b'\x00' + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def chunk(tag, data):
        c = tag + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(raw, 6)))
        f.write(chunk(b'IEND', b''))


def render_component(path, V, tris, state, scale=2):
    ofx, ofy = state['ofx'], state['ofy']
    xs = [(V[k][0] - ofx) / 16.0 for t in tris for k in t]
    ys = [(V[k][1] - ofy) / 16.0 for t in tris for k in t]
    x0, x1, y0, y1 = min(xs) - 2, max(xs) + 2, min(ys) - 2, max(ys) + 2
    x1 = max(x1, x0 + 4)
    y1 = max(y1, y0 + 4)
    w, h = int((x1 - x0) * scale) + 1, int((y1 - y0) * scale) + 1
    w = min(w, 1600)
    h = min(h, 1200)
    buf = bytearray([245]) * (w * h * 3)

    def put(px, py, col):
        if 0 <= px < w and 0 <= py < h:
            o = (py * w + px) * 3
            buf[o] = buf[o + 1] = buf[o + 2] = col

    for a, b, c in tris:
        pa = ((V[a][0] - ofx) / 16.0, (V[a][1] - ofy) / 16.0)
        pb = ((V[b][0] - ofx) / 16.0, (V[b][1] - ofy) / 16.0)
        pc = ((V[c][0] - ofx) / 16.0, (V[c][1] - ofy) / 16.0)
        # escala y bbox
        def P(p):
            return ((p[0] - x0) * scale, (p[1] - y0) * scale)
        A, B, C = P(pa), P(pb), P(pc)
        den = (B[1] - C[1]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[1] - C[1])
        if abs(den) < 1e-9:
            continue
        mnx = max(0, int(min(A[0], B[0], C[0])))
        mxx = min(w - 1, int(max(A[0], B[0], C[0])) + 1)
        mny = max(0, int(min(A[1], B[1], C[1])))
        mxy = min(h - 1, int(max(A[1], B[1], C[1])) + 1)
        al = (V[a][6] + V[b][6] + V[c][6]) / 3.0
        col = max(0, min(230, int(245 - al * 8)))
        for py in range(mny, mxy + 1):
            for px in range(mnx, mxx + 1):
                l1 = ((B[1] - C[1]) * (px + 0.5 - C[0]) + (C[0] - B[0]) * (py + 0.5 - C[1])) / den
                l2 = ((C[1] - A[1]) * (px + 0.5 - C[0]) + (A[0] - C[0]) * (py + 0.5 - C[1])) / den
                l3 = 1 - l1 - l2
                if l1 >= -1e-6 and l2 >= -1e-6 and l3 >= -1e-6:
                    put(px, py, col)
    write_png_rgb(path, w, h, buf)


def cmd_group(a):
    _, _, _, groups = load_groups(a.dump, a.frame)
    if a.group < 0 or a.group >= len(groups):
        sys.exit('gsdump_shadows: grupo %d fuera de rango (%d grupos)' % (a.group, len(groups)))
    g = groups[a.group]
    s = G.decode_state(g['key'])
    V = g['verts']
    tris = reconstruct_tris(g, s)
    comps = components_from_tris(V, tris)
    print('g%03d n=%d adc=%d tris=%d componentes=%d prim=%X tme=%d fge=%d abe=%d iip=%d '
          'ate=%d zte=%d ztst=%d alpha=%02X %s' % (
              a.group, g['count'], g['adc'], len(tris), len(comps), s['prim_raw'], s['tme'],
              s['fge'], s['abe'], s['iip'], s['ate'], s['zte'], s['ztst'], s['alpha'],
              G.blend_recipe(s)))
    out = a.out
    if out:
        os.makedirs(out, exist_ok=True)
        render_component(os.path.join(out, 'grupo%03d.png' % a.group), V, tris, s, scale=a.scale)
    for ci, ts in enumerate(comps):
        pts = [V[k] for t in ts for k in t]
        xs = [(v[0] - s['ofx']) / 16.0 for v in pts]
        ys = [(v[1] - s['ofy']) / 16.0 for v in pts]
        zs = [v[2] for v in pts]
        al = [v[6] for v in pts]
        uniq = len({(v[0], v[1], v[2]) for v in pts})
        areasum = 0.0
        for a_, b_, c_ in ts:
            xa, ya = V[a_][0], V[a_][1]
            xb, yb = V[b_][0], V[b_][1]
            xc, yc = V[c_][0], V[c_][1]
            areasum += abs((xb - xa) * (yc - ya) - (yb - ya) * (xc - xa)) / 2.0 / 256.0
        print('  c%d tris=%d uniq_xyz=%d bbox=%.2f..%.2f,%.2f..%.2f area_px2=%.1f '
              'z=%d..%d alpha=%s' % (
                  ci, len(ts), uniq, min(xs), max(xs), min(ys), max(ys), areasum,
                  min(zs), max(zs), sorted(collections.Counter(al).items())))
        if out:
            render_component(os.path.join(out, 'grupo%03d_c%d.png' % (a.group, ci)), V, ts, s, scale=a.scale)
    return 0


def cmd_lights(a):
    """Factoriza copias de una misma plantilla (misma topologia) si hay >=2 copias."""
    _, _, _, groups = load_groups(a.dump, a.frame)
    if a.group < 0 or a.group >= len(groups):
        sys.exit('gsdump_shadows: grupo %d fuera de rango' % a.group)
    g = groups[a.group]
    s = G.decode_state(g['key'])
    V = g['verts']
    tris = reconstruct_tris(g, s)
    comps = components_from_tris(V, tris)
    # por componente, mapa de vertices unicos y secuencia de triangulos por ids
    copies = []
    for ts in comps:
        vmap, pts, ti = {}, [], []
        for t in ts:
            ids = []
            for k in t:
                key = (V[k][0], V[k][1], V[k][2])
                if key not in vmap:
                    vmap[key] = len(pts)
                    pts.append(((V[k][0] - s['ofx']) / 16.0, (V[k][1] - s['ofy']) / 16.0,
                                V[k][2], V[k][6]))
                ids.append(vmap[key])
            ti.append(tuple(ids))
        copies.append((pts, ti))
    bysig = collections.defaultdict(list)
    for pts, ti in copies:
        bysig[tuple(ti)].append(pts)
    print('g%03d: %d componentes; topologias distintas=%d' % (a.group, len(copies), len(bysig)))
    for bi, (sig, plist) in enumerate(sorted(bysig.items(), key=lambda kv: -len(kv[1]))):
        print('  topologia %d: %d copias, %d tris, %d vertices unicos' % (
            bi, len(plist), len(sig), len(plist[0])))
        if len(plist) < 2:
            continue
        nv = len(plist[0])
        # con la copia 0 como referencia, h relativa por vertice = max desplazamiento lineal
        mags = []
        for v in range(nv):
            mags.append(max(math.hypot(p[v][0] - plist[0][v][0], p[v][1] - plist[0][v][1])
                            for p in plist[1:]))
        hmax = max(mags) or 1.0
        print('    h relativa por vertice (0=suelo, 1=cima):')
        for v in range(nv):
            print('      v%02d h=%.3f alpha=%s' % (v, mags[v] / hmax, plist[0][v][3]))
        print('    desplazamientos en pantalla desde la copia 0 (copia k - copia 0):')
        for k in range(1, len(plist)):
            ds = []
            for v in range(nv):
                if mags[v] / hmax > 0.2:
                    ds.append(((plist[k][v][0] - plist[0][v][0]) / (mags[v] / hmax),
                               (plist[k][v][1] - plist[0][v][1]) / (mags[v] / hmax)))
            mx = sum(x for x, _ in ds) / len(ds)
            my = sum(y for _, y in ds) / len(ds)
            print('      copia %d: d≈(%.2f, %.2f) px por altura=1' % (k, mx, my))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('frames')
    p.add_argument('dump')
    p.set_defaults(fn=cmd_frames)
    p = sub.add_parser('scan')
    p.add_argument('dump')
    p.add_argument('--frame', type=int, default=0)
    p.set_defaults(fn=cmd_scan)
    p = sub.add_parser('group')
    p.add_argument('dump')
    p.add_argument('--group', type=int, default=33)
    p.add_argument('--frame', type=int, default=0)
    p.add_argument('--out')
    p.add_argument('--scale', type=int, default=2)
    p.set_defaults(fn=cmd_group)
    p = sub.add_parser('lights')
    p.add_argument('dump')
    p.add_argument('--group', type=int, default=33)
    p.add_argument('--frame', type=int, default=0)
    p.set_defaults(fn=cmd_lights)
    a = ap.parse_args()
    return a.fn(a)


if __name__ == '__main__':
    sys.exit(main())
