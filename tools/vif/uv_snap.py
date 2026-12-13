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


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    what = sys.argv[5] if len(sys.argv) > 5 else "uv"
    ref = psp_vertices(sys.argv[1], int(sys.argv[2]))
    data = open(sys.argv[3], "rb").read()
    comp, orig = struct.unpack_from("<II", data, 4)
    raw = bytearray(zlib.decompress(data[0x20:0x20 + comp]))
    n, eight = struct.unpack_from("<II", raw, 0)
    offs = list(struct.unpack_from("<%dI" % n, raw, 8)) + [len(raw)]
    blk = offs[1]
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
                if best is not None and (bd < 0.004 or what in ('normal', 'both')):
                    if what in ("uv", "both") and "t" in lay:
                        struct.pack_into("<HH", raw, blk + p + toff,
                                         int(round(best[0] * 4096)) & 0xFFFF,
                                         int(round(best[1] * 4096)) & 0xFFFF)
                    if what in ("normal", "both") and "n" in lay:
                        # mezcla de las 3 normales PSP mas cercanas (peso 1/d^2): con el vecino puro
                        # quedaban costuras donde el vertice PS2 no existe en PSP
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
