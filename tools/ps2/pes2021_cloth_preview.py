#!/usr/bin/env python3
"""Animacion de camiseta PES 2021 con la malla y parametros de Cloth FX.

Usa los datos reales del mod Cloth FX (content/cloth-render/meshes/*.clmesh,
cloth-fx.ini) sobre un cuerpo P6M ya convertido (bodies_p6m_pes2021.py) con su
animacion embebida (pes2021_anim_to_p6m.py), y renderiza fotogramas PNG + GIF.

Uso:
  pes2021_cloth_preview.py MODELO_ANIM.p6m --shirt-fmdl shirt_out.fmdl
      --clmesh shirt_out.clmesh --ini cloth-fx.ini --out DIR
      [--p6m tmp/p6m] [--anim 0] [--view front] [--size 500x700]

  MODELO_ANIM.p6m   P6M (p. ej. manga corta) con bloque ANIM
  --shirt-fmdl      FMDL fuente de la camisa (shirt_out.fmdl / shirt_in.fmdl)
                    para mapear los vertices del clmesh al bloque de camisa P6M
  --clmesh          malla de simulacion Cloth FX (shirt_out.clmesh o shirt_in)
  --ini             cloth-fx.ini del mod (parametros cloth_*/wind*)
  --out             directorio de salida (frame_XXX.png, preview.gif, montage)
  --p6m             binario CLI p6m para el render software (defecto tmp/p6m)
  --view/size       vista y tamano de render (front/back/side)
  --wind-mode N     0 off, 1 brisa, 2 rafagas, 3 remolino (Cloth FX wind)
  --wind-speed M    m/s (defecto cloth-fx.ini wind_speed=3)
  --wind-dir DEG    direccion del viento en grados (defecto ini wind_dir=0)
  --wind-drag K     coeficiente de presion normal (defecto 0.5)
  --gravity-scale K factor efectivo de gravedad (defecto 0.09)
  --iterations N    pasadas de resortes de arista (defecto 10)
  --max-frames N    limita fotogramas (pruebas rapidas)

Datos de Cloth FX usados:
  - .clmesh (CLMESH2): cabecera 0x24 B; A = nparts registros de 21 u32 con
    (inicio_indices, n_indices, inicio_vertices, n_vertices, ...); por cada
    parte, indices u16 locales + base de vertices; B = nverts * 40 B
    (pos3, normal3, 2 floats, uv2); C = indices u16; chunks VB1 y ROOM
    (float32 por vertice = holgura al cuerpo, 0.001..0.05 m).
  - cloth-fx.ini: cloth_spring, cloth_damp, cloth_grav, cloth_range,
    cloth_thick, cloth_iter, wind, wind_speed, wind_dir.
  - Solver PBD en unidades P6M (s0=419.515): q = desplazamiento relativo a la
    posicion conducida por el esqueleto (skinning P6M); fuerzas de muelle,
    amortiguacion, gravedad, presion de viento sobre la normal de la prenda
    (rafagas si wind_mode>=2), resortes de arista Gauss-Seidel con las aristas
    del clmesh, colision normal (q.N>=0: la superficie objetivo ya esta a la
    holgura ROOM del cuerpo) y tope cloth_range.
    Anclados los hombros/cuello (y>1.35 m o sisa |x|>0.17,y>1.22 en fuente).
  - No es una emulacion del DLL x86_64 de Cloth FX: usa sus mallas, parametros
    y semantica de ajuste (camisa por fuera del pantalon, ROOM al cuerpo).
"""
import argparse
import math
import os
import shutil
import struct
import subprocess
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "p6m"))
sys.path.insert(0, os.path.join(ROOT, "tools", "cara"))
import p6m_lib as P6M          # noqa: E402
import fmdl_face as F          # noqa: E402


def qmat(q):
    x, y, z, w = [float(v) for v in q]
    n = math.sqrt(x*x + y*y + z*z + w*w)
    if n < 1e-12:
        return np.eye(3)
    x, y, z, w = x/n, y/n, z/n, w/n
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])


