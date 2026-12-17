#!/usr/bin/env python3
"""Reduce el LOD alto (PS2 bloque 0) de un cuerpo PS2 conservando forma, piezas y skin.

Lee una entrada de 0_text.afs de PS2 con el mismo criterio que runtime/common/vif.c
y tools/ps2/pes6_ps2model.py: bloques VIF1, grupos con huesos/pesos, tiras con ADC.
Construye la malla en pose de reposo (mundo = suma w * (pos/16) * M_hueso), separa
los componentes no-manifold en islas manejables y aplica QEM en coordenadas de mundo,
protegido por cuadricas de contorno. No une piezas distintas (nodo, categoria).

Uso:
  lod_decimate.py --afs AFS --entry 996 --target-tris 1933 --out-prefix build/lod/body996
  lod_decimate.py --afs AFS --entry 996 --ref-afs PSP_AFS --ref-entry 1129 --ref-block 1 --ref-factor 1.15 ...
  lod_decimate.py --afs AFS --entry 996 --ratio 0.50 --out-prefix build/lod/body996

Salidas:
  PREFIX_orig.obj, PREFIX_lod.obj  (pose de reposo, mundo, para p6m convert/render)
  PREFIX_reporte.txt                (conteos, piezas, error de superficie)
  --vif-out FILE                    (bloque VIF reducido cargable por runtime/common/vif.c)

Dependencias: numpy, scipy (solo para el informe de distancias).
Limitacion actual: UV/normales se interpolan por vertice al colapsar; las islas UV
todavia no se separan por esquina (siguiente paso para exportar P6M/VIF con textura).
"""
import argparse
import heapq
import os
import struct
import sys
import time
from collections import defaultdict

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pes6_afs  # noqa: E402
import pes6_models as pm  # noqa: E402
import pes6_ps2model as pp  # noqa: E402


def load_block(afs, entry, block):
    with open(os.path.expanduser(afs), "rb") as f:
        _fmt, ents = pes6_afs.read_toc(f)
        bl = pm.load_model(f, ents, entry)
    if not bl or block >= len(bl):
        raise SystemExit("entrada %d: bloque %d no existe" % (entry, block))
    return bl[block]


def rest_matrices(block):
    """Matrices 4x4 de reposo: tabla 1 (+0x80) y tabla 2 compuesta (local * tabla1[padre])."""
    t1 = np.frombuffer(block, dtype="<f4", count=19 * 16, offset=0x80).reshape(19, 4, 4).astype(np.float64)
    cnt, poff, loff = struct.unpack_from("<III", block, 0x14)
    if cnt > 64 or poff + 4 * cnt > len(block) or loff + 64 * cnt > len(block):
        cnt = 0
    pairs = [struct.unpack_from("<2h", block, poff + 4 * i) for i in range(cnt)]
    loc = (np.frombuffer(block, dtype="<f4", count=16 * cnt, offset=loff)
           .reshape(cnt, 4, 4).astype(np.float64) if cnt else [])
    out = [t1[i].copy() for i in range(19)]
    for j, (_frame, parent) in enumerate(pairs):
        m = loc[j].copy()
        # La traslacion local ya esta en unidades del modelo: local_j @ T1[padre]
        # coincide exactamente con una matriz de la tabla 1 (error < 5e-4). No se
        # divide /2048; hacerlo deformaba hombros, pantaloneta y botas.
        out.append(m @ t1[parent] if 0 <= parent < 19 else np.eye(4))
    return out


def chunk_groups(block, c, s):
    """Grupos del trozo con la misma lectura que vif.c (incluye direcciones vacias)."""
    ops = pp.decode_chunk(block, c, s)
    i0 = pp.index_start(ops)
    ctrl = [u for u in ops if u["addr"] < i0 and u["vn"] == 4 and u["bits"] == 16
            and u["n"] == 2 and u["cl"] == 1 and u["wl"] == 1]
    info = [u for u in ops if u["addr"] < i0 and u["vn"] == 2 and u["bits"] == 16
            and u["n"] == 1 and u["cl"] == 1 and u["wl"] == 1]
    if not ctrl or len(info) != len(ctrl) - 1:
        raise ValueError("grupos inconsistentes en trozo 0x%X" % c)
    root = pp.read_unpack(block, ctrl[0])
    bone_base = root[0][3]
    out = []
    for u, inf in zip(ctrl[1:], info):
        row = pp.read_unpack(block, u)
        n, nw = pp.read_unpack(block, inf)[0]
        out.append({"start": row[0][2], "end": row[0][3], "nverts": n,
                    "nweights": nw, "bones": list(row[1][:4]), "bone_base": bone_base})
    return out


