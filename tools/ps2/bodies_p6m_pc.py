#!/usr/bin/env python3
"""Convierte los cuerpos de PES 6 PC (0_text.afs, entradas 996..1144) a P6M nativo.

Uso:
  bodies_p6m_pc.py AFS_PC SALIDA_DIR --template BODY.p6m
                   [--first 996] [--last 1144] [--entry N ...]
                   [--verbose] [--keep-going]

Cada entrada PC es un pack de 5 modelos "20 05 04 20" (LOD 0..4); se toma el
LOD 0 (parte 0). El modelo PC trae 19 huesos (mismos padres que los t1_00..t1_18
del P6M PS2), 19..42 partes de vertices (stride 36 o 40), comandos de dibujo con
triangulos en tira/lista y una puerta de visibilidad por dibujo. La conversion:
  - posicion: (x, y, z_pc) -> (x, y, -z_pc) (mismo espacio de reposo que el PS2)
  - normal:   vector float PC normalizado y pasado a (-nx, -ny, +nz) / |n|;
              si la normal cruda es cero se calcula de los triangulos incidentes
              (suma de areas, normalizada), sin rellenos fijos
  - UV:       (u, v) tal cual
  - primitiva: tira/lista PC -> triangulos P6M con winding P6M (invertido);
              los triangulos de area exactamente nula se descartan
  - material_id PC (0x65, 0x68, ...) -> nodo P6M
  - puerta PC (0..54) -> categoria PS2/PSP (tabla GATE_TO_CAT, medida contra
    los 149 cuerpos PS2; la numeracion PC y PS2 no coincide)
  - huesos: se copian los 19 t1_00..t1_18 del P6M de plantilla (el esqueleto es
    el mismo en todos los cuerpos PS2/PC; se valida que los padres PC coincidan)
  - paleta de huesos PC (comando 0x03): el flujo de comandos trae una paleta de
    19 bytes (permutacion de 0..18) que remapea los indices de hueso de los
    vertices PC a los registros de la tabla de huesos PC. Sin aplicarla las
    manos (p. ej. indice PC 13/5) quedaban ligadas a huesos de pierna/pie.
  - registros de hueso PC -> t1 de la plantilla: se decodifica cada registro PC
    (Euler Rz*Ry*Rx + posicion) a su matriz de reposo, se pasa a coordenadas
    P6M (x, y, -z) y se empareja por posicion con los huesos de la plantilla
    (desempatando por jerarquia padre/hijo). El orden PC tiene los lados
    izquierdo/derecho invertidos respecto a la plantilla P6M (p. ej. registro
    PC 18 = mano derecha -> t1_17; registro 17 = izquierda -> t1_18), por lo
    que el remapeo final no es identidad.

El runtime del port carga estos P6M desde <raiz>/assets/bodies con su rig vivo
y la misma logica de visibilidad que los cuerpos PS2.

Opciones:
  --template P6M   P6M de cuerpo (PS2 o PC) del que copiar SKEL t1_00..t1_18
  --first N        primera entrada (por defecto 996)
  --last N         ultima entrada inclusive (por defecto 1144)
  --entry N        entrada concreta; repetible; ignora --first/--last
  --verbose        muestra el reparto de secciones de cada cuerpo
  --keep-going     continua con las demas entradas si una falla (sale 1 al final)
"""
import argparse
import os
import struct
import sys
import zlib
import math

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import pes6_afs  # noqa: E402

sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

MODEL_MAGIC = 0x20040520
FIRST_DEFAULT = 996
LAST_DEFAULT = 1144
BONES_T1 = 19
BODY_T1 = ["t1_%02d" % i for i in range(BONES_T1)]

