#!/usr/bin/env python3
"""Rehace las UV (y/o las normales) de un cuerpo convertido con las del modelo PSP por vecino mas cercano.

Motivo: el cuerpo de PS2 tiene vertices que el de PSP no tiene; sus UV vienen del atlas de PS2 y en
el atlas de PSP caen en otra region, dejando bandas de color en el pecho/cintura (informe del
usuario). Aqui cada vertice del modelo convertido toma la UV del vertice PSP mas cercano en posicion,
asi todo el cuerpo usa el mapa UV de PSP.

Uso: uv_snap.py <psp_0_text.afs> <entrada_psp> <convertido.bin> <salida.bin> [uv|normal|both]
"""
import struct
import sys
import zlib

sys.path.insert(0, "/data/data/com.termux/files/home/PES-PSP/kitserver11/tools/pes6_port")
import pes6_afs      # noqa: E402
import pes6_models as pm  # noqa: E402


def psp_vertices(path, entry, block=1):
    f = open(path, "rb")
    fmt, ents = pes6_afs.read_toc(f)
    parts = pm.load_model(f, ents, entry)
    f.close()
    out = []
    for ch in pm.parse_chunks(parts[block]):
        for _t, strip in ch["strips"]:
            for v in strip:
                if v.get("p") and (v.get("t") or v.get("n")):
                    out.append((v["p"], v.get("t"), v.get("n")))
    return out


def psp_triangulos(path, entry, block=1):
    """(a,b,c,na,nb,nc) de los triangulos del bloque PSP (tiras y listas)."""
    f = open(path, "rb")
    fmt, ents = pes6_afs.read_toc(f)
    parts = pm.load_model(f, ents, entry)
    f.close()
    tris = []
    for ch in pm.parse_chunks(parts[block]):
        for typ, strip in ch["strips"]:
            vs = [v for v in strip if v.get("p") and v.get("n")]
            if len(vs) < 3:
                continue
            if typ == 4:                                  # tira: (i, i+1, i+2) alternando
                for i in range(len(vs) - 2):
                    t = (vs[i], vs[i + 1], vs[i + 2]) if i % 2 == 0 else (vs[i + 1], vs[i], vs[i + 2])
                    tris.append(t)
            else:                                          # lista de triangulos
                for i in range(0, len(vs) - 2, 3):
                    tris.append((vs[i], vs[i + 1], vs[i + 2]))
    out = []
    for t in tris:
        a, b, c = t[0]["p"], t[1]["p"], t[2]["p"]
        ab = [b[i] - a[i] for i in range(3)]
        ac = [c[i] - a[i] for i in range(3)]
        cr = [ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]]
        if sum(x * x for x in cr) < 1e-12:            # triangulo degenerado
            continue
        out.append((a, b, c, t[0]["n"], t[1]["n"], t[2]["n"]))
    return out


