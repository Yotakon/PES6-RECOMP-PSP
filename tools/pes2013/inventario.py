#!/usr/bin/env python3
"""Inventario de modelos KTMDL de PES 2013 PC (cuerpos y otros objetos).

Recorre todas las entradas de uno o varios IMG (AFS + WESYS + contenedor de
trozos) y, por cada trozo KTMDL, mide:

  - huesos (cabecera +0x18),
  - vertices y triangulos (paquetes + streamInfo; primType 0/1/2/6/7),
  - pesos por vertice segun BLENDWEIGHT (1/2/3/4 influencias; el residuo va a
    ids[0], ver pes2013_ktmdl_conocimiento.md),
  - bbox de las posiciones (min/max X/Y/Z).

Marca los modelos con MENOS de 19 huesos, que es el umbral que interesa para
el port nativo (los cuerpos conocidos de PES 2013 van de 19 a 60).

La entrada se descomprime SOLO hasta donde hace falta: primero el contenedor y
la tabla de trozos, luego la cabecera de cada trozo. Las entradas de textura
(WE00) se descartan tras leer 8 bytes, sin descomprimir el DDS entero.

Uso:
  inventario.py --img IMG [--img IMG2 ...] [--limit N] [--bones-max N]
                [--tsv FICHERO] [--json FICHERO] [--verbose]

  --bones-max N   escribe solo las filas con huesos <= N (p. ej. 18 = <19)
  --limit N       recorre solo las N primeras entradas de cada IMG (pruebas)

Ejemplos:
  inventario.py --img "/sdcard/MODS/Pro Evolution Soccer 2013/img/dt0c.img" \\
                --bones-max 18 --tsv candidatos.tsv
  inventario.py --img ".../dt0c.img" --img ".../dt09.img" --json inventario.json

Procedencia: `pes2013_img.py` y el parseo de KTMDL son copias de
`~/PES-PSP/kitserver11/tools/` (repo Yotakon/PES-PSP); el formato esta
documentado en `docs/47-pes2013-cuerpos.md` de este repo.
"""
import argparse
import json
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pes2013_img as IMG  # AFS/WESYS y tabla de trozos

FMT = {0x00: ("f", 1), 0x01: ("f", 2), 0x02: ("f", 3), 0x0B: ("B", 4)}
SEM_W, SEM_IDX = 0x20, 0x21
PESO_MIN = 1e-4


def u32(c, o):
    return struct.unpack_from("<I", c, o)[0]


def i32(c, o):
    return struct.unpack_from("<i", c, o)[0]


class Descompresor:
    """Descompresion zlib incremental: para cuando ya se ha leido lo necesario."""

    def __init__(self, datos, comprimido):
        self.datos = datos
        self.comprimido = comprimido
        self.pos = 0
        self.buf = bytearray()
        self.fin = False
        self.d = zlib.decompressobj() if comprimido else None

    def asegurar(self, n):
        if not self.comprimido:
            return min(n, len(self.buf))
        while len(self.buf) < n and not self.fin:
            if self.d.eof:
                self.fin = True
                break
            if self.pos < len(self.datos):
                trozo = self.datos[self.pos:self.pos + 16384]
                self.pos += len(trozo)
                self.buf += self.d.decompress(trozo)
            else:
                self.buf += self.d.flush()
                self.fin = True
        return min(n, len(self.buf))


def abrir_cuerpo(datos):
    """Devuelve un Descompresor del cuerpo WESYS, o None si la entrada no lo es."""
    if len(datos) < 16 or datos[3:8] != IMG.MAGIC_WESYS:
        return None
    bandera = datos[2]
    if bandera == 1:
        return Descompresor(datos[16:], True)
    if bandera == 0:
        return Descompresor(datos[16:], False)
    return None