# Puerta de dibujo PC (1..54; 0 = base) -> categoria PS2/PSP.
# Medida emparejando los grupos de los 149 cuerpos PC con sus secciones PS2
# (mismo nodo, triangulos y caja; UV/vertices para desambiguar gemelos).
GATE_TO_CAT = {
    0: 0, 2: 1, 3: 42, 4: 31, 5: 33, 6: 5, 7: 6, 8: 7, 9: 9, 10: 8,
    11: 10, 12: 11, 13: 12, 14: 13, 15: 14, 16: 15, 17: 16, 18: 17,
    19: 18, 20: 19, 21: 20, 22: 21, 23: 22, 24: 23, 25: 24, 26: 25,
    27: 26, 28: 28, 29: 27, 30: 29, 31: 30, 32: 3, 33: 32, 34: 4,
    35: 35, 36: 34, 37: 37, 38: 36, 39: 38, 40: 39, 41: 40, 42: 41,
    43: 2, 44: 44, 45: 43, 46: 46, 47: 45, 48: 47, 49: 48, 50: 49,
    51: 50, 52: 51, 53: 52, 54: 53,
}


class PcModelError(ValueError):
    pass


def _u16(d, o):
    return struct.unpack_from("<H", d, o)[0]


def _u32(d, o):
    return struct.unpack_from("<I", d, o)[0]


def _need(d, off, size, what):
    if off < 0 or size < 0 or off > len(d) - size:
        raise PcModelError("%s fuera del modelo (0x%X+0x%X)" % (what, off, size))


def unwrap_pc_entry(raw):
    wraps = (b"\x00\x06\x01\x00", b"\x00\x0e\x01\x00", b"\x00\x04\x01\x00",
             b"\x00\x01\x01\x00", b"\x00\x00\x01\x00")
    if len(raw) < 0x20 or raw[:4] not in wraps:
        raise PcModelError("entrada PC sin envoltura zlib conocida")
    comp, orig = struct.unpack_from("<II", raw, 4)
    if comp == 0 or orig < 16 or 0x20 + comp > len(raw):
        raise PcModelError("cabecera zlib PC invalida")
    out = zlib.decompress(raw[0x20:0x20 + comp])
    if len(out) != orig:
        raise PcModelError("zlib PC devolvio %d bytes, esperaba %d" % (len(out), orig))
    return out


def pack_parts(d):
    if len(d) < 8:
        raise PcModelError("pack PC corto")
    n, eight = struct.unpack_from("<II", d, 0)
    if eight != 8 or n < 1 or n > 64:
        raise PcModelError("pack PC invalido (n=%d, cabecera=%d)" % (n, eight))
    offs = list(struct.unpack_from("<%dI" % n, d, 8))
    _need(d, 0, 8 + 4 * n, "tabla del pack PC")
    if any(offs[i] >= offs[i + 1] for i in range(n - 1)) or offs[0] < 8 + 4 * n or offs[-1] >= len(d):
        raise PcModelError("offsets del pack PC invalidos")
    ends = offs[1:] + [len(d)]
    return [d[o:e] for o, e in zip(offs, ends)]


def parse_bones_t1(m):
    """Comprueba la seccion de huesos PC: 19 huesos y devuelve sus padres."""
    bone_off = _u32(m, 4)
    _need(m, bone_off, 2, "seccion de huesos PC")
    n = _u16(m, bone_off)
    if n != BONES_T1:
        raise PcModelError("el cuerpo PC tiene %d huesos, esperaba %d" % (n, BONES_T1))
    entry = bone_off + 4
    parent = entry + 24 * n
    _need(m, parent, 2 * n, "padres de huesos PC")
    out = []
    for i in range(n):
        p = struct.unpack_from("<h", m, parent + 2 * i)[0]
        out.append(0xFFFFFFFF if p < 0 else p)
    return out


def parse_bone_records(m):
    """Lee los 19 registros PC: (euler3, pos3) por hueso (24 B cada uno)."""
    bone_off = _u32(m, 4)
    _need(m, bone_off, 4 + 24 * BONES_T1, "registros de huesos PC")
    n = _u16(m, bone_off)
    if n != BONES_T1:
        raise PcModelError("el cuerpo PC tiene %d huesos, esperaba %d" % (n, BONES_T1))
    out = []
    for i in range(BONES_T1):
        vals = struct.unpack_from("<6f", m, bone_off + 4 + 24 * i)
        if not all(math.isfinite(x) for x in vals):
            raise PcModelError("hueso PC %d con valor no finito" % i)
        out.append(dict(euler=vals[:3], pos=vals[3:]))
    return out


