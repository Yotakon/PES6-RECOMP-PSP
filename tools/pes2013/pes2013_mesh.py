#!/usr/bin/env python3
"""Previsualiza una animacion de PES 2013 PC pintando la MALLA real del jugador.

Procedencia: copia de `~/PES-PSP/kitserver11/tools/pes2013_mesh.py` (repo
Yotakon/PES-PSP, rama PES2011PSP) para el port nativo de PES 2013.

Modelo: bloque KTMDL de 19 huesos de `dt0c.img` (por defecto `unnamed_1`, chunk 2).
  Cabecera 0xC0 B; hueso 0xB0 B (matriz 4x4 float en +0x10, padre i32 en +0xAC);
  paquete 0x60 B (streamInfoCount/Offset +0x10/+0x14, paleta +0x18/+0x1C,
  indices +0x20/+0x24, primitivo +2); streamInfo 0x20 B (streamOffset +0,
  numVertex +4, stride +9, elementCount +0x0A, elementOffset +0x0C, tipo +0x14);
  elemento 4 B (stream, offset, formato, semantica). Los datos de un stream estan en
  streamInfoOffset + streamOffset; los elementos, en streamInfoOffset + elementOffset.
  La matriz de bind va en convencion de FILAS: su rotacion real es la transpuesta.

Animacion: pista de rotacion de `dt0e.img` (cuaternion empaquetado de 48 bits, ver
  pes2013_anim.py), local absoluta: W[h] = W[padre] * q[h] (incluye el bind).

Skinning: p' = sum(w_i * (W[b_i] * B[b_i]^-1) * p) con la paleta de huesos del paquete.
Rasterizado propio con z-buffer y sombreado plano (sin dependencias externas).

Uso:
  pes2013_mesh.py IMG_DT0E ID --clip K [--dt0c DT0C] [--vista lado|frente]
                 [--escala 120] [--fotogramas 0,3,6] [--secuencia DIR] [--salida PNG]
  pes2013_mesh.py IMG_DT0E ID --clip K --secuencia /tmp/frames   # todos los fotogramas

Ejemplos:
  pes2013_mesh.py ".../dt0e.img" 5 --clip 7 --salida /tmp/malla.png --fotogramas 4
  pes2013_mesh.py ".../dt0e.img" 5 --clip 7 --secuencia /tmp/frames --escala 120
"""
import argparse
import math
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pes2013_img as IMG
import pes2013_anim as ANIM

FMT = {0x00: ("f", 1), 0x01: ("f", 2), 0x02: ("f", 3), 0x0B: ("B", 4)}
SEM_W, SEM_IDX = 0x20, 0x21