def decode_piece_vertices(block):
    """-> {pieza: dict(pos raw, uv, weights, tris, chunks)} con huesos globales resueltos."""
    ids = pp.node_ids(block)
    t2_count = struct.unpack_from("<I", block, 0x14)[0]
    pieces = {}

    for k, (c, s) in enumerate(pp.ps2_chunks(block)):
        node_idx = struct.unpack_from("<I", block, c + 0x34)[0]
        node = ids[node_idx] if node_idx < len(ids) else node_idx
        cat = block[c + 0x43]
        piece = (node, cat)
        n1 = struct.unpack_from("<I", block, c + 0x1C)[0]
        n2 = struct.unpack_from("<I", block, c + 0x24)[0]
        if n1 + n2 > 64 or 0x90 + 2 * (n1 + n2) > s:
            raise ValueError("trozo %d: lista de huesos invalida" % k)
        blist = list(struct.unpack_from("<%dH" % (n1 + n2), block, c + 0x90))
        groups = chunk_groups(block, c, s)
        mem, idx = pp.chunk_mesh(block, c, s)
        vs = pp.vertices(mem, idx)
        d = pieces.setdefault(piece, {"pos": [], "uv": [], "weights": [], "tris": [], "chunks": 0})
        d["chunks"] += 1
        remap = {}
        for v in vs:
            if v["p"] is None or v["t"] is None:
                continue
            g = next((g for g in groups if g["start"] <= v["a"] < g["end"]), None)
            if g is None:
                continue
            nb = (g["nweights"] // 2 + 1) if g["nweights"] else 1
            nw = v["w"] or ()
            vals = [nw[i] if i < len(nw) else 0 for i in range(nb)]
            if nb > 1 and sum(vals) <= 0:
                vals = [1] * nb
            wd = {}
            for bi in range(nb):
                addr = g["bones"][bi] if bi < len(g["bones"]) else 0
                if not addr:
                    continue
                slot = (addr - g["bone_base"]) // 4
                if slot < 0 or slot >= len(blist):
                    continue
                b = blist[slot]
                if slot < n1:
                    if b >= 19:
                        continue
                    bone = b
                else:
                    if b >= t2_count:
                        continue
                    bone = 19 + b
                wt = 1.0 if nb == 1 else float(vals[bi])
                if wt > 0:
                    wd[bone] = wd.get(bone, 0.0) + wt
            if not wd:
                wd = {0: 1.0}
            tot = sum(wd.values())
            wd = {b: w / tot for b, w in wd.items()}
            if len(wd) > 4:
                wd = dict(sorted(wd.items(), key=lambda kv: -kv[1])[:4])
                tot = sum(wd.values())
                wd = {b: w / tot for b, w in wd.items()}
            remap[v["a"]] = len(d["pos"])
            d["pos"].append(tuple(v["p"]))
            d["uv"].append(tuple(v["t"]))
            d["weights"].append(wd)
        # Las rachas VIF son TIRAS (ventana deslizante), como ps2body.c; no abanicos.
        for run in pp.triangle_runs(vs):
            for k in range(2, len(run)):
                tri = []
                ok = True
                for q in (run[k - 2], run[k - 1], run[k]):
                    if q["a"] not in remap:
                        ok = False
                        break
                    tri.append(remap[q["a"]])
                if ok and len(set(tri)) == 3:
                    d["tris"].append(tuple(tri))
    return pieces


def transform_points(raw_pos, weights, mats):
    """raw int16 -> mundo en pose de reposo: (p/16, 1) * M_hueso, ponderado."""
    p = np.asarray(raw_pos, dtype=np.float64) / 16.0
    out = np.zeros_like(p)
    for i, wd in enumerate(weights):
        acc = np.zeros(3, dtype=np.float64)
        for b, w in wd.items():
            if b < len(mats):
                acc += w * (np.r_[p[i], 1.0] @ mats[b])[:3]
        out[i] = acc
    return out


def compute_normals(pos, tris):
    n = np.zeros_like(pos, dtype=np.float64)
    for a, b, c in tris:
        fn = np.cross(pos[b] - pos[a], pos[c] - pos[a])
        n[a] += fn
        n[b] += fn
        n[c] += fn
    ln = np.linalg.norm(n, axis=1)
    ln[ln < 1e-12] = 1.0
    return n / ln[:, None]


def write_obj(path, pos_world, uv, tris, nrm=None):
    if nrm is None:
        nrm = compute_normals(pos_world, tris)
    with open(path, "w") as o:
        o.write("# PES6 PS2 LOD preview (pose de reposo, mundo)\n")
        for p in pos_world:
            o.write("v %.6f %.6f %.6f\n" % (p[0], p[1], p[2]))
        for t in uv:
            o.write("vt %.6f %.6f\n" % (t[0] / 4096.0, 1.0 - t[1] / 4096.0))
        for n in nrm:
            o.write("vn %.6f %.6f %.6f\n" % (n[0], n[1], n[2]))
        for a, b, c in tris:
            ia, ib, ic = a + 1, b + 1, c + 1
            o.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (
                ia, ia, ia, ib, ib, ib, ic, ic, ic))