def contar_triangulos(idx, prim):
    """Cuenta triangulos de una lista de indices, con reinicios 0xFFFF."""
    if prim == 0:  # tira
        n, run = 0, 0
        for v in idx:
            if v == 0xFFFF:
                run = 0
            else:
                run += 1
                if run >= 3:
                    n += 1
        return n
    if prim == 1:  # lista
        return len(idx) // 3
    if prim == 2:  # abanico
        n, run = 0, 0
        for v in idx:
            if v == 0xFFFF:
                run = 0
            else:
                run += 1
                if run >= 3:
                    n += 1
        return n
    if prim in (6, 7):  # quads (lista o tira)
        return len([v for v in idx if v != 0xFFFF]) // 4 * 2
    return 0


def medir_ktmdl(c):
    """Mide un trozo KTMDL completo. Lanza ValueError si la cabecera no cuadra."""
    if len(c) < 0xC0 or not c.startswith(b"KTMDL"):
        raise ValueError("no es KTMDL")
    bc, bo = u32(c, 0x18), i32(c, 0x1C)
    if bc > 4096 or bo < 0 or bo + bc * 0xB0 > len(c):
        raise ValueError("boneCount/boneOffset fuera de rango")
    npak, poff = u32(c, 0x28), i32(c, 0x2C)
    if npak > 65535 or poff < 0 or (npak and poff + npak * 0x60 > len(c)):
        raise ValueError("tabla de paquetes fuera de rango")

    vertices = triangulos = paquetes = 0
    hist = [0, 0, 0, 0]
    lo = [1e30, 1e30, 1e30]
    hi = [-1e30, -1e30, -1e30]

    for pi in range(npak):
        pb = poff + pi * 0x60
        sc, so = u32(c, pb + 0x10), i32(c, pb + 0x14)
        ic, io = u32(c, pb + 0x20), i32(c, pb + 0x24)
        if sc > 4096 or so < 0 or pb + so + sc * 0x20 > len(c):
            raise ValueError("streams del paquete fuera de rango")
        prim = c[pb + 2]
        vistos = False
        for si in range(sc):
            ib = pb + so + si * 0x20
            if i32(c, ib + 0x14) != 0:
                continue
            nv, stride = u32(c, ib + 4), c[ib + 9]
            if not nv or stride <= 0:
                continue
            base = ib + i32(c, ib)
            dec = ib + i32(c, ib + 0x0C)
            nelem = c[ib + 0x0A]
            if base < 0 or dec < 0 or nelem > 64 or (nelem and dec + nelem * 4 > len(c)):
                raise ValueError("elementos del stream fuera de rango")
            if base + nv * stride > len(c):
                raise ValueError("vertices fuera del trozo")
            elems = [(c[dec + e * 4 + 1], c[dec + e * 4 + 2], c[dec + e * 4 + 3])
                     for e in range(nelem)]
            for v in range(base, base + nv * stride, stride):
                x, y, z = struct.unpack_from("<3f", c, v)
                if x < lo[0]:
                    lo[0] = x
                if y < lo[1]:
                    lo[1] = y
                if z < lo[2]:
                    lo[2] = z
                if x > hi[0]:
                    hi[0] = x
                if y > hi[1]:
                    hi[1] = y
                if z > hi[2]:
                    hi[2] = z
                ws, ids = [], []
                for (off, fmt, sem) in elems:
                    if sem == SEM_W and fmt in FMT:
                        typ, cnt = FMT[fmt]
                        ws = struct.unpack_from("<%d%s" % (cnt, typ), c, v + off)
                    elif sem == SEM_IDX and fmt == 0x0B:
                        ids = struct.unpack_from("<4B", c, v + off)
                if not ids:
                    n = 1
                elif not ws:
                    n = 1  # rigido: todo a ids[0]
                else:
                    resto = 1.0 - sum(ws)
                    n = (1 if resto > PESO_MIN else 0) + sum(1 for w in ws if w > PESO_MIN)
                hist[min(max(n, 1), 4) - 1] += 1
            vertices += nv
            vistos = True
        if vistos and ic:
            if io < 0 or (ic and pb + io + 0x20 > len(c)):
                raise ValueError("stream de indices fuera de rango")
            ib = pb + io
            datos_ini = i32(c, ib)
            nidx = u32(c, ib + 4)
            if datos_ini < 0 or ib + datos_ini + 2 * nidx > len(c):
                raise ValueError("indices fuera del trozo")
            idx = struct.unpack_from("<%dH" % nidx, c, ib + datos_ini)
            triangulos += contar_triangulos(idx, prim)
        paquetes += 1

    if not vertices:
        if npak == 0:
            # KTMDL de solo esqueleto/anclaje (p. ej. el soporte de un trofeo).
            return {"huesos": bc, "vertices": 0, "triangulos": 0, "paquetes": 0,
                    "pesos": [0, 0, 0, 0], "bbox_min": None, "bbox_max": None,
                    "alto": None, "fondo": None, "ancho": None, "vacio": True}
        raise ValueError("sin vertices")
    return {
        "huesos": bc,
        "vertices": vertices,
        "triangulos": triangulos,
        "paquetes": paquetes,
        "pesos": hist,
        "bbox_min": [round(lo[0], 4), round(lo[1], 4), round(lo[2], 4)],
        "bbox_max": [round(hi[0], 4), round(hi[1], 4), round(hi[2], 4)],
        "alto": round(hi[1] - lo[1], 4),
        "fondo": round(hi[2] - lo[2], 4),
        "ancho": round(hi[0] - lo[0], 4),
        "vacio": False,
    }