def punto_triangulo(p, a, b, c):
    """(distancia^2, (u,v,w)) del punto p al triangulo abc (Ericson)."""
    ab = [b[i] - a[i] for i in range(3)]
    ac = [c[i] - a[i] for i in range(3)]
    ap = [p[i] - a[i] for i in range(3)]
    d1 = sum(ab[i] * ap[i] for i in range(3))
    d2 = sum(ac[i] * ap[i] for i in range(3))
    if d1 <= 0 and d2 <= 0:
        return sum(ap[i] * ap[i] for i in range(3)), (1.0, 0.0, 0.0)
    bp = [p[i] - b[i] for i in range(3)]
    d3 = sum(ab[i] * bp[i] for i in range(3))
    d4 = sum(ac[i] * bp[i] for i in range(3))
    if d3 >= 0 and d4 <= d3:
        return sum(bp[i] * bp[i] for i in range(3)), (0.0, 1.0, 0.0)
    def div(a, b, dflt=0.0):
        return a / b if abs(b) > 1e-12 else dflt
    vc = d1 * d4 - d3 * d2
    if vc <= 0 and d1 >= 0 and d3 <= 0:
        v = div(d1, d1 - d3)
        q = [a[i] + v * ab[i] for i in range(3)]
        return sum((p[i] - q[i]) ** 2 for i in range(3)), (1 - v, v, 0.0)
    cp = [p[i] - c[i] for i in range(3)]
    d5 = sum(ab[i] * cp[i] for i in range(3))
    d6 = sum(ac[i] * cp[i] for i in range(3))
    if d6 >= 0 and d5 <= d6:
        return sum(cp[i] * cp[i] for i in range(3)), (0.0, 0.0, 1.0)
    vb = d5 * d2 - d1 * d6
    if vb <= 0 and d2 >= 0 and d6 <= 0:
        w = div(d2, d2 - d6)
        q = [a[i] + w * ac[i] for i in range(3)]
        return sum((p[i] - q[i]) ** 2 for i in range(3)), (1 - w, 0.0, w)
    va = d3 * d6 - d5 * d4
    if va <= 0 and (d4 - d3) >= 0 and (d5 - d6) >= 0:
        w = div(d4 - d3, (d4 - d3) + (d5 - d6))
        q = [b[i] + w * (c[i] - b[i]) for i in range(3)]
        return sum((p[i] - q[i]) ** 2 for i in range(3)), (0.0, 1 - w, w)
    den = div(1.0, va + vb + vc, 0.0)
    v = vb * den
    w = vc * den
    q = [a[i] + ab[i] * v + ac[i] * w for i in range(3)]
    return sum((p[i] - q[i]) ** 2 for i in range(3)), (1 - v - w, v, w)


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    what = sys.argv[5] if len(sys.argv) > 5 else "uv"
    what = sys.argv[5] if len(sys.argv) > 5 else "uv"
    ref = psp_vertices(sys.argv[1], int(sys.argv[2]))
    tris = psp_triangulos(sys.argv[1], int(sys.argv[2])) if what == "tri" else []
    data = open(sys.argv[3], "rb").read()
    comp, orig = struct.unpack_from("<II", data, 4)
    raw = bytearray(zlib.decompress(data[0x20:0x20 + comp]))
    n, eight = struct.unpack_from("<II", raw, 0)
    offs = list(struct.unpack_from("<%dI" % n, raw, 8)) + [len(raw)]
    blk = offs[1]
    if what == "weld":                       # promediar normales por posicion (costuras entre trozos)
        acc = {}
        for ch in pm.parse_chunks(bytes(raw[blk:offs[2]])):
            lay = pm.vtype_layout(ch["vtype"])[1]
            if "n" not in lay or "p" not in lay:
                continue
            noff, poff = lay["n"][0], lay["p"][0]
            q = ch["vdata"]
            for _t, strip in ch["strips"]:
                for _v in strip:
                    key = struct.unpack_from("<hhh", raw, blk + q + poff)
                    nx, ny, nz = struct.unpack_from("<bbb", raw, blk + q + noff)
                    a = acc.setdefault(key, [0.0, 0.0, 0.0, 0])
                    a[0] += nx; a[1] += ny; a[2] += nz; a[3] += 1
                    q += ch["vsz"]
        for ch in pm.parse_chunks(bytes(raw[blk:offs[2]])):
            lay = pm.vtype_layout(ch["vtype"])[1]
            if "n" not in lay or "p" not in lay:
                continue
            noff, poff = lay["n"][0], lay["p"][0]
            q = ch["vdata"]
            for _t, strip in ch["strips"]:
                for _v in strip:
                    key = struct.unpack_from("<hhh", raw, blk + q + poff)
                    a = acc[key]
                    n = [a[0] / a[3], a[1] / a[3], a[2] / a[3]]
                    ln = (n[0] ** 2 + n[1] ** 2 + n[2] ** 2) ** 0.5 or 1.0
                    struct.pack_into("<bbb", raw, blk + q + noff,
                                     *[max(-127, min(127, int(round(c / ln * 127)))) for c in n])
                    q += ch["vsz"]
        out = zlib.compress(bytes(raw), 9)
        hdr = bytearray(data[:0x20])
        struct.pack_into("<II", hdr, 4, len(out), len(raw))
        open(sys.argv[4], "wb").write(bytes(hdr) + out)
        print("escrito %s: %d B (bloque %d B, weld)" % (sys.argv[4], 0x20 + len(out), len(raw)))
        return
    for ch in pm.parse_chunks(bytes(raw[offs[1]:offs[2]])):
        lay = pm.vtype_layout(ch["vtype"])[1]
        if "p" not in lay or ("t" not in lay and "n" not in lay):
            continue
        toff = lay["t"][0] if "t" in lay else 0
        noff = lay["n"][0] if "n" in lay else 0
        poff = lay["p"][0]
        p = ch["vdata"]
        for _t, strip in ch["strips"]:
            for _ in strip:
                px, py, pz = struct.unpack_from("<hhh", raw, blk + p + poff)
                x, y, z = px / 32768.0, py / 32768.0, pz / 32768.0
                best, bd = None, 1e9
                bestn = None
                for (rp, rt, rn) in ref:
                    dx, dy, dz = rp[0] - x, rp[1] - y, rp[2] - z
                    d = dx * dx + dy * dy + dz * dz
                    if d < bd:
                        bd, best, bestn = d, rt, rn
                if best is not None and (bd < 0.004 or what in ('normal', 'both', 'tri')):
                    if what in ("uv", "both") and "t" in lay:
                        struct.pack_into("<HH", raw, blk + p + toff,
                                         int(round(best[0] * 4096)) & 0xFFFF,
                                         int(round(best[1] * 4096)) & 0xFFFF)
                    if what in ("normal", "both", "tri") and "n" in lay:
                        # mezcla de las 3 normales PSP mas cercanas (peso 1/d^2): con el vecino puro
                        # quedaban costuras donde el vertice PS2 no existe en PSP
                        if what == "tri" and tris:
                            bd2, bn, aa = 1e9, None, None
                            for (ta, tb, tc, na, nb, nc) in tris:
                                d, bw = punto_triangulo((x, y, z), ta, tb, tc)
                                if d < bd2:
                                    bd2, bn = d, (bw, na, nb, nc)
                            if bn:
                                bw, na, nb, nc = bn
                                acc = [bw[0] * na[i] + bw[1] * nb[i] + bw[2] * nc[i] for i in range(3)]
                                ln = (acc[0] ** 2 + acc[1] ** 2 + acc[2] ** 2) ** 0.5 or 1.0
                                struct.pack_into("<bbb", raw, blk + p + noff,
                                                 *[max(-127, min(127, int(round(c / ln * 127)))) for c in acc])
                                p += ch["vsz"]
                                continue
                        def d2(rp):
                            dx, dy, dz = rp[0] - x, rp[1] - y, rp[2] - z
                            return dx * dx + dy * dy + dz * dz
                        near = sorted(ref, key=lambda r: d2(r[0]))[:3]
                        acc = [0.0, 0.0, 0.0]
                        wsum = 0.0
                        for rp, _rt, rn in near:
                            if not rn:
                                continue
                            w = 1.0 / (d2(rp) + 1e-9)
                            acc[0] += rn[0] * w; acc[1] += rn[1] * w; acc[2] += rn[2] * w
                            wsum += w
                        if wsum > 0:
                            acc = [c / wsum for c in acc]
                            ln = (acc[0] ** 2 + acc[1] ** 2 + acc[2] ** 2) ** 0.5 or 1.0
                            struct.pack_into("<bbb", raw, blk + p + noff,
                                             *[max(-127, min(127, int(round(c / ln * 127)))) for c in acc])
                p += ch["vsz"]
    out = zlib.compress(bytes(raw), 9)
    hdr = bytearray(data[:0x20])
    struct.pack_into("<II", hdr, 4, len(out), len(raw))
    open(sys.argv[4], "wb").write(bytes(hdr) + out)
    print("escrito %s: %d B (bloque %d B)" % (sys.argv[4], 0x20 + len(out), len(raw)))


if __name__ == "__main__":
    main()