def _pc_rest_pos(rec):
    """Posicion global de reposo del registro PC en coordenadas P6M.

    El registro PC guarda la inversa del bind (Euler Rz*Ry*Rx + traslacion);
    su reposo es -R^T*pos. El paso de coordenadas PC a P6M de la malla es
    (x,y,z)->(x,y,-z), que se aplica tambien aqui.
    """
    ex, ey, ez = rec["euler"]
    cx, sx = math.cos(ex), math.sin(ex)
    cy, sy = math.cos(ey), math.sin(ey)
    cz, sz = math.cos(ez), math.sin(ez)
    Rx = ((1.0, 0.0, 0.0), (0.0, cx, -sx), (0.0, sx, cx))
    Ry = ((cy, 0.0, sy), (0.0, 1.0, 0.0), (-sy, 0.0, cy))
    Rz = ((cz, -sz, 0.0), (sz, cz, 0.0), (0.0, 0.0, 1.0))
    def mm(a, b):
        return tuple(tuple(sum(a[r][k] * b[k][c] for k in range(3)) for c in range(3))
                     for r in range(3))
    R = mm(mm(Rz, Ry), Rx)
    px, py, pz = rec["pos"]
    rest = [-sum(R[k][r] * (px, py, pz)[k] for k in range(3)) for r in range(3)]
    return (rest[0], rest[1], -rest[2])


def map_pc_records_to_t1(pc_records, pc_parents, template_bones):
    """Asigna cada registro de hueso PC (0..18) a su indice t1 de la plantilla.

    Se compara la posicion de reposo PC convertida a coordenadas P6M con la
    posicion de reposo de los huesos t1 de la plantilla (inversa de inv_bind).
    Si dos huesos comparten pivote (0/1 y 7/8), se resuelve por la jerarquia
    padre/hijo. Devuelve una permutacion rec->t1."""
    tpl_rest, tpl_parents = [], []
    for b in template_bones:
        ib = np.array(b["inv_bind"], dtype=np.float64).reshape(4, 4).T
        rest = np.linalg.inv(ib)
        tpl_rest.append(rest[:3, 3])
        pj = int(b["parent"])
        tpl_parents.append(-1 if pj < 0 or pj >= BONES_T1 else pj)
    tpl_pc = [(-1 if int(p) < 0 or int(p) >= BONES_T1 else int(p))
              for p in pc_parents]
    pc_rest = [_pc_rest_pos(r) for r in pc_records]

    def solve(cand):
        order = sorted(range(BONES_T1), key=lambda i: (len(cand[i]), i))
        mapping = [-1] * BONES_T1

        def valid():
            for a in range(BONES_T1):
                j = mapping[a]
                if j < 0:
                    continue
                p = tpl_pc[a]
                if p < 0:
                    if tpl_parents[j] != -1:
                        return False
                elif mapping[p] >= 0 and tpl_parents[j] != mapping[p]:
                    return False
            return True

        def dfs(k):
            if k == BONES_T1:
                return True
            i = order[k]
            for j in cand[i]:
                if j in mapping:
                    continue
                mapping[i] = j
                if valid() and dfs(k + 1):
                    return True
                mapping[i] = -1
            return False

        if not dfs(0) or sorted(mapping) != list(range(BONES_T1)):
            return None
        return mapping

    # 1) Emparejamiento exacto por posicion de reposo (cuerpos normales).
    cand = []
    for i, rp in enumerate(pc_rest):
        rp = np.array(rp)
        ds = [float(np.linalg.norm(rp - rt)) for rt in tpl_rest]
        cand.append([j for j, d in enumerate(ds) if d < 0.05])
    if all(cand):
        mapping = solve(cand)
        if mapping is not None:
            return mapping
    # 2) Cuerpos especiales (1116-1118) con el resto escalado/desplazado: se
    #    empareja por lateralidad (signo de x: + / - / eje) y jerarquia
    #    padre/hijo. La estructura de arbol del esqueleto PC es la misma que la
    #    de la plantilla y fija un unico mapeo (el mismo que en los normales).
    cand = []
    for i, rp in enumerate(pc_rest):
        x = rp[0]
        sgn = 1 if x > 1.0 else (-1 if x < -1.0 else 0)
        js = []
        for j, r in enumerate(tpl_rest):
            tx = r[0]
            tsgn = 1 if tx > 1.0 else (-1 if tx < -1.0 else 0)
            if sgn == tsgn:
                js.append(j)
        if not js:
            raise PcModelError("hueso PC %d sin equivalente lateral en la plantilla "
                               "(resto %s)" % (i, np.round(rp, 2).tolist()))
        cand.append(js)
    mapping = solve(cand)
    if mapping is None:
        raise PcModelError("no se pudo emparejar los huesos PC con la plantilla")
    return mapping