def barrer(f, entradas, img, limite, verbose, errores):
    """Genera filas (dict) por cada trozo KTMDL de la entrada."""
    filas = []
    n = len(entradas)
    fin = min(n, limite) if limite else n
    for i in range(fin):
        off, tam = entradas[i]
        if not tam:
            continue
        f.seek(off)
        datos = f.read(tam)
        try:
            dec = abrir_cuerpo(datos)
            if dec is None:
                continue
            dec.asegurar(8)
            if len(dec.buf) < 8:
                continue
            nc = u32(dec.buf, 0)
            if nc == 0 or nc > 100000:
                continue
            if dec.asegurar(8 + nc * 12) < 8 + nc * 12:
                continue
            tabla = [struct.unpack_from("<III", dec.buf, 8 + 12 * k) for k in range(nc)]
            for k, (co, cs, _) in enumerate(tabla):
                if not cs:
                    continue
                if dec.asegurar(co + 8) < co + 8:
                    break
                if not bytes(dec.buf[co:co + 5]).startswith(b"KTMDL"):
                    continue
                # Un trozo malo no invalida el resto de la entrada.
                try:
                    if dec.asegurar(co + cs) < co + cs:
                        raise ValueError("trozo KTMDL truncado")
                    c = bytes(dec.buf[co:co + cs])
                    m = medir_ktmdl(c)
                except (ValueError, struct.error, zlib.error, IndexError) as e:
                    errores.append((i + 1, k, str(e)))
                    if verbose:
                        print("aviso: unnamed_%d chunk %d: %s" % (i + 1, k, e),
                              file=sys.stderr)
                    continue
                m.update({"img": os.path.basename(img), "unnamed": i + 1, "chunk": k,
                          "bytes": cs})
                filas.append(m)
        except (ValueError, struct.error, zlib.error, OSError, IndexError) as e:
            errores.append((i + 1, -1, str(e)))
            if verbose:
                print("aviso: unnamed_%d: %s" % (i + 1, e), file=sys.stderr)
    return filas


def fmt_pesos(p):
    return "%d/%d/%d/%d" % tuple(p)