class Mesh:
    """Malla de mundo en pose de reposo, partida en piezas y en islas manifold."""

    def __init__(self, pieces, mats):
        self.mats = mats
        self.pos = []          # mundo (float64)
        self.uv = []           # uv cruda VIF
        self.weights = []      # dict hueso->peso (suma 1)
        self.piece = []
        self.faces = []
        self.fpiece = []
        self.piece_id = {k: i for i, k in enumerate(sorted(pieces.keys()))}
        seen_faces = set()
        for key in sorted(pieces.keys()):
            d = pieces[key]
            pno = self.piece_id[key]
            keymap = {}
            local_vid = []
            for ppos, uvv, wd in zip(d["pos"], d["uv"], d["weights"]):
                wk = tuple(sorted((b, round(w * 4095)) for b, w in wd.items()))
                k = (pno, ppos, wk)
                vid = keymap.get(k)
                if vid is None:
                    vid = len(self.pos)
                    keymap[k] = vid
                    world = transform_points([ppos], [wd], mats)[0]
                    self.pos.append(world)
                    self.uv.append(np.array(uvv, dtype=np.float64))
                    self.weights.append(dict(wd))
                    self.piece.append(pno)
                local_vid.append(vid)
            for a, b, c in d["tris"]:
                vs = [local_vid[a], local_vid[b], local_vid[c]]
                if len(set(vs)) < 3:
                    continue
                # descartar triangulos degenerados tambien en mundo
                p0, p1, p2 = self.pos[vs[0]], self.pos[vs[1]], self.pos[vs[2]]
                if np.linalg.norm(np.cross(p1 - p0, p2 - p0)) < 1e-9:
                    continue
                fs = tuple(sorted(vs))
                if (pno, fs) in seen_faces:
                    continue
                seen_faces.add((pno, fs))
                self.faces.append(tuple(vs))
                self.fpiece.append(pno)

        self.split_stats = self._split_nonmanifold()
        self._compact()
        self.nv = len(self.pos)
        self.nt = len(self.faces)
        self.piece_faces = defaultdict(int)
        for pno in self.fpiece:
            self.piece_faces[pno] += 1
        self.steps = 0
        self.rej = {}

    def _split_nonmanifold(self):
        """Separa vertices por abanicos manifold; converte aristas >2 caras en componentes."""
        pos, uv, weights, piece = self.pos, self.uv, self.weights, self.piece
        faces = [list(f) for f in self.faces]
        stats = {"rounds": 0, "split_vertices": 0}
        for _ in range(4):
            edge_faces = defaultdict(list)
            for fid, f in enumerate(faces):
                for a, b in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])):
                    edge_faces[(a, b) if a < b else (b, a)].append(fid)
            if all(len(v) <= 2 for v in edge_faces.values()):
                break
            stats["rounds"] += 1
            incidence = defaultdict(list)
            for fid, f in enumerate(faces):
                for j, v in enumerate(f):
                    incidence[v].append((fid, j))
            conn = defaultdict(list)
            for (u, v), fs in edge_faces.items():
                if len(fs) == 2:
                    conn[u].append((fs[0], fs[1]))
                    conn[v].append((fs[0], fs[1]))
            new_corner = {}
            for v, lst in incidence.items():
                faces_v = {fid for fid, _j in lst}
                parent = {fid: fid for fid in faces_v}

                def find(x):
                    while parent[x] != x:
                        parent[x] = parent[parent[x]]
                        x = parent[x]
                    return x

                def union(a, b):
                    ra, rb = find(a), find(b)
                    if ra != rb:
                        parent[rb] = ra

                for f1, f2 in conn[v]:
                    if f1 in faces_v and f2 in faces_v:
                        union(f1, f2)
                comps = defaultdict(list)
                for fid, j in lst:
                    comps[find(fid)].append((fid, j))
                # el componente mayor conserva el id; el resto se duplica
                groups = sorted(comps.values(), key=len, reverse=True)
                for gi, comp in enumerate(groups):
                    if gi == 0:
                        nv = v
                    else:
                        nv = len(pos)
                        pos.append(pos[v].copy())
                        uv.append(uv[v].copy())
                        weights.append(dict(weights[v]))
                        piece.append(piece[v])
                        stats["split_vertices"] += 1
                    for fid, j in comp:
                        new_corner[(fid, j)] = nv
            faces = [[new_corner.get((fid, j), faces[fid][j]) for j in range(3)]
                     for fid in range(len(faces))]
        self.faces = [tuple(f) for f in faces]
        return stats

    def _compact(self):
        used = sorted({v for f in self.faces for v in f})
        remap = {v: i for i, v in enumerate(used)}
        self.pos = [self.pos[v] for v in used]
        self.uv = [self.uv[v] for v in used]
        self.weights = [self.weights[v] for v in used]
        self.piece = [self.piece[v] for v in used]
        self.faces = [tuple(remap[v] for v in f) for f in self.faces]

    def simplify(self, target_tris, min_piece_ratio=0.35):
        nv = self.nv
        # coordenadas normalizadas para QEM (mundo centrado y escalado)
        pos = np.array(self.pos, dtype=np.float64)
        center = (pos.min(0) + pos.max(0)) * 0.5
        rad = float(np.linalg.norm(pos.max(0) - pos.min(0))) or 1.0
        scale = 1.0 / rad
        qpos = (pos - center) * scale
        p = qpos
        Q = np.zeros((nv, 4, 4), dtype=np.float64)
        edges = {}
        vadj = [set() for _ in range(nv)]
        ver = [0] * nv
        alive = [True] * nv

        def edge_key(a, b):
            return (a, b) if a < b else (b, a)

        def add_edge_face(a, b, fid):
            k = edge_key(a, b)
            s = edges.get(k)
            if s is None:
                s = set()
                edges[k] = s
                vadj[a].add(b)
                vadj[b].add(a)
            s.add(fid)

        def rem_edge_face(a, b, fid):
            k = edge_key(a, b)
            s = edges.get(k)
            if not s:
                return
            s.discard(fid)
            if not s:
                del edges[k]
                vadj[a].discard(b)
                vadj[b].discard(a)

        vf = [set() for _ in range(nv)]
        # cuadricas de plano (en mundo normalizado), peso por area de la cara
        for fid, f in enumerate(self.faces):
            a, b, c = f
            n = np.cross(p[b] - p[a], p[c] - p[a])
            ln = np.linalg.norm(n)
            if ln < 1e-12:
                continue
            area = 0.5 * ln
            n = n / ln
            d = -float(np.dot(n, p[a]))
            q = np.outer(np.r_[n, d], np.r_[n, d]) * area
            for v in f:
                Q[v] += q
                vf[v].add(fid)
            add_edge_face(a, b, fid)
            add_edge_face(b, c, fid)
            add_edge_face(c, a, fid)
        if not all(len(fs) <= 2 for fs in edges.values()):
            raise RuntimeError("quedan aristas no-manifold tras separar islas")

        def face_normal(fid):
            a, b, c = self.faces[fid]
            return np.cross(p[b] - p[a], p[c] - p[a])

        # cuadricas de borde (perpendicular al triangulo, contiene la arista)
        BORDER_W = 100.0
        for (a, b), fs in edges.items():
            if len(fs) != 1:
                continue
            fid = next(iter(fs))
            fn = face_normal(fid)
            e = p[b] - p[a]
            n = np.cross(e, fn)
            ln = np.linalg.norm(n)
            if ln < 1e-12:
                continue
            n = n / ln
            d = -float(np.dot(n, p[a]))
            q = np.outer(np.r_[n, d], np.r_[n, d]) * BORDER_W
            Q[a] += q
            Q[b] += q

        def cost_pos(u, v):
            Qe = Q[u] + Q[v]
            A = Qe[:3, :3]
            bv = Qe[:3, 3]
            pu, pv = p[u], p[v]
            mid = (pu + pv) * 0.5
            elen = float(np.linalg.norm(pu - pv))
            fs = edges.get(edge_key(u, v), ())
            is_border = len(fs) == 1
            cand = []
            if not is_border:
                try:
                    x = np.linalg.solve(A, -bv)
                    if np.all(np.isfinite(x)) and np.linalg.norm(x - mid) <= 1.5 * elen + 1e-12:
                        cand.append(x)
                except np.linalg.LinAlgError:
                    pass
            cand.extend([pu, pv, mid])
            best, bestc = None, None
            for x in cand:
                h = np.r_[x, 1.0]
                c = float(h @ Qe @ h)
                if not np.isfinite(c):
                    continue
                if bestc is None or c < bestc:
                    bestc = c
                    best = x
            if best is None:
                best = mid
                h = np.r_[best, 1.0]
                bestc = max(0.0, float(h @ Qe @ h))
            # Posponer bordes y aristas de pliegue fuerte: primero se simplifica el interior
            # liso y se conserva la silueta/contorno (cuellos, puños, etc.).
            penalty = 1e6 if is_border else 0.0
            return max(0.0, bestc) + penalty, best

        heap = []
        cnt = 0
        for (a, b), fs in edges.items():
            c, _x = cost_pos(a, b)
            heapq.heappush(heap, (c, cnt, a, b, ver[a], ver[b]))
            cnt += 1

        min_faces = {pno: min(n, max(1, int(round(n * min_piece_ratio))))
                     for pno, n in self.piece_faces.items()}
        cur_tris = len(self.faces)
        target = max(1, int(target_tris))
        steps = 0
        rej = defaultdict(int)

        while cur_tris > target and heap:
            _c, _n, u, v, vu, vv = heapq.heappop(heap)
            if not alive[u] or not alive[v] or ver[u] != vu or ver[v] != vv:
                rej["stale"] += 1
                continue
            ek = edge_key(u, v)
            fs = edges.get(ek)
            if not fs or len(fs) > 2:
                continue
            common = vadj[u] & vadj[v]
            if len(common) != len(fs):
                rej["link"] += 1
                continue
            _cost, newpos = cost_pos(u, v)

            affected = set(vf[u]) | set(vf[v])
            removed = []
            kept = []
            for fid in affected:
                f = self.faces[fid]
                if f is None:
                    continue
                if u in f and v in f:
                    removed.append(fid)
                else:
                    kept.append(fid)
            pno = self.piece[u]
            if self.piece[v] != pno:
                rej["piece"] += 1
                continue
            if removed and self.piece_faces[pno] - len(removed) < min_faces.get(pno, 1):
                rej["piece"] += 1
                continue
            ok = True
            for fid in kept:
                f = self.faces[fid]
                a, b, c = f
                oldn = np.cross(p[b] - p[a], p[c] - p[a])
                oldl = np.linalg.norm(oldn)
                if oldl < 1e-12:
                    continue
                q = [a, b, c]
                for j in range(3):
                    if q[j] == v:
                        q[j] = u
                if len(set(q)) < 3:
                    ok = False
                    break
                qp = [newpos if x == u else p[x] for x in q]
                newn = np.cross(qp[1] - qp[0], qp[2] - qp[0])
                newl = np.linalg.norm(newn)
                if newl < 1e-12 or float(np.dot(oldn, newn)) <= 0.3 * oldl * newl:
                    ok = False
                    break
            if not ok:
                rej["flip"] += 1
                continue

            # atributos: interpolacion por proyeccion del nuevo punto sobre la arista
            duv = p[v] - p[u]
            t = float(np.dot(newpos - p[u], duv) / max(1e-12, float(np.dot(duv, duv))))
            t = min(1.0, max(0.0, t))
            wd = {}
            for b, w in self.weights[u].items():
                wd[b] = wd.get(b, 0.0) + (1.0 - t) * w
            for b, w in self.weights[v].items():
                wd[b] = wd.get(b, 0.0) + t * w
            if len(wd) > 4:
                wd = dict(sorted(wd.items(), key=lambda kv: -kv[1])[:4])
            tot = sum(wd.values())
            wd = {b: w / tot for b, w in wd.items()}
            uv = (1.0 - t) * self.uv[u] + t * self.uv[v]

            # quitar caras afectadas de aristas y adyacencia
            for fid in affected:
                f = self.faces[fid]
                if f is None:
                    continue
                for a, b in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])):
                    rem_edge_face(a, b, fid)
                for x in f:
                    vf[x].discard(fid)
            for fid in removed:
                self.faces[fid] = None
                self.piece_faces[pno] -= 1
                cur_tris -= 1
            for fid in kept:
                f = self.faces[fid]
                f2 = tuple(u if x == v else x for x in f)
                self.faces[fid] = f2
                for x in f2:
                    vf[x].add(fid)
                add_edge_face(f2[0], f2[1], fid)
                add_edge_face(f2[1], f2[2], fid)
                add_edge_face(f2[2], f2[0], fid)
            alive[v] = False
            vf[v].clear()
            p[u] = newpos
            self.pos[u] = newpos * rad + center
            self.uv[u] = uv
            self.weights[u] = wd
            Q[u] = Q[u] + Q[v]
            Q[v] = 0.0
            ver[u] += 1
            steps += 1
            for w in list(vadj[u]):
                if alive[w]:
                    ek2 = edge_key(u, w)
                    if ek2 in edges and len(edges[ek2]) <= 2:
                        c3, _ = cost_pos(u, w)
                        heapq.heappush(heap, (c3, cnt, ek2[0], ek2[1], ver[ek2[0]], ver[ek2[1]]))
                        cnt += 1
        self.nt = sum(1 for f in self.faces if f is not None)
        self.steps = steps
        self.rej = dict(rej)
        return self.nt

    def final_arrays(self):
        keep = [i for i, f in enumerate(self.faces) if f is not None]
        tris = [self.faces[i] for i in keep]
        fpieces = [self.fpiece[i] for i in keep]
        used = sorted({v for f in tris for v in f})
        remap = {v: i for i, v in enumerate(used)}
        pos = np.array([self.pos[v] for v in used], dtype=np.float64)
        uv = np.array([self.uv[v] for v in used], dtype=np.float64)
        weights = [self.weights[v] for v in used]
        tris2 = [(remap[a], remap[b], remap[c]) for a, b, c in tris]
        return pos, uv, weights, tris2, fpieces


