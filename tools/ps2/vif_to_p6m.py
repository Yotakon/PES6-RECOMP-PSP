#!/usr/bin/env python3
"""Analiza un VIF de PS2 (bloque de modelo PES 6 o stream VIF1) y escribe modelos P6M.

ETAPA 1:
  - hex dump formateado (offset, 16 bytes/fila, ASCII)
  - parser de comandos VIF/DMA (STCYCL, OFFSET, BASE, ITOP, STMOD, MSCAL/MSCNT,
    UNPACK, STMASK, STROW/STCOL, MPG, ...)
  - resumen legible por trozo y por comando
ETAPA 2:
  - reconstruccion de la geometria por trozo: grupos, memoria VU1 con STCYCL,
    vertices (pos/normal/UV), tiras ADC con paridad global -> triangulos,
    degenerados omitidos, skinning de reposo con tabla 1/tabla 2
  - validaciones de indices/atributos/recuento de triangulos y bbox raw/mundo
  - exportacion opcional a OBJ con normales y UV (previa; requiere bloque PES)
ETAPA 3:
  - escritor P6M v1 (docs/P6M_FORMAT.md) mediante tools/p6m/p6m_lib.py: bloque
    GEOM con vertices de 48 B, indices u32, seccion node/cat/mat y META; valida
    indices, conteo, bbox/finitez y relectura antes de escribir
  - exportacion opcional a OBJ desde la misma reconstruccion (comprobacion visual)
  - por defecto escribe SKEL (tabla 1: 19 huesos + tabla 2: locales) y pesos por vertice
    (4 influencias, suma 128) ademas de la geometria en la pose de reposo del rig PS2;
    `--no-rig` hornea la pose de reposo en un P6M simple sin huesos/pesos (migracion).
    TODO: VERIFICAR ejes/escala/winding/normal/UV(V) al cargar en el GE y el mapeo del
    esqueleto PS2 al rig vivo del juego

Uso:
  vif_to_p6m.py hexdump ARCHIVO.vif [--out SALIDA.hex] [--start HEX] [--length N]
  vif_to_p6m.py analyze ARCHIVO.vif [--hexdump-out SALIDA.hex]
                          [--max-commands N] [--obj SALIDA.obj]
                          [--p6m SALIDA.p6m] [--cats 0,1,3]
                          (--obj-cats es alias de --cats)

Formato de salida P6M v1 (docs/P6M_FORMAT.md): contenedor "P6M " con bloques
GEOM/MATL/TEX/MORPH/SKEL/ANIM/META (aqui GEOM + MATL por defecto + META).
Ya no se escribe P6M1/P6MF; esos formatos solo se importan para migrar.

Notas de alcance:
  - El bloque de modelo PES 6 tiene cabecera de 0xB0 B por trozo y la cadena VIF
    empieza en +0xB0; se aceptan tambien .vif crudos (offset 0) para hexdump y
    resumen de comandos, pero el OBJ necesita la estructura de grupos/indices.
  - TODO: VERIFICAR nombres de codigos VIF raros (0x13/0x16), longitud exacta de
    DIRECT/DIRECTHL y el caso de stream DMA con cabeceras VIF1-DMA previas.
  - TODO: VERIFICAR en Etapa 2 la transformacion de ejes/escala/winding exacta y
    el uso de tabla 1/tabla 2 para el OBJ de previa (aqui se usa la formula de
    docs/48: mundo = sum w * (pos/16,1) * M; solo comprobacion visual).
"""
import argparse
import math
import os
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

VIF_NAMES = {
    0x01: "STCYCL", 0x02: "OFFSET", 0x03: "BASE", 0x04: "ITOP",
    0x05: "STMOD", 0x06: "MSKPATH3", 0x07: "MARK",
    0x10: "FLUSHE", 0x11: "FLUSH", 0x12: "FLUSHEND",
    0x13: "CMD13?", 0x14: "MSCAL", 0x15: "MSCALF", 0x16: "CMD16?",
    0x17: "MSCNT", 0x20: "STMASK", 0x30: "STROW", 0x31: "STCOL",
    0x4A: "MPG", 0x50: "DIRECT", 0x51: "DIRECTHL",
}


def le16(d, o=0):
    return struct.unpack_from("<H", d, o)[0]


def le32(d, o=0):
    return struct.unpack_from("<I", d, o)[0]


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def hexdump(data, base=0, start=0, length=None, title=None):
    """Hex dump clasico: offset hex, 16 bytes por fila, columna ASCII."""
    if length is None:
        length = len(data) - start
    end = min(len(data), start + length)
    out = []
    if title:
        out.append("# " + title)
    for off in range(start & ~15, end, 16):
        chunk = data[off:min(off + 16, len(data))]
        if off + 16 <= start and off < start:
            continue
        hx = " ".join(("%02x" % b) for b in chunk)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        out.append("%08x  %-47s  |%s|" % (base + off, hx, asc))
    return "\n".join(out)


class VifOp:
    __slots__ = ("offset", "word", "cmd", "name", "imm", "num", "vn", "bits", "n",
                 "addr", "usn", "cl", "wl", "data_off", "payload_size", "note")

    def __init__(self, offset, word, cmd, name, imm, num):
        self.offset = offset
        self.word = word
        self.cmd = cmd
        self.name = name
        self.imm = imm
        self.num = num
        self.vn = None
        self.bits = None
        self.n = None
        self.addr = None
        self.usn = None
        self.cl = 1
        self.wl = 1
        self.data_off = None
        self.payload_size = 0
        self.note = ""


