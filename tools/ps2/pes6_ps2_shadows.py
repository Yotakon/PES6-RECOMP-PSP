#!/usr/bin/env python3
"""Sombras dinamicas de PES 6 PS2: recurso 5316 y cadenas DMA de los savestates.

Lee la entrada 5316 de `ps2_0_text.afs` (3 bloques de malla, LOD 0/1/2) y las
cadenas de sombra que el juego construye en eeMemory (PCSX2/ARMSX2 `.p2s`):

  pes6_ps2_shadows.py blocks [--afs AFS] [--raw ENTRY.raw] [--body-entry 996]
      Resume cada bloque: matrices de reposo, huesos usados (t1/t2), trozos,
      grupos, vertices unicos, triangulos validos y caja en reposo.

  pes6_ps2_shadows.py state STATE.p2s|eeMemory.bin [--afs AFS] [--raw ENTRY.raw]
      Localiza las cadenas que referencian los bloques de 5316 en la RAM:
      cuantas copias usa cada bloque, cuantas cadenas arrancan con matriz de
      luz y sus (Lx,Lz) resueltos de Lrow1 = Lx*row0 + Lz*row2. Tambien cuenta
      las matrices de hueso que siguen a cada malla.

  pes6_ps2_shadows.py export --raw ENTRY.raw --body-p6m body0996.p6m OUTDIR
      Escribe shadow_lod1.p6m y shadow_lod2.p6m en pose de reposo con el SKEL
      de body0996 (t1_00..t1_18), pesos rigidos al hueso t1 de cada grupo y
      triangulos validos del VIF.

Datos verificados (26/12/2026):
  - Bloque 0 (LOD 0 diurno): 3 trozos, 262 tri validos, 144 posiciones unicas;
    matrices 0..14 = t1_00,01,02,03,04,05,12,13,06,07,08,09,10,14,15; tabla 2
    de 6 matrices locales (pares frame,padre: (0,1),(1,2),(1,3),(2,3),(2,4),
    (3,5)); los slots de tabla 2 siguen al hueso padre y se exportan con pesos
    normalizados (u8 0..128) para el bloque 0.
  - Bloque 1 (LOD 1 diurno): 1 trozo, 6 grupos, 114 tri validos, 62 posiciones;
    usa t1_00..t1_05 y recibe 6 matrices de hueso por copia.
  - Bloque 2 (noche): 1 trozo, 4 grupos, 28 tri validos, 18 posiciones; usa
    t1_00, t1_01, t1_04 y t1_05 (4 matrices), repetido con 4 luces.
  - Dia despejado: L = (-1.28, +1.2) para todas las copias.
  - Noche despejada: 4 focos por jugador con Lx = sx - X/5120 y Lz = sz - Z/5120
    (sx,sz = +-1) respecto a la posicion del jugador; ejemplo con X=561.75,
    Z=364.92: Lx en {+0.89028341,-1.10971628}, Lz en {+0.92872670,-1.07127298}.

Uso real:
  python3 tools/ps2/pes6_ps2_shadows.py blocks --raw tmp/entry5316.raw
  python3 tools/ps2/pes6_ps2_shadows.py state estado.p2s --raw tmp/entry5316.raw
  python3 tools/ps2/pes6_ps2_shadows.py export --raw tmp/entry5316.raw \
      --body-p6m tmp/bodies_p6m_pc/body0996.p6m tmp/shadows_out
"""
import argparse
import io
import math
import os
import struct
import sys
import zipfile

import numpy as np

AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI)
import pes6_afs  # noqa: E402
import pes6_models as pm  # noqa: E402
import pes6_ps2model as p2  # noqa: E402

sys.path.insert(0, os.path.join(AQUI, "..", "p6m"))
import p6m_lib  # noqa: E402

DEFAULT_ENTRY = 5316
DEFAULT_BODY = 996