def surface_error(pos_orig, tris_orig, pos_lod, tris_lod, n_samples=20000):
    from scipy.spatial import cKDTree

    rng = np.random.default_rng(1)

    def sample(pos, tris, n):
        if not tris:
            return pos
        tris = np.asarray(tris, dtype=np.int64)
        a, b, c = pos[tris[:, 0]], pos[tris[:, 1]], pos[tris[:, 2]]
        area = 0.5 * np.linalg.norm(np.cross(b - a, c - a), axis=1)
        if area.sum() <= 1e-12:
            return pos
        idx = rng.choice(len(tris), size=min(n, max(len(tris) * 4, n)), p=area / area.sum())
        r1 = np.sqrt(rng.random(len(idx)))
        r2 = rng.random(len(idx))
        return ((1 - r1)[:, None] * a[idx] + (r1 * (1 - r2))[:, None] * b[idx]
                + (r1 * r2)[:, None] * c[idx])

    so = sample(pos_orig, tris_orig, n_samples)
    sl = sample(pos_lod, tris_lod, n_samples)
    t1 = cKDTree(so)
    t2 = cKDTree(sl)
    d1, _ = t1.query(sl)
    d2, _ = t2.query(so)
    all_d = np.r_[d1, d2]
    diag = float(np.linalg.norm(pos_orig.max(0) - pos_orig.min(0))) or 1.0
    return {
        "mean": float(all_d.mean()), "p95": float(np.percentile(all_d, 95)),
        "p99": float(np.percentile(all_d, 99)), "max": float(all_d.max()),
        "mean_pct": float(all_d.mean() / diag * 100.0),
        "p95_pct": float(np.percentile(all_d, 95) / diag * 100.0),
        "p99_pct": float(np.percentile(all_d, 99) / diag * 100.0),
        "max_pct": float(all_d.max() / diag * 100.0), "diag": diag,
    }