def mm(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def mv(a, v):
    return [sum(a[i][k] * v[k] for k in range(3)) for i in range(3)]


def tr(a):
    return [[a[j][i] for j in range(3)] for i in range(3)]


def qmat(q):
    x, y, z, w = q
    n = math.sqrt(x*x + y*y + z*z + w*w) or 1.0
    x, y, z, w = x/n, y/n, z/n, w/n
    return [[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
            [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
            [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]


def euler(e):
    rx, ry, rz = e
    cx, sx = math.cos(rx), math.sin(rx)
    cy, sy = math.cos(ry), math.sin(ry)
    cz, sz = math.cos(rz), math.sin(rz)
    Rx = [[1, 0, 0], [0, cx, -sx], [0, sx, cx]]
    Ry = [[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]]
    Rz = [[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]
    return mm(Rz, mm(Ry, Rx))


def u32(c, o):
    return struct.unpack_from("<I", c, o)[0]


def i32(c, o):
    return struct.unpack_from("<i", c, o)[0]


def u16(c, o):
    return struct.unpack_from("<H", c, o)[0]


def carga_modelo(ruta, pid=1, chunk=2):
    f, n, _, ents = IMG.abrir_img(ruta)
    datos = IMG.leer_entrada(f, ents, pid - 1)
    _, _, cuerpo = IMG.descomprimir(datos)
    o, s, _ = struct.unpack_from("<III", cuerpo, 8 + 12 * chunk)
    c = cuerpo[o:o + s]
    if not c.startswith(b"KTMDL"):
        raise SystemExit("el chunk %d no es KTMDL" % chunk)
    bc, bo = u32(c, 0x18), i32(c, 0x1C)
    huesos = []
    for b in range(bc):
        q = bo + b * 0xB0
        m = struct.unpack_from("<16f", c, q + 0x10)
        # La matriz de bind va en convención de filas (row-vector): la rotación
        # real es su transpuesta. Con la matriz tal cual, las piernas salían
        # horizontales y el cuerpo parecía sentado.
        R = [[m[0], m[4], m[8]], [m[1], m[5], m[9]], [m[2], m[6], m[10]]]
        huesos.append((R, (m[12], m[13], m[14]), i32(c, q + 0xAC)))
    paquetes = []
    for pi in range(u32(c, 0x28)):
        pb = i32(c, 0x2C) + pi * 0x60
        sc, so = u32(c, pb + 0x10), i32(c, pb + 0x14)
        palc, palo = u32(c, pb + 0x18), i32(c, pb + 0x1C)
        ic, io = u32(c, pb + 0x20), i32(c, pb + 0x24)
        pal = [u16(c, pb + palo + 2 * i) for i in range(palc)] if palc else []
        verts = []
        for si in range(sc):
            ib = pb + so + si * 0x20
            if i32(c, ib + 0x14) != 0:  # solo streams de vertices
                continue
            if c[ib + 9] <= 0:
                continue
            elems = []
            dp = ib + i32(c, ib + 0x0C)
            for ei in range(c[ib + 0x0A]):
                q = dp + ei * 4
                elems.append((c[q + 1], c[q + 2], c[q + 3]))
            base = ib + i32(c, ib)
            for vi in range(u32(c, ib + 4)):
                v = base + vi * c[ib + 9]
                pos = struct.unpack_from("<3f", c, v)
                ws, ids = [], []
                for (off, fmt, sem) in elems:
                    if sem == SEM_W and fmt in FMT:
                        typ, cnt = FMT[fmt]
                        ws = list(struct.unpack_from("<%d%s" % (cnt, typ), c, v + off))
                    elif sem == SEM_IDX and fmt == 0x0B:
                        ids = list(struct.unpack_from("<4B", c, v + off))
                if not ws and ids:
                    # Paquete rigido (p. ej. los pies): ids[0] recibe todo el peso.
                    ws = [0.0]
                verts.append((pos, ws, ids))
        idx = []
        if ic:
            ib = pb + io
            idx = list(struct.unpack_from("<%dH" % u32(c, ib + 4), c, ib + i32(c, ib)))
        # triangulos (indices)
        tris = []
        if pal and verts and idx:
            if c[pb + 2] == 0:
                for i in range(len(idx) - 2):
                    a, b, cc = idx[i], idx[i + 1], idx[i + 2]
                    if 0xFFFF in (a, b, cc):
                        continue
                    if i % 2:
                        a, b = b, a
                    if max(a, b, cc) < len(verts):
                        tris.append((a, b, cc))
            else:
                for i in range(0, len(idx) - 2, 3):
                    a, b, cc = idx[i], idx[i + 1], idx[i + 2]
                    if max(a, b, cc) < len(verts):
                        tris.append((a, b, cc))
        paquetes.append((pal, verts, tris))
    return huesos, paquetes


def esqueleto(huesos, rot, k):
    BR = {b: huesos[b][0] for b in range(len(huesos))}
    BT = {b: huesos[b][1] for b in range(len(huesos))}
    PAR = {b: huesos[b][2] for b in range(len(huesos))}
    LT, LR = {}, {}
    for b in range(1, len(huesos)):
        p = PAR[b]
        LT[b] = mv(tr(BR[p]), [BT[b][i] - BT[p][i] for i in range(3)])
        LR[b] = mm(tr(BR[p]), BR[b])
    W = {0: BR[0]}
    P = {0: BT[0]}
    for b in range(1, len(huesos)):
        p = PAR[b]
        W[b] = mm(W[p], mm(LR[b], euler(rot[b][k])))
        P[b] = tuple(P[p][i] + mv(W[p], LT[b])[i] for i in range(3))
    return W, P


def piel(huesos, W, P):
    Ms = {}
    for b in range(len(huesos)):
        Rt = tr(huesos[b][0])
        MR = mm(W[b], Rt)
        Ms[b] = (MR, [P[b][i] - mv(MR, huesos[b][1])[i] for i in range(3)])
    return Ms


def deformar(verts, Ms, pal):
    """Pesos: los flotantes son de los huesos ids[1..]; ids[0] recibe 1-sum(resto)."""
    out = []
    for pos, ws, ids in verts:
        if not ws or not ids:
            out.append(pos)
            continue
        w0 = max(0.0, 1.0 - sum(ws))
        pares = [(w0, ids[0])] + [(w, ids[i + 1]) for i, w in enumerate(ws) if i + 1 < len(ids)]
        acc = [0.0, 0.0, 0.0]
        tot = 0.0
        for w, bi in pares:
            if w <= 0 or bi >= len(pal):
                continue
            MR, tt = Ms[pal[bi]]
            q = [sum(MR[i][k] * pos[k] for k in range(3)) + tt[i] for i in range(3)]
            for i in range(3):
                acc[i] += w * q[i]
            tot += w
        out.append([acc[i] / tot for i in range(3)] if tot > 1e-6 else list(pos))
    return out


def raster(tris, W, H, escala, eje, cx):
    pix = [[255] * (W * 3) for _ in range(H)]
    zb = [[-1e9] * W for _ in range(H)]
    for (p0, p1, p2) in tris:
        pts = []
        for p in (p0, p1, p2):
            pts.append((cx + p[eje] * escala, H - 24 - p[1] * escala, p[2] if eje == 0 else p[0]))
        (x0, y0, z0), (x1, y1, z1), (x2, y2, z2) = pts
        minx = max(0, int(min(x0, x1, x2)))
        maxx = min(W - 1, int(max(x0, x1, x2)) + 1)
        miny = max(0, int(min(y0, y1, y2)))
        maxy = min(H - 1, int(max(y0, y1, y2)) + 1)
        if minx > maxx or miny > maxy:
            continue
        den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
        if abs(den) < 1e-9:
            continue
        ux, uy, uz = x1 - x0, y1 - y0, z1 - z0
        vx, vy, vz = x2 - x0, y2 - y0, z2 - z0
        nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
        ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
        g = int(80 + 130 * abs(nz) / ln)
        col = [g, g, g]
        for yy in range(miny, maxy + 1):
            for xx in range(minx, maxx + 1):
                w0 = ((y1 - y2) * (xx - x2) + (x2 - x1) * (yy - y2)) / den
                w1 = ((y2 - y0) * (xx - x2) + (x0 - x2) * (yy - y2)) / den
                w2 = 1 - w0 - w1
                if w0 < 0 or w1 < 0 or w2 < 0:
                    continue
                z = w0 * z0 + w1 * z1 + w2 * z2
                if z > zb[yy][xx]:
                    zb[yy][xx] = z
                    pix[yy][xx * 3:xx * 3 + 3] = col
    return pix


def escribir_png(ruta, w, h, pix):
    raw = b"".join(b"\x00" + bytes(pix[y]) for y in range(h))

    def ch(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(ruta, "wb") as g:
        g.write(b"\x89PNG\r\n\x1a\n")
        g.write(ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        g.write(ch(b"IDAT", zlib.compress(raw, 6)))
        g.write(ch(b"IEND", b""))



def _padres_fmtb(clip):
    for off in range(0x100, len(clip) - 2 * 30):
        pares, p, h = [], off, 1
        while p + 1 < len(clip) and clip[p] == h:
            pares.append((clip[p], clip[p + 1]))
            h += 1
            p += 2
        if len(pares) >= 15:
            return off, pares
    return None, None


def _bloques_fmtb(clip):
    jo, pares = _padres_fmtb(clip)
    if jo is None:
        return None
    ini = jo + 2 * len(pares)
    for p in range(ini, ini + 0x40, 2):
        vals = [struct.unpack_from("<I", clip, p + 4 * i)[0] for i in range(22)]
        base = p - 8
        if all(0 < v < len(clip) - base for v in vals) and all(vals[i] < vals[i + 1] for i in range(21)):
            out = []
            for i, v in enumerate(vals):
                s = base + v
                e = base + vals[i + 1] if i + 1 < len(vals) else len(clip)
                a, x, y, c, d = struct.unpack_from("<IHHII", clip, s)
                lst = list(struct.unpack_from("<%dH" % x, clip, s + c))
                per = (e - s - d) / x if x else 0
                out.append((y, lst, s + d, per))
            return out
    return None


def rotvec_mat(v):
    x, y, z = v
    ang = math.sqrt(x * x + y * y + z * z)
    if ang < 1e-9:
        return [[1, 0, 0], [0, 1, 0], [0, 0, 1]]
    x, y, z = x / ang, y / ang, z / ang
    a = math.sin(ang / 2)
    c = math.cos(ang / 2)
    X, Y, Z, W = x * a, y * a, z * a, c
    return [[1 - 2 * (Y * Y + Z * Z), 2 * (X * Y - Z * W), 2 * (X * Z + Y * W)],
            [2 * (X * Y + Z * W), 1 - 2 * (X * X + Z * Z), 2 * (Y * Z - X * W)],
            [2 * (X * Z - Y * W), 2 * (Y * Z + X * W), 1 - 2 * (X * X + Y * Y)]]


def pose_fmtb(clip, bloques, huesos, k):
    BR = {b: huesos[b][0] for b in range(len(huesos))}
    BT = {b: huesos[b][1] for b in range(len(huesos))}
    PAR = {b: huesos[b][2] for b in range(len(huesos))}
    LT, LR = {}, {}
    for b in range(1, len(huesos)):
        p = PAR[b]
        LT[b] = mv(tr(BR[p]), [BT[b][i] - BT[p][i] for i in range(3)])
        LR[b] = mm(tr(BR[p]), BR[b])
    W = {0: BR[0]}
    P = {0: BT[0]}
    for y, lst, dp, per in bloques:
        if not (7.0 <= per <= 9.0):
            continue
        idx = 0
        for j, t in enumerate(lst):
            if t <= k:
                idx = j
            else:
                break
        q = ANIM.quat48(clip[dp + 8 * idx:dp + 8 * idx + 6])
        b = y
        if b == 0:
            W[0] = qmat(q)
        elif b < len(huesos):
            W[b] = mm(W[PAR[b]], qmat(q))
            P[b] = tuple(P[PAR[b]][i] + mv(W[PAR[b]], LT[b])[i] for i in range(3))
    # traslacion de la raiz (bloque y=0 con 16 B)
    for y, lst, dp, per in bloques:
        if y == 0 and 15.0 <= per <= 17.0:
            idx = 0
            for j, t in enumerate(lst):
                if t <= k:
                    idx = j
                else:
                    break
            tx, ty, tz, _ = struct.unpack_from("<4f", clip, dp + 16 * idx)
            P[0] = (tx, ty, tz)
            break
    return W, P

def fotograma_q(huesos, paquetes, rot, tras, k, W, H, escala, eje, cx):
    BR = {b: huesos[b][0] for b in range(len(huesos))}
    BT = {b: huesos[b][1] for b in range(len(huesos))}
    PAR = {b: huesos[b][2] for b in range(len(huesos))}
    LT = {}
    for b in range(1, len(huesos)):
        p = PAR[b]
        LT[b] = mv(tr(BR[p]), [BT[b][i] - BT[p][i] for i in range(3)])
    Wt = {0: qmat(rot[0][k])}
    Pt = {0: (tras[k][0], tras[k][1], tras[k][2]) if tras else BT[0]}
    for b in range(1, len(huesos)):
        p = PAR[b]
        Wt[b] = mm(Wt[p], qmat(rot[b][k]))
        Pt[b] = tuple(Pt[p][i] + mv(Wt[p], LT[b])[i] for i in range(3))
    Ms = piel(huesos, Wt, Pt)
    tris = []
    for pal, verts, tri in paquetes:
        if not tri:
            continue
        sv = deformar(verts, Ms, pal)
        for (a, b, c) in tri:
            tris.append((sv[a], sv[b], sv[c]))
    return raster(tris, W, H, escala, eje, cx)


def fotograma(huesos, paquetes, rot, k, W, H, escala, eje, cx):
    Wt, Pt = esqueleto(huesos, rot, k)
    Ms = piel(huesos, Wt, Pt)
    tris = []
    for pal, verts, tri in paquetes:
        if not tri:
            continue
        sv = deformar(verts, Ms, pal)
        for (a, b, c) in tri:
            tris.append((sv[a], sv[b], sv[c]))
    return raster(tris, W, H, escala, eje, cx)


def main():
    ap = argparse.ArgumentParser(description="Previsualiza un clip de dt0e con la malla real.")
    ap.add_argument("img", help="dt0e.img")
    ap.add_argument("id", type=lambda s: int(s, 0))
    ap.add_argument("--clip", type=lambda s: int(s, 0), required=True)
    ap.add_argument("--dt0c", default=None)
    ap.add_argument("--entry-modelo", type=lambda s: int(s, 0), default=1)
    ap.add_argument("--chunk-modelo", type=lambda s: int(s, 0), default=2)
    ap.add_argument("--vista", choices=("lado", "frente"), default="lado")
    ap.add_argument("--escala", type=float, default=120.0)
    ap.add_argument("--ancho", type=int, default=360)
    ap.add_argument("--alto", type=int, default=320)
    ap.add_argument("--fotogramas", default=None, help="p. ej. 0,3,6 (por defecto todos)")
    ap.add_argument("--secuencia", default=None, help="carpeta para frame_NNN.png")
    ap.add_argument("--salida", default=None, help="PNG del primer fotograma")
    args = ap.parse_args()

    dt0c = args.dt0c or os.path.join(os.path.dirname(os.path.abspath(args.img)), "dt0c.img")
    huesos, paquetes = carga_modelo(dt0c, args.entry_modelo, args.chunk_modelo)
    f, n, _, ents = IMG.abrir_img(args.img)
    datos = IMG.leer_entrada(f, ents, args.id - 1)
    _, _, cuerpo = IMG.descomprimir(datos)
    clip = ANIM.claves_clip(cuerpo, args.clip)
    rot, tra, N = {}, None, 0
    for p in ANIM.pistas(clip):
        d = ANIM.leer_pista(clip, p)
        if d["clase"] == "rotacion":
            rot[d["hueso"]] = d["cuaternion"]
            N = max(N, d["n"])
        else:
            tra = d["crudo"]
    if N:
        for b in range(len(huesos)):
            rot.setdefault(b, [[0.0, 0.0, 0.0, 1.0]] * N)
    bloques = None
    if not N:
        bloques = _bloques_fmtb(clip)
        if not bloques:
            raise SystemExit("clip sin pistas reconocidas (formato A ni B)")
        N = max((len(l) for y, l, dp, per in bloques), default=0)
        if not N:
            raise SystemExit("clip sin claves")
        rot = None
    indices = [int(x) for x in args.fotogramas.split(",")] if args.fotogramas else list(range(N))
    eje = 2 if args.vista == "lado" else 0
    cx = args.ancho // 2

    def dibujar(k):
        if bloques is not None:
            Wt, Pt = pose_fmtb(clip, bloques, huesos, k)
            Ms = piel(huesos, Wt, Pt)
            tris = []
            for pal, verts, tri in paquetes:
                if not tri:
                    continue
                sv = deformar(verts, Ms, pal)
                for (a, b, c) in tri:
                    tris.append((sv[a], sv[b], sv[c]))
            return raster(tris, args.ancho, args.alto, args.escala, eje, cx)
        return fotograma_q(huesos, paquetes, rot, tra, k, args.ancho, args.alto, args.escala, eje, cx)

    if not args.secuencia:
        pix = dibujar(indices[0])
        ruta = args.salida or ("unnamed_%d_clip%d.png" % (args.id, args.clip))
        escribir_png(ruta, args.ancho, args.alto, pix)
        print("escrito %s (fotograma %d)" % (ruta, indices[0]))
        return

    os.makedirs(args.secuencia, exist_ok=True)
    for j, k in enumerate(indices):
        pix = dibujar(k)
        escribir_png(os.path.join(args.secuencia, "frame_%03d.png" % j), args.ancho, args.alto, pix)
        print("frame %d/%d (clave %d)" % (j + 1, len(indices), k))
    print("escritos %d PNG en %s" % (len(indices), args.secuencia))


if __name__ == "__main__":
    main()
