#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, kitserver11/tools/pes6_port/pes6_ps2model.py (GPL-3). Copia para el port nativo de PES 6
# (repo Yotakon/PES6-RECOMP-PSP, rama uv-ps2-nodos). No se modifica el original.
"""Modelos de cuerpo de PES 6 PS2: lectura de los paquetes VIF de cada trozo y exportacion a OBJ.

Los modelos de PS2 (0_text.afs, entradas 995-1187) usan el mismo contenedor que los de la PSP (ver pes6_models.py):
5 bloques "03 00 FF FF", cabecera de 0x80 bytes, 19 matrices desde 0x80, lista de ids de nodo en +0x3C (cuenta en +0x38) y
trozos desde +0x24. Lo que cambia es el contenido de cada trozo: en vez de una lista de comandos de la GPU de la PSP lleva
una cadena de paquetes VIF1 (cabecera de 0xB0 bytes y paquetes desde +0xB0).

Disposicion de un trozo (comprobada en los trozos de botin de la entrada 1029; ver docs/formato-pes6-psp.md):
  - Por cada grupo de vertices, unos UNPACK V4-16 con (0, 0, inicio, fin) dan el intervalo de direcciones (en quadwords de la
    memoria de datos de la VU1) que ocupa el grupo, y un UNPACK V2-16 con (n.o de vertices, 2 x (n.o de huesos - 1)): 0 = 1
    hueso, 2 = 2, 4 = 3, 6 = 4 (el segundo V4-16 trae las direcciones de sus matrices, hasta 4).
  - Los vertices de un grupo se escriben con STCYCL cl=4 wl=1: cada vertice ocupa 4 quadwords consecutivos desde su direccion
    (+0 posicion V3-16, +1 normal V3-16 normalizada a 32767, +2 pesos V2/V3/V4-16 de 12 bits que suman 4095 si el grupo tiene
    pesos -la ranura queda sin escribir cuando no los tiene-, +3 UV V2-16 con 4096 = 1,0; pueden salir de 0..4096 porque la
    textura se repite).
  - Al final hay una tabla de INDICES: V4-16 con cl=wl=1, cuatro u16 por quadword; cada u16 es la direccion del vertice en la
    memoria de la VU1 y el bit 15 es el indicador ADC (1 = no dibuja el triangulo que acaba en este vertice). El n.o de
    indices es el campo +0x10 del trozo.
  - Las tiras se sacan de las rachas de ADC=0 con la paridad del indice global (ver triangle_runs). Las normales de PS2 son
    las opuestas a las de la PSP (comprobado en el botin); aqui se escriben en bruto.

Uso:
  pes6_ps2model.py list  0_text.afs ENTRADA [BLOQUE]            trozos: tamano, vertices, indices, UV y nodo (+0x34)
  pes6_ps2model.py boots 0_text.afs ENTRADA [BLOQUE]            trozos que usan el nodo 0x70 (el botin)
  pes6_ps2model.py check 0_text.afs ENTRADA [BLOQUE]            valida indices, grupos, pesos y UV (sale 1 si falla)
  pes6_ps2model.py obj   0_text.afs ENTRADA BLOQUE TROZO SALIDA.obj   exporta un trozo (posiciones sin esqueleto)
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pes6_afs  # noqa: E402
import pes6_models as pm  # noqa: E402

BOOT_NODE = 0x70


def decode_vif(m, start, end):
    """Cadena VIF -> lista de UNPACK (dict). Solo se interpretan las etiquetas que usan estos modelos."""
    out, p, cl, wl = [], start, 1, 1
    while p + 4 <= end:
        w = struct.unpack_from("<I", m, p)[0]
        imm, num, cmd = w & 0xFFFF, (w >> 16) & 0xFF, (w >> 24) & 0x7F
        if w == 0:
            p += 4
        elif cmd == 0x01:
            cl, wl = imm & 0xFF, imm >> 8
            p += 4
        elif cmd in (0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x10, 0x11, 0x13, 0x14, 0x15, 0x17):
            p += 4
        elif cmd == 0x20:
            p += 8
        elif cmd in (0x30, 0x31):
            p += 20
        elif cmd == 0x4A:
            p += 4 + (num or 256) * 8
        elif cmd >= 0x60:
            vn, vl = ((cmd >> 2) & 3) + 1, cmd & 3
            n = num or 256
            bits = {0: 32, 1: 16, 2: 8, 3: 5}[vl]
            size = 2 if bits == 5 else vn * bits // 8
            nbytes = (n * size + 3) & ~3
            out.append(dict(off=p, addr=imm & 0x3FF, usn=(imm >> 14) & 1, vn=vn, bits=bits, n=n, cl=cl, wl=wl,
                            data=p + 4))
            p += 4 + nbytes
        else:
            p += 4
    return out


def read_unpack(m, u):
    fmt = {16: "H" if u["usn"] else "h", 8: "B" if u["usn"] else "b", 32: "I" if u["usn"] else "i"}[u["bits"]]
    step = u["vn"] * u["bits"] // 8
    return [struct.unpack_from("<%d%s" % (u["vn"], fmt), m, u["data"] + i * step) for i in range(u["n"])]


def ps2_chunks(m):
    c, out = struct.unpack_from("<I", m, 0x24)[0], []
    while c < len(m) - 0x80:
        s = struct.unpack_from("<I", m, c)[0]
        if s == 0 or c + s > len(m):
            break
        out.append((c, s))
        c += s
    return out


def index_start(ops):
    """Direccion (quadwords de la VU1) donde empieza la lista de indices del trozo. La da la cabecera del grupo, el primer UNPACK V4-16 en la
    direccion 0: (0, 0, inicio de vertices, fin) y (0, 0, inicio de indices, fin). Los trozos pequenos (8 indices) la tienen por debajo de 0x40
    (por ejemplo 56): antes se suponia >= 0x40 y esos trozos no se leian (2026-11-20)."""
    for u in ops:
        if u["addr"] == 0 and u["vn"] == 4 and u["bits"] == 16 and u["n"] == 2 and u["cl"] == 1 and u["wl"] == 1:
            return u["idx_start"]
    return 0x40


def decode_chunk(m, c, s):
    ops = decode_vif(m, c + 0xB0, c + s)
    for u in ops:
        if u["addr"] == 0 and u["vn"] == 4 and u["bits"] == 16 and u["n"] == 2:
            v = read_unpack(m, u)
            u["idx_start"] = v[1][2] if 0 < v[1][2] < 0x400 else 0x40
    return ops


def chunk_mesh(m, c, s):
    """(memoria {direccion: tupla}, indices [(direccion, adc)])."""
    mem, idx = {}, []
    ops = decode_chunk(m, c, s)
    i0 = index_start(ops)
    for u in ops:
        vals = read_unpack(m, u)
        if u["cl"] == 1 and u["wl"] == 1 and u["vn"] == 4 and u["bits"] == 16 and u["usn"] == 1 and u["addr"] >= i0:
            idx.extend((x & 0x7FFF, x >> 15) for v in vals for x in v)
            continue
        for j, v in enumerate(vals):
            a = u["addr"] + (j // u["wl"]) * u["cl"] + (j % u["wl"]) if u["cl"] >= u["wl"] else u["addr"] + j
            mem[a] = v
    return mem, idx


def vertices(mem, idx):
    return [dict(a=a, adc=f, p=mem.get(a), n=mem.get(a + 1), w=mem.get(a + 2), t=mem.get(a + 3)) for a, f in idx]


def groups(m, c, s):
    """Grupos de vertices del trozo: dict(start, end, nverts, nweights, bones).

    `start`/`end` son direcciones de la memoria de la VU1 (quadwords); `nweights` = 2 x (huesos - 1)
    (0 = 1 hueso, 2 = 2, 4 = 3, 6 = 4) y `bones` las direcciones de sus matrices."""
    allops = decode_chunk(m, c, s)
    i0 = index_start(allops)
    ops = [u for u in allops if u["addr"] < i0]
    ctrl = [u for u in ops if u["vn"] == 4 and u["bits"] == 16 and u["n"] == 2 and u["cl"] == 1 and u["wl"] == 1]
    info = [u for u in ops if u["vn"] == 2 and u["bits"] == 16 and u["n"] == 1 and u["cl"] == 1 and u["wl"] == 1]
    if not ctrl or len(info) != len(ctrl) - 1:
        raise ValueError("grupos de vertices inconsistentes (%d cabeceras, %d fichas)" % (len(ctrl), len(info)))
    out = []
    for u, inf in zip(ctrl[1:], info):
        vec = read_unpack(m, u)
        n, nw = read_unpack(m, inf)[0]
        out.append(dict(start=vec[0][2], end=vec[0][3], nverts=n, nweights=nw,
                        bones=[x for x in vec[1][:4] if x]))
    return out


def triangle_runs(vs):
    """Rachas de triangulos que dibuja el juego, con la paridad del indice global (como el GS).

    El ADC=1 no dibuja el triangulo que acaba en ese vertice; cada racha de ADC=0 empieza dos indices
    antes (los vertices de arranque de la tira) y, si ese arranque cae en indice impar, se repite el
    primero para no invertir las caras. Misma logica que `ps2_triangle_runs` del port de cuerpo."""
    runs, i, n = [], 2, len(vs)
    while i < n:
        if vs[i]["adc"]:
            i += 1
            continue
        i0 = i
        while i < n and not vs[i]["adc"]:
            i += 1
        seq = vs[i0 - 2:i]
        if i0 % 2:
            seq = [seq[0]] + seq
        runs.append(seq)
    return runs


strips = triangle_runs                  # nombre anterior


def node_ids(m):
    n, off = struct.unpack_from("<II", m, 0x38)
    return list(struct.unpack_from("<%dI" % n, m, off))


def load_block(path, entry, block):
    with open(path, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        bl = pm.load_model(f, ents, entry)
    if not bl:
        sys.exit("la entrada %d no es un modelo con zlib" % entry)
    if block >= len(bl):
        return None
    return bl[block]


def uv_box(vs):
    ts = [v["t"] for v in vs if v["t"]]
    if not ts:
        return None
    return (min(t[0] for t in ts) / 4096.0, max(t[0] for t in ts) / 4096.0,
            min(t[1] for t in ts) / 4096.0, max(t[1] for t in ts) / 4096.0)


def cmd_list(a):
    blocks = [a.block] if a.block is not None else range(5)
    for b in blocks:
        m = load_block(a.afs, a.entry, b)
        if m is None:
            print("bloque %d: no existe" % b)
            continue
        ids = node_ids(m)
        print("bloque %d (%d bytes) ids de nodo: %s" % (b, len(m), [hex(x) for x in ids]))
        for k, (c, s) in enumerate(ps2_chunks(m)):
            mem, idx = chunk_mesh(m, c, s)
            vs = vertices(mem, idx)
            box = uv_box(vs)
            node = struct.unpack_from("<I", m, c + 0x34)[0]
            try:
                gs = groups(m, c, s)
                gl = " grupos=%d huesos=%s" % (len(gs), sorted(set(g["nweights"] // 2 + 1 if g["nweights"] else 1 for g in gs)))
            except ValueError as e:
                gl = " GRUPOS MAL: %s" % e
            print("  %2d off=0x%X tam=0x%X indices=%d (campo +0x10: %d) vertices=%d tiras=%d nodo=%d%s%s uv=%s" % (
                k, c, s, len(idx), struct.unpack_from("<I", m, c + 0x10)[0], len(set(i for i, _ in idx)),
                len(triangle_runs(vs)), node, " (0x%X)" % ids[node] if node < len(ids) else " (?)",
                gl, "[%.2f,%.2f]x[%.2f,%.2f]" % box if box else "-"))


def cmd_boots(a):
    blocks = [a.block] if a.block is not None else range(5)
    for b in blocks:
        m = load_block(a.afs, a.entry, b)
        if m is None:
            print("bloque %d: no existe" % b)
            continue
        ids = node_ids(m)
        if BOOT_NODE not in ids:
            print("bloque %d: sin nodo 0x70" % b)
            continue
        ix = ids.index(BOOT_NODE)
        for k, (c, s) in enumerate(ps2_chunks(m)):
            if struct.unpack_from("<I", m, c + 0x34)[0] == ix:
                mem, idx = chunk_mesh(m, c, s)
                box = uv_box(vertices(mem, idx))
                print("bloque %d trozo %d: %d indices, %d vertices distintos, uv %s" % (
                    b, k, len(idx), len(set(i for i, _ in idx)), "[%.2f,%.2f]x[%.2f,%.2f]" % box if box else "-"))


def cmd_obj(a):
    m = load_block(a.afs, a.entry, a.block)
    c, s = ps2_chunks(m)[a.chunk]
    vs = vertices(*chunk_mesh(m, c, s))
    index = {v["a"]: k + 1 for k, v in enumerate(vs)}
    with open(a.out, "w") as o:
        o.write("# trozo %d del bloque %d de la entrada %d (posiciones int16 en bruto, sin esqueleto;\n"
                "# normales de PS2 en bruto, la PSP usa la opuesta)\n" % (a.chunk, a.block, a.entry))
        for v in vs:
            o.write("v %d %d %d\n" % v["p"])
        for v in vs:
            o.write(("vt %.5f %.5f\n" % (v["t"][0] / 4096.0, 1 - v["t"][1] / 4096.0)) if v["t"] else "vt 0 0\n")
        for v in vs:
            n = v["n"] or (0, 0, 0)
            o.write("vn %.5f %.5f %.5f\n" % tuple(x / 32767.0 for x in n))
        tris = 0
        for run in triangle_runs(vs):
            for k in range(len(run) - 2):
                i = [index[run[k + j]["a"]] for j in range(3)]
                o.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (i[0], i[0], i[0], i[1], i[1], i[1], i[2], i[2], i[2]))
                tris += 1
    print("escrito", a.out, "-", len(vs), "vertices,", tris, "triangulos")


def cmd_check(a):
    """Comprueba los invariantes del trozo con los datos reales; sale con 1 si algo no cuadra."""
    blocks = [a.block] if a.block is not None else range(5)
    bad_blocks = 0
    for b in blocks:
        m = load_block(a.afs, a.entry, b)
        if m is None:
            print("bloque %d: no existe" % b)
            continue
        chunks = ps2_chunks(m)
        if not chunks:
            print("bloque %d: sin trozos" % b)
            continue
        ids = node_ids(m)
        nv = ni = nt = 0
        errors = []
        for k, (c, s) in enumerate(chunks):
            field = struct.unpack_from("<I", m, c + 0x10)[0]
            mem, idx = chunk_mesh(m, c, s)
            vs = vertices(mem, idx)
            nv += len(set(i for i, _ in idx))
            ni += len(idx)
            nt += sum(max(0, len(r) - 2) for r in triangle_runs(vs))
            if len(idx) != field:
                errors.append("trozo %d: %d indices, campo +0x10 dice %d" % (k, len(idx), field))
            no = [v["a"] for v in vs if v["p"] is None or v["n"] is None or v["t"] is None]
            if no:
                errors.append("trozo %d: %d vertices sin posicion/normal/uv (p. ej. %d)" % (k, len(no), no[0]))
            try:
                gs = groups(m, c, s)
            except ValueError as e:
                errors.append("trozo %d: %s" % (k, e))
                continue
            if not gs:
                errors.append("trozo %d: sin grupos" % k)
                continue
            for g in gs:
                if g["end"] - g["start"] != 4 * g["nverts"]:
                    errors.append("trozo %d: grupo %d..%d, %d quadwords para %d vertices" % (
                        k, g["start"], g["end"], g["end"] - g["start"], g["nverts"]))
                    break
                nb = g["nweights"] // 2 + 1 if g["nweights"] else 1
                if len(g["bones"]) < nb:
                    errors.append("trozo %d: grupo %d..%d pide %d huesos y trae %d matrices" % (
                        k, g["start"], g["end"], nb, len(g["bones"])))
                    break
            for v in vs:
                if v["p"] is None:
                    continue
                g = next((g for g in gs if g["start"] <= v["a"] < g["end"]), None)
                if g is None:
                    errors.append("trozo %d: vertice %d fuera de los grupos" % (k, v["a"]))
                    break
                nb = g["nweights"] // 2 + 1 if g["nweights"] else 1
                if nb > 1 and v["w"]:
                    if len(v["w"]) < nb or abs(sum(v["w"]) - 4095) > 2:
                        errors.append("trozo %d: vertice %d con pesos %s (esperaba %d, suma 4095)" % (
                            k, v["a"], list(v["w"]), nb))
                        break
        print("bloque %d: %d trozos, %d vertices, %d indices, %d triangulos, %d nodos%s" % (
            b, len(chunks), nv, ni, nt, len(ids), " - OK" if not errors else " - %d ERRORES" % len(errors)))
        for e in errors[:10]:
            print("   ", e)
        bad_blocks += bool(errors)
    if bad_blocks:
        sys.exit(1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name, fn in (("list", cmd_list), ("boots", cmd_boots), ("check", cmd_check)):
        p = sub.add_parser(name)
        p.add_argument("afs")
        p.add_argument("entry", type=int)
        p.add_argument("block", type=int, nargs="?")
        p.set_defaults(fn=fn)
    p = sub.add_parser("obj")
    p.add_argument("afs")
    p.add_argument("entry", type=int)
    p.add_argument("block", type=int)
    p.add_argument("chunk", type=int)
    p.add_argument("out")
    p.set_defaults(fn=cmd_obj)
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