def quant_weights(wd, bones):
    """Pesos normalizados de un vertice -> enteros de 12 bits que suman 4095."""
    vals = np.array([max(0.0, float(wd.get(b, 0.0))) for b in bones], dtype=np.float64)
    if len(vals) == 1:
        return [4095]
    tot = vals.sum()
    if tot <= 0:
        vals = np.ones(len(bones))
        tot = len(vals)
    raw = vals / tot * 4095.0
    ints = np.floor(raw).astype(np.int64)
    rem = int(4095 - ints.sum())
    frac = raw - ints
    for k in np.argsort(-frac)[:max(0, rem)]:
        ints[k] += 1
    return [int(x) for x in ints]


def world_to_raw(world_pos, wd, mats):
    """Invierte el skinning de reposo: mundo -> posicion raw VIF (unidades int16)."""
    M = np.zeros((4, 4), dtype=np.float64)
    for b, w in wd.items():
        M += float(w) * mats[b]
    inv = np.linalg.inv(M)
    q = np.r_[world_pos, 1.0] @ inv
    return q[:3] * 16.0, M


def filter_view(pos, uv, tris, fpieces, inv_piece, cats):
    """Deja solo las piezas cuya categoria esta en `cats` (para previa de un aspecto)."""
    keep = [i for i, fp in enumerate(fpieces) if inv_piece[fp][1] in cats]
    tr = [tris[i] for i in keep]
    fp = [fpieces[i] for i in keep]
    used = sorted({v for t in tr for v in t})
    remap = {v: i for i, v in enumerate(used)}
    pos2 = pos[used] if used else np.zeros((0, 3), dtype=np.float64)
    uv2 = uv[used] if used else np.zeros((0, 2), dtype=np.float64)
    tr2 = [(remap[a], remap[b], remap[c]) for a, b, c in tr]
    return pos2, uv2, tr2, fp