def parse_vif_ops(data, start, end):
    """Etapa 1: recorre codigos VIF1. Devuelve (ops, comandos_desconocidos, errores).

    Los tamaños de payload siguen el lector validado del port (vif.c/pes6_ps2model.py):
      UNPACK >=0x60: n * tam_vn * bytes(vl), redondeado a 4 (V4-5 = 2 B/unidad)
      STMASK 0x20: 4 B de mascara despues del codigo (total 8 B)
      STROW/STCOL 0x30/0x31: 16 B de datos (total 20 B)
      MPG 0x4A: (num o 256) * 8 B de microcodigo
    TODO: VERIFICAR DIRECT/DIRECTHL (0x50/0x51): no aparecen en los cuerpos
    PES 6; no se inventa su longitud, se reportan como desconocidos.
    """
    ops, unknown, errors = [], [], []
    p = start
    cl = wl = 1
    while p + 4 <= end:
        off = p
        word = le32(data, p)
        p += 4
        cmd = (word >> 24) & 0x7F
        num = (word >> 16) & 0xFF
        imm = word & 0xFFFF
        if cmd == 0:
            # NOP: vif.c y el VIF de PS2 ignoran num/imm (en los cuerpos aparece
            # p. ej. 0x00000061); solo se reporta como NOP, no como desconocido.
            op = VifOp(off, word, 0, "NOP", imm, num)
            op.cl, op.wl = cl, wl
            if word:
                op.note = "word=0x%08x (NOP con bits bajos)" % word
            ops.append(op)
            continue
        if cmd == 0x01:
            cl, wl = imm & 0xFF, (imm >> 8) & 0xFF
            op = VifOp(off, word, cmd, "STCYCL", imm, num)
            op.cl, op.wl = cl, wl
            op.note = "CL=%d WL=%d" % (cl, wl)
            ops.append(op)
            continue
        if cmd >= 0x60:
            op = VifOp(off, word, cmd, "UNPACK", imm, num)
            op.vn = ((cmd >> 2) & 3) + 1
            op.bits = {0: 32, 1: 16, 2: 8, 3: 5}[cmd & 3]
            op.n = num or 256
            op.addr = imm & 0x3FF
            op.usn = (imm >> 14) & 1
            op.cl, op.wl = cl if cl > 0 else 1, wl if wl > 0 else 1
            unit = 2 if op.bits == 5 else op.vn * op.bits // 8
            op.payload_size = (unit * op.n + 3) & ~3
            op.data_off = p
            if p + op.payload_size > end:
                errors.append("UNPACK 0x%X se sale del final (0x%X > 0x%X)" % (off, p + op.payload_size, end))
                ops.append(op)
                break
            p += op.payload_size
            ops.append(op)
            continue
        if cmd in (0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x10, 0x11, 0x12,
                   0x13, 0x14, 0x15, 0x16, 0x17):
            op = VifOp(off, word, cmd, VIF_NAMES.get(cmd, "CMD%02X" % cmd), imm, num)
            op.cl, op.wl = cl, wl
            ops.append(op)
            continue
        if cmd == 0x20:                                    # STMASK
            op = VifOp(off, word, cmd, "STMASK", imm, num)
            op.payload_size = 4
            op.data_off = p
            if p + 4 > end:
                errors.append("STMASK 0x%X truncado" % off)
                ops.append(op)
                break
            op.note = "mask=0x%08x" % le32(data, p)
            p += 4
            ops.append(op)
            continue
        if cmd in (0x30, 0x31):                            # STROW / STCOL
            op = VifOp(off, word, cmd, VIF_NAMES[cmd], imm, num)
            op.payload_size = 16
            op.data_off = p
            if p + 16 > end:
                errors.append("%s 0x%X truncado" % (op.name, off))
                ops.append(op)
                break
            p += 16
            ops.append(op)
            continue
        if cmd == 0x4A:                                    # MPG
            op = VifOp(off, word, cmd, "MPG", imm, num)
            op.payload_size = (num or 256) * 8
            op.data_off = p
            if p + op.payload_size > end:
                errors.append("MPG 0x%X truncado" % off)
                ops.append(op)
                break
            p += op.payload_size
            ops.append(op)
            continue
        op = VifOp(off, word, cmd, VIF_NAMES.get(cmd, "UNKNOWN_%02X" % cmd), imm, num)
        op.note = "TODO: VERIFICAR longitud de payload"
        unknown.append((off, word, cmd))
        ops.append(op)
    return ops, unknown, errors


def unpack_values(data, op):
    """Valores crudos de un UNPACK (lista de filas de vn enteros sin signo)."""
    rows = []
    if op.bits == 5:
        return rows                                    # TODO: VERIFICAR V4-5 si aparece
    fmt = {32: "I", 16: "H", 8: "B"}[op.bits]
    size = struct.calcsize("<" + fmt)
    step = op.vn * size
    for i in range(op.n):
        base = op.data_off + i * step
        rows.append(struct.unpack_from("<" + fmt * op.vn, data, base))
    return rows