def eval_pose(M, anim, time):
    bones = M.get("bones", [])
    nb = len(bones)
    a = M["anims"][anim]
    loc = []
    for i, b in enumerate(bones):
        t = np.array(b["t"], float)
        q = np.array(b["r"], float)
        s = np.array(b["s"], float)
        for ch in a.get("channels", []):
            if ch["bone"] != i:
                continue
            keys = ch["times"]
            vals = np.array(ch["vals"], float).reshape(len(keys), 4)
            j = int(np.searchsorted(keys, time, side="right") - 1)
            j = max(0, min(j, len(keys) - 2))
            t0, t1 = keys[j], keys[j + 1]
            u = 0.0 if t1 == t0 else max(0.0, min(1.0, (time - t0) / (t1 - t0)))
            v = vals[j] * (1 - u) + vals[j + 1] * u
            if ch["path"] == 0:
                t = v[:3]
            elif ch["path"] == 1:
                q = v / max(1e-12, float(np.linalg.norm(v)))
            elif ch["path"] == 2:
                s = v[:3]
        L = np.eye(4)
        L[:3, :3] = qmat(q) * s[None, :]
        L[:3, 3] = t
        loc.append(L)
    glob = [None] * nb
    for i in range(nb):
        if glob[i] is None:
            chain = []
            cur = i
            while cur >= 0 and glob[cur] is None:
                chain.append(cur)
                p = int(bones[cur]["parent"])
                cur = p if 0 <= p < nb else -1
            base = np.eye(4)
            if cur >= 0:
                base = glob[cur]
            for j in reversed(chain):
                p = int(bones[j]["parent"])
                glob[j] = (base @ loc[j]) if 0 <= p < nb else loc[j]
                base = glob[j]
    skin = []
    for i, b in enumerate(bones):
        ib = np.array(b["inv_bind"], float).reshape(4, 4).T
        skin.append(glob[i] @ ib)
    return skin


def load_clmesh(path):
    d = open(path, "rb").read()
    if len(d) < 0x24 or d[:8] != b"CLMESH2\0":
        raise ValueError("%s: no es CLMESH2" % path)
    nv, nc, nparts = struct.unpack_from("<3I", d, 8)
    if 0x24 + nparts * 0x54 > len(d):
        raise ValueError("%s: cabecera CLMESH2 invalida" % path)
    A = np.frombuffer(d[0x24:0x24 + nparts * 0x54], "<u4").reshape(nparts, 21)
    o = 0x24 + nparts * 0x54
    if o + nv * 40 + nc * 2 > len(d):
        raise ValueError("%s: bloques CLMESH2 truncados" % path)
    B = np.frombuffer(d[o:o + nv * 40], "<f4", nv * 10).reshape(nv, 10)
    o += nv * 40
    Craw = np.frombuffer(d[o:o + nc * 2], "<u2")
    o += nc * 2
    chunks = {}
    while o + 8 <= len(d):
        _sig, size = struct.unpack_from("<II", d, o)
        tag = d[o:o + 4].rstrip(b"\0").decode("latin1")
        if o + 8 + size > len(d):
            break
        chunks[tag] = d[o + 8:o + 8 + size]
        o += 8 + size
    tris = []
    for j in range(nparts):
        istart, icount, vstart = int(A[j, 0]), int(A[j, 1]), int(A[j, 2])
        if istart + icount > nc or icount % 3:
            raise ValueError("%s: parte %d con indices invalidos" % (path, j))
        ids = Craw[istart:istart + icount].reshape(-1, 3).astype(np.int64) + vstart
        if ids.max(initial=-1) >= nv:
            raise ValueError("%s: indice de vertice fuera de rango" % path)
        tris.append(ids)
    tris = np.concatenate(tris)
    pos = np.asarray(B[:, :3], float)
    nrm = np.asarray(B[:, 3:6], float)
    room = None
    if "ROOM" in chunks and len(chunks["ROOM"]) == nv * 4:
        room = np.asarray(np.frombuffer(chunks["ROOM"], "<f4"), float)
    return pos, nrm, tris, room


