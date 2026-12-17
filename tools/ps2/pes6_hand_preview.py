#!/usr/bin/env python3
"""Monta las manos/guantes deformables de PES 6 (PSP 0_text.afs entrada 5451) sobre un cuerpo P6M LOD 0.

Uso:
  pes6_hand_preview.py --body BODY.p6m --afs 0_text.afs [--entry 5451] --out-prefix PREFIJO
                       [--texture TEXTURA.png] [--p6m-render RUTA_P6M] [--size 800x800]
                       [--dist 1.0] [--mode solid|tex|wire|normals|uv]

Salidas:
  PREFIJO_player.p6m  cuerpo LOD 0 sin manos rigidas + manos deformables (bloques 0 y 1)
  PREFIJO_gk.p6m      cuerpo LOD 0 sin manos rigidas + guante deformable de portero (bloques 2 y 3)
  Si se pasa --p6m-render, tambien PREFIJO_player.png y PREFIJO_gk.png (vista frontal solida).

Formato de la entrada 5451 (bloques 03 00 FF FF, 1 hueso, vtype 0x1122, 9 morphs):
  - +0x44 vertices base (morphs), +0x48 offset de posiciones base (3 x s16), +0x4C numero
    de morphs, +0x50 tabla de pares (cuenta, offset) y entradas de 8 B (dx, dy, dz, indice).
  - Cada trozo: +0x08 offset de vertices, +0x0C offset de indices u16, +0x10 numero de
    indices; comandos desde +0x30 con PRIM (0x04) tipo 4 = triangle strip y RET 0x0B.
  - Bloque 0/2 = mano/guante derecho (+x) -> hueso t1_18; bloque 1/3 = izquierdo -> t1_17.
  - Vertice de 14 B: uv (2 x u16, bias 0x8000), 3 B normal + pad, posicion 3 x s16 (/16).
  - Los indices se consumen por tiras PRIM consecutivas (ventana deslizante, winding alterno).

Uso rapido (previa 800x800):
  python3 tools/ps2/pes6_hand_preview.py --body tmp/lod0_vis.p6m \
      --afs ~/pes6data/psp_0_text.afs --out-prefix tmp/preview_hands \
      --p6m-render tmp/p6m
"""
import argparse
import math
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "p6m")))
import pes6_afs  # noqa: E402
import pes6_models as pm  # noqa: E402
import p6m_lib as P6M  # noqa: E402

FRAME_SIZE = 14
MORPH_BASE_OFF = 0x48
MORPH_TABLE_OFF = 0x4C
RIGID_HAND_CATS = (1, 2, 42, 53)


def _mat4_inv(M):
    """Inversa de una 4x4 en el convenio del P6M (mismo que vif_to_p6m: x'=x*M0+y*M4+z*M8+M12)."""
    a, b, c, e, f, g, h, i, j = (M[0], M[4], M[8], M[1], M[5], M[9], M[2], M[6], M[10])
    det = a * (f * j - g * i) - b * (e * j - g * h) + c * (e * i - f * h)
    if abs(det) < 1e-18:
        return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    inv = [(f * j - g * i) / det, (c * i - b * j) / det, (b * g - c * f) / det,
           (g * h - e * j) / det, (a * j - c * h) / det, (c * e - a * g) / det,
           (e * i - f * h) / det, (b * h - a * i) / det, (a * f - b * e) / det]
    t = [M[12], M[13], M[14]]
    it = [-(inv[0] * t[0] + inv[1] * t[1] + inv[2] * t[2]),
          -(inv[3] * t[0] + inv[4] * t[1] + inv[5] * t[2]),
          -(inv[6] * t[0] + inv[7] * t[1] + inv[8] * t[2])]
    return [inv[0], inv[3], inv[6], 0, inv[1], inv[4], inv[7], 0,
            inv[2], inv[5], inv[8], 0, it[0], it[1], it[2], 1]


def _xform(M, p):
    x, y, z = p
    return (x * M[0] + y * M[4] + z * M[8] + M[12],
            x * M[1] + y * M[5] + z * M[9] + M[13],
            x * M[2] + y * M[6] + z * M[10] + M[14])