def apply_unpack_to_vu(data, op, vu, wc):
    """Escribe el UNPACK en memoria VU1 (1024 quadwords x 4 u16) con STCYCL."""
    if op.bits == 5:
        return 0
    rows = unpack_values(data, op)
    cl, wl = op.cl, op.wl
    wrote = 0
    for j, row in enumerate(rows):
        a = op.addr + ((j // wl) * cl + (j % wl) if cl >= wl else j)
        if a < 0 or a >= 1024:
            continue
        vals = list(row[:4])
        for k, v in enumerate(vals):
            if op.bits == 32:
                vu[a][k] = v & 0xFFFF
            elif op.bits == 16:
                vu[a][k] = v & 0xFFFF
            else:
                vu[a][k] = v & 0xFF
        if len(vals) > wc[a]:
            wc[a] = len(vals)
        wrote += len(vals)
    return wrote


def mat_mul(A, B):
    return [sum(A[r * 4 + k] * B[k * 4 + c] for k in range(4)) for r in range(4) for c in range(4)]


def mat_from_bytes(data, off):
    return list(struct.unpack_from("<16f", data, off))


def parse_rest_matrices(data):
    """Tabla 1 (+0x80) y tabla 2 compuesta (local * T1[padre]); ver docs/48.

    TODO: VERIFICAR en Etapa 2 si la escala /2048 de la traslacion local de
    tabla 2 y el layout de matrices es exactamente el de la doc P6M1 objetivo.
    """
    if len(data) < 0x80 + 19 * 64:
        return None
    t1 = [mat_from_bytes(data, 0x80 + 64 * i) for i in range(19)]
    cnt, poff, loff = struct.unpack_from("<III", data, 0x14)
    mats = [m[:] for m in t1]
    if 0 < cnt <= 64 and poff + 4 * cnt <= len(data) and loff + 64 * cnt <= len(data):
        for j in range(cnt):
            frame, parent = struct.unpack_from("<2h", data, poff + 4 * j)
            loc = mat_from_bytes(data, loff + 64 * j)
            for k in (12, 13, 14):
                loc[k] /= 2048.0
            mats.append(mat_mul(loc, t1[parent]) if 0 <= parent < 19 else [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1])
    else:
        mats.extend([[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1] for _ in range(64)])
    return mats


def xform_point(M, p):
    x, y, z = p
    return (x * M[0] + y * M[4] + z * M[8] + M[12],
            x * M[1] + y * M[5] + z * M[9] + M[13],
            x * M[2] + y * M[6] + z * M[10] + M[14])


# ---- esqueleto PS2 (tabla 1 + tabla 2) -> bloques SKEL/SKIN de P6M ----
# Matrices 4x4 column-major (mismo convenio que docs/P6M_FORMAT.md y p6m_view.c):
# x' = M[0]*x + M[4]*y + M[8]*z + M[12]. Las matrices de reposo del VIF ya usan
# esa disposicion numerica al aplicarse con xform_point().
def _cm_mul(A, B):
    return [sum(A[k * 4 + r] * B[c * 4 + k] for k in range(4))
            for c in range(4) for r in range(4)]


def _mat4_inv(M):
    a, b, c, e, f, g, h, i, j = (M[0], M[4], M[8], M[1], M[5], M[9],
                                  M[2], M[6], M[10])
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


def _decomp_trs(M):
    c0 = (M[0], M[1], M[2])
    c1 = (M[4], M[5], M[6])
    c2 = (M[8], M[9], M[10])
    sx = math.sqrt(sum(v * v for v in c0)) or 1.0
    sy = math.sqrt(sum(v * v for v in c1)) or 1.0
    sz = math.sqrt(sum(v * v for v in c2)) or 1.0
    r00, r10, r20 = c0[0] / sx, c0[1] / sx, c0[2] / sx
    r01, r11, r21 = c1[0] / sy, c1[1] / sy, c1[2] / sy
    r02, r12, r22 = c2[0] / sz, c2[1] / sz, c2[2] / sz
    tr = r00 + r11 + r22
    if tr > 0:
        S = math.sqrt(tr + 1.0) * 2
        qw, qx, qy, qz = 0.25 * S, (r21 - r12) / S, (r02 - r20) / S, (r10 - r01) / S
    elif r00 > r11 and r00 > r22:
        S = math.sqrt(1.0 + r00 - r11 - r22) * 2
        qw, qx, qy, qz = (r21 - r12) / S, 0.25 * S, (r01 + r10) / S, (r02 + r20) / S
    elif r11 > r22:
        S = math.sqrt(1.0 + r11 - r00 - r22) * 2
        qw, qx, qy, qz = (r02 - r20) / S, (r01 + r10) / S, 0.25 * S, (r12 + r21) / S
    else:
        S = math.sqrt(1.0 + r22 - r00 - r11) * 2
        qw, qx, qy, qz = (r10 - r01) / S, (r02 + r20) / S, (r12 + r21) / S, 0.25 * S
    l = math.sqrt(qx * qx + qy * qy + qz * qz + qw * qw)
    if l < 1e-12:
        qx, qy, qz, qw = 0.0, 0.0, 0.0, 1.0
    else:
        qx, qy, qz, qw = qx / l, qy / l, qz / l, qw / l
    return (M[12], M[13], M[14]), (qx, qy, qz, qw), (sx, sy, sz)


def _trs_mat(t, q, s):
    x, y, z, w = q
    l = math.sqrt(x * x + y * y + z * z + w * w)
    if l < 1e-12:
        x = y = z = 0.0
        w = 1.0
    else:
        x, y, z, w = x / l, y / l, z / l, w / l
    m = [0.0] * 16
    m[0] = (1 - 2 * y * y - 2 * z * z) * s[0]
    m[1] = (2 * x * y + 2 * z * w) * s[0]
    m[2] = (2 * x * z - 2 * y * w) * s[0]
    m[4] = (2 * x * y - 2 * z * w) * s[1]
    m[5] = (1 - 2 * x * x - 2 * z * z) * s[1]
    m[6] = (2 * y * z + 2 * x * w) * s[1]
    m[8] = (2 * x * z + 2 * y * w) * s[2]
    m[9] = (2 * y * z - 2 * x * w) * s[2]
    m[10] = (1 - 2 * x * x - 2 * y * y) * s[2]
    m[12], m[13], m[14], m[15] = t[0], t[1], t[2], 1.0
    return m


def build_ps2_skeleton(data):
    """Construye SKEL P6M a partir del rig de reposo del VIF PS2.

    Huesos 0..18 = tabla 1 (+0x80, padres en +0x10); 19+j = tabla 2 local j
    (+0x1C, padre de +0x18) compuesta sobre su padre. La geometria de
    reconstruct_mesh() ya esta en el mundo de reposo, asi que inv_bind =
    inversa de la matriz de reposo: en reposo skin = identidad. Devuelve
    (bones, max_err_fk); max_err mide que TRS locales reproducen las matrices
    de reposo del fichero."""
    if len(data) < 0x80 + 19 * 64:
        return [], 0.0
    t1_off, cnt1, p1off = le32(data, 0x08), le32(data, 0x0c), le32(data, 0x10)
    t2cnt, poff, loff = le32(data, 0x14), le32(data, 0x18), le32(data, 0x1c)
    if cnt1 != 19 or t2cnt > 64:
        return [], 0.0
    if (t1_off + 64 * cnt1 > len(data) or p1off + 2 * cnt1 > len(data) or
            (t2cnt and (poff + 4 * t2cnt > len(data) or loff + 64 * t2cnt > len(data)))):
        return [], 0.0
    par1 = [struct.unpack_from("<h", data, p1off + 2 * i)[0] for i in range(cnt1)]
    par2 = []
    for j in range(t2cnt):
        _frame, parent = struct.unpack_from("<2h", data, poff + 4 * j)
        par2.append(parent)
    parents = [p if 0 <= p < cnt1 else 0xFFFFFFFF for p in par1]
    parents += [p if 0 <= p < cnt1 else 0xFFFFFFFF for p in par2]
    rest = [list(struct.unpack_from("<16f", data, t1_off + 64 * i)) for i in range(cnt1)]
    for j in range(t2cnt):
        loc = list(struct.unpack_from("<16f", data, loff + 64 * j))
        for k in (12, 13, 14):
            loc[k] /= 2048.0
        p = par2[j]
        base = rest[p] if 0 <= p < cnt1 else [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
        rest.append(_cm_mul(base, loc))
    bones, glob = [], []
    maxerr = 0.0
    for i, W in enumerate(rest):
        p = parents[i]
        L = _cm_mul(_mat4_inv(rest[p]), W) if p != 0xFFFFFFFF else W[:]
        t, q, s = _decomp_trs(L)
        lm = _trs_mat(t, q, s)
        g = _cm_mul(glob[p], lm) if p != 0xFFFFFFFF else lm
        glob.append(g)
        maxerr = max(maxerr, max(abs(a - b) for a, b in zip(g, W)))
        bones.append(dict(parent=p, name=("t1_%02d" % i) if i < cnt1 else ("t2_%02d" % (i - cnt1)),
                          t=t, r=q, s=s, inv_bind=_mat4_inv(W)))
    return bones, maxerr


def norm_skin_weights(ws):
    """Hasta 4 influencias (bone, peso) -> lista (bone, u8 0..128) que suma 128."""
    merged = {}
    for b, w in ws:
        if w > 0:
            merged[int(b)] = merged.get(int(b), 0.0) + float(w)
    items = sorted(merged.items(), key=lambda kv: (-kv[1], kv[0]))[:4]
    tot = sum(w for _b, w in items)
    if tot <= 0:
        return [(0, 128)]
    out = [[b, int(round(w / tot * 128.0))] for b, w in items]
    diff = 128 - sum(q for _b, q in out)
    big = max(range(len(out)), key=lambda k: out[k][1])
    out[big][1] += diff
    if out[big][1] < 0:
        out[big][1] = 0
    return [(b, q) for b, q in out if q > 0]


def mat3_from_m4(M):
    return [M[0], M[1], M[2], M[4], M[5], M[6], M[8], M[9], M[10]]


def inv3_transpose(A):
    """Devuelve inv(A)^T para A 3x3 fila-mayor; identidad si es singular."""
    a, b, c, d, e, f, g, h, i = A
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    if abs(det) < 1e-15:
        return [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0]
    inv = [
        (e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det,
        (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
        (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det,
    ]
    return [inv[0], inv[3], inv[6], inv[1], inv[4], inv[7], inv[2], inv[5], inv[8]]


def vec_mat3_row(v, M):
    x, y, z = v
    return (x * M[0] + y * M[3] + z * M[6],
            x * M[1] + y * M[4] + z * M[7],
            x * M[2] + y * M[5] + z * M[8])


def parse_pes_block(data):
    """Detecta y parte un bloque PES 6 (`03 00 FF FF`) en trozos con cadena VIF."""
    chunks = []
    if len(data) < 0x80 or data[:4] != b"\x03\x00\xff\xff":
        return None
    first = le32(data, 0x24)
    if first < 0x80 or first >= len(data):
        return None
    nnodes, noff = struct.unpack_from("<II", data, 0x38)
    node_ids = []
    if nnodes <= 64 and noff + 4 * nnodes <= len(data):
        node_ids = [le32(data, noff + 4 * i) for i in range(nnodes)]
    c = first
    while c + 0xB0 < len(data):
        sz = le32(data, c)
        if sz == 0 or c + sz > len(data):
            break
        ops, unknown, errors = parse_vif_ops(data, c + 0xB0, c + sz)
        chunks.append({
            "offset": c, "size": sz,
            "node_idx": le32(data, c + 0x34),
            "node_id": node_ids[le32(data, c + 0x34)] if le32(data, c + 0x34) < len(node_ids) else -1,
            "cat": data[c + 0x43],
            "n1": le32(data, c + 0x1C), "n2": le32(data, c + 0x24),
            "ops": ops, "unknown": unknown, "errors": errors,
        })
        c += sz
    return {"node_ids": node_ids, "chunks": chunks}


def summarize_ops(all_ops, data, max_show):
    hist = Counter(op.name for op in all_ops)
    kinds = Counter()
    addrs = []
    payload = 0
    for op in all_ops:
        if op.name == "UNPACK":
            kinds[(op.vn, op.bits)] += 1
            addrs.append(op.addr)
            payload += op.payload_size
    print("Comandos VIF: %d" % len(all_ops))
    for name, n in sorted(hist.items()):
        print("  %-10s %d" % (name, n))
    if kinds:
        print("UNPACK por (VN, bits): " + ", ".join("V%d-%d:%d" % (k[0], k[1], v) for k, v in sorted(kinds.items())))
        print("UNPACK payload total: %d B; rango de direcciones VU1: 0x%X..0x%X" % (
            payload, min(addrs), max(addrs)))
    print("Primeros %d comandos:" % min(max_show, len(all_ops)))
    for op in all_ops[:max_show]:
        extra = ""
        if op.name == "UNPACK":
            extra = " V%d-%d n=%d addr=0x%X usn=%d cl=%d wl=%d bytes=%d" % (
                op.vn, op.bits, op.n, op.addr, op.usn, op.cl, op.wl, op.payload_size)
        elif op.name == "STCYCL":
            extra = " CL=%d WL=%d" % (op.cl, op.wl)
        elif op.imm or op.num:
            extra = " imm=0x%X num=%d" % (op.imm, op.num)
        if op.note and op.name != "STCYCL":
            extra += " (%s)" % op.note
        print("  %08x  %s%s" % (op.offset, op.name, extra))


def reconstruct_mesh(data, model, cat_filter=None):
    """Etapas 2-3: reconstruye grupos, vertice (pos/normal/UV PS2 crudas), tiras ADC
    con winding de tira -> triangulos 0-based, degenerados omitidos y skinning de
    reposo. Devuelve dict con verts/normals/uvs/faces y stats validadas."""
    mats = parse_rest_matrices(data)
    if mats is None:
        print("AVISO: bloque sin matrices de reposo completas; posiciones crudas (TODO: VERIFICAR)")
    verts_out = []
    normals_out = []
    uvs_out = []
    skins_out = []
    faces_out = []
    face_keys = []
    skin_default = norm_skin_weights([(0, 1.0)])
    global_base = 0
    bbox = [[float("inf")] * 3, [float("-inf")] * 3]
    bbox_raw = [[float("inf")] * 3, [float("-inf")] * 3]
    normal_zero = 0
    degenerate = 0
    uv_min = [float("inf"), float("inf")]
    uv_max = [float("-inf"), float("-inf")]
    nverts_raw = ntris_total = 0
    parity_runs = 0
    raw_tris = 0
    fallback_weights = 0
    raw_normal_zero = 0
    skipped = Counter()
    for ci, ch in enumerate(model["chunks"]):
        if cat_filter is not None and ch["cat"] not in cat_filter:
            continue
        ops = ch["ops"]
        first_ctl = None
        for op in ops:
            if (op.name == "UNPACK" and op.vn == 4 and op.bits == 16 and op.n == 2
                    and op.cl == 1 and op.wl == 1 and op.addr == 0):
                row = unpack_values(data, op)
                first_ctl = row
                break
        if first_ctl is None:
            skipped["sin_cabecera_grupo"] += 1
            continue
        # i0 = row[1][2] de la primera cabecera V4-16 en addr 0
        i0 = first_ctl[1][2] if 0 < first_ctl[1][2] < 0x400 else 0x40
        ctrl, info = [], []
        for op in ops:
            if op.name != "UNPACK" or op.addr >= i0:
                continue
            if op.vn == 4 and op.bits == 16 and op.n == 2 and op.cl == 1 and op.wl == 1:
                ctrl.append(unpack_values(data, op))
            elif op.vn == 2 and op.bits == 16 and op.n == 1 and op.cl == 1 and op.wl == 1:
                info.append(unpack_values(data, op))
        if not ctrl or len(info) != len(ctrl) - 1:
            skipped["grupos_inconsistentes"] += 1
            continue
        bone_base = ctrl[0][0][3]
        # memoria VU1 y indices
        vu = [[0, 0, 0, 0] for _ in range(1024)]
        wc = [0] * 1024
        idx_entries = []
        for op in ops:
            if op.name == "UNPACK":
                apply_unpack_to_vu(data, op, vu, wc)
        for op in ops:
            if op.name == "UNPACK" and op.addr >= i0 and op.vn == 4 and op.bits == 16 and op.cl == 1 and op.wl == 1 and op.usn:
                for row in unpack_values(data, op):
                    for x in row:
                        idx_entries.append((x & 0x7FFF, (x >> 15) & 1))
        if not idx_entries:
            skipped["sin_indices"] += 1
            continue
        groups = []
        n1 = ch["n1"]
        blist = []
        if 0x90 + 2 * (n1 + ch["n2"]) <= ch["size"]:
            blist = list(struct.unpack_from("<%dH" % (n1 + ch["n2"]), data, ch["offset"] + 0x90))
        for gctrl, ginfo in zip(ctrl[1:], info):
            row0, row1 = gctrl[0], gctrl[1]
            g = {
                "start": row0[2], "end": row0[3],
                "nverts": ginfo[0][0], "nweights": ginfo[0][1],
                "bones": [row1[k] for k in range(4) if row1[k]],
                "slots": [((row1[k] - bone_base) // 4 if row1[k] else -1) for k in range(4)],
            }
            groups.append(g)
        # direcciones unicas de vertices en orden de indice
        addr_order = []
        seen_addr = {}
        for a, _adc in idx_entries:
            if a not in seen_addr:
                seen_addr[a] = len(addr_order)
                addr_order.append(a)
        # resolver cada vertice: pos/normal/UV crudos y mundo de reposo (skin)
        local_attrs = []
        local_skins = []
        for a in addr_order:
            if a + 3 >= 1024:
                local_attrs.append(((0.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0)))
                local_skins.append(skin_default)
                continue
            g = next((g for g in groups if g["start"] <= a < g["end"]), None)
            raw_p = (s16(vu[a][0]), s16(vu[a][1]), s16(vu[a][2]))
            for k in range(3):
                if raw_p[k] < bbox_raw[0][k]:
                    bbox_raw[0][k] = raw_p[k]
                if raw_p[k] > bbox_raw[1][k]:
                    bbox_raw[1][k] = raw_p[k]
            pos = (raw_p[0] / 16.0, raw_p[1] / 16.0, raw_p[2] / 16.0)
            raw_n = (s16(vu[a + 1][0]) / 32767.0, s16(vu[a + 1][1]) / 32767.0,
                     s16(vu[a + 1][2]) / 32767.0)
            if (raw_n[0] * raw_n[0] + raw_n[1] * raw_n[1] + raw_n[2] * raw_n[2]) < 1e-12:
                raw_normal_zero += 1
            # UV PS2 crudas (4096 = 1.0, con wrap); el OBJ invierte V al escribir
            raw_uv = (s16(vu[a + 3][0]) / 4096.0, s16(vu[a + 3][1]) / 4096.0)
            for k in range(2):
                if raw_uv[k] < uv_min[k]:
                    uv_min[k] = raw_uv[k]
                if raw_uv[k] > uv_max[k]:
                    uv_max[k] = raw_uv[k]
            if g is None:
                local_attrs.append((pos, raw_n, raw_uv))
                local_skins.append(skin_default)
                skipped["vertice_fuera_grupo"] += 1
                continue
            nb = (g["nweights"] // 2 + 1) if g["nweights"] else 1
            ws = []
            for k in range(nb):
                slot = g["slots"][k] if k < 4 else -1
                if slot < 0 or slot >= len(blist):
                    continue
                b = blist[slot]
                if slot < n1:
                    if b >= 19:
                        continue
                    bone = b
                else:
                    if 19 + b >= len(mats):
                        continue
                    bone = 19 + b
                wt = 1.0 if nb == 1 else float(vu[a + 2][k])
                if wt > 0:
                    ws.append((bone, wt))
            if not ws:
                ws = [(0, 1.0)]
                fallback_weights += 1
            tot = sum(w for _b, w in ws)
            if mats:
                wpos = [0.0, 0.0, 0.0]
                Mblend = [0.0] * 16
                for bone, wt in ws:
                    f = wt / tot
                    q = xform_point(mats[bone], pos)
                    wpos[0] += q[0] * f
                    wpos[1] += q[1] * f
                    wpos[2] += q[2] * f
                    for mi in range(16):
                        Mblend[mi] += mats[bone][mi] * f
                invT = inv3_transpose(mat3_from_m4(Mblend))
                wn = vec_mat3_row(raw_n, invT)
                ln = (wn[0] * wn[0] + wn[1] * wn[1] + wn[2] * wn[2]) ** 0.5
                if ln > 1e-12:
                    wn = (wn[0] / ln, wn[1] / ln, wn[2] / ln)
                else:
                    wn = (0.0, 0.0, 1.0)
                    normal_zero += 1
                local_attrs.append((tuple(wpos), wn, raw_uv))
                local_skins.append(norm_skin_weights(ws))
            else:
                local_attrs.append((pos, raw_n, raw_uv))
                local_skins.append(skin_default)
        # tiras ADC: misma regla que triangle_runs / vif.c (paridad global)
        start_idx = 2
        run_tris = 0
        while start_idx < len(idx_entries):
            if idx_entries[start_idx][1]:
                start_idx += 1
                continue
            i0r = start_idx
            while start_idx < len(idx_entries) and not idx_entries[start_idx][1]:
                start_idx += 1
            seq = idx_entries[i0r - 2:start_idx]
            if i0r % 2:
                seq = [seq[0]] + seq
            parity_runs += 1
            raw_tris += max(0, len(seq) - 2)
            for k in range(2, len(seq)):
                ia, ib, ic = seq[k - 2][0], seq[k - 1][0], seq[k][0]
                # La tira alterna el orden de los triangulos impares; al pasar a
                # lista de triangulos se conserva el winding (como ps2face_a_p6m1).
                if k & 1:
                    ia, ib = ib, ia
                if ia == ib or ib == ic or ia == ic:
                    degenerate += 1
                    continue
                if ia not in seen_addr or ib not in seen_addr or ic not in seen_addr:
                    skipped["indice_sin_vertice"] += 1
                    continue
                faces_out.append((global_base + seen_addr[ia],
                                  global_base + seen_addr[ib],
                                  global_base + seen_addr[ic]))
                node = ch["node_id"] if ch["node_id"] >= 0 else ch["node_idx"]
                face_keys.append((int(node), int(ch["cat"])))
                run_tris += 1
        for vi, (p, nrm, uv) in enumerate(local_attrs):
            verts_out.append(p)
            normals_out.append(nrm)
            uvs_out.append(uv)
            skins_out.append(local_skins[vi])
            for k in range(3):
                if p[k] < bbox[0][k]:
                    bbox[0][k] = p[k]
                if p[k] > bbox[1][k]:
                    bbox[1][k] = p[k]
        global_base += len(local_attrs)
        nverts_raw += len(local_attrs)
        ntris_total += run_tris

    # Validaciones obligatorias de la Etapa 2
    nv = len(verts_out)
    for a, b, c in faces_out:
        assert 0 <= a < nv and 0 <= b < nv and 0 <= c < nv, "indice fuera de rango"
        assert a != b and b != c and a != c, "triangulo con indice repetido"
    assert nv == len(normals_out) == len(uvs_out) == len(skins_out), "atributos desalineados"
    structural = {k: v for k, v in skipped.items()
                  if k in ("sin_cabecera_grupo", "grupos_inconsistentes", "sin_indices",
                           "vertice_fuera_grupo", "indice_sin_vertice")}
    if structural:
        raise ValueError("estructura VIF inconsistente: " +
                         ", ".join("%s=%d" % kv for kv in sorted(structural.items())))
    missing = raw_tris - len(faces_out) - degenerate
    assert missing == 0, "recuento de triangulos no cuadra (faltan %d)" % missing
    stats = {"nv": nv, "nt": len(faces_out), "raw_tris": raw_tris,
             "bbox": bbox, "bbox_raw": bbox_raw, "uv_min": uv_min, "uv_max": uv_max,
             "degenerate": degenerate, "normal_zero": normal_zero,
             "raw_normal_zero": raw_normal_zero, "fallback_weights": fallback_weights,
             "parity_runs": parity_runs, "skipped": dict(skipped)}
    assert len(face_keys) == len(faces_out), "claves de seccion desalineadas"
    return {"verts": verts_out, "normals": normals_out, "uvs": uvs_out,
            "skins": skins_out, "faces": faces_out, "face_keys": face_keys, "stats": stats}


def print_mesh_stats(mesh):
    s = mesh["stats"]
    print("  vertices=%d triangulos=%d/%d (tiras ADC=%d, degenerados omitidos=%d, "
          "normales crudas cero=%d, normales tras skin cero=%d, pesos fallback=%d)" % (
              s["nv"], s["nt"], s["raw_tris"], s["parity_runs"], s["degenerate"],
              s["raw_normal_zero"], s["normal_zero"], s["fallback_weights"]))
    b = s["bbox"]
    print("  bbox mundo min=(%.3f, %.3f, %.3f) max=(%.3f, %.3f, %.3f)" % (
        b[0][0], b[0][1], b[0][2], b[1][0], b[1][1], b[1][2]))
    if s["bbox_raw"][0][0] != float("inf"):
        br = s["bbox_raw"]
        print("  bbox raw int16 min=(%.0f, %.0f, %.0f) max=(%.0f, %.0f, %.0f)" % (
            br[0][0], br[0][1], br[0][2], br[1][0], br[1][1], br[1][2]))
    if s["uv_min"][0] != float("inf"):
        print("  UV PS2 crudas u=%.4f..%.4f v=%.4f..%.4f (4096=1.0, wrap si sale de 0..1)" % (
            s["uv_min"][0], s["uv_max"][0], s["uv_min"][1], s["uv_max"][1]))
    if s["skipped"]:
        print("  avisos: " + ", ".join("%s=%d" % kv for kv in sorted(s["skipped"].items())))


def export_obj_from_chunks(data, model, outp, cat_filter=None):
    """Etapa 2: exporta OBJ de previa (pose de reposo; normales/UV; sin textura)."""
    mesh = reconstruct_mesh(data, model, cat_filter)
    verts, normals, uvs, faces = mesh["verts"], mesh["normals"], mesh["uvs"], mesh["faces"]
    os.makedirs(os.path.dirname(os.path.abspath(outp)), exist_ok=True)
    with open(outp, "w") as o:
        o.write("# VIF -> OBJ Etapa 2 (pose de reposo; normales/UV; sin textura)\n")
        for x, y, z in verts:
            o.write("v %.6f %.6f %.6f\n" % (x, y, z))
        for u, v in uvs:
            o.write("vt %.6f %.6f\n" % (u, 1.0 - v))
        for x, y, z in normals:
            o.write("vn %.6f %.6f %.6f\n" % (x, y, z))
        for a, b, c in faces:
            ia, ib, ic = a + 1, b + 1, c + 1
            o.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (
                ia, ia, ia, ib, ib, ib, ic, ic, ic))
    print("OBJ: %s" % outp)
    print_mesh_stats(mesh)
    print("  TODO: VERIFICAR ejes/escala/winding/UV(V) del P6M destino y perfil de conversion")
    return mesh["stats"]


def write_p6m_from_chunks(data, model, outp, cat_filter=None, use_rig=True):
    """Etapa 3: escribe un modelo P6M v1 y verifica el archivo con p6m_lib.

    Layout: contenedor P6M v1 (docs/P6M_FORMAT.md) con GEOM (vertices 48 B, indices
    u32 y seccion node/cat/mat), MATL por defecto (sin textura externa: el VIF de
    cuerpo no trae pixeles) y META con source. Con `use_rig` (defecto) anade SKEL
    (tabla 1 + tabla 2 del rig PS2) y los pesos por vertice (4 influencias, suma
    128); la geometria queda en la pose de reposo y inv_bind = inversa de la matriz
    de reposo, asi que en reposo skin=identidad. `--no-rig` omite huesos/pesos.
    El VIF no trae clips de animacion: no se inventa ANIM.
    """
    mesh = reconstruct_mesh(data, model, cat_filter)
    verts, normals, uvs, faces = mesh["verts"], mesh["normals"], mesh["uvs"], mesh["faces"]
    s = mesh["stats"]
    nv, nt = len(verts), len(faces)
    if nv == 0 or nt == 0:
        raise ValueError("P6M no escrito: malla vacia (nv=%d nt=%d; revisa --cats)" % (nv, nt))
    assert len(normals) == nv and len(uvs) == nv, "P6M: atributos desalineados"
    bones, max_fk_err = (build_ps2_skeleton(data) if use_rig else ([], 0.0))
    if use_rig and not bones:
        print("AVISO: VIF sin tabla 1/tabla 2 valida; se escribe P6M simple sin SKEL")
    if bones:
        assert max_fk_err < 1e-2, "SKEL: TRS local no reproduce el reposo (err %.3g)" % max_fk_err
    max_nlen_err = 0.0
    vertices = []
    used_infl = 0
    for i in range(nv):
        p, uv, n = verts[i], uvs[i], normals[i]
        assert all(math.isfinite(x) for x in p + uv + n), "P6M: valor no finito en vertice %d" % i
        ln = math.sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])
        max_nlen_err = max(max_nlen_err, abs(ln - 1.0))
        if bones:
            js, ws = [0, 0, 0, 0], [0, 0, 0, 0]
            for k, (b, q) in enumerate(mesh["skins"][i][:4]):
                assert 0 <= b < len(bones), "SKIN: hueso %d fuera (nbones=%d)" % (b, len(bones))
                js[k], ws[k] = int(b), int(q)
                used_infl = max(used_infl, k + 1)
            assert sum(ws) == 128, "SKIN: pesos no suman 128"
            vertices.append((p, n, uv, (255, 255, 255, 255), tuple(js), tuple(ws)))
        else:
            vertices.append((p, n, uv))
    assert max_nlen_err < 1e-3, "P6M: normal no unitaria (err %.3g)" % max_nlen_err
    indices = []
    sections = []
    groups = {}
    order = []
    fkeys = mesh.get("face_keys") or [(8, 0)] * len(faces)
    for f, key in zip(faces, fkeys):
        if key not in groups:
            groups[key] = []
            order.append(key)
        groups[key].append(f)
    for node, cat in order:
        first = len(indices)
        for a, b, c in groups[(node, cat)]:
            assert 0 <= a < nv and 0 <= b < nv and 0 <= c < nv, "P6M: indice fuera de rango"
            assert a != b and b != c and a != c, "P6M: indice repetido"
            indices.extend((a, b, c))
        sections.append(P6M.section_default(node=node, cat=cat, mat=0, first_index=first,
                                             index_count=len(indices) - first))
    full = bool(bones or len(sections) > 1)
    profile = P6M.PROFILE_FULL if full else P6M.PROFILE_SIMPLE
    m = dict(vertices=vertices, indices=indices, sections=sections,
             materials=[P6M.mat_default()], textures=[], bones=bones,
             profile=profile, source=os.path.basename(outp))
    os.makedirs(os.path.dirname(os.path.abspath(outp)), exist_ok=True)
    blob = P6M.write_p6m(outp, m)
    chk = P6M.read_p6m(blob)
    assert len(chk["vertices"]) == nv and len(chk["indices"]) == len(indices), "P6M: relectura inconsistente"
    assert len(chk["bones"]) == len(bones), "P6M: SKEL no se relee igual"
    assert len(blob) == len(open(outp, "rb").read()), "P6M: bytes escritos distintos"
    # bbox de la relectura contra la reconstruccion
    fmin = [float("inf")] * 3
    fmax = [float("-inf")] * 3
    for p, _n, _uv, _rgba, _j, _w in chk["vertices"]:
        for k in range(3):
            fmin[k] = min(fmin[k], p[k])
            fmax[k] = max(fmax[k], p[k])
    for k in range(3):
        assert abs(fmin[k] - s["bbox"][0][k]) < 1e-2, "P6M: bbox min[%d] no coincide" % k
        assert abs(fmax[k] - s["bbox"][1][k]) < 1e-2, "P6M: bbox max[%d] no coincide" % k
    print("P6M: %s (%d B, %d vertices, %d triangulos, %d secciones, perfil %s)" % (
        outp, len(blob), nv, nt, len(sections), "full" if full else "simple"))
    print("  indices=%d..%d max|len(nrm)-1|(f32)=%.2e" % (
        min(min(f) for f in faces), max(max(f) for f in faces), max_nlen_err))
    if bones:
        print("  SKEL: %d huesos (t1 19 + t2 %d), hasta %d influencias/vertice, "
              "inv_bind=inversa del reposo, error TRS FK=%.2e" % (
                  len(bones), len(bones) - 19, used_infl, max_fk_err))
    print_mesh_stats(mesh)
    print("  TODO: VERIFICAR ejes/escala/winding/normal/UV(V) del P6M al cargar en el GE")
    if bones:
        print("  TODO: VERIFICAR mapeo SKEL(t1/t2) al rig vivo del juego (0x089AFF10) y ANIM")
    else:
        print("  TODO: VERIFICAR SKEL/pesos/ANIM al mapear el rig PS2 al P6M (pose horneada)")
    return mesh["stats"]


def cmd_hexdump(a):
    data = open(a.file, "rb").read()
    start = int(a.start, 0) if a.start else 0
    length = int(a.length, 0) if a.length is not None else len(data) - start
    text = hexdump(data, base=0, start=start, length=length,
                   title="%s  (%d B) offset 0x%x..0x%x" % (a.file, len(data), start, min(len(data), start + length)))
    if a.out:
        os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
        open(a.out, "w").write(text + "\n")
        print("hex dump: %d B -> %s" % (len(data), a.out))
    else:
        print(text)


def cmd_analyze(a):
    data = open(a.file, "rb").read()
    if a.hexdump_out:
        os.makedirs(os.path.dirname(os.path.abspath(a.hexdump_out)), exist_ok=True)
        open(a.hexdump_out, "w").write(hexdump(data, title="%s (%d B)" % (a.file, len(data))) + "\n")
        print("hex dump guardado: %s" % a.hexdump_out)
    model = parse_pes_block(data)
    all_ops = []
    if model is None:
        print("Tipo: stream VIF crudo (sin cabecera de bloque PES 03 00 FF FF)")
        print("TODO: VERIFICAR capa DMA/VIF1 externa si el dump incluye cabeceras previas.")
        ops, unknown, errors = parse_vif_ops(data, 0, len(data))
        all_ops = ops
        if unknown:
            print("Comandos desconocidos: %d (p. ej. offset 0x%X)" % (len(unknown), unknown[0][0]))
        for e in errors[:5]:
            print("ERROR: " + e)
    else:
        print("Tipo: bloque de modelo PES 6 (03 00 FF FF), %d trozo(s), nodos=%s" % (
            len(model["chunks"]), ",".join("0x%X" % n for n in model["node_ids"])))
        total_u = total_e = 0
        for ci, ch in enumerate(model["chunks"]):
            print("  trozo %2d off=0x%05X size=0x%05X nodo=%d(0x%X) cat=%d cmp=%d n1=%d n2=%d" % (
                ci, ch["offset"], ch["size"], ch["node_idx"], ch["node_id"], ch["cat"],
                len(ch["ops"]), ch["n1"], ch["n2"]))
            all_ops.extend(ch["ops"])
            total_u += len(ch["unknown"])
            total_e += len(ch["errors"])
        if total_u:
            print("Comandos VIF desconocidos: %d (TODO: VERIFICAR payload)" % total_u)
        if total_e:
            print("Errores de parseo VIF: %d" % total_e)
            for ci, ch in enumerate(model["chunks"]):
                for e in ch["errors"][:2]:
                    print("  trozo %d: %s" % (ci, e))
    summarize_ops(all_ops, data, a.max_commands)
    cats = None
    if a.cats:
        cats = {int(x, 0) for x in a.cats.split(",") if x.strip()}
    if a.obj:
        if model is None:
            print("OBJ no exportado: hace falta un bloque de modelo PES 6 con grupos/indices (Etapa 2)")
        else:
            export_obj_from_chunks(data, model, a.obj, cats)
    if a.p6m:
        if model is None:
            raise SystemExit("P6M no escrito: hace falta un bloque de modelo PES 6 "
                             "con grupos/indices (Etapa 3)")
        write_p6m_from_chunks(data, model, a.p6m, cats, use_rig=not a.no_rig)
    # TODO: VERIFICAR contra el GE el perfil de ejes/escala/winding/normal/UV(V)
    # antes de dar por buena una malla P6M de cuerpo VIF.


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("hexdump", help="genera hex dump formateado")
    p.add_argument("file")
    p.add_argument("--out", help="archivo de salida .hex (si falta, imprime)")
    p.add_argument("--start", help="offset inicial (hex o decimal)")
    p.add_argument("--length", help="bytes a volcar")
    p.set_defaults(fn=cmd_hexdump)
    p = sub.add_parser("analyze", help="parser VIF + resumen (+ hex dump, OBJ y P6M opcionales)")
    p.add_argument("file")
    p.add_argument("--hexdump-out", help="guarda hex dump completo en este archivo")
    p.add_argument("--max-commands", type=int, default=30, help="comandos a mostrar (30)")
    p.add_argument("--obj", help="exporta OBJ de previa si es bloque de modelo PES")
    p.add_argument("--p6m", metavar="SALIDA.p6m",
                   help="escribe modelo P6M v1 (Etapa 3) si es bloque de modelo PES")
    p.add_argument("--cats", "--obj-cats", dest="cats",
                   help="filtra --obj/--p6m por categorias VIF, p. ej. 0,1,3,49")
    p.add_argument("--no-rig", action="store_true",
                   help="P6M simple con la pose de reposo horneada (sin SKEL/pesos)")
    p.set_defaults(fn=cmd_analyze)
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