def encode_vif_block(block, mesh, world, uv, weights, tris, fpieces, mats):
    """Reescribe un bloque VIF PS2 valido para runtime/common/vif.c con la malla reducida."""
    chunk0 = struct.unpack_from("<I", block, 0x24)[0]
    prefix = bytearray(block[:chunk0])
    node_ids = pp.node_ids(block)
    node_index = {nid: i for i, nid in enumerate(node_ids)}
    t2_count = struct.unpack_from("<I", block, 0x14)[0]
    bone_base = 1                      # slot = (addr-bone_base)/4
    inv_piece = {v: k for k, v in mesh.piece_id.items()}

    nv = len(world)
    wnorm = compute_normals(world, tris)
    raw_pos = np.zeros((nv, 3), dtype=np.float64)
    raw_nrm = np.zeros((nv, 3), dtype=np.float64)
    for i in range(nv):
        rp, M = world_to_raw(world[i], weights[i], mats)
        raw_pos[i] = rp
        A = M[:3, :3]
        nr = wnorm[i] @ A.T
        ln = np.linalg.norm(nr)
        raw_nrm[i] = nr / ln if ln > 1e-12 else np.array([0.0, 1.0, 0.0])
    qpos = np.clip(np.round(raw_pos), -32768, 32767).astype(np.int64)
    qnrm = np.clip(np.round(raw_nrm * 32767.0), -32767, 32767).astype(np.int64)
    quv = np.clip(np.round(uv), -32768, 32767).astype(np.int64)

    tri_by_piece = defaultdict(list)
    for tri, fp in zip(tris, fpieces):
        tri_by_piece[fp].append(tri)

    def make_chunk(tris_c, node_idx, cat):
        used = sorted({v for t in tris_c for v in t})
        groups = defaultdict(list)
        for v in used:
            key = tuple(sorted(weights[v].keys()))
            if len(key) > 4:
                key = tuple(sorted(weights[v], key=lambda b: -weights[v][b])[:4])
            groups[key].append(v)
        groups = sorted(groups.items())
        used_bones = sorted({b for key, _vids in groups for b in key})
        t1 = [b for b in used_bones if b < 19]
        t2 = [b - 19 for b in used_bones if b >= 19]
        if len(t1) + len(t2) > 16:
            raise RuntimeError("trozo VIF con demasiados huesos (%d)" % (len(t1) + len(t2)))
        n1 = len(t1)
        n2 = len(t2)
        bone_list = t1 + t2
        slot_of = {b: k for k, b in enumerate(t1)}
        slot_of.update({19 + j: n1 + k for k, j in enumerate(t2)})
        addr = 16
        glist = []
        vaddr = {}
        for key, vids in groups:
            start = addr
            for v in vids:
                vaddr[v] = addr
                addr += 4
            glist.append((key, start, addr, vids))
        nv_c = len(used)
        i0 = 16 + 4 * nv_c
        nidx = 3 * len(tris_c)
        padded = ((nidx + 3) // 4) * 4
        rows = padded // 4
        if i0 + rows > 1024 or rows > 255:
            raise RuntimeError("trozo VIF demasiado grande: %d v, %d tri" % (nv_c, len(tris_c)))
        stream = bytearray()

        def emit_unpack(addr_, vn, vals, nrows=1, usn=0):
            word = (0x60 | ((vn - 1) << 2) | 1) << 24
            word |= ((nrows & 0xFF) << 16)
            word |= (addr_ & 0x3FF) | ((usn & 1) << 14)
            stream.extend(struct.pack("<I", word))
            payload = b"".join(struct.pack("<H", int(x) & 0xFFFF) for x in vals)
            payload += b"\0" * (((len(payload) + 3) & ~3) - len(payload))
            stream.extend(payload)

        # cabecera raiz (indice_start = i0, bone_base)
        emit_unpack(0, 4, [0, 0, 16, bone_base, 0, 0, i0, 0], nrows=2, usn=1)
        for key, start, end, vids in glist:
            row1 = [0, 0, 0, 0]
            for k, b in enumerate(key):
                row1[k] = bone_base + 4 * slot_of[b]
            emit_unpack(0, 4, [0, 0, start, end] + row1, nrows=2, usn=1)
            nweights = 0 if len(key) == 1 else 2 * (len(key) - 1)
            emit_unpack(0, 2, [len(vids), nweights], nrows=1, usn=1)
        for key, start, end, vids in glist:
            for v in vids:
                a = vaddr[v]
                emit_unpack(a, 3, qpos[v], usn=0)
                emit_unpack(a + 1, 3, qnrm[v], usn=0)
                wv = quant_weights(weights[v], key)
                wv = wv + [0] * (4 - len(wv))
                emit_unpack(a + 2, 4, wv, usn=1)
                emit_unpack(a + 3, 4, [quv[v][0], quv[v][1], 0, 0], usn=0)
        idx = []
        for a, b, c in tris_c:
            idx.extend([vaddr[a] | 0x8000, vaddr[b] | 0x8000, vaddr[c]])
        pad_idx = vaddr[used[0]] | 0x8000
        while len(idx) % 4:
            idx.append(pad_idx)
        at = i0
        for start in range(0, len(idx), 64 * 4):
            nr = min(64, (len(idx) - start) // 4)
            emit_unpack(at, 4, idx[start:start + nr * 4], nrows=nr, usn=1)
            at += nr
        hdr = bytearray(0xB0)
        size = 0xB0 + len(stream)
        pad = (-size) & 15
        if pad:
            stream.extend(b"\0" * pad)
            size += pad
        struct.pack_into("<I", hdr, 0x00, size)
        struct.pack_into("<I", hdr, 0x10, len(idx))
        struct.pack_into("<I", hdr, 0x1C, n1)
        struct.pack_into("<I", hdr, 0x24, n2)
        struct.pack_into("<I", hdr, 0x34, node_idx)
        hdr[0x43] = cat & 0xFF
        if 0x90 + 2 * (n1 + n2) > 0xB0:
            raise RuntimeError("bone_list no cabe en cabecera de trozo")
        struct.pack_into("<%dH" % (n1 + n2), hdr, 0x90, *bone_list)
        return bytes(hdr) + bytes(stream)

    chunks = []
    for pno, tris_p in sorted(tri_by_piece.items()):
        node_id, cat = inv_piece[pno]
        node_idx = node_index.get(node_id, 0)
        cur = []
        cur_v = set()
        cur_b = set()
        for tri in tris_p:
            new_v = cur_v | set(tri)
            new_b = cur_b | {b for v in tri for b in weights[v].keys()}
            nt = len(cur) + 1
            nv_t = len(new_v)
            if cur and (16 + 4 * nv_t + ((3 * nt + 3) // 4) > 1020 or
                        nv_t > 190 or nt > 245 or len(new_b) > 16):
                chunks.append(make_chunk(cur, node_idx, cat))
                cur = []
                cur_v = set()
                cur_b = set()
                new_v = set(tri)
                new_b = {b for v in tri for b in weights[v].keys()}
            cur.append(tri)
            cur_v = new_v
            cur_b = new_b
        if cur:
            chunks.append(make_chunk(cur, node_idx, cat))

    out = bytearray(prefix)
    for ch in chunks:
        out.extend(ch)
    struct.pack_into("<I", out, 0x20, len(chunks))
    struct.pack_into("<I", out, 0x24, chunk0)
    struct.pack_into("<I", out, 0x2C, len(out))
    return bytes(out), {"chunks": len(chunks), "bytes": len(out),
                        "max_raw_pos_err": float(np.max(np.abs(raw_pos - qpos))) if nv else 0.0}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--afs", required=True, help="0_text.afs de PS2")
    ap.add_argument("--entry", type=int, required=True, help="entrada del cuerpo en el AFS PS2")
    ap.add_argument("--block", type=int, default=0, help="bloque PS2 (0 = LOD alto)")
    ap.add_argument("--target-tris", type=int, help="triangulos objetivo")
    ap.add_argument("--ratio", type=float, help="fraccion de triangulos respecto al original")
    ap.add_argument("--ref-afs", help="AFS PSP de referencia (opcional)")
    ap.add_argument("--ref-entry", type=int, help="entrada PSP de referencia")
    ap.add_argument("--ref-block", type=int, default=1, help="bloque PSP (1 = cuerpo LOD alto)")
    ap.add_argument("--ref-factor", type=float, default=1.0,
                    help="multiplicador sobre los triangulos PSP de referencia (p. ej. 1.2)")
    ap.add_argument("--min-piece-ratio", type=float, default=0.35,
                    help="minimo de triangulos conservados por pieza (fraccion, 0.35)")
    ap.add_argument("--out-prefix", required=True, help="prefijo de los OBJ y el informe")
    ap.add_argument("--vif-out", help="escribe tambien un bloque .vif reducido para vif.c")
    ap.add_argument("--preview-cats",
                    help="categorias visibles para la previa/error (p. ej. 0,1,2,3,5,12,17,19,21,31,34,35,40,49,53)")
    a = ap.parse_args()

    t0 = time.time()
    block = load_block(a.afs, a.entry, a.block)
    pieces = decode_piece_vertices(block)
    mats = rest_matrices(block)
    orig_tris_raw = sum(len(d["tris"]) for d in pieces.values())
    orig_chunks = sum(d["chunks"] for d in pieces.values())
    orig_pieces = len(pieces)

    ref_tris = None
    if a.ref_afs and a.ref_entry is not None:
        with open(os.path.expanduser(a.ref_afs), "rb") as f:
            _fmt, ents = pes6_afs.read_toc(f)
            bl = pm.load_model(f, ents, a.ref_entry)
        if bl and a.ref_block < len(bl):
            ref_tris = sum(sum(max(0, len(st) - 2) for _t, st in ch["strips"])
                           for ch in pm.parse_chunks(bl[a.ref_block]) if ch["vtype"] != 0x122)

    mesh = Mesh(pieces, mats)
    if a.target_tris:
        target = a.target_tris
    elif a.ratio:
        target = max(1, int(round(orig_tris_raw * a.ratio)))
    elif ref_tris:
        target = max(1, int(round(ref_tris * a.ref_factor)))
    else:
        raise SystemExit("hace falta --target-tris, --ratio o --ref-afs/--ref-entry")
    if ref_tris and not a.target_tris and not a.ratio:
        print("PSP ref %s[%d] bloque %d: %d tri -> objetivo %.0f (x%.2f)" %
              (a.ref_afs, a.ref_entry, a.ref_block, ref_tris, target, a.ref_factor))

    orig_world = np.array([x for x in mesh.pos], dtype=np.float64)
    orig_uv = np.array([x for x in mesh.uv], dtype=np.float64)
    orig_tris = [f for f in mesh.faces]
    orig_fpieces = list(mesh.fpiece)
    orig_welded_tris = len(orig_tris)
    orig_welded_verts = len(orig_world)

    mesh.simplify(target, a.min_piece_ratio)
    world, uv, weights, tris, fpieces = mesh.final_arrays()

    inv_piece = {v: k for k, v in mesh.piece_id.items()}
    preview_cats = None
    if a.preview_cats:
        preview_cats = {int(x, 0) for x in a.preview_cats.split(",") if x.strip()}
    if preview_cats is not None:
        o_world, o_uv, o_tris, _ = filter_view(orig_world, orig_uv, orig_tris, orig_fpieces, inv_piece, preview_cats)
        p_world, p_uv, p_tris, _ = filter_view(world, uv, tris, fpieces, inv_piece, preview_cats)
    else:
        o_world, o_uv, o_tris = orig_world, orig_uv, orig_tris
        p_world, p_uv, p_tris = world, uv, tris

    err = surface_error(o_world, o_tris, p_world, p_tris)
    bbox0 = (o_world.min(0), o_world.max(0))
    bbox1 = (p_world.min(0), p_world.max(0)) if len(p_world) else bbox0

    os.makedirs(os.path.dirname(os.path.abspath(a.out_prefix)), exist_ok=True)
    write_obj(a.out_prefix + "_orig.obj", o_world, o_uv, o_tris)
    write_obj(a.out_prefix + "_lod.obj", p_world, p_uv, p_tris)
    vif_info = None
    if a.vif_out:
        vif_block, vif_info = encode_vif_block(block, mesh, world, uv, weights, tris, fpieces, mats)
        with open(a.vif_out, "wb") as vo:
            vo.write(vif_block)

    pp0 = defaultdict(int)
    for p in orig_fpieces:
        pp0[p] += 1
    pp1 = defaultdict(int)
    for p in fpieces:
        pp1[p] += 1
    lost_pieces = len(set(pp0) - set(pp1))
    rep = []
    rep.append("entrada: %s [%d] bloque %d" % (a.afs, a.entry, a.block))
    rep.append("PS2 LOD0: %d triangulos validos, %d piezas, %d chunks" % (
        orig_tris_raw, orig_pieces, orig_chunks))
    rep.append("malla mundo: %d vertices, %d triangulos (islas manifold: %s)" % (
        orig_welded_verts, orig_welded_tris, mesh.split_stats))
    if ref_tris:
        rep.append("PSP referencia: %d triangulos (factor %.2f -> objetivo %d)" % (
            ref_tris, a.ref_factor, target))
    rep.append("objetivo: %d triangulos; resultado: %d triangulos, %d vertices, %d piezas con caras" % (
        target, len(tris), len(world), len(pp1)))
    rep.append("reduccion: %.1f%% triangulos; piezas perdidas: %d" % (
        (1.0 - len(tris) / max(1, len(orig_tris))) * 100.0, lost_pieces))
    rep.append("bbox orig: min %s max %s" % (
        np.round(bbox0[0], 2).tolist(), np.round(bbox0[1], 2).tolist()))
    rep.append("bbox lod : min %s max %s" % (
        np.round(bbox1[0], 2).tolist(), np.round(bbox1[1], 2).tolist()))
    rep.append("error superficie (mundo): media %.3f (%.2f%%), p95 %.3f (%.2f%%), p99 %.3f (%.2f%%), "
               "max %.3f (%.2f%%) diag %.1f" % (
                   err["mean"], err["mean_pct"], err["p95"], err["p95_pct"],
                   err["p99"], err["p99_pct"], err["max"], err["max_pct"], err["diag"]))
    if preview_cats is not None:
        rep.append("previa (categorias %s): original %d tri -> LOD %d tri" % (
            a.preview_cats, len(o_tris), len(p_tris)))
    if vif_info:
        rep.append("VIF: %s (%d trozos, %d bytes, error redondeo raw pos %.3f)" % (
            a.vif_out, vif_info["chunks"], vif_info["bytes"], vif_info["max_raw_pos_err"]))
    rep.append("pasos QEM: %d; rechazos: %s; tiempo %.1fs" % (
        getattr(mesh, "steps", 0), getattr(mesh, "rej", {}), time.time() - t0))
    txt = "\n".join(rep) + "\n"
    with open(a.out_prefix + "_reporte.txt", "w") as o:
        o.write(txt)
    print(txt, end="")


if __name__ == "__main__":
    main()