def template_t1_bones(path):
    """Lee los 19 huesos t1_00..t1_18 de un P6M de cuerpo y valida su jerarquia."""
    try:
        raw = open(path, "rb").read()
    except OSError as ex:
        raise PcModelError("no puedo leer la plantilla P6M %s: %s" % (path, ex))
    try:
        M = P6M.read_p6m(raw)
    except Exception as ex:
        raise PcModelError("plantilla P6M invalida %s: %s" % (path, ex))
    by_name = {b.get("name"): i for i, b in enumerate(M["bones"])}
    missing = [nm for nm in BODY_T1 if nm not in by_name]
    if missing:
        raise PcModelError("la plantilla %s no tiene %s" % (path, ",".join(missing[:3])))
    # Orden canonico t1_00..t1_18; sus padres deben caer tambien en 0..18.
    out = []
    for nm in BODY_T1:
        b = dict(M["bones"][by_name[nm]])
        if b["parent"] != 0xFFFFFFFF and not (0 <= b["parent"] < BONES_T1):
            raise PcModelError("hueso %s de la plantilla con padre %d" % (nm, b["parent"]))
        out.append(b)
    return out


def normalize_weights(pairs):
    """[(bone, w)] -> 4 pares (bone u8, peso u8) con suma 128; pesos PC 0..255."""
    acc = {}
    for bone, w in pairs:
        if w <= 0:
            continue
        if bone < 0 or bone >= BONES_T1:
            raise PcModelError("indice de hueso PC fuera de rango: %d" % bone)
        acc[bone] = acc.get(bone, 0) + int(w)
    if not acc:
        return [0, 0, 0, 0], [128, 0, 0, 0]
    items = list(acc.items())[:4]
    tot = sum(w for _, w in items)
    ws = [max(0, int(round(w * 128.0 / tot))) for _, w in items]
    diff = 128 - sum(ws)
    if diff:
        k = max(range(len(ws)), key=lambda i: ws[i])
        ws[k] += diff
    js = [b for b, _ in items] + [0] * (4 - len(items))
    ws += [0] * (4 - len(items))
    return js[:4], ws[:4]