def load_ini(path):
    ini = {}
    if path and os.path.exists(path):
        for line in open(path, errors="replace"):
            if "=" in line and not line.lstrip().startswith(";"):
                k, v = line.split("=", 1)
                ini[k.strip()] = v.strip()
    return ini


def main(argv=None):
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("modelo", help="P6M del cuerpo con ANIM")
    ap.add_argument("--shirt-fmdl", required=True, help="FMDL fuente de la camisa")
    ap.add_argument("--clmesh", required=True, help=".clmesh de la camisa")
    ap.add_argument("--ini", default=None, help="cloth-fx.ini")
    ap.add_argument("--out", required=True, help="directorio de salida")
    ap.add_argument("--p6m", default=os.path.join(ROOT, "tmp", "p6m"),
                    help="binario CLI p6m (defecto tmp/p6m del repo)")
    ap.add_argument("--anim", type=int, default=0)
    ap.add_argument("--view", default="front", choices=("front", "back", "side"))
    ap.add_argument("--size", default="500x700")
    ap.add_argument("--wind-mode", type=int, default=None)
    ap.add_argument("--wind-speed", type=float, default=None)
    ap.add_argument("--wind-dir", type=float, default=None)
    ap.add_argument("--wind-drag", type=float, default=0.5)
    ap.add_argument("--gravity-scale", type=float, default=0.09)
    ap.add_argument("--iterations", type=int, default=10)
    ap.add_argument("--max-frames", type=int, default=0)
    ap.add_argument("--keep-p6m", action="store_true")
    a = ap.parse_args(argv)

    if not os.path.exists(a.p6m):
        ap.error("no existe el renderizador %s (compila tools/p6m/p6m.c)" % a.p6m)
    try:
        M = P6M.read_p6m(open(a.modelo, "rb").read())
    except Exception as ex:
        ap.error("P6M invalido: %s" % ex)
    if not M.get("anims"):
        ap.error("el P6M no tiene bloque ANIM")
    if a.anim < 0 or a.anim >= len(M["anims"]):
        ap.error("--anim fuera de rango")
    mats = [m.get("name", "") for m in M.get("materials", [])]
    V = np.array([v[0] for v in M["vertices"]], float)
    N = np.array([v[1] for v in M["vertices"]], float)
    J = np.array([v[4] for v in M["vertices"]], int)
    Wt = np.array([v[5] for v in M["vertices"]], float)
    UV = np.array([v[2] for v in M["vertices"]], float)
    idx = np.asarray(M["indices"], int)
    secs = M["sections"]
    shirt_secs = [s for s in secs if mats[s["mat"]].startswith("uni_shirt")]
    if not shirt_secs:
        ap.error("el P6M no tiene secciones uni_shirts")
    shirt_ids = set()
    for s in shirt_secs:
        shirt_ids.update(idx[s["first_index"]:s["first_index"] + s["index_count"]].tolist())
    base, end = min(shirt_ids), max(shirt_ids) + 1
    n_shirt = end - base
    ms = F.fmdl_normales(a.shirt_fmdl)
    Psrc = np.concatenate([m[0] for m in ms if m[0] is not None and len(m[0]) >= 3])
    if len(Psrc) < n_shirt:
        ap.error("shirt-fmdl tiene %d vertices, el P6M espera %d" % (len(Psrc), n_shirt))
    Psrc = Psrc[:n_shirt]
    # clmesh + welding/pseudo-indices
    try:
        Pcl, Ncl, tris_g, room_cl = load_clmesh(a.clmesh)
    except (ValueError, OSError) as ex:
        ap.error(str(ex))
    used = np.unique(tris_g)
    srcmap = {}
    for vi in used:
        srcmap[int(vi)] = int(np.argmin(((Psrc - Pcl[vi]) ** 2).sum(1)))
    keys, wsrc, cl_to_w = {}, [], np.full(len(Pcl), -1, int)
    first_pos = {}
    room_vals = {}
    for vi in used:
        p = Pcl[vi]
        key = tuple(np.round(p.astype(np.float64), 6))
        if key not in keys:
            keys[key] = len(keys)
            wsrc.append(srcmap[int(vi)])
            first_pos[keys[key]] = p
            room_vals[keys[key]] = float(room_cl[vi]) if room_cl is not None else 0.0
        else:
            k = keys[key]
            if room_cl is not None:
                room_vals[k] = min(room_vals[k], float(room_cl[vi]))
        cl_to_w[int(vi)] = keys[key]
    nw = len(keys)
    tris = cl_to_w[tris_g]
    tris = tris[(tris[:, 0] != tris[:, 1]) & (tris[:, 1] != tris[:, 2]) &
                (tris[:, 0] != tris[:, 2])]
    wsrc = np.array(wsrc, int)
    Pclw = np.array([first_pos[k] for k in range(nw)])
    room_w = np.array([room_vals[k] for k in range(nw)])
    # pesos/posicion P6M de cada vertice soldado (por indice de fuente)
    gw = base + wsrc
    rest_p = V[gw].copy()
    rest_n = N[gw].copy()
    Jw, WTW = J[gw], Wt[gw]
    edges = set()
    for x, y, z in tris:
        for u, v in ((int(x), int(y)), (int(y), int(z)), (int(z), int(x))):
            if u > v:
                u, v = v, u
            edges.add((u, v))
    edges = np.array(sorted(edges), int)
    edges_l = [(int(u), int(v)) for u, v in edges]
    # anclajes: hombros/cuello y sisa en coordenadas fuente (m)
    ys, xs = Pclw[:, 1], Pclw[:, 0]
    anchor = ((ys > 1.35) | ((np.abs(xs) > 0.17) & (ys > 1.22))).astype(float)
    anchor_i = [float(x) for x in anchor]
    ini = load_ini(a.ini)
    def fget(k, d):
        try:
            return float(ini.get(k, d))
        except ValueError:
            return float(d)
    s0 = 419.515
    cloth_spring = fget("cloth_spring", 1.8)
    cloth_damp = fget("cloth_damp", 0.2)
    cloth_grav = fget("cloth_grav", 1.5)
    cloth_range = fget("cloth_range", 0.08)
    cloth_thick = fget("cloth_thick", 0.004)
    wind_mode = int(a.wind_mode if a.wind_mode is not None else fget("wind", 1))
    wind_speed = a.wind_speed if a.wind_speed is not None else fget("wind_speed", 3.0)
    wind_dir = a.wind_dir if a.wind_dir is not None else fget("wind_dir", 0.0)
    omega = math.pi * cloth_spring
    wind_vec = (np.array([math.cos(math.radians(wind_dir)), 0.0,
                          math.sin(math.radians(wind_dir))]) * wind_speed * s0)
    gravity = 9.81 * s0 * cloth_grav
    range_max = cloth_range * s0
    thick = cloth_thick * s0

    def skin_at(t):
        skin = eval_pose(M, a.anim, t)
        T = np.zeros((nw, 3))
        Nn = np.zeros((nw, 3))
        for k in range(4):
            w = WTW[:, k] / 128.0
            j = Jw[:, k]
            for bi in np.unique(j[w > 0]):
                sel = (j == bi) & (w > 0)
                S = skin[int(bi)]
                T[sel] += (rest_p[sel] @ S[:3, :3].T + S[:3, 3]) * w[sel, None]
                Nn[sel] += (rest_n[sel] @ S[:3, :3].T) * w[sel, None]
        ln = np.linalg.norm(Nn, axis=1, keepdims=True)
        ln[ln < 1e-9] = 1.0
        Nn /= ln
        return skin, T, Nn

    # estado: q desplazamiento relativo a la superficie conducida por el cuerpo
    skin, T, Nn = skin_at(0.0)
    q = np.zeros_like(T)
    vq = np.zeros_like(T)
    rest_len = np.linalg.norm(T[edges[:, 0]] - T[edges[:, 1]], axis=1)

    def step(t, dt=1.0 / 60.0):
        nonlocal q, vq
        skin, T, Nn = skin_at(t)
        acc = -(omega * omega) * q - (2.0 * cloth_damp * omega) * vq
        acc += np.array([0.0, -1.0, 0.0]) * (gravity * a.gravity_scale)
        if wind_mode > 0:
            wv = wind_vec.copy()
            if wind_mode == 2:
                g = 1.0 + 0.55 * math.sin(2 * math.pi * 0.9 * t) + \
                    0.35 * math.sin(2 * math.pi * 2.3 * t + 1.3)
                wv *= max(0.0, g)
            elif wind_mode == 3:
                ang = math.radians(90.0 * math.sin(2 * math.pi * 0.35 * t))
                c, s = math.cos(ang), math.sin(ang)
                wv = np.array([c * wind_vec[0] + s * wind_vec[2], 0.0,
                               -s * wind_vec[0] + c * wind_vec[2]])
                wv *= 1.0 + 0.4 * math.sin(2 * math.pi * 1.4 * t)
            dotn = (wv * Nn).sum(1)
            acc += Nn * (a.wind_drag * dotn)[:, None] - vq * 0.15
        acc[anchor > 0] = 0.0
        vq += acc * dt
        vq[anchor > 0] = 0.0
        q += vq * dt
        q[anchor > 0] = 0.0
        # colision normal: q.N >= 0 (la superficie objetivo ya esta a ROOM del cuerpo)
        qn = (q * Nn).sum(1)
        push = qn < 0.0
        if push.any():
            q[push] += Nn[push] * (-qn[push])[:, None]
        l = np.linalg.norm(q, axis=1)
        big = l > range_max
        if big.any():
            q[big] *= (range_max / l[big])[:, None]
        p = T + q
        for _ in range(max(1, a.iterations)):
            for ei, (i, j) in enumerate(edges_l):
                wi = 1.0 - anchor_i[i]
                wj = 1.0 - anchor_i[j]
                ss = wi + wj
                if ss <= 0.0:
                    continue
                dx = p[i, 0] - p[j, 0]
                dy = p[i, 1] - p[j, 1]
                dz = p[i, 2] - p[j, 2]
                L = math.sqrt(dx * dx + dy * dy + dz * dz)
                if L < 1e-9:
                    continue
                c = (L - rest_len[ei]) / L / ss
                p[i, 0] -= dx * c * wi
                p[i, 1] -= dy * c * wi
                p[i, 2] -= dz * c * wi
                p[j, 0] += dx * c * wj
                p[j, 1] += dy * c * wj
                p[j, 2] += dz * c * wj
        q = p - T
        q[anchor > 0] = 0.0
        qn = (q * Nn).sum(1)
        push = qn < 0.0
        if push.any():
            q[push] += Nn[push] * (-qn[push])[:, None]
        l = np.linalg.norm(q, axis=1)
        big = l > range_max
        if big.any():
            q[big] *= (range_max / l[big])[:, None]
        p = T + q
        return skin, T

    # vertices/fuente -> vertice soldado (para volcar la simulacion al P6M)
    src_to_weld = {}
    for vi in used:
        src_to_weld[int(srcmap[int(vi)])] = int(cl_to_w[vi])

    os.makedirs(a.out, exist_ok=True)
    anim = M["anims"][a.anim]
    fps = float(anim.get("fps", 30.0))
    nframes = int(round(float(anim["duration"]) * fps))
    if nframes <= 0:
        ap.error("animacion sin fotogramas")
    if a.max_frames > 0:
        nframes = min(nframes, a.max_frames)
    frames = []
    for fi in range(nframes):
        t = fi / fps
        p = T + q
        for _ in range(2):
            skin, T = step(t)
        p = T + q
        # render P6M estatico del fotograma
        PV = np.zeros_like(V)
        NV = np.zeros_like(N)
        for k in range(4):
            w = Wt[:, k] / 128.0
            j = J[:, k]
            for bi in np.unique(j[w > 0]):
                sel = (j == bi) & (w > 0)
                S = skin[int(bi)]
                PV[sel] += (V[sel] @ S[:3, :3].T + S[:3, 3]) * w[sel, None]
                NV[sel] += (N[sel] @ S[:3, :3].T) * w[sel, None]
        for si in range(n_shirt):
            k = src_to_weld.get(si)
            if k is not None:
                PV[base + si] = p[k]
        vn = np.zeros_like(PV)
        for s in shirt_secs:
            ids = idx[s["first_index"]:s["first_index"] + s["index_count"]].reshape(-1, 3)
            fn = np.cross(PV[ids[:, 1]] - PV[ids[:, 0]], PV[ids[:, 2]] - PV[ids[:, 0]])
            np.add.at(vn, ids[:, 0], fn)
            np.add.at(vn, ids[:, 1], fn)
            np.add.at(vn, ids[:, 2], fn)
        if float((vn[base:end] * NV[base:end]).sum()) < 0:
            vn[base:end] *= -1.0
        for gi in range(base, end):
            l = float(np.linalg.norm(vn[gi]))
            if l > 1e-9:
                NV[gi] = vn[gi] / l
        ln = np.linalg.norm(NV, axis=1, keepdims=True)
        ln[ln < 1e-9] = 1.0
        NV /= ln
        M2 = dict(M)
        M2["vertices"] = [((float(PV[i, 0]), float(PV[i, 1]), float(PV[i, 2])),
                           (float(NV[i, 0]), float(NV[i, 1]), float(NV[i, 2])),
                           tuple(M["vertices"][i][2]), tuple(M["vertices"][i][3]),
                           tuple(M["vertices"][i][4]), tuple(M["vertices"][i][5]))
                          for i in range(len(V))]
        M2["bones"] = []
        M2["anims"] = []
        fpath = os.path.join(a.out, "frame_%03d.p6m" % fi)
        png = os.path.join(a.out, "frame_%03d.png" % fi)
        P6M.write_p6m(fpath, M2)
        subprocess.run([a.p6m, "render", fpath, png, "--mode", "solid",
                        "--view", a.view, "--size", a.size, "--dist", "1.1"],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if not os.path.exists(png):
            ap.error("fallo p6m render en %s" % png)
        frames.append(Image.open(png).convert("RGB").copy())
        if not a.keep_p6m:
            os.remove(fpath)
        if fi == nframes - 1 or fi == 0:
            qmax = float(np.linalg.norm(q, axis=1).max())
            print("  frame %d/%d  q_max=%.2f u" % (fi + 1, nframes, qmax))
    # montaje y GIF
    sel = sorted(set([min(nframes - 1, int(round(i * (nframes - 1) / 5.0)))
                      for i in range(6)]))
    ims = [frames[i] for i in sel]
    w, h = ims[0].size
    mont = Image.new("RGB", (w * len(ims), h))
    for i, im in enumerate(ims):
        mont.paste(im, (i * w, 0))
    mont_path = os.path.join(a.out, "montage.png")
    mont.save(mont_path)
    gif_path = os.path.join(a.out, "preview.gif")
    frames[0].save(gif_path, save_all=True, append_images=frames[1:],
                   duration=int(round(1000.0 / fps)), loop=0)
    print("%s: %d frames @ %.0f fps, %d vertices sim, %d aristas, %d anclados" %
          (a.out, nframes, fps, nw, len(edges), int(anchor.sum())))
    print("  montaje: %s  gif: %s" % (mont_path, gif_path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
