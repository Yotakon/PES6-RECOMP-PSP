#!/usr/bin/env python3
"""Reduce el LOD alto (PS2 bloque 0) de un cuerpo PS2 conservando forma y piezas.

Lee una entrada de 0_text.afs de PS2 (formato VIF, ver pes6_ps2model.py) y aplica
simplificacion QEM por piezas (nodo, categoria) sin unir piezas distintas. Mantiene
silueta, bordes (con quadricas de contorno), winding, normales, huesos/pesos por
vertice y el reparto de piezas. Es una herramienta de prueba/medicion: escribe OBJ
en pose de reposo (mundo) para comparar visualmente con el visor P6M.

Uso:
  lod_decimate.py --afs AFS --entry 996 --target-tris 1900 --out-prefix build/lod/body996
  lod_decimate.py --afs AFS --entry 996 --ref-afs PSP_AFS --ref-entry 1129 --ref-block 1 --ref-factor 1.1 ...
  lod_decimate.py --afs AFS --entry 996 --ratio 0.42 --out-prefix build/lod/body996

Salidas:
  PREFIX_orig.obj, PREFIX_lod.obj  (pose de reposo, para p6m convert/render)
  PREFIX_reporte.txt                (conteos, piezas, error de superficie)

Dependencias: numpy, scipy (solo para el informe de distancias). Estructura y
atributos: los vertices se sueldan dentro de cada pieza por posicion + huesos/pesos;
las UV se interpolan, no se separan islas (limitacion de esta primera prueba).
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
    """Matrices 4x4 en pose de reposo: tabla 1 (+0x80) y tabla 2 compuesta."""
    t1 = np.frombuffer(block, dtype="<f4", count=19 * 16, offset=0x80).reshape(19, 4, 4).astype(np.float64)
    cnt, poff, loff = struct.unpack_from("<III", block, 0x14)
    if cnt > 64 or poff + 4 * cnt > len(block) or loff + 64 * cnt > len(block):
        cnt = 0
    pairs = [struct.unpack_from("<2h", block, poff + 4 * i) for i in range(cnt)]
    loc = np.frombuffer(block, dtype="<f4", count=16 * cnt, offset=loff).reshape(cnt, 4, 4).astype(np.float64) if cnt else []
    out = [t1[i].copy() for i in range(19)]
    for j, (_frame, parent) in enumerate(pairs):
        m = loc[j].copy()
        m[3, :3] /= 2048.0
        if 0 <= parent < 19:
            out.append(m @ t1[parent])
        else:
            out.append(np.eye(4))
    return out


def decode_piece_vertices(block):
    """-> {piece: {pos, nrm, uv, weights, tris, chunks}}, con influencias resueltas a huesos globales."""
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
        # bone_base = fin de la cabecera raiz del trozo (primer V4-16 con addr 0)
        bone_base = 0
        for u in pp.decode_chunk(block, c, s):
            if u["addr"] == 0 and u["vn"] == 4 and u["bits"] == 16 and u["n"] == 2:
                row = pp.read_unpack(block, u)
                bone_base = row[0][3]
                break
        groups = pp.groups(block, c, s)
        mem, idx = pp.chunk_mesh(block, c, s)
        vs = pp.vertices(mem, idx)
        d = pieces.setdefault(piece, {"pos": [], "nrm": [], "uv": [], "weights": [], "tris": [], "chunks": 0})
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
                if bi >= len(g["bones"]):
                    continue
                slot = (g["bones"][bi] - bone_base) // 4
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
                if wt <= 0:
                    continue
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
            d["nrm"].append(tuple(v["n"] or (0, 0, 0)))
            d["uv"].append(tuple(v["t"]))
            d["weights"].append(wd)
        # triangulos fan por racha
        for run in pp.triangle_runs(vs):
            for i in range(len(run) - 2):
                tri = []
                ok = True
                for q in (run[0], run[i + 1], run[i + 2]):
                    if q["a"] not in remap:
                        ok = False
                        break
                    tri.append(remap[q["a"]])
                if ok and len(set(tri)) == 3:
                    d["tris"].append(tuple(tri))
    return pieces


def transform_points(raw_pos, weights, mats):
    """raw_pos (N,3) en unidades int16 -> pose de reposo en mundo (p/16 * M, como docs/48)."""
    p = np.asarray(raw_pos, dtype=np.float64) / 16.0
    out = np.zeros_like(p)
    for i, wd in enumerate(weights):
        acc = np.zeros(3, dtype=np.float64)
        for b, w in wd.items():
            if b < len(mats):
                acc += w * (np.r_[p[i], 1.0] @ mats[b])[:3]
        out[i] = acc
    return out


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
            o.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (ia, ia, ia, ib, ib, ib, ic, ic, ic))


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


class Mesh:
    def __init__(self, pieces):
        self.pos = []
        self.uv = []
        self.weights = []
        self.piece = []
        self.faces = []
        self.fpiece = []
        self.active = []
        self.piece_faces = defaultdict(int)
        self.vf = []
        self.piece_id = {k: i for i, k in enumerate(sorted(pieces.keys()))}
        seen_faces = set()
        for key in sorted(pieces.keys()):
            d = pieces[key]
            pno = self.piece_id[key]
            keymap = {}
            for i, (ppos, uvv, wd) in enumerate(zip(d["pos"], d["uv"], d["weights"])):
                # Suelda por posicion + huesos/pesos (las UV se interpolan; no separa islas UV)
                wk = tuple(sorted((b, round(w * 4095)) for b, w in wd.items()))
                k = (pno, ppos[0], ppos[1], ppos[2], wk)
                vid = keymap.get(k)
                if vid is None:
                    vid = len(self.pos)
                    keymap[k] = vid
                    self.pos.append(np.array(ppos, dtype=np.float64))
                    self.uv.append(np.array(uvv, dtype=np.float64))
                    self.weights.append(dict(wd))
                    self.piece.append(pno)
                    self.vf.append(set())
            for a, b, c in d["tris"]:
                vs = [keymap[(pno, d["pos"][i][0], d["pos"][i][1], d["pos"][i][2],
                              tuple(sorted((bb, round(ww * 4095)) for bb, ww in d["weights"][i].items())))]
                      for i in (a, b, c)]
                if len(set(vs)) < 3:
                    continue
                # desduplicar caras repetidas dentro de la pieza
                fs = tuple(sorted(vs))
                if (pno, fs) in seen_faces:
                    continue
                seen_faces.add((pno, fs))
                fid = len(self.faces)
                self.faces.append(tuple(vs))
                self.fpiece.append(pno)
                self.active.append(True)
                self.piece_faces[pno] += 1
                for v in vs:
                    self.vf[v].add(fid)
        self.nv = len(self.pos)
        self.nt = sum(1 for x in self.active if x)

    def face_normal(self, fid):
        a, b, c = self.faces[fid]
        p = self.pos
        return np.cross(p[b] - p[a], p[c] - p[a])

    def simplify(self, target_tris, min_piece_ratio=0.25):
        nv = self.nv
        p = self.pos
        min_faces = {pno: min(n, max(1, int(round(n * min_piece_ratio))))
                     for pno, n in self.piece_faces.items()}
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

        # quadricas de plano
        for fid, f in enumerate(self.faces):
            a, b, c = f
            n = np.cross(p[b] - p[a], p[c] - p[a])
            ln = np.linalg.norm(n)
            if ln < 1e-12:
                continue
            n = n / ln
            d = -float(np.dot(n, p[a]))
            q = np.outer(np.r_[n, d], np.r_[n, d])
            for v in f:
                Q[v] += q
            add_edge_face(a, b, fid)
            add_edge_face(b, c, fid)
            add_edge_face(c, a, fid)

        # quadricas de borde (conservan contorno y costuras topologicas)
        BORDER_W = 100.0
        for (a, b), fs in edges.items():
            if len(fs) != 1:
                continue
            fid = next(iter(fs))
            face = self.faces[fid]
            fn = self.face_normal(fid)
            e = p[b] - p[a]
            # plano perpendicular al triangulo y que contiene el borde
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
            cand = []
            # En bordes abiertos no se saca el vertice del segmento: evita picos y cortes.
            is_border = len(edges.get(edge_key(u, v), ())) == 1
            if not is_border:
                try:
                    x = np.linalg.solve(A, -bv)
                    if np.all(np.isfinite(x)):
                        cand.append(x)
                except np.linalg.LinAlgError:
                    pass
            cand.extend([pu, pv, mid])
            best = None
            bestc = None
            elen = float(np.linalg.norm(pu - pv))
            for x in cand:
                if x is not mid and np.linalg.norm(x - mid) > 1.5 * elen + 1e-9:
                    continue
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
            return max(0.0, bestc), best

        heap = []
        cnt = 0
        for (a, b), fs in edges.items():
            if len(fs) > 2:
                continue
            c, x = cost_pos(a, b)
            heapq.heappush(heap, (c, cnt, a, b, ver[a], ver[b]))
            cnt += 1

        cur_tris = self.nt
        target = max(1, int(target_tris))
        steps = 0
        rej = defaultdict(int)
        while cur_tris > target and heap:
            c, _, u, v, vu, vv = heapq.heappop(heap)
            if not alive[u] or not alive[v] or ver[u] != vu or ver[v] != vv:
                rej["stale"] += 1
                continue
            ek = edge_key(u, v)
            fs = edges.get(ek)
            if not fs:
                continue
            if len(fs) > 2:
                rej["nonmanifold"] += 1
                continue
            # condicion de enlace (relajada para mallas abiertas/no manifold)
            common = vadj[u] & vadj[v]
            if len(common) < len(fs):
                rej["link"] += 1
                continue
            newpos, newc = None, None
            # recalcular por si cambiaron quadricas (no deberia con versiones)
            c2, newpos = cost_pos(u, v)
            newc = c2
            # comprobar que no se invierten caras
            affected = set(self.vf[u]) | set(self.vf[v])
            removed = [fid for fid in affected if u in self.faces[fid] and v in self.faces[fid]]
            kept = [fid for fid in affected if fid not in removed]
            pno = self.piece[u]
            if self.piece[v] != pno:
                rej["piece"] += 1
                continue
            lost = len(removed)
            if lost and self.piece_faces[pno] - lost < min_faces.get(pno, 1):
                rej["piece"] += 1
                continue
            ok = True
            for fid in kept:
                f = self.faces[fid]
                a, b, cc = f
                oldn = self.face_normal(fid)
                if np.linalg.norm(oldn) < 1e-12:
                    continue
                q = [a, b, cc]
                for j in range(3):
                    if q[j] == v:
                        q[j] = u
                if len(set(q)) < 3:
                    ok = False
                    break
                npos = [newpos if x == u else p[x] for x in q]
                newn = np.cross(npos[1] - npos[0], npos[2] - npos[0])
                if np.linalg.norm(newn) < 1e-9 or np.linalg.norm(oldn) < 1e-12:
                    ok = False
                    break
                if float(np.dot(oldn, newn)) <= 0.2 * np.linalg.norm(oldn) * np.linalg.norm(newn):
                    ok = False
                    break
            if not ok:
                rej["flip"] += 1
                continue

            # fusionar atributos (interpolacion por posicion sobre el borde)
            duv = p[v] - p[u]
            t = float(np.dot(newpos - p[u], duv) / max(1e-12, np.dot(duv, duv)))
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
                if not self.active[fid]:
                    continue
                f = self.faces[fid]
                for a, b, cc in ((f[0], f[1], f[2]), (f[1], f[2], f[0]), (f[2], f[0], f[1])):
                    rem_edge_face(a, b, fid)
                for x in f:
                    self.vf[x].discard(fid)
            for fid in removed:
                if self.active[fid]:
                    self.active[fid] = False
                    self.faces[fid] = None
                    cur_tris -= 1
                    self.piece_faces[pno] -= 1
            for fid in kept:
                if not self.active[fid]:
                    continue
                f = self.faces[fid]
                f2 = tuple(u if x == v else x for x in f)
                self.faces[fid] = f2
                for x in f2:
                    self.vf[x].add(fid)
                add_edge_face(f2[0], f2[1], fid)
                add_edge_face(f2[1], f2[2], fid)
                add_edge_face(f2[2], f2[0], fid)
            alive[v] = False
            self.vf[v].clear()
            p[u] = newpos
            self.uv[u] = uv
            self.weights[u] = wd
            Q[u] = Q[u] + Q[v]
            Q[v] = 0.0
            ver[u] += 1
            steps += 1
            # empujar aristas nuevas de u
            for w in list(vadj[u]):
                if alive[w]:
                    ek2 = edge_key(u, w)
                    if ek2 in edges and len(edges[ek2]) <= 2:
                        c3, _ = cost_pos(u, w)
                        heapq.heappush(heap, (c3, cnt, ek2[0], ek2[1], ver[ek2[0]], ver[ek2[1]]))
                        cnt += 1
        self.active_v = alive
        self.nt = cur_tris
        self.steps = steps
        self.rej = dict(rej)
        return cur_tris

    def final_arrays(self):
        keep = [i for i, f in enumerate(self.faces) if self.active[i] and f is not None]
        tris = [self.faces[i] for i in keep]
        fpieces = [self.fpiece[i] for i in keep]
        used = sorted({v for f in tris for v in f})
        remap = {v: i for i, v in enumerate(used)}
        pos = np.array([self.pos[v] for v in used], dtype=np.float64)
        uv = np.array([self.uv[v] for v in used], dtype=np.float64)
        weights = [self.weights[v] for v in used]
        tris2 = [(remap[a], remap[b], remap[c]) for a, b, c in tris]
        return pos, uv, weights, tris2, fpieces


def surface_error(pos_orig, tris_orig, pos_lod, tris_lod, n_samples=6000):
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
        pts = (1 - r1)[:, None] * a[idx] + (r1 * (1 - r2))[:, None] * b[idx] + (r1 * r2)[:, None] * c[idx]
        return pts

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
        "max": float(all_d.max()), "mean_pct": float(all_d.mean() / diag * 100.0),
        "p95_pct": float(np.percentile(all_d, 95) / diag * 100.0),
        "max_pct": float(all_d.max() / diag * 100.0), "diag": diag,
    }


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
                    help="multiplicador sobre los triangulos PSP de referencia (p. ej. 1.15)")
    ap.add_argument("--out-prefix", required=True, help="prefijo de los OBJ y el informe")
    ap.add_argument("--min-piece-ratio", type=float, default=0.25,
                    help="minimo de triangulos conservados por pieza como fraccion de los originales (0.25)")
    a = ap.parse_args()

    t0 = time.time()
    block = load_block(a.afs, a.entry, a.block)
    pieces = decode_piece_vertices(block)
    mats = rest_matrices(block)
    # referencia PSP: contar triangulos de su bloque con pes6_models
    ref_tris = None
    if a.ref_afs and a.ref_entry is not None:
        with open(os.path.expanduser(a.ref_afs), "rb") as f:
            _fmt, ents = pes6_afs.read_toc(f)
            bl = pm.load_model(f, ents, a.ref_entry)
        if bl and a.ref_block < len(bl):
            ref_tris = sum(sum(max(0, len(st) - 2) for _t, st in ch["strips"])
                           for ch in pm.parse_chunks(bl[a.ref_block]) if ch["vtype"] != 0x122)

    mesh = Mesh(pieces)
    orig_tris_raw = sum(len(d["tris"]) for d in pieces.values())
    orig_pieces = len(pieces)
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

    # geometria original en pose de reposo
    orig_pos_raw = np.array([x for x in mesh.pos], dtype=np.float64)
    orig_uv = np.array([x for x in mesh.uv], dtype=np.float64)
    orig_w = [dict(x) for x in mesh.weights]
    orig_tris = [f for f in mesh.faces if f is not None]
    orig_world = transform_points(orig_pos_raw, orig_w, mats)

    mesh.simplify(target, a.min_piece_ratio)
    pos_raw, uv, weights, tris, fpieces = mesh.final_arrays()
    world = transform_points(pos_raw, weights, mats)

    # error de forma en mundo
    err = surface_error(orig_world, orig_tris, world, tris)
    bbox0 = (orig_world.min(0), orig_world.max(0))
    bbox1 = (world.min(0), world.max(0)) if len(world) else bbox0

    os.makedirs(os.path.dirname(os.path.abspath(a.out_prefix)), exist_ok=True)
    write_obj(a.out_prefix + "_orig.obj", orig_world, orig_uv, orig_tris)
    write_obj(a.out_prefix + "_lod.obj", world, uv, tris)

    pp0 = defaultdict(int)
    for p in mesh.fpiece:
        pp0[p] += 1
    pp1 = defaultdict(int)
    for p in fpieces:
        pp1[p] += 1
    lost_pieces = len(set(pp0) - set(pp1))
    rep = []
    rep.append("entrada: %s [%d] bloque %d" % (a.afs, a.entry, a.block))
    rep.append("PS2 LOD0: %d triangulos validos (sin degenerados), %d piezas, %d chunks" % (
        orig_tris_raw, orig_pieces, sum(d["chunks"] for d in pieces.values())))
    rep.append("malla soldada original: %d vertices, %d triangulos" % (len(orig_pos_raw), len(orig_tris)))
    if ref_tris:
        rep.append("PSP referencia: %d triangulos (factor %.2f -> objetivo %d)" % (ref_tris, a.ref_factor, target))
    rep.append("objetivo: %d triangulos; resultado: %d triangulos, %d vertices, %d piezas con caras" % (
        target, len(tris), len(pos_raw), len(pp1)))
    rep.append("reduccion: %.1f%% triangulos; piezas perdidas: %d" % (
        (1.0 - len(tris) / max(1, len(orig_tris))) * 100.0, lost_pieces))
    rep.append("bbox orig: min %s max %s" % (np.round(bbox0[0], 2).tolist(), np.round(bbox0[1], 2).tolist()))
    rep.append("bbox lod : min %s max %s" % (np.round(bbox1[0], 2).tolist(), np.round(bbox1[1], 2).tolist()))
    rep.append("error superficie (mundo): media %.3f (%.2f%%), p95 %.3f (%.2f%%), max %.3f (%.2f%%) diag %.1f" % (
        err["mean"], err["mean_pct"], err["p95"], err["p95_pct"], err["max"], err["max_pct"], err["diag"]))
    rep.append("pasos QEM: %d; rechazos: %s; tiempo %.1fs" % (
        getattr(mesh, "steps", 0), getattr(mesh, "rej", {}), time.time() - t0))
    txt = "\n".join(rep) + "\n"
    with open(a.out_prefix + "_reporte.txt", "w") as o:
        o.write(txt)
    print(txt, end="")


if __name__ == "__main__":
    main()