def parse_pc_body(block):
    """Parsea la parte LOD 0 de un cuerpo PC. Devuelve huesos/partes/draws."""
    _need(block, 0, 0x48, "cabecera del modelo PC")
    hdr = struct.unpack_from("<18I", block, 0)
    magic = hdr[0]
    if magic != MODEL_MAGIC:
        raise PcModelError("magic PC inesperado 0x%08X" % magic)
    (_, bone_off, material_off, matid_off, vertex_off, index_off,
     command_off, shape_off, bounds_off, vis_meta) = hdr[:10]
    for nm, off in (("huesos", bone_off), ("materiales", material_off),
                    ("ids de material", matid_off), ("vertices", vertex_off),
                    ("indices", index_off), ("comandos", command_off),
                    ("visibilidad", vis_meta)):
        _need(block, off, 1, nm)
    if bone_off <= command_off:
        raise PcModelError("seccion de huesos PC antes del flujo de comandos")
    highest_gate = _u16(block, vis_meta)

    parents = parse_bones_t1(block)

    # IDs de material (= nodos del cuerpo): 0x65, 0x68, 0x6a, ...
    matid_count = _u16(block, matid_off)
    _need(block, matid_off + 2, 2 * matid_count, "tabla de ids de material PC")
    material_ids = list(struct.unpack_from("<%dH" % matid_count, block, matid_off + 2))

    # Partes de vertices.
    _need(block, vertex_off, 2, "seccion de vertices PC")
    npart = _u16(block, vertex_off)
    _need(block, vertex_off + 4, 4 * npart, "tabla de partes PC")
    poffs = list(struct.unpack_from("<%dI" % npart, block, vertex_off + 4))
    if any(poffs[i] >= poffs[i + 1] for i in range(npart - 1)):
        raise PcModelError("offsets de partes PC no crecientes")
    parts = []
    zero_verts = set()
    for i, rel in enumerate(poffs):
        off = vertex_off + rel
        end = (vertex_off + poffs[i + 1]) if i + 1 < npart else index_off
        _need(block, off, 8, "parte PC %d" % i)
        vc = _u16(block, off)
        stride = block[off + 2]
        usage = block[off + 3]
        shape_key = _u32(block, off + 4)
        if stride not in (36, 40):
            raise PcModelError("parte PC %d con stride %d no soportado (solo 36/40)" % (i, stride))
        if end <= off or off + 8 + vc * stride > end:
            raise PcModelError("parte PC %d: vertices fuera de su seccion" % i)
        if shape_key and shape_key >= end - off:
            raise PcModelError("parte PC %d: shape key fuera de su seccion" % i)
        verts = []
        base = off + 8
        for k in range(vc):
            vo = base + k * stride
            x, y, z = struct.unpack_from("<3f", block, vo)
            if stride == 36:
                bone_ids = block[vo + 12:vo + 16]
                if len(set(bone_ids)) != 1:
                    raise PcModelError("parte PC %d vertice %d: stride 36 con huesos distintos %s"
                                       % (i, k, list(bone_ids)))
                pairs = [(bone_ids[0], 128)]
                noff = vo + 16
            else:
                raw_weights = block[vo + 12:vo + 16]
                bone_ids = block[vo + 16:vo + 20]
                pairs = list(zip(bone_ids, raw_weights))
                noff = vo + 20
            nx, ny, nz = struct.unpack_from("<3f", block, noff)
            u, v = struct.unpack_from("<2f", block, vo + stride - 8)
            js, ws = normalize_weights(pairs)
            if not all(math.isfinite(q) for q in (x, y, z, nx, ny, nz, u, v)):
                raise PcModelError("parte PC %d vertice %d: valor no finito" % (i, k))
            # P6M: posicion (x,y,-z); normal (-nx,-ny,nz)/8; UV (u,v).
            pos = (float(x), float(y), float(-z))
            ln = math.sqrt(nx * nx + ny * ny + nz * nz)
            if ln < 1e-9:
                # Sin normal cruda (p. ej. piezas de 1040/1096-1099 y cuerpos
                # 1116/1117/1118): se calcula de los triangulos incidentes.
                zero_verts.add((i, k))
                nrm = (0.0, 0.0, 0.0)
            else:
                # El PC guarda la normal como vector float (tipicamente x8); se
                # normaliza su direccion tras el cambio de ejes.
                nrm = (float(-nx / ln), float(-ny / ln), float(nz / ln))
            verts.append((pos, nrm, (float(u), float(v)), (255, 255, 255, 255), tuple(js), tuple(ws)))
        parts.append(verts)

    # Indices (buffer global u16).
    _need(block, index_off, 2, "seccion de indices PC")
    nidx = _u16(block, index_off)
    _need(block, index_off + 2, nidx * 2, "buffer de indices PC")
    indices = list(struct.unpack_from("<%dH" % nidx, block, index_off + 2))

    def emit_tri(out, part_idx, a, b, c):
        """Anade un triangulo PC no degenerado con winding P6M (invertido).
        Los triangulos de area exactamente nula (p. ej. las partes placeholder
        colapsadas de 1116/1117/1118, con normales crudas cero) se descartan:
        no tienen area ni normal definible."""
        pv = parts[part_idx]
        pa, pb, pc = pv[a][0], pv[b][0], pv[c][0]
        e1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2])
        e2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
        nx = e1[1] * e2[2] - e1[2] * e2[1]
        ny = e1[2] * e2[0] - e1[0] * e2[2]
        nz = e1[0] * e2[1] - e1[1] * e2[0]
        if nx == 0.0 and ny == 0.0 and nz == 0.0:
            return
        out.append((a, c, b))

    # Flujo de comandos de dibujo.
    draws = []
    cursor = 0
    off = command_off
    src_part = None
    pending_mat = None
    gate = 0
    palette = None
    while off < bone_off:
        _need(block, off, 1, "comando PC")
        op = block[off]
        if op == 0:
            off += 1
            break
        _need(block, off, 4, "comando PC 0x%02x" % op)
        if op in (1, 2, 4, 0x0A):
            if op in (1, 2, 4):   # 1: estado, 2: material, 4: parte
                pass
            val = _u16(block, off + 2)
            if op == 2:
                pending_mat = val
            elif op == 4:
                src_part = val
            elif op == 0x0A:
                gate = val
            off += 4
        elif op == 3:
            cnt = block[off + 2]
            if block[off + 1] != 0 or cnt != BONES_T1:
                raise PcModelError("comando PC 0x03: paleta de %d huesos con byte+1=%d (esperaba %d, 0)"
                                   % (cnt, block[off + 1], BONES_T1))
            entries = list(block[off + 3:off + 3 + cnt])
            if sorted(entries) != list(range(BONES_T1)):
                raise PcModelError("comando PC 0x03: paleta no es permutacion de 0..%d: %s"
                                   % (BONES_T1 - 1, entries))
            if palette is not None and palette != entries:
                raise PcModelError("comando PC 0x03: segunda paleta distinta")
            palette = entries
            off += 4 if cnt == 0 else ((cnt + 2) & ~3) + 4
        elif op == 5:
            off += 0x1C
        elif op == 6:
            off += 0x14
        elif op in (7, 8, 9):
            size = 0x0C if op == 7 else 8
            nprim = _u16(block, off + 2)
            _need(block, off, size, "comando de dibujo PC")
            cnt = nprim if op == 7 else nprim * 3 if op == 8 else nprim + 2
            if nprim < (3 if op == 7 else 1 if op == 8 else 2):
                raise PcModelError("comando PC 0x%X: conteo de primitivas %d" % (off, nprim))
            if cursor + cnt > len(indices):
                raise PcModelError("comando PC 0x%X consume indices fuera del buffer" % off)
            if src_part is None or src_part >= len(parts):
                raise PcModelError("dibujo PC sin parte valida (%s)" % src_part)
            if pending_mat is None or pending_mat >= len(material_ids):
                raise PcModelError("dibujo PC sin material valido (%s)" % pending_mat)
            if gate not in GATE_TO_CAT:
                raise PcModelError("dibujo PC con puerta %d sin mapeo a categoria" % gate)
            raw = indices[cursor:cursor + cnt]
            if any(ix >= len(parts[src_part]) for ix in raw):
                raise PcModelError("dibujo PC con indice de vertice fuera de su parte")
            cursor += cnt
            if op == 7:
                tris = []
                for i in range(len(raw) - 2):
                    a, b, c = raw[i], raw[i + 1], raw[i + 2]
                    if len({a, b, c}) != 3:
                        continue
                    tri = (b, a, c) if (i & 1) else (a, b, c)
                    # Winding P6M: invertido respecto al triangulo PC (misma
                    # convencion que las secciones PS2).
                    emit_tri(tris, src_part, tri[0], tri[1], tri[2])
            elif op == 8:
                tris = []
                for i in range(0, len(raw) - 2, 3):
                    a, b, c = raw[i], raw[i + 1], raw[i + 2]
                    if len({a, b, c}) == 3:
                        emit_tri(tris, src_part, a, b, c)
            else:
                root = raw[0]
                tris = []
                for i in range(1, len(raw) - 1):
                    a, b = raw[i], raw[i + 1]
                    if len({root, a, b}) == 3:
                        emit_tri(tris, src_part, root, a, b)
            if tris:
                draws.append(dict(part=src_part, node=material_ids[pending_mat],
                                  gate=gate, tris=tris))
            off += size
        elif op in (0x0B, 0x0C, 0x0D, 0x0F, 0x10, 0x11, 0x12):
            off += 4
        elif op == 0x0E:
            off += 8
        else:
            raise PcModelError("opcode PC desconocido 0x%02X en 0x%X" % (op, off))
    if off < bone_off and block[off - 1] != 0:
        raise PcModelError("flujo de comandos PC sin terminador 0")
    if cursor != len(indices):
        raise PcModelError("dibujos PC consumen %d indices de %d" % (cursor, len(indices)))
    if not draws:
        raise PcModelError("cuerpo PC sin dibujos")
    if palette is None:
        raise PcModelError("cuerpo PC sin paleta de huesos (comando 0x03)")
    # La paleta 0x03 remapea los indices de hueso crudos de los vertices PC al
    # orden t1_00..t1_18 de la tabla de huesos/plantilla.
    for pi, pv in enumerate(parts):
        mapped = []
        for pos, nrm, uv, rgba, js, ws in pv:
            js2 = tuple(palette[b] if w > 0 else 0 for b, w in zip(js, ws))
            mapped.append((pos, nrm, uv, rgba, js2, ws))
        parts[pi] = mapped
    return parents, parts, draws, zero_verts