def main():
    ap = argparse.ArgumentParser(
        description="Inventario de modelos KTMDL (huesos, vertices, triangulos, "
                    "pesos y bbox) en IMG de PES 2013 PC.")
    ap.add_argument("--img", action="append", required=True,
                    help="IMG AFS/WESYS (repetible)")
    ap.add_argument("--limit", type=int, default=0,
                    help="recorrer solo las N primeras entradas de cada IMG")
    ap.add_argument("--bones-max", type=int, default=None,
                    help="escribir solo las filas con huesos <= N (18 = menos de 19)")
    ap.add_argument("--tsv", default=None, help="volcar las filas a TSV")
    ap.add_argument("--json", default=None, help="volcar el inventario a JSON")
    ap.add_argument("--verbose", action="store_true", help="avisar por entrada fallida")
    args = ap.parse_args()

    todas, errores, resumen = [], [], []
    for img in args.img:
        f, n, _, ents = IMG.abrir_img(img)
        filas = barrer(f, ents, img, args.limit, args.verbose, errores)
        f.close()
        leidas = min(n, args.limit) if args.limit else n
        resumen.append({"img": img, "entradas": n, "leidas": leidas,
                        "ktmdl": len(filas)})
        print("%s: %d entradas, %d leidas, %d trozos KTMDL, %d errores" %
              (os.path.basename(img), n, leidas, len(filas), len(errores)),
              file=sys.stderr)
        todas.extend(filas)

    todas.sort(key=lambda r: (r["huesos"], r["vertices"], r["img"], r["unnamed"], r["chunk"]))
    visibles = [r for r in todas
                if args.bones_max is None or r["huesos"] <= args.bones_max]

    print("%-9s %7s %5s %6s %8s %8s %10s %10s %9s" %
          ("IMG", "UNNAMED", "CHUNK", "HUESOS", "VERTICES", "TRIANG", "PESOS 1/2/3/4",
           "BBOX min", "ALTO m"))
    for r in visibles:
        marca = " *" if r["huesos"] < 19 else "  "
        bbox = ("%.2f,%.2f,%.2f" % tuple(r["bbox_min"])
                if r["bbox_min"] is not None else "-")
        alto = "%.3f" % r["alto"] if r["alto"] is not None else "-"
        print("%-9s %7d %5d %4d%s %8d %8d %13s %10s %9s" %
              (r["img"], r["unnamed"], r["chunk"], r["huesos"], marca,
               r["vertices"], r["triangulos"], fmt_pesos(r["pesos"]), bbox, alto))
    print("(* = menos de 19 huesos)", file=sys.stderr)

    hist = {}
    for r in todas:
        hist[r["huesos"]] = hist.get(r["huesos"], 0) + 1
    print("modelos por huesos: %s" %
          ", ".join("%d:%d" % (h, hist[h]) for h in sorted(hist)), file=sys.stderr)
    print("total %d trozos KTMDL, %d con menos de 19 huesos, %d errores" %
          (len(todas), sum(1 for r in todas if r["huesos"] < 19), len(errores)),
          file=sys.stderr)

    if args.tsv:
        cols = ["img", "unnamed", "chunk", "huesos", "vertices", "triangulos",
                "pesos", "bbox_min", "bbox_max", "alto", "ancho", "fondo", "bytes"]

        def celda(v):
            if isinstance(v, list):
                return ",".join(str(x) for x in v)
            return "-" if v is None else str(v)

        with open(args.tsv, "w") as g:
            g.write("\t".join(cols) + "\n")
            for r in visibles:
                g.write("\t".join(celda(r[c]) for c in cols) + "\n")
        print("TSV: %s (%d filas)" % (args.tsv, len(visibles)), file=sys.stderr)

    if args.json:
        with open(args.json, "w") as g:
            json.dump({"resumen": resumen, "filas": visibles,
                       "errores": [{"unnamed": e[0], "chunk": e[1], "error": e[2]}
                                   for e in errores]}, g, indent=1)
            g.write("\n")
        print("JSON: %s (%d filas)" % (args.json, len(visibles)), file=sys.stderr)


if __name__ == "__main__":
    main()