def read_hand_block(b, label=""):
    """Lee un bloque 5451: devuelve [(verts, uvs, tris), ...] por trozo."""
    out = []
    first = struct.unpack_from("<I", b, 0x24)[0]
    nch = struct.unpack_from("<I", b, 0x20)[0]
    c = first
    for k in range(nch):
        size = struct.unpack_from("<I", b, c)[0]
        if not size or c + size > len(b):
            break
        voff = struct.unpack_from("<I", b, c + 0x08)[0]
        ioff = struct.unpack_from("<I", b, c + 0x0C)[0]
        ni = struct.unpack_from("<I", b, c + 0x10)[0]
        nv = (ioff - voff) // FRAME_SIZE
        verts, uvs = [], []
        for i in range(nv):
            q = c + voff + i * FRAME_SIZE
            u, v, _n0, _n1, _n2, _pad, px, py, pz = struct.unpack_from("<HH4B3h", b, q)
            uvs.append(((u - 0x8000) / 4096.0, (v - 0x8000) / 4096.0))
            verts.append((px, py, pz))
        raw_idx = list(struct.unpack_from("<%dH" % ni, b, c + ioff))
        if not raw_idx or max(raw_idx) >= nv:
            raise ValueError("%s trozo %d: indices fuera de %d vertices" % (label, k, nv))
        start = struct.unpack_from("<I", b, c + 0x30)[0]
        pp, prims = c + start, []
        while pp + 4 <= c + size:
            w = struct.unpack_from("<I", b, pp)[0]
            cmd, a = w >> 24, w & 0xFFFFFF
            if cmd == 0x04:
                prims.append(((a >> 16) & 7, a & 0xFFFF))
            pp += 4
            if cmd == 0x0B:
                break
        if sum(cnt for _t, cnt in prims) != ni:
            raise ValueError("%s trozo %d: PRIM=%d indices=%d" % (
                label, k, sum(cnt for _t, cnt in prims), ni))
        tris, pos = [], 0
        for typ, cnt in prims:
            seq = raw_idx[pos:pos + cnt]
            pos += cnt
            if typ != 4:
                for q in range(0, len(seq) - 2, 3):
                    tris.append((seq[q], seq[q + 1], seq[q + 2]))
                continue
            for q in range(2, len(seq)):
                a_, b_, c_ = seq[q - 2], seq[q - 1], seq[q]
                if a_ == b_ or b_ == c_ or a_ == c_:
                    continue
                tris.append((a_, b_, c_) if q % 2 == 0 else (b_, a_, c_))
        out.append((verts, uvs, tris))
        c += size
    return out


def load_hand_blocks(afs_path, entry=5451):
    with open(os.path.expanduser(afs_path), "rb") as f:
        _fmt, ents = pes6_afs.read_toc(f)
        raw = pm.read_entry(f, ents, entry)
    data = pm.unwrap(raw)
    if not data:
        raise ValueError("entrada %d: no es un contenedor PSP con zlib" % entry)
    blocks = pm.parts(data)
    if not blocks or len(blocks) < 4:
        raise ValueError("entrada %d: se esperaban 4 bloques (manos/guantes), hay %d" % (
            entry, len(blocks) if blocks else 0))
    return [read_hand_block(b, "bloque %d" % i) for i, b in enumerate(blocks[:4])]


def _append_hands(verts, idx, hands, hand_indices, rest, base_idx):
    for hi in hand_indices:
        bone = 18 if (hi % 2) == 0 else 17
        M = rest[bone]
        for hverts, huvs, htris in hands[hi]:
            coff = len(verts)
            for (px, py, pz), (u, v) in zip(hverts, huvs):
                wx, wy, wz = _xform(M, (px / 16.0, py / 16.0, pz / 16.0))
                verts.append(((wx, wy, wz), (0.0, 0.0, 1.0), (u, v),
                              (255, 255, 255, 255), (bone, 0, 0, 0), (128, 0, 0, 0)))
            for tri in htris:
                idx.extend((coff + tri[0], coff + tri[1], coff + tri[2]))
    # normales por vertice de las manos (area ponderada) para el sombreado solido
    acc = [[0.0, 0.0, 0.0] for _ in range(len(verts))]
    for t in range(0, len(idx), 3):
        a, b, c = idx[t], idx[t + 1], idx[t + 2]
        if max(a, b, c) < base_idx:
            continue
        pa, pb, pc = verts[a][0], verts[b][0], verts[c][0]
        ux, uy, uz = pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]
        vx, vy, vz = pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2]
        nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
        for vi in (a, b, c):
            acc[vi][0] += nx
            acc[vi][1] += ny
            acc[vi][2] += nz
    for i in range(base_idx, len(verts)):
        nx, ny, nz = acc[i]
        ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
        p, _n, uv, rgba, j, w = verts[i]
        verts[i] = (p, (nx / ln, ny / ln, nz / ln), uv, rgba, j, w)