def fill_zero_normals(parts, draws, zero_verts):
    """Calcula las normales crudas ausentes sumando las areas de los triangulos
    incidentes (cross de sus aristas), normaliza y aplica la convencion P6M
    (normal interior, opuesta al cross exterior de los triangulos ya invertidos).
    El calculo es exacto sobre la malla PC; no se rellena con un vector fijo."""
    if not zero_verts:
        return
    acc = {}
    for d in draws:
        pv = parts[d["part"]]
        for ia, ib, ic in d["tris"]:
            keys = ((d["part"], ia), (d["part"], ib), (d["part"], ic))
            if not any(k in zero_verts for k in keys):
                continue
            pa, pb, pc = pv[ia][0], pv[ib][0], pv[ic][0]
            e1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2])
            e2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
            nx = e1[1] * e2[2] - e1[2] * e2[1]
            ny = e1[2] * e2[0] - e1[0] * e2[2]
            nz = e1[0] * e2[1] - e1[1] * e2[0]
            for k in keys:
                if k not in zero_verts:
                    continue
                a = acc.setdefault(k, [0.0, 0.0, 0.0])
                a[0] += nx; a[1] += ny; a[2] += nz
    for part_i, lv in zero_verts:
        a = acc.get((part_i, lv))
        if a is None:
            continue
        ln = math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])
        if ln < 1e-12:
            raise PcModelError("parte PC %d vertice %d: no se puede calcular normal (triangulos degenerados)"
                               % (part_i, lv))
        v = parts[part_i][lv]
        # a es el cross exterior en espacio P6M; la normal P6M es su opuesta.
        nrm = (-a[0] / ln, -a[1] / ln, -a[2] / ln)
        parts[part_i][lv] = (v[0], nrm, v[2], v[3], v[4], v[5])


