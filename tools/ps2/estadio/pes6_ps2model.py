#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, rama pes6-kitserver (tools/analisis y tools/). Copia adaptada para PES6-RECOMP-PSP.
"""Modelos de cuerpo de PES 6 PS2: lectura de los paquetes VIF de cada trozo y exportacion a OBJ.

Los modelos de PS2 (0_text.afs, entradas 995-1187) usan el mismo contenedor que los de la PSP (ver pes6_models.py):
5 bloques "03 00 FF FF", cabecera de 0x80 bytes, 19 matrices desde 0x80, lista de ids de nodo en +0x3C (cuenta en +0x38) y
trozos desde +0x24. Lo que cambia es el contenido de cada trozo: en vez de una lista de comandos de la GPU de la PSP lleva
una cadena de paquetes VIF1 (cabecera de 0xB0 bytes y paquetes desde +0xB0).

Disposicion de un trozo (comprobada en los trozos de botin de la entrada 1029; ver docs/formato-pes6-psp.md):
  - Por cada grupo de vertices, unos UNPACK V4-16 con (0, 0, inicio, fin) dan el intervalo de direcciones (en quadwords de la
    memoria de datos de la VU1) que ocupa el grupo, y un UNPACK V2-16 con (n.o de vertices, n.o de pesos 0 o 2).
  - Los vertices de un grupo se escriben con STCYCL cl=4 wl=1: cada vertice ocupa 4 quadwords consecutivos desde su direccion
    (+0 posicion V3-16, +1 normal V3-16 normalizada a 32767, +2 pesos V2-16 de 12 bits que suman 4095 si el grupo tiene
    pesos, +3 UV V2-16 con 4096 = 1,0).
  - Al final hay una tabla de INDICES: V4-16 con cl=wl=1, cuatro u16 por quadword; cada u16 es la direccion del vertice en la
    memoria de la VU1 y el bit 15 es el indicador ADC (1 = no dibuja el triangulo que acaba en este vertice). El n.o de
    indices es el campo +0x10 del trozo.
  - Una tira nueva empieza donde el indicador pasa de 0 a 1.

Uso:
  pes6_ps2model.py list  0_text.afs ENTRADA [BLOQUE]            trozos: tamano, vertices, indices, UV y nodo (+0x34)
  pes6_ps2model.py boots 0_text.afs ENTRADA [BLOQUE]            trozos que usan el nodo 0x70 (el botin)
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


def strips(vs):
    out, cur = [], []
    for i, v in enumerate(vs):
        if v["adc"] == 1 and cur and vs[i - 1]["adc"] == 0:
            out.append(cur)
            cur = []
        cur.append(v)
    if cur:
        out.append(cur)
    return out


def node_ids(m):
    n, off = struct.unpack_from("<II", m, 0x38)
    return list(struct.unpack_from("<%dI" % n, m, off))


def load_block(path, entry, block):
    with open(path, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        bl = pm.load_model(f, ents, entry)
    if not bl:
        sys.exit("la entrada %d no es un modelo con zlib" % entry)
    return bl[block]


def uv_box(vs):
    ts = [v["t"] for v in vs if v["t"] and 0 <= v["t"][0] <= 4096 and 0 <= v["t"][1] <= 4096]
    if not ts:
        return None
    return (min(t[0] for t in ts) / 4096.0, max(t[0] for t in ts) / 4096.0,
            min(t[1] for t in ts) / 4096.0, max(t[1] for t in ts) / 4096.0)


def cmd_list(a):
    blocks = [a.block] if a.block is not None else range(5)
    for b in blocks:
        m = load_block(a.afs, a.entry, b)
        ids = node_ids(m)
        print("bloque %d (%d bytes) ids de nodo: %s" % (b, len(m), [hex(x) for x in ids]))
        for k, (c, s) in enumerate(ps2_chunks(m)):
            mem, idx = chunk_mesh(m, c, s)
            vs = vertices(mem, idx)
            box = uv_box(vs)
            node = struct.unpack_from("<I", m, c + 0x34)[0]
            print("  %2d off=0x%X tam=0x%X indices=%d (campo +0x10: %d) vertices=%d nodo=%d%s uv=%s" % (
                k, c, s, len(idx), struct.unpack_from("<I", m, c + 0x10)[0], len(set(i for i, _ in idx)), node,
                " (0x70)" if node < len(ids) and ids[node] == BOOT_NODE else "",
                "[%.2f,%.2f]x[%.2f,%.2f]" % box if box else "-"))


def cmd_boots(a):
    blocks = [a.block] if a.block is not None else range(5)
    for b in blocks:
        m = load_block(a.afs, a.entry, b)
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
    with open(a.out, "w") as o:
        o.write("# trozo %d del bloque %d de la entrada %d (posiciones int16 en bruto, sin esqueleto)\n" % (
            a.chunk, a.block, a.entry))
        for v in vs:
            o.write("v %d %d %d\n" % v["p"])
        for v in vs:
            o.write(("vt %.5f %.5f\n" % (v["t"][0] / 4096.0, 1 - v["t"][1] / 4096.0)) if v["t"] else "vt 0 0\n")
        for v in vs:
            n = v["n"] or (0, 0, 0)
            o.write("vn %.5f %.5f %.5f\n" % tuple(x / 32767.0 for x in n))
        base = 0
        for st in strips(vs):
            for k in range(len(st) - 2):
                if st[k + 2]["adc"]:
                    continue
                i = [base + k + 1, base + k + 2, base + k + 3]
                if k % 2:
                    i[0], i[1] = i[1], i[0]
                o.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (i[0], i[0], i[0], i[1], i[1], i[1], i[2], i[2], i[2]))
            base += len(st)
    print("escrito", a.out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name, fn in (("list", cmd_list), ("boots", cmd_boots)):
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