def build_preview(body, hands, hand_indices, out_p6m, tag, texture=None):
    bones = body["bones"]
    if len(bones) < 19:
        raise ValueError("body P6M sin SKEL PS2 tabla 1 (huesos=%d)" % len(bones))
    if not bones[17].get("name", "").startswith("t1_") or not bones[18].get("name", "").startswith("t1_"):
        raise ValueError("body P6M: huesos 17/18 no son t1_17/t1_18")
    rest = {17: _mat4_inv(bones[17]["inv_bind"]), 18: _mat4_inv(bones[18]["inv_bind"])}
    verts = list(body["vertices"])
    idx, secs = [], []
    gloves = hand_indices[0] >= 2
    # Se quitan del cuerpo las mallas rigidas de mano/guante (cats 1, 2, 42, 53): el puño del
    # guante deformable ya forma parte de los bloques 2/3 (misma malla 5451).
    for s in body["sections"]:
        if s["cat"] in RIGID_HAND_CATS:
            continue
        first = len(idx)
        idx.extend(body["indices"][s["first_index"]:s["first_index"] + s["index_count"]])
        secs.append(dict(s, first_index=first, index_count=len(idx) - first, mat=0))
    body_faces = len(idx) // 3
    base_idx = len(verts)
    _append_hands(verts, idx, hands, hand_indices, rest, base_idx)
    hand_faces = len(idx) // 3 - body_faces
    mats = list(body["materials"])
    texs = []
    hand_mat = 0
    if texture is not None:
        hand_mat = len(mats)
        mats = [P6M.mat_default("body", tex=-1)] + [P6M.mat_default("hand", tex=0)]
        for sec in secs:
            sec["mat"] = 0
        texs = [dict(w=texture[0], h=texture[1], rgba=texture[2])]
    if hand_faces > 0:
        secs.append(dict(**P6M.section_default(node=0x7B, mat=hand_mat,
                                               cat=2 if hand_indices[0] == 0 else 3,
                                               first_index=body_faces * 3,
                                               index_count=hand_faces * 3)))
    m = dict(vertices=verts, indices=idx, sections=secs,
             materials=mats, textures=texs, bones=bones,
             profile=P6M.PROFILE_FULL, source="pes6_hand_preview:%s" % tag)
    P6M.write_p6m(out_p6m, m)
    pts = [verts[i][0] for i in range(base_idx, len(verts))]
    print("%s: %d v / %d tri (cuerpo %d + manos %d), bbox manos x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f" % (
        out_p6m, len(verts), len(idx) // 3, body_faces, hand_faces,
        min(p[0] for p in pts), max(p[0] for p in pts),
        min(p[1] for p in pts), max(p[1] for p in pts),
        min(p[2] for p in pts), max(p[2] for p in pts)))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--body", required=True, help="cuerpo P6M LOD 0 con SKEL PS2 (t1_17/t1_18)")
    ap.add_argument("--afs", default="/data/data/com.termux/files/home/pes6data/psp_0_text.afs",
                    help="0_text.afs de PES 6 PSP (entrada 5451)")
    ap.add_argument("--entry", type=int, default=5451, help="entrada de la mano deformable (5451)")
    ap.add_argument("--out-prefix", required=True, help="prefijo de salida .p6m/.png")
    ap.add_argument("--texture", help="PNG de textura para la seccion de mano/guante (material 1)")
    ap.add_argument("--p6m-render", help="binario p6m para renderizar tambien los PNG")
    ap.add_argument("--size", default="800x800", help="tamano del PNG (800x800)")
    ap.add_argument("--dist", default="1.0", help="distancia de camara del visor (1.0)")
    ap.add_argument("--mode", default="solid", choices=("solid", "tex", "wire", "normals", "uv"),
                    help="modo de p6m render (solid; usar tex con --texture)")
    a = ap.parse_args()
    body = P6M.read_p6m(open(a.body, "rb").read())
    hands = load_hand_blocks(a.afs, a.entry)
    texture = None
    if a.texture:
        from PIL import Image
        im = Image.open(a.texture).convert("RGBA")
        texture = (im.width, im.height, im.tobytes())
        print("textura mano: %s %dx%d RGBA" % (a.texture, im.width, im.height))
    outs = []
    for tag, hids in (("player", [0, 1]), ("gk", [2, 3])):
        out = "%s_%s.p6m" % (a.out_prefix, tag)
        os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
        build_preview(body, hands, hids, out, tag, texture)
        outs.append((out, tag))
    if a.p6m_render:
        for out, tag in outs:
            png = out[:-4] + ".png"
            cmd = [a.p6m_render, "render", out, png, "--mode", a.mode, "--view", "front",
                   "--size", a.size, "--dist", a.dist]
            subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
            print("PNG: %s" % png)


if __name__ == "__main__":
    main()