def convert_entry(f, ents, entry, outdir, template_bones, template_parents, verbose=False):
    off, size = ents[entry]
    if size <= 0:
        raise PcModelError("entrada %d vacia" % entry)
    f.seek(off)
    payload = unwrap_pc_entry(f.read(size))
    parts_pack = pack_parts(payload)
    block = parts_pack[0]  # LOD 0
    parents, parts, draws, zero_verts = parse_pc_body(block)
    if parents != template_parents:
        raise PcModelError("entrada %d: padres PC %s != plantilla %s"
                           % (entry, parents, template_parents))
    pc_records = parse_bone_records(block)
    rec_to_t1 = map_pc_records_to_t1(pc_records, parents, template_bones)
    # parse_pc_body ya aplico la paleta 0x03: los huesos activos son indices de
    # registro PC; se traducen al indice t1 de la plantilla (lados invertidos).
    for pi, pv in enumerate(parts):
        mapped = []
        for pos, nrm, uv, rgba, js, ws in pv:
            js2 = tuple(rec_to_t1[b] if w > 0 else 0 for b, w in zip(js, ws))
            mapped.append((pos, nrm, uv, rgba, js2, ws))
        parts[pi] = mapped
    if zero_verts:
        fill_zero_normals(parts, draws, zero_verts)

    vertices = []
    vmap = {}
    indices = []
    sections = []
    last_cat = None
    for d in draws:
        cat = GATE_TO_CAT[d["gate"]]
        first = len(indices)
        for tri in d["tris"]:
            for lv in tri:
                key = (d["part"], lv)
                vi = vmap.get(key)
                if vi is None:
                    vi = len(vertices)
                    vertices.append(parts[d["part"]][lv])
                    vmap[key] = vi
                indices.append(vi)
        if len(indices) == first:
            continue
        sections.append(P6M.section_default(node=d["node"], cat=cat, mat=0,
                                            first_index=first,
                                            index_count=len(indices) - first))
        last_cat = cat
    if not vertices or not indices:
        raise PcModelError("entrada %d: geometria PC vacia" % entry)
    m = dict(vertices=vertices, indices=indices, sections=sections,
             materials=[P6M.mat_default()], textures=[],
             bones=template_bones, profile=P6M.PROFILE_FULL,
             source="PES6 PC 0_text.afs entrada %d (LOD 0)" % entry)
    out = os.path.join(outdir, "body%04d.p6m" % entry)
    blob = P6M.write_p6m(out, m)
    chk = P6M.read_p6m(blob)
    if len(chk["vertices"]) != len(vertices) or len(chk["indices"]) != len(indices):
        raise PcModelError("entrada %d: relectura P6M inconsistente" % entry)
    if len(chk["bones"]) != BONES_T1:
        raise PcModelError("entrada %d: SKEL P6M con %d huesos" % (entry, len(chk["bones"])))
    if chk.get("profile") != P6M.PROFILE_FULL:
        raise PcModelError("entrada %d: perfil P6M no FULL" % entry)
    if verbose:
        print("  secciones: %d; nodos: %s" % (
            len(sections), ",".join("%02X" % n for n in sorted({s["node"] for s in sections}))))
    print("body%04d.p6m: %d v / %d tri / %d secciones / %d huesos / %d B" % (
        entry, len(vertices), len(indices) // 3, len(sections), len(chk["bones"]), len(blob)))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", help="0_text.afs de PES 6 PC")
    ap.add_argument("outdir", help="directorio de salida para bodyNNNN.p6m")
    ap.add_argument("--template", required=True,
                    help="P6M de cuerpo (PS2 o PC) del que copiar SKEL t1_00..t1_18")
    ap.add_argument("--first", type=int, default=FIRST_DEFAULT,
                    help="primera entrada (por defecto %d)" % FIRST_DEFAULT)
    ap.add_argument("--last", type=int, default=LAST_DEFAULT,
                    help="ultima entrada inclusive (por defecto %d)" % LAST_DEFAULT)
    ap.add_argument("--entry", type=int, action="append", default=None,
                    help="entrada concreta (repetible); ignora --first/--last")
    ap.add_argument("--verbose", action="store_true", help="salida detallada por cuerpo")
    ap.add_argument("--keep-going", action="store_true",
                    help="continua si una entrada falla (sale 1 al final)")
    a = ap.parse_args(argv)
    entries = a.entry if a.entry is not None else list(range(a.first, a.last + 1))
    if not entries:
        ap.error("lista de entradas vacia")
    try:
        bones = template_t1_bones(a.template)
        template_parents = [b["parent"] for b in bones]
        os.makedirs(a.outdir, exist_ok=True)
    except (PcModelError, OSError) as ex:
        ap.error(str(ex))
    failed = 0
    with open(a.afs, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        if fmt != "AFS":
            raise SystemExit("%s: no es un AFS de PC con cabecera AFS\\0" % a.afs)
        print("# %s: formato=%s entradas=%d; %d cuerpo(s) -> %s (plantilla %s)" % (
            a.afs, fmt, len(ents), len(entries), a.outdir, a.template))
        for e in entries:
            if e < 0 or e >= len(ents):
                msg = "entrada %d fuera de rango (0..%d)" % (e, len(ents) - 1)
                if a.keep_going:
                    print("ERROR: " + msg, file=sys.stderr); failed += 1; continue
                raise SystemExit(msg)
            try:
                convert_entry(f, ents, e, a.outdir, bones, template_parents, a.verbose)
            except Exception as ex:
                if not a.keep_going:
                    raise
                print("ERROR entrada %d: %s" % (e, ex), file=sys.stderr)
                failed += 1
    if failed:
        raise SystemExit("%d entrada(s) fallaron" % failed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