def default_afs():
    for p in ("pes6data/ps2_0_text.afs",
              os.path.normpath(os.path.join(AQUI, "..", "..", "..", "pes6data", "ps2_0_text.afs")),
              os.path.normpath(os.path.join(AQUI, "..", "..", "pes6data", "ps2_0_text.afs"))):
        if os.path.exists(p):
            return p
    return "pes6data/ps2_0_text.afs"


def load_entry(args):
    if args.raw:
        with open(args.raw, "rb") as f:
            d = f.read()
        offs = list(struct.unpack_from("<%dI" % struct.unpack_from("<I", d, 0)[0], d, 8))
        offs.append(len(d))
        return [d[offs[i]:offs[i + 1]] for i in range(len(offs) - 1)]
    afs = args.afs or default_afs()
    entry = args.entry if args.entry is not None else DEFAULT_ENTRY
    with open(afs, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        blocks = pm.load_model(f, ents, entry)
    if not blocks:
        raise SystemExit("entrada %d no es un modelo con zlib" % entry)
    return blocks


def block_header(b):
    return dict(
        nmat=struct.unpack_from("<I", b, 0x0C)[0],
        p1off=struct.unpack_from("<I", b, 0x10)[0],
        t2cnt=struct.unpack_from("<I", b, 0x14)[0],
        p2off=struct.unpack_from("<I", b, 0x18)[0],
        t2off=struct.unpack_from("<I", b, 0x1C)[0],
    )


def rest_matrices(b):
    d = bytes(b)
    h = block_header(d)
    return [np.array(struct.unpack_from("<16f", d, 0x80 + 0x40 * i)).reshape(4, 4)
            for i in range(h["nmat"])]


def body_reference(args):
    """Matrices de reposo del bloque 0 de body0996 (tabla 1 de 19 huesos)."""
    afs = args.afs or default_afs()
    if not os.path.exists(afs):
        return None
    with open(afs, "rb") as f:
        _fmt, ents = pes6_afs.read_toc(f)
        bl = pm.load_model(f, ents, args.body_entry)
    if not bl:
        return None
    d = bytes(bl[0])
    n = struct.unpack_from("<I", d, 0x0C)[0]
    return [np.array(struct.unpack_from("<16f", d, 0x80 + 0x40 * i)).reshape(4, 4)
            for i in range(n)]


def map_t1(mats, body):
    """Indice de matriz del bloque -> indice t1 del esqueleto del cuerpo."""
    if not body:
        return list(range(len(mats)))
    out = []
    for m in mats:
        best = min(range(len(body)), key=lambda j: float(np.abs(m - body[j]).max()))
        err = float(np.abs(m - body[best]).max())
        out.append(best if err < 0.02 else None)
    return out


def valid_tris(b, c, s):
    mem, idx = p2.chunk_mesh(b, c, s)
    vs = p2.vertices(mem, idx)
    tris = []
    for run in p2.triangle_runs(vs):
        for k in range(2, len(run)):
            a, bb, cc = run[k - 2], run[k - 1], run[k]
            if a["a"] in (bb["a"], cc["a"]) or bb["a"] == cc["a"]:
                continue
            if a["p"] is None or bb["p"] is None or cc["p"] is None:
                continue
            if len({a["p"], bb["p"], cc["p"]}) < 3:
                continue
            tris.append((a["a"], bb["a"], cc["a"]))
    return mem, idx, vs, tris


def chunk_layout(b, c, s):
    ops = p2.decode_chunk(b, c, s)
    gs = p2.groups(b, c, s)
    root = p2.read_unpack(b, [u for u in ops if u["addr"] == 0 and u["vn"] == 4 and u["n"] == 2][0])
    base = root[0][3]
    n1 = struct.unpack_from("<I", b, c + 0x1C)[0]
    n2 = struct.unpack_from("<I", b, c + 0x24)[0]
    blist = list(struct.unpack_from("<%dH" % (n1 + n2), b, c + 0x90))
    return gs, base, n1, n2, blist


def label_slot(slot, base, n1, blist, t1map):
    mi = blist[slot]
    if slot < n1:
        t1 = t1map[mi] if mi < len(t1map) else None
        return "t1_%02d" % t1 if t1 is not None else "m%d" % mi
    return "t2_%02d" % mi


def group_bones(gs, base, n1, blist, t1map):
    out = []
    for g in gs:
        labels = []
        for addr in g["bones"]:
            slot = (addr - base) // 4
            if 0 <= slot < len(blist):
                lab = label_slot(slot, base, n1, blist, t1map)
                if lab not in labels:
                    labels.append(lab)
        out.append("+".join(labels) if labels else "?")
    return out


def cmd_blocks(a):
    blocks = load_entry(a)
    body = body_reference(a)
    print("entrada: %d bloques" % len(blocks))
    for bi, b in enumerate(blocks):
        h = block_header(b)
        mats = rest_matrices(b)
        t1map = map_t1(mats, body)
        print("\n=== bloque %d (%d B) nmat=%d t2=%d" % (bi, len(b), h["nmat"], h["t2cnt"]))
        if h["t2cnt"]:
            ps = struct.unpack_from("<%dh" % (2 * h["t2cnt"]), b, h["p2off"])
            print("  pares tabla2:", [(ps[2 * i], ps[2 * i + 1]) for i in range(h["t2cnt"])])
        print("  map t1:", ["t1_%02d" % x if x is not None else "?" for x in t1map])
        tout = 0
        for ci, (c, s) in enumerate(p2.ps2_chunks(b)):
            mem, idx, vs, tris = valid_tris(b, c, s)
            gs, base, n1, n2, blist = chunk_layout(b, c, s)
            gl = group_bones(gs, base, n1, blist, t1map)
            uniq = len({v["p"] for v in vs if v["p"]})
            print("  trozo %d off=0x%X tam=0x%X grupos=%d n1=%d n2=%d huesos_mat=%s "
                  "verts=%d uniq_xyz=%d tri_validos=%d" % (
                      ci, c, s, len(gs), n1, n2, blist, len(vs), uniq, len(tris)))
            print("    grupos:", ", ".join("%s(%d v)" % (gl[i], g["nverts"]) if i < len(gl)
                                          else "?(%d v)" % g["nverts"]
                                          for i, g in enumerate(gs)))
            tout += len(tris)
        print("  total tri_validos=%d" % tout)
    return 0


def read_state_mem(path):
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as z:
            return z.read("eeMemory.bin")
    with open(path, "rb") as f:
        return f.read()


def light_from_matrix(M):
    A = np.vstack([M[0, :3], M[2, :3]]).T
    x, _res, _rank, _sv = np.linalg.lstsq(A, M[1, :3], rcond=None)
    err = float(np.abs(A @ x - M[1, :3]).max())
    return x, err


def cmd_state(a):
    blocks = load_entry(a)
    e = read_state_mem(a.state)

    def find_refs(tag_base, qwc):
        lo = (tag_base << 32) | (3 << 28) | qwc
        pat = struct.pack("<Q", lo)
        out = []
        p = e.find(pat)
        while p >= 0:
            out.append(p)
            p = e.find(pat, p + 1)
        return out

    # Flujo VIF de cada trozo y direccion donde vive cargado en RAM.
    vifs = []
    for bi, b in enumerate(blocks):
        for ci, (c, s) in enumerate(p2.ps2_chunks(b)):
            vif = bytes(b[c + 0xB0:c + s])
            pos = e.find(vif)
            if pos < 0:
                continue
            n1 = struct.unpack_from("<I", b, c + 0x1C)[0]
            n2 = struct.unpack_from("<I", b, c + 0x24)[0]
            best = None
            for skip in (0, 0x10):
                rem = len(vif) - skip
                if skip and e.find(vif[skip:]) != pos + skip:
                    continue
                if rem <= 0 or rem % 16:
                    continue
                base = pos + skip
                refs = find_refs(base, rem // 16)
                if best is None or len(refs) > len(best[2]):
                    best = (base, rem // 16, refs)
            if best is None:
                continue
            vifs.append(dict(block=bi, chunk=ci, vif=pos, tag=best[0], qwc=best[1],
                             refs=best[2], bones=n1 + n2))

    def is_light_tag(p):
        if p < 0:
            return None
        lo = struct.unpack_from("<Q", e, p)[0]
        qwc = lo & 0xFFFF
        ident = (lo >> 28) & 7
        addr = (lo >> 32) & 0x7FFFFFFF
        if ident != 3 or qwc != 4 or addr + 64 > len(e):
            return None
        M = np.array(struct.unpack_from("<16f", e, addr)).reshape(4, 4)
        if not np.isfinite(M).all() or abs(M[3, 2]) < 1e-6:
            return None
        L, err = light_from_matrix(M)
        if err < 1e-3 and -4 < L[0] < 4 and -4 < L[1] < 4:
            return float(L[0]), float(L[1])
        return None

    def bone_tags(p):
        out = []
        q = p + 0x10
        while q + 16 <= len(e):
            lo = struct.unpack_from("<Q", e, q)[0]
            qwc = lo & 0xFFFF
            ident = (lo >> 28) & 7
            addr = (lo >> 32) & 0x7FFFFFFF
            if ident != 3 or qwc != 4 or addr + 64 > len(e):
                break
            M = np.array(struct.unpack_from("<16f", e, addr)).reshape(4, 4)
            if not np.isfinite(M).all():
                break
            out.append((addr, float(M[3, 0]), float(M[3, 1]), float(M[3, 2])))
            q += 0x10
        return out

    print("estado %s: %d B eeMemory" % (a.state, len(e)))
    for v in vifs:
        draws = []
        lights = []
        nchain = 0
        for p in v["refs"]:
            if p + 0x10 > len(e):
                continue
            bones = bone_tags(p)
            if len(bones) != v["bones"]:
                continue  # referencia suelta / cadena incompleta (basura o copia vieja)
            L = is_light_tag(p - 0x40)
            draws.append((p, L, len(bones), bones[0][1:] if bones else None))
            if L is not None:
                nchain += 1
                lights.append((round(L[0], 8), round(L[1], 8)))
        uniq_l = sorted(set(lights))
        hist = {}
        for _p, _L, nb, _t in draws:
            hist[nb] = hist.get(nb, 0) + 1
        print("bloque %d trozo %d: vif=0x%X qwc=%d refs=%d validas=%d cadenas_con_luz=%d huesos=%s" % (
            v["block"], v["chunk"], v["tag"], v["qwc"], len(v["refs"]), len(draws), nchain,
            dict(sorted(hist.items()))))
        if len(uniq_l) <= 8:
            for L in uniq_l:
                print("  luz L=(%.8f, %.8f)" % L)
        elif uniq_l:
            xs = [x for x, _y in uniq_l]
            ys = [y for _x, y in uniq_l]
            print("  luces: %d distintos, Lx %.6f..%.6f, Lz %.6f..%.6f" % (
                len(uniq_l), min(xs), max(xs), min(ys), max(ys)))
        for p, L, nb, t in draws[:8]:
            if L is not None:
                print("   copia tag=0x%X huesos=%d T0=(%.1f,%.1f,%.1f)" % (p, nb, t[0], t[1], t[2]))
    return 0


def build_lod_geo(blocks, bi):
    """Vertices en reposo (pos, uv, hueso t1) y triangulos de los bloques 1/2."""
    b = blocks[bi]
    mats = rest_matrices(b)
    c, s = p2.ps2_chunks(b)[0]
    mem, idx, vs, tris = valid_tris(b, c, s)
    gs, base, n1, n2, blist = chunk_layout(b, c, s)
    group_of = {}
    for gi, g in enumerate(gs):
        for ad in range(g["start"], g["end"]):
            group_of[ad] = gi
    remap = {}
    verts = []
    face_ids = []
    for tri in tris:
        ids = []
        for ad in tri:
            if ad not in remap:
                g = group_of.get(ad)
                slot = (gs[g]["bones"][0] - base) // 4
                bone_t1 = blist[slot]
                if bone_t1 >= 19:
                    return None, None, "hueso %d fuera de t1" % bone_t1
                P = np.array(mem[ad], dtype=float) / 16.0
                M = mats[bone_t1]
                W = P @ M[:3, :3] + M[3, :3]
                t = mem.get(ad + 3) or (0, 0)
                remap[ad] = len(verts)
                verts.append(dict(pos=W, uv=(t[0] / 4096.0, t[1] / 4096.0), bone=bone_t1))
            ids.append(remap[ad])
        face_ids.append(tuple(ids))
    return verts, face_ids, None


def export_block1_2(blocks, bi, body_p6m, outdir):
    with open(body_p6m, "rb") as f:
        body = p6m_lib.read_p6m(f.read())
    if len(body.get("bones", [])) < 19:
        raise SystemExit("el cuerpo no trae SKEL t1_00..t1_18")
    verts, face_ids, err = build_lod_geo(blocks, bi)
    if err:
        return None, err
    # normales geometricas ponderadas por area
    nrm = np.zeros((len(verts), 3), dtype=float)
    for ia, ib, ic in face_ids:
        p0, p1, p2v = (verts[k]["pos"] for k in (ia, ib, ic))
        n = np.cross(p1 - p0, p2v - p0)
        nrm[ia] += n
        nrm[ib] += n
        nrm[ic] += n
    V = []
    for i, v in enumerate(verts):
        n = nrm[i]
        ln = float(np.linalg.norm(n))
        n = n / ln if ln > 1e-12 else np.array([0.0, 1.0, 0.0])
        j = v["bone"]
        V.append((tuple(v["pos"]), tuple(n), v["uv"], (255, 255, 255, 255),
                  (j, 0, 0, 0), (128, 0, 0, 0)))
    indices = [k for tri in face_ids for k in tri]
    m = dict(vertices=V, indices=indices,
             sections=[p6m_lib.section_default(node=0, cat=0, mat=0, first_index=0,
                                               index_count=len(indices))],
             materials=[p6m_lib.mat_default(name="shadow", blend=1, blend_a=2, blend_b=1)],
             textures=[], bones=body["bones"], morphs=[], anims=[],
             source="pes6_ps2_shadows: entrada 5316 bloque %d" % bi)
    name = "shadow_lod%d.p6m" % (1 if bi == 1 else 2)
    path = os.path.join(outdir, name)
    p6m_lib.write_p6m(path, m)
    P = np.array([x[0] for x in V])
    return path, "v=%d tri=%d huesos=%s bbox=(%.1f..%.1f, %.1f..%.1f, %.1f..%.1f)" % (
        len(V), len(face_ids), sorted(set(v["bone"] for v in verts)),
        P[:, 0].min(), P[:, 0].max(), P[:, 1].min(), P[:, 1].max(), P[:, 2].min(), P[:, 2].max())



def build_block0_geo(blocks, bi, body):
    """Bloque 0 (LOD 0): 3 trozos con pesos por vertice. Devuelve por vertice
    (posicion de reposo mundial, influencias[(t1_global, peso 0..128, local en hueso)])
    y triangulos; el slot de tabla 2 sigue al hueso padre de su par (frame, padre)."""
    b = blocks[bi]
    h = block_header(b)
    mats = rest_matrices(b)
    invb = [np.array(body["bones"][i]["inv_bind"], dtype=float).reshape(4, 4)
            for i in range(19)]
    rest_body = [np.linalg.inv(x) for x in invb]
    t1map = map_t1(mats, rest_body)
    pairs = [struct.unpack_from("<2h", b, h["p2off"] + 4 * j) for j in range(h["t2cnt"])]
    verts = []
    face_ids = []
    for c, s in p2.ps2_chunks(b):
        mem, idx, vs, tris = valid_tris(b, c, s)
        gs, base, n1, n2, blist = chunk_layout(b, c, s)
        def group_of(a):
            for g in gs:
                if g["start"] <= a < g["end"]:
                    return g
            return None
        remap = {}
        for tri in tris:
            ids = []
            for ad in tri:
                if ad not in remap:
                    g = group_of(ad)
                    if g is None:
                        return None, None, "vertice %d sin grupo" % ad
                    nb = (g["nweights"] // 2 + 1) if g["nweights"] else 1
                    rawp = np.array(mem[ad], dtype=float) / 16.0
                    raw = []
                    for k in range(nb):
                        slot = (g["bones"][k] - base) // 4
                        if slot < 0 or slot >= len(blist):
                            return None, None, "slot %d fuera de lista" % slot
                        m = blist[slot]
                        if slot < n1:
                            rest = mats[m]
                            bone = t1map[m]
                        else:
                            if m >= len(pairs):
                                return None, None, "tabla2 %d fuera de rango" % m
                            x, y = pairs[m]
                            rest = mats[x]
                            bone = t1map[y]
                        if bone is None or bone < 0 or bone >= 19:
                            return None, None, "hueso t1 invalido"
                        wt = 1.0 if nb == 1 else float((mem[ad + 2] or (0,))[k])
                        if wt > 0:
                            raw.append((bone, rest, wt))
                    if not raw:
                        raw = [(t1map[blist[0]], mats[blist[0]], 1.0)]
                    tot = sum(x[2] for x in raw)
                    W = np.zeros(3)
                    for bone, rest, wt in raw:
                        W += (rawp @ rest[:3, :3] + rest[3, :3]) * (wt / tot)
                    merged = {}
                    for bone, _rest, wt in raw:
                        merged[bone] = merged.get(bone, 0.0) + wt / tot
                    items = sorted(merged.items(), key=lambda kv: (-kv[1], kv[0]))[:4]
                    q = [[b0, int(round(w0 * 128.0))] for b0, w0 in items]
                    diff = 128 - sum(x[1] for x in q)
                    if q:
                        big = max(range(len(q)), key=lambda k: q[k][1])
                        q[big][1] += diff
                    inf = []
                    for b0, wq in q:
                        if wq <= 0:
                            continue
                        ib = invb[b0]
                        local = W @ ib[:3, :3] + ib[3, :3]
                        inf.append((int(b0), int(wq), local))
                    remap[ad] = len(verts)
                    verts.append(dict(pos=W, inf=inf))
                ids.append(remap[ad])
            face_ids.append(tuple(ids))
    return verts, face_ids, None



def build_ball_geo(a, entry=39):
    """Malla real del balon PS2 (0_text.afs entrada 39: 156 tri / 80 posiciones)."""
    afs = getattr(a, "afs", None) or default_afs()
    with open(afs, "rb") as f:
        _fmt, ents = pes6_afs.read_toc(f)
        raw = pm.read_entry(f, ents, entry)
    d = pm.unwrap(raw)
    if not d:
        return None, None, "entrada %d no descomprime" % entry
    if d[:4] == b"\x03\x00\xff\xff":
        b = d
    else:
        bl = pm.parts(d)
        if not bl:
            return None, None, "entrada %d sin bloques de modelo" % entry
        b = bl[0]
    if b[:4] != b"\x03\x00\xff\xff":
        return None, None, "entrada %d no es bloque de modelo PS2" % entry
    remap = {}
    verts = []
    tris = []
    for c, s in p2.ps2_chunks(b):
        mem, idx, vs, tris_src = valid_tris(b, c, s)
        for tri in tris_src:
            out = []
            for ad in tri:
                p = mem[ad]
                if p is None:
                    return None, None, "vertice sin posicion"
                key = tuple(p)
                if key not in remap:
                    remap[key] = len(verts)
                    verts.append((p[0] / 16.0, p[1] / 16.0, p[2] / 16.0))
                out.append(remap[key])
            tris.append(tuple(out))
    return verts, tris, None


def cmd_header(a):
    """Genera el header C con vertices en espacio local de hueso (inv_bind * pos_en_reposo)."""
    blocks = load_entry(a)
    with open(a.body_p6m, "rb") as f:
        body = p6m_lib.read_p6m(f.read())
    if len(body.get("bones", [])) < 19:
        raise SystemExit("el cuerpo no trae SKEL t1_00..t1_18")
    out = []
    out.append("/* Datos de mallas de sombra PES 6 PS2 (entrada 5316) en coordenadas locales de hueso P6M.\n"
               " * Generado por tools/ps2/pes6_ps2_shadows.py; no editar a mano. */\n"
               "#ifndef PES6_PS2_SHADOW_DATA_H\n#define PES6_PS2_SHADOW_DATA_H\n#include <stdint.h>\n")
    for lod in (1, 2):
        verts, face_ids, err = build_lod_geo(blocks, lod)
        if err:
            raise SystemExit("bloque %d: %s" % (lod, err))
        pos = []
        bones = []
        for v in verts:
            b = v["bone"]
            inv = np.array(body["bones"][b]["inv_bind"], dtype=float).reshape(4, 4)
            p = np.array(v["pos"], dtype=float)
            loc = p @ inv[:3, :3] + inv[3, :3]
            pos.append(loc)
            bones.append(int(b))
        out.append("#define PS2_SHADOW%d_NV %d\n#define PS2_SHADOW%d_NTRI %d\n" % (lod, len(verts), lod, len(face_ids)))
        out.append("static const float ps2_shadow%d_local[%d][3] = {\n" % (lod, len(verts)))
        for p in pos:
            out.append("    { %.6ff, %.6ff, %.6ff },\n" % (p[0], p[1], p[2]))
        out.append("};\n")
        out.append("static const uint8_t ps2_shadow%d_bone[%d] = { %s };\n" %
                   (lod, len(verts), ", ".join(str(b) for b in bones)))
        out.append("static const uint16_t ps2_shadow%d_idx[%d] = {\n" % (lod, len(face_ids) * 3))
        flat = [k for t in face_ids for k in t]
        for i in range(0, len(flat), 18):
            out.append("    " + ", ".join(str(x) for x in flat[i:i + 18]) + ",\n")
        out.append("};\n\n")
    # Bloque 0 (LOD 0): 3 trozos con hasta 4 influencias por vertice.
    verts, face_ids, err = build_block0_geo(blocks, 0, body)
    if err:
        raise SystemExit("bloque 0: %s" % err)
    out.append("#define PS2_SHADOW0_NV %d\n#define PS2_SHADOW0_NTRI %d\n" % (len(verts), len(face_ids)))
    out.append("static const float ps2_shadow0_local[%d][4][3] = {\n" % len(verts))
    for v in verts:
        row = []
        for k in range(4):
            if k < len(v["inf"]):
                l = v["inf"][k][2]
                row.append("{ %.6ff, %.6ff, %.6ff }" % (l[0], l[1], l[2]))
            else:
                row.append("{ 0.0f, 0.0f, 0.0f }")
        out.append("    { " + ", ".join(row) + " },\n")
    out.append("};\n")
    out.append("static const uint8_t ps2_shadow0_bone[%d][4] = {\n" % len(verts))
    for v in verts:
        b = [v["inf"][k][0] if k < len(v["inf"]) else 0 for k in range(4)]
        out.append("    { %d, %d, %d, %d },\n" % tuple(b))
    out.append("};\n")
    out.append("static const uint8_t ps2_shadow0_weight[%d][4] = {\n" % len(verts))
    for v in verts:
        w = [v["inf"][k][1] if k < len(v["inf"]) else 0 for k in range(4)]
        out.append("    { %d, %d, %d, %d },\n" % tuple(w))
    out.append("};\n")
    out.append("static const uint16_t ps2_shadow0_idx[%d] = {\n" % (len(face_ids) * 3))
    flat = [k for t in face_ids for k in t]
    for i in range(0, len(flat), 18):
        out.append("    " + ", ".join(str(x) for x in flat[i:i + 18]) + ",\n")
    out.append("};\n\n")
    bverts, btris, berr = build_ball_geo(a)
    if berr:
        raise SystemExit("balon: %s" % berr)
    brad = max(math.sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) for p in bverts)
    out.append("#define PS2_SHADOW_BALL_NV %d\n#define PS2_SHADOW_BALL_NTRI %d\n"
               "#define PS2_SHADOW_BALL_R %.6ff\n" % (len(bverts), len(btris), brad))
    out.append("static const float ps2_shadow_ball_local[%d][3] = {\n" % len(bverts))
    for p in bverts:
        out.append("    { %.6ff, %.6ff, %.6ff },\n" % p)
    out.append("};\n")
    out.append("static const uint16_t ps2_shadow_ball_idx[%d] = {\n" % (len(btris) * 3))
    flat = [k for t in btris for k in t]
    for i in range(0, len(flat), 18):
        out.append("    " + ", ".join(str(x) for x in flat[i:i + 18]) + ",\n")
    out.append("};\n\n#endif\n")
    with open(a.out, "w") as f:
        f.write("".join(out))
    print("header -> %s (bloque 0: %d v / %d tri; bloques 1/2 y balon: %d v / %d tri)" %
          (a.out, len(verts), len(face_ids), len(bverts), len(btris)))
    return 0


def cmd_export(a):
    blocks = load_entry(a)
    os.makedirs(a.out, exist_ok=True)
    for bi in (1, 2):
        if bi >= len(blocks):
            continue
        path, info = export_block1_2(blocks, bi, a.body_p6m, a.out)
        if path is None:
            print("bloque %d: %s" % (bi, info))
        else:
            print("bloque %d -> %s: %s" % (bi, path, info))
    if len(blocks) > 0:
        print("bloque 0 (LOD 0): se exporta en el header C (pesos y tabla 2)")
    return 0


def main():
    ap = argparse.ArgumentParser(description="Sombras dinamicas de PES 6 PS2 (recurso 5316 y savestates)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("blocks", "state", "export", "header"):
        sp = sub.add_parser(name)
        sp.add_argument("--afs", default=None, help="ps2_0_text.afs (por defecto pes6data/ps2_0_text.afs)")
        sp.add_argument("--raw", default=None, help="entrada 5316 ya descomprimida (entry5316.raw)")
        sp.add_argument("--entry", type=int, default=DEFAULT_ENTRY, help="entrada AFS (5316 por defecto)")
        if name == "blocks":
            sp.add_argument("--body-entry", type=int, default=DEFAULT_BODY,
                            help="entrada del cuerpo de referencia (996 por defecto)")
            sp.set_defaults(fn=cmd_blocks)
        elif name == "state":
            sp.add_argument("state", help="savestate .p2s o eeMemory.bin")
            sp.set_defaults(fn=cmd_state)
        elif name == "export":
            sp.add_argument("--body-p6m", required=True, help="P6M de cuerpo (p. ej. body0996.p6m)")
            sp.add_argument("out", help="carpeta de salida")
            sp.set_defaults(fn=cmd_export)
        else:
            sp.add_argument("--body-p6m", required=True, help="P6M de cuerpo (p. ej. body0996.p6m)")
            sp.add_argument("out", help="header C de salida")
            sp.set_defaults(fn=cmd_header)
    a = ap.parse_args()
    return a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
